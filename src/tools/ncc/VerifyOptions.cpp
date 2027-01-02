/*---
    ncc --verify option parsing: flags, the project manifest and the
    post-parse validation, one concern per function.
---*/
#include "VerifyOptions.h"
#include <nlang/pkg/ProjectFile.h>
#include <charconv>
#include <cstdlib>
#include <sstream>
#include <stdexcept>

namespace nlang::verifyopt {
namespace {

namespace fs = std::filesystem;
using std::string;

fs::path DefaultSolver()
{
    auto* env = std::getenv("PATH");
    if (!env) return {};
#ifdef _WIN32
    constexpr auto separator = ';';
    constexpr auto file = "z3.exe";
#else
    constexpr auto separator = ':';
    constexpr auto file = "z3";
#endif
    std::istringstream paths(env);
    for (string dir; std::getline(paths, dir, separator); ) {
        auto path = fs::u8path(dir) / file;
        if (!dir.empty() && path.is_absolute() && fs::is_regular_file(path)) return path;
    }
    return {};
}

std::chrono::milliseconds Duration(const string& value)
{
    int ms = 0;
    auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, ms);
    if (parsed.ec != std::errc{} || parsed.ptr != end || ms < 0)
        throw std::runtime_error("invalid timeout");
    return std::chrono::milliseconds(ms);
}

Options ParseFlags(int argc, char** argv, bool preview)
{
    Options opts;
    //Scan from argv[1]: the mode flag used to be pinned there, but the
    //project spelling (ncc -p x.nproj --verify) puts -p first.
    for (int i = 1; i < argc; ++i) {
        string arg = argv[i];
        auto next = [&]() -> string {
            if (++i == argc) throw std::runtime_error("missing option value");
            return argv[i];
        };
        if (arg == "--strict") opts.strict = true;
        else if (arg == "--review") opts.review = true;
        else if (arg == "--repair-task") opts.repairTask = true;
        else if (arg == "--assume-nvm-boundaries") opts.nvm = true;
        else if (arg == "--format=json") continue;
        //The mode flag may sit anywhere now (ncc -p x.nproj --verify);
        //the caller has already acted on it.
        else if (arg == "--verify" || arg == "--verification-index"
                 || arg == "--verification-preview") continue;
        else if (arg == "-p" || arg == "--project") {
            if (!opts.projectFile.empty()) throw std::runtime_error("duplicate " + arg);
            opts.projectFile = fs::u8path(next());
            if (opts.projectFile.empty()) throw std::runtime_error("empty " + arg);
        }
        else if (arg == "--nvm" || arg == "--io-native" || arg == "--io-reference") {
            auto& path = arg == "--nvm" ? opts.runtime :
                         arg == "--io-native" ? opts.ioNative : opts.ioReference;
            if (!path.empty()) throw std::runtime_error("duplicate " + arg);
            path = fs::u8path(next());
            if (path.empty()) throw std::runtime_error("empty " + arg);
        }
        else if (arg == "--defer" && preview) {
            if (!opts.deferred.insert(next()).second) throw std::runtime_error("duplicate deferred target");
        }
        else if (arg == "--dependency") opts.dependencies.push_back(fs::u8path(next()));
        else if (arg == "--policy") opts.policy = fs::u8path(next());
        else if (arg == "--z3") opts.solver.executable = fs::u8path(next());
        else if (arg == "--timeout-ms") opts.solver.timeout = Duration(next());
        else if (arg.empty() || arg.front() == '-' || !opts.source.empty())
            throw std::runtime_error("unexpected argument: " + arg);
        else opts.source = fs::u8path(arg);
    }
    return opts;
}

//v0.16.32 §3: the manifest is the source list. The first declared
//source is the entry and the rest ride as analyzed dependencies —
//identical semantics to listing them by hand, so scope, sweep and
//index all see the whole project without a second code path. Hand
//sources or dependencies would silently split the view NIDE shows,
//so they are refused instead.
void ApplyManifest(Options& opts)
{
    if (!opts.source.empty())
        throw std::runtime_error("-p cannot be combined with a source file argument");
    if (!opts.dependencies.empty())
        throw std::runtime_error("-p cannot be combined with --dependency: the manifest is the source list");
    nlang::pkg::ProjectFile project;
    string error;
    if (!nlang::pkg::ProjectFile::Load(opts.projectFile.u8string(), project, error))
        throw std::runtime_error(error);
    opts.source = fs::u8path(project.sources.front());
    for (size_t i = 1; i < project.sources.size(); ++i)
        opts.dependencies.push_back(fs::u8path(project.sources[i]));
}

void Validate(Options& opts)
{
    if (opts.source.empty()) throw std::runtime_error("missing source file");
    if ((!opts.runtime.empty() || !opts.ioNative.empty() || !opts.ioReference.empty()) &&
        (!opts.nvm || opts.runtime.empty() || opts.ioNative.empty() || opts.ioReference.empty()))
        throw std::runtime_error("io requires --assume-nvm-boundaries --nvm --io-native --io-reference");
    if (opts.nvm && (!opts.policy.empty() || opts.strict))
        throw std::runtime_error("NVM boundary assumptions cannot override verification policy");
    if (opts.strict && opts.policy.empty()) throw std::runtime_error("--strict requires --policy");
    if (opts.review && opts.policy.empty()) throw std::runtime_error("--review requires --policy");
    if (opts.solver.executable.empty()) opts.solver.executable = DefaultSolver();
}

} // namespace

Options Parse(int argc, char** argv, bool preview)
{
    auto opts = ParseFlags(argc, argv, preview);
    if (!opts.projectFile.empty()) ApplyManifest(opts);
    Validate(opts);
    return opts;
}

std::string CommandLine(int argc, char** argv)
{
    string text;
    for (int i = 1; i < argc; ++i) {
        if (!text.empty()) text += ' ';
        text += argv[i];
    }
    return text;
}

}
