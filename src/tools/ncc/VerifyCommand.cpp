/*---
    Read explicit CI policy and analyze each revision independently.
---*/
#include "VerifyCommand.h"
#include "VerifyOptions.h"
#include "ClassEffects.h"
#include "VerifyProperties.h"
#include <nlang/compiler/ContractAudit.h>
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/ModuleBuilder.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/Logger.h>
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/compiler/TranslationUnit.h>
#include "tinyxml2.h"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <sstream>
#include <stdexcept>

namespace nlang {
namespace {
using namespace verification;
namespace fs = std::filesystem;
using std::string;
using verifyopt::Options;
using verifyopt::Parse;
using verifyopt::CommandLine;
#include "IoHostChecks.inc"

struct Target {
    Baseline baseline;
    std::optional<ClassEffects> effects;
    std::vector<Example> examples;
    std::map<string, size_t> required;
    //A policy-named target expects obligations: an empty plan reports
    //MissingProperty. A default-range target with nothing to check is
    //simply passed (v0.16.32 §2).
    bool policy = false;
    //v0.16.33 §4: an AI draft without independent grounding; strict refuses it.
    bool pending = false;
};
using Targets = std::map<string, Target>;

struct Check {
    string function, property, status, reason;
    Site location{};
    std::map<string, string> values;
    string target;
    std::vector<size_t> related;
    std::vector<Decision> path;
    string category;
};

string Quote(const string& value)
{
    const char* digits = "0123456789abcdef";
    string text = "\"";
    for (unsigned char c : value) {
        if (c < 32) {
            text += "\\u00";
            text += digits[c >> 4];
            text += digits[c & 15];
        } else {
            if (c == '"' || c == '\\') text += '\\';
            text += static_cast<char>(c);
        }
    }
    return text + '"';
}

#include "VerificationSummary.inc"
#include "VerificationOutput.inc"

#include "VerifyPolicy.inc"

string StatusName(Status status)
{
    switch (status) {
    case Status::Proved: return "Verified";
    case Status::Counterexample: return "Failed";
    case Status::Feasible: return "Feasible";
    case Status::Contradictory: return "EmptyDomain";
    case Status::Unsupported: return "Unsupported";
    case Status::Unreachable: return "Unreachable";
    case Status::ToolError: return "ToolError";
    default: return "Unknown";
    }
}

string Property(GoalKind kind)
{
    switch (kind) {
    case GoalKind::Assertion: return "assertion";
    case GoalKind::RuntimeAssert: return "runtime_assert";
    case GoalKind::Postcondition: return "normal_return";
    case GoalKind::ExceptionEscape: return "exception_escape";
    case GoalKind::ClassInvariant: return "class_invariant";
    case GoalKind::LoopEntry: return "loop_entry";
    case GoalKind::LoopPreservation: return "loop_preservation";
    case GoalKind::MeasureNonnegative: return "measure_nonnegative";
    case GoalKind::MeasureDecrease: return "measure_decrease";
    case GoalKind::ArrayNonnull: return "array_nonnull";
    case GoalKind::ArrayBounds: return "array_bounds";
    case GoalKind::NullReceiver: return "null_receiver";
    case GoalKind::NonzeroDivisor: return "nonzero_divisor";
    case GoalKind::CallPrecondition: return "call_precondition";
    }
    throw std::runtime_error("unknown goal");
}

Check Describe(const string& fn, const string& property, const Outcome& outcome, const ProofPlan& plan)
{
    Check item{fn, property, StatusName(outcome.status), outcome.detail};
    for (const auto& value : outcome.values) {
        const auto& symbol = std::get<Symbol>(plan.terms.at(value.id).expression);
        auto key = symbol.name;
        if (item.values.count(key)) key += "#" + std::to_string(value.id);
        item.values.emplace(key, value.decimal);
    }
    return item;
}

void ReportFunction(Output& out, const FunctionReport& function)
{
    const auto& report = function.report;
    const auto& plan = function.plan;
    for (const auto& event : plan.boundaries) out.assumptions.events.emplace_back(function.name, event);
    for (const auto& dep : plan.trustedDependencies) out.trusted.calls.emplace_back(function.name, dep);
    for (const auto& thrown : plan.throws)
        out.exceptions.push_back({function.name, thrown.exception, thrown.site});
    auto entry = Describe(function.name, "entry", report.entry, plan);
    out.Add(std::move(entry));
    for (size_t i = 0; i < report.goals.size(); ++i) {
        const auto& goal = plan.goals.at(i);
        auto item = Describe(function.name, Property(goal.kind), report.goals[i], plan);
        item.location = goal.site;
        item.path = goal.path;
        if (goal.exit) item.related.push_back(goal.exit->line);
        if (goal.clause) item.related.push_back(goal.clause->line);
        out.Add(std::move(item));
    }
    for (size_t i = 0; i < report.ranges.size(); ++i) {
        const auto& outcome = report.ranges[i];
        auto item = Describe(function.name, "machine_range", outcome, plan);
        item.location = plan.ranges.at(i).site;
        item.path = plan.ranges.at(i).path;
        if (outcome.status == Status::Counterexample) item.status = "MayWrap";
        if (outcome.exact) item.values["$exact"] = *outcome.exact;
        if (outcome.machine) item.values["$machine"] = *outcome.machine;
        out.Add(std::move(item));
    }
    //Unsupported constructs are reported once per poisoned path. The other
    //rows keep their own results, so a real defect is never hidden by them.
    for (const auto& diagnostic : plan.diagnostics) {
        Check item{function.name, diagnostic.property, "Unsupported", diagnostic.message};
        item.location = diagnostic.site;
        item.category = diagnostic.category;
        out.Add(std::move(item));
    }
}

void Compare(Output& out, const SnFunction& fn, const Target& target, const SolverOptions& solver)
{
    const auto audit = AuditContracts(target.baseline, fn, target.examples, solver);
    auto record = [&](const string& property, const Outcome& result) {
        out.Add(Describe(TargetKey(fn), property, result, audit.symbols));
    };
    record("baseline_entry", audit.baselineEntry);
    record("candidate_entry", audit.entry);
    if (audit.baselineEntry.status != Status::Feasible || audit.entry.status != Status::Feasible) return;
    record("input_domain", audit.domain);
    record("return_guarantee", audit.guarantee);
    for (auto& example : audit.examples) {
        auto item = Describe(TargetKey(fn), "example:" + example.name, example.evidence, audit.symbols);
        switch (example.status) {
        case ExampleStatus::Matched: item.status = "Verified"; break;
        case ExampleStatus::Excluded: item.status = "Excluded"; break;
        case ExampleStatus::UnexpectedlyAccepted: item.status = "UnexpectedlyAccepted"; break;
        case ExampleStatus::WrongExpectation: item.status = "ExampleConflict"; break;
        case ExampleStatus::Ambiguous: item.status = "Ambiguous"; break;
        case ExampleStatus::Invalid: item.status = "InvalidExample"; break;
        case ExampleStatus::Inconclusive: break;
        }
        out.Add(std::move(item));
    }
}

using Functions = std::map<string, const SnFunction*>;

//v0.16.32 §2: the analysis scope is the sources named on the command
//line. Stdlib units parse into the same tree but stay trusted
//infrastructure — the old namespace-only default predicate excluded
//their class members implicitly, and the all-functions range needs the
//scope named explicitly. Keys compare case-insensitively on Windows,
//where the same file arrives under different spellings.
string ScopeKey(const fs::path& path)
{
    string key = fs::absolute(path).lexically_normal().u8string();
#ifdef _WIN32
    for (auto& c : key)
        if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
#endif
    return key;
}

bool InScope(const SyntaxNode& node, const std::set<string>& scope)
{
    auto* loc = dynamic_cast<const ScriptLocation*>(node.Location());
    if (!loc) return false;
    return scope.count(ScopeKey(fs::u8path(loc->m_pTransUnit
        ? loc->m_pTransUnit->FilePath() : loc->m_sFileName))) > 0;
}

Functions Index(const ModuleBuilder& builder, const std::set<string>& scope)
{
    Functions functions;
    for (const auto& field : builder.TreeRootView().Members()) {
        if (field.IsImported()) continue;
        if (field.Kind() == NK_ClassDecl) {
            const auto& cls = static_cast<const SnClassDecl&>(field);
            for (const auto& m : cls.Members()) {
                if (m.Kind() != NK_Function) continue;
                const auto& fn = static_cast<const SnFunction&>(m);
                if (!InScope(fn, scope)) continue;
                auto [it, inserted] = functions.try_emplace(TargetKey(fn), &fn);
                if (!inserted) it->second = nullptr;
            }
        }
        if (field.Kind() != NK_Function) continue;
        const auto& fn = static_cast<const SnFunction&>(field);
        if (!InScope(fn, scope)) continue;
        auto [it, inserted] = functions.try_emplace(TargetKey(fn), &fn);
        if (!inserted) it->second = nullptr;
    }
    return functions;
}

#include "VerificationIndex.inc"
#include "ObjectChecks.inc"

//Per-run graphs: the report summary JSON and, since v0.16.33 §1, the
//review face's affected-caller lists — one walk each over the finished
//tree, from the same call graph the --verification-index face reports.
void ReportGraphs(Output& output, ModuleBuilder& builder)
{
    VerificationSummary graph;
    graph.Visit(builder.TreeRootView());
    output.summary = graph.Json();
    VerificationIndex calls;
    calls.Visit(builder.TreeRootView());
    for (const auto& entry : calls.entries)
        for (auto* edge : entry.edges) {
            auto it = calls.ids.find(edge);
            if (it != calls.ids.end())
                output.callers[calls.entries[it->second].name].insert(entry.name);
        }
}

void Analyze(const fs::path& file, const string& stdlib, const std::function<void(const Functions&, Limits)>& use,
             Output* output = nullptr, const SolverOptions* solver = nullptr,
             const std::vector<fs::path>& dependencies = {}, bool nvm = false, bool io = false,
             string* index = nullptr)
{
    //Binary mode: the scanner normalizes line endings itself (R-7), and
    //the Windows text-mode Ctrl-Z-as-EOF truncation must not reach it.
    std::ifstream input(file, std::ios::binary);
    if (!input) throw std::runtime_error("cannot open " + file.u8string());
    string text((std::istreambuf_iterator<char>(input)), {});
    BuildParams params;
    params.m_SourceFiles.push_back(file.u8string());
    for (const auto& dep : dependencies) {
        std::ifstream in(dep, std::ios::binary);
        if (!in || !fs::is_regular_file(dep)) throw std::runtime_error("missing dependency");
        string contents((std::istreambuf_iterator<char>(in)), {});
        if (contents.find('\0') != string::npos) throw std::runtime_error("invalid dependency");
        params.m_SourceFiles.push_back(dep.u8string());
    }
    params.m_sOutputModule = file.stem().u8string();
    params.m_sStdLibDir = stdlib;
    StreamCompileLogger logger(std::cerr);
    ModuleBuilder builder(params, logger);
    if (text.find('\0') != string::npos ||
        !(dependencies.empty() ? builder.AnalyzeSource(text) : builder.AnalyzeFiles()))
        throw std::runtime_error("source analysis failed");
    std::set<string> scope{ScopeKey(file)};
    for (const auto& dep : dependencies) scope.insert(ScopeKey(dep));
    if (index) {
        VerificationIndex graph;
        graph.Visit(builder.TreeRootView());
        *index = graph.Json(Index(builder, scope));
        return;
    }
    Limits limits;
    if (nvm) limits.nvm = &builder.Registry();
    limits.ioHasInput = io;
    if (output && solver) InterfaceChecks(*output, builder, *solver, limits);
    if (output) ReportGraphs(*output, builder);
    use(Index(builder, scope), limits);
}

void VerifySelected(Output& out, const SnFunction& fn, const Target& target, const Options& opts, Limits limits)
{
    out.target = TargetKey(fn);
    const auto calls = VerifyCalls(fn, opts.solver, limits);
    for (const auto& function : calls.functions) ReportFunction(out, function);
    const auto& plan = calls.functions.back().plan;
    auto present = Properties(fn);
    if (target.policy && plan.goals.empty() && plan.diagnostics.empty())
        out.Add({TargetKey(fn), "scope", "MissingProperty", "no proof obligations"});
    //v0.16.33 §4: a pending draft cannot ground a strict pass; inert without --strict.
    if (opts.strict && target.pending)
        out.Add({TargetKey(fn), "scope", "MissingProperty", "pending example needs confirmation"});
    if (opts.strict && calls.complete) {
        //An assertion can produce several paths, or none after an early return.
        std::set<std::pair<size_t, size_t>> proved;
        const auto& outcomes = calls.functions.back().report.goals;
        for (size_t i = 0; i < outcomes.size(); ++i) {
            const auto& g = plan.goals[i];
            if (g.kind == GoalKind::Assertion && outcomes[i].status == Status::Proved)
                proved.emplace(g.site.line, g.site.column);
        }
        if (proved.size() < present["assertion"])
            out.Add({TargetKey(fn), "assertion", "MissingProperty", "assertion has no verified path"});
    }
    for (const auto& required : target.required)
        if (present[required.first] < required.second)
            out.Add({TargetKey(fn), required.first, "MissingProperty", "protected property removed"});
    if (target.baseline) Compare(out, fn, target, opts.solver);
    out.target.clear();
}

//Baseline pass: pin each policy target's required properties against
//the baseline image; method targets capture their class effects
//instead. Missing or ambiguous names are reported, not fatal.
void AdoptBaselineTargets(Output& out, Targets& targets,
                          const Functions& functions)
{
    for (auto& entry : targets) {
        auto it = functions.find(entry.first);
        if (it == functions.end() || !it->second) {
            out.Add({entry.first, "baseline", "MissingTarget", "missing or ambiguous baseline"});
            continue;
        }
        if (IsClassMember(*it->second)) {
            if (!entry.second.examples.empty()) throw std::runtime_error("method examples unsupported");
            entry.second.effects.emplace(*it->second);
            continue;
        }
        entry.second.baseline = CaptureBaseline(*it->second);
        entry.second.required = Properties(*it->second);
    }
}

//Verify pass: each target resolves against the compiled program —
//class-effect targets diff their writes and promises, the rest verify
//under the policy's limits.
void CheckTargets(Output& out, Targets& targets, const Functions& functions,
                  const Options& opts, Limits limits)
{
    for (auto& entry : targets) {
        auto it = functions.find(entry.first);
        if (it == functions.end() || !it->second)
            out.Add({entry.first, "scope", "MissingTarget", "missing or ambiguous function"});
        else if (entry.second.effects) {
            ClassEffects now(*it->second);
            auto& old = *entry.second.effects;
            if (now.promises != old.promises)
                out.Add({entry.first, "class_contract", "Failed", "protected class clauses changed"});
            for (auto& name : now.writes)
                if (!old.writes.count(name))
                    out.Add({entry.first, "write_scope", "Failed", "additional write to " + name});
        } else VerifySelected(out, *it->second, entry.second, opts, limits);
    }
}

//v0.16.33 §1: the specification-diff report over existing evidence rows
//(Compare + MissingProperty guards); it names kinds and attaches callers.
void BuildReview(Output& out)
{
    for (const auto& row : out.checks) {
        string kind;
        if (row.property == "input_domain" && !Successful(row.status))
            kind = "strengthened_precondition";
        else if (row.property == "return_guarantee" && !Successful(row.status))
            kind = "weakened_postcondition";
        else if (row.property.rfind("example:", 0) == 0) {
            if (row.status == "Excluded") kind = "excluded_example";
            else if (row.status == "WrongExpectation" || row.status == "ExampleConflict" ||
                     row.status == "UnexpectedlyAccepted")
                kind = "conflicting_example";
        //v0.16.33 sec5: a scope row is a coverage gap, not a clause change.
        } else if (row.status == "MissingProperty" && row.property != "scope")
            kind = "removed_property";
        else if ((row.property == "baseline_entry" || row.property == "candidate_entry") &&
                 row.status == "EmptyDomain")
            kind = "contradictory_precondition";
        if (kind.empty()) continue;
        ReviewEntry item{row.function, kind, row.property, row.status, {}};
        auto callers = out.callers.find(row.function);
        if (callers != out.callers.end())
            for (const auto& caller : callers->second) item.callers.push_back(caller);
        out.review.push_back(std::move(item));
    }
}

void Run(Output& out, const Options& opts, const string& stdlib)
{
    Targets targets;
    if (!opts.policy.empty()) {
        fs::path baseline;
        targets = ReadPolicy(opts.policy, baseline);
        for (auto& [name, entry] : targets) entry.policy = true;
        Analyze(baseline, stdlib, [&](const Functions& functions, Limits) {
            AdoptBaselineTargets(out, targets, functions);
            for (const auto& [name, entry] : targets)
                if (entry.policy) out.claiming.insert(name);
        });
    }
    Analyze(opts.source, stdlib, [&](const Functions& functions, Limits limits) {
        //Contract clauses make a function's checks merge claims; policy
        //targets claim unconditionally (strict must not pass on less
        //checking, design §7.2).
        for (const auto& entry : functions)
            if (entry.second && !Properties(*entry.second).empty())
                out.claiming.insert(entry.first);
        for (const auto& [name, entry] : targets)
            if (entry.policy) out.claiming.insert(name);
        if (opts.policy.empty())
            //v0.16.32 §2: the default range is every namespace-level
            //function defined in the analyzed sources — contract clauses
            //add obligations, they no longer gate targeting. Class
            //methods stay on their receiver-aware paths (class-invariant
            //surface and interface conformance check them already);
            //walking them receiver-less here double-reported and
            //downgraded verified bodies, so they join the sweep only
            //with the object model (v0.16.34, batch 2 steps 5-7).
            //Ambiguous signatures (null) are still not targets; a face
            //without an analyzable body — bodyless, generic, native —
            //stays a trusted dependency (HasProofBody callers unchanged).
            for (auto& entry : functions)
                if (entry.second && !IsClassMember(*entry.second) &&
                    HasAnalyzableBody(*entry.second))
                    targets.emplace(entry.first, Target{});
        for (const auto& name : opts.deferred) {
            auto it = functions.find(name);
            if (it == functions.end() || !it->second || !targets.erase(name))
                throw std::runtime_error("invalid deferred target: " + name);
        }
        CheckTargets(out, targets, functions, opts, limits);
    }, &out, &opts.solver, opts.dependencies, opts.nvm, !opts.ioReference.empty());
    if (opts.review) BuildReview(out);
}
} // namespace

int VerifyCommand(int argc, char** argv, const std::string& stdlib)
{
    Output out;
    //Modes and --format=json may sit anywhere on the command line
    //(the project spelling puts -p first: ncc -p x.nproj --verify).
    const auto has = [argc, argv](const char* flag) {
        return std::any_of(argv + 1, argv + argc,
                           [flag](const char* a) { return string(a) == flag; });
    };
    const bool preview = has("--verification-preview");
    bool json = has("--format=json");
    bool repair = false;
    try {
        const auto opts = Parse(argc, argv, preview);
        repair = opts.repairTask;
        out.command = CommandLine(argc, argv);
        if (has("--verification-index")) {
            if (opts.nvm || !opts.policy.empty()) throw std::runtime_error("standard mode only");
            string index;
            Analyze(opts.source, stdlib, {}, nullptr, nullptr, opts.dependencies, false, false, &index);
            std::cout << index << "\n";
            return 0;
        }
        if (preview && (opts.nvm || !opts.policy.empty()))
            throw std::runtime_error("preview requires standard verification");
        out.mode = opts.nvm ? "conditional" : opts.strict ? "strict" : opts.policy.empty() ? "standard" : "policy";
        CheckIoHost(opts, stdlib);
        Run(out, opts, stdlib);
        if (preview) return out.Print(true, &opts.deferred);
        CheckIoHost(opts, stdlib);
    } catch (const std::exception& error) {
        if (preview || has("--verification-index")) {
            std::cerr << error.what() << "\n";
            return 1;
        }
        out.Add({"", "configuration", "Error", error.what()});
    }
    return out.Print(json, nullptr, repair);
}
} // namespace nlang
