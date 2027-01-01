/*---
    VmExecutorAggregate.cpp — v0.17.4 multi-failure aggregation and the
    suppressed list: building ExceptionGroup, appending a suppressed
    exception, and the shared multi-line report formatter.
---*/
#include "VmExecutor.h"
#include "FramePosition.h"
#include <algorithm>
#include <sstream>
#include <unordered_set>

namespace nlang {

//Build one ExceptionGroup over the given (childId, exception) failures.
//No throw on a missing class: degrade by returning 0 (the domain keeps
//the first failure then).
int32_t VmExecutor::BuildExceptionGroup(
        const std::vector<std::pair<int, int32_t>>& failures) {
    if (m_exceptionGroupClassIdx < 0 || failures.empty())
        return 0;
    DomainGuard g(m_domainLocks, DomainId::Container);
    int32_t groupIdx = AllocClassOnHeap(
        static_cast<uint16_t>(m_exceptionGroupClassIdx));
    int32_t msgHandle = CreateNewString(
        std::to_string(failures.size()) + " task(s) failed");
    m_structHeap[static_cast<size_t>(groupIdx)][1] = msgHandle;
    m_structHeap[static_cast<size_t>(groupIdx)][5] = 0;
    int32_t bt = CreateBacktraceList();
    if (bt > 0)
        m_structHeap[static_cast<size_t>(groupIdx)][3] = bt;
    int32_t sup = AllocClassOnHeap(static_cast<uint16_t>(m_listClassIdx));
    if (sup > 0) {
        m_structHeap[static_cast<size_t>(sup)][1] = AllocListHandle();
        m_structHeap[static_cast<size_t>(groupIdx)][7] = sup;
    }
    int32_t asyncList = AllocClassOnHeap(
        static_cast<uint16_t>(m_listClassIdx));
    if (asyncList > 0) {
        m_structHeap[static_cast<size_t>(asyncList)][1] = AllocListHandle();
        m_structHeap[static_cast<size_t>(groupIdx)][9] = asyncList;
    }
    int32_t inner = AllocClassOnHeap(static_cast<uint16_t>(m_listClassIdx));
    if (inner > 0) {
        const int32_t handle = AllocListHandle();
        m_structHeap[static_cast<size_t>(inner)][1] = handle;
        if (handle > 0) {
            auto& elems = m_listStore[static_cast<size_t>(handle) - 1]
                              .elements;
            for (const auto& item : failures)
                elems.push_back(item.second);
        }
        m_structHeap[static_cast<size_t>(groupIdx)][11] = inner;
    }
    return groupIdx;
}

std::string VmExecutor::SiteOfFrame(const CallFrame& frame) const {
    if (!frame.func)
        return "<unknown>";
    const FramePosition pos = PositionOfFrame(frame);
    std::string site = frame.func->name;
    site += " (" + frame.func->sourceFile + ":"
        + (pos.line > 0 ? std::to_string(pos.line) : "?") + ")";
    return site;
}

//Append one async causal entry (List<string> cell9), de-duplicated by
//text. The new string is created under the Container lock and pushed
//immediately; the exception object is rooted by its context/in-flight
//handle.
void VmExecutor::AppendAsyncTrace(int32_t excIdx, const std::string& entry) {
    if (excIdx <= 0 || static_cast<size_t>(excIdx) >= m_structHeap.size())
        return;
    DomainGuard g(m_domainLocks, DomainId::Container);
    int32_t listHeap = m_structHeap[static_cast<size_t>(excIdx)][9];
    if (listHeap <= 0 || static_cast<size_t>(listHeap) >= m_structHeap.size())
        return;
    const int32_t handle = m_structHeap[static_cast<size_t>(listHeap)][1];
    if (handle <= 0 || static_cast<size_t>(handle) > m_listStore.size())
        return;
    auto& elems = m_listStore[static_cast<size_t>(handle) - 1].elements;
    for (int32_t existing : elems) {
        try {
            if (existing > 0 && StrValCopy(existing) == entry)
                return;
        } catch (const std::runtime_error&) {
        }
    }
    elems.push_back(CreateNewString(entry));
}

//Append one replaced exception to the target''s suppressed List (cell7),
//de-duplicated by heap handle. An exception without a usable list is a
//silent no-op (defensive: VM-built exceptions always get one).
void VmExecutor::AppendSuppressed(int32_t targetExcIdx,
                                  int32_t suppressedExcIdx) {
    if (targetExcIdx <= 0 || suppressedExcIdx <= 0
        || static_cast<size_t>(targetExcIdx) >= m_structHeap.size())
        return;
    DomainGuard g(m_domainLocks, DomainId::Container);
    int32_t listHeap = m_structHeap[static_cast<size_t>(targetExcIdx)][7];
    if (listHeap <= 0
        || static_cast<size_t>(listHeap) >= m_structHeap.size())
        return;
    const int32_t handle
        = m_structHeap[static_cast<size_t>(listHeap)][1];
    if (handle <= 0 || static_cast<size_t>(handle) > m_listStore.size())
        return;
    auto& elems = m_listStore[static_cast<size_t>(handle) - 1].elements;
    if (std::find(elems.begin(), elems.end(), suppressedExcIdx) == elems.end())
        elems.push_back(suppressedExcIdx);
}

namespace {
std::string ExcClass(VmExecutor& e, int32_t idx) {
    if (idx <= 0)
        return "Exception";
    try {
        return e.HostClassName(idx);
    } catch (const std::runtime_error&) {
        return "Exception";
    }
}
std::string ExcMessage(VmExecutor& e, int32_t idx) {
    if (idx <= 0)
        return "";
    try {
        uint8_t cell[8] = {};
        e.HostFieldCellGet(idx, 0, cell);   //message
        int32_t handle = 0;
        std::memcpy(&handle, cell, sizeof(handle));
        return handle != 0 ? e.StrValCopy(handle) : "";
    } catch (const std::runtime_error&) {
        return "";
    }
}
} // namespace

void VmExecutor::AppendSuppressedReport(std::ostringstream& out,
                                        int32_t excIdx) {
    int32_t supList = excIdx > 0
        && static_cast<size_t>(excIdx) < m_structHeap.size()
        ? m_structHeap[static_cast<size_t>(excIdx)][7] : 0;
    int32_t handle = supList > 0
        ? m_structHeap[static_cast<size_t>(supList)][1] : 0;
    std::unordered_set<int32_t> emitted;
    std::string section;
    if (handle > 0 && static_cast<size_t>(handle) <= m_listStore.size()) {
        for (int32_t item : m_listStore[static_cast<size_t>(handle) - 1]
                                .elements) {
            if (item <= 0 || !emitted.insert(item).second)
                continue;
            if (CauseChainContains(m_structHeap, excIdx, item))
                continue;
            section += "\n  - " + ExcClass(*this, item) + ": "
                + ExcMessage(*this, item);
        }
    }
    if (!section.empty())
        out << "\nSuppressed:" << section;
}
//Multi-line report: "<Class>: <message>", group children as
//"  - <Class>: <message>", then a Suppressed section carrying only
//entries not reachable through the cause chain.
std::string VmExecutor::FormatExceptionReport(int32_t excIdx) {
    std::ostringstream out;
    out << ExcClass(*this, excIdx) << ": " << ExcMessage(*this, excIdx);
    const bool group = m_exceptionGroupClassIdx >= 0
        && excIdx > 0
        && static_cast<size_t>(excIdx) < m_structHeap.size()
        && m_structHeap[static_cast<size_t>(excIdx)][0]
               == m_exceptionGroupClassIdx;
    if (group) {
        int32_t innerList = m_structHeap[static_cast<size_t>(excIdx)][11];
        int32_t handle = innerList > 0
            ? m_structHeap[static_cast<size_t>(innerList)][1] : 0;
        if (handle > 0 && static_cast<size_t>(handle) <= m_listStore.size())
            for (int32_t child : m_listStore[static_cast<size_t>(handle) - 1]
                                     .elements)
                out << "\n  - " << ExcClass(*this, child) << ": "
                    << ExcMessage(*this, child);
    }
    AppendSuppressedReport(out, excIdx);
    //Cause chain (the v0.13.23 report shape).
    int32_t cause = excIdx > 0
        && static_cast<size_t>(excIdx) < m_structHeap.size()
        ? m_structHeap[static_cast<size_t>(excIdx)][5] : 0;
    uint32_t hops = 0;
    while (cause > 0 && hops++ < kMaxCauseChainWalk) {
        out << "\nCaused by: " << ExcClass(*this, cause) << ": "
            << ExcMessage(*this, cause);
        cause = static_cast<size_t>(cause) < m_structHeap.size()
            ? m_structHeap[static_cast<size_t>(cause)][5] : 0;
    }
    //v0.17.5: async causal chain (cell9 List<string>).
    int32_t asyncList = excIdx > 0
        && static_cast<size_t>(excIdx) < m_structHeap.size()
        ? m_structHeap[static_cast<size_t>(excIdx)][9] : 0;
    int32_t asyncHandle = asyncList > 0
        ? m_structHeap[static_cast<size_t>(asyncList)][1] : 0;
    if (asyncHandle > 0
        && static_cast<size_t>(asyncHandle) <= m_listStore.size()) {
        std::string lines;
        for (int32_t item : m_listStore[static_cast<size_t>(asyncHandle) - 1]
                                .elements)
            if (item > 0)
                lines += "\n  via " + StrValCopy(item);
        if (!lines.empty())
            out << "\nAsync cause:" << lines;
    }
    return out.str();
}

} // namespace nlang
