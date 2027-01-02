#pragma once
#include "ArrayGoals.h"
#include "StringListGoals.h"
#include "MutexGoals.h"
#include "FieldMapGoals.h"
#include <algorithm>
#include <nlang/compiler/TranslationUnit.h>
#include <nlang/compiler/ScriptLocation.h>
#include "builder/BindingTable.h"
#include "builder/ModuleRegistry.h"
#include <nlang/core/Intrinsics.h>

namespace nlang::verification::generation {

// Mirror the free-function arm of VmBackend::StampIntrinsicChannel. A
// declaration spelling alone never identifies a scheduler intrinsic.
inline std::string SuspensionSymbol(const ModuleRegistry& registry, SnInvokeExpr& call)
{
    auto* fn = call.Callee();
    if (!fn || call.CalleeExpr()) Reject(call, "indirect scheduler target");
    if (!fn->ContainFlags(NF_Native)) Reject(call, "not a native scheduler operation");
    if (fn->ContainFlags(NF_Ref) || fn->IsGenericDeclaration())
        Reject(call, "unsupported scheduler signature");
    if (fn->Body()) Reject(call, "scheduler declaration has a body");
    if (!dynamic_cast<const SnNamespace*>(fn->Parent())) Reject(call, "scheduler method");
    if (!fn->Contracts().empty()) Reject(call, "unexpected scheduler contract");
    if (fn->EvalDataType() && fn->EvalDataType()->Kind() != NK_Void)
        Reject(call, "scheduler result must be void");
    const auto owner = registry.OwnerOfContext(*fn);
    if (owner == ModuleRegistry::NO_OWNER || registry.ModulePathOf(owner) != "thread" ||
        !IsStampedBindingPackage("thread"))
        Reject(call, "untrusted native module or missing scheduler binding");
    const auto symbol = "thread." + fn->Name();
    const auto binding = LookupIntrinsicId("thread", symbol);
    auto& args = call.Params();
    if (binding == INTR_Thread_Yield && fn->Params().size() == 0 && args.begin() == args.end())
        return symbol;
    if (binding != INTR_Thread_Sleep || fn->Params().size() != 1 || args.begin() == args.end())
        Reject(call, "unmodeled native call or lock protocol");
    auto& formal = *fn->Params().begin();
    auto pos = args.begin();
    auto* ms = dynamic_cast<SnLiteralExpr*>(&*pos);
    if (!formal.EvalDataType() || formal.EvalDataType()->Kind() != NK_Int32 ||
        formal.ContainFlags(NF_Ref) || formal.IsArrayType() || ++pos != args.end() ||
        !ms || ms->Value().Type()->Kind() != NK_Int32 || ms->Value().Data().m_Int < 0)
        Reject(call, "thread.sleep requires a nonnegative int literal");
    return symbol;
}

inline bool HasReceiverFields(const State& state)
{
    return std::any_of(state.current.begin(), state.current.end(), [](const auto& binding) {
        return binding.first->Kind() == NK_ClassField;
    });
}

// Keep history and local copies intact. All receiver aliases share a field
// key, so they will resolve to the same new value after interference.
template<class G>
void RefreshReceiver(G& g, State& state, const SyntaxNode& site, const char* suffix,
                     BoundaryAssumption* event = nullptr, bool lockTransition = false)
{
    RefreshElements(g, state, event);
    if (state.held && event && !lockTransition) {
        event->heldMutex = "this." + state.guard->Name();
        return;
    }
    for (auto& [field, id] : state.current) {
        if (field->Kind() != NK_ClassField) continue;
        auto name = "this." + field->Name();
        if (event) event->invalidated.push_back(name);
        id = Input(g, site, g.plan.terms.at(id).type, name + suffix);
    }
    if (event) std::sort(event->invalidated.begin(), event->invalidated.end());
}

template<class G>
void Suspend(G& g, State& state, SnInvokeExpr& call)
{
    if (!g.limits.nvm || g.loop || state.constructing || (g.handler && !state.held) || (state.guard && !g.arrays.empty()) || !g.expanding.empty())
        Reject(call, "native boundary requires explicit NVM assumptions and isolated scalar state");
    BoundaryAssumption event{Source(call), SuspensionSymbol(*g.limits.nvm, call), {}};
    RefreshReceiver(g, state, call, "@resume", &event);
    g.plan.boundaries.push_back(std::move(event));
}

// Permit only an entire statement or a local bool assignment. A nested
// expression might never be evaluated, so Read must remain effect-free.
template<class G>
std::optional<TermId> IoInput(G& g, State& state, SnExpression& expr)
{
    if (!g.limits.ioHasInput) return {};
    auto* member = dynamic_cast<SnMemberExpr*>(&expr);
    if (!member) return {};
    auto* outer = dynamic_cast<SnIdentifierExpr*>(member->Outer());
    auto* call = dynamic_cast<SnInvokeExpr*>(member->Inner());
    if (!outer || outer->Name() != "io" || !call) return {};
    auto* fn = call->Callee();
    if (!fn || fn->Name() != "hasInput") return {};
    if (!g.limits.nvm || g.loop || state.constructing || (g.handler && !state.held) || (state.guard && !g.arrays.empty()) || !g.expanding.empty())
        Reject(expr, "io.hasInput requires isolated scalar state");
    if ((outer->Field() && outer->Field()->Kind() != NK_Namespace) ||
        call->CalleeExpr() || !fn->ContainFlags(NF_Native) || fn->ContainFlags(NF_Ref) ||
        fn->IsGenericDeclaration() || fn->Body() || !fn->Contracts().empty() ||
        !dynamic_cast<const SnNamespace*>(fn->Parent()) || fn->Params().size() ||
        call->Params().begin() != call->Params().end() ||
        !fn->EvalDataType() || fn->EvalDataType()->Kind() != NK_Bool)
        Reject(expr, "unexpected io.hasInput declaration");
    const auto& registry = *g.limits.nvm;
    const auto owner = registry.OwnerOfContext(*fn);
    if (owner == ModuleRegistry::NO_OWNER || registry.ModulePathOf(owner) != "io" ||
        !(registry.IsExternal(owner) || registry.IsLibraryModule(owner)))
        Reject(expr, "io.hasInput requires the standard io module");
    auto* loc = dynamic_cast<const ScriptLocation*>(outer->Location());
    bool imported = false;
    if (loc && loc->m_pTransUnit)
        for (const auto& spec : loc->m_pTransUnit->Imports())
            if (!spec.wildcard && spec.DottedName() == "io") imported = true;
    if (!imported) Reject(expr, "io.hasInput requires an explicit io import");

    BoundaryAssumption event{Source(*call), "io.hasInput", {}};
    RefreshReceiver(g, state, *call, "@resume", &event);
    g.plan.boundaries.push_back(std::move(event));
    return Input(g, *call, NK_Bool, "io.hasInput@result");
}

template<class G>
void CallStatement(G& g, State& state, SnInvokeStmt& stmt)
{
    auto* expr = stmt.Expr();
    if (expr && IoInput(g, state, *expr)) return;
    if (auto* member = dynamic_cast<SnMemberExpr*>(expr)) {
        //v0.16.34 sec4: the add face on a created list advances its
        //length row; other member statements stay unmodeled below.
        if (ListAddFace(g, state, *member)) return;
        if (auto* op = MutexOperation(state, *member)) {
            BoundaryAssumption event{Source(*op), "concurrent.Mutex." + op->Callee()->Name(), {}};
            // Both acquisition and release invalidate all previous observations.
            RefreshReceiver(g, state, *op, "@mutex", &event, true);
            g.plan.boundaries.push_back(std::move(event));
            return;
        }
        auto* outer = dynamic_cast<SnIdentifierExpr*>(member->Outer());
        if (!outer || outer->Name() != "thread" ||
            (outer->Field() && outer->Field()->Kind() != NK_Namespace))
            Reject(stmt, "unmodeled native, receiver call or lock protocol");
        auto* call = dynamic_cast<SnInvokeExpr*>(member->Inner());
        if (!call) Reject(stmt, "indirect scheduler call");
        return Suspend(g, state, *call);
    }
    auto* call = dynamic_cast<SnInvokeExpr*>(expr);
    if (!call) Reject(stmt, "indirect call");
    if (call->Callee() && call->Callee()->ContainFlags(NF_Native))
        return Suspend(g, state, *call);
    g.Invoke(state, *call);
}

} // namespace nlang::verification::generation
