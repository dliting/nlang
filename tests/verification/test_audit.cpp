/*---
    Compare independently resolved program revisions against reviewed examples.
---*/
#include <nlang/compiler/ContractAudit.h>
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/ModuleBuilder.h>
#include <nlang/compiler/SnMisc.h>
#include <stdexcept>
#include <string>
#include <vector>

namespace nlang::verification {
namespace {
const std::vector<Example> reads{
    {"R1", {"8", "6", "2"}, "true"},
    {"R2", {"8", "6", "3"}, "false"},
    {"R3", {"8", "8", "0"}, "true"},
    {"R4", {"8", "9", "0"}, "false"},
    {"R5", {"0", "0", "0"}, "true"},
    {"R6", {"100", "1", "2147483647"}, "false"},
    {"R7", {"8", "-1", "1"}, std::nullopt}
};

const SnFunction& resolveRead(ModuleBuilder& builder, const std::string& text)
{
    if (!builder.AnalyzeSource(text)) throw std::runtime_error("fixture did not compile");
    for (const auto& member : builder.TreeRootView().Members())
        if (member.Kind() == NK_Function && member.Name() == "canRead")
            return static_cast<const SnFunction&>(member);
    throw std::runtime_error("missing canRead");
}

std::string change(std::string source, const std::string& old, const std::string& replacement)
{
    const auto pos = source.find(old);
    if (pos == std::string::npos) throw std::runtime_error("missing mutation site");
    return source.replace(pos, old.size(), replacement);
}
} // namespace

void CheckContractAudit(const std::string& baseline, BuildParams& params, const SolverOptions& options)
{
    ListCompileLogger log;
    Baseline old;
    {
        ModuleBuilder oldBuilder(params, log);
        old = CaptureBaseline(resolveRead(oldBuilder, baseline));
    }
    auto compare = [&](const std::string& candidate) {
        ModuleBuilder currentBuilder(params, log);
        const auto& current = resolveRead(currentBuilder, candidate);
        return AuditContracts(old, current, reads, options);
    };
    {
        ModuleBuilder b(params, log);
        const auto& fn = resolveRead(b, baseline);
        SolverOptions timed = options;
        timed.timeout = std::chrono::milliseconds(0);
        const auto unknown = AuditContracts(old, fn, {}, timed);
        if (unknown.compatible || unknown.entry.status != Status::Unknown)
            throw std::runtime_error("inconclusive comparison accepted");
        if (std::string("-") == options.executable.string()) return;
        const auto bad = AuditContracts(old, fn, {{"bad", {"8", "6", "2)"}, "true"}}, options);
        if (bad.compatible || bad.examples.at(0).status != ExampleStatus::Invalid)
            throw std::runtime_error("invalid integer accepted");
    }
    const auto unchanged = compare(baseline);
    if (!unchanged.compatible) {
        for (const auto& item : unchanged.examples)
            if (item.status != ExampleStatus::Matched)
                throw std::runtime_error(item.name + " " + item.evidence.detail + " " + std::to_string(int(item.status)));
        throw std::runtime_error("unchanged baseline rejected: " + unchanged.entry.detail + " " +
            unchanged.baselineEntry.detail + " " + unchanged.domain.detail + " " + unchanged.guarantee.detail);
    }
    auto strict = change(baseline, "count <= size - offset", "count < size - offset");
    strict = change(strict, "count <= size", "count < size");
    const auto synced = compare(strict);
    if (synced.compatible || synced.examples.at(0).status != ExampleStatus::WrongExpectation ||
        synced.guarantee.status != Status::Counterexample)
        throw std::runtime_error("synchronized mutation escaped");
    const auto narrowed = compare(change(baseline, "count >= 0", "count >= 0 && offset < size"));
    if (narrowed.compatible || narrowed.domain.status != Status::Counterexample)
        throw std::runtime_error("lost old inputs");
    for (int i : {2, 3, 4})
        if (narrowed.examples.at(i).status != ExampleStatus::Excluded)
            throw std::runtime_error("excluded example skipped");
    const auto empty = compare(change(baseline, "count >= 0", "count >= 0 && count < 0"));
    if (empty.compatible || empty.entry.status != Status::Contradictory)
        throw std::runtime_error("contradictory input domain");
    auto weak = change(baseline, "result ==", "!result ||");
    weak = change(weak, "count <= size - offset", "false");
    const auto weakened = compare(weak);
    if (weakened.examples.at(0).evidence.values.back().decimal != "false")
        throw std::runtime_error("missing incorrect return model");
    if (weakened.compatible || weakened.guarantee.status != Status::Counterexample ||
        weakened.examples.at(0).status != ExampleStatus::Ambiguous)
        throw std::runtime_error("weaker guarantee escaped");
}
} // namespace nlang::verification
