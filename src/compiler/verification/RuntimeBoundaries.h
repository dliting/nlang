#pragma once
#include "ArrayGoals.h"
#include <algorithm>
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
                     BoundaryAssumption* event = nullptr)
{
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
    if (!g.limits.nvm || g.loop || g.handler || !g.arrays.empty() || !g.expanding.empty())
        Reject(call, "native boundary requires explicit NVM assumptions and isolated scalar state");
    BoundaryAssumption event{Source(call), SuspensionSymbol(*g.limits.nvm, call), {}};
    RefreshReceiver(g, state, call, "@resume", &event);
    g.plan.boundaries.push_back(std::move(event));
}

template<class G>
void CallStatement(G& g, State& state, SnInvokeStmt& stmt)
{
    auto* expr = stmt.Expr();
    if (auto* member = dynamic_cast<SnMemberExpr*>(expr)) {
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
