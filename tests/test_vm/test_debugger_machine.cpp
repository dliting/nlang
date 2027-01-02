// --- ndb debugger tests: machine-mode seam + line protocol ---
// Host I/O seam (output capture + readLine rejection), the ndb
// --machine line protocol, and loop per-iteration anchors.
#include "test_debugger_common.h"

using namespace nlang;

// --- Machine-mode debugging: host I/O seam ---

//Captures what io.printLine emits. IsInputAvailable() keeps the interface
//default (false): output-capable only.
class CapturingHostIo : public IHostIo
{
public:
    std::string captured;
    void OnOutput(std::string_view text) override { captured.append(text); }
};

void test_hostio_output_capture()
{
    //Output bytes arrive verbatim, including the '\n' io.printLine appends.
    TEST(hostio_output_capture);
    BuildOutcome b = buildSource("hostio_print",
        "import io;\n"
        "int main() { io.printLine(\"hi\"); return 0; }\n");
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    //io joins at load time: the entry-unit artifact carries only the
    //import slot, so the closure (io.npkg via STDLIB_DIR) must be
    //linked before execution.
    CompiledModule mod = loadLinked("hostio_print");
    VmExecutor exec;
    CapturingHostIo io;
    exec.SetHostIo(&io);
    CHECK(exec.Execute(mod) == 0, "program result");
    CHECK(io.captured == "hi\n", "expected \"hi\\n\", got: " + io.captured);
    PASS();
}

void test_hostio_readline_rejected()
{
    //A host without input must make io.readLine raise IOException
    //(uncaught here -> NLangThrow escapes Execute) instead of silently
    //consuming the embedder's stream.
    TEST(hostio_readline_rejected);
    BuildOutcome b = buildSource("hostio_readline",
        "import io;\n"
        "int main() { string s = io.readLine(); return 0; }\n");
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    //Same load-time closure as test_hostio_output_capture: io's unit
    //rides in from io.npkg, linked here.
    CompiledModule mod = loadLinked("hostio_readline");
    VmExecutor exec;
    CapturingHostIo io;
    exec.SetHostIo(&io);
    std::string raiseText;
    bool raised = false;
    try {
        exec.Execute(mod);
    } catch (const NLangThrow& ex) {
        raised = true;
        raiseText = ex.what();
    }
    CHECK(raised, "readLine must raise IOException when input is unavailable");
    //Identity pin: the raise must come from the io.readLine site itself,
    //not some other channel that happens to throw. v0.12.4 D8 prefixes the
    //report with the exception type: "IOException: io.readLine: ...".
    CHECK(raiseText.rfind("IOException: io.readLine", 0) == 0,
        "raise must originate at io.readLine, got: " + raiseText);
    PASS();
}
// --- Machine-mode line protocol (ndb --machine) ---

void test_protocol_escape_roundtrip()
{
    //Escape round-trip: the framing metacharacters must survive.
    TEST(protocol_escape_roundtrip);
    const std::string tricky = "a\\b\tc\nd\r";
    const std::string encoded = protocol::EncodeField(tricky);
    CHECK(encoded == "a\\\\b\\tc\\nd\\r", "encode");
    CHECK(protocol::DecodeField(encoded) == tricky, "decode");
    //The decoder stays total over arbitrary input: unknown escapes and a
    //trailing lone backslash pass through verbatim.
    CHECK(protocol::DecodeField("\\x") == "\\x", "unknown escape");
    CHECK(protocol::DecodeField("a\\") == "a\\", "trailing backslash");
    PASS();
}

//Drives MachineFrontEnd in-process (commands from a stringstream, event
//lines from an ostringstream); the embedder sequence mirrors the tool's
//RunMachine: wire, PumpUntilRun, Execute, OnExited. The script must run
//the program to completion — EOF while frozen would quit the whole test
//binary (EOF = session quit by contract; dbg_quit_eof pins that in a
//subprocess instead).
void test_machine_session_roundtrip()
{
    TEST(machine_session_roundtrip);
    BuildOutcome b = buildSource("mach_basic",
        "int main() {\n"               //1
        "    int total = 0;\n"         //2
        "    int i = 7;\n"             //3
        "    total = total + i * 6;\n" //4
        "    return total;\n"          //5
        "}\n");                        //6
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    CompiledModule mod = loadBuilt("mach_basic");
    const std::string src = (scratchDir() / "mach_basic.n").string();
    const std::string escaped = protocol::EncodeField(src);
    std::ostringstream events;
    std::istringstream in(
        "wat\n"                 //unknown command -> err
        "locals\n"              //window-bound before run -> err
        "b " + src + " 99\n"    //past EOF -> unbound receipt
        "b " + src + " 4\n"     //binds the third statement
        "run\n"                 //ends the prelude; initial stop follows
        "bt\n"                  //read at the initial stop (line 2)
        "c\n"                   //resume; the line-4 breakpoint hits
        "locals\n"              //total/i assigned, line 4 not yet run
        "c\n");                 //resume to completion
    MachineFrontEnd front(mod, in, events);
    DebugSessionController controller(mod, front);
    front.SetController(&controller);
    VmExecutor exec;
    exec.SetDebugHooks(&controller);
    front.PumpUntilRun();
    //Embedder contract (RunMachine): session-end events are fired by the
    //embedder around Execute, not by the controller.
    front.OnExited(exec.Execute(mod));

    //Every event is tab-joined with all fields encoded; data tabs are
    //escaped, so a raw tab in the wire is always a field separator.
    const std::string wire = events.str();
    CHECK(wire.find("hello\t2\n") == 0, "hello is the first event");
    CHECK(wire.find("err\tunknown command 'wat'\n") != std::string::npos,
        "unknown commands answer err");
    CHECK(wire.find("err\tView outside the frozen window")
            != std::string::npos,
        "window-bound commands err before run");
    CHECK(wire.find("bp\t0\t" + escaped + "\t99\tunbound\n")
            != std::string::npos,
        "unbound requests report id 0");
    CHECK(wire.find("bp\t1\t" + escaped + "\t4\tbound\n")
            != std::string::npos,
        "bound requests report the receipt");
    CHECK(wire.find("stopped\tinitial\t0\tmach_basic.main\t" + escaped
            + "\t2\t1\t1\t0\n") != std::string::npos,
        "initial stop event (tab-joined fields, contextId last)");
    CHECK(wire.find("frame\t0\tmach_basic.main\t" + escaped + "\t2\t0\n")
            != std::string::npos,
        "bt frame 0 anchors at the initial stop (contextId last)");
    CHECK(wire.find("done\tbt\n") != std::string::npos,
        "bt terminates with done");
    CHECK(wire.find("stopped\tbreakpoint\t1\tmach_basic.main\t" + escaped
            + "\t4\t1\t1\t0\n") != std::string::npos,
        "breakpoint stop carries the id");
    CHECK(wire.find("local\ttotal\tint\t0\n") != std::string::npos,
        "locals render tab-joined name/type/value");
    CHECK(wire.find("local\ti\tint\t7\n") != std::string::npos,
        "second local");
    CHECK(wire.find("done\tlocals\n") != std::string::npos,
        "locals terminate with done");
    CHECK(wire.find("exited\t42\n") != std::string::npos,
        "exited event carries the program's code");
    PASS();
}

//Machine-face coverage the session roundtrip does not reach: bfunc's
//receipt (the mirror of the controller's binding scan in DoBreakFunction)
//and output events (the IHostIo wiring). io.printLine fires TWO OnOutput
//calls — text, then the newline — so the wire shows two output lines.
void test_machine_bfunc_and_output()
{
    TEST(machine_bfunc_and_output);
    BuildOutcome b = buildSource("mach_bfunc",
        "import io;\n"                 //1
        "\n"                           //2
        "int helper() {\n"             //3
        "    return 3;\n"              //4
        "}\n"                          //5
        "\n"                           //6
        "int main() {\n"               //7
        "    io.printLine(\"a\\tb\");\n"   //8
        "    return helper() + 4;\n"   //9
        "}\n");                        //10
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    //io joins the closure at load time (io.npkg via STDLIB_DIR), so
    //the session runs the linked module, not the bare entry unit.
    CompiledModule mod = loadLinked("mach_bfunc");
    const std::string src = (scratchDir() / "mach_bfunc.n").string();
    const std::string escaped = protocol::EncodeField(src);
    std::ostringstream events;
    std::istringstream in(
        "bfunc mach_bfunc.helper\n"   //binds helper's first anchor (line 4)
        "bfunc nosuch\n"        //no such function -> id 0, empty location
        "run\n"                 //initial stop at main line 8
        "c\n"                   //output fires, then the helper bp hits
        "c\n");                 //resume to completion
    MachineFrontEnd front(mod, in, events);
    DebugSessionController controller(mod, front);
    front.SetController(&controller);
    VmExecutor exec;
    exec.SetDebugHooks(&controller);
    exec.SetHostIo(&front);   //the embedder wiring the tool's RunMachine does
    front.PumpUntilRun();
    front.OnExited(exec.Execute(mod));

    const std::string wire = events.str();
    CHECK(wire.find("bp\t1\t" + escaped + "\t4\tbound\n")
            != std::string::npos,
        "bfunc resolves the function's first anchor");
    CHECK(wire.find("bp\t0\t\t0\tunbound\n") != std::string::npos,
        "unknown bfunc reports id 0 with an empty location");
    CHECK(wire.find("stopped\tinitial\t0\tmach_bfunc.main\t" + escaped
            + "\t8\t1\t1\t0\n") != std::string::npos,
        "initial stop anchors main's first statement");
    CHECK(wire.find("output\ta\\tb\n") != std::string::npos,
        "print text arrives as one escaped output event");
    CHECK(wire.find("output\t\\n\n") != std::string::npos,
        "print's newline is a second output event");
    CHECK(wire.find("output\ta\\tb\n") < wire.find("exited\t7\n"),
        "output events stream before the exit event");
    CHECK(wire.find("stopped\tbreakpoint\t1\tmach_bfunc.helper\t" + escaped
            + "\t4\t2\t2\t0\n") != std::string::npos,
        "the bfunc breakpoint hits inside helper (depth is 1-based: "
        "2 frames total)");
    CHECK(wire.find("exited\t7\n") != std::string::npos,
        "session ends with the program's exit code");
    PASS();
}

//Two breakpoints binding one statement (line bp + bfunc): one stop,
//the stopped event names the smallest id, and each receipt reports the
//resolved position (the row's file/line), not just the requested
//numbers.
void test_machine_dual_bp_smallest_id()
{
    TEST(machine_dual_bp_smallest_id);
    BuildOutcome b = buildSource("mach_dualbp",
        "int inner(int v) {\n"    //1
        "    int r = v + 1;\n"    //2
        "    return r;\n"         //3
        "}\n"                     //4
        "int main() {\n"          //5
        "    int a = 3;\n"        //6
        "    int b = inner(a);\n" //7
        "    return b;\n"         //8
        "}\n");
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    CompiledModule mod = loadBuilt("mach_dualbp");
    const std::string src = (scratchDir() / "mach_dualbp.n").string();
    const std::string escaped = protocol::EncodeField(src);
    std::ostringstream events;
    std::istringstream in(
        "b " + src + " 2\n"          //line bp on inner's first statement
        "bfunc mach_dualbp.inner\n"  //same statement via the function name
        "run\n"
        "c\n"                        //resume the initial stop; the dual hit follows
        "c\n");                      //resume the hit — one stop satisfies both ids
    MachineFrontEnd front(mod, in, events);
    DebugSessionController controller(mod, front);
    front.SetController(&controller);
    VmExecutor exec;
    exec.SetDebugHooks(&controller);
    front.PumpUntilRun();
    front.OnExited(exec.Execute(mod));
    const std::string wire = events.str();
    CHECK(wire.find("bp\t1\t" + escaped + "\t2\tbound\n")
            != std::string::npos,
        "the line bp receipt keeps the requested position");
    CHECK(wire.find("bp\t2\t" + escaped + "\t2\tbound\n")
            != std::string::npos,
        "the bfunc receipt reports the resolved first statement");
    CHECK(wire.find("stopped\tbreakpoint\t1\tmach_dualbp.inner\t" + escaped
            + "\t2\t2\t2\t0\n") != std::string::npos,
        "one stop carries the smallest id (depth 2, frameCount 2)");
    CHECK(wire.find("exited\t4\n") != std::string::npos,
        "the run completed (one stop total, then resume to the end)");
    PASS();
}

//stdin data commands reach the program's io.readLine from all three
//read sites: queued as type-ahead in the prelude (before run), queued
//without breaking a frozen stop, and pumped live while the program is
//parked in readLine. Payload recognition is on the RAW wire line —
//leading/trailing spaces survive (only framing tabs separate fields),
//and an escaped tab decodes into the payload. EOF paths are NOT driven
//here: EOF quits the whole session by contract, so dbg_quit_eof-style
//coverage must run in a subprocess (e2e).
void test_machine_stdin_roundtrip()
{
    TEST(machine_stdin_roundtrip);
    BuildOutcome b = buildSource("mach_stdin",
        "import io;\n"                          //1
        "\n"                                    //2
        "int main() {\n"                        //3
        "    io.write(\"a\");\n"                //4
        "    string x = io.readLine();\n"       //5
        "    io.write(\"b\");\n"                //6
        "    string y = io.readLine();\n"       //7
        "    string z = io.readLine();\n"       //8
        "    io.printLine(\"[\" + x + \"|\" + y + \"|\" + z + \"]\");\n" //9
        "    return 0;\n"                       //10
        "}\n");                                 //11
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
        //io joins the closure at load time (io.npkg via STDLIB_DIR):
    //the entry-unit artifact carries only the import slot.
    CompiledModule mod = loadLinked("mach_stdin");

    std::ostringstream events;
    std::istringstream in(
        "stdin\t  padded \n"   //type-ahead in the prelude; spaces verbatim
        "run\n"                //initial stop at main's first statement
        "stdin\tin\\tband\n"   //frozen-window arrival: queued, stop holds
        "c\n"                  //resume: readLine #1/#2 pop the two queued
        "stdin\tlive\n");      //readLine #3: queue dry, pumped live
    MachineFrontEnd front(mod, in, events);
    DebugSessionController controller(mod, front);
    front.SetController(&controller);
    VmExecutor exec;
    exec.SetDebugHooks(&controller);
    exec.SetHostIo(&front);
    front.PumpUntilRun();
    //Embedder contract (RunMachine): an uncaught NLang throw escapes
    //Execute — the embedder reports it as an error event and yields 1.
    int code = 1;
    try {
        code = exec.Execute(mod);
    } catch (const std::exception& e) {
        front.OnRuntimeError(e.what());
    }
    front.OnExited(code);

    const std::string wire = events.str();
    CHECK(wire.find("stopped\tinitial") != std::string::npos,
        "the initial stop still freezes (stdin did not break it)");
    CHECK(wire.find("unknown command 'stdin'") == std::string::npos,
        "stdin lines are data commands, never unknown-command errs");
    CHECK(wire.find("output\ta\n") != std::string::npos,
        "io.write prompt streams as one output event");
    CHECK(wire.find("output\t[  padded |in\\tband|live]\n")
            != std::string::npos,
        "all three readLine results arrive verbatim (spaces kept, tab "
        "decoded)");
    CHECK(wire.find("exited\t0\n") != std::string::npos,
        "session ends with the program's exit code");
    PASS();
}

//A non-stdin command seen while the program is parked in readLine is
//dispatched live (the machine is running, so window-bound commands err)
//without losing the input line that follows it.
void test_machine_stdin_dispatch_while_parked()
{
    TEST(machine_stdin_dispatch_while_parked);
    BuildOutcome b = buildSource("mach_stdin_disp",
        "import io;\n"                          //1
        "\n"                                    //2
        "int main() {\n"                        //3
        "    string s = io.readLine();\n"       //4
        "    io.printLine(\"got \" + s);\n"         //5
        "    return 0;\n"                       //6
        "}\n");
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
        //Same load-time closure as the roundtrip test above.
    CompiledModule mod = loadLinked("mach_stdin_disp");

    std::ostringstream events;
    std::istringstream in(
        "run\n"         //initial stop
        "c\n"           //resume; the program parks in readLine
        "locals\n"      //dispatched while parked: running, so View errs
        "stdin\tok\n"); //the input line, still delivered after the err
    MachineFrontEnd front(mod, in, events);
    DebugSessionController controller(mod, front);
    front.SetController(&controller);
    VmExecutor exec;
    exec.SetDebugHooks(&controller);
    exec.SetHostIo(&front);
    front.PumpUntilRun();
    //Same embedder contract as the roundtrip test above.
    int code = 1;
    try {
        code = exec.Execute(mod);
    } catch (const std::exception& e) {
        front.OnRuntimeError(e.what());
    }
    front.OnExited(code);

    const std::string wire = events.str();
    CHECK(wire.find("err\tView outside the frozen window") != std::string::npos,
        "window-bound commands dispatched mid-read err, not hang");
    CHECK(wire.find("output\tgot ok\n") != std::string::npos,
        "the stdin line after the dispatched command still arrives");
    CHECK(wire.find("exited\t0\n") != std::string::npos,
        "session ends with the program's exit code");
    PASS();
}

//Session discipline over a two-frame freeze: frame selection routes
//locals, a deleted breakpoint's id is not reused, stepping reports the
//step reason, and a mis-timed `run` errs without derailing the session.
//Also pins human-written-script tolerance: `b` splits file/line at the
//LAST space and trims the file part, so a double space still binds.
void test_machine_frame_and_discipline()
{
    TEST(machine_frame_and_discipline);
    BuildOutcome b = buildSource("mach_frame",
        "int helper(int v) {\n"    //1
        "    return v + 1;\n"      //2
        "}\n"                      //3
        "\n"                       //4
        "int main() {\n"           //5
        "    int a = 5;\n"         //6
        "    int r = helper(a);\n" //7
        "    return r * 3;\n"      //8
        "}\n");                    //9
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    CompiledModule mod = loadBuilt("mach_frame");
    const std::string src = (scratchDir() / "mach_frame.n").string();
    const std::string escaped = protocol::EncodeField(src);
    std::ostringstream events;
    std::istringstream in(
        "bfunc mach_frame.helper\n"   //bp 1 binds helper's first anchor (line 2)
        "run\n"                 //initial stop at main line 6
        "c\n"                   //the helper bp hits -> frozen at 2 frames
        "frame 1\n"             //select main's frame
        "locals\n"              //frame 1's locals, not helper's v
        "d 1\n"                 //delete the bound bp
        "b " + src + "  2\n"    //double space; re-add at the same line
        "s\n"                   //step out of the helper
        "run\n"                 //mis-timed run -> err, session survives
        "c\n");                 //resume to completion
    MachineFrontEnd front(mod, in, events);
    DebugSessionController controller(mod, front);
    front.SetController(&controller);
    VmExecutor exec;
    exec.SetDebugHooks(&controller);
    exec.SetHostIo(&front);
    front.PumpUntilRun();
    front.OnExited(exec.Execute(mod));

    const std::string wire = events.str();
    CHECK(wire.find("stopped\tbreakpoint\t1\tmach_frame.helper\t" + escaped
            + "\t2\t2\t2\t0\n") != std::string::npos,
        "the bfunc bp freezes inside helper (depth == frameCount == 2)");
    //Selection answers done only -- frame events belong exclusively to
    //bt responses. An echo here appends phantom rows to an IDE stack
    //view on every click (nide duplicated the whole backtrace per
    //`frame <n>` before this contract was pinned).
    CHECK(wire.find("done\tframe\n") != std::string::npos,
        "frame selection confirms with done");
    CHECK(wire.find("frame\t1\tmach_frame.main\t" + escaped + "\t7\n")
            == std::string::npos,
        "frame selection must not echo a frame event (bt-only grammar)");
    CHECK(wire.find("local\ta\tint\t5\n") != std::string::npos,
        "locals follow the frame selection (main's a)");
    CHECK(wire.find("local\tv\t") == std::string::npos,
        "helper's v is not rendered for the selected frame");
    CHECK(wire.find("done\td\n") != std::string::npos,
        "deleting a bound bp answers done");
    CHECK(wire.find("bp\t2\t" + escaped + "\t2\tbound\n")
            != std::string::npos,
        "re-adding binds with a fresh id and a trimmed file part");
    CHECK(wire.find("stopped\tstep\t0\tmach_frame.main\t" + escaped + "\t8\t1\t1\t0\n")
            != std::string::npos,
        "stepping out of helper reports the step and drops to 1 frame");
    CHECK(wire.find("err\trun is only valid before the program starts\n")
            != std::string::npos,
        "run errs inside the frozen window");
    CHECK(wire.find("err\trun is only valid before the program starts\n")
            < wire.find("exited\t18\n"),
        "the session stays sane: commands after the err still work");
    CHECK(wire.find("exited\t18\n") != std::string::npos,
        "session ends with the program's exit code");
    PASS();
}
//A method frame's only slot is the receiver `__this`. Hiding it left
//the locals query of every method frame empty (an IDE variables pane
//showing nothing at all); the receiver is user-visible state, so
//locals shows it under its display name `this`, one level deep like
//any class local. Other synthesized `__`/`$` names stay hidden.
void test_machine_method_locals_show_this()
{
    TEST(machine_method_locals_show_this);
    BuildOutcome b = buildSource("mach_this",
        "class Point {\n"                      //1
        "    int x;\n"                         //2
        "    int y;\n"                         //3
        "\n"                                   //4
        "    public Point(int a, int b) {\n"   //5
        "        this.x = a;\n"                //6
        "        this.y = b;\n"                //7
        "\n"                                   //8
        "    }\n"                              //9
        "\n"                                   //10
        "    public int manhattan() {\n"       //11
        "        return x + y;\n"              //12
        "    }\n"                              //13
        "}\n"                                  //14
        "\n"                                   //15
        "int main() {\n"                       //16
        "    Point p = Point(2, 5);\n"     //17
        "    return p.manhattan();\n"          //18
        "}\n");                                //19
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    CompiledModule mod = loadBuilt("mach_this");
    const std::string src = (scratchDir() / "mach_this.n").string();
    std::ostringstream events;
    std::istringstream in(
        "b mach_this.n 12\n"   //manhattan's return: method frame freezes
        "run\n"                //initial stop at main line 17
        "c\n"                  //the bp hits inside manhattan
        "frame 0\n"            //select the method frame (the default)
        "locals\n"
        "c\n");                //resume to completion
    MachineFrontEnd front(mod, in, events);
    DebugSessionController controller(mod, front);
    front.SetController(&controller);
    VmExecutor exec;
    exec.SetDebugHooks(&controller);
    exec.SetHostIo(&front);
    front.PumpUntilRun();
    front.OnExited(exec.Execute(mod));

    const std::string wire = events.str();
    CHECK(wire.find("local\tthis\tclass\tPoint{x=2, y=5}\n")
            != std::string::npos,
        "the method frame's locals show the receiver as `this`");
    CHECK(wire.find("local\t__this\t") == std::string::npos,
        "the internal slot name stays out of the wire");
    CHECK(wire.find("exited\t7\n") != std::string::npos,
        "session ends with the program's exit code");
    PASS();
}

//K4 multi-context protocol: `contexts` enumerates every context of the
//run (state + carrier + location), `context <id>` retargets inspection
//(bt/locals address it), and stopped/frame events carry the contextId
//they describe as their last field. The rendezvous choreography is
//deterministic on one carrier: main parks in ch.recv, then the spawned
//worker hits the breakpoint — so the freeze shows one parked context
//and one held (runnable@carrier) context.
void test_machine_contexts_and_focus()
{
    TEST(machine_contexts_and_focus);
    BuildOutcome b = buildSource("mach_ctx",
        "import concurrent;\n"                   //1
        "import thread;\n"                       //2
        "class Peer {\n"                          //3
        "    public Channel<int> ch;\n"           //4
        "    public void run() {\n"               //5
        "        int k = 7;\n"                    //6  <- breakpoint
        "        ch.send(9);\n"                   //7
        "    }\n"                                 //8
        "}\n"                                     //9
        "int main() {\n"                          //10
        "    Peer p = Peer();\n"                  //11
        "    p.ch = {};\n"                        //12
        "    Thread t = thread.spawn(p.run);\n"   //13
        "    int x = p.ch.recv();\n"              //14 <- parks (empty)
        "    thread.join(t);\n"                   //15
        "    return x;\n"                         //16
        "}\n");                                   //17
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    //thread joins the closure at load time (concurrent.npkg, via STDLIB_DIR).
    CompiledModule mod = loadLinked("mach_ctx");
    const std::string src = (scratchDir() / "mach_ctx.n").string();
    const std::string escaped = protocol::EncodeField(src);
    std::ostringstream events;
    std::istringstream in(
        "b mach_ctx.n 6\n"   //binds worker's first statement
        "run\n"              //initial stop at main's first statement
        "c\n"                //main parks in recv; worker hits the bp
        "contexts\n"         //enumerate: parked main + held worker
        "context 0\n"        //retarget inspection to the parked main
        "bt\n"               //parked frame is enumerable
        "context 99\n"       //no such context -> err
        "c\n");              //rendezvous delivers; both finish
    MachineFrontEnd front(mod, in, events);
    DebugSessionController controller(mod, front);
    front.SetController(&controller);
    VmExecutor exec;
    exec.SetDebugHooks(&controller);
    front.PumpUntilRun();
    front.OnExited(exec.Execute(mod));

    const std::string wire = events.str();
    CHECK(wire.find("hello\t2\n") == 0,
        "hello announces protocol version 2 (multi-context epoch)");
    CHECK(wire.find("bp\t1\t" + escaped + "\t6\tbound\n")
            != std::string::npos,
        "the worker breakpoint binds (the receipt reports the resolved "
        "position: the row's file, not the requested short path)");
    CHECK(wire.find("stopped\tinitial\t0\tmach_ctx.main\t" + escaped
            + "\t11\t1\t1\t0\n") != std::string::npos,
        "stopped carries the contextId as its last field (initial: main "
        "is context 0)");
    CHECK(wire.find("stopped\tbreakpoint\t1\trun\t" + escaped
            + "\t6\t1\t1\t1\n") != std::string::npos,
        "the bp stop identifies the worker as context 1 (methods report "
        "their unqualified name)");
    CHECK(wire.find("context\t0\tparked-chan-recv\t-1\tmach_ctx.main\t"
            + escaped + "\t14\n") != std::string::npos,
        "contexts lists the parked main (no carrier holds it)");
    CHECK(wire.find("context\t1\trunnable\t0\trun\t" + escaped
            + "\t6\n") != std::string::npos,
        "contexts lists the held worker (runnable on carrier 0)");
    CHECK(wire.find("done\tcontexts\n") != std::string::npos,
        "contexts terminates with done");
    CHECK(wire.find("done\tcontext\n") != std::string::npos,
        "context selection confirms with done");
    CHECK(wire.find("frame\t0\tmach_ctx.main\t" + escaped + "\t14\t0\n")
            != std::string::npos,
        "bt of the parked context enumerates its frame, tagged with the "
        "selected contextId");
    CHECK(wire.find("err\tno context 99\n") != std::string::npos,
        "selecting an unknown context errs");
    CHECK(wire.find("exited\t9\n") != std::string::npos,
        "the rendezvous completes: exited 9");
    PASS();
}

//K5 selection-as-step-target over the wire: `context <id>` arms the
//selected context as the s/n/f target. The rendezvous is deterministic
//on one carrier (library default): main parks in ch.recv before the
//spawned worker's post-loop breakpoint, so `context 0` selects a PARKED
//context; `n` releases the worker (its send wakes main) and the next
//stopped event lands in main on the statement after the recv.
void test_machine_context_selection_steps_target()
{
    TEST(machine_context_selection_steps_target);
    BuildOutcome b = buildSource("mach_sel",
        "import concurrent;\n"                      //1
        "import thread;\n"                          //2
        "class Receiver {\n"                        //3
        "    public Channel<int> ch;\n"             //4
        "    public void run() {\n"                 //5
        "        int k = 0;\n"                      //6
        "        while (k < 50) {\n"                //7
        "            k = k + 1;\n"                  //8
        "        }\n"                               //9
        "        int ready = 1;\n"                  //10  <- bp
        "        ch.send(99);\n"                    //11 wakes main
        "        int after = 2;\n"                  //12
        "    }\n"                                   //13
        "}\n"                                       //14
        "int main() {\n"                            //15
        "    Receiver r = Receiver();\n"            //16
        "    r.ch = {};\n"                          //17
        "    Thread t = thread.spawn(r.run);\n"     //18
        "    int v = r.ch.recv();\n"                //19 <- parks
        "    int done = v + 1;\n"                   //20 <- step lands
        "    thread.join(t);\n"                     //21
        "    return 0;\n"                           //22
        "}\n");
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    CompiledModule mod = loadLinked("mach_sel");
    const std::string src = (scratchDir() / "mach_sel.n").string();
    const std::string escaped = protocol::EncodeField(src);
    std::ostringstream events;
    std::istringstream in(
        "b mach_sel.n 10\n"   //worker's post-loop statement
        "run\n"              //initial stop at main's first statement
        "c\n"                //main parks in recv; worker reaches the bp
        "contexts\n"         //precondition: main parked, worker held
        "context 0\n"        //select the parked main = step target
        "n\n"                //release worker; main wakes; step stop
        "c\n");              //rendezvous completes
    MachineFrontEnd front(mod, in, events);
    DebugSessionController controller(mod, front);
    front.SetController(&controller);
    VmExecutor exec;
    exec.SetDebugHooks(&controller);
    front.PumpUntilRun();
    front.OnExited(exec.Execute(mod));

    const std::string wire = events.str();
    CHECK(wire.find("context\t0\tparked-chan-recv\t-1\tmach_sel.main\t"
            + escaped + "\t19\n") != std::string::npos,
        "precondition: the freeze shows main parked in recv");
    CHECK(wire.find("stopped\tstep\t0\tmach_sel.main\t" + escaped
            + "\t20\t1\t1\t0\n") != std::string::npos,
        "the step after selecting the parked main stops in main, on the "
        "statement after the recv");
    CHECK(wire.find("exited\t0\n") != std::string::npos,
        "the rendezvous completes: exited 0");
    PASS();
}

// --- Loop per-iteration anchors (VmBackend) ---

//Loop anchors must fire every iteration (the back edge has to land on
//the condition-entry anchor). The sentinel C++ exception escapes
//Execute cleanly (pinned by hooks_cpp_exception_propagates) — that is
//the in-process "halt" for an otherwise-infinite loop.
struct StopCountingHooks : IDebugHooks
{
    int stops = 0;
    std::vector<uint32_t> lines;
    void OnStatement(const DebugStopInfo& info, IVmDebugView&) override
    {
        ++stops;
        lines.push_back(info.line);
        if (stops >= 3)
            throw std::runtime_error("sentinel");
    }
    void OnThrow(const DebugStopInfo&, IVmDebugView&) override {}
};

void test_loop_anchor_per_iteration()
{
    //spin's body is empty, so its while line is the only repeatable
    //anchor. The pinned stop sequence nails the fix exactly: stop 1 is
    //the `spin();` call-statement anchor in main (line 6), then one stop
    //per iteration on the while line (2) — neither more nor fewer. Before
    //the fix the loop anchor fired only at entry and the empty back edge
    //never re-hit it, so no 3rd stop existed and Execute hung instead of
    //raising the sentinel.
    TEST(loop_anchor_per_iteration);
    BuildOutcome b = buildSource("loop_anchor",
        "int spin() {\n"        //1
        "    while (true) {}\n" //2
        "    return 0;\n"       //3
        "}\n"                   //4
        "int main() {\n"        //5
        "    spin();\n"         //6
        "    return 0;\n"       //7
        "}\n");                 //8
    CHECK(b.ok, "build should succeed: " + b.diagnostics);
    CompiledModule mod = loadBuilt("loop_anchor");
    VmExecutor exec;
    StopCountingHooks hooks;
    exec.SetDebugHooks(&hooks);
    bool sentinel = false;
    try {
        exec.Execute(mod);
    } catch (const std::runtime_error&) {
        sentinel = true;
    }
    CHECK(sentinel, "3rd stop must raise the sentinel (per-iteration "
          "anchors keep a halt reachable in an empty-body loop)");
    CHECK(hooks.lines.size() == 3, "expected exactly 3 stops, got: "
          + std::to_string(hooks.lines.size()));
    std::string seq;
    for (uint32_t l : hooks.lines) {
        if (!seq.empty()) seq += ", ";
        seq += std::to_string(l);
    }
    CHECK(hooks.lines[0] == 6 && hooks.lines[1] == 2
          && hooks.lines[2] == 2,
          "stop sequence must be {6, 2, 2} (main's spin() call, then the "
          "while line once per iteration), got: {" + seq + "}");
    PASS();
}

void run_debugger_hostio_tests()
{
    test_hostio_output_capture();
    test_hostio_readline_rejected();
}

void run_debugger_machine_tests()
{
    test_protocol_escape_roundtrip();
    test_machine_session_roundtrip();
    test_machine_bfunc_and_output();
    test_machine_dual_bp_smallest_id();
    test_machine_stdin_roundtrip();
    test_machine_stdin_dispatch_while_parked();
    test_machine_frame_and_discipline();
    test_machine_method_locals_show_this();
    test_machine_contexts_and_focus();
    test_machine_context_selection_steps_target();
}

void run_debugger_loop_tests()
{
    test_loop_anchor_per_iteration();
}
