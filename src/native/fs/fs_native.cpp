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

#include <nlang/vm/NativeHost.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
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

// DoS bound for the whole-file reads: same 16 MiB cap io.readFile enforces.
constexpr unsigned long long kMaxReadBytes = 16ull * 1024ull * 1024ull;

void RaiseIo(NativeHost* h, const std::string& msg) {
    nlang::native::Raise(h, NEXC_IOException, msg);
}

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
    const std::string path = ArgString(h, a, 0);
    std::error_code ec;
    fsys::create_directories(path, ec);  // mkdir -p; existing dir is success
    if (ec)
        RaiseIo(h, "fs.makeDirs: cannot create \"" + path + "\": "
                + ec.message() + ".");
}
void FsRemove(NativeHost* h, uint8_t*, const uint8_t* a, int) {
    const std::string path = ArgString(h, a, 0);
    std::error_code ec;
    fsys::remove(path, ec);  // file or empty dir; missing path is a no-op
    if (ec)
        RaiseIo(h, "fs.remove: cannot remove \"" + path + "\": "
                + ec.message() + ".");
}

//--- readBytes / readFloats / writeBytes / modifiedTimeMs -------------------
// Shared whole-file read: open check, size cap and short-read check, with
// every failure mapped to IOException naming the path.
std::string ReadWholeFile(NativeHost* h, const char* funcName,
                          const std::string& path) {
    std::ifstream in(path, std::ios_base::binary);
    if (!in.is_open())
        RaiseIo(h, std::string(funcName) + ": cannot open \"" + path
                + "\".");
    in.seekg(0, std::ios_base::end);
    const std::streamoff size = in.tellg();
    if (size < 0)
        RaiseIo(h, std::string(funcName) + ": cannot determine size of \""
                + path + "\".");
    if (static_cast<unsigned long long>(size) > kMaxReadBytes)
        RaiseIo(h, std::string(funcName) + ": \"" + path
                + "\" is too large to read.");

    std::string bytes(static_cast<size_t>(size), '\0');
    in.seekg(0, std::ios_base::beg);
    if (size > 0)
        in.read(&bytes[0], size);
    if (in.bad() || in.gcount() != static_cast<std::streamsize>(size))
        RaiseIo(h, std::string(funcName) + ": read error on \"" + path
                + "\".");
    return bytes;
}

// A null path is the one string failure that is not an IO failure: the
// program handed no path at all.
void CheckNotNullPath(NativeHost* h, const char* funcName,
                      const uint8_t* a) {
    if (ArgInt(a, 0) == 0)
        nlang::native::Raise(h, NEXC_NullPointer,
                             std::string(funcName) + ": path is null.");
}

void FsReadBytes(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    CheckNotNullPath(h, "fs.readBytes", a);
    const std::string path = ArgString(h, a, 0);
    const std::string bytes = ReadWholeFile(h, "fs.readBytes", path);

    const int32_t count = static_cast<int32_t>(bytes.size());
    const int32_t handle = h->newArray(h, NEK_Byte, count);
    NativeArrayView view;
    h->getArrayView(h, handle, &view);
    // One byte per cell holding 0..255, not a packed memcpy; a script reader
    // materializes the cell in the signed byte domain and masks with & 0xFF
    // for the unsigned value.
    int32_t* cells = static_cast<int32_t*>(view.data);
    for (size_t i = 0; i < bytes.size(); ++i)
        cells[i] = static_cast<uint8_t>(bytes[i]);
    ReturnInt(ret, handle);
}

void FsReadFloats(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    CheckNotNullPath(h, "fs.readFloats", a);
    const std::string path = ArgString(h, a, 0);
    const std::string bytes = ReadWholeFile(h, "fs.readFloats", path);

    if (bytes.size() % 4 != 0)
        nlang::native::Raise(h, NEXC_Base, "fs.readFloats: \"" + path
                + "\" holds " + std::to_string(bytes.size())
                + " bytes, not a multiple of four.");

    const int32_t count = static_cast<int32_t>(bytes.size() / 4);
    const int32_t handle = h->newArray(h, NEK_Float32, count);
    NativeArrayView view;
    h->getArrayView(h, handle, &view);
    float* cells = static_cast<float*>(view.data);
    for (int32_t i = 0; i < count; ++i) {
        // Assemble the float32 bit pattern from little-endian bytes, so
        // the decode does not depend on the host's byte order.
        const uint32_t bits =
            static_cast<uint32_t>(static_cast<uint8_t>(bytes[4 * i + 0]))
            | (static_cast<uint32_t>(static_cast<uint8_t>(bytes[4 * i + 1])) << 8)
            | (static_cast<uint32_t>(static_cast<uint8_t>(bytes[4 * i + 2])) << 16)
            | (static_cast<uint32_t>(static_cast<uint8_t>(bytes[4 * i + 3])) << 24);
        std::memcpy(&cells[i], &bits, sizeof(float));
    }
    ReturnInt(ret, handle);
}

// Copy a script byte[] argument (1-D, any stride) into a byte buffer — the
// same view-walk shape gzip's codec uses, so a sliced array writes its
// elements and not its tail. A null array means the program handed in no
// data at all, which is NullPointerException like the null path; anything
// that is not a byte array is a type a file cannot hold, so IOException.
bool LoadBytesArg(NativeHost* h, const char* funcName, const uint8_t* a,
                  int slot, std::string& out) {
    if (ArgInt(a, slot) == 0)
        nlang::native::Raise(h, NEXC_NullPointer,
                             std::string(funcName) + ": data is null.");
    NativeArrayView view;
    ArgArray(h, a, slot, &view);
    if (view.rank != 1 ||
        (view.elemKind != NEK_Byte && view.elemKind != NEK_UByte)) {
        RaiseIo(h, std::string(funcName) + ": expected byte[] data");
        return false;
    }
    const int32_t* cells = static_cast<const int32_t*>(view.data);
    const int64_t offset = view.offset;
    const int64_t step = view.strides[0];
    out.assign(static_cast<size_t>(view.elemCount), '\0');
    for (int64_t i = 0; i < view.elemCount; ++i) {
        out[static_cast<size_t>(i)] =
            static_cast<char>(cells[offset + i * step] & 0xFF);
    }
    return true;
}

void FsWriteBytes(NativeHost* h, uint8_t*, const uint8_t* a, int) {
    CheckNotNullPath(h, "fs.writeBytes", a);
    const std::string path = ArgString(h, a, 0);
    std::string bytes;
    if (!LoadBytesArg(h, "fs.writeBytes", a, 1, bytes))
        return;
    // trunc, not app: the pair is "replace the whole file", mirroring how
    // readBytes returns the whole file.
    std::ofstream out(path, std::ios_base::binary | std::ios_base::trunc);
    if (!out.is_open())
        RaiseIo(h, "fs.writeBytes: cannot open \"" + path + "\".");
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!out.good())
        RaiseIo(h, "fs.writeBytes: write error on \"" + path + "\".");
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
    CheckNotNullPath(h, "fs.modifiedTimeMs", a);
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
    const std::string path = ArgString(h, a, 0);
    long long created = 0, accessed = 0;
    if (!StatCreatedAccessedMs(fsys::path(path), created, accessed))
        RaiseIo(h, "fs.createdTimeMs: cannot stat \"" + path + "\".");
    ReturnLong(ret, static_cast<int64_t>(created));
}

void FsAccessedTimeMs(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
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

void FsMove(NativeHost* h, uint8_t*, const uint8_t* a, int) {
    const std::string src = ArgString(h, a, 0);
    const std::string dst = ArgString(h, a, 1);
    std::error_code ec;
    fsys::rename(src, dst, ec);  // same-volume atomic; replaces dst
    if (!ec)
        return;
    // v0.16.30 review fix: every rename failure now raises — the old
    // code answered a failed directory move with success (only the
    // copy-fallback's own errors raised). Cross-volume fallback: copy
    // the regular file, then drop the source. A directory across
    // volumes, a non-empty destination, a missing parent — all stay
    // errors, reported from the step that actually failed.
    const std::error_code renameEc = ec;
    std::error_code probeEc;
    if (fsys::is_regular_file(src, probeEc)) {
        std::error_code copyEc;
        fsys::copy_file(src, dst,
                        fsys::copy_options::overwrite_existing, copyEc);
        if (!copyEc)
            fsys::remove(src, copyEc);
        if (!copyEc)
            return;              // moved (cross-volume)
        RaiseIo(h, "fs.move: cannot move \"" + src + "\" to \"" + dst
                + "\": " + copyEc.message() + ".");
    }
    RaiseIo(h, "fs.move: cannot move \"" + src + "\" to \"" + dst
            + "\": " + (probeEc ? probeEc : renameEc).message() + ".");
}

void FsRemoveTree(NativeHost* h, uint8_t*, const uint8_t* a, int) {
    const std::string path = ArgString(h, a, 0);
    if (path.empty())
        RaiseIo(h, "fs.removeTree: path is empty.");
    std::error_code ec;
    fsys::remove_all(path, ec);  // a missing path removes nothing: no-op
    if (ec)
        RaiseIo(h, "fs.removeTree: cannot remove \"" + path + "\": "
                + ec.message() + ".");
}

void FsListDirs(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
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
