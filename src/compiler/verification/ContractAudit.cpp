/*---
    Detect excluded calls, weaker guarantees and underspecified examples.
---*/
#include "ContractPair.h"

namespace nlang::verification {
namespace {
using std::string;

string Conjunction(const std::vector<TermId>& ids)
{
    string text = "(and true";
    for (auto id : ids) text += " " + Name(id);
    return text + ")";
}

string LiteralText(NodeKind type, const string& value)
{
    if (type == NK_Bool) return Fits(type, value) ? value : "";
    if (value.empty()) return {};
    const bool negative = value.front() == '-';
    const auto digits = value.substr(negative ? 1 : 0);
    if (digits.empty() || digits.find_first_not_of("0123456789") != string::npos ||
        (digits.front() == '0' && (digits.size() > 1 || negative)) || !Fits(type, value))
        return {};
    return negative ? "(- " + digits + ")" : digits;
}

struct AuditSession {
    const ContractPair& pair;
    SolverSession& solver;
    Encoding encoding = Encode(pair.plan);
    string oldDomain = Conjunction(pair.baseline.requiresIds);
    string newDomain = Conjunction(pair.current.requiresIds);
    string oldGuarantee = Conjunction(pair.baseline.ensuresIds);
    string newGuarantee = Conjunction(pair.current.ensuresIds);

    Outcome Feasible(const string& condition) const
    {
        return CheckFormula(pair.plan, encoding, solver, condition, Status::Feasible, Status::Contradictory);
    }

    Outcome Violation(const string& condition, bool includeResult) const
    {
        auto values = pair.plan.inputs;
        if (includeResult) values.push_back(pair.result);
        return CheckFormula(pair.plan, encoding, solver, condition,
            Status::Counterexample, Status::Proved, values);
    }

    ExampleCheck Check(const Example& item) const
    {
        const auto& plan = pair.plan;
        const ExampleCheck invalid{item.name, ExampleStatus::Invalid,
            {Status::Unsupported, "expected typed scalar arguments and result"}};
        if (item.inputs.size() != plan.inputs.size()) return invalid;
        string fixed = "(and " + newDomain;
        for (std::size_t i = 0; i < item.inputs.size(); ++i) {
            const auto id = plan.inputs[i];
            const auto literal = LiteralText(plan.terms[id].type, item.inputs[i]);
            if (literal.empty()) return invalid;
            fixed += " (= " + Name(id) + " " + literal + ")";
        }
        fixed += ")";
        auto entry = Feasible(fixed);
        if (entry.status == Status::Contradictory)
            return {item.name, item.expected ? ExampleStatus::Excluded : ExampleStatus::Matched, entry};
        if (entry.status != Status::Feasible) return {item.name, ExampleStatus::Inconclusive, entry};
        if (!item.expected) return {item.name, ExampleStatus::UnexpectedlyAccepted, entry};
        const auto value = LiteralText(plan.terms[pair.result].type, *item.expected);
        if (value.empty()) return invalid;
        const auto expected = "(= " + Name(pair.result) + " " + value + ")";
        const auto allowed = "(and " + fixed + " " + newGuarantee;
        auto correct = Feasible(allowed + " " + expected + ")");
        if (correct.status == Status::Contradictory)
            return {item.name, ExampleStatus::WrongExpectation, correct};
        if (correct.status != Status::Feasible)
            return {item.name, ExampleStatus::Inconclusive, correct};
        auto other = Violation(allowed + " (not " + expected + "))", true);
        auto status = ExampleStatus::Inconclusive;
        if (other.status == Status::Proved) status = ExampleStatus::Matched;
        if (other.status == Status::Counterexample) status = ExampleStatus::Ambiguous;
        return {item.name, status, std::move(other)};
    }

    void Compare(ContractAudit& audit, const std::vector<Example>& examples) const
    {
        audit.baselineEntry = Feasible(oldDomain);
        audit.entry = Feasible(newDomain);
        if (audit.baselineEntry.status != Status::Feasible || audit.entry.status != Status::Feasible)
            return;
        audit.domain = Violation("(and " + oldDomain + " (not " + newDomain + "))", false);
        audit.guarantee = Violation("(and " + oldDomain + " " + newDomain + " " +
            newGuarantee + " (not " + oldGuarantee + "))", true);
        audit.compatible = audit.domain.status == Status::Proved && audit.guarantee.status == Status::Proved;
        for (const auto& example : examples) {
            audit.examples.push_back(Check(example));
            if (audit.examples.back().status != ExampleStatus::Matched) audit.compatible = false;
        }
    }
};
} // namespace

ContractAudit AuditContracts(const Baseline& baseline, const SnFunction& current,
    const std::vector<Example>& examples, const SolverOptions& options, Limits limits)
{
    ContractAudit audit;
    try {
        auto pair = ExtractContracts(baseline, current, limits);
        //One solver process for the whole audit (design §2): session
        //construction failures answer at the entry like a first-check
        //fault would, and the Compare fields stay untouched either way.
        SolverSession solver{options};
        AuditSession auditSession{pair, solver};
        //The preamble (declarations, background axioms, contract clauses)
        //rides the session once, the way Verify sends it; without it the
        //first formula names undeclared constants and z3 answers
        //(error ...) into the first answer slot.
        solver.Send(auditSession.encoding.preamble);
        auditSession.Compare(audit, examples);
        audit.result = pair.result;
        audit.symbols = std::move(pair.plan);
    } catch (const ToolTimeout&) {
        audit.entry = {Status::Unknown, "solver timeout"};
    } catch (const Diagnostic& error) {
        audit.symbols.diagnostics.push_back(error);
        audit.symbols.entryUnknown = true;
        audit.entry = {Status::Unsupported, error.message};
    } catch (const Unsupported& error) {
        audit.entry = {Status::Unsupported, error.what()};
    } catch (const std::runtime_error& error) {
        audit.entry = {Status::ToolError, error.what()};
    }
    return audit;
}
} // namespace nlang::verification
