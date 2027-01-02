#include "NativeLibraryLoader.h"

#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>

#if defined(_WIN32)
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#elif defined(__APPLE__)
#  include <dlfcn.h>
#  include <mach-o/dyld.h>
#else
#  include <dlfcn.h>
#endif

namespace nlang {

namespace fs = std::filesystem;

namespace {

void* OpenShared(const std::string& path) {
#if defined(_WIN32)
    return reinterpret_cast<void*>(LoadLibraryA(path.c_str()));
#else
    return dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
#endif
}

void* ResolveSharedSymbol(void* handle, const char* symbol) {
#if defined(_WIN32)
    return reinterpret_cast<void*>(
        GetProcAddress(reinterpret_cast<HMODULE>(handle), symbol));
#else
    return dlsym(handle, symbol);
#endif
}

void CloseShared(void* handle) {
#if defined(_WIN32)
    FreeLibrary(reinterpret_cast<HMODULE>(handle));
#else
    dlclose(handle);
#endif
}

std::string ModuleFileName(const std::string& ns) {
#if defined(_WIN32)
    return "nlang_" + ns + ".dll";
#elif defined(__APPLE__)
    return "libnlang_" + ns + ".dylib";
#else
    return "libnlang_" + ns + ".so";
#endif
}

// Context handed to a module's init as the opaque registry pointer; the
// registration trampoline restores it to forward each function to the
// caller's callback.
struct RegistrationContext {
    RegisterNativeCallback* callback;
};

void RegisterTrampoline(void* registry, const char* ns, const char* name,
                        NativeFn fn) {
    auto* ctx = static_cast<RegistrationContext*>(registry);
    (*ctx->callback)(ns ? ns : "", name ? name : "", fn, /*blocking=*/false);
}

//ABI v5: the blocking channel forwards the same tuple with the flag
//set — the callback (executor-side) records it in the registry entry.
void RegisterBlockingTrampoline(void* registry, const char* ns,
                                const char* name, NativeFn fn) {
    auto* ctx = static_cast<RegistrationContext*>(registry);
    (*ctx->callback)(ns ? ns : "", name ? name : "", fn, /*blocking=*/true);
}

//Resolve and validate the module's ABI probe before its init runs: an
//incompatible module must be rejected before nlang_native_init can
//register or touch host state (its registrations would be pointers
//into a library unloaded on rejection). Throws on a missing probe or a
//version mismatch; returns normally when the module is compatible.
void ValidateModuleAbi(void* handle, const std::string& path) {
    void* probeSymbol = ResolveSharedSymbol(
        handle, "nlang_abi_version");
    if (!probeSymbol) {
        throw std::runtime_error(
            "native module '" + path
            + "' does not export 'nlang_abi_version' — rebuild it "
              "against the current nlang/vm/NativeHost.h (and check "
              "that hand-written exports sit inside extern \"C\")");
    }
    const auto probe = reinterpret_cast<NativeAbiProbeFn>(probeSymbol);
    const uint32_t reported = probe();
    if (reported != NLANG_HOST_ABI_VERSION) {
        throw std::runtime_error(
            "native module '" + path
            + "' reports incompatible ABI version "
            + std::to_string(reported) + "; host expects "
            + std::to_string(NLANG_HOST_ABI_VERSION));
    }
}

} // namespace

NativeLibraryLoader::NativeLibraryLoader() = default;

NativeLibraryLoader::~NativeLibraryLoader() {
    // Unload in reverse load order. The owner must have dropped any
    // references to the registered functions before this point.
    for (auto it = m_loaded.rbegin(); it != m_loaded.rend(); ++it) {
        if (it->handle)
            CloseShared(it->handle);
    }
}

void NativeLibraryLoader::AddSearchDir(std::string dir) {
    m_searchDirs.push_back(std::move(dir));
}

void NativeLibraryLoader::AddPinnedSearchDir(std::string dir) {
    m_pinnedDirs.push_back(std::move(dir));
}

bool NativeLibraryLoader::IsLoaded(const std::string& ns) const {
    for (const auto& module : m_loaded)
        if (module.ns == ns)
            return true;
    return false;
}

const std::vector<std::string>& NativeLibraryLoader::FallbackDirs() const {
    if (m_fallbackResolved)
        return m_fallbackDirs;
    m_fallbackResolved = true;
    const std::string exeDir = ExecutableDir();
    if (exeDir.empty())
        return m_fallbackDirs;
    const std::string configLeaf = fs::path(exeDir).filename().string();
    fs::path cur = fs::absolute(exeDir);
    for (int up = 0; up < 8; ++up) {
        for (const fs::path& candidate :
             {cur / "native" / configLeaf, cur / "native"}) {
            std::error_code ec;
            if (fs::is_directory(candidate, ec))
                m_fallbackDirs.push_back(candidate.string());
        }
        if (!cur.has_parent_path() || cur.parent_path() == cur)
            break;
        cur = cur.parent_path();
    }
    return m_fallbackDirs;
}

std::string NativeLibraryLoader::DescribeSearchedDirs() const {
    std::string searched;
    auto append = [&searched](const std::string& dir) {
        searched += "  ";
        searched += dir;
        searched += "\n";
    };
    for (const auto& dir : m_pinnedDirs)
        append(dir);
    for (const auto& dir : m_searchDirs)
        append(dir);
    for (const auto& dir : FallbackDirs())
        append(dir);
    return searched;
}

std::string NativeLibraryLoader::LocateModuleFile(
    const std::string& ns) const {
    const std::string fileName = ModuleFileName(ns);
    for (const auto& dir : m_pinnedDirs) {
        fs::path candidate = fs::path(dir) / fileName;
        std::error_code ec;
        if (fs::is_regular_file(candidate, ec))
            return candidate.string();
    }
    for (const auto& dir : m_searchDirs) {
        fs::path candidate = fs::path(dir) / fileName;
        std::error_code ec;
        if (fs::is_regular_file(candidate, ec))
            return candidate.string();
    }
    for (const auto& dir : FallbackDirs()) {
        fs::path candidate = fs::path(dir) / fileName;
        std::error_code ec;
        if (fs::is_regular_file(candidate, ec))
            return candidate.string();
    }
    return std::string();
}

void NativeLibraryLoader::EnsureLoaded(
    const std::string& ns, RegisterNativeCallback registerFn, NativeHost* host) {
    if (IsLoaded(ns))
        return;

    const std::string path = LocateModuleFile(ns);
    if (path.empty()) {
        throw std::runtime_error(
            "cannot find native module '" + ModuleFileName(ns)
            + "' for package '" + ns + "'; searched:\n"
            + DescribeSearchedDirs());
    }

    void* handle = OpenShared(path);
    if (!handle)
        throw std::runtime_error("failed to load native module '" + path
                                 + "'");

    //The validator throws on rejection; the handle is still unowned at
    //that point, so release it before the error leaves this function.
    try {
        ValidateModuleAbi(handle, path);
    } catch (...) {
        CloseShared(handle);
        throw;
    }

    void* symbol = ResolveSharedSymbol(handle, "nlang_native_init");
    if (!symbol) {
        CloseShared(handle);
        throw std::runtime_error(
            "native module '" + path
            + "' does not export 'nlang_native_init'");
    }

    auto init = reinterpret_cast<NativeModuleInitFn>(symbol);
    RegistrationContext context{&registerFn};
    //Return value is informational — the probe is the version authority
    //(see NativeHost.h).
    init(&context, &RegisterTrampoline, &RegisterBlockingTrampoline,
        host);

    m_loaded.push_back(LoadedModule{ns, handle});
}

std::string NativeLibraryLoader::ExecutableDir() {
#if defined(_WIN32)
    char buffer[MAX_PATH] = {};
    DWORD length = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
    if (length == 0)
        return std::string();
    return fs::path(buffer).parent_path().string();
#elif defined(__APPLE__)
    char buffer[1024];
    uint32_t size = sizeof(buffer);
    if (_NSGetExecutablePath(buffer, &size) != 0)
        return std::string();
    return fs::path(buffer).parent_path().string();
#else
    std::error_code ec;
    fs::path exe = fs::read_symlink("/proc/self/exe", ec);
    if (ec)
        return std::string();
    return exe.parent_path().string();
#endif
}

} // namespace nlang
