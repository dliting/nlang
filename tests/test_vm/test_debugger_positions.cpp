// --- v0.13.22 Task 6: the arrival check owns the statement checkpoints ---
// OP_DebugInfo is gone: the dispatch loop consults the line table's
// statement-start bitmap per instruction (FireOnStatementArrival), so
// the checkpoint, the anchor and the record are one thing. This TU pins
// the removal (no opcode named "debug" anywhere in the encoding), the
// arrival rules of docs/dev/debugger_position_metadata_design.md §到达
// 规则 (a fresh frame checks its first instruction; a resumed one is
// exempt exactly once; a blocking-native park/re-entry stops its
// statement exactly once) and the per-statement granularity (statements
// sharing one line each stop).
#include "test_debugger_common.h"
#include <nlang/core/BytecodeOps.h>
#include <nlang/core/BytecodeStrides.h>
#include <nlang/vm/NativeHost.h>
#include <cstring>
#include <string>

using namespace nlang;

namespace {

//The statement checkpoints of a single-context run, in order, as
//" S<line>/d<depth>" — the trace shape the probes pin.
class TraceHooks : public IDebugHooks {
public:
    std::string trace;
    void OnStatement(const DebugStopInfo& s, IVmDebugView&) override {
        trace += " S" + std::to_string(s.line) + "/d"
            + std::to_string(s.depth);
    }
    void OnThrow(const DebugStopInfo& s, IVmDebugView&) override {
        trace += " T" + std::to_string(s.line);
    }
};

//void natPark() — parks the context once through the blocking-native
//protocol (a pure-deadline parkForIo) and answers the wake's re-entry.
//The re-entry RE-EXECUTES this call (the dispatch loop pins pc at it —
//net R7), so the statement whose first instruction is this call must
//not checkpoint twice for one park.
void NatParkOnce(NativeHost* host, uint8_t* ret, const uint8_t* args,
                 int argc) {
    (void)args; (void)argc;
    const long long deadline = host->nowMs(host) + 80;
    if (host->parkForIo(host, -1, 0, deadline, 1) == 0)
        return;   //interest registered — return; the VM parks the context
    const int32_t done = 1;   //re-entry after the wake: the park is done
    std::memcpy(ret, &done, sizeof(done));
}

//Every byte of [0, 256) resolves to an opcode name, and none of them is
//"debug": the instruction is gone from the encoding, and value 37 (its
//old encoding) belongs to the opcode that shifted into its slot.
void TestNoDebugInfoOpcode() {
    TEST(no_debug_info_opcode);
    for (int value = 0; value < 256; ++value) {
        const char* name = OpCodeName(static_cast<OpCode>(value));
        CHECK(std::string(name) != "debug",
              "opcode " + std::to_string(value) + " is still named "
              + name);
    }
    BuildOutcome b = buildSource("pos_nodesc",
        "int main() {\n"        //1
        "    int v = 6;\n"      //2
        "    return v + 1;\n"   //3
        "}\n");                 //4
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("pos_nodesc");
    bool whole = true;
    for (const CompiledFunction& fn : mod.functions) {
        size_t pc = 0;
        while (pc < fn.bytecode.size()) {
            try {
                pc += InstructionStride(
                    static_cast<OpCode>(fn.bytecode[pc]));
            } catch (const std::exception&) {
                FAIL(fn.name + ": byte " + std::to_string(pc)
                     + " resolves to no stride group");
                whole = false;
                break;
            }
        }
        if (!whole)
            break;
        if (pc != fn.bytecode.size()) {
            FAIL(fn.name + ": the stride walk overshot the bytecode");
            whole = false;
            break;
        }
    }
    CHECK(whole, "a function's bytecode does not walk to its end");
    PASS();
}

//A blocking native parks mid-call; the wake re-enters at the call
//instruction and re-executes it. The statement (a bare call — its first
//instruction IS the call) stops exactly once: the re-entry is the one
//offset the arrival check exempts.
void TestResumeDoesNotDoubleStop() {
    TEST(resume_does_not_double_stop);
    BuildOutcome b = buildSource("pos_resume",
        "native void natPark();\n"   //1
        "int main() {\n"             //2
        "    natPark();\n"           //3 — parks inside the call
        "    return 0;\n"            //4
        "}\n");                      //5
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("pos_resume");
    VmExecutor exec;
    exec.RegisterNativeBlocking("pos_resume.natPark", &NatParkOnce);
    TraceHooks hooks;
    exec.SetDebugHooks(&hooks);
    CHECK(exec.Execute(mod) == 0, "the program ran to its exit");
    CHECK(hooks.trace == " S3/d1 S4/d1",
          "trace [" + hooks.trace + "] (want [ S3/d1 S4/d1]) — the parked "
          "statement must not checkpoint again on the wake's re-entry");
    PASS();
}

//A fresh frame's first instruction is a real arrival even though its
//resume offset is 0 and its in-flight pc is still the kNoOpPc sentinel:
//main's first statement reports before anything else runs.
void TestNewFrameFirstInstructionChecked() {
    TEST(new_frame_first_instruction_checked);
    BuildOutcome b = buildSource("pos_fresh",
        "int main() {\n"      //1
        "    return 5;\n"     //2
        "}\n");               //3
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("pos_fresh");
    VmExecutor exec;
    TraceHooks hooks;
    exec.SetDebugHooks(&hooks);
    CHECK(exec.Execute(mod) == 5, "the program ran to its exit");
    CHECK(hooks.trace == " S2/d1",
          "trace [" + hooks.trace + "] (want [ S2/d1]) — a fresh frame "
          "checks its first instruction despite resume offset 0");
    PASS();
}

//Statements sharing one line are distinct positions: both initializers
//of a multi-declarator stop, and the line number is theirs each time.
void TestSameLineStatementsEachStop() {
    TEST(same_line_statements_each_stop);
    BuildOutcome b = buildSource("pos_sameline",
        "int main() {\n"            //1
        "    int a = 1, b = 2;\n"   //2 — two statements, one line
        "    return a + b;\n"       //3
        "}\n");                     //4
    CHECK(b.ok, b.diagnostics);
    CompiledModule mod = loadBuilt("pos_sameline");
    VmExecutor exec;
    TraceHooks hooks;
    exec.SetDebugHooks(&hooks);
    CHECK(exec.Execute(mod) == 3, "the program ran to its exit");
    CHECK(hooks.trace == " S2/d1 S2/d1 S3/d1",
          "trace [" + hooks.trace + "] (want [ S2/d1 S2/d1 S3/d1]) — "
          "both initializers of one line are statements of their own");
    PASS();
}

} // namespace

void run_debugger_positions_tests() {
    TestNoDebugInfoOpcode();
    TestResumeDoesNotDoubleStop();
    TestNewFrameFirstInstructionChecked();
    TestSameLineStatementsEachStop();
}
