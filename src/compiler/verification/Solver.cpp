/*---
    Interpret satisfiability separately for inputs, paths and violations.
---*/
#include "ContractPair.h"
#include "SolverProcess.h"
#include <cctype>
#include <sstream>

namespace nlang::verification {
namespace {
using std::string;
struct Reader {
    std::istringstream in;
    explicit Reader(const string& response) : in(response) {}
    bool Take(char c) {
        in >> std::ws;
        if (in.peek() != c) return false;
        in.get();
        return true;
    }
    void Require(bool ok) {
        if (!ok) throw std::runtime_error("malformed solver response");
    }
    string Atom() {
        in >> std::ws;
        string value;
        while (in && in.peek() != EOF && in.peek() != '(' && in.peek() != ')' &&
               !std::isspace(static_cast<unsigned char>(in.peek())))
            value += static_cast<char>(in.get());
        Require(!value.empty());
        return value;
    }
    string Scalar(bool boolean) {
        if (boolean) {
            auto value = Atom();
            Require(value == "true" || value == "false");
            return value;
        }
        const bool negative = Take('(');
        if (negative) Require(Atom() == "-");
        const auto digits = Atom();
        Require(digits.find_first_not_of("0123456789") == string::npos);
        if (negative) Require(Take(')'));
        return negative ? "-" + digits : digits;
    }
    void End() { in >> std::ws; Require(in.eof()); }
};

struct Session {
    const ProofPlan& plan;
    const SolverOptions& options;
    const Encoding& encoding;

    Outcome Query(const string& assumptions, Status sat, Status unsat,
                  const std::vector<TermId>& values = {}, std::optional<TermId> range = {}) const
    {
        try {
            const string script = encoding.preamble + assumptions + "(check-sat)\n";
            Reader first(RunSolver(options, script));
            const auto answer = first.Atom();
            first.End();
            if (answer == "unknown") return {Status::Unknown, "solver returned unknown"};
            if (answer == "unsat") return {unsat};
            first.Require(answer == "sat");
            Outcome result{sat};
            if (values.empty() && !range) return result;
            string request = "(get-value (";
            for (auto id : values) request += Name(id) + " ";
            string extra;
            if (range) {
                extra = "(define-fun exact () Int " + encoding.exact.at(*range) + ")\n";
                request += "exact " + Name(*range);
            }
            Reader model(RunSolver(options, encoding.preamble + extra + assumptions +
                "(check-sat)\n" + request + "))\n"));
            const auto second = model.Atom();
            if (second == "unknown") {
                model.End();
                return {Status::Unknown, "model unavailable"};
            }
            model.Require(second == "sat" && model.Take('('));
            for (auto id : values) {
                model.Require(model.Take('(') && model.Atom() == Name(id));
                const auto type = plan.terms.at(id).type;
                auto value = model.Scalar(type == NK_Bool);
                model.Require(Fits(type, value));
                result.values.push_back({id, std::move(value)});
                model.Require(model.Take(')'));
            }
            if (range) {
                model.Require(model.Take('(') && model.Atom() == "exact");
                result.exact = model.Scalar(false);
                model.Require(model.Take(')') && model.Take('(') && model.Atom() == Name(*range));
                result.machine = model.Scalar(false);
                model.Require(Fits(plan.terms.at(*range).type, *result.machine));
                model.Require(model.Take(')'));
            }
            model.Require(model.Take(')'));
            model.End();
            return result;
        } catch (const ToolTimeout&) {
            return {Status::Unknown, "solver timeout"};
        } catch (const std::runtime_error& e) {
            return {Status::ToolError, e.what()};
        }
    }

    template<class Target>
    Outcome Check(const Target& target, const string& predicate, std::optional<TermId> range = {}) const
    {
        const string context = Context(target.path, target.definitions);
        if (!context.empty()) {
            auto path = Query(context, Status::Feasible, Status::Unreachable);
            if (path.status != Status::Feasible) return path;
        }
        auto values = plan.inputs;
        for (auto def : target.definitions) values.push_back(def.variable);
        return Query(context + "(assert (not " + predicate + "))\n",
            Status::Counterexample, Status::Proved, values, range);
    }
};
} // namespace

Outcome CheckFormula(const ProofPlan& plan, const Encoding& encoding, const SolverOptions& options,
                     const std::string& formula, Status sat, Status unsat,
                     const std::vector<TermId>& values)
{
    return Session{plan, options, encoding}.Query("(assert " + formula + ")\n", sat, unsat, values);
}

Report Verify(const ProofPlan& plan, const SolverOptions& options)
{
    try {
        const auto encoding = Encode(plan);
        Session session{plan, options, encoding};
        //A poisoned entry (an unsupported precondition) never reaches the
        //solver; the remaining clean goals are still checked below.
        Report report{plan.entryUnknown
            ? Outcome{Status::Unknown, "depends on unsupported construct"}
            : session.Query("", Status::Feasible, Status::Contradictory)};
        if (!plan.entryUnknown && report.entry.status != Status::Feasible) return report;
        for (const auto& goal : plan.goals) {
            //A tainted obligation carries no trustworthy state; report it
            //without asking the solver, so no stale fact can prove it.
            if (goal.tainted) {
                report.goals.push_back({Status::Unknown, "depends on unsupported construct"});
                continue;
            }
            report.goals.push_back(session.Check(goal, Name(goal.predicate)));
            const auto status = report.goals.back().status;
            if (goal.kind == GoalKind::CallPrecondition && status != Status::Proved &&
                status != Status::Unreachable) return report;
        }
        for (const auto& range : plan.ranges) {
            if (range.tainted) {
                report.ranges.push_back({Status::Unknown, "depends on unsupported construct"});
                continue;
            }
            const auto id = range.operation;
            report.ranges.push_back(session.Check(range,
                InRange(plan.terms.at(id).type, session.encoding.exact.at(id)), id));
        }
        return report;
    } catch (const Unsupported& e) {
        return {{Status::Unsupported, e.what()}};
    }
}
} // namespace nlang::verification
