/*---
    Isolate each solver invocation in a private temporary directory.
---*/
#include "SolverProcess.h"
#include <algorithm>
#include <fstream>
#include <random>
#include <thread>
#include <stdexcept>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <future>
#include <spawn.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>
#include <cerrno>
extern char** environ;
#endif

namespace nlang::verification {
namespace fs = std::filesystem;
namespace {
constexpr auto MAX_OUTPUT = 1024 * 1024;
constexpr auto POLL = std::chrono::milliseconds(10);
struct Scratch {
    fs::path root;
    Scratch() {
        std::random_device rng;
        root = fs::temp_directory_path() / ("nlang-z3-" + std::to_string(rng()) + "-" + std::to_string(rng()));
        if (!fs::create_directory(root)) throw std::runtime_error("solver scratch directory collision");
    }
    ~Scratch() { std::error_code ec; fs::remove_all(root, ec); }
    Scratch(const Scratch&) = delete;
    Scratch& operator=(const Scratch&) = delete;
};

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
#endif

using Clock = std::chrono::steady_clock;

#ifdef _WIN32
Handle StartSolver(const fs::path& exe, const fs::path& input, const fs::path& output)
{
    SECURITY_ATTRIBUTES attrs{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
    Handle file(CreateFileW(output.c_str(), GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
        &attrs, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
    Handle nullInput(CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        &attrs, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    STARTUPINFOW info{};
    info.cb = sizeof(info);
    info.dwFlags = STARTF_USESTDHANDLES;
    info.hStdInput = nullInput.h;
    Handle nullError(CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
        &attrs, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    info.hStdOutput = file.h;
    info.hStdError = nullError.h;
    PROCESS_INFORMATION process{};
    auto cmd = L"\"" + exe.wstring() + L"\" -smt2 \"" + input.wstring() + L"\"";
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE,
                        CREATE_NO_WINDOW, nullptr, nullptr, &info, &process))
        throw std::runtime_error("cannot start solver");
    Handle thread(process.hThread);
    return Handle(process.hProcess);
}
#else
pid_t StartSolver(const fs::path& exe, const fs::path& input, const fs::path& output)
{
    struct Actions {
        posix_spawn_file_actions_t value;
        Actions() {
            if (posix_spawn_file_actions_init(&value)) throw std::runtime_error("spawn setup failed");
        }
        ~Actions() { posix_spawn_file_actions_destroy(&value); }
    } actions;
    if (posix_spawn_file_actions_addopen(&actions.value, STDOUT_FILENO, output.c_str(),
            O_WRONLY | O_CREAT | O_EXCL, 0600) ||
        posix_spawn_file_actions_addopen(&actions.value, STDERR_FILENO, "/dev/null", O_WRONLY, 0))
        throw std::runtime_error("cannot redirect solver output");
    auto path = exe.string(), file = input.string();
    char flag[] = "-smt2";
    char* args[]{path.data(), flag, file.data(), nullptr};
    struct sigaction disposition{};
    if (sigaction(SIGCHLD, nullptr, &disposition) || disposition.sa_handler == SIG_IGN ||
        (disposition.sa_flags & SA_NOCLDWAIT))
        throw std::runtime_error("solver requires waitable children");
    pid_t child;
    if (posix_spawn(&child, path.c_str(), &actions.value, nullptr, args, environ))
        throw std::runtime_error("cannot start solver");
    return child;
}

void StopSolver(pid_t child)
{
    //Never signal a child that has already been reaped.
    int status;
    pid_t pending;
    do { pending = waitpid(child, &status, WNOHANG); } while (pending == -1 && errno == EINTR);
    if (pending != 0) return;
    kill(child, SIGKILL);
    while (waitpid(child, nullptr, 0) == -1 && errno == EINTR) {}
}

std::future<Clock::time_point> ObserveExit(pid_t child)
{
    //Keep the child waitable until this thread reaps it. Its PID cannot
    //be reused if termination races with the timeout or output cap.
    try {
        return std::async(std::launch::async, [child] {
            siginfo_t info{};
            while (waitid(P_PID, child, &info, WEXITED | WNOWAIT) != 0) {
                if (errno != EINTR) throw std::runtime_error("solver wait failed");
            }
            return Clock::now();
        });
    } catch (...) {
        StopSolver(child);
        throw;
    }
}
#endif

void Invoke(const SolverOptions& options, const fs::path& input, const fs::path& output)
{
    const auto start = Clock::now();
    const auto exe = fs::absolute(options.executable);
    if (!fs::is_regular_file(exe)) throw std::runtime_error("solver executable not found");
    auto child = StartSolver(exe, input, output);
#ifdef _WIN32
    auto stop = [&] { TerminateProcess(child.h, 1); WaitForSingleObject(child.h, INFINITE); };
#else
    auto stop = [&] { StopSolver(child); };
    auto finished = ObserveExit(child);
#endif
    for (;;) {
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - start);
        if (elapsed >= options.timeout) { stop(); throw ToolTimeout{}; }
        const auto interval = std::min(POLL, options.timeout - elapsed);
#ifdef _WIN32
        const auto wait = WaitForSingleObject(child.h, static_cast<DWORD>(interval.count()));
        if (wait == WAIT_OBJECT_0) {
            if (Clock::now() - start >= options.timeout) throw ToolTimeout{};
            DWORD code;
            if (!GetExitCodeProcess(child.h, &code) || code)
                throw std::runtime_error("solver exited unsuccessfully");
            return;
        }
        if (wait != WAIT_TIMEOUT) { stop(); throw std::runtime_error("solver wait failed"); }
#else
        if (finished.wait_for(interval) == std::future_status::ready) {
            Clock::time_point end;
            try { end = finished.get(); }
            catch (...) { stop(); throw; }
            int status;
            pid_t done;
            do { done = waitpid(child, &status, 0); } while (done == -1 && errno == EINTR);
            if (end - start >= options.timeout) throw ToolTimeout{};
            if (done != child || !WIFEXITED(status) || WEXITSTATUS(status))
                throw std::runtime_error("solver exited unsuccessfully");
            return;
        }
#endif
        std::error_code ec;
        if (fs::file_size(output, ec) > MAX_OUTPUT || ec) {
            stop();
            throw std::runtime_error("cannot read bounded solver output");
        }
        if (Clock::now() - start >= options.timeout) { stop(); throw ToolTimeout{}; }
    }
}
} // namespace

std::string RunSolver(const SolverOptions& options, const std::string& query)
{
    if (options.timeout.count() <= 0) throw ToolTimeout{};
    Scratch dir;
    const auto input = dir.root / "query.smt2", output = dir.root / "response";
    std::ofstream script(input, std::ios::binary);
    script << query;
    script.close();
    if (!script) throw std::runtime_error("cannot write solver query");
    Invoke(options, input, output);
    const auto size = fs::file_size(output);
    if (size > MAX_OUTPUT) throw std::runtime_error("solver output limit exceeded");
    std::string response(size, '\0');
    if (!std::ifstream(output, std::ios::binary).read(response.data(), size))
        throw std::runtime_error("cannot read solver output");
    return response;
}
} // namespace nlang::verification
