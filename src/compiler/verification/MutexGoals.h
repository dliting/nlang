/*---
    A closed receiver has one private, non-reentrant standard Mutex.
    The class gate verifies every writer, including private methods.
---*/
#pragma once
#include "ArrayGoals.h"
#include "builder/ModuleRegistry.h"

namespace nlang::verification::generation {
template<class G>
void MutexReceiver(G& g, State& state, const SnClassDecl& owner)
{
    if (!g.limits.nvm) return;
    for (auto& field : owner.Members()) {
        if (field.Kind() != NK_ClassField || !field.EvalDataType() ||
            field.EvalDataType()->Name() != "Mutex") continue;
        auto& registry = *g.limits.nvm;
        auto module = registry.OwnerOfContext(*field.EvalDataType());
        if (state.guard || module == ModuleRegistry::NO_OWNER ||
            registry.ModulePathOf(module) != "concurrent" ||
            !(registry.IsExternal(module) || registry.IsLibraryModule(module)))
            Reject(field, "expected one standard concurrent.Mutex");
        state.guard = &field;
    }
    if (!state.guard) return;
    if (owner.Invariants().empty() || (owner.SuperClass() && owner.SuperClass()->SuperClass()) ||
        !owner.ImplementsList().empty() || g.function.Parent() != &owner)
        Reject(owner, "mutex requires a closed class with an invariant");
    for (auto& member : owner.Members()) {
        if (member.Kind() == NK_Function && (member.ContainFlags(NF_Static) ||
            member.ContainFlags(NF_Native) || !static_cast<const SnFunction&>(member).Body()))
            Reject(member, "unverified mutex writer");
        if (member.Kind() != NK_ClassField) continue;
        if (member.AccessType() != FA_Private || member.ContainFlags(NF_Static) ||
            member.ContainFlags(NF_Ref) || member.IsArrayType() || !member.EvalDataType())
            Reject(member, "mutex requires private instance fields");
        auto type = member.EvalDataType()->Kind();
        if (&member != state.guard && type != NK_Bool && !PrimKindIsInteger(type))
            Reject(member, "mutex protects only scalar fields");
    }
    state.constructing = g.function.Name() == owner.Name();
}

inline void MutexExit(const State& state, const SyntaxNode& site)
{
    if (state.held) Reject(site, "mutex still held on exit");
    if (state.constructing && !state.initialized) Reject(site, "uninitialized mutex");
}

inline bool MutexWrite(State& state, const SnField* field, SnExpression& value, bool simple)
{
    if (!state.guard || !field || field->Kind() != NK_ClassField) return false;
    if (field == state.guard) {
        auto* call = dynamic_cast<SnInvokeExpr*>(&value);
        if (!simple || !state.constructing || state.initialized || !call ||
            !call->CtorClass() || call->CtorClass() != field->EvalDataType() ||
            call->Params().begin() != call->Params().end())
            Reject(value, "mutex must be constructed exactly once");
        state.initialized = true;
        return true;
    }
    if (!state.constructing && !state.held) Reject(value, "unprotected field write");
    return false;
}

// Only the exact field is a valid capability. Local lock aliases are excluded.
inline SnInvokeExpr* MutexOperation(State& state, SnMemberExpr& member)
{
    if (!state.guard) return nullptr;
    auto* id = dynamic_cast<SnIdentifierExpr*>(member.Outer());
    if (!id || id->Field() != state.guard) return nullptr;
    auto* call = dynamic_cast<SnInvokeExpr*>(member.Inner());
    auto* fn = call ? call->Callee() : nullptr;
    if (state.constructing || !fn || fn->Parent() != state.guard->EvalDataType() ||
        !fn->ContainFlags(NF_Native) || call->CalleeExpr() || fn->Params().size() ||
        call->Params().begin() != call->Params().end() ||
        (fn->Name() != "lock" && fn->Name() != "unlock"))
        Reject(member, "unsupported mutex operation");
    const bool lock = fn->Name() == "lock";
    if (state.held == lock) Reject(member, "unbalanced or recursive mutex operation");
    state.held = lock;
    return call;
}
} // namespace nlang::verification::generation
