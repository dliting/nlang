#include <nlang/compiler/Verification.h>
#include <nlang/runtime/Runtime.h>
#include <nlang/compiler/CastInfo.h>
#include <nlang/compiler/ModuleBuilder.h>
#include <nlang/compiler/BuildEnvironment.h>
#include <nlang/compiler/SnMisc.h>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
using namespace nlang;
using namespace nlang::verification;
#define CHECK(x) do { if (!(x)) throw std::runtime_error(#x); } while (false)
//Only the small, non-overflowing packet fixture is evaluated here.
using Values = std::map<TermId, int>;
static int evaluate(const ProofPlan& plan, TermId id, const Values& values) {
    const auto& expr = plan.terms.at(id).expression;
    if (auto* literal = std::get_if<Literal>(&expr)) return std::stoi(literal->decimal);
    if (auto* lift = std::get_if<Conversion>(&expr)) return evaluate(plan, lift->operand, values);
    if (std::holds_alternative<Symbol>(expr)) return values.at(id);
    const auto& op = std::get<Operation>(expr);
    auto left = evaluate(plan, op.left, values);
    auto right = evaluate(plan, op.right.value(), values);
    switch (op.op) {
    case SnBinaryExpr::OP_Sub: return left - right;
    case SnBinaryExpr::OP_Add: return left + right;
    case SnBinaryExpr::OP_Greater: return left > right;
    case SnBinaryExpr::OP_LessEqual: return left <= right;
    default: throw std::runtime_error("unexpected packet operation");
    }
}
static void checkPacket(const ProofPlan& plan, bool mutated) {
    CHECK(plan.diagnostics.empty() && plan.goals.size() == 8);
    const auto& goal = plan.goals[5];
    CHECK(goal.site.file == "cases.n" && goal.site.line == 15 && goal.site.column == 5);
    CHECK(goal.kind == GoalKind::Assertion && goal.path.size() == 2);
    Values values{{plan.inputs[0],100},{plan.inputs[1],20},{plan.inputs[2],90}};
    for (auto def : goal.definitions)
        values[def.variable] = evaluate(plan, def.value, values);
    CHECK(values.at(goal.definitions.back().variable) == 80);
    CHECK(!goal.path[0].truth && !goal.path[1].truth);
    CHECK(!evaluate(plan, goal.path[0].condition, values));
    CHECK(evaluate(plan, goal.path[1].condition, values) == !mutated);
    const auto& test = std::get<Operation>(plan.terms[goal.predicate].expression);
    CHECK(evaluate(plan, test.left, values) == 110);
    CHECK(!evaluate(plan, goal.predicate, values));
    CHECK(plan.goals[0].exit->line == 8 && plan.goals[3].exit->line == 14);
    CHECK(plan.goals[6].exit->line == 17);
}
static const Symbol& compared(const ProofPlan& plan, size_t i) {
    const auto& test = std::get<Operation>(plan.terms.at(plan.goals.at(i).predicate).expression);
    auto id = std::get<Conversion>(plan.terms.at(test.left).expression).operand;
    return std::get<Symbol>(plan.terms.at(id).expression);
}
int main(int argc, char** argv) {
    if (argc != 3) return 2;
    Runtime::StaticInit();
    TypeCastInfo::StaticInit();
    try {
        std::map<std::string, ProofPlan> plans;
        {
            std::ifstream file(argv[1]);
            std::string source((std::istreambuf_iterator<char>(file)), {});
            auto mutant = source.substr(0, source.find("@requires(x"));
            mutant.replace(mutant.find("packetSize"), 10, "badPacket");
            mutant.replace(mutant.find("body > remaining"), 16, "body > size");
            source += "\n" + mutant;
            BuildParams params;
            params.m_SourceFiles.push_back("cases.n");
            params.m_sOutputModule = "cases";
            params.m_sStdLibDir = argv[2];
            ListCompileLogger logger;
            ModuleBuilder builder(params, logger);
            CHECK(builder.AnalyzeSource(source));
            for (auto& f : builder.TreeRootView().Members()) {
                if (f.Kind() != NK_Function) continue;
                auto& fn = static_cast<const SnFunction&>(f);
                if (!fn.Body() || !fn.Location() || f.IsImported()) continue;
                if (fn.Name() == "merge") {
                    auto limited = Generate(fn, Limits{1, 10});
                    CHECK(!limited.diagnostics.empty() || limited.entryUnknown);
                }
                if (fn.Name() == "negativeIndex") {
                    //v0.17.5: array read/write content must be keyed by
                    //the WRAPPED coordinate (ite(i<0,i+len,i)), or a
                    //negative store proves a stale value at the same
                    //positive element.
                    Limits limits;
                    limits.nvm = &builder.Registry();
                    auto indexed = Generate(fn, limits);
                    CHECK(!indexed.writes.empty() && !indexed.reads.empty());
                    CHECK(std::holds_alternative<Select>(
                        indexed.terms.at(indexed.writes[0].index).expression));
                    CHECK(std::holds_alternative<Select>(
                        indexed.terms.at(indexed.reads[0].index).expression));
                }
                plans.emplace(fn.Name(), Generate(fn));
            }
        }
        for(auto& [name,p] : plans) {
            if (!p.diagnostics.empty()) std::cout << name << ": " << p.diagnostics.front().message << " at " << p.diagnostics.front().site.line << "\n";
        }
        auto& packet = plans.at("packetSize");
        CHECK(packet.diagnostics.empty() && packet.goals.size() == 8);
        CHECK(packet.inputs.size() == 3 && packet.preconditions.size() == 1);
        CHECK(packet.goals[2].kind == GoalKind::Assertion);
        CHECK(packet.goals[2].path.size() == 1);
        CHECK(packet.goals[5].path.size() == 2 && packet.goals[5].site.line == 15);
        CHECK(plans.at("overwrite").goals.size() == 2);
        CHECK(plans.at("merge").goals.size() == 2);
        CHECK(plans.at("early").goals.size() == 3);
        CHECK(plans.at("contradiction").goals.size() == 3);
        CHECK(plans.at("guarded").goals.size() == 1);
        CHECK(plans.at("nested").goals.size() == 2);
        CHECK(!plans.at("unsupported").diagnostics.empty());
        checkPacket(packet, false);
        const auto& bad = plans.at("badPacket");
        CHECK(bad.diagnostics.empty() && bad.goals.size() == 8);
        const auto& goal = bad.goals.at(5);
        CHECK(!goal.path.at(1).truth);
        Values values{{bad.inputs[0],100},{bad.inputs[1],20},{bad.inputs[2],90}};
        for (auto def : goal.definitions)
            values[def.variable] = evaluate(bad, def.value, values);
        CHECK(values.at(goal.definitions.back().variable) == 80);
        CHECK(!evaluate(bad, goal.path.at(1).condition, values));
        CHECK(!evaluate(bad, goal.predicate, values));
        auto& overwrite = plans.at("overwrite");
        CHECK(compared(overwrite, 0).version == 0 && compared(overwrite, 1).version == 1);
        CHECK(overwrite.goals[1].path.empty());
        auto& merge = plans.at("merge");
        CHECK(merge.goals[0].path.at(0).truth && !merge.goals[1].path.at(0).truth);
        CHECK(compared(merge, 0).version == 1 && compared(merge, 1).version == 0);
        auto& early = plans.at("early");
        CHECK(early.goals[0].exit && !early.goals[1].exit && early.goals[2].exit);
        auto& dead = plans.at("contradiction");
        CHECK(dead.goals[1].path.empty() && dead.goals[2].path.size() == 1);
        CHECK(plans.at("guarded").goals.at(0).path.at(0).truth);
        CHECK(!plans.at("guardedOr").goals.at(0).path.at(0).truth);
        auto& nested = plans.at("nested");
        CHECK(compared(nested, 0).declaration != compared(nested, 1).declaration);
        CHECK(compared(nested, 1).version == 1);
        CHECK(plans.at("either").goals.size() == 2);
        const auto& post = plans.at("postInput");
        CHECK(compared(post, 0).version == 1);
        auto& both = plans.at("both");
        CHECK(compared(both, 0).version != compared(both, 1).version);
        const auto& add = plans.at("add");
        CHECK(add.goals.size() == 1);
        const auto& addition = std::get<Operation>(add.terms.at(add.goals[0].definitions.at(0).value).expression);
        CHECK(addition.op == SnBinaryExpr::OP_Add && addition.left == add.inputs[0]);
        const auto& defaults = plans.at("defaults");
        CHECK(defaults.goals.size() == 2);
        for (auto def : defaults.goals[1].definitions)
            CHECK(std::get<Literal>(defaults.terms.at(def.value).expression).decimal == "0");
        const auto& runtime = plans.at("runtimeGuard");
        CHECK(runtime.goals.at(0).kind == GoalKind::RuntimeAssert);
        CHECK(runtime.goals.at(1).path.at(0).condition == runtime.goals[0].predicate);
        const auto& voidExit = plans.at("postVoid");
        CHECK(voidExit.goals.size() == 2 && voidExit.goals[1].exit);
        CHECK(compared(voidExit, 1).version == 0);
        CHECK(!plans.at("partial").diagnostics.empty());
        const auto& normal = plans.at("normal");
        CHECK(normal.goals.at(1).path.at(0).condition == normal.goals.at(0).predicate);
        CHECK(normal.preconditions.at(0).site.line + 1 == normal.preconditions.at(1).site.line);
        const auto& conditional = plans.at("conditional");
        CHECK(conditional.goals.at(1).path.size() == 1);
        auto guard = conditional.goals[1].path[0].condition;
        const auto& implication = std::get<Operation>(conditional.terms.at(guard).expression);
        CHECK(implication.op == SnBinaryExpr::OP_LogicalOr);
        CHECK(implication.right == conditional.goals[0].predicate);
        CHECK(std::get<Operation>(conditional.terms.at(implication.left).expression).op == SnBinaryExpr::OP_LogicalNot);
        std::cout << "PASS\n";
    } catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
