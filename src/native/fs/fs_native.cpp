// fs native module — the dynamically-loaded implementation of the `fs`
// namespace (names, directories, metadata, the binary whole-file read pair
// and the whole-file byte write; whole-text file content lives in io).
// Built as nlang_fs.dll /
// libnlang_fs.so and loaded through the same mechanism as a third-party
// native library.
//
// Depends only on the NativeHost ABI, the C++ standard library and
// <filesystem> (used with std::error_code, so no C++ exceptions cross the
// native ABI). Mutating/querying failures raise IOException; the three type
// predicates never raise — a path that cannot be stat simply answers "no".
#include "FileTimeEpoch.h"
#include "fs_native_internal.h"

#include <nlang/vm/NativeHost.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>
#if defined(_WIN32)
#include <windows.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

using nlang::native::ArgArray;
using nlang::native::ArgInt;
using nlang::native::ArgString;
using nlang::native::FileTimeToEpochMs;
using nlang::native::ReturnInt;
using nlang::native::ReturnLong;
using nlang::native::ReturnString;

namespace {

namespace fsys = std::filesystem;

//--- type predicates (never raise) -----------------------------------------
void FsExists(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    std::error_code ec;
    bool ok = fsys::exists(ArgString(h, a, 0), ec);
    ReturnInt(ret, ok ? 1 : 0);
}
void FsIsFile(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    std::error_code ec;
    bool ok = fsys::is_regular_file(ArgString(h, a, 0), ec);
    ReturnInt(ret, ok ? 1 : 0);
}
void FsIsDirectory(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    std::error_code ec;
    bool ok = fsys::is_directory(ArgString(h, a, 0), ec);
    ReturnInt(ret, ok ? 1 : 0);
}

//--- size -------------------------------------------------------------------
void FsSize(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    CheckUsablePath(h, "fs.size", a);
    const std::string path = ArgString(h, a, 0);
    std::error_code stEc;
    fsys::file_status st = fsys::status(path, stEc);
    if (st.type() == fsys::file_type::none)
        RaiseIo(h, "fs.size: cannot stat \"" + path + "\": "
                + stEc.message() + ".");
    if (!fsys::exists(st))
        RaiseIo(h, "fs.size: \"" + path + "\" does not exist.");
    if (!fsys::is_regular_file(st))
        RaiseIo(h, "fs.size: \"" + path + "\" is not a regular file.");

    std::error_code szEc;
    std::uintmax_t bytes = fsys::file_size(path, szEc);
    if (szEc)
        RaiseIo(h, "fs.size: cannot stat \"" + path + "\": "
                + szEc.message() + ".");
    if (bytes > static_cast<std::uintmax_t>(INT32_MAX))
        RaiseIo(h, "fs.size: \"" + path + "\" is too large for int.");
    ReturnInt(ret, static_cast<int32_t>(bytes));
}

//--- listFiles --------------------------------------------------------------
void FsListFiles(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    CheckUsablePath(h, "fs.listFiles", a);
    const std::string path = ArgString(h, a, 0);
    std::error_code itEc;
    fsys::directory_iterator it(path, itEc);
    if (itEc)
        RaiseIo(h, "fs.listFiles: cannot open \"" + path + "\": "
                + itEc.message() + ".");

    // Names only (no directory prefix), regular files only, sorted so the
    // unspecified OS iteration order does not affect the result.
    std::vector<std::string> names;
    fsys::directory_iterator end;
    while (it != end) {
        std::error_code typeEc;
        if (it->is_regular_file(typeEc))
            names.push_back(it->path().filename().generic_string());
        it.increment(itEc);
        if (itEc)
            RaiseIo(h, "fs.listFiles: iteration error in \"" + path + "\": "
                    + itEc.message() + ".");
    }
    std::sort(names.begin(), names.end());

    // Build the List<string> through the host; the c_str pointers and the
    // byte lengths stay valid for the duration of this one synchronous call.
    std::vector<const char*> ptrs;
    std::vector<int64_t> lens;
    ptrs.reserve(names.size());
    lens.reserve(names.size());
    for (const std::string& n : names) {
        ptrs.push_back(n.c_str());
        lens.push_back(static_cast<int64_t>(n.size()));
    }
    ReturnInt(ret, h->newListString(h, ptrs.data(), lens.data(),
                                    static_cast<int>(ptrs.size())));
}

//--- makeDirs / remove ------------------------------------------------------
void FsMakeDirs(NativeHost* h, uint8_t*, const uint8_t* a, int) {
    CheckUsablePath(h, "fs.makeDirs", a);
    const std::string path = ArgString(h, a, 0);
    std::error_code ec;
    fsys::create_directories(path, ec);  // mkdir -p; existing dir is success
    if (ec)
        RaiseIo(h, "fs.makeDirs: cannot create \"" + path + "\": "
                + ec.message() + ".");
}
void FsRemove(NativeHost* h, uint8_t*, const uint8_t* a, int) {
    CheckUsablePath(h, "fs.remove", a);
    const std::string path = ArgString(h, a, 0);
    std::error_code ec;
    fsys::remove(path, ec);  // file or empty dir; missing path is a no-op
    if (ec)
        RaiseIo(h, "fs.remove: cannot remove \"" + path + "\": "
                + ec.message() + ".");
}

// Last-modified time of a path, in milliseconds since the Unix epoch. The
// timestamp itself comes from <filesystem>; FileTimeEpoch.h bridges it out of
// that clock's implementation-defined epoch. Returns false when the stat
// failed, so the caller names the path in its diagnostic.
bool StatModifiedTimeMs(const fsys::path& path, long long& msOut) {
    std::error_code ec;
    const fsys::file_time_type fileTime = fsys::last_write_time(path, ec);
    if (ec)
        return false;
    // Sampling order is load-bearing (see FileTimeEpoch.h): the system clock
    // goes first, so the gap between the two reads subtracts and the answer
    // never lands ahead of the write it reports.
    const auto systemNow = std::chrono::system_clock::now();
    const auto fileNow = fsys::file_time_type::clock::now();
    msOut = FileTimeToEpochMs(fileTime, systemNow, fileNow);
    return true;
}

void FsModifiedTimeMs(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    CheckUsablePath(h, "fs.modifiedTimeMs", a);
    const std::string path = ArgString(h, a, 0);
    long long ms = 0;
    if (!StatModifiedTimeMs(fsys::path(path), ms))
        RaiseIo(h, "fs.modifiedTimeMs: cannot stat \"" + path + "\".");
    ReturnLong(ret, static_cast<int64_t>(ms));
}


//--- createdTimeMs / accessedTimeMs ------------------------------------------
// Windows reads both times straight from the file attributes (the real
// creation time); POSIX has no creation time, so createdTimeMs answers
// st_ctime (the inode-change time — the Python os.stat precedent) and
// accessedTimeMs answers st_atime. The manual documents the difference.
#if defined(_WIN32)
long long FileTimeToUnixMs(const FILETIME& ft) {
    const long long ticks =
        (static_cast<long long>(ft.dwHighDateTime) << 32)
        | static_cast<long long>(ft.dwLowDateTime);
    // FILETIME is 100 ns ticks since 1601-01-01; subtract the 369-year
    // offset and rescale to milliseconds.
    return (ticks - 116444736000000000LL) / 10000;
}

bool StatCreatedAccessedMs(const fsys::path& path, long long& createdOut,
                           long long& accessedOut) {
    WIN32_FILE_ATTRIBUTE_DATA attr;
    if (!GetFileAttributesExA(path.string().c_str(),
                              GetFileExInfoStandard, &attr))
        return false;
    createdOut = FileTimeToUnixMs(attr.ftCreationTime);
    accessedOut = FileTimeToUnixMs(attr.ftLastAccessTime);
    return true;
}
#else
bool StatCreatedAccessedMs(const fsys::path& path, long long& createdOut,
                           long long& accessedOut) {
    struct stat st;
    if (::stat(path.string().c_str(), &st) != 0)
        return false;
    createdOut = static_cast<long long>(st.st_ctime) * 1000;
    accessedOut = static_cast<long long>(st.st_atime) * 1000;
    return true;
}
#endif

void FsCreatedTimeMs(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    CheckUsablePath(h, "fs.createdTimeMs", a);
    const std::string path = ArgString(h, a, 0);
    long long created = 0, accessed = 0;
    if (!StatCreatedAccessedMs(fsys::path(path), created, accessed))
        RaiseIo(h, "fs.createdTimeMs: cannot stat \"" + path + "\".");
    ReturnLong(ret, static_cast<int64_t>(created));
}

void FsAccessedTimeMs(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    CheckUsablePath(h, "fs.accessedTimeMs", a);
    const std::string path = ArgString(h, a, 0);
    long long created = 0, accessed = 0;
    if (!StatCreatedAccessedMs(fsys::path(path), created, accessed))
        RaiseIo(h, "fs.accessedTimeMs: cannot stat \"" + path + "\".");
    ReturnLong(ret, static_cast<int64_t>(accessed));
}

//--- isReadOnly --------------------------------------------------------------
// A missing path answers false; this predicate never raises, like the
// type predicates.
#if defined(_WIN32)
void FsIsReadOnly(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    const std::string path = ArgString(h, a, 0);
    WIN32_FILE_ATTRIBUTE_DATA attr;
    if (!GetFileAttributesExA(path.c_str(),
                              GetFileExInfoStandard, &attr)) {
        ReturnInt(ret, 0);
        return;
    }
    ReturnInt(ret,
        (attr.dwFileAttributes & FILE_ATTRIBUTE_READONLY) ? 1 : 0);
}
#else
void FsIsReadOnly(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    const std::string path = ArgString(h, a, 0);
    struct stat st;
    if (::stat(path.c_str(), &st) != 0) {
        ReturnInt(ret, 0);
        return;
    }
    // Read-only == not writable by this process (os.access precedent;
    // a privileged process can write anything, the manual notes this).
    ReturnInt(ret, ::access(path.c_str(), W_OK) != 0 ? 1 : 0);
}
#endif

//--- copy / move / removeTree / listDirs / cwd -------------------------------
void FsCopy(NativeHost* h, uint8_t*, const uint8_t* a, int) {
    CheckUsablePath(h, "fs.copy", a, 0);
    CheckUsablePath(h, "fs.copy", a, 1);
    const std::string src = ArgString(h, a, 0);
    const std::string dst = ArgString(h, a, 1);
    std::error_code ec;
    // copy_options::none: an existing destination is an error — no
    // silent overwrite; the caller removes the destination first.
    // Only regular files copy.
    fsys::copy_file(src, dst, fsys::copy_options::none, ec);
    if (ec)
        RaiseIo(h, "fs.copy: cannot copy \"" + src + "\" to \"" + dst
                + "\": " + ec.message() + ".");
}


void FsRemoveTree(NativeHost* h, uint8_t*, const uint8_t* a, int) {
    CheckUsablePath(h, "fs.removeTree", a);
    const std::string path = ArgString(h, a, 0);
    std::error_code ec;
    fsys::remove_all(path, ec);  // a missing path removes nothing: no-op
    if (ec)
        RaiseIo(h, "fs.removeTree: cannot remove \"" + path + "\": "
                + ec.message() + ".");
}

void FsListDirs(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    CheckUsablePath(h, "fs.listDirs", a);
    const std::string path = ArgString(h, a, 0);
    std::error_code itEc;
    fsys::directory_iterator it(path, itEc);
    if (itEc)
        RaiseIo(h, "fs.listDirs: cannot open \"" + path + "\": "
                + itEc.message() + ".");

    // Names only (no directory prefix), directories only, sorted —
    // the mirror of FsListFiles for subdirectories.
    std::vector<std::string> names;
    fsys::directory_iterator end;
    while (it != end) {
        std::error_code typeEc;
        if (it->is_directory(typeEc))
            names.push_back(it->path().filename().generic_string());
        it.increment(itEc);
        if (itEc)
            RaiseIo(h, "fs.listDirs: iteration error in \"" + path
                    + "\": " + itEc.message() + ".");
    }
    std::sort(names.begin(), names.end());

    std::vector<const char*> ptrs;
    std::vector<int64_t> lens;
    ptrs.reserve(names.size());
    lens.reserve(names.size());
    for (const std::string& n : names) {
        ptrs.push_back(n.c_str());
        lens.push_back(static_cast<int64_t>(n.size()));
    }
    ReturnInt(ret, h->newListString(h, ptrs.data(), lens.data(),
                                    static_cast<int>(ptrs.size())));
}

void FsCwd(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    std::error_code ec;
    const fsys::path dir = fsys::current_path(ec);
    if (ec)
        RaiseIo(h, "fs.cwd: cannot read the working directory.");
    ReturnString(h, ret, dir.generic_string());  // forward slashes
}

} // namespace

//The move entry has external linkage (declared in
//fs_native_internal.h): the failure-path unit test registers the
//real function in-process — the e2e stdlib_fs_ops script covers the
//DLL's init wiring.
void FsMove(NativeHost* h, uint8_t*, const uint8_t* a, int) {
    CheckUsablePath(h, "fs.move", a, 0);
    CheckUsablePath(h, "fs.move", a, 1);
    const std::string src = ArgString(h, a, 0);
    const std::string dst = ArgString(h, a, 1);
    std::error_code ec;
    fsys::rename(src, dst, ec);  // same-volume atomic; replaces dst
    if (!ec)
        return;
    // v0.16.30 review fix: every rename failure now raises — the old
    // code answered a failed directory move with success (only the
    // copy-fallback's own errors raised). Cross-volume fallback for a
    // regular file: copy to a temporary beside the destination, rename
    // it over the destination, then remove the source. R-2: the old
    // shape copied straight over the destination, so a mid-copy
    // failure truncated it; and a failed source removal reported
    // "cannot move" although the copy had landed — the message now
    // names that state. A directory across volumes, a non-empty
    // destination, a missing parent — all stay errors, reported from
    // the step that actually failed.
    const std::error_code renameEc = ec;
    std::error_code probeEc;
    if (!fsys::is_regular_file(src, probeEc))
        RaiseIo(h, "fs.move: cannot move \"" + src + "\" to \"" + dst
                + "\": " + (probeEc ? probeEc : renameEc).message() + ".");
    fsys::path tmp = dst;
    tmp += ".nlang-move-tmp";
    std::error_code copyEc;
    fsys::copy_file(src, tmp, fsys::copy_options::overwrite_existing,
                    copyEc);
    if (copyEc)
        RaiseIo(h, "fs.move: cannot move \"" + src + "\" to \"" + dst
                + "\": " + copyEc.message() + ".");
    fsys::rename(tmp, dst, copyEc);
    if (copyEc) {
        std::error_code rmEc;
        fsys::remove(tmp, rmEc);   // best effort; the raise names the rename
        RaiseIo(h, "fs.move: cannot move \"" + src + "\" to \"" + dst
                + "\": " + copyEc.message() + ".");
    }
    fsys::remove(src, copyEc);
    if (!copyEc)
        return;              // moved (cross-volume)
    RaiseIo(h, "fs.move: copied \"" + src + "\" to \"" + dst
            + "\", but the source could not be removed: "
            + copyEc.message() + ".");
}

// Module entry point. Everything registered here touches the
// filesystem (unbounded latency) and goes through the blocking
// channel; pure string logic moved into fs.n (v0.16.30).
NLANG_DEFINE_NATIVE_INIT {
    regBlocking(registry, "fs", "exists",         &FsExists);
    regBlocking(registry, "fs", "isFile",         &FsIsFile);
    regBlocking(registry, "fs", "isDirectory",    &FsIsDirectory);
    regBlocking(registry, "fs", "size",           &FsSize);
    regBlocking(registry, "fs", "listFiles",      &FsListFiles);
    regBlocking(registry, "fs", "makeDirs",       &FsMakeDirs);
    regBlocking(registry, "fs", "remove",         &FsRemove);
    regBlocking(registry, "fs", "readBytes",      &FsReadBytes);
    regBlocking(registry, "fs", "readFloats",     &FsReadFloats);
    regBlocking(registry, "fs", "writeBytes",     &FsWriteBytes);
    regBlocking(registry, "fs", "modifiedTimeMs", &FsModifiedTimeMs);
    regBlocking(registry, "fs", "createdTimeMs", &FsCreatedTimeMs);
    regBlocking(registry, "fs", "accessedTimeMs", &FsAccessedTimeMs);
    regBlocking(registry, "fs", "isReadOnly", &FsIsReadOnly);
    regBlocking(registry, "fs", "copy", &FsCopy);
    regBlocking(registry, "fs", "move", &FsMove);
    regBlocking(registry, "fs", "removeTree", &FsRemoveTree);
    regBlocking(registry, "fs", "listDirs", &FsListDirs);
    reg(registry, "fs", "cwd", &FsCwd);
    return NLANG_HOST_ABI_VERSION;
}
