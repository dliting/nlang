/*---
DebugSessionController.cpp — session state extracted from ndb's v0.4.0
CLI DebugSession: breakpoint table, line/pc resolution and the step-depth
state machine now serve every front end. Behavior contract: the dbg_*
e2e set runs the CLI adapter over this code unchanged.
---*/

#include "DebugSessionController.h"
#include <nlang/core/LineTable.h>
#include "nlang/core/CompiledModule.h"
#include <algorithm>
#include <cctype>
#include <stdexcept>

namespace nlang {

namespace {

//Does a function's recorded source match the user's file spec? The
//spec may be a full path or a suffix like "mathutil.n".
bool SourceFileMatches(const std::string& sourceFile,
    const std::string& fileSpec) {
    if (sourceFile.empty() || fileSpec.empty()) return false;
    std::string sf = DebugSessionController::NormalizePath(sourceFile);
    std::string spec = DebugSessionController::NormalizePath(fileSpec);
    if (sf == spec) return true;
    return sf.size() > spec.size()
        && sf.compare(sf.size() - spec.size(), spec.size(), spec) == 0
        && sf[sf.size() - spec.size() - 1] == '/';
}

//Set-time report label: "main (file.n:9)" — the name is the table key,
//so since phase 5 a project free function shows as "<package>.main".
std::string LabelOf(const CompiledFunction& func, int line) {
    return DebugSessionController::LocationLabel(func.name,
        DebugSessionController::ShownFile(func.sourceFile),
        static_cast<unsigned>(line));
}

} // namespace

// --- shared path/location formatting ---

//Both separators: FilePath() records as-compiled (Windows backslashes),
//user input may use either.
std::string DebugSessionController::Basename(const std::string& path) {
    size_t pos = path.find_last_of("/\\");
    return pos == std::string::npos ? path : path.substr(pos + 1);
}

//Normalize for matching: forward slashes + lowercase (Windows paths
//are case-insensitive).
std::string DebugSessionController::NormalizePath(const std::string& p) {
    std::string s;
    s.reserve(p.size());
    for (char c : p) {
        s += (c == '\\') ? '/'
            : static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

std::string DebugSessionController::ShownFile(
    const std::string& sourceFile) {
    return sourceFile.empty() ? std::string("?")
                              : Basename(sourceFile);
}

std::string DebugSessionController::LocationLabel(
    const std::string& funcName, const std::string& shownFile,
    unsigned line) {
    return funcName + " (" + shownFile + ":" + std::to_string(line)
        + ")";
}

// --- display filter ---

bool DebugSessionController::IsHiddenLocalName(const std::string& name) {
    //The receiver slot is user-visible state: a method frame often has
    //NO other local, and hiding `__this` left such frames' locals query
    //empty (an IDE variables pane showing nothing at all). DisplayName
    //renders it as `this`; every other synthesized `__`/`$` local stays
    //internal.
    if (name == "__this")
        return false;
    if (name.size() >= 2 && name[0] == '_' && name[1] == '_')
        return true;
    if (!name.empty() && name[0] == '$')
        return true;
    return false;
}

std::string DebugSessionController::DisplayName(const std::string& name) {
    if (name == "__this") return "this";
    return name;
}

// --- construction ---

DebugSessionController::DebugSessionController(
    const CompiledModule& module, IDebugFrontEnd& frontEnd)
    : m_module(module), m_frontEnd(frontEnd)
{
}

// --- breakpoint table ---
//K7: every accessor locks — concurrent carriers scan the table from
//their statement checkpoints (OnStatement) while the active window's
//pump may edit it (ndb `b`/`d` mid-freeze).

int DebugSessionController::AddBreakpoint(const std::string& file, int line,
    bool exactFile) {
    if (line <= 0)
        return 0;   //source lines are 1-based: nothing can bind
    std::lock_guard<std::mutex> lk(m_stateMutex);
    //Table key: one id per (normalized file, line).
    const std::string key = NormalizePath(file);
    for (const auto& bp : m_breakpoints)
        if (bp.line == line && bp.key == key)
            return bp.id;

    //Every function whose recorded source matches contributes ALL of
    //the line's statement positions: a line may hold several —
    //consecutive (multi-declarators, one-line if/else arms) or
    //non-adjacent (try/finally compiles each finally-body statement
    //twice) — and every position is a real execution path
    //(LineTableOffsetsForLine keeps every numbered record, no dedup).
    Breakpoint bp;
    for (size_t i = 0; i < m_module.functions.size(); ++i) {
        const auto& func = m_module.functions[i];
        bool match = exactFile
            ? NormalizePath(func.sourceFile) == key
            : SourceFileMatches(func.sourceFile, file);
        if (!match) continue;
        for (uint32_t off : LineTableOffsetsForLine(func.lineTable,
                                                    static_cast<uint32_t>(line))) {
            if (bp.anchors.empty()) {
                bp.label = LabelOf(func, line);
                bp.file = func.sourceFile;
            }
            bp.anchors.push_back({static_cast<uint16_t>(i),
                                  static_cast<uint16_t>(off)});
        }
    }
    if (bp.anchors.empty())
        return 0;   //unbound: no statement position on that line
    bp.id = m_nextBreakpointId++;
    bp.key = key;
    bp.line = line;
    bp.posLine = line;
    m_breakpoints.push_back(std::move(bp));
    return m_breakpoints.back().id;
}

int DebugSessionController::AddFunctionBreakpoint(
    const std::string& funcName) {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    //Table key: one id per function name (identifiers are case-sensitive,
    //so the raw name is the key). Line bps always carry line > 0, so the
    //two key spaces cannot collide. funcName is matched against table
    //keys verbatim: since phase 5 a project free function is keyed
    //"<package>.<name>" (methods stay bare) — no short-name aliasing.
    for (const auto& bp : m_breakpoints)
        if (bp.line == 0 && bp.key == funcName)
            return bp.id;

    //One id covers every same-named function's first statement — its
    //first numbered line-table record.
    Breakpoint bp;
    for (size_t i = 0; i < m_module.functions.size(); ++i) {
        const auto& func = m_module.functions[i];
        if (func.name != funcName) continue;
        const LineTableEntry* first = nullptr;
        for (const LineTableEntry& e : func.lineTable)
            if (e.line != 0) { first = &e; break; }
        if (!first) continue;   //no statements: would never hit
        if (bp.anchors.empty()) {
            bp.label = LabelOf(func, static_cast<int>(first->line));
            bp.file = func.sourceFile;
            bp.posLine = static_cast<int>(first->line);
        }
        bp.anchors.push_back({static_cast<uint16_t>(i),
                              static_cast<uint16_t>(first->pc)});
    }
    if (bp.anchors.empty())
        return 0;
    bp.id = m_nextBreakpointId++;
    bp.key = funcName;
    m_breakpoints.push_back(std::move(bp));
    return m_breakpoints.back().id;
}

bool DebugSessionController::DeleteBreakpoint(int id) {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    auto it = std::find_if(m_breakpoints.begin(), m_breakpoints.end(),
        [&](const Breakpoint& bp) { return bp.id == id; });
    if (it == m_breakpoints.end())
        return false;
    m_breakpoints.erase(it);
    return true;
}

void DebugSessionController::SetBreakOnThrow(bool on) {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    m_breakOnThrow = on;
}

// --- frozen window discipline ---

void DebugSessionController::RequireFrozenWindow(const char* who) const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    if (!m_pView)
        throw std::logic_error(std::string(who)
            + " outside the frozen window (OnStopped..WaitUntilResume)");
}

void DebugSessionController::Continue() {
    RequireFrozenWindow("Continue");
    std::lock_guard<std::mutex> lk(m_stateMutex);
    m_mode = RunMode::Continue;
    m_stepFocusContext = -1;   //release the exclusive-dispatch focus
}

void DebugSessionController::SetStepTargetContext(int contextId) {
    RequireFrozenWindow("SetStepTargetContext");
    std::lock_guard<std::mutex> lk(m_stateMutex);
    m_selectedContextId = contextId;
}

void DebugSessionController::StepInto() {
    RequireFrozenWindow("StepInto");
    std::lock_guard<std::mutex> lk(m_stateMutex);
    m_mode = RunMode::StepInto;
    m_stepFocusContext = m_selectedContextId;
}

//StepOver/StepOut arm the mode atomically with the captured depth
//baseline, but the depth QUERY runs outside the state lock: view
//queries take the global lock, and the state mutex must never be held
//across it (leaf discipline). Reading the baseline first is safe — the
//old mode is still armed while querying, so no checkpoint can act on a
//half-updated StepOver.
void DebugSessionController::StepOver() {
    RequireFrozenWindow("StepOver");
    int selected;
    IVmDebugView* view;
    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        selected = m_selectedContextId;
        view = m_pView;
    }
    //The depth baseline belongs to the context being stepped: a selected
    //context other than the stopped one must be measured in its own
    //frames (parked frames are enumerable — K4).
    const size_t depth = view->FrameCount(selected);
    std::lock_guard<std::mutex> lk(m_stateMutex);
    m_mode = RunMode::StepOver;
    m_stepFocusContext = selected;
    m_stepDepth = depth;
}

void DebugSessionController::StepOut() {
    RequireFrozenWindow("StepOut");
    int selected;
    IVmDebugView* view;
    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        selected = m_selectedContextId;
        view = m_pView;
    }
    const size_t depth = view->FrameCount(selected);
    std::lock_guard<std::mutex> lk(m_stateMutex);
    m_mode = RunMode::StepOut;
    m_stepFocusContext = selected;
    m_stepDepth = depth;
}

const IVmDebugView& DebugSessionController::View() const {
    RequireFrozenWindow("View");
    std::lock_guard<std::mutex> lk(m_stateMutex);
    return *m_pView;
}

std::vector<DebugSessionController::BreakpointRow>
DebugSessionController::BreakpointRows() const {
    std::lock_guard<std::mutex> lk(m_stateMutex);
    std::vector<BreakpointRow> rows;
    rows.reserve(m_breakpoints.size());
    for (const auto& bp : m_breakpoints)
        rows.push_back({bp.id, bp.label, bp.hits, bp.file, bp.posLine});
    return rows;
}

// --- IDebugHooks ---

//Step/initial stop decision for one statement checkpoint (K4): step
//modes stop only in the step focus. A RUNNABLE focus holds exclusive
//dispatch, so other contexts' statements never reach this state
//machine; a PARKED focus (K5: stepping a selected parked context)
//releases the others — their checkpoints DO arrive here and the focus
//filter rejects them until the parked context wakes. InitialStop stays
//unconditional (the run's first statement, before any focus exists).
bool DebugSessionController::ShouldStepStop(
    const DebugStopInfo& stop) const {
    switch (m_mode) {
    case RunMode::Continue:
        return false;
    case RunMode::InitialStop:
        return true;
    case RunMode::StepInto:
        return stop.contextId == m_stepFocusContext;
    case RunMode::StepOver:
        return stop.contextId == m_stepFocusContext
            && stop.depth <= m_stepDepth;
    case RunMode::StepOut:
        return stop.contextId == m_stepFocusContext
            && stop.depth < m_stepDepth;
    }
    return false;
}

void DebugSessionController::OnStatement(const DebugStopInfo& stop,
    IVmDebugView& view) {
    //K7: carriers checkpoint concurrently — the hit decision (scan +
    //hits bumps) is one locked step, so a pump-side DeleteBreakpoint
    //either lands before the decision (the hitter reports the withdrawn
    //breakpoint's id — the hit was already decided) or silences every
    //later checkpoint. No torn middle state exists. The scan collects
    //EVERY breakpoint at this position: a function bp and a line bp can
    //bind the same statement, and both must count the hit.
    const std::pair<uint16_t, uint16_t> anchor = {stop.funcIdx, stop.pc};
    std::vector<int> hitIds;
    bool stepStop = false;
    RunMode mode = RunMode::Continue;
    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        for (auto& bp : m_breakpoints) {
            if (std::find(bp.anchors.begin(), bp.anchors.end(), anchor)
                == bp.anchors.end())
                continue;
            bp.hits += 1;
            hitIds.push_back(bp.id);
        }
        if (hitIds.empty())
            stepStop = ShouldStepStop(stop);
        mode = m_mode;
    }
    //Breakpoints are global: any context hitting a position freezes the
    //run — including one interrupting an armed step (the front end's
    //next command re-targets the focus). breakpointId keeps the
    //smallest id (table order = id order).
    if (!hitIds.empty()) {
        StopInfo info{StopInfo::Reason::Breakpoint, stop.contextId,
                      hitIds.front(), stop.line, stop.funcIdx, stop.depth};
        info.breakpointIds = std::move(hitIds);
        Freeze(info, view);
        return;
    }
    if (stepStop) {
        const auto reason = (mode == RunMode::InitialStop)
            ? StopInfo::Reason::Initial
            : StopInfo::Reason::Step;
        Freeze(StopInfo{reason, stop.contextId, 0,
                        stop.line, stop.funcIdx, stop.depth}, view);
    }
}

void DebugSessionController::OnThrow(const DebugStopInfo& stop,
    IVmDebugView& view) {
    //`break on throw`: freeze at the throw site before unwinding starts —
    //the full NLang stack and locals are still alive here. Covers every
    //context (K4).
    bool breakOnThrow;
    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        breakOnThrow = m_breakOnThrow;
    }
    if (!breakOnThrow)
        return;
    StopInfo info{StopInfo::Reason::Throw, stop.contextId, 0,
                  stop.line, stop.funcIdx, stop.depth};
    info.exceptionHeapIdx = stop.exceptionHeapIdx;
    if (stop.exceptionHeapIdx > 0)
        info.asyncTrace = view.ExceptionAsyncTrace(stop.exceptionHeapIdx);
    Freeze(std::move(info), view);
}

//Announce the freeze, then block in the front end's pump until a resume
//command comes back (the front end calls the resume methods inside the
//window; WaitUntilResume returning resumes in place). A new stop
//re-targets the selection to the stopped context BEFORE OnStopped, so
//the window opens with view and step target pointing there (both front
//ends reset their own inspection selection in OnStopped — same instant).
//K7: the carrier parks (GC denominator exit + global-lock handoff) and
//the freeze SERIALIZES through the queue — the first hitter's window is
//active immediately; later hitters park and wait for the token (their
//context id), opening theirs when the active window closes. The parked
//holder pairs Enter/Exit inside this frame, so nested parks (a
//breakpoint inside a pump-driven evaluation) each restore their own.
void DebugSessionController::Freeze(const StopInfo& info,
    IVmDebugView& view) {
    GilHolder* parkedHolder = nullptr;
    view.EnterFreezePark(parkedHolder);
    {
        std::unique_lock<std::mutex> lk(m_stateMutex);
        if (m_frozenContextId < 0)
            m_frozenContextId = info.contextId;
        else
            m_freezeQueue.push_back(info.contextId);
        m_freezeQueueCv.wait(lk, [this, &info] {
            return m_frozenContextId == info.contextId;
        });
        m_selectedContextId = info.contextId;
        m_pView = &view;   //window opens
    }
    //The pump runs UNLOCKED: the front end calls back into the
    //controller throughout the window (resume commands, view queries,
    //breakpoint edits).
    m_frontEnd.OnStopped(info);   //front end must not throw (contract)
    m_frontEnd.WaitUntilResume();
    {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        m_pView = nullptr;   //window closes
        //Hand the token to the next queued freezer, if any.
        if (!m_freezeQueue.empty()) {
            m_frozenContextId = m_freezeQueue.front();
            m_freezeQueue.pop_front();
        } else {
            m_frozenContextId = -1;
        }
        m_freezeQueueCv.notify_all();
    }
    view.ExitFreezePark(parkedHolder);
}

} // namespace nlang
