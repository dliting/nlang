/*---
    ContractSummaryExpr.h — the contract-summary clause pair (0.16.31
    design §3): the capture walker lowering an AST clause condition to
    canonical SummaryExprRow rows, and the import-stub rebuilder
    building rows back into AST clause nodes. ONE header because they
    are a producer/consumer pair over the same wire form — the
    TypeArgSpelling rule: two independent spellings of one contract
    drift.

    Canonical subset (first batch, enforced by Lower): bool/int/long/
    ulong literals, the function's own formal parameters and its own
    result, arithmetic/comparison/logical operators, arithmetic and
    logical negation, and array .length() reads over a direct parameter
    or result. Anything else lowers to nullopt and the function's WHOLE
    summary drops (all-or-nothing: a silently omitted requires would
    weaken the caller's obligation — soundness outranks coverage).

    The rebuilder binds names through the born-resolved synthesis
    channel (SynthBornResolvedTypeExpr): parameter rows bind the stub's
    own formals, the result row binds the stub function itself — the
    exact Field() bindings the verifier's clause reading resolves on
    the source-inline path, which is what makes the two paths parity
    by mechanism instead of by reconciliation.

    Rebuild is the trust boundary (rows come from a loaded image, past
    the fingerprint but still producer-written): row indexes are
    bounds-checked, cycles are refused via an in-progress mark, the
    operator byte is validated against the lowered subset, and any
    defect degrades to nullptr — the caller drops the contracts and
    the verifier reports an unknown call.
---*/
#pragma once
#include <nlang/core/CompiledModule.h>
#include <nlang/compiler/SnData.h>
#include <nlang/compiler/SnExpressions.h>
#include <nlang/runtime/RnTypes.h>
#include <algorithm>
#include <cstdlib>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace nlang::contract_summary {

struct LoweredExpr {
    uint32_t rootIndex = 0;
    std::vector<SummaryExprRow> rows;
};

//The op subset Lower admits and Rebuild re-validates (one switch, both
//directions read it).
inline bool SummaryOpAllowed(uint8_t op)
{
    switch (static_cast<SnBinaryExpr::Operator>(op)) {
    case SnBinaryExpr::OP_Add: case SnBinaryExpr::OP_Sub:
    case SnBinaryExpr::OP_Mul: case SnBinaryExpr::OP_Div:
    case SnBinaryExpr::OP_Mod:
    case SnBinaryExpr::OP_Less: case SnBinaryExpr::OP_LessEqual:
    case SnBinaryExpr::OP_Greater: case SnBinaryExpr::OP_GreaterEqual:
    case SnBinaryExpr::OP_Equal: case SnBinaryExpr::OP_NotEqual:
    case SnBinaryExpr::OP_LogicalAnd: case SnBinaryExpr::OP_LogicalOr:
    case SnBinaryExpr::OP_Neg: case SnBinaryExpr::OP_LogicalNot:
        return true;
    default:
        return false;
    }
}

//Literal arm of Lower: bool/int/long/ulong keep their subset spelling;
//string/float/char/null refuse.
inline uint32_t LowerLiteralRows(SnLiteralExpr& lit,
    std::vector<SummaryExprRow>& rows)
{
    const auto kind = lit.Value().Type()->Kind();
    auto row = SummaryExprRow{};
    switch (kind) {
    case NK_Int32:
        row = {SummaryExprIntLiteral, 0, 0, 0,
               std::to_string(lit.Value().Data().m_Int)};
        break;
    case NK_Long:
        row = {SummaryExprIntLiteral, 0, 0, 0,
               std::to_string(lit.Value().Data().m_Long)};
        break;
    case NK_ULong:
        row = {SummaryExprIntLiteral, 0, 0, 0,
               std::to_string(lit.Value().Data().m_ULong)};
        break;
    case NK_Bool:
        row = {SummaryExprBoolLiteral, 0, 0, 0,
               std::string(lit.Value().Data().m_Int ? "true" : "false")};
        break;
    default:
        return UINT32_MAX;
    }
    rows.push_back(std::move(row));
    return static_cast<uint32_t>(rows.size() - 1);
}

//Identifier arm of Lower: the owning function's own name lowers to the
//result row (kind, not a name — a parameter named "result" must not
//collide); anything that is not one of the function's own formal
//parameters refuses. Parameters only: locals are unbound in clauses,
//and a static/global face would smuggle shared state into a pure
//contract — both out of the subset.
inline uint32_t LowerIdentRows(const SnFunction& fn,
    const SnIdentifierExpr& id, std::vector<SummaryExprRow>& rows)
{
    auto row = SummaryExprRow{};
    if (id.Field() == &fn) {
        row.kind = SummaryExprResult;   //text stays empty
    } else {
        const auto* formal = dynamic_cast<const SnFormalParam*>(
            id.Field());
        if (!formal)
            return UINT32_MAX;
        row = {SummaryExprIdent, 0, 0, 0, formal->Name()};
    }
    rows.push_back(std::move(row));
    return static_cast<uint32_t>(rows.size() - 1);
}

//Member arm of Lower: x.length() — the built-in array length read
//(ArrayGoals' shape: an invoke named "length", no args, no callee
//expr) over an identifier-shaped parameter or result base
//(x.length(), result.length()).
inline uint32_t LowerLengthRows(const SnMemberExpr& member,
    std::vector<SummaryExprRow>& rows,
    const std::function<uint32_t(SnExpression&)>& walk)
{
    const auto* call = dynamic_cast<const SnInvokeExpr*>(
        member.Inner());
    if (!call || call->CalleeExpr()
        || call->CalleeName() != "length"
        || call->Params().begin() != call->Params().end())
        return UINT32_MAX;
    const auto a = walk(*member.Outer());
    if (a == UINT32_MAX) return UINT32_MAX;
    if (rows[a].kind != SummaryExprIdent
        && rows[a].kind != SummaryExprResult)
        return UINT32_MAX;
    rows.push_back({SummaryExprRow{
        SummaryExprLength, 0, a, 0, std::string()}});
    return static_cast<uint32_t>(rows.size() - 1);
}

//Lower one clause condition to canonical rows; nullopt when the
//expression leaves the subset. fn supplies the result identity: an
//identifier whose Field() is the owning function lowers to the result
//row (kind, not a name — a parameter named "result" must not collide).
//(Non-const expressions: the AST's value accessors predate const
//cleanliness — the walk never mutates.)
inline std::optional<LoweredExpr> Lower(const SnFunction& fn,
    SnExpression& expr)
{
    std::vector<SummaryExprRow> rows;
    //Post-order walk; returns the new row's index, UINT32_MAX on
    //refusal (the caller discards the whole attempt).
    std::function<uint32_t(SnExpression&)> walk =
        [&](SnExpression& e) -> uint32_t {
        switch (e.Kind()) {
        case NK_LiteralExpr:
            return LowerLiteralRows(static_cast<SnLiteralExpr&>(e), rows);
        case NK_IdentifierExpr:
            return LowerIdentRows(fn, static_cast<const SnIdentifierExpr&>(e),
                rows);
        case NK_BinaryExpr: {
            const auto& bin = static_cast<const SnBinaryExpr&>(e);
            if (!SummaryOpAllowed(static_cast<uint8_t>(bin.Op())))
                return UINT32_MAX;  //shifts/bitwise: out of the subset
            const auto a = walk(*bin.Left());
            if (a == UINT32_MAX) return UINT32_MAX;
            uint32_t b = 0;
            if (bin.Right()) {
                b = walk(*bin.Right());
                if (b == UINT32_MAX) return UINT32_MAX;
            }
            rows.push_back({SummaryExprRow{
                bin.Right() ? SummaryExprBinary : SummaryExprUnary,
                static_cast<uint8_t>(bin.Op()), a, b, std::string()}});
            return static_cast<uint32_t>(rows.size() - 1);
        }
        case NK_MemberExpr:
            return LowerLengthRows(static_cast<const SnMemberExpr&>(e),
                rows, walk);
        default:
            return UINT32_MAX;
        }
    };
    const uint32_t root = walk(expr);
    if (root == UINT32_MAX)
        return std::nullopt;
    return LoweredExpr{root, std::move(rows)};
}

//Literal arms of Rebuild. The verifier's literal surface carries
//Int32/Long/ULong; the row text is the identity, the rebuilt carrier
//kind only steers the term's machine width. Lower never emits a
//negative literal (minus is a unary row), so the negative arm answers
//only hostile text — Long carrier, exact value. Literals build through
//the typed runtime instances (the only working SnLiteralExpr ctor
//shape).
inline SnExpression* RebuildLiteralRows(const SummaryExprRow& row,
    const ISourceLocation& loc)
{
    if (row.kind == SummaryExprBoolLiteral)
        return new SnLiteralExpr(*RnBool::Instance(),
            static_cast<RnBool::CppType>(row.text != "false"), loc);
    const unsigned long long v = std::strtoull(
        row.text.c_str(), nullptr, 10);
    const bool negative =
        row.text.find('-') != std::string::npos;
    if (negative)
        return new SnLiteralExpr(*RnLong::Instance(),
            -static_cast<RnLong::CppType>(v), loc);
    if (v <= 0x7FFFFFFFull)
        return new SnLiteralExpr(*RnInt32::Instance(),
            static_cast<RnInt32::CppType>(v), loc);
    if (v <= 0x7FFFFFFFFFFFFFFFull)
        return new SnLiteralExpr(*RnLong::Instance(),
            static_cast<RnLong::CppType>(v), loc);
    return new SnLiteralExpr(*RnULong::Instance(),
        static_cast<RnULong::CppType>(v), loc);
}

//Identifier arm of Rebuild: the row text must name one of the stub's
//own formal parameters.
inline SnExpression* RebuildIdentRow(const SummaryExprRow& row,
    const std::vector<SnFormalParam*>& stubParams,
    const ISourceLocation& loc)
{
    auto it = std::find_if(stubParams.begin(), stubParams.end(),
        [&row](const SnFormalParam* p)
        { return p && p->Name() == row.text; });
    if (it == stubParams.end())
        return nullptr;
    return SynthBornResolvedTypeExpr(*it, loc);
}

//Result arm of Rebuild: identifier NAMED "result", born-resolved to
//the owning function (the befriended dedicated builder —
//ContractChecker keys the name, the verifier's call-site store keys
//the Field).
inline SnExpression* RebuildResultRow(const SnFunction& stub,
    const ISourceLocation& loc)
{
    return SynthBornResolvedResultRef(const_cast<SnFunction*>(&stub), loc);
}

//Binary/unary arm of Rebuild: the op byte is re-validated against the
//subset, the operand rows recurse through build.
inline SnExpression* RebuildOpRow(const SummaryExprRow& row,
    const std::function<SnExpression*(uint32_t)>& build,
    const ISourceLocation& loc)
{
    if (!SummaryOpAllowed(row.op))
        return nullptr;
    auto* left = build(row.a);
    if (!left) return nullptr;
    if (row.kind == SummaryExprUnary)
        return new SnBinaryExpr(
            static_cast<SnBinaryExpr::Operator>(row.op), left, loc);
    auto* right = build(row.b);
    if (!right) return nullptr;
    return new SnBinaryExpr(
        static_cast<SnBinaryExpr::Operator>(row.op), left, right, loc);
}

//Length arm of Rebuild: the same invoke shape Lower admits, over the
//rebuilt base.
inline SnExpression* RebuildLengthRow(SnExpression* base,
    const ISourceLocation& loc)
{
    UniquePtrList<SnExpression> params;
    auto* call = new SnInvokeExpr(new std::string("length"),
        std::move(params), loc);
    return new SnMemberExpr(base, call, loc);
}

//Rebuild rows into an expression bound to the stub's own declarations.
//Returns nullptr when a name finds no formal, an index is out of
//range, a row cycles, or an op byte is outside the subset — the caller
//degrades to no contracts (the producer lowered these same names and
//ops, so nullptr here means the stub disagrees with the summary:
//exactly the quadruple mismatch the design degrades).
//loc is the stub's synthetic location (CompiledModuleNodeLocation).
inline SnExpression* Rebuild(const std::vector<SummaryExprRow>& rows,
    uint32_t rootIndex, const SnFunction& stub,
    const std::vector<SnFormalParam*>& stubParams,
    const ISourceLocation& loc)
{
    if (rootIndex >= rows.size())
        return nullptr;
    std::vector<SnExpression*> built(rows.size(), nullptr);
    std::vector<uint8_t> entering(rows.size(), 0);
    std::function<SnExpression*(uint32_t)> build =
        [&](uint32_t i) -> SnExpression* {
        if (i >= rows.size() || entering[i])
            return nullptr;         //out of range, or a row cycle
        if (built[i])
            return built[i];        //shared subtree (defensive; Lower
                                    //never shares)
        entering[i] = 1;
        const SummaryExprRow& row = rows[i];
        SnExpression* node = nullptr;
        switch (row.kind) {
        case SummaryExprIntLiteral:
        case SummaryExprBoolLiteral:
            node = RebuildLiteralRows(row, loc);
            break;
        case SummaryExprIdent:
            node = RebuildIdentRow(row, stubParams, loc);
            break;
        case SummaryExprResult:
            node = RebuildResultRow(stub, loc);
            break;
        case SummaryExprBinary:
        case SummaryExprUnary:
            node = RebuildOpRow(row, build, loc);
            break;
        case SummaryExprLength: {
            auto* base = build(row.a);
            if (!base) return nullptr;
            node = RebuildLengthRow(base, loc);
            break;
        }
        default:
            return nullptr;
        }
        entering[i] = 0;
        built[i] = node;
        return node;
    };
    return build(rootIndex);
}

} //namespace nlang::contract_summary
