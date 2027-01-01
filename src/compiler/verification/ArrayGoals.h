#pragma once
#include "FaultModel.h"
#include <nlang/compiler/Verification.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/compiler/TranslationUnit.h>
#include <nlang/compiler/SnArrayTypeToken.h>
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
    //v0.16.34 sec1: an enum value is its int32 constant (spec 4.6.2);
    //enum-typed params, locals and results bind through the same rule.
    if (type && type->Kind() == NK_EnumDecl) return NK_Int32;
    //v0.16.34 sec1: a string binds as an abstract whole (an opaque ID the
    //solver can compare); only modeled evidence proves facts about it.
    if (type && type->Kind() == NK_String) return NK_String;
    if (!type || (type->Kind() != NK_Bool && !PrimKindIsInteger(type->Kind())))
        Reject(node, "expected a bound integer or bool", "unbound_scalar");
    return type->Kind();
}

//An enum member read (Color.Red) is a resolved constant (ExprResolver
//stamps it in bodies; ContractChecker stamps it in clauses).
template<class G>
TermId EnumConstant(G& g, const SyntaxNode& node, const SnField* field,
                    Domain domain)
{
    const auto value = static_cast<const SnEnumMember*>(field)->Value();
    return g.Add(node, NK_Int32, domain, Literal{std::to_string(value)});
}

//v0.16.34 sec1: a string literal is an opaque constant ID; the plan
//collects one ID per distinct content and the encoding asserts them
//pairwise distinct, so equality and difference against known contents
//prove against the same facts the VM compares.
template<class G>
TermId String(G& g, SnLiteralExpr& expr, Domain domain)
{
    auto& content = *expr.Value().Data().m_String;
    auto [slot, fresh] = g.plan.stringContents.emplace(content, g.plan.stringContents.size());
    const auto id = g.Add(expr, NK_String, domain, Literal{std::to_string(slot->second)});
    if (fresh) g.plan.distinctLiterals.push_back(id);
    return id;
}

template<class G>
TermId Constant(G& g, SnLiteralExpr& expr, Domain domain)
{
    if (expr.ContainFlags(NF_NullLiteral)) Reject(expr, "null is unsupported");
    auto type = expr.Value().Type()->Kind();
    if (type == NK_String) return String(g, expr, domain);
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
    //v0.16.34 sec1: the content generation moved onto the array so two
    //creations with the same size expression cannot share a generation.
    TermId generation = 0;
    std::string name;
    //A locally created array has no caller-visible alias, so stores
    //need no NVM opt-in and calls only cost stale contents.
    bool owned = false;
    //Per-dimension sizes; `length` is the total cell count (the
    //product). Rank rides dims.size() — one or two for now.
    std::vector<TermId> dims;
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
    if (param.ContainFlags(NF_Ref) || !type || type->Rank() < 1 || type->Rank() > 2 ||
        !type->ElementType()->Field() || type->ElementType()->Field()->Kind() != NK_Int32)
        Reject(param, "expected a stable rank-1 or rank-2 int array");
    auto present = Input(g, param, NK_Bool, param.Name() + ".present");
    //A rank-2 parameter binds each dimension as its own input so the
    //bounds check per dimension and the total length (the product, what
    //m.length() reads) both reason over real terms.
    std::vector<TermId> dims;
    for (std::size_t d = 0; d < type->Rank(); ++d)
        dims.push_back(Input(g, param, NK_Int32,
            param.Name() + (type->Rank() == 1 ? ".length" : ".dim" + std::to_string(d))));
    auto length = dims[0];
    for (std::size_t d = 1; d < dims.size(); ++d)
        length = g.Add(param, NK_Int32, Domain::Machine,
            Operation{Op::OP_Mul, length, dims[d]});
    g.arrays.emplace(&param,
        Array{present, length, g.nextContents++, param.Name(), false, dims});
    auto zero = g.Add(param, NK_Int32, Domain::Machine, Literal{"0"});
    for (auto dim : dims) {
        auto valid = g.Add(param, NK_Bool, Domain::Machine,
            Operation{Op::OP_GreaterEqual, dim, zero});
        g.plan.preconditions.push_back({Source(param), valid});
    }
}

//v0.16.34 sec1: a local array starts present with length 0; the lowered
//creation assignment replaces the entry with the real length and a
//zero-filled content generation (or literal pins).
template<class G>
void DeclareLocalArray(G& g, State& state, const SnField& local,
                       const SnField* resolved)
{
    //The resolved type row is the interned array token (rank rides it).
    auto* token = dynamic_cast<const SnArrayTypeToken*>(resolved);
    if (!token || token->Rank() < 1 || token->Rank() > 2 || !token->ElemTypeOf() ||
        token->ElemTypeOf()->Kind() != NK_Int32)
        Reject(local, "expected a rank-1 or rank-2 int array");
    std::vector<TermId> dims;
    for (std::size_t d = 0; d < token->Rank(); ++d)
        dims.push_back(g.Add(local, NK_Int32, Domain::Machine, Literal{"0"}));
    auto length = dims[0];
    for (std::size_t d = 1; d < dims.size(); ++d)
        length = g.Add(local, NK_Int32, Domain::Machine,
            Operation{Op::OP_Mul, length, dims[d]});
    auto present = g.Add(local, NK_Bool, Domain::Machine, Literal{"1"});
    g.arrays.emplace(&local,
        Array{present, length, g.nextContents++, local.Name(), true, dims});
}

//The creation assignment: the dimension terms come from the size
//expressions, the total length is their product, the content generation
//starts zero-filled.
template<class G>
void CreateArray(G& g, State& state, const SnField& field, const SyntaxNode& site,
                 const std::vector<TermId>& dims)
{
    if (dims.empty() || dims.size() > 2)
        Reject(site, "expected a rank-1 or rank-2 int array creation");
    for (auto dim : dims)
        if (g.plan.terms.at(dim).type != NK_Int32)
            Reject(site, "expected an int array size");
    auto present = g.Add(site, NK_Bool, Domain::Machine, Literal{"1"});
    auto length = dims[0];
    for (std::size_t d = 1; d < dims.size(); ++d)
        length = g.Add(site, NK_Int32, Domain::Machine,
            Operation{Op::OP_Mul, length, dims[d]});
    const auto generation = g.nextContents++;
    g.plan.fills.push_back({generation, g.Add(site, NK_Int32, Domain::Machine, Literal{"0"})});
    g.arrays[&field] = Array{present, length, generation, field.Name(), true, dims};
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
        array.generation = g.nextContents++;
        if (event) event->invalidated.push_back(array.name + "[*]");
    }
}

//Each subscript position wraps in its own dimension (VM v0.14.22 D-2/D-3:
//a negative position counts from the end, one add, no clamp) and the
//element address is the row-major flat index. The bounds goal per
//dimension is the exact complement of the VM trap condition — the
//executable index domain is -dim..dim-1. The pre-wrap `index >= 0` lower
//bound produced counterexamples the VM could never trap on. Content cells
//key on the wrapped flat index, so a negative subscript aliases the same
//cell as its positive twin exactly as the VM lays it out.
template<class G, class Access>
TermId CheckIndices(G& g, State& state, Access& expr, const Array& array)
{
    if (expr.Indices().size() != array.dims.size())
        Reject(expr, "expected one subscript per array dimension");
    const auto domain = Domain::Machine;
    Fault(g, state, expr, GoalKind::ArrayNonnull, array.present,
          FaultSource::NullPointer);
    auto zero = g.Add(expr, NK_Int32, domain, Literal{"0"});
    //Strides fold row-major from the last dimension.
    std::vector<TermId> strides(array.dims.size());
    auto stride = g.Add(expr, NK_Int32, domain, Literal{"1"});
    for (std::size_t d = array.dims.size(); d-- > 0;) {
        strides[d] = stride;
        stride = g.Add(expr, NK_Int32, domain,
            Operation{Op::OP_Mul, stride, array.dims[d]});
    }
    auto flat = zero;
    for (std::size_t d = 0; d < array.dims.size(); ++d) {
        const auto dim = array.dims[d];
        auto index = g.Read(state, *expr.Indices()[d]);
        if (g.plan.terms.at(index).type != NK_Int32) Reject(expr, "expected an int index");
        auto lower = g.Add(expr, NK_Int32, domain, Operation{Op::OP_Sub, zero, dim});
        auto low = g.Add(expr, NK_Bool, domain, Operation{Op::OP_GreaterEqual, index, lower});
        auto high = g.Add(expr, NK_Bool, domain, Operation{Op::OP_Less, index, dim});
        auto valid = g.Add(expr, NK_Bool, domain, Operation{Op::OP_LogicalAnd, low, high});
        Fault(g, state, expr, GoalKind::ArrayBounds, valid, FaultSource::IndexBounds);
        auto negative = g.Add(expr, NK_Bool, domain, Operation{Op::OP_Less, index, zero});
        auto shifted = g.Add(expr, NK_Int32, domain, Operation{Op::OP_Add, index, dim});
        auto wrapped = g.Add(expr, NK_Int32, domain,
            If{negative, shifted, index});
        auto cell = g.Add(expr, NK_Int32, domain,
            Operation{Op::OP_Mul, wrapped, strides[d]});
        flat = g.Add(expr, NK_Int32, domain, Operation{Op::OP_Add, flat, cell});
    }
    return flat;
}

template<class G>
TermId Element(G& g, State& state, SnSubscriptExpr& expr, Domain domain)
{
    if (expr.NewArrayElem()) Reject(expr, "expected an array read");
    const auto& array = Lookup(g.arrays, state, expr.Array());
    auto index = CheckIndices(g, state, expr, array);
    auto value = Input(g, expr, NK_Int32, array.name + "[read]");
    g.plan.reads.push_back({array.generation, index, value});
    return domain == Domain::Machine ? value : g.Add(expr, NK_Int32, domain, Conversion{value});
}

template<class G>
void StoreElement(G& g, State& state, SnSubscriptAssignStmt& stmt)
{
    //v0.16.34 sec1: an owned local array has no caller-visible alias, so
    //its stores ride the plain array model without the NVM opt-in.
    auto* target = ArrayKey(state, stmt.Array());
    auto found = g.arrays.find(target);
    if ((found == g.arrays.end() || !found->second.owned) && (!g.limits.nvm || state.guard))
        Reject(stmt, "array writes require the NVM array model");
    const auto& array = Lookup(g.arrays, state, stmt.Array());
    auto index = CheckIndices(g, state, stmt, array);
    auto value = g.Read(state, *stmt.Value());
    if (g.plan.terms.at(value).type != NK_Int32) Reject(stmt, "expected an int element");
    // Local aliases share this root. Other parameters may alias it and lose all facts.
    const auto before = array.generation;
    RefreshElements(g, state);
    g.plan.writes.push_back({before, g.arrays.at(ArrayKey(state, stmt.Array())).generation, index, value});
}
} // namespace nlang::verification::generation
