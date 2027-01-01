/*---
DebugSessionController.h — front-end-agnostic debug session state: the
breakpoint table (one id per source line, every statement anchor of the
line under that id), function breakpoints, source-path matching, and the
step-depth state machine. The executor talks to IDebugHooks (this
class); front ends (ndb CLI, machine mode, in-process tests) implement
IDebugFrontEnd and are driven through StopInfo callbacks. Consumed via
PRIVATE include, like IDebugHooks.h.
Contract (K7): carriers run statement checkpoints concurrently (their
dispatch segments are GIL-free), so every shared field — the breakpoint
table, the step state machine, the selection — lives under m_stateMutex.
Freezes serialize through a queue: ONE active window at a time; later
hitting carriers park (see IVmDebugView::EnterFreezePark) and open
theirs when the active window closes. Each window runs from its own
carrier's OnStopped until its WaitUntilResume returns; resume commands
and View() are valid only inside it (outside is a front-end programming
error — std::logic_error). Breakpoint table edits are also valid before
the first run (a front end may preset breakpoints).
---*/
#pragma once
#include "IDebugHooks.h"
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace nlang {

//Payload of one freeze. reason selects the front end's report flavor;
//contextId/line/funcIdx/depth mirror the engine's DebugStopInfo;
//breakpointId/breakpointIds are set only for Reason::Breakpoint — a
//function bp and a line bp can bind the same statement, so one stop
//may satisfy several ids; breakpointId keeps the smallest (the wire's
//id field). (No pc: front ends that need it read FrameInfo, which also
//carries the func/file the reports are built from.)
struct StopInfo
{
    enum class Reason { Initial, Breakpoint, Step, Throw };
    Reason reason = Reason::Initial;
    int contextId = 0;
    int breakpointId = 0;
    uint32_t line = 0;
    uint16_t funcIdx = 0;
    size_t depth = 0;
    int32_t exceptionHeapIdx = 0;          //v0.17.5
    std::vector<std::string> asyncTrace;   //v0.17.5 (Throw only)
    std::vector<int> breakpointIds;
};

//Terminal/UI front end of a debug session. OnStopped opens the frozen
//window; WaitUntilResume blocks in the front end's own pump (command
//loop, protocol stdin) and its return resumes the program. OnExited/
//OnRuntimeError are session-end notifications fired by the embedder
//around Execute() — the controller never calls them (it does not own
//the run loop).
//Contract: OnStopped/WaitUntilResume must not let C++ exceptions escape
//(they would cross the NLang try/catch boundary into the executor — the
//front end now owns its command pump's exception boundary). And
//WaitUntilResume must issue a resume command — or end the process —
//before returning; returning without a resume leaves the run mode
//undefined.
class IDebugFrontEnd
{
public:
    virtual ~IDebugFrontEnd() = default;
    virtual void OnStopped(const StopInfo&) = 0;
    virtual void OnExited(int code) = 0;
    virtual void OnRuntimeError(const std::string& backtrace) = 0;
    virtual void WaitUntilResume() = 0;
};

struct CompiledModule;   //matches the definition in the public header

class DebugSessionController : public IDebugHooks
{
public:
    DebugSessionController(const CompiledModule& module,
        IDebugFrontEnd& frontEnd);

    //Breakpoint on one source line. Every statement anchor of the line
    //shares the returned id — hitting any of them is one hit of that id.
    //A repeated (file, line) request returns the existing id. 0 = no
    //executable anchor on that line (unbound request, nothing stored).
    //exactFile matches the full recorded path (a front end resolving a
    //bare line number against the selected frame); default matches by
    //path suffix ("mathutil.n" matches any directory).
    int AddBreakpoint(const std::string& file, int line,
        bool exactFile = false);

    //Breakpoint on the first statement of every same-named function
    //(methods and free functions share the unqualified-name pool) under one id.
    //0 = no function of that name has statements.
    int AddFunctionBreakpoint(const std::string& funcName);

    //False = no breakpoint with that id.
    bool DeleteBreakpoint(int id);
    void SetBreakOnThrow(bool on);   //freeze at throw sites before unwinding
    bool BreakOnThrow() const {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        return m_breakOnThrow;
    }

    //Resume commands. Valid only inside the frozen window; elsewhere
    //they throw std::logic_error (a resume queued outside the window
    //would silently corrupt the next stop decision). K5: Step* targets
    //the SELECTED context — the front end's selection (t / context
    //<id>), which a fresh stop resets to the stopped context. A parked
    //target steps on wake: the others are released while it waits, and
    //it stops at its next statement after resuming. Continue releases
    //the focus. Stepping never follows spawns: a spawned context enters
    //view through breakpoint hits or its own stops.
    void Continue();
    void StepInto();
    void StepOver();
    void StepOut();

    //K5: report the front end's context selection (t / context <id>) —
    //the view AND step target. Valid only inside the frozen window; the
    //front ends validate the id against the registry, the controller
    //guards only the window. Every new stop resets the selection to the
    //stopped context.
    void SetStepTargetContext(int contextId);

    //Read-only view over the frozen VM state. Valid only inside the
    //frozen window (std::logic_error outside).
    const IVmDebugView& View() const;

    //Read-only breakpoint projection for front-end display (ndb `i b`)
    //and for the machine receipts: file/line are the RESOLVED position
    //(first bound position's function and its source line — a function
    //bp reports the first statement, not 0), not the request's spelling.
    struct BreakpointRow
    {
        int id = 0;
        std::string label;   //"main (file.n:9)"
        int hits = 0;
        std::string file;    //first bound position's function's source file
        int line = 0;        //the position's source line
    };
    std::vector<BreakpointRow> BreakpointRows() const;

    //K7: true while the context's stop is decided but not yet resumed —
    //it holds the freeze token (its window is active) or waits in the
    //freeze queue. Front ends can surface pending stops; callers that
    //must observe a hit's decision (not assume it after a delay) poll
    //this. Valid any time, not just inside a window.
    bool HasPendingStop(int contextId) const {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        if (m_frozenContextId == contextId)
            return true;
        for (int queued : m_freezeQueue)
            if (queued == contextId)
                return true;
        return false;
    }

    //Display filter shared by the front ends: synthesized locals
    //(statement lowering, foreach expansion, finally trampolines) stay
    //internal; __this shows as this.
    static bool IsHiddenLocalName(const std::string& name);
    static std::string DisplayName(const std::string& name);

    //Path/location formatting shared by the front ends: the CLI prints
    //the frame locations the controller matches breakpoints with, under
    //the same rules (both separators, case-insensitive paths).
    static std::string Basename(const std::string& path);
    static std::string NormalizePath(const std::string& path);
    //Frame file for display: basename, "?" when there is none.
    static std::string ShownFile(const std::string& sourceFile);
    //"func (file:line)" — the shared stop/frame location format.
    static std::string LocationLabel(const std::string& funcName,
        const std::string& shownFile, unsigned line);

    //IDebugHooks — install via VmExecutor::SetDebugHooks.
    void OnStatement(const DebugStopInfo& stop, IVmDebugView& view) override;
    void OnThrow(const DebugStopInfo& stop, IVmDebugView& view) override;
    //Exclusive-dispatch focus the executor applies after each
    //checkpoint: the step target while a Step* mode is armed (-1 when
    //running free). Read from every carrier's checkpoint — locked.
    int DebugFocusContext() const override {
        std::lock_guard<std::mutex> lk(m_stateMutex);
        return m_stepFocusContext;
    }

private:
    enum class RunMode
    {
        InitialStop,   //stop at the first statement
        Continue,
        StepInto,      //s: next statement, any depth
        StepOver,      //n: next statement with depth <= recorded
        StepOut,       //f: next statement with depth <  recorded
    };

    struct Breakpoint
    {
        int id = 0;
        std::string label;   //"main (file.n:9)" for front-end reports
        int hits = 0;
        std::string key;   //table key: normalized file (line bp) / func name
        int line = 0;      //line bp's source line; 0 marks a function bp
        std::string file;  //first bound position's function (receipts)
        int posLine = 0;   //the position's line (receipts; = line for a line bp)
        std::vector<std::pair<uint16_t, uint16_t>> anchors;  //(funcIdx, pc)
    };

    //Refuse window-bound calls made outside the frozen window.
    void RequireFrozenWindow(const char* who) const;
    //Step/initial stop decision for one statement checkpoint (K4: step
    //modes stop only in the step focus). Caller holds m_stateMutex.
    bool ShouldStepStop(const DebugStopInfo& stop) const;
    //Announce the freeze, then block in the front end's pump. K7: the
    //parking bracket around the window — the carrier leaves the GC
    //denominator and hands off the global lock; a second freezer parks
    //and queues until the active window closes.
    void Freeze(const StopInfo& info, IVmDebugView& view);

    const CompiledModule& m_module;
    IDebugFrontEnd& m_frontEnd;
    //Serialization of everything below (carrier checkpoints vs the
    //active window's pump). Leaf mutex: never acquired under the global
    //lock (the window's view queries take that lock — Step* releases
    //this one across them).
    mutable std::mutex m_stateMutex;
    IVmDebugView* m_pView = nullptr;  //valid only inside the frozen window
    RunMode m_mode = RunMode::InitialStop;
    size_t m_stepDepth = 0;     //depth captured when StepOver/Out was issued
    //K4/K5: the focus Step* arms (DebugFocusContext below reads it;
    //-1 = no focus) and the front end's selection it arms from (view +
    //step target; SetStepTargetContext). Freeze resets the selection to
    //the stopped context, so it is a valid id inside every window; -1
    //only before the first freeze (Step* cannot run there — the window
    //guard fires first).
    int m_selectedContextId = -1;
    int m_stepFocusContext = -1;
    int m_nextBreakpointId = 1;
    std::vector<Breakpoint> m_breakpoints;
    bool m_breakOnThrow = false;   //`catch on|off` (default off)
    //K7: the freeze queue — the active window's context id (or -1) and
    //the later hitters waiting to open theirs. Handoff on close pops
    //the next id and notifies; each waiter re-checks its own id.
    int m_frozenContextId = -1;
    std::deque<int> m_freezeQueue;
    std::condition_variable m_freezeQueueCv;
};

} // namespace nlang
