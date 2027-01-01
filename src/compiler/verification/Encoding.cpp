/*---
    Machine values are normalized integers. Contracts read the normalized
    values but perform their own arithmetic without truncation.
---*/
#include "Encoding.h"
#include <unordered_set>
#include <nlang/runtime/PrimitiveTypes.h>
#include <climits>
#include <sstream>

namespace nlang::verification {
using Op = SnBinaryExpr;
using std::string;
string Name(TermId id) { return "v" + std::to_string(id); }

namespace {
struct Bounds {
    unsigned bits;
    string negativeLimit, high, modulus;
    string Low() const {
        return negativeLimit.empty() ? "0" : "(- " + negativeLimit + ")";
    }
};
Bounds Width(NodeKind kind)
{
    const int index = ScalarPrimIndexOf(kind);
    if (index < 0) throw Unsupported("not a scalar");
    const auto& prim = kScalarPrims[index];
    if (!PrimCategoryIsInteger(prim.category)) throw Unsupported("expected integer");
    const unsigned bits = prim.slotWidth * CHAR_BIT;
    const auto sign = uint64_t{1} << (bits - 1);
    const string modulus = bits == 64 ? "18446744073709551616" : std::to_string(sign * 2);
    if (prim.category == PC_SInt)
        return {bits, std::to_string(sign), std::to_string(sign - 1), modulus};
    return {bits, "", std::to_string(sign + (sign - 1)), modulus};
}
string Wrap(NodeKind type, const string& value)
{
    const auto b = Width(type);
    return "(+ " + b.Low() + " (mod (- " + value + " " + b.Low() + ") " + b.modulus + "))";
}
string Numeral(const string& value)
{
    auto start = value.find('-') == 0 ? 1u : 0u;
    if (value.size() <= start || value.find_first_not_of("0123456789", start) != string::npos)
        throw Unsupported("invalid literal");
    return start ? "(- " + value.substr(1) + ")" : value;
}
string ExpressionText(const Operation& op, NodeKind type)
{
    const auto x = Name(op.left);
    const auto y = op.right ? Name(*op.right) : string{};
    const auto apply = [&](const string& token) {
        return "(" + token + " " + x + (op.right ? " " + y : "") + ")";
    };
    switch (op.op) {
    case Op::OP_Add: return apply("+");
    case Op::OP_Sub: case Op::OP_Neg: return apply("-");
    case Op::OP_Mul: return apply("*");
    case Op::OP_Div: case Op::OP_Mod: {
        //SMT div rounds differently for negative dividends.
        const auto quotient = "(let ((q (div (abs " + x + ") (abs " + y +
            ")))) (ite (= (< " + x + " 0) (< " + y + " 0)) q (- q)))";
        if (op.op == Op::OP_Div) return quotient;
        return "(- " + x + " (* " + y + " " + quotient + "))";
    }
    case Op::OP_Less: return apply("<");
    case Op::OP_LessEqual: return apply("<=");
    case Op::OP_Greater: return apply(">");
    case Op::OP_GreaterEqual: return apply(">=");
    case Op::OP_Equal: return apply("=");
    case Op::OP_NotEqual: return apply("distinct");
    case Op::OP_LogicalAnd: return apply("and");
    case Op::OP_LogicalOr: return apply("or");
    case Op::OP_LogicalNot: return apply("not");
    case Op::OP_BitAnd: case Op::OP_BitOr: case Op::OP_BitXor: case Op::OP_BitNot: {
        const auto bv = "((_ int2bv " + std::to_string(Width(type).bits) + ") ";
        const string token = op.op == Op::OP_BitAnd ? "bvand" : op.op == Op::OP_BitOr ?
            "bvor" : op.op == Op::OP_BitXor ? "bvxor" : "bvnot";
        return "(bv2int (" + token + " " + bv + x + ")" +
            (op.right ? " " + bv + y + ")" : "") + "))";
    }
    default: throw Unsupported("unsupported operator");
    }
}
} // namespace

string InRange(NodeKind type, const string& value)
{
    const auto b = Width(type);
    return "(and (<= " + b.Low() + " " + value + ") (<= " + value + " " + b.high + "))";
}

bool Fits(NodeKind type, const string& decimal)
{
    if (type == NK_Bool) return decimal == "true" || decimal == "false";
    const auto bounds = Width(type);
    const bool negative = decimal.front() == '-';
    if (negative && bounds.negativeLimit.empty()) return false;
    const auto limit = negative ? bounds.negativeLimit : bounds.high;
    const auto magnitude = negative ? decimal.substr(1) : decimal;
    return magnitude.size() == limit.size() ? magnitude <= limit : magnitude.size() < limit.size();
}

static void EmitSymbol(const Term& term, const std::string& name,
                       bool boolean, std::ostringstream& out) {
    out << "(declare-const " << name << " "
        << (boolean ? "Bool" : "Int") << ")\n";
    if (!boolean) out << "(assert " << InRange(term.type, name) << ")\n";
}

static std::string ElementsName(TermId id,
                                std::unordered_set<TermId>& declared,
                                std::ostringstream& out) {
    auto array = "elements" + Name(id);
    if (declared.insert(id).second)
        out << "(declare-fun " << array << " (Int) Int)\n";
    return array;
}

Encoding Encode(const ProofPlan& plan)
{
    Encoding result;
    std::ostringstream out;
    for (const auto& term : plan.terms) {
        const auto name = Name(result.exact.size());
        const bool boolean = term.type == NK_Bool;
        const string sort = boolean ? "Bool" : "Int";
        const auto& expr = term.expression;
        string value;
        if (std::holds_alternative<Symbol>(expr)) {
            EmitSymbol(term, name, boolean, out);
            result.exact.push_back(name);
            continue;
        }
        if (auto lit = std::get_if<Literal>(&expr))
            value = boolean ? (lit->decimal == "0" ? "false" : "true") : Numeral(lit->decimal);
        else if (auto cast = std::get_if<Conversion>(&expr)) {
            if ((plan.terms.at(cast->operand).type == NK_Bool) != boolean)
                throw Unsupported("conversion between bool and integer");
            value = Name(cast->operand);
        } else if (auto select = std::get_if<Select>(&expr)) {
            value = "(ite " + Name(select->condition) + " "
                + Name(select->whenTrue) + " " + Name(select->whenFalse) + ")";
        } else value = ExpressionText(std::get<Operation>(expr), term.type);
        result.exact.push_back(value);
        if (!boolean && term.domain == Domain::Machine) value = Wrap(term.type, value);
        out << "(define-fun " << name << " () " << sort << " " << value << ")\n";
    }
    std::unordered_set<TermId> declared;
    for (auto write : plan.writes) {
        const auto before = ElementsName(write.before, declared, out);
        if (!declared.insert(write.after).second) throw Unsupported("duplicate array version");
        out << "(define-fun elements" << Name(write.after) << " ((i Int)) Int (ite (= i "
            << Name(write.index) << ") " << Name(write.value) << " (" << before << " i)))\n";
    }
    for (auto read : plan.reads) {
        const auto array = ElementsName(read.array, declared, out);
        out << "(assert (= " << Name(read.value) << " (" << array << " "
            << Name(read.index) << ")))\n";
    }
    for (auto& clause : plan.preconditions)
        out << "(assert " << Name(clause.predicate) << ")\n";
    result.preamble = out.str();
    return result;
}

string Context(const std::vector<Decision>& path, const std::vector<Definition>& definitions)
{
    std::ostringstream out;
    for (auto def : definitions)
        out << "(assert (= " << Name(def.variable) << " " << Name(def.value) << "))\n";
    for (const auto& decision : path)
        out << "(assert " << (decision.truth ? "" : "(not ") << Name(decision.condition)
            << (decision.truth ? "" : ")") << ")\n";
    return out.str();
}
} // namespace nlang::verification
