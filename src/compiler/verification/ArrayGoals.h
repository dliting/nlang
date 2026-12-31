#pragma once
#include "FaultModel.h"
#include <nlang/compiler/Verification.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/compiler/TranslationUnit.h>
#include <nlang/runtime/PrimitiveTypes.h>
#include <unordered_map>

namespace nlang::verification::generation {
using Op = SnBinaryExpr;
using Store = std::unordered_map<const SnField*, TermId>;
struct State {
    Store current;
    std::unordered_map<const SnField*, const SnField*> arrayAliases;
    std::unordered_map<TermId, TermId> contents;
    const SnField* guard = nullptr;
    bool held = false, constructing = false, initialized = false;
    std::unordered_map<const SnField*, SnLambdaExpr*> callbacks;
    std::unordered_map<const SnField*, bool> receiverAliases;
    std::vector<Decision> path;
    std::vector<Definition> definitions;
    // Set when an unsupported construct was reported on this path; every
    // later obligation is Unknown rather than solved from stale facts.
    bool tainted = false;
};
using States = std::vector<State>;

inline Site Source(const SyntaxNode& node)
{
    auto* loc = dynamic_cast<const ScriptLocation*>(node.Location());
    if (!loc) return {};
    return {loc->m_pTransUnit ? loc->m_pTransUnit->FilePath() : loc->m_sFileName,
        loc->m_nStartLine, loc->m_nStartCol, loc->m_nEndLine, loc->m_nEndCol};
}

[[noreturn]] inline void Reject(const SyntaxNode& node, const char* message,
                                const char* category = "unsupported_construct")
{
    throw Diagnostic{Source(node), message, category};
}

//The exit-path emitter (defined in ExitGoals.h): the array generators
//below fire faults through it so a fault inside a try reaches the
//handler model. Declared here — after State, whose type the signature
//needs — so the calls below resolve against this declaration instead of
//instantiation-time ADL; the WSL gate caught the missing edge in
//v0.16.32 because MSVC permissive lookup masked it.
template<class G>
void Fault(G&, State&, SyntaxNode& node, GoalKind kind,
           TermId predicate, FaultSource source);

inline NodeKind Scalar(const SyntaxNode& node, const SnField* type)
{
    if (!type || (type->Kind() != NK_Bool && !PrimKindIsInteger(type->Kind())))
        Reject(node, "expected a bound integer or bool", "unbound_scalar");
    return type->Kind();
}

template<class G>
TermId Constant(G& g, SnLiteralExpr& expr, Domain domain)
{
    if (expr.ContainFlags(NF_NullLiteral)) Reject(expr, "null is unsupported");
    auto type = expr.Value().Type()->Kind();
    auto& bits = expr.Value().Data();
    std::string value;
    switch (type) {
    case NK_Bool: case NK_Int32: value = std::to_string(bits.m_Int); break;
    case NK_Long: value = std::to_string(bits.m_Long); break;
    case NK_ULong: value = std::to_string(bits.m_ULong); break;
    default: Reject(expr, "unsupported literal");
    }
    return g.Add(expr, type, domain, Literal{value});
}

struct Array {
    TermId present, length;
    std::string name;
};
using Arrays = std::unordered_map<const SnField*, Array>;

template<class G>
TermId Input(G& g, const SyntaxNode& node, NodeKind type, std::string name)
{
    auto id = g.Add(node, type, Domain::Machine,
        Symbol{g.nextDeclaration++, 0, std::move(name), Source(node)});
    g.plan.inputs.push_back(id);
    return id;
}

template<class G>
void DeclareArray(G& g, State& state, const SnDataField& param)
{
    auto* type = dynamic_cast<SnArrayTypeExpr*>(param.Type());
    if (param.ContainFlags(NF_Ref) || !type || type->Rank() != 1 ||
        !type->ElementType()->Field() || type->ElementType()->Field()->Kind() != NK_Int32)
        Reject(param, "expected a stable one-dimensional int array");
    auto present = Input(g, param, NK_Bool, param.Name() + ".present");
    auto length = Input(g, param, NK_Int32, param.Name() + ".length");
    state.contents[length] = g.nextContents++;
    g.arrays.emplace(&param, Array{present, length, param.Name()});
    auto zero = g.Add(param, NK_Int32, Domain::Machine, Literal{"0"});
    auto valid = g.Add(param, NK_Bool, Domain::Machine, Operation{Op::OP_GreaterEqual, length, zero});
    g.plan.preconditions.push_back({Source(param), valid});
}

inline const SnField* ArrayKey(const State& state, SnExpression* expr)
{
    auto* id = dynamic_cast<SnIdentifierExpr*>(expr);
    const auto* field = id ? id->Field() : nullptr;
    auto bound = state.arrayAliases.find(field);
    return bound == state.arrayAliases.end() ? field : bound->second;
}

inline const Array& Lookup(const Arrays& arrays, const State& state, SnExpression* expr)
{
    auto it = arrays.find(ArrayKey(state, expr));
    if (it == arrays.end()) Reject(*expr, "expected a stable array parameter");
    return it->second;
}

template<class G>
std::optional<TermId> NullComparison(G& g, const State& state, SnBinaryExpr& expr)
{
    if (g.arrays.empty() || !expr.Right() ||
        (expr.Op() != Op::OP_Equal && expr.Op() != Op::OP_NotEqual)) return {};
    auto* value = expr.Left();
    if (value->ContainFlags(NF_NullLiteral)) value = expr.Right();
    else if (!expr.Right()->ContainFlags(NF_NullLiteral)) return {};
    auto present = Lookup(g.arrays, state, value).present;
    if (expr.Op() == Op::OP_NotEqual) return present;
    return g.Add(expr, NK_Bool, Domain::Machine, Operation{Op::OP_LogicalNot, present, {}});
}

template<class G>
TermId Length(G& g, State& state, SnMemberExpr& expr, Domain domain)
{
    const auto& array = Lookup(g.arrays, state, expr.Outer());
    auto* call = dynamic_cast<SnInvokeExpr*>(expr.Inner());
    if (!call || call->CalleeExpr() ||
        call->CalleeName() != "length" || call->Params().begin() != call->Params().end())
        Reject(expr, "expected a built-in array length read in the body");
    Fault(g, state, expr, GoalKind::ArrayNonnull, array.present,
          FaultSource::NullPointer);
    //S3-10 (0.16.31 design §3): contract clauses read in the
    //Mathematical domain, the length term lives in Machine — wrap it in
    //the same conversion Bind uses instead of rejecting every
    //length-bearing contract clause.
    if (domain == Domain::Mathematical)
        return g.Add(expr, NK_Int32, Domain::Mathematical,
            Conversion{array.length});
    return array.length;
}

// Array references and lengths are immutable. Each content identifier names
// one index-to-value function in the solver and is unique across all paths.
template<class G>
void RefreshElements(G& g, State& state, BoundaryAssumption* event = nullptr)
{
    for (auto& [field, array] : g.arrays) {
        state.contents[array.length] = g.nextContents++;
        if (event) event->invalidated.push_back(array.name + "[*]");
    }
}

template<class G, class Access>
TermId CheckIndex(G& g, State& state, Access& expr, const Array& array)
{
    if (expr.Indices().size() != 1) Reject(expr, "expected one index");
    const auto domain = Domain::Machine;
    auto index = g.Read(state, *expr.Index());
    if (g.plan.terms.at(index).type != NK_Int32) Reject(expr, "expected an int index");
    Fault(g, state, expr, GoalKind::ArrayNonnull, array.present,
          FaultSource::NullPointer);
    auto zero = g.Add(expr, NK_Int32, domain, Literal{"0"});
    //Negative subscripts wrap from the end (v0.14.22 D-3; e2e pin
    //array_negative_index_throws.n), so the executable index domain is
    //-length..length-1 and the bounds goal is the exact complement of the
    //VM trap condition. The pre-wrap `index >= 0` lower bound produced
    //counterexamples the VM could never trap on.
    auto lower = g.Add(expr, NK_Int32, domain, Operation{Op::OP_Sub, zero, array.length});
    auto low = g.Add(expr, NK_Bool, domain, Operation{Op::OP_GreaterEqual, index, lower});
    auto high = g.Add(expr, NK_Bool, domain, Operation{Op::OP_Less, index, array.length});
    auto valid = g.Add(expr, NK_Bool, domain, Operation{Op::OP_LogicalAnd, low, high});
    Fault(g, state, expr, GoalKind::ArrayBounds, valid,
          FaultSource::IndexBounds);
    return index;
}

template<class G>
TermId Element(G& g, State& state, SnSubscriptExpr& expr, Domain domain)
{
    if (expr.NewArrayElem()) Reject(expr, "expected an array read");
    const auto& array = Lookup(g.arrays, state, expr.Array());
    auto index = CheckIndex(g, state, expr, array);
    auto value = Input(g, expr, NK_Int32, array.name + "[read]");
    g.plan.reads.push_back({state.contents.at(array.length), index, value});
    return domain == Domain::Machine ? value : g.Add(expr, NK_Int32, domain, Conversion{value});
}

template<class G>
void StoreElement(G& g, State& state, SnSubscriptAssignStmt& stmt)
{
    if (!g.limits.nvm || state.guard) Reject(stmt, "array writes require the NVM array model");
    const auto& array = Lookup(g.arrays, state, stmt.Array());
    auto index = CheckIndex(g, state, stmt, array);
    auto value = g.Read(state, *stmt.Value());
    if (g.plan.terms.at(value).type != NK_Int32) Reject(stmt, "expected an int element");
    // Local aliases share this root. Other parameters may alias it and lose all facts.
    const auto before = state.contents.at(array.length);
    RefreshElements(g, state);
    g.plan.writes.push_back({before, state.contents.at(array.length), index, value});
}
} // namespace nlang::verification::generation
