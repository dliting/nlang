// fs native internals shared by both TUs of the nlang_fs library:
// fs_native.cpp (names, directories, metadata, copy/move) and
// fs_native_bytes.cpp (the whole-file byte-stream family). The
// registration table stays in fs_native.cpp — one init export per
// native library. Everything here is header-only so no third TU is
// needed.
#ifndef NLANG_FS_NATIVE_INTERNAL_H
#define NLANG_FS_NATIVE_INTERNAL_H

#include <nlang/vm/NativeHost.h>

#include <stdint.h>
#include <string>

// Every mutating/querying failure raises IOException with the failing
// operation named.
inline void RaiseIo(NativeHost* h, const std::string& msg) {
    nlang::native::Raise(h, NEXC_IOException, msg);
}

// A path argument is never null: string handle 0 is the live empty
// string (ABI ruling D26), so the old null-path branch was unreachable
// as null and instead threw NullPointerException at every live ""
// — that misread was the R-5 defect itself. An empty path names no
// file: IOException "path is empty", fs.removeTree's precedent, now
// uniform across every raising native. The never-raise type predicates
// and isReadOnly stay outside this contract: a path that cannot be
// stat simply answers "no", as the module header documents.
inline void CheckUsablePath(NativeHost* h, const char* funcName,
                            const uint8_t* a, int slot = 0) {
    if (nlang::native::ArgString(h, a, slot).empty())
        RaiseIo(h, std::string(funcName) + ": path is empty.");
}

// The byte-stream family (fs_native_bytes.cpp; registered in
// fs_native.cpp's table).
void FsReadBytes(NativeHost* h, uint8_t* ret, const uint8_t* a,
                 int argCount);
void FsReadFloats(NativeHost* h, uint8_t* ret, const uint8_t* a,
                  int argCount);
void FsWriteBytes(NativeHost* h, uint8_t* ret, const uint8_t* a,
                  int argCount);

// The move entry: external linkage so the failure-path unit test
// (test_native_fs.cpp) registers the real function in-process.
void FsMove(NativeHost* h, uint8_t* ret, const uint8_t* a, int argCount);

#endif
