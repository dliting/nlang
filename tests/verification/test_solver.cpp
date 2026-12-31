/*---
    Verify real resolved functions and produce a replay for the NVM.
---*/
#include "Encoding.h"
#include <nlang/compiler/Solver.h>
#include <nlang/runtime/Runtime.h>
#include <nlang/compiler/CastInfo.h>
#include <nlang/compiler/ModuleBuilder.h>
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/SnMisc.h>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
namespace nlang::verification {
void CheckContractAudit(const std::string&, BuildParams&, const SolverOptions&);
}
using namespace nlang;
using namespace nlang::verification;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(#x); } while (false)
static CallReport checkCalls(const std::string& source, BuildParams& params,
                             const SolverOptions& options, const std::string& name) {
    ListCompileLogger log;
    ModuleBuilder builder(params, log);
    CHECK(builder.AnalyzeSource(source));
    for (auto& member : builder.TreeRootView().Members())
        if (member.Kind() == NK_Function && member.Name() == name)
            return VerifyCalls(static_cast<const SnFunction&>(member), options);
    throw std::runtime_error("missing caller");
}

static void TestCrlfSourceAnalyzes(const std::string& stdlibDir) {
    //R-7: AnalyzeSource hands the scanner raw bytes through
    //OpenString, which skipped OpenFile's line-ending normalization —
    //a CRLF source (the verifier reads source files itself, as does
    //this test) failed with a syntax error at the first CR on every
    //platform whose reads keep the bytes (Linux), while the same
    //file compiled fine through OpenFile. The ingestion contract is
    //one function on both scanner entries: in-memory text analyzes
    //exactly like the same text compiled from a file.
    const std::string crlf =
        "int f(int a) { return a + 1; }\r\n"
        "int main() { return f(2); }\r\n";
    BuildParams params;
    params.m_SourceFiles.push_back("crlf.n");
    params.m_sOutputModule = "crlfcase";
    params.m_sStdLibDir = stdlibDir;
    ListCompileLogger logger;
    ModuleBuilder builder(params, logger);
    const bool ok = builder.AnalyzeSource(crlf);
    if (!ok)
        for (auto it = logger.cbegin(); it != logger.cend(); ++it)
            std::cerr << "crlf: " << (*it)->FullMessage() << "\n";
    CHECK(ok);
}

int main(int argc, char** argv) {
    if (argc != 6) return 2;
    Runtime::StaticInit();
    TypeCastInfo::StaticInit();
    try {
        TestCrlfSourceAnalyzes(argv[2]);
        std::ifstream file(argv[1]);
        std::string source((std::istreambuf_iterator<char>(file)), {});
        BuildParams params;
        params.m_SourceFiles.push_back("solver.n");
        params.m_sOutputModule = "cases";
        params.m_sStdLibDir = argv[2];
        ListCompileLogger logger;
        ModuleBuilder builder(params, logger);
        CHECK(builder.AnalyzeSource(source));
        std::map<std::string, ProofPlan> plans;
        for (auto& f : builder.TreeRootView().Members()) {
            if (f.Kind() != NK_Function || f.IsImported()) continue;
            auto& fn = static_cast<const SnFunction&>(f);
            if (fn.Body()) plans.emplace(fn.Name(), Generate(fn));
        }
        const auto& good = plans.at("canRead");
        CHECK(good.diagnostics.empty() && !good.entryUnknown
              && good.ranges.size() == 1);
        CHECK(good.ranges.at(0).path.empty());
        CHECK(good.ranges.at(0).site.line == 4);
        CHECK(plans.at("lazy").ranges.at(0).path.at(0).truth);
        const auto encoding = Encode(good);
        CHECK(encoding.preamble.find("2147483647") != std::string::npos);
        SolverOptions options{argv[3]};
        CHECK(Verify(good, SolverOptions{"missing-z3.exe"}).entry.status == Status::ToolError);
        const auto tool = std::filesystem::path(argv[4]);
        auto simulate = [&](const std::string& mode) {
            const auto file = std::filesystem::path(argv[5]).parent_path() / (mode + tool.extension().string());
            std::filesystem::copy_file(tool, file, std::filesystem::copy_options::overwrite_existing);
            SolverOptions fixture{file};
            if (mode == "slow") fixture.timeout = std::chrono::milliseconds(5);
            return Verify(plans.at("single"), fixture);
        };
        for (auto mode : {"fail", "broken", "stderr"})
            CHECK(simulate(mode).entry.status == Status::ToolError);
        for (auto mode : {"unknown", "slow"})
            CHECK(simulate(mode).entry.status == Status::Unknown);
        for (auto mode : {"garbage", "overflow"})
            CHECK(simulate(mode).goals.at(0).status == Status::ToolError);
        options.timeout = std::chrono::milliseconds(0);
        CHECK(Verify(good, options).entry.status == Status::Unknown);
        CHECK(!plans.at("accepted").diagnostics.empty());
        auto blocked = checkCalls(source, params, options, "accepted");
        CHECK(!blocked.complete && blocked.functions.front().report.entry.status == Status::Unknown);
        CHECK(!checkCalls(source, params, options, "externalCaller").complete);
        options.timeout = SolverOptions{}.timeout;
        std::ifstream baselineFile(std::filesystem::path(argv[1]).parent_path() / "baseline.n");
        CHECK(baselineFile);
        CheckContractAudit(std::string(std::istreambuf_iterator<char>(baselineFile), {}), params, options);
        if (std::string(argv[3]) == "-") return 0;
        CHECK(checkCalls(source, params, options, "accepted").complete);
        auto rejected = checkCalls(source, params, options, "rejected");
        CHECK(!rejected.complete);
        CHECK(rejected.functions.back().report.goals.at(0).status == Status::Counterexample);
        CHECK(checkCalls(source, params, options, "skipped").complete);
        CHECK(!checkCalls(source, params, options, "recursive").complete);
        CHECK(!checkCalls(source, params, options, "externalCaller").complete);
        CHECK(checkCalls(source, params, options, "nestedCaller").complete);
        CHECK(!checkCalls(source, params, options, "unpromised").complete);
        CHECK(!checkCalls(source, params, options, "invalidVoid").complete);
        CHECK(rejected.functions.back().plan.goals.at(0).clause.has_value());
        auto named = checkCalls(source, params, options, "namedOverloads");
        CHECK(named.complete && named.functions.size() == 3);
        CHECK(!checkCalls(source, params, options, "impossibleCaller").complete);
        auto twice = checkCalls(source, params, options, "twice");
        CHECK(twice.complete && twice.functions.size() == 2);
        auto broken = source;
        broken.replace(broken.find("count <= remaining"), 18, "count < remaining");
        CHECK(!checkCalls(broken, params, options, "accepted").complete);
        const auto report = Verify(good, options);
        CHECK(report.entry.status == Status::Feasible);
        CHECK(report.goals.size() == 2 && report.goals[0].status == Status::Proved);
        CHECK(report.goals[1].status == Status::Proved);
        CHECK(report.ranges.at(0).status == Status::Proved);
        CHECK(Verify(plans.at("empty"), options).entry.status == Status::Contradictory);
        auto lazy = Verify(plans.at("lazy"), options);

        CHECK(lazy.ranges.back().status == Status::Counterexample);
        CHECK(lazy.ranges.back().exact == "2147483648");
        CHECK(lazy.ranges.back().machine == "-2147483648");

        auto run = [&](const char* name) { return Verify(plans.at(name), options); };
        const auto strict = run("strictRead");
        CHECK(strict.goals.at(1).status == Status::Counterexample);
        const auto& args = strict.goals[1].values;
        CHECK(std::stoll(args[0].decimal) == std::stoll(args[1].decimal) + std::stoll(args[2].decimal));
        const auto wrapped = run("wrapRead");
        std::ofstream replay(argv[5]);
        replay << "import io;\n" << source.substr(0, source.find("int main()")) << "int main() {\n";
        CHECK(replay);
        auto call = [&](const char* name, const Outcome& item, bool expected) {
            const auto& v = item.values;
            replay << "if (" << name << "(" << v.at(0).decimal << ","
                << v.at(1).decimal << "," << v.at(2).decimal << ") != "
                << (expected ? "true" : "false") << ") return 1;\n";
        };
        call("strictRead", strict.goals.at(1), false);
        call("wrapRead", wrapped.goals.at(1), true);
        replay << "if (wrapRead(100,1,2147483647) == false) return 2;\n"
            "if (badPacket(100,20,90) != 110) return 3;\nreturn 0; }\n";
        CHECK(wrapped.goals.at(1).status == Status::Counterexample);
        CHECK(wrapped.ranges.at(1).status == Status::Counterexample);
        const auto noHint = run("noHint");
        CHECK(noHint.goals.size() == 1 && noHint.goals[0].status == Status::Proved);
        CHECK(noHint.ranges.size() == 1 && noHint.ranges[0].status == Status::Proved);
        const auto packet = run("packetSize");
        CHECK(packet.goals.size() == 8);
        for (const auto& goal : packet.goals) CHECK(goal.status == Status::Proved);
        CHECK(run("badPacket").goals.at(5).status == Status::Counterexample);
        CHECK(run("overwrite").goals.at(1).status == Status::Counterexample);
        CHECK(run("merge").goals.at(1).status == Status::Counterexample);
        CHECK(run("early").goals.at(0).status == Status::Counterexample);
        const auto contradiction = run("contradiction");
        CHECK(contradiction.goals.at(0).status == Status::Counterexample);
        CHECK(contradiction.goals.at(1).status == Status::Counterexample);
        CHECK(contradiction.goals.at(2).status == Status::Unreachable);
        CHECK(run("partial").entry.status == Status::Unsupported);
        for (auto name : {"wide", "unsignedIdentity", "division"}) {
            auto check = run(name);
            CHECK(!check.goals.empty());
            for (const auto& item : check.goals) CHECK(item.status == Status::Proved);
        }
        std::cout << "PASS\n";
    } catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
