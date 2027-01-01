// --- VmExecutor debug view + value formatters (ndb support) ---
// IVmDebugView implementation (frozen-time read-only queries) and the
// shallow formatters backing it. Separate TU by design: VmExecutor.cpp
// (the execution core) only ever gains checkpoint calls. Formatters are
// const and MUST NOT execute NLang code (no toString dispatch) or
// allocate on the NLang heap — frozen and consistent at checkpoint time.

#include "VmExecutor.h"
#include "FramePosition.h"
#include "IDebugHooks.h"
#include <nlang/runtime/BuiltinGenericNames.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace nlang {

//Shared with VmExecutorDebugArray.cpp (the array display names
//kinds through the same registry walk).
const char* VmExecutor::DebugKindName(uint8_t kind) {
    //0.7.5: scalars name themselves through the registry (bool today,
    //the P4-P6 family later) — no per-kind arm to forget.
    int i = ScalarPrimIndexOfRtk(kind);
    if (i >= 0)
        return kScalarPrims[i].name;
    switch (kind) {
    case RTK_String: return "string";
    case RTK_Struct: return "struct";
    case RTK_Class:  return "class";
    //v0.13.9 Task 12 (D14): identity tier's interface leaf — the row
    //names the interface (FrameStatics composes from the table).
    case RTK_Interface: return "interface";
    //v0.13.16 (D-3wire): identity tier's enum leaf — the row names the
    //enum (enumKeys table).
    case RTK_Enum: return "enum";
    //v0.13.14 (D1): the instantiation leaves name the family template
    //kind (FrameStatics composes the spelling from the row).
    case RTK_GenericClassInst: return "class";
    case RTK_GenericInterfaceInst: return "interface";
    case RTK_Array:  return "array";
    case RTK_Boxed:  return "boxed";
    case RTK_Func:   return "func";
    //Task 11: bare-name fallbacks only — FrameLocals composes the real
    //names for these slots from the runtime element kind ("int&", "int").
    case RTK_Byref:   return "ref";
    case RTK_ByrefCell: return "ref";
    case RTK_Promoted: return "promoted";
    default:         return "unknown";
    }
}

namespace {

//0.7.5 Task 11: debugger-only char rendering. The registry renderer
//gives toString semantics (the bare UTF-8 code point — right for
//printing and string building); a debugger local wants the value
//self-describing, so it carries an identity tag: the quoted code point
//plus the U+ hex form ('中' (U+4E2D)). Control characters and
//out-of-scalar values drop the quotes (no raw newlines in the display)
//but keep the tag.
std::string DebugCharDisplay(uint32_t cp) {
    const bool printable =
        (cp >= 0x20 && cp < 0x7F)
        || (cp >= 0xA0 && cp < 0xD800)
        || (cp >= 0xE000 && cp <= 0x10FFFF);
    char tag[16];
    std::snprintf(tag, sizeof(tag), "(U+%04llX)",
                  static_cast<unsigned long long>(cp));
    if (!printable)
        return tag;
    return "'" + Utf8EncodeCodePoint(cp) + "' " + tag;
}

} // namespace

uint16_t VmExecutor::CurrentFuncIdx() const {
    if (EvalStack().empty() || !m_currModule) return 0;
    return static_cast<uint16_t>(
        EvalStack().back().func - m_currModule->functions.data());
}

void VmExecutor::FireOnThrow(int32_t exceptionHeapIdx) {
    //K4: every context reports throws (break-on-throw covers spawned
    //contexts; the payload identifies which one).
    if (!DebugHooksActive()) return;
    //v0.13.23 Task 12 (spec D-10): mid-unwind throws (deferred tails,
    //filter re-entry) never freeze — the pause point would land inside
    //the search with its bookkeeping still armed; see the predicate.
    //A throw on a normal execution leg keeps the documented pause.
    if (UnwindSearchInFlight()) return;
    DebugStopInfo stop;
    stop.contextId = m_spScheduler->CurrentContextId();
    if (!EvalStack().empty()) {
        //v0.13.22: the raising instruction's position (its statement,
        //or the throw point of synthetic code — FramePosition.h).
        const FramePosition pos = PositionOfFrame(EvalStack().back());
        stop.pc = static_cast<uint16_t>(pos.intervalStart);
        stop.line = pos.line;
    }
    stop.funcIdx = CurrentFuncIdx();
    stop.depth = EvalStack().size();
    m_pDebugHooks->OnThrow(stop, *this);
    SyncDebugFocus();
}

std::vector<std::string> VmExecutor::ExceptionAsyncTrace(
        int32_t heapIdx) const {
    std::vector<std::string> out;
    if (heapIdx <= 0
        || static_cast<size_t>(heapIdx) >= m_structHeap.size())
        return out;
    const int32_t listHeap = m_structHeap[static_cast<size_t>(heapIdx)][9];
    if (listHeap <= 0
        || static_cast<size_t>(listHeap) >= m_structHeap.size())
        return out;
    const int32_t handle = m_structHeap[static_cast<size_t>(listHeap)][1];
    if (handle <= 0 || static_cast<size_t>(handle) > m_listStore.size())
        return out;
    for (int32_t item : m_listStore[static_cast<size_t>(handle) - 1].elements)
        if (item > 0)
            out.push_back(StrValCopy(item));
    return out;
}

// --- IVmDebugView ---

namespace {

//Scheduler state names (ndb `threads` column, machine context events).
const char* ContextStateName(ContextState state) {
    switch (state) {
    case ContextState::Runnable:      return "runnable";
    case ContextState::ParkedTimer:   return "parked-timer";
    case ContextState::ParkedJoin:    return "parked-join";
    case ContextState::ParkedMutex:   return "parked-mutex";
    case ContextState::ParkedSemaphore: return "parked-sem";
    case ContextState::ParkedClassInit: return "parked-classinit";
    case ContextState::ParkedChanRecv: return "parked-chan-recv";
    case ContextState::ParkedChanSend: return "parked-chan-send";
    case ContextState::ParkedIo:       return "parked-io";
    case ContextState::ParkedPromise:  return "parked-promise";
    case ContextState::BlockedNative: return "blocked-native";
    case ContextState::Finished:      return "finished";
    case ContextState::Failed:        return "failed";
    case ContextState::Cancelled:     return "cancelled";
    case ContextState::ParkedDomain:  return "parked-domain";
    }
    return "unknown";
}

} // namespace

size_t VmExecutor::ContextCount() const {
    //K7: the pump queries from the frozen window's thread — the carrier
    //parks without the global lock — so every view query self-guards
    //(the old "held lock or quiescent VM" assumption is gone).
    VmScheduler::GilEnsureGuard gil(*m_spScheduler);
    return m_spScheduler->ContextCount();
}

DebugContextInfo VmExecutor::ContextInfo(int contextId) const {
    VmScheduler::GilEnsureGuard gil(*m_spScheduler);
    DebugContextInfo info;
    info.id = contextId;
    const ExecutionContext* ctx = m_spScheduler->Find(contextId);
    if (!ctx) {
        info.stateName = "unknown";
        return info;
    }
    info.stateName = ContextStateName(ctx->state);
    info.heldByCarrier = m_spScheduler->HoldingCarrierOf(contextId);
    //Frames of the context in this carrier's execution window live in
    //the current thread's evaluation stack; every other context keeps its whole stack parked in
    //the registry (FramesOfContext below applies the same split).
    const std::vector<CallFrame>* frames = FramesOfContext(contextId);
    info.frameCount = frames->size();
    if (!frames->empty()) {
        const CallFrame& innermost = frames->back();
        if (innermost.func) {
            info.funcName = innermost.func->name;
            info.sourceFile = innermost.func->sourceFile;
        }
        info.line = PositionOfFrame(innermost).line;
    }
    return info;
}

//K4: the frames of one context for inspection. The context in this
//carrier's execution window owns EvalStack() (its registry copy is
//empty — the stack was stolen into the window); every other context
//parks its whole stack in the scheduler registry. K7 justification:
//queries run under the global lock (self-guarded callers above), which
//serializes them against frame migration (park/steal both happen under
//the lock) and against any concurrent collection — so whichever side a
//context's frames are on at lock-acquire is the side this read sees. A
//context held by ANOTHER running carrier answers through its registry
//copy (empty — frameCount 0 plus the held marker): its live frames are
//on that carrier's stack, mid-flight and not inspectable.
const std::vector<CallFrame>* VmExecutor::FramesOfContext(
    int contextId) const {
    if (contextId == m_spScheduler->CurrentContextId())
        return &EvalStack();
    const ExecutionContext* ctx = m_spScheduler->Find(contextId);
    return ctx ? &ctx->frames : nullptr;
}

size_t VmExecutor::FrameCount(int contextId) const {
    VmScheduler::GilEnsureGuard gil(*m_spScheduler);
    const std::vector<CallFrame>* frames = FramesOfContext(contextId);
    return frames ? frames->size() : 0;
}

DebugFrameInfo VmExecutor::FrameInfo(int contextId, size_t depth) const {
    VmScheduler::GilEnsureGuard gil(*m_spScheduler);
    DebugFrameInfo info;
    const std::vector<CallFrame>* frames = FramesOfContext(contextId);
    if (!frames || depth >= frames->size()) return info;
    const auto& frame = (*frames)[frames->size() - 1 - depth];
    if (frame.func) {
        //D13: the table key IS the display name — free functions show as
        //"<package>.<name>" since phase 5, methods keep unqualified names.
        info.funcName = frame.func->name;
        info.sourceFile = frame.func->sourceFile;
        //funcIdx for the ndb `x` command (disassembly needs the
        //CompiledFunction; unqualified names can collide across classes).
        if (m_currModule)
            info.funcIdx = static_cast<uint16_t>(
                frame.func - m_currModule->functions.data());
    } else {
        info.funcName = "<unknown>";
    }
    const FramePosition pos = PositionOfFrame(frame);
    info.line = pos.line;
    info.pc = static_cast<uint16_t>(pos.intervalStart);
    return info;
}

std::vector<DebugLocalValue> VmExecutor::FrameLocals(int contextId,
    size_t depth) const {
    VmScheduler::GilEnsureGuard gil(*m_spScheduler);
    std::vector<DebugLocalValue> out;
    const std::vector<CallFrame>* frames = FramesOfContext(contextId);
    if (!frames || depth >= frames->size()) return out;
    const auto& frame = (*frames)[frames->size() - 1 - depth];
    if (!frame.func) return out;
    //The offset the frame has reached (0 when it has no position).
    const FramePosition pos = PositionOfFrame(frame);
    const uint32_t reached = pos.hasRecord ? pos.intervalStart : 0;
    for (const auto& ld : frame.func->locals) {
        //Scope visibility: the frame is flat (slots exist from entry),
        //but a local joins the display only once the frame's position
        //reaches its declaration: declPc is the offset of the declaring
        //statement's record, so pausing ON the decl line still shows
        //the local with its zero value (gdb/VS convention). The zero
        //slot itself is meaningful and must stay allocated — the GC
        //root scan walks the whole table from entry. Same-name
        //redeclarations reuse the first declaration's position
        //(fewer false leaks than no filter); parked frames likewise.
        if (ld.declPc > reached)
            continue;
        DebugLocalValue v;
        v.name = ld.name;
        //Task 11: byref/promoted slots name their ELEMENT kind, resolved
        //from the runtime record ("int&" / "int"), not the slot kind.
        if (ld.typeKind == RTK_Byref
                || ld.typeKind == RTK_ByrefCell) {
            v.kindName = std::string(DebugKindName(
                ByrefElementKindOf(frame.localsBuf.data(), ld.offset,
                    ld.typeKind)))
                + "&";
        } else if (ld.typeKind == RTK_Promoted) {
            v.kindName = DebugKindName(
                ByrefElementKindOf(frame.localsBuf.data(), ld.offset,
                    RTK_Promoted));
        } else {
            v.kindName = DebugKindName(ld.typeKind);
        }
        v.display = FormatDebugLocalSlot(ld, frame.localsBuf.data());
        out.push_back(std::move(v));
    }
    return out;
}

// --- formatters ---

//Frame slots are uniform kFrameSlotBytes cells: the low 4 bytes carry
//every narrow kind (value extension), 8-byte kinds fill the whole
//slot. Scalar rendering delegates to the canonical registry renderer;
//only string and reference locals keep their own arms.
std::string VmExecutor::FormatDebugLocalSlot(const LocalDescriptor& ld,
    const uint8_t* frameLocals) const {
    int32_t lo = 0, hi = 0;
    std::memcpy(&lo, frameLocals + ld.offset, sizeof(lo));
    std::memcpy(&hi, frameLocals + ld.offset + sizeof(hi), sizeof(hi));
    switch (ld.typeKind) {
    case RTK_String:
        return FormatDebugStringIdx(lo);
    case RTK_Char:
        //Locals get the debugger identity tag, not the toString form —
        //char elements inside arrays/boxes keep the plain renderer.
        return DebugCharDisplay(static_cast<uint32_t>(lo));
    case RTK_Struct:
    case RTK_Class:
    case RTK_Array:
    case RTK_Func:
        return FormatDebugHeapValue(lo);
    case RTK_Byref:
    case RTK_ByrefCell:
        return FormatDebugByrefSlot(frameLocals, ld.offset, ld.typeKind);
    case RTK_Promoted:
        return FormatDebugPromotedSlot(frameLocals, ld.offset);
    default:
        if (ScalarPrimIndexOfRtk(ld.typeKind) >= 0)
            return FormatScalarValue(ld.typeKind, lo, hi);
        return "<unknown>";
    }
}

//String locals hold a string-object handle (0 = the empty string,
//ruling D26). StrValCopy is the non-mutating accessor — const
//formatters must not flatten in place — and reads invalid handles as
//"", rendered as "".
std::string VmExecutor::FormatDebugStringIdx(int32_t idx) const {
    return QuoteString(StrValCopy(idx));
}

//Boxed payload cells [1, 2] carry the value at the tag's registry
//width — the tag doubles as the declared kind, so the stride-aware
//field renderer reads it directly (0.7.5: boxed long/ulong render the
//combined 8 bytes instead of the old "<unknown>"). 0.13.15 (Task 12):
//a boxed struct renders its payload record through the struct instance
//formatter (cell 2 holds the independent copy's handle) — the old
//single path misread cell 1 (the structIdx) as a heap handle.
std::string VmExecutor::FormatDebugBoxed(const std::vector<int32_t>& slot) const {
    if (slot[0] == RTK_Struct)
        return FormatDebugStructInstance(slot[2]);
    return FormatDebugField(slot, 1, static_cast<uint16_t>(slot[0]));
}

//Entry point for a reference-typed slot: renders ONE level (fields or
//elements), nested references as short tags.
std::string VmExecutor::FormatDebugHeapValue(int32_t heapIdx) const {
    if (heapIdx <= 0
        || static_cast<size_t>(heapIdx) >= m_structHeap.size())
        return "null";
    const auto& slot = m_structHeap[static_cast<size_t>(heapIdx)];
    switch (m_slotKinds[static_cast<size_t>(heapIdx)]) {
    case RTK_Boxed:
        return FormatDebugBoxed(slot);
    case RTK_Class: {
        int32_t classIdx = slot[0];
        if (classIdx == m_listClassIdx)
            return FormatDebugList(slot[kListHandleFieldOffset]);
        if (classIdx == m_dictClassIdx)
            return FormatDebugDict(slot[kListHandleFieldOffset]);
        return FormatDebugClassInstance(heapIdx);
    }
    case RTK_Struct:
        return FormatDebugStructInstance(heapIdx);
    case RTK_Array:
        return FormatDebugArray(heapIdx);
    case RTK_ArrayView:
        //v0.12.7 Task 13: the view's own dims/strides/offset with
        //elements resolved along the owner.
        return FormatDebugViewArray(heapIdx);
    case RTK_Func:
        return "Func";
    default:
        return "<unknown>";
    }
}

std::string VmExecutor::FormatDebugClassInstance(int32_t heapIdx) const {
    const auto& slot = m_structHeap[static_cast<size_t>(heapIdx)];
    int32_t classIdx = slot[0];
    if (!m_currModule
        || classIdx < 0
        || static_cast<size_t>(classIdx) >= m_currModule->classes.size())
        return "<object>";
    const auto& cc = m_currModule->classes[static_cast<size_t>(classIdx)];
    //Leaf name: the table key is package-qualified linkage identity; the
    //debugger value display names the type as source wrote it.
    std::string result = LeafNameOfKey(cc.name) + "{";
    //0.9.12 T1: field names/kinds come from the layout view; the type
    //name (cc.name) stays a record read.
    const auto& fields = m_classLayout.Fields(static_cast<size_t>(classIdx));
    int shown = 0;
    for (size_t i = 0; i < fields.size(); ++i) {
        if (shown == kMaxElementsShown) { result += ", ..."; break; }
        if (shown > 0) result += ", ";
        result += *fields[i].name + "="
            + FormatDebugField(slot, 1 + i * 2, fields[i].kind);
        ++shown;
    }
    result += "}";
    return result;
}

std::string VmExecutor::FormatDebugStructInstance(int32_t heapIdx) const {
    //Struct identity lives in m_slotStructIdx (same slot as array's
    //arrayTypeIdx) — struct locals are heap idxs, never frame-inline.
    const auto& slot = m_structHeap[static_cast<size_t>(heapIdx)];
    uint16_t structIdx = m_slotStructIdx[static_cast<size_t>(heapIdx)];
    if (!m_currModule
        || structIdx >= m_currModule->structs.size())
        return "<struct>";
    const auto& cs = m_currModule->structs[structIdx];
    std::string result = LeafNameOfKey(cs.name) + "{";
    int shown = 0;
    for (uint16_t i = 0; i < cs.fieldCount; ++i) {
        if (shown == kMaxElementsShown) { result += ", ..."; break; }
        if (shown > 0) result += ", ";
        result += cs.fieldNames[i] + "="
            //v0.13.21 Task 2: the row-table offset (compacted rows are
            //not a uniform stride); FormatDebugField stays width-aware.
            + FormatDebugField(slot, cs.fieldCellOffsets[i],
                cs.fieldTypeKinds[i]);
        ++shown;
    }
    result += "}";
    return result;
}

//One field/element cell by declared kind, registry stride aware:
//8-byte scalar kinds (long/ulong; double with Task 7) read the cell
//pair [cellIdx, cellIdx+1], everything else the single cell. Scalars
//delegate to the canonical registry renderer. Dual discriminators
//(mirror MarkPhase): array fields carry the declaration-side RTK_Array
//in .ncu (array redesign B) and render via the array formatter; only
//Class/Struct/Func declared kinds fall through to the runtime
//slotKind — primitives early-return above, so no int value can reach
//the ref-tag path.
std::string VmExecutor::FormatDebugField(const std::vector<int32_t>& slot,
    size_t cellIdx, uint16_t declaredKind) const {
    if (declaredKind == RTK_String)
        return FormatDebugStringIdx(slot[cellIdx]);
    if (declaredKind == RTK_Array) {
        int32_t raw = slot[cellIdx];
        if (raw > 0 && static_cast<size_t>(raw) < m_slotKinds.size())
            return m_slotKinds[static_cast<size_t>(raw)] == RTK_ArrayView
                ? FormatDebugViewArray(raw)
                : FormatDebugArray(raw);
        return "null";
    }
    if (ScalarPrimIndexOfRtk(static_cast<uint8_t>(declaredKind)) >= 0) {
        //Bounds-guard the hi cell: boxed records and well-formed field
        //tables always carry it; a malformed short slot reads 0.
        int32_t hi = cellIdx + 1 < slot.size() ? slot[cellIdx + 1] : 0;
        return FormatScalarValue(static_cast<uint8_t>(declaredKind),
            slot[cellIdx], hi);
    }
    int32_t raw = slot[cellIdx];
    if (raw <= 0 || static_cast<size_t>(raw) >= m_slotKinds.size())
        return "null";
    uint8_t runtime = m_slotKinds[static_cast<size_t>(raw)];
    if (runtime == RTK_Boxed) {
        return FormatDebugBoxed(m_structHeap[static_cast<size_t>(raw)]);
    }
    return FormatDebugRefShort(raw);
}

//List/Dict elements (and map keys/values) are uniformly heap idxs.
std::string VmExecutor::FormatDebugElementHeap(int32_t heapIdx) const {
    if (heapIdx <= 0
        || static_cast<size_t>(heapIdx) >= m_structHeap.size())
        return "null";
    if (m_slotKinds[static_cast<size_t>(heapIdx)] == RTK_Boxed)
        return FormatDebugBoxed(m_structHeap[static_cast<size_t>(heapIdx)]);
    return FormatDebugRefShort(heapIdx);
}

//Short tag for a nested reference: `<Point>` / `<int[3]>` / `Func`.
std::string VmExecutor::FormatDebugRefShort(int32_t heapIdx) const {
    if (heapIdx <= 0
        || static_cast<size_t>(heapIdx) >= m_structHeap.size())
        return "null";
    const auto& slot = m_structHeap[static_cast<size_t>(heapIdx)];
    switch (m_slotKinds[static_cast<size_t>(heapIdx)]) {
    case RTK_Class: {
        int32_t classIdx = slot[0];
        if (classIdx == m_listClassIdx) return kBuiltinListTypeName;
        if (classIdx == m_dictClassIdx) return kBuiltinDictTypeName;
        if (m_currModule
            && classIdx >= 0
            && static_cast<size_t>(classIdx) < m_currModule->classes.size())
            return "<" + LeafNameOfKey(m_currModule->classes[
                static_cast<size_t>(classIdx)].name) + ">";
        return "<object>";
    }
    case RTK_Struct: {
        uint16_t structIdx = m_slotStructIdx[static_cast<size_t>(heapIdx)];
        if (m_currModule
            && structIdx < m_currModule->structs.size())
            return "<" + LeafNameOfKey(
                m_currModule->structs[structIdx].name) + ">";
        return "<struct>";
    }
    case RTK_Array: {
        uint16_t arrayTypeIdx = static_cast<uint16_t>(slot[1]);
        int32_t length = slot[3];  //stage-2 header: elemCount
        uint8_t elemKind = RTK_Int32;
        if (m_currModule
            && arrayTypeIdx < m_currModule->arrayTypes.size())
            elemKind = m_currModule->arrayTypes[arrayTypeIdx].elemKind;
        return std::string("<") + DebugKindName(elemKind) + "["
            + std::to_string(length) + "]>";
    }
    case RTK_Boxed:
        return FormatDebugBoxed(slot);
    case RTK_Func:
        return "Func";
    case RTK_ArrayView:
        //v0.12.7 Task 13: rank-notation short tag (the full display in
        //VmExecutorDebugArray.cpp shows dims/strides/offset).
        return DebugViewShortTag(slot);
    default:
        return "<unknown>";
    }
}

} // namespace nlang
