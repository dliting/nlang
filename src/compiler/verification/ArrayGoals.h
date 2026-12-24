#pragma once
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
    const SnField* guard = nullptr;
    bool held = false, constructing = false, initialized = false;
    std::unordered_map<const SnField*, SnLambdaExpr*> callbacks;
    std::unordered_map<const SnField*, bool> receiverAliases;
    std::vector<Decision> path;
    std::vector<Definition> definitions;
};
using States = std::vector<State>;

inline Site Source(const SyntaxNode& node)
{
    auto* loc = dynamic_cast<const ScriptLocation*>(node.Location());
    if (!loc) return {};
    return {loc->m_pTransUnit ? loc->m_pTransUnit->FilePath() : loc->m_sFileName,
        loc->m_nStartLine, loc->m_nStartCol, loc->m_nEndLine, loc->m_nEndCol};
}

[[noreturn]] inline void Reject(const SyntaxNode& node, const char* message)
{
    throw Diagnostic{Source(node), message};
}

inline NodeKind Scalar(const SyntaxNode& node, const SnField* type)
{
    if (!type || (type->Kind() != NK_Bool && !PrimKindIsInteger(type->Kind())))
        Reject(node, "expected a bound integer or bool");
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
void DeclareArray(G& g, const SnDataField& param)
{
    auto* type = dynamic_cast<SnArrayTypeExpr*>(param.Type());
    if (param.ContainFlags(NF_Ref) || !type || type->Rank() != 1 ||
        !type->ElementType()->Field() || type->ElementType()->Field()->Kind() != NK_Int32)
        Reject(param, "expected a stable one-dimensional int array");
    auto present = Input(g, param, NK_Bool, param.Name() + ".present");
    auto length = Input(g, param, NK_Int32, param.Name() + ".length");
    g.arrays.emplace(&param, Array{present, length, param.Name()});
    auto zero = g.Add(param, NK_Int32, Domain::Machine, Literal{"0"});
    auto valid = g.Add(param, NK_Bool, Domain::Machine, Operation{Op::OP_GreaterEqual, length, zero});
    g.plan.preconditions.push_back({Source(param), valid});
}

inline const Array& Lookup(const Arrays& arrays, SnExpression* expr)
{
    auto* id = dynamic_cast<SnIdentifierExpr*>(expr);
    auto it = arrays.find(id ? id->Field() : nullptr);
    if (it == arrays.end()) Reject(*expr, "expected a stable array parameter");
    return it->second;
}

template<class G>
std::optional<TermId> NullComparison(G& g, SnBinaryExpr& expr)
{
    if (g.arrays.empty() || !expr.Right() ||
        (expr.Op() != Op::OP_Equal && expr.Op() != Op::OP_NotEqual)) return {};
    auto* value = expr.Left();
    if (value->ContainFlags(NF_NullLiteral)) value = expr.Right();
    else if (!expr.Right()->ContainFlags(NF_NullLiteral)) return {};
    auto present = Lookup(g.arrays, value).present;
    if (expr.Op() == Op::OP_NotEqual) return present;
    return g.Add(expr, NK_Bool, Domain::Machine, Operation{Op::OP_LogicalNot, present, {}});
}

template<class G>
void Require(G& g, State& state, GoalKind kind, SnExpression& node, TermId condition)
{
    g.GoalAt(state, kind, node, condition);
    state.path.push_back({condition, true, Source(node)});
}

template<class G>
TermId Length(G& g, State& state, SnMemberExpr& expr, Domain domain)
{
    const auto& array = Lookup(g.arrays, expr.Outer());
    auto* call = dynamic_cast<SnInvokeExpr*>(expr.Inner());
    if (domain != Domain::Machine || !call || call->CalleeExpr() ||
        call->CalleeName() != "length" || call->Params().begin() != call->Params().end())
        Reject(expr, "expected a built-in array length read in the body");
    Require(g, state, GoalKind::ArrayNonnull, expr, array.present);
    return array.length;
}

template<class G>
TermId Element(G& g, State& state, SnSubscriptExpr& expr, Domain domain)
{
    if (domain != Domain::Machine || expr.NewArrayElem() || expr.Indices().size() != 1)
        Reject(expr, "expected a one-dimensional array read in the body");
    const auto& array = Lookup(g.arrays, expr.Array());
    auto index = g.Read(state, *expr.Index());
    if (g.plan.terms.at(index).type != NK_Int32) Reject(expr, "expected an int index");
    Require(g, state, GoalKind::ArrayNonnull, expr, array.present);
    auto zero = g.Add(expr, NK_Int32, domain, Literal{"0"});
    auto low = g.Add(expr, NK_Bool, domain, Operation{Op::OP_GreaterEqual, index, zero});
    auto high = g.Add(expr, NK_Bool, domain, Operation{Op::OP_Less, index, array.length});
    auto valid = g.Add(expr, NK_Bool, domain, Operation{Op::OP_LogicalAnd, low, high});
    Require(g, state, GoalKind::ArrayBounds, expr, valid);
    auto value = Input(g, expr, NK_Int32, array.name + "[read]");
    g.plan.reads.push_back({array.length, index, value});
    return value;
}

} // namespace nlang::verification::generation
