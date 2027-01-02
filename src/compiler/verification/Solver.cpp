/*---
    Interpret satisfiability separately for inputs, paths and violations.
---*/
#include "ContractPair.h"
#include "SolverSession.h"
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

//A command z3 refuses comes back as an (error "...") s-expression in the
//answer slot; surface its text instead of a bare malformed-response
//fault, so a query naming undeclared constants diagnoses itself.
string AskChecked(SolverSession& solver, const string& command)
{
    auto raw = solver.Ask(command);
    std::istringstream probe(raw);
    string tag;
    probe >> std::ws >> tag;
    if (tag == "(error")
        throw std::runtime_error("solver rejected the query: " + raw);
    return raw;
}

struct Session {
    const ProofPlan& plan;
    const Encoding& encoding;
    SolverSession& solver;

    //One obligation in its own push/pop frame: the preamble and the
    //frame's assumptions stay asserted, so a sat verdict feeds get-value
    //IN THE SAME SESSION instead of replaying the query in a second
    //process (design §2). ToolTimeout kills the process; every later
    //exchange then fails the same way rather than partially verifying.
    Outcome Query(const string& assumptions, Status sat, Status unsat,
                  const std::vector<TermId>& values = {}, std::optional<TermId> range = {}) const
    {
        try {
            solver.Send("(push)\n");
            solver.Send(assumptions);
            Reader first(AskChecked(solver, "(check-sat)\n"));
            const auto answer = first.Atom();
            first.End();
            if (answer == "unknown") {
                solver.Send("(pop)\n");
                return {Status::Unknown, "solver returned unknown"};
            }
            if (answer == "unsat") {
                solver.Send("(pop)\n");
                return {unsat};
            }
            first.Require(answer == "sat");
            Outcome result{sat};
            if (!values.empty() || range) {
                if (range)
                    solver.Send("(define-fun exact () Int "
                        + encoding.exact.at(*range) + ")\n");
                string request = "(get-value (";
                for (auto id : values) request += Name(id) + " ";
                if (range) request += "exact " + Name(*range) + " ";
                request += "))\n";
                const auto raw = AskChecked(solver, request);
                                Reader model(raw);
                model.Require(model.Take('('));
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
            }
            solver.Send("(pop)\n");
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

Outcome CheckFormula(const ProofPlan& plan, const Encoding& encoding, SolverSession& solver,
                     const std::string& formula, Status sat, Status unsat,
                     const std::vector<TermId>& values)
{
    return Session{plan, encoding, solver}.Query("(assert " + formula + ")\n", sat, unsat, values);
}

//The goal walk of Verify: tainted obligations carry no trustworthy
//state, so they are reported without asking the solver — no stale
//fact can prove them. A failed call precondition stops the walk
//(returns false): the entry is already defective and the partial
//report stands.
bool CheckGoalList(const ProofPlan& plan, Session& session, Report& report)
{
    for (const auto& goal : plan.goals) {
        if (goal.tainted) {
            report.goals.push_back({Status::Unknown, "depends on unsupported construct"});
            continue;
        }
        report.goals.push_back(session.Check(goal, Name(goal.predicate)));
        const auto status = report.goals.back().status;
        if (goal.kind == GoalKind::CallPrecondition && status != Status::Proved &&
            status != Status::Unreachable) return false;
    }
    return true;
}

//The range walk: same taint rule; each operation's in-range goal asks
//the session with the operation's exact value in scope.
void CheckRangeList(const ProofPlan& plan, Session& session, Report& report)
{
    for (const auto& range : plan.ranges) {
        if (range.tainted) {
            report.ranges.push_back({Status::Unknown, "depends on unsupported construct"});
            continue;
        }
        const auto id = range.operation;
        report.ranges.push_back(session.Check(range,
            InRange(plan.terms.at(id).type, session.encoding.exact.at(id)), id));
    }
}

Report Verify(const ProofPlan& plan, const SolverOptions& options)
{
    try {
        const auto encoding = Encode(plan);
        //One solver process for the whole verification (design §2): its
        //construction failures map straight to the entry outcome, the
        //per-exchange faults surface through Query as before.
        SolverSession solver{options};
        Session session{plan, encoding, solver};
        //The preamble (declarations, background axioms, contract
        //clauses) rides the session once; every later query only adds
        //its own frame (design §2). File mode replayed it per run -
        //a stateful session asserts it exactly one time instead.
        solver.Send(encoding.preamble);
        //A poisoned entry (an unsupported precondition) never reaches the
        //solver; the remaining clean goals are still checked below.
        Report report{plan.entryUnknown
            ? Outcome{Status::Unknown, "depends on unsupported construct"}
            : session.Query("", Status::Feasible, Status::Contradictory)};
        if (!plan.entryUnknown && report.entry.status != Status::Feasible) return report;
        if (!CheckGoalList(plan, session, report)) return report;
        CheckRangeList(plan, session, report);
        return report;
    } catch (const Unsupported& e) {
        return {{Status::Unsupported, e.what()}};
    } catch (const ToolTimeout&) {
        //A zero or blown budget at session construction (no query ran).
        return {{Status::Unknown, "solver timeout"}};
    } catch (const std::runtime_error& e) {
        return {{Status::ToolError, e.what()}};
    }
}
} // namespace nlang::verification
