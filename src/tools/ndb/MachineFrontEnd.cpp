// --- ndb machine-mode front end (line protocol over stdin/stdout) ---
// Command parsing and event emission; all session state lives in the
// controller. The command loops own the exception boundary into the VM:
// every command failure becomes an err event (IDebugFrontEnd contract).

#include "MachineFrontEnd.h"
#include <cstdio>
#include <cstdlib>
#include <istream>
#include <ostream>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

namespace nlang {

namespace {

//The just-added breakpoint's resolved position: its BreakpointRow's
//file/line (the controller's binding verdict — a function bp reports
//the first statement's line, a line bp the position's line). Empty
//file when the id is unbound: the receipt then echoes the request.
void ResolvedPosition(DebugSessionController& controller, int id,
    std::string& file, int& line) {
    if (id == 0) return;
    for (const auto& row : controller.BreakpointRows()) {
        if (row.id != id) continue;
        file = row.file;
        line = row.line;
        return;
    }
}

} // namespace

namespace {

std::string Trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

bool IsAllDigits(const std::string& s) {
    return !s.empty()
        && s.find_first_not_of("0123456789") == std::string::npos;
}

//Strip one trailing '\r' left by CRLF framing. A real payload CR is
//always \\r-escaped on the wire (EncodeField), so a RAW trailing CR can
//only be framing noise — safe to drop before any recognition.
void StripTrailingCr(std::string& line) {
    if (!line.empty() && line.back() == '\r')
        line.pop_back();
}

//Recognize a stdin data command on the RAW wire line — BEFORE Trim,
//because the payload keeps its leading/trailing spaces and tabs (only
//the framing tab after the keyword is structural). Fills the decoded
//payload and returns true when the line was one; the caller queues it.
bool ExtractStdinCommand(const std::string& raw, std::string& payload) {
    constexpr char kPrefix[] = "stdin\t";
    if (raw.rfind(kPrefix, 0) != 0)
        return false;
    payload = protocol::DecodeField(raw.substr(sizeof(kPrefix) - 1));
    return true;
}

const char* ReasonName(StopInfo::Reason reason) {
    switch (reason) {
    case StopInfo::Reason::Breakpoint: return "breakpoint";
    case StopInfo::Reason::Step: return "step";
    case StopInfo::Reason::Throw: return "throw";
    case StopInfo::Reason::Initial: break;
    }
    return "initial";
}

} // namespace

MachineFrontEnd::MachineFrontEnd(const CompiledModule& module,
    std::istream& in, std::ostream& out)
    : m_module(module), m_in(in), m_out(out) {}

// --- command pumps ---

void MachineFrontEnd::PumpUntilRun()
{
    EmitLine(protocol::MakeEvent("hello", {protocol::kProtocolVersion}));
    for (;;) {
        std::string line;
        if (!std::getline(m_in, line))
            QuitSession();   //EOF before run: nothing to report
        StripTrailingCr(line);
        std::string payload;
        if (ExtractStdinCommand(line, payload)) {
            //Type-ahead: program input arriving before `run` parks in
            //the queue until the program reads.
            m_inputQueue.push_back(std::move(payload));
            continue;
        }
        line = Trim(line);
        if (line.empty()) continue;
        if (Dispatch(line)) {
            m_started = true;   //`run`: the caller executes the program
            return;
        }
    }
}

void MachineFrontEnd::WaitUntilResume()
{
    for (;;) {
        std::string line;
        if (!std::getline(m_in, line))
            QuitSession();   //EOF behaves like the CLI's q
        StripTrailingCr(line);
        std::string payload;
        if (ExtractStdinCommand(line, payload)) {
            //Program input while frozen: queue it WITHOUT dispatching —
            //stdin is data, so it must not break the stop.
            m_inputQueue.push_back(std::move(payload));
            continue;
        }
        line = Trim(line);
        if (line.empty()) continue;
        //Contract: this loop only returns after a resume command went
        //through — quit-by-EOF exits the process instead.
        if (Dispatch(line))
            return;
    }
}

bool MachineFrontEnd::Dispatch(const std::string& line)
{
    size_t sp = line.find_first_of(" \t");
    std::string head = line.substr(0, sp);
    std::string arg = Trim(line.substr(head.size()));
    try {
        if (head == "b") { DoBreakpoint(arg); return false; }
        if (head == "bfunc") { DoBreakFunction(arg); return false; }
        if (head == "d") { DoDelete(arg); return false; }
        if (head == "breakthrow") { DoBreakThrow(arg); return false; }
        if (head == "contexts") { DoContexts(); return false; }
        if (head == "context") { DoContext(arg); return false; }
        if (head == "bt") { DoBacktrace(); return false; }
        if (head == "frame") { DoFrame(arg); return false; }
        if (head == "locals") { DoLocals(); return false; }
        if (head == "run") {
            if (m_started)
                EmitLine(protocol::MakeEvent("err",
                    {"run is only valid before the program starts"}));
            return !m_started;
        }
        if (head == "c") { m_pController->Continue(); return true; }
        if (head == "s") { m_pController->StepInto(); return true; }
        if (head == "n") { m_pController->StepOver(); return true; }
        if (head == "f") { m_pController->StepOut(); return true; }
        EmitLine(protocol::MakeEvent("err",
            {"unknown command '" + head + "'"}));
        return false;
    } catch (const std::exception& e) {
        //Exception boundary: window violations (std::logic_error) and
        //malformed requests surface as err events, never escape.
        EmitLine(protocol::MakeEvent("err", {e.what()}));
        return false;
    }
}

// --- commands ---

void MachineFrontEnd::DoBreakpoint(const std::string& arg)
{
    //Machine form `b <file> <line>`: the line is the tail after the
    //LAST space, so paths containing spaces stay one field (mirrors the
    //CLI's rfind(':') split of <file.n:LINE>). The file part is trimmed:
    //scripts are hand-written, so double spaces are a real input shape.
    const size_t sp = arg.rfind(' ');
    if (sp == std::string::npos || !IsAllDigits(arg.substr(sp + 1)))
        throw std::runtime_error("b expects <file> <line>");
    const std::string file = Trim(arg.substr(0, sp));
    const int line = std::atoi(arg.substr(sp + 1).c_str());
    const int id = m_pController->AddBreakpoint(file, line);
    //The receipt carries the resolved position (the row's file/line);
    //an unbound request echoes the request as-is.
    std::string shownFile = file;
    int shownLine = line;
    ResolvedPosition(*m_pController, id, shownFile, shownLine);
    EmitLine(protocol::MakeEvent("bp",
        {std::to_string(id), shownFile, std::to_string(shownLine),
         id == 0 ? "unbound" : "bound"}));
}

void MachineFrontEnd::DoBreakFunction(const std::string& name)
{
    if (name.empty())
        throw std::runtime_error("bfunc expects <funcName>");
    //`name` is matched against table keys verbatim: since phase 5 a
    //project free function is keyed "<package>.<name>" (methods stay
    //bare) — the user types the qualified spelling, no short-name alias.
    const int id = m_pController->AddFunctionBreakpoint(name);
    //Resolved first-statement location: the binding row's file/line.
    std::string file;
    int line = 0;
    ResolvedPosition(*m_pController, id, file, line);
    EmitLine(protocol::MakeEvent("bp",
        {std::to_string(id), file, std::to_string(line),
         id == 0 ? "unbound" : "bound"}));
}

void MachineFrontEnd::DoDelete(const std::string& arg)
{
    if (!IsAllDigits(arg))
        throw std::runtime_error("d expects <id>");
    if (!m_pController->DeleteBreakpoint(std::atoi(arg.c_str())))
        throw std::runtime_error("no breakpoint " + arg);
    EmitLine(protocol::MakeEvent("done", {"d"}));
}

void MachineFrontEnd::DoBreakThrow(const std::string& arg)
{
    if (arg == "on")
        m_pController->SetBreakOnThrow(true);
    else if (arg == "off")
        m_pController->SetBreakOnThrow(false);
    else
        throw std::runtime_error("breakthrow expects on|off");
    EmitLine(protocol::MakeEvent("done", {"breakthrow"}));
}

//contexts: one context event per context of the run (registry order =
//id ascending). A frameless context (finished) carries an empty
//location; the carrier is -1 when no execution window holds it.
void MachineFrontEnd::DoContexts()
{
    const IVmDebugView& view = m_pController->View();
    for (size_t id = 0; id < view.ContextCount(); ++id) {
        const DebugContextInfo ci = view.ContextInfo(
            static_cast<int>(id));
        EmitLine(protocol::MakeEvent("context",
            {std::to_string(ci.id), ci.stateName,
             std::to_string(ci.heldByCarrier), ci.funcName,
             ci.sourceFile, std::to_string(ci.line)}));
    }
    EmitLine(protocol::MakeEvent("done", {"contexts"}));
}

//context <id>: select the context bt/frame/locals address (resets the
//frame selection — frame indices are per-context) and arm it as the
//step target of the next s/n/f (K5).
void MachineFrontEnd::DoContext(const std::string& arg)
{
    if (!IsAllDigits(arg))
        throw std::runtime_error("context expects <id>");
    //View() first: outside the frozen window this errs like bt/locals.
    const IVmDebugView& view = m_pController->View();
    const int id = std::atoi(arg.c_str());
    if (static_cast<size_t>(id) >= view.ContextCount())
        throw std::runtime_error("no context " + arg);
    m_contextId = id;
    m_selectedFrame = 0;
    m_pController->SetStepTargetContext(id);
    EmitLine(protocol::MakeEvent("done", {"context"}));
}

void MachineFrontEnd::DoBacktrace()
{
    const IVmDebugView& view = m_pController->View();
    const size_t count = view.FrameCount(m_contextId);
    for (size_t depth = 0; depth < count; ++depth)
        EmitFrame(depth);
    EmitLine(protocol::MakeEvent("done", {"bt"}));
}

void MachineFrontEnd::DoFrame(const std::string& arg)
{
    if (!IsAllDigits(arg))
        throw std::runtime_error("frame expects <n>");
    //View() first: outside the frozen window this errs like bt/locals.
    const IVmDebugView& view = m_pController->View();
    const size_t depth = static_cast<size_t>(std::atoi(arg.c_str()));
    if (depth >= view.FrameCount(m_contextId))
        throw std::runtime_error("no frame " + arg);
    m_selectedFrame = depth;   //selection routes later locals requests
    //Selection answers done only -- frame events belong exclusively to
    //bt responses. IDEs append a row per frame event, so a data echo
    //here duplicated stack rows on every `frame <n>` (one per click in
    //nide's variables pane refresh).
    EmitLine(protocol::MakeEvent("done", {"frame"}));
}

void MachineFrontEnd::DoLocals()
{
    for (const auto& local : m_pController->View()
                                .FrameLocals(m_contextId, m_selectedFrame)) {
        if (DebugSessionController::IsHiddenLocalName(local.name))
            continue;
        EmitLine(protocol::MakeEvent("local",
            {DebugSessionController::DisplayName(local.name),
             local.kindName, local.display}));
    }
    EmitLine(protocol::MakeEvent("done", {"locals"}));
}

// --- IDebugFrontEnd ---

void MachineFrontEnd::OnStopped(const StopInfo& stop)
{
    m_contextId = stop.contextId;
    m_selectedFrame = 0;
    const DebugFrameInfo frame = m_pController->View()
                                     .FrameInfo(stop.contextId, 0);
    EmitLine(protocol::MakeEvent("stopped",
        {ReasonName(stop.reason), std::to_string(stop.breakpointId),
         frame.funcName, frame.sourceFile, std::to_string(frame.line),
         std::to_string(stop.depth),
         std::to_string(m_pController->View()
                            .FrameCount(stop.contextId)),
         std::to_string(stop.contextId)}));
}

void MachineFrontEnd::OnExited(int code)
{
    EmitLine(protocol::MakeEvent("exited", {std::to_string(code)}));
}

void MachineFrontEnd::OnRuntimeError(const std::string& report)
{
    EmitLine(protocol::MakeEvent("error", {report}));
}

// --- IHostIo ---

void MachineFrontEnd::OnOutput(std::string_view text)
{
    EmitLine(protocol::MakeEvent("output", {std::string(text)}));
}

HostInputStatus MachineFrontEnd::ReadInputLine(std::string& line)
{
    //io.readLine's input channel. The queue drains first (type-ahead);
    //when it runs dry the program is parked HERE, so pump the command
    //channel until more input arrives. Non-stdin lines seen mid-pump
    //dispatch normally — the machine is running, so window-bound
    //commands err (live feedback beats silently buffering them) — and
    //EOF ends the session like everywhere else: the channel is the
    //session's lifeline.
    for (;;) {
        if (!m_inputQueue.empty()) {
            line = std::move(m_inputQueue.front());
            m_inputQueue.pop_front();
            return HostInputStatus::Line;
        }
        std::string raw;
        if (!std::getline(m_in, raw))
            QuitSession();   //EOF mid-read: deliberate session end
        StripTrailingCr(raw);
        std::string payload;
        if (ExtractStdinCommand(raw, payload)) {
            m_inputQueue.push_back(std::move(payload));
            continue;
        }
        const std::string command = Trim(raw);
        if (command.empty())
            continue;   //blank line: same silent skip as the other pumps
        Dispatch(command);
    }
}

bool MachineFrontEnd::HasInputLine()
{
    //Parked (already delivered) lines only: a non-blocking probe must
    //not pump the command channel or run protocol commands. A batch-
    //style hasInput loop in a debug session exits when the queue runs
    //dry — documented limitation; the embedded-terminal subproject
    //will rebuild this.
    return !m_inputQueue.empty();
}

// --- emission ---

void MachineFrontEnd::EmitFrame(size_t depth)
{
    const DebugFrameInfo frame = m_pController->View()
                                     .FrameInfo(m_contextId, depth);
    EmitLine(protocol::MakeEvent("frame",
        {std::to_string(depth), frame.funcName, frame.sourceFile,
         std::to_string(frame.line), std::to_string(m_contextId)}));
}

void MachineFrontEnd::EmitLine(const std::string& line)
{
    m_out << line << '\n';
    //Windows pipes buffer fully: an unflushed protocol line deadlocks
    //the IDE side, so force every event out at once.
    m_out.flush();
    std::fflush(stdout);
}

void MachineFrontEnd::QuitSession()
{
    //Hard exit, static destructors bypassed (CLI discipline — the
    //runtime's static dtors can corrupt the exit code). Exit code 0:
    //EOF is a deliberate session end, not a program result.
    m_out.flush();
#ifdef _WIN32
    ExitProcess(0);
#else
    std::_Exit(0);
#endif
}

} // namespace nlang
