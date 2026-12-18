// --- v0.13.22 debug-position probes (design §六.1) ---
// The observable behavior of multi-line `try`, `return;` leaving a
// finally, nested finally, try-catch inside finally, a captured catch
// variable, empty catch/finally bodies, static-local init failure and
// the four loop kinds, pinned BEFORE the line table replaces the
// statement anchors. Each later switch (backtrace, breakpoints, the
// arrival check) re-pins the rows the design's behavior table (§五)
// lists as changed and must leave every other row byte-identical.
#include "test_debugger_common.h"

using namespace nlang;

namespace {

//Every statement checkpoint as " S<line>/d<depth>" and every throw as
//" T<line>", joined into one comparable trace.
class TraceHooks : public IDebugHooks {
public:
    std::string trace;
    void OnStatement(const DebugStopInfo& s, IVmDebugView&) override {
        trace += " S" + std::to_string(s.line) + "/d" + std::to_string(s.depth);
    }
    void OnThrow(const DebugStopInfo& s, IVmDebugView&) override {
        trace += " T" + std::to_string(s.line);
    }
};

struct ProbeRun {
    bool ok = false;        //the build succeeded
    std::string trace;      //the checkpoints and throws, in order
    int exitCode = -1;      //the program's result (-1 when it escaped)
    std::string frames;     //uncaught backtrace as "func:line|func:line"
    std::string what;       //build diagnostics or the uncaught exception text
};

//"  at <module>.<func> (<file>:<line>)" rows -> "<func>:line", joined
//with '|' (path-independent, innermost first).
std::string FrameLines(const std::string& backtrace) {
    std::string out;
    size_t pos = 0;
    while ((pos = backtrace.find("  at ", pos)) != std::string::npos) {
        const size_t nameBegin = pos + 5;
        const size_t open = backtrace.find(" (", nameBegin);
        const size_t close = backtrace.find(')', open);
        if (open == std::string::npos || close == std::string::npos) break;
        const size_t dot = backtrace.rfind('.', open);
        const size_t colon = backtrace.rfind(':', close);
        if (!out.empty()) out += '|';
        out += backtrace.substr(dot + 1, open - dot - 1) + ":"
            + backtrace.substr(colon + 1, close - colon - 1);
        pos = close + 1;
    }
    return out;
}

//Compile `src` under `tag` and run it under a TraceHooks recorder.
ProbeRun RunProbe(const std::string& tag, const std::string& src) {
    ProbeRun run;
    BuildOutcome b = buildSource(tag, src);
    if (!b.ok) {
        run.what = "build failed: " + b.diagnostics;
        return run;
    }
    run.ok = true;
    CompiledModule mod = loadBuilt(tag);
    VmExecutor exec;
    TraceHooks hooks;
    exec.SetDebugHooks(&hooks);
    try {
        run.exitCode = exec.Execute(mod);
    } catch (const std::exception& e) {
        run.what = e.what();
    }
    run.trace = hooks.trace;
    run.frames = FrameLines(exec.Backtrace());
    return run;
}

//One probe = one source + the trace, exit code and (uncaught) backtrace
//lines it must produce. The line numbers in the source comments are the
//pins.
void CheckProbe(const char* name, const std::string& tag,
    const std::string& src, const char* trace, int exitCode,
    const char* frames) {
    std::cerr << "  " << name << " ... ";
    ProbeRun run = RunProbe(tag, src);
    if (!run.ok) { FAIL(run.what); return; }
    CHECK(run.exitCode == exitCode,
          "exit " + std::to_string(run.exitCode) + " (want "
          + std::to_string(exitCode) + "): " + run.what);
    CHECK(run.trace == trace,
          "trace [" + run.trace + "] (want [" + trace + "])");
    CHECK(run.frames == frames,
          "frames [" + run.frames + "] (want [" + frames + "])");
    PASS();
}

} // namespace

//Multi-line `try {`: the try line's record and the block's first
//statement's record share one offset, so the arrival check fires once
//and the stop reports the statement (§五 row 1). A breakpoint on line
//3 still binds, because the group keeps line 3's record.
void ProbeTryMultiline() {
    CheckProbe("probe_try_multiline", "probe_try_multiline",
        "int main() {\n"          //1
        "    int r = 0;\n"        //2
        "    try {\n"             //3
        "        r = 1;\n"        //4
        "    } catch (Exception e) {\n"  //5
        "        r = 2;\n"        //6
        "    }\n"                 //7
        "    return r;\n"         //8
        "}\n",                    //9
        " S2/d1 S4/d1 S8/d1", 1, "");
}

//`return 1;` leaving a finally region: the try line's record shares
//the return statement's offset, so one stop reports the return; the
//inline finally copy then stops on its own statement (§五 row 2 keeps
//the frame line on the return).
void ProbeReturnFinally() {
    CheckProbe("probe_return_finally", "probe_return_finally",
        "int main() {\n"          //1
        "    int log = 0;\n"      //2
        "    try {\n"             //3
        "        return 1;\n"     //4
        "    } finally {\n"       //5
        "        log = 7;\n"      //6
        "    }\n"                 //7
        "}\n",                    //8
        " S2/d1 S4/d1 S6/d1", 1, "");
}

//The bare hand-offs §五 row 2 names — `return;`, `break;` and
//`continue;` leaving a try/finally region — have no result expression
//to evaluate first, so their statement record opens at the current
//offset: exactly where the inline finally copy starts. The group
//reports the copy's first statement line (stepping lands directly in
//the body), and the hand-off line keeps its own record in the group,
//so a breakpoint set there still binds and fires at that moment. A
//value return differs: `return 1;` gives its line its own position
//ahead of the copy, which is why ProbeReturnFinally stops there first.
void ProbeBareHandoffsLeaveFinally() {
    CheckProbe("probe_bare_return_finally", "probe_bare_return_finally",
        "void g() {\n"            //1
        "    int log = 0;\n"      //2
        "    try {\n"             //3
        "        return;\n"       //4
        "    } finally {\n"       //5
        "        log = 7;\n"      //6
        "    }\n"                 //7
        "}\n"                     //8
        "int main() {\n"          //9
        "    g();\n"              //10
        "    return 0;\n"         //11
        "}\n",                    //12
        " S10/d1 S2/d2 S6/d2 S11/d1", 0, "");
    CheckProbe("probe_break_finally", "probe_break_finally",
        "int main() {\n"          //1
        "    int n = 0;\n"        //2
        "    while (n < 5) {\n"   //3
        "        try {\n"         //4
        "            break;\n"    //5
        "        } finally {\n"   //6
        "            n = n + 1;\n"  //7
        "        }\n"             //8
        "    }\n"                 //9
        "    return n;\n"         //10
        "}\n",                    //11
        " S2/d1 S3/d1 S7/d1 S10/d1", 1, "");
    CheckProbe("probe_continue_finally", "probe_continue_finally",
        "int main() {\n"          //1
        "    int s = 0;\n"        //2
        "    int n = 0;\n"        //3
        "    while (n < 3) {\n"   //4
        "        n = n + 1;\n"    //5
        "        try {\n"         //6
        "            continue;\n" //7
        "        } finally {\n"   //8
        "            s = s + 1;\n"  //9
        "        }\n"             //10
        "        s = s + 100;\n"  //11
        "    }\n"                 //12
        "    return s;\n"         //13
        "}\n",                    //14
        " S2/d1 S3/d1 S4/d1 S5/d1 S9/d1 S4/d1 S5/d1 S9/d1"
        " S4/d1 S5/d1 S9/d1 S4/d1 S13/d1", 3, "");
}

//Design §三's nested finally: X() throws on line 7. The outer try, the
//inner try and the throwing statement open at one offset, so f's entry
//is a single arrival reporting line 7 (§五 row 1). Every handler entry
//remembers the throw point, so both finally exception paths report the
//throwing statement: the rethrow pauses report line 7 (§五 row 4) and
//the uncaught backtrace names f there (§五 row 3). Before the table
//each pause and the frame line named the last finally statement (9 and
//12). The thrower's own frame leaves the text backtrace when a handler
//is entered (a rule the switch leaves alone).
void ProbeNestedFinally() {
    CheckProbe("probe_nested_finally", "probe_nested_finally",
        "int X() {\n"             //1
        "    throw Exception(\"x\");\n"  //2
        "}\n"                     //3
        "int f() {\n"             //4
        "    try {\n"             //5
        "        try {\n"         //6
        "            X();\n"      //7
        "        } finally {\n"   //8
        "            int a = 1;\n"  //9
        "        }\n"             //10
        "    } finally {\n"       //11
        "        int b = 2;\n"    //12
        "    }\n"                 //13
        "    return 0;\n"         //14
        "}\n"                     //15
        "int main() {\n"          //16
        "    return f();\n"       //17
        "}\n",                    //18
        " S17/d1 S7/d2 S2/d3 T2 S9/d2 T7 S12/d2 T7",
        -1, "f:7|main:17");
}

//A try-catch inside the finally that catches nothing: both try lines
//share their first statement's offset, so each region opens with one
//stop on the statement. The outer exception still escapes; the rethrow
//pause and the frame line are the outer throw's line (4), not the
//finally's last statement (7).
void ProbeTryCatchInFinally() {
    CheckProbe("probe_try_catch_in_finally", "probe_try_catch_in_finally",
        "int main() {\n"          //1
        "    int r = 0;\n"        //2
        "    try {\n"             //3
        "        throw Exception(\"outer\");\n"  //4
        "    } finally {\n"       //5
        "        try {\n"         //6
        "            r = 1;\n"    //7
        "        } catch (Exception e) {\n"  //8
        "            r = 2;\n"    //9
        "        }\n"             //10
        "    }\n"                 //11
        "    return r;\n"         //12
        "}\n",                    //13
        " S2/d1 S4/d1 T4 S7/d1 T4", -1, "main:4");
}

//The finally's own try-catch catches a NEW exception (a throw statement
//is illegal inside a finally, so the new one is VM-raised): its handler
//entry is popped when the catch clause ends, so the outer exception's
//throw point survives (design §三) — the rethrow pause and the frame
//line are line 5 again. Before the switch both named the catch
//statement's line (10).
void ProbeFinallyCatchesNewException() {
    CheckProbe("probe_finally_new_exc", "probe_finally_new_exc",
        "int main() {\n"          //1
        "    int r = 0;\n"        //2
        "    int z = 0;\n"        //3
        "    try {\n"             //4
        "        throw Exception(\"outer\");\n"  //5
        "    } finally {\n"       //6
        "        try {\n"         //7
        "            r = 1 / z;\n"  //8
        "        } catch (DivByZeroException e) {\n"  //9
        "            r = 2;\n"    //10
        "        }\n"             //11
        "    }\n"                 //12
        "    return r;\n"         //13
        "}\n",                    //14
        " S2/d1 S3/d1 S5/d1 T5 S8/d1 T8 S10/d1 T5",
        -1, "main:5");
}

//A catch filter's trampoline is compiler-generated code: no statement
//owns it, its interval carries line 0. keep() throws from inside it,
//so the frame sits in that interval when the uncaught backtrace asks
//for its line — the answer is the throw point the filter runs for
//(line 7). No handler was entered yet, so the line can only come from
//the search origin. (The filter's own throw does not pause: a throw
//mid-unwind never freezes.)
void ProbeSyntheticIntervalReportsThrowPoint() {
    CheckProbe("probe_filter_throw", "probe_filter_throw",
        "bool keep(Exception e) {\n"  //1
        "    throw Exception(\"filter\");\n"  //2
        "}\n"                     //3
        "int main() {\n"          //4
        "    int r = 0;\n"        //5
        "    try {\n"             //6
        "        r = 1 / 0;\n"    //7
        "    } catch (DivByZeroException e) when (keep(e)) {\n"  //8
        "        r = 2;\n"        //9
        "    }\n"                 //10
        "    return r;\n"         //11
        "}\n",                    //12
        " S5/d1 S7/d1 T7 S2/d2", -1, "keep:2|main:7");
}

//The caller's line while a callee runs: the call instruction's own
//interval. X() is called as a bare statement — after the call's own
//tail (the result store, ParaEnd) the next instruction already belongs
//to `return 0;` — so a position read off the instruction that follows
//the statement would name line 6.
void ProbeCallerLineAtLastInstruction() {
    CheckProbe("probe_caller_at_call", "probe_caller_at_call",
        "void X() {\n"            //1
        "    throw Exception(\"x\");\n"  //2
        "}\n"                     //3
        "int caller() {\n"        //4
        "    X();\n"              //5
        "    return 0;\n"         //6
        "}\n"                     //7
        "int main() {\n"          //8
        "    return caller();\n"  //9
        "}\n",                    //10
        " S9/d1 S5/d2 S2/d3 T2", -1, "X:2|caller:5|main:9");
}

//A catch variable captured by a closure: the capture copy ahead of
//the catch body is synthetic code that no record covers, so it fires
//no stop.
void ProbeCapturedCatch() {
    CheckProbe("probe_captured_catch", "probe_captured_catch",
        "int main() {\n"          //1
        "    string msg = \"\";\n"  //2
        "    try {\n"             //3
        "        throw Exception(\"cap\");\n"  //4
        "    } catch (Exception e) {\n"  //5
        "        func<string> get = () -> e.message;\n"  //6
        "        msg = get();\n"  //7
        "    }\n"                 //8
        "    if (msg == \"cap\") {\n"  //9
        "        return 7;\n"     //10
        "    }\n"                 //11
        "    return 0;\n"         //12
        "}\n",                    //13
        " S2/d1 S4/d1 T4 S6/d1 S7/d1 S6/d2 S9/d1 S10/d1", 7, "");
}

//Empty catch and finally bodies: only the guarded statements stop.
void ProbeEmptyBodies() {
    CheckProbe("probe_empty_bodies", "probe_empty_bodies",
        "int main() {\n"          //1
        "    int r = 0;\n"        //2
        "    try {\n"             //3
        "        r = 1;\n"        //4
        "    } catch (Exception e) {\n"  //5
        "    }\n"                 //6
        "    try {\n"             //7
        "        r = 2;\n"        //8
        "    } finally {\n"       //9
        "    }\n"                 //10
        "    return r;\n"         //11
        "}\n",                    //12
        " S2/d1 S4/d1 S8/d1 S11/d1", 2, "");
}

//Static-local init failure: the frame line is the initializing
//statement (an "unchanged" row of §五 — the failure handler is
//synthetic code after the init statements).
void ProbeStaticLocalFail() {
    CheckProbe("probe_static_local_fail", "probe_static_local_fail",
        "int boom() {\n"          //1
        "    throw Exception(\"slot\");\n"  //2
        "}\n"                     //3
        "int holder() {\n"        //4
        "    static int x = boom();\n"  //5
        "    return x;\n"         //6
        "}\n"                     //7
        "int main() {\n"          //8
        "    return holder();\n"  //9
        "}\n",                    //10
        " S9/d1 S5/d2 S2/d3 T2 T5", -1, "holder:5|main:9");
}

//The four loops, two rounds each (the array loop three rounds): every
//round reaches its head, and the arrival check fires the head record
//there. While and for open on their condition, the do-while on its
//tail test, and the foreach head (its step instruction) stops on the
//foreach line every iteration, ahead of the body (§五 row 5; before
//the table the head record existed but no instruction checkpointed
//it, so only the entry stop appeared).
void ProbeLoops() {
    CheckProbe("probe_while_loop", "probe_while_loop",
        "int whileLoop() {\n"     //1
        "    int i = 0;\n"        //2
        "    int s = 0;\n"        //3
        "    while (i < 2) {\n"   //4
        "        s = s + 1;\n"    //5
        "        i = i + 1;\n"    //6
        "    }\n"                 //7
        "    return s;\n"         //8
        "}\n"                     //9
        "int main() {\n"          //10
        "    return whileLoop();\n"  //11
        "}\n",                    //12
        " S11/d1 S2/d2 S3/d2 S4/d2 S5/d2 S6/d2 S4/d2 S5/d2 S6/d2"
        " S4/d2 S8/d2", 2, "");
    CheckProbe("probe_for_loop", "probe_for_loop",
        "int forLoop() {\n"       //1
        "    int s = 0;\n"        //2
        "    for (int i = 0; i < 2; i = i + 1) {\n"  //3
        "        s = s + 1;\n"    //4
        "    }\n"                 //5
        "    return s;\n"         //6
        "}\n"                     //7
        "int main() {\n"          //8
        "    return forLoop();\n"  //9
        "}\n",                    //10
        " S9/d1 S2/d2 S3/d2 S3/d2 S4/d2 S3/d2 S3/d2 S4/d2 S3/d2"
        " S3/d2 S6/d2", 2, "");
    CheckProbe("probe_do_loop", "probe_do_loop",
        "int doLoop() {\n"        //1
        "    int i = 0;\n"        //2
        "    int s = 0;\n"        //3
        "    do {\n"              //4
        "        s = s + 1;\n"    //5
        "        i = i + 1;\n"    //6
        "    } while (i < 2);\n"  //7
        "    return s;\n"         //8
        "}\n"                     //9
        "int main() {\n"          //10
        "    return doLoop();\n"  //11
        "}\n",                    //12
        " S11/d1 S2/d2 S3/d2 S5/d2 S6/d2 S4/d2 S5/d2 S6/d2 S4/d2 S8/d2",
        2, "");
    CheckProbe("probe_foreach_loop", "probe_foreach_loop",
        "int foreachLoop() {\n"   //1
        "    int[] v = int[3];\n"  //2
        "    int s = 0;\n"        //3
        "    foreach (int x in v) {\n"  //4
        "        s = s + x;\n"    //5
        "    }\n"                 //6
        "    return s;\n"         //7
        "}\n"                     //8
        "int main() {\n"          //9
        "    return foreachLoop();\n"  //10
        "}\n",                    //11
        " S10/d1 S2/d2 S3/d2 S4/d2 S4/d2 S5/d2 S4/d2 S5/d2 S4/d2 S5/d2"
        " S4/d2 S7/d2", 0, "");
}

void run_debug_position_probe_tests() {
    ProbeTryMultiline();
    ProbeReturnFinally();
    ProbeBareHandoffsLeaveFinally();
    ProbeNestedFinally();
    ProbeTryCatchInFinally();
    ProbeFinallyCatchesNewException();
    ProbeSyntheticIntervalReportsThrowPoint();
    ProbeCallerLineAtLastInstruction();
    ProbeCapturedCatch();
    ProbeEmptyBodies();
    ProbeStaticLocalFail();
    ProbeLoops();
}
