/*---
    InterpreterTranslated.cpp — v0.17.5: NLangThrow -> host exception
    translation (Exception/Cancelled/ExceptionGroup) with async snapshots.
    Split from InterpreterImpl.cpp's size budget.
---*/
#include "InterpreterImpl.h"
#include <cstring>
#include <utility>

namespace nlang {

namespace {

std::vector<std::string> ReadListStrings(VmExecutor& executor,
                                         int32_t heapIdx, int fieldIdx) {
    std::vector<std::string> out;
    try {
        uint8_t cell[8] = {};
        executor.HostFieldCellGet(heapIdx, fieldIdx, cell);
        int32_t listIdx = 0;
        std::memcpy(&listIdx, cell, sizeof(listIdx));
        if (listIdx > 0) {
            const uint32_t count = executor.HostListSize(listIdx);
            for (uint32_t i = 0; i < count; ++i)
                out.push_back(executor.StrValCopy(
                    executor.HostListGet(listIdx, i)));
        }
    } catch (const std::runtime_error&) {
    }
    return out;
}

std::vector<std::string> GroupInner(VmExecutor& executor, int32_t heapIdx) {
    std::vector<std::string> inner;
    try {
        uint8_t cell[8] = {};
        executor.HostFieldCellGet(heapIdx, 5, cell);   //exceptions
        int32_t listIdx = 0;
        std::memcpy(&listIdx, cell, sizeof(listIdx));
        if (listIdx > 0) {
            const uint32_t count = executor.HostListSize(listIdx);
            for (uint32_t i = 0; i < count; ++i) {
                const int32_t child = executor.HostListGet(listIdx, i);
                std::string line = "Exception";
                try {
                    line = executor.HostClassName(child);
                    uint8_t mcell[8] = {};
                    executor.HostFieldCellGet(child, 0, mcell);
                    int32_t mh = 0;
                    std::memcpy(&mh, mcell, sizeof(mh));
                    if (mh != 0)
                        line += ": " + executor.StrValCopy(mh);
                } catch (const std::runtime_error&) {
                }
                inner.push_back(std::move(line));
            }
        }
    } catch (const std::runtime_error&) {
    }
    return inner;
}

} // namespace

void Interpreter::Impl::ThrowTranslated(VmExecutor& executor,
                                        const struct NLangThrow& t) {
    Exception ex = TranslateNLangThrow(executor, t);
    if (ex.exceptionClass() == "Cancelled" && t.heapIdx > 0) {
        std::string reason;
        try {
            uint8_t cell[8] = {};
            executor.HostFieldCellGet(t.heapIdx, 5, cell);   //reason
            int32_t handle = 0;
            std::memcpy(&handle, cell, sizeof(handle));
            if (handle != 0)
                reason = executor.StrValCopy(handle);
        } catch (const std::runtime_error&) {
        }
        Cancelled cancelled(ex.message(), ex.backtrace(), std::move(reason));
        cancelled.m_async = ReadListStrings(executor, t.heapIdx, 4);
        throw cancelled;
    }
    if (ex.exceptionClass() == "ExceptionGroup" && t.heapIdx > 0) {
        ExceptionGroup group(ex.message(), ex.backtrace(),
                             GroupInner(executor, t.heapIdx));
        group.m_heapIdx = t.heapIdx;
        group.m_async = ReadListStrings(executor, t.heapIdx, 4);
        throw group;
    }
    ex.m_async = ReadListStrings(executor, t.heapIdx, 4);
    throw ex;
}

} // namespace nlang