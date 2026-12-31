/*---
    Pipe transport for one long-lived solver process (v0.16.31 design §2).
    The child runs `exe -smt2 -in`: commands go in over stdin, each
    answer comes back as one newline-terminated s-expression on stdout,
    stderr is discarded. Per exchange the session arms a wall clock
    equal to the options budget and, when the budget allows, asks Z3 to
    give up 500ms early so "unknown" beats the kill. Blowing the wall
    kills the process and throws ToolTimeout; any other fault throws
    std::runtime_error — one dead session fails the remaining
    obligations the same way instead of producing partial verdicts.
---*/
#include "SolverSession.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <filesystem>
#include <sstream>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#include <cerrno>
extern char** environ;
#endif

namespace nlang::verification {

struct SessionImpl {
    SolverOptions options;
    std::string pending;
    std::chrono::steady_clock::time_point deadline{};
    bool killed = false;
#ifdef _WIN32
    HANDLE process = nullptr;
    HANDLE inWrite = nullptr;
    HANDLE outRead = nullptr;
#else
    pid_t child = -1;
    int inWrite = -1;
    int outRead = -1;
#endif
    explicit SessionImpl(SolverOptions value) : options(std::move(value)) {}
    ~SessionImpl();
};

namespace {
namespace fs = std::filesystem;
constexpr auto MAX_OUTPUT = 1024 * 1024;
constexpr auto POLL = std::chrono::milliseconds(10);
constexpr auto EARLY = std::chrono::milliseconds(500);
using Clock = std::chrono::steady_clock;

#ifdef _WIN32
struct Handle {
    HANDLE h;
    explicit Handle(HANDLE value) : h(value) {
        if (!h || h == INVALID_HANDLE_VALUE) throw std::runtime_error("invalid solver handle");
    }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { CloseHandle(h); }
};
#else
struct Fd {
    int value;
    explicit Fd(int v) : value(v) {}
    ~Fd() { if (value >= 0) close(value); }
    Fd(const Fd&) = delete;
    Fd& operator=(const Fd&) = delete;
};
#endif

//One solver answer is either a bare atom on its own line ("sat") or a
//balanced s-expression; z3 prints model lists one pair per line, so
//reading to the first newline would truncate every multi-symbol model.
//Returns true and splices the complete answer off the front of the
//pending bytes once a whole one has arrived.
bool TakeAnswer(std::string* pending, std::string* answer)
{
    std::size_t i = 0;
    while (i < pending->size() &&
        std::isspace(static_cast<unsigned char>((*pending)[i])))
        ++i;
    if (i == pending->size()) return false;
    if ((*pending)[i] != '(') {
        const auto newline = pending->find('\n', i);
        if (newline == std::string::npos) return false;
        *answer = pending->substr(0, newline + 1);
        pending->erase(0, newline + 1);
        return true;
    }
    int depth = 0;
    bool quoted = false;
    for (std::size_t j = i; j < pending->size(); ++j) {
        const char c = (*pending)[j];
        if (quoted) {
            if (c == '\\') ++j;
            else if (c == '"') quoted = false;
        } else if (c == '"') {
            quoted = true;
        } else if (c == '(') {
            ++depth;
        } else if (c == ')' && --depth == 0) {
            *answer = pending->substr(0, j + 1);
            pending->erase(0, j + 1);
            return true;
        }
    }
    return false;
}


#ifdef _WIN32
//Spawns the interactive solver: stdin/stdout are pipes the parent keeps
//the ends of, stderr goes to NUL. The parent's copies of the child-side
//pipe ends close on scope exit, so stdout EOF means the child is done.
void StartProcess(SessionImpl& s)
{
    const auto exe = fs::absolute(s.options.executable);
    if (!fs::is_regular_file(exe)) throw std::runtime_error("solver executable not found");
    SECURITY_ATTRIBUTES inherit{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    HANDLE inRead = nullptr, outWrite = nullptr;
    if (!CreatePipe(&inRead, &s.inWrite, &inherit, 0) ||
        !CreatePipe(&s.outRead, &outWrite, &inherit, 0))
        throw std::runtime_error("cannot create solver pipes");
    try {
        Handle inReadGuard(inRead);
        Handle outWriteGuard(outWrite);
        SetHandleInformation(s.inWrite, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(s.outRead, HANDLE_FLAG_INHERIT, 0);
        Handle nullErr(CreateFileW(L"NUL", GENERIC_WRITE,
            FILE_SHARE_READ | FILE_SHARE_WRITE, &inherit, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr));
        STARTUPINFOW info{};
        info.cb = sizeof(info);
        info.dwFlags = STARTF_USESTDHANDLES;
        info.hStdInput = inRead;
        info.hStdOutput = outWrite;
        info.hStdError = nullErr.h;
        auto cmd = L"\"" + exe.wstring() + L"\" -smt2 -in";
        PROCESS_INFORMATION child{};
        if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                            CREATE_NO_WINDOW, nullptr, nullptr, &info, &child))
            throw std::runtime_error("cannot start solver");
        CloseHandle(child.hThread);
        s.process = child.hProcess;
    } catch (...) {
        if (s.inWrite) { CloseHandle(s.inWrite); s.inWrite = nullptr; }
        if (s.outRead) { CloseHandle(s.outRead); s.outRead = nullptr; }
        throw;
    }
}

void StopSession(SessionImpl& s)
{
    if (s.killed) return;
    s.killed = true;
    if (s.process) {
        TerminateProcess(s.process, 1);
        WaitForSingleObject(s.process, INFINITE);
        CloseHandle(s.process);
        s.process = nullptr;
    }
    if (s.inWrite) { CloseHandle(s.inWrite); s.inWrite = nullptr; }
    if (s.outRead) { CloseHandle(s.outRead); s.outRead = nullptr; }
}

void SendCommand(SessionImpl& s, const std::string& text)
{
    if (s.killed) throw std::runtime_error("solver session closed");
    const char* p = text.data();
    while (p != text.data() + text.size()) {
        DWORD wrote = 0;
        if (!WriteFile(s.inWrite, p,
                static_cast<DWORD>(text.size() - static_cast<std::size_t>(p - text.data())),
                &wrote, nullptr) || wrote == 0)
            throw std::runtime_error("cannot feed the solver");
        p += wrote;
    }
}

//Reads the next newline-terminated answer under the armed wall clock.
std::string AwaitAnswer(SessionImpl& s)
{
    for (;;) {
        std::string answer;
        if (TakeAnswer(&s.pending, &answer)) return answer;
        DWORD avail = 0;
        if (!PeekNamedPipe(s.outRead, nullptr, 0, nullptr, &avail, nullptr))
            throw std::runtime_error("cannot poll solver output");
        if (avail > 0) {
            char chunk[4096];
            DWORD got = 0;
            if (!ReadFile(s.outRead, chunk, std::min<DWORD>(avail, sizeof chunk), &got, nullptr) || got == 0)
                throw std::runtime_error("cannot read solver output");
            s.pending.append(chunk, got);
            if (s.pending.size() > MAX_OUTPUT)
                throw std::runtime_error("solver output limit exceeded");
        } else if (WaitForSingleObject(s.process, 0) == WAIT_OBJECT_0) {
            DWORD code = 0;
            GetExitCodeProcess(s.process, &code);
            throw std::runtime_error(code ? "solver exited unsuccessfully"
                                          : "solver closed the pipe");
        } else {
            if (Clock::now() >= s.deadline) { StopSession(s); throw ToolTimeout{}; }
            Sleep(static_cast<DWORD>(POLL.count()));
        }
    }
}
#else
void StopSession(SessionImpl& s)
{
    if (s.killed) return;
    s.killed = true;
    if (s.child > 0) {
        int status;
        pid_t pending;
        do { pending = waitpid(s.child, &status, WNOHANG); } while (pending == -1 && errno == EINTR);
        if (pending == 0) {
            kill(s.child, SIGKILL);
            while (waitpid(s.child, &status, 0) == -1 && errno == EINTR) {}
        }
        s.child = -1;
    }
    if (s.inWrite >= 0) { close(s.inWrite); s.inWrite = -1; }
    if (s.outRead >= 0) { close(s.outRead); s.outRead = -1; }
}

void StartProcess(SessionImpl& s)
{
    const auto exe = fs::absolute(s.options.executable);
    if (!fs::is_regular_file(exe)) throw std::runtime_error("solver executable not found");
    //A solver that dies before the first write must not kill the tool
    //with SIGPIPE: ignore the signal so write() reports EPIPE the way
    //Windows reports ERROR_NO_DATA, and the fault maps to a ToolError.
    struct sigaction pipeDisposition{};
    pipeDisposition.sa_handler = SIG_IGN;
    sigaction(SIGPIPE, &pipeDisposition, nullptr);
    int toChild[2], fromChild[2];
    if (pipe(toChild) || pipe(fromChild)) throw std::runtime_error("cannot create solver pipes");
    s.inWrite = toChild[1];
    s.outRead = fromChild[0];
    try {
        Fd childRead(toChild[0]), childWrite(fromChild[1]);
        //Scope exit closes the parent's copies of the child-side ends;
        //holding them would keep the stdout pipe alive after the child
        //dies, so poll would never see its EOF.
        struct Actions {
            posix_spawn_file_actions_t value;
            Actions() { if (posix_spawn_file_actions_init(&value)) throw std::runtime_error("spawn setup failed"); }
            ~Actions() { posix_spawn_file_actions_destroy(&value); }
        } actions;
        if (posix_spawn_file_actions_adddup2(&actions.value, toChild[0], STDIN_FILENO) ||
            posix_spawn_file_actions_adddup2(&actions.value, fromChild[1], STDOUT_FILENO) ||
            posix_spawn_file_actions_addopen(&actions.value, STDERR_FILENO, "/dev/null", O_WRONLY, 0))
            throw std::runtime_error("cannot wire solver pipes");
        struct sigaction disposition{};
        if (sigaction(SIGCHLD, nullptr, &disposition) || disposition.sa_handler == SIG_IGN ||
            (disposition.sa_flags & SA_NOCLDWAIT))
            throw std::runtime_error("solver requires waitable children");
        auto path = exe.string();
        char flagSmt2[] = "-smt2", flagIn[] = "-in";
        char* args[]{path.data(), flagSmt2, flagIn, nullptr};
        if (posix_spawn(&s.child, path.c_str(), &actions.value, nullptr, args, environ))
            throw std::runtime_error("cannot start solver");
    } catch (...) {
        StopSession(s);
        throw;
    }
}

void SendCommand(SessionImpl& s, const std::string& text)
{
    if (s.killed) throw std::runtime_error("solver session closed");
    const char* p = text.data();
    while (p != text.data() + text.size()) {
        const auto n = write(s.inWrite, p, text.size() - static_cast<std::size_t>(p - text.data()));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) throw std::runtime_error("cannot feed the solver");
        p += n;
    }
}

std::string AwaitAnswer(SessionImpl& s)
{
    for (;;) {
        std::string answer;
        if (TakeAnswer(&s.pending, &answer)) return answer;
        auto remaining = std::chrono::duration_cast<std::chrono::milliseconds>(s.deadline - Clock::now());
        pollfd fd{s.outRead, POLLIN, 0};
        const int ready = poll(&fd, 1, static_cast<int>(std::max(0LL, static_cast<long long>(remaining.count()))));
        if (ready < 0) {
            if (errno == EINTR) continue;
            throw std::runtime_error("cannot poll solver output");
        }
        if (ready == 0) { StopSession(s); throw ToolTimeout{}; }
        char chunk[4096];
        const auto n = read(s.outRead, chunk, sizeof chunk);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            int status;
            const auto gone = waitpid(s.child, &status, WNOHANG);
            throw std::runtime_error(gone == s.child && WIFEXITED(status) && WEXITSTATUS(status)
                ? "solver exited unsuccessfully" : "solver closed the pipe");
        }
        s.pending.append(chunk, n);
        if (s.pending.size() > MAX_OUTPUT)
            throw std::runtime_error("solver output limit exceeded");
    }
}
#endif

//Arms the per-exchange budget: the wall clock is the whole budget and
//Z3's own :timeout fires 500ms early, so a budget the solver honors
//ends in an "unknown" answer instead of a killed process.
void ArmBudget(SessionImpl& s)
{
    s.deadline = Clock::now() + s.options.timeout;
    const auto early = s.options.timeout - EARLY;
    if (early.count() > 0) {
        std::ostringstream text;
        text << "(set-option :timeout " << early.count() << ")\n";
        SendCommand(s, text.str());
    }
}
} // namespace

SessionImpl::~SessionImpl() { StopSession(*this); }

SolverSession::SolverSession(const SolverOptions& options) : impl(new SessionImpl(options))
{
    if (options.timeout.count() <= 0) { delete impl; impl = nullptr; throw ToolTimeout{}; }
    try {
        StartProcess(*impl);
        ArmBudget(*impl);
        SendCommand(*impl, "(check-sat)\n");
        auto greeting = AwaitAnswer(*impl);
        while (!greeting.empty() && std::isspace(static_cast<unsigned char>(greeting.back())))
            greeting.pop_back();
        if (greeting != "sat" && greeting != "unsat" && greeting != "unknown")
            throw std::runtime_error("solver did not greet");
    } catch (...) {
        StopSession(*impl);
        delete impl;
        impl = nullptr;
        throw;
    }
}

SolverSession::~SolverSession() { delete impl; }

void SolverSession::Send(const std::string& commands) { SendCommand(*impl, commands); }

std::string SolverSession::Ask(const std::string& command)
{
    ArmBudget(*impl);
    SendCommand(*impl, command);
    return AwaitAnswer(*impl);
}

void SolverSession::Kill() { StopSession(*impl); }
} // namespace nlang::verification
