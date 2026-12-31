// fs native byte-stream family — readBytes / readFloats / writeBytes.
// Split out of fs_native.cpp (source-size guard ceilings); the shared
// helpers live in fs_native_internal.h and the registration table
// stays in fs_native.cpp (one init export per native library). Same
// contract as the rest of the module: failures raise IOException with
// the path named, nothing else crosses the native ABI.
#include "fs_native_internal.h"

#include <cstdint>
#include <cstring>
#include <fstream>
#include <string>

using nlang::native::ArgArray;
using nlang::native::ArgInt;
using nlang::native::ArgString;
using nlang::native::ReturnInt;

// DoS bound for the whole-file reads: same 16 MiB cap io.readFile enforces.
namespace {
constexpr unsigned long long kMaxReadBytes = 16ull * 1024ull * 1024ull;
}

// Shared whole-file read: open check, size cap and short-read check, with
// every failure mapped to IOException naming the path.
namespace {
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
namespace {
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
    //Close before checking: a buffered write only fails when the buffer
    //drains at close ("/dev/full" accepts the open and the write, and
    //fails the flush). io's WriteLike is the twin contract (R-3).
    out.close();
    if (out.fail())
        RaiseIo(h, "fs.writeBytes: write error on \"" + path + "\".");
}
