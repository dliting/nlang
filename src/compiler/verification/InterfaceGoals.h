#pragma once
#include "ContractPair.h"
#include "LoopGoals.h"

namespace nlang::verification::generation {
template<class G>
Clauses Contract(G& g, const SnFunction& fn, TermId result, bool positional = false)
{
    State state;
    std::size_t index = 0;
    for (const auto& param : fn.Params()) {
        if (index >= g.plan.inputs.size() || param.ContainFlags(NF_Ref) || param.IsArrayType())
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
inline const SnField* ReceiverField(SnMemberExpr& expr)
{
    auto* field = expr.Inner()->Field();
    if (expr.Outer()->Kind() != NK_ThisExpr || expr.Inner()->Kind() != NK_IdentifierExpr ||
        !field || field->Kind() != NK_ClassField || field->ContainFlags(NF_Static) ||
        field->IsArrayType() || field->ContainFlags(NF_Ref))
        Reject(expr, "expected a scalar receiver field");
    return field;
}

inline const SnField* AssignedField(SnExpression& expr, bool receiver)
{
    if (expr.Kind() == NK_IdentifierExpr) return static_cast<SnIdentifierExpr&>(expr).Field();
    if (receiver && expr.Kind() == NK_MemberExpr)
        return ReceiverField(static_cast<SnMemberExpr&>(expr));
    Reject(expr, "assignment requires a scalar variable");
}

inline void RestoreParameters(State& state, const Store& entry)
{
    for (const auto& binding : entry)
        if (binding.first->Kind() != NK_ClassField) state.current[binding.first] = binding.second;
}

template<class G>
TermId Observe(G& g, State& state, SnInvokeExpr& call)
{
    auto* owner = dynamic_cast<const SnClassDecl*>(g.function.Parent());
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
    if (++it != statements.end() || !value || value->Kind() != NK_MemberExpr)
        Reject(call, "observation must return a single field");
    auto* field = ReceiverField(static_cast<SnMemberExpr&>(*value));
    const auto& store = old ? g.entry : state.current;
    auto found = store.find(field);
    if (found == store.end()) Reject(call, "unknown observation field");
    auto type = g.plan.terms.at(found->second).type;
    if (Scalar(call, method->EvalDataType()) != type) Reject(call, "observation conversion");
    return type == NK_Bool ? found->second :
        g.Add(call, type, Domain::Mathematical, Conversion{found->second});
}

template<class G>
void ReceiverInputs(G& g, State& state)
{
    auto* owner = dynamic_cast<const SnClassDecl*>(g.function.Parent());
    if (!owner) Reject(g.function, "missing receiver class");
    for (const auto& field : owner->Members()) {
        if (field.Kind() != NK_ClassField || field.ContainFlags(NF_Static) || field.IsArrayType()
            || field.ContainFlags(NF_Ref) || !field.EvalDataType()) continue;
        auto type = field.EvalDataType()->Kind();
        if (type == NK_Bool || PrimKindIsInteger(type))
            state.current[&field] = Input(g, field, type, "this." + field.Name());
    }
}
} // namespace nlang::verification::generation
