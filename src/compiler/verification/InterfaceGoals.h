#pragma once
#include "MutexGoals.h"
#include "ContractPair.h"
#include "LoopGoals.h"
#include <nlang/compiler/ContractPurity.h>

namespace nlang::verification::generation {

//v0.16.34 sec2: a contract call computes its value — the clause checker
//bound the callee through the shared purity judgment; here the body is
//inlined with formals bound to the caller's argument terms, seeing no
//caller locals (the same isolation the trusted-face clauses get).
template<class G>
TermId PureContractCall(G& g, State& state, SnInvokeExpr& call,
                        SnFunction& pure, Domain domain)
{
    if (!IsPureExpressionFunction(pure))
        Reject(call, "contract call target is not a pure expression function");
    //The self-provable gate is the session's own proof of the helper; a
    //standalone plan generation (no session) skips it.
    if (g.calls && !g.calls->Check(pure))
        Reject(call, "contract call target is not provable");
    if (!g.expanding.insert(&pure).second)
        Reject(call, "recursive contract call");
    auto formal = pure.Params().begin();
    Store locals;
    for (auto& arg : call.Params()) {
        if (formal == pure.Params().end() || arg.Kind() == NK_NamedArgExpr)
            Reject(call, "unsupported contract call argument");
        locals[&*formal] = g.Read(state, arg, domain);
        ++formal;
    }
    if (formal != pure.Params().end()) Reject(call, "missing contract call arguments");
    auto* result = static_cast<SnReturnStmt&>(*pure.Body()->Statements().begin()).Result();
    state.current.swap(locals);
    auto value = g.Read(state, *result, domain);
    state.current.swap(locals);
    g.expanding.erase(&pure);
    return value;
}

template<class G>
Clauses Contract(G& g, const SnFunction& fn, TermId result, bool positional = false)
{
    State state;
    std::size_t index = 0;
    for (const auto& param : fn.Params()) {
        if (param.ContainFlags(NF_Ref))
            Reject(param, "incompatible argument signature");
        //v0.16.34 sec1: an array param occupies present + one input per
        //dimension (DeclareArray); clauses cannot name it as a scalar, so
        //nothing binds into the clause scope. Rank drift still fails the
        //walk against the baseline's input list.
        if (param.IsArrayType()) {
            auto* type = dynamic_cast<SnArrayTypeExpr*>(param.Type());
            if (!type || type->Rank() < 1 || type->Rank() > 2)
                Reject(param, "incompatible argument signature");
            index += 1 + type->Rank();
            if (index > g.plan.inputs.size())
                Reject(param, "incompatible argument signature");
            continue;
        }
        if (index >= g.plan.inputs.size())
            Reject(param, "incompatible argument signature");
        const auto id = g.plan.inputs[index++];
        if (g.plan.terms[id].type != Scalar(param, param.EvalDataType()) ||
            (!positional && std::get<Symbol>(g.plan.terms[id].expression).name != param.Name()))
            Reject(param, "changed argument type or name");
        state.current.emplace(&param, id);
    }
    if (index != g.plan.inputs.size()) Reject(fn, "changed argument count");
    state.current.emplace(&fn, result);
    Clauses clauses;
    for (const auto& clause : fn.Contracts()) {
        if (clause->AssertionMode() == SnAssertStmt::Mode::Decreases) continue;
        auto& ids = clause->AssertionMode() == SnAssertStmt::Mode::Requires ?
            clauses.requiresIds : clauses.ensuresIds;
        ids.push_back(g.Read(state, *clause->Cond(), Domain::Mathematical));
    }
    return clauses;
}

template<class G>
void BindInterface(G& g, State& state, const SnFunction& spec)
{
    if (Scalar(spec, spec.EvalDataType()) != Scalar(g.function, g.function.EvalDataType()))
        Reject(spec, "interface result type mismatch");
    size_t i = 0;
    for (auto& param : spec.Params()) {
        if (param.IsArrayType() || param.ContainFlags(NF_Ref) || i >= g.plan.inputs.size())
            Reject(param, "unsupported interface signature");
        const auto id = g.plan.inputs[i++];
        if (Scalar(param, param.EvalDataType()) != g.plan.terms.at(id).type)
            Reject(param, "interface argument type mismatch");
        state.current.emplace(&param, id);
    }
    if (i != g.plan.inputs.size()) Reject(spec, "interface argument count mismatch");
}
inline bool IsReceiver(SnExpression& expr, const State* state)
{
    if (expr.Kind() == NK_ThisExpr) return true;
    if (!state || expr.Kind() != NK_IdentifierExpr) return false;
    auto it = state->receiverAliases.find(static_cast<SnIdentifierExpr&>(expr).Field());
    return it != state->receiverAliases.end() && it->second;
}

inline bool BindAlias(State& state, const SnField* field, SnExpression& value)
{
    auto it = state.receiverAliases.find(field);
    if (it == state.receiverAliases.end()) return false;
    if (!IsReceiver(value, &state)) Reject(value, "unresolved receiver alias");
    it->second = true;
    return true;
}

inline const SnField* ReceiverField(SnMemberExpr& expr, const State* state = nullptr)
{
    auto* field = expr.Inner()->Field();
    if (!IsReceiver(*expr.Outer(), state) || expr.Inner()->Kind() != NK_IdentifierExpr ||
        !field || field->Kind() != NK_ClassField || field->ContainFlags(NF_Static) ||
        field->IsArrayType() || field->ContainFlags(NF_Ref))
        Reject(expr, "expected a scalar receiver field");
    return field;
}

inline const SnField* AssignedField(SnExpression& expr, const State* receiver)
{
    if (expr.Kind() == NK_IdentifierExpr) return static_cast<SnIdentifierExpr&>(expr).Field();
    if (receiver && expr.Kind() == NK_MemberExpr)
        return ReceiverField(static_cast<SnMemberExpr&>(expr), receiver);
    Reject(expr, "assignment requires a scalar variable");
}

inline void RestoreParameters(State& state, const Store& entry)
{
    //v0.16.34 sec1: a reference formal is no copy — the caller observes
    //its final version, so the entry-value restore skips it.
    for (const auto& binding : entry)
        if (binding.first->Kind() != NK_ClassField && !binding.first->ContainFlags(NF_Ref))
            state.current[binding.first] = binding.second;
}

inline void CheckGetter(SnExpression& expr)
{
    if (expr.Kind() == NK_MemberExpr) {
        ReceiverField(static_cast<SnMemberExpr&>(expr));
        return;
    }
    if (expr.Kind() == NK_LiteralExpr) return;
    if (expr.Kind() != NK_BinaryExpr) Reject(expr, "observation must be a read-only expression");
    auto& binary = static_cast<SnBinaryExpr&>(expr);
    if (binary.Op() != Op::OP_Add && binary.Op() != Op::OP_Sub)
        Reject(expr, "unsupported observation operator");
    CheckGetter(*binary.Left());
    CheckGetter(*binary.Right());
}

template<class G>
TermId Observe(G& g, State& state, SnInvokeExpr& call)
{
    auto* owner = g.receiver ? g.receiver : dynamic_cast<const SnClassDecl*>(g.function.Parent());
    if (!g.inherited || !owner) Reject(call, "observation requires a closed implementation");
    const bool old = call.CalleeName() == "old";
    auto& target = old ? static_cast<SnInvokeExpr&>(*call.Params().begin()) : call;
    auto* method = owner->FindDispatchWinner(target.CalleeName());
    if (!method || !method->Body() || method->ContainFlags(NF_Ref))
        Reject(call, "unavailable observation");
    auto& statements = method->Body()->Statements();
    auto it = statements.begin();
    if (it == statements.end() || it->Kind() != NK_ReturnStmt)
        Reject(call, "observation must be a read-only field getter");
    auto* value = static_cast<SnReturnStmt&>(*it).Result();
    if (++it != statements.end() || !value)
        Reject(call, "observation must return one read-only expression");
    CheckGetter(*value);
    State snapshot = state;
    if (old) snapshot.current = g.entry;
    auto id = g.Read(snapshot, *value, Domain::Machine);
    auto type = g.plan.terms.at(id).type;
    if (Scalar(call, method->EvalDataType()) != type) Reject(call, "observation conversion");
    return type == NK_Bool ? id : g.Add(call, type, Domain::Mathematical, Conversion{id});
}

template<class G>
void ReceiverInputs(G& g, State& state)
{
    auto* owner = g.receiver ? g.receiver : dynamic_cast<const SnClassDecl*>(g.function.Parent());
    if (!owner) Reject(g.function, "missing receiver class");
    MutexReceiver(g, state, *owner);
    const bool constructor = owner->Name() == g.function.Name();
    for (auto* cls = owner; cls; cls = cls->SuperClass()) {
        for (const auto& field : cls->Members()) {
            if (field.Kind() != NK_ClassField || field.ContainFlags(NF_Static) || field.IsArrayType()
                || field.ContainFlags(NF_Ref) || !field.EvalDataType()) continue;
            auto type = field.EvalDataType()->Kind();
            if (type != NK_Bool && !PrimKindIsInteger(type)) continue;
            auto id = Input(g, field, type, "this." + field.Name());
            state.current[&field] = id;
            if (constructor) {
                auto zero = g.Add(field, type, Domain::Machine, Literal{"0"});
                state.definitions.push_back({id, zero});
            }
        }
    }
}

template<class G>
void Invariants(G& g, State& state, bool entering)
{
    if (!g.inherited) return;
    auto* owner = g.receiver ? g.receiver : dynamic_cast<const SnClassDecl*>(g.function.Parent());
    if (!owner || (entering && g.function.Name() == owner->Name())) return;
    for (auto* cls = owner; cls; cls = cls->SuperClass()) {
        for (auto& clause : cls->Invariants()) {
            auto pred = g.Read(state, *clause->Cond(), Domain::Mathematical);
            if (entering) g.plan.preconditions.push_back({Source(*clause), pred});
            else g.GoalAt(state, GoalKind::ClassInvariant, *clause, pred);
        }
    }
}
} // namespace nlang::verification::generation
