#pragma once
#include "ArrayGoals.h"
#include <filesystem>

namespace nlang::verification::generation {
inline bool QualifiedCall(SnMemberExpr& member)
{
    auto* outer = dynamic_cast<SnIdentifierExpr*>(member.Outer());
    auto* call = dynamic_cast<SnInvokeExpr*>(member.Inner());
    if (!outer || !call || !call->Callee()) return false;
    if (outer->Field()) return outer->Field()->Kind() == NK_Namespace;
    // Source module qualifiers may have no field. Require an explicit import
    // and the resolved free function's defining unit to agree: a source
    // callee names its defining file (stem == qualifier). An artifact stub
    // has no source file to compare — its synthetic location is not a
    // ScriptLocation — so there the resolver's binding plus the explicit
    // import spec is the fact (v2.37: an imported pack face must reach the
    // trusted-call path exactly as a source-inline face does).
    auto* loc = dynamic_cast<const ScriptLocation*>(outer->Location());
    if (!loc || !loc->m_pTransUnit) return false;
    const auto file = Source(*call->Callee()).file;
    if (!file.empty()
        && std::filesystem::u8path(file).stem().u8string() != outer->Name())
        return false;
    for (const auto& spec : loc->m_pTransUnit->Imports())
        if (!spec.wildcard && spec.DottedName() == outer->Name()) return true;
    return false;
}

template<class G>
Store Arguments(G& g, State& state, SnInvokeExpr& call, SnFunction& fn)
{
    std::unordered_map<const SnExpression*, TermId> values;
    for (auto& arg : call.Params()) {
        //Formal bindings reference the payload of a named argument.
        auto* expr = arg.Kind() == NK_NamedArgExpr ?
            static_cast<SnNamedArgExpr&>(arg).Inner() : &arg;
        values.emplace(expr, g.Read(state, *expr));
    }
    Store args;
    if (call.Bindings().empty()) {
        auto pos = call.Params().begin();
        for (auto& formal : fn.Params()) {
            if (pos == call.Params().end()) Reject(call, "missing argument");
            args.emplace(&formal, values.at(&*pos));
            ++pos;
        }
    } else {
        for (const auto& binding : call.Bindings()) {
            auto value = values.find(binding.pCallerExpr);
            if (value == values.end()) Reject(call, "unsupported argument binding");
            args.emplace(binding.pFormal, value->second);
        }
    }
    if (args.size() != values.size()) Reject(call, "argument count mismatch");
    for (auto& formal : fn.Params()) {
        auto it = args.find(&formal);
        if (it == args.end() || g.plan.terms[it->second].type != Scalar(call, formal.EvalDataType()))
            Reject(call, "unsupported argument conversion");
    }
    return args;
}

inline bool FunctionValue(const SnField& field)
{
    auto* type = dynamic_cast<SnClassDecl*>(field.EvalDataType());
    return type && type->IsFuncType();
}

inline SnLambdaExpr* Closure(State& state, SnExpression& expr)
{
    if (expr.Kind() == NK_LambdaExpr) return static_cast<SnLambdaExpr*>(&expr);
    if (expr.Kind() == NK_IdentifierExpr) {
        auto it = state.callbacks.find(static_cast<SnIdentifierExpr&>(expr).Field());
        if (it != state.callbacks.end() && it->second) return it->second;
    }
    Reject(expr, "unknown callback target");
}

template<class G>
TermId InlineClosure(G& g, State& state, SnInvokeExpr& call, SnLambdaExpr& lambda)
{
    if (!lambda.ExprBody() || !g.expanding.insert(&lambda).second)
        Reject(call, "block or recursive closure is unsupported");
    auto it = lambda.ParamLocals().begin();
    auto locals = state.current;
    for (auto& arg : call.Params()) {
        if (it == lambda.ParamLocals().end() || arg.Kind() == NK_NamedArgExpr)
            Reject(call, "unsupported callback binding");
        auto id = g.Read(state, arg);
        if (g.plan.terms[id].type != Scalar(call, (*it)->EvalDataType()))
            Reject(call, "callback argument conversion");
        locals[it->get()] = id;
        ++it;
    }
    if (it != lambda.ParamLocals().end()) Reject(call, "missing callback arguments");
    state.current.swap(locals);
    auto value = g.Read(state, *lambda.ExprBody());
    state.current.swap(locals);
    g.expanding.erase(&lambda);
    if (g.plan.terms[value].type != Scalar(call, call.EvalDataType()))
        Reject(call, "callback result conversion");
    return value;
}

template<class G>
TermId InlineBody(G& g, State& state, SnInvokeExpr& call, SnFunction& fn)
{
    if (!fn.Contracts().empty() || !g.expanding.insert(&fn).second)
        Reject(call, "recursive or contracted higher-order call");
    auto& body = fn.Body()->Statements();
    auto stmt = body.begin();
    if (stmt == body.end() || stmt->Kind() != NK_ReturnStmt)
        Reject(call, "expected an expression return");
    auto* result = static_cast<SnReturnStmt&>(*stmt).Result();
    if (++stmt != body.end() || !result) Reject(call, "expected a single return");
    auto formals = fn.Params().begin();
    auto locals = state.current;
    auto callbacks = state.callbacks;
    for (auto& arg : call.Params()) {
        if (formals == fn.Params().end() || arg.Kind() == NK_NamedArgExpr || formals->ContainFlags(NF_Ref))
            Reject(call, "unsupported binding");
        if (FunctionValue(*formals)) callbacks[&*formals] = Closure(state, arg);
        else {
            auto id = g.Read(state, arg);
            if (!fn.IsGenericDeclaration() && g.plan.terms[id].type != Scalar(call, formals->EvalDataType()))
                Reject(call, "argument conversion");
            locals[&*formals] = id;
        }
        ++formals;
    }
    if (formals != fn.Params().end()) Reject(call, "missing arguments");
    state.current.swap(locals);
    state.callbacks.swap(callbacks);
    auto value = g.Read(state, *result);
    state.callbacks.swap(callbacks);
    state.current.swap(locals);
    g.expanding.erase(&fn);
    if (g.plan.terms[value].type != Scalar(call, call.EvalDataType()))
        Reject(call, "result conversion");
    return value;
}
} // namespace nlang::verification::generation
