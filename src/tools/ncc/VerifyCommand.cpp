/*---
    Read explicit CI policy and analyze each revision independently.
---*/
#include "VerifyCommand.h"
#include "ClassEffects.h"
#include <nlang/compiler/ContractAudit.h>
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/ModuleBuilder.h>
#include <nlang/compiler/SnMisc.h>
#include <nlang/compiler/Logger.h>
#include <nlang/compiler/ScriptLocation.h>
#include <nlang/compiler/TranslationUnit.h>
#include "tinyxml2.h"
#include <algorithm>
#include <charconv>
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
struct Options {
    fs::path source, policy, runtime, ioReference, ioNative;
    std::vector<fs::path> dependencies;
    SolverOptions solver;
    std::set<string> deferred;
    bool strict = false;
    bool nvm = false;
};
#include "IoHostChecks.inc"

struct Target {
    Baseline baseline;
    std::optional<ClassEffects> effects;
    std::vector<Example> examples;
    std::map<string, size_t> required;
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

fs::path DefaultSolver()
{
    auto* env = std::getenv("PATH");
    if (!env) return {};
#ifdef _WIN32
    constexpr auto separator = ';';
    constexpr auto file = "z3.exe";
#else
    constexpr auto separator = ':';
    constexpr auto file = "z3";
#endif
    std::istringstream paths(env);
    for (string dir; std::getline(paths, dir, separator); ) {
        auto path = fs::u8path(dir) / file;
        if (!dir.empty() && path.is_absolute() && fs::is_regular_file(path)) return path;
    }
    return {};
}

Options Parse(int argc, char** argv)
{
    Options opts;
    for (int i = 2; i < argc; ++i) {
        string arg = argv[i];
        auto next = [&]() -> string {
            if (++i == argc) throw std::runtime_error("missing option value");
            return argv[i];
        };
        if (arg == "--strict") opts.strict = true;
        else if (arg == "--assume-nvm-boundaries") opts.nvm = true;
        else if (arg == "--format=json") continue;
        else if (arg == "--nvm" || arg == "--io-native" || arg == "--io-reference") {
            auto& path = arg == "--nvm" ? opts.runtime :
                         arg == "--io-native" ? opts.ioNative : opts.ioReference;
            if (!path.empty()) throw std::runtime_error("duplicate " + arg);
            path = fs::u8path(next());
            if (path.empty()) throw std::runtime_error("empty " + arg);
        }
        else if (arg == "--defer" && string(argv[1]) == "--verification-preview") {
            if (!opts.deferred.insert(next()).second) throw std::runtime_error("duplicate deferred target");
        }
        else if (arg == "--dependency") opts.dependencies.push_back(fs::u8path(next()));
        else if (arg == "--policy") opts.policy = fs::u8path(next());
        else if (arg == "--z3") opts.solver.executable = fs::u8path(next());
        else if (arg == "--timeout-ms") {
            auto value = next();
            int ms = 0;
            auto end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, ms);
            if (parsed.ec != std::errc{} || parsed.ptr != end || ms < 0)
                throw std::runtime_error("invalid timeout");
            opts.solver.timeout = std::chrono::milliseconds(ms);
        } else if (arg.empty() || arg.front() == '-' || !opts.source.empty())
            throw std::runtime_error("unexpected argument: " + arg);
        else opts.source = fs::u8path(arg);
    }
    if (opts.source.empty()) throw std::runtime_error("missing source file");
    if ((!opts.runtime.empty() || !opts.ioNative.empty() || !opts.ioReference.empty()) &&
        (!opts.nvm || opts.runtime.empty() || opts.ioNative.empty() || opts.ioReference.empty()))
        throw std::runtime_error("io requires --assume-nvm-boundaries --nvm --io-native --io-reference");
    if (opts.nvm && (!opts.policy.empty() || opts.strict))
        throw std::runtime_error("NVM boundary assumptions cannot override verification policy");
    if (opts.strict && opts.policy.empty()) throw std::runtime_error("--strict requires --policy");
    if (opts.solver.executable.empty()) opts.solver.executable = DefaultSolver();
    return opts;
}

string Required(const tinyxml2::XMLElement& node, const char* key)
{
    const char* value = node.Attribute(key);
    if (!value || !*value) throw std::runtime_error(string("missing policy attribute: ") + key);
    return value;
}

void Attributes(const tinyxml2::XMLElement& node, const std::set<string>& allowed)
{
    for (auto* attr = node.FirstAttribute(); attr; attr = attr->Next())
        if (!allowed.count(attr->Name())) throw std::runtime_error("unknown policy attribute");
}

Targets ReadPolicy(const fs::path& file, fs::path& baseline)
{
    tinyxml2::XMLDocument doc;
    if (doc.LoadFile(file.u8string().c_str()) != tinyxml2::XML_SUCCESS)
        throw std::runtime_error("cannot read verification policy");
    const auto* root = doc.FirstChildElement("verification");
    if (!root || doc.RootElement() != root || root->NextSiblingElement())
        throw std::runtime_error("invalid policy root");
    Attributes(*root, {"baseline"});
    baseline = file.parent_path() / fs::u8path(Required(*root, "baseline"));
    Targets targets;
    for (auto* node = root->FirstChildElement(); node; node = node->NextSiblingElement()) {
        if (string(node->Name()) != "target") throw std::runtime_error("unknown policy element");
        Attributes(*node, {"name"});
        auto added = targets.emplace(Required(*node, "name"), Target{});
        if (!added.second) throw std::runtime_error("duplicate verification target");
        std::set<string> ids;
        for (auto* row = node->FirstChildElement(); row; row = row->NextSiblingElement()) {
            if (string(row->Name()) != "example" || row->FirstChildElement())
                throw std::runtime_error("invalid example");
            Attributes(*row, {"name", "inputs", "expected"});
            Example sample{Required(*row, "name")};
            if (!ids.insert(sample.name).second) throw std::runtime_error("duplicate example");
            if (!row->Attribute("inputs")) throw std::runtime_error("missing inputs");
            std::istringstream inputs(row->Attribute("inputs"));
            for (string input; inputs >> input;) sample.inputs.push_back(input);
            if (row->Attribute("expected")) sample.expected = row->Attribute("expected");
            added.first->second.examples.push_back(std::move(sample));
        }
    }
    if (targets.empty()) throw std::runtime_error("empty policy");
    return targets;
}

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

size_t Assertions(const SnStatement* stmt)
{
    if (!stmt) return 0;
    if (stmt->Kind() == NK_AssertStmt)
        return static_cast<const SnAssertStmt*>(stmt)->IsVerification() ? 1 : 0;
    if (stmt->Kind() == NK_IfStmt) {
        const auto& branch = *static_cast<const SnIfStmt*>(stmt);
        return Assertions(branch.ThenStmt()) + Assertions(branch.ElseStmt());
    }
    size_t count = 0;
    if (stmt->Kind() == NK_Paragraph)
        for (auto& child : static_cast<const SnParagraph*>(stmt)->Statements())
            count += Assertions(&child);
    return count;
}

std::map<string, size_t> Properties(const SnFunction& fn)
{
    std::map<string, size_t> counts;
    for (const auto& clause : fn.Contracts())
        ++counts[clause->AssertionMode() == SnAssertStmt::Mode::Decreases ? "decreases" :
            clause->AssertionMode() == SnAssertStmt::Mode::Requires ? "requires" : "ensures"];
    const auto assertions = Assertions(fn.Body());
    if (assertions) counts["assertion"] = assertions;
    return counts;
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

Functions Index(const ModuleBuilder& builder)
{
    Functions functions;
    for (const auto& field : builder.TreeRootView().Members()) {
        if (field.IsImported()) continue;
        if (field.Kind() == NK_ClassDecl) {
            const auto& cls = static_cast<const SnClassDecl&>(field);
            for (const auto& m : cls.Members()) {
                if (m.Kind() != NK_Function) continue;
                const auto& fn = static_cast<const SnFunction&>(m);
                auto [it, inserted] = functions.try_emplace(TargetKey(fn), &fn);
                if (!inserted) it->second = nullptr;
            }
        }
        if (field.Kind() != NK_Function) continue;
        const auto& fn = static_cast<const SnFunction&>(field);
        auto [it, inserted] = functions.try_emplace(TargetKey(fn), &fn);
        if (!inserted) it->second = nullptr;
    }
    return functions;
}

#include "VerificationIndex.inc"
#include "ObjectChecks.inc"

void Analyze(const fs::path& file, const string& stdlib, const std::function<void(const Functions&, Limits)>& use,
             Output* output = nullptr, const SolverOptions* solver = nullptr,
             const std::vector<fs::path>& dependencies = {}, bool nvm = false, bool io = false,
             string* index = nullptr)
{
    std::ifstream input(file);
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
    if (index) {
        VerificationIndex graph;
        graph.Visit(builder.TreeRootView());
        *index = graph.Json(Index(builder));
        return;
    }
    Limits limits;
    if (nvm) limits.nvm = &builder.Registry();
    limits.ioHasInput = io;
    if (output && solver) InterfaceChecks(*output, builder, *solver, limits);
    if (output) {
        VerificationSummary graph;
        graph.Visit(builder.TreeRootView());
        output->summary = graph.Json();
    }
    use(Index(builder), limits);
}

void VerifySelected(Output& out, const SnFunction& fn, const Target& target, const Options& opts, Limits limits)
{
    out.target = TargetKey(fn);
    const auto calls = VerifyCalls(fn, opts.solver, limits);
    for (const auto& function : calls.functions) ReportFunction(out, function);
    if (!calls.complete) out.blocked = true;
    const auto& plan = calls.functions.back().plan;
    auto present = Properties(fn);
    if (plan.goals.empty() && plan.diagnostics.empty())
        out.Add({TargetKey(fn), "scope", "MissingProperty", "no proof obligations"});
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

void Run(Output& out, const Options& opts, const string& stdlib)
{
    Targets targets;
    if (!opts.policy.empty()) {
        fs::path baseline;
        targets = ReadPolicy(opts.policy, baseline);
        Analyze(baseline, stdlib, [&](const Functions& functions, Limits) {
            for (auto& entry : targets) {
                auto it = functions.find(entry.first);
                if (it == functions.end() || !it->second) {
                    out.Add({entry.first, "baseline", "MissingTarget", "missing or ambiguous baseline"});
                    continue;
                }
                if (entry.first.find('.') != string::npos) {
                    if (!entry.second.examples.empty()) throw std::runtime_error("method examples unsupported");
                    entry.second.effects.emplace(*it->second);
                    continue;
                }
                entry.second.baseline = CaptureBaseline(*it->second);
                entry.second.required = Properties(*it->second);
            }
        });
    }
    Analyze(opts.source, stdlib, [&](const Functions& functions, Limits limits) {
        if (opts.policy.empty())
            //Ambiguous signatures (null) are not targets: they are reported
            //only when a policy or --defer names them.
            for (auto& entry : functions)
                if (entry.second && dynamic_cast<const SnNamespace*>(entry.second->Parent()) &&
                    !Properties(*entry.second).empty())
                    targets.emplace(entry.first, Target{});
        for (const auto& name : opts.deferred) {
            auto it = functions.find(name);
            if (it == functions.end() || !it->second || !targets.erase(name))
                throw std::runtime_error("invalid deferred target: " + name);
        }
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
    }, &out, &opts.solver, opts.dependencies, opts.nvm, !opts.ioReference.empty());
}
} // namespace

int VerifyCommand(int argc, char** argv, const std::string& stdlib)
{
    Output out;
    const bool preview = string(argv[1]) == "--verification-preview";
    bool json = false;
    for (int i = 2; i < argc; ++i) json |= string(argv[i]) == "--format=json";
    try {
        const auto opts = Parse(argc, argv);
        if (string(argv[1]) == "--verification-index") {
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
        if (preview || string(argv[1]) == "--verification-index") {
            std::cerr << error.what() << "\n";
            return 1;
        }
        out.Add({"", "configuration", "Error", error.what()});
    }
    return out.Print(json);
}
} // namespace nlang
