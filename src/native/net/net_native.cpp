/*---
    net_native.cpp — the nlang_net module entry (net library design §6):
    the internal primitives the net.n script surface calls (underscore
    names are module-private by convention; the public face is script).
    The socket natives register on the blocking channel — the r1 model releases the
    GIL around blocking natives, so the slot table and the last-error
    text are guarded by NetExecState::m_mutex (plan ruling R9) and the
    lock is scoped to the state accesses only (a slow getaddrinfo in
    bind must not serialize other carriers' calls). The two pure byte
    converters (_toBytes/_fromBytes) never wait, so they register on
    the regular channel. Failures return the
    R10 error codes; -4 paths record the platform text for
    _lastErrorText. Exception mapping lives in the script (_throwNet).
---*/
#include "net_icmp.h"
#include "net_jobs.h"
#include "net_platform.h"
#include "net_state.h"
#include "net_tcp.h"
#include "net_udp.h"

#include <nlang/vm/NativeHost.h>

#include <mutex>
#include <string>
#include <vector>

using nlang::native::ArgArray;
using nlang::native::ArgInt;
using nlang::native::ArgString;
using nlang::native::NewArray;
using nlang::native::Raise;
using nlang::native::ReturnInt;
using nlang::native::ReturnLong;
using nlang::native::ReturnString;

using nlang::kNetErrArg;
using nlang::kNetErrClosed;
using nlang::kNetErrPlatform;
using nlang::kNetKindTcpListener;
using nlang::NetBind;
using nlang::NetClose;
using nlang::NetEndpoint;
using nlang::NetExecState;
using nlang::NetIsNumericAddress;
using nlang::NetErrAddrInUseCode;
using nlang::NetErrHostNotFoundCode;
using nlang::NetLastErrorInfo;
using nlang::NetLastErrorText;
using nlang::NetSetErrorLocked;
using nlang::NetListen;
using nlang::NetLocalAddress;
using nlang::NetLocalPort;
using nlang::NetOpenTcpStream;
using nlang::NetPlatformInit;
using nlang::NetResolve;
using nlang::NetState;
using nlang::NetTcpAccept;
using nlang::NetTcpConnectTry;
using nlang::NetTcpIsClosed;
using nlang::NetTcpPeerAddress;
using nlang::NetTcpPeerPort;
using nlang::NetTcpRead;
using nlang::NetTcpResolveEndpoint;
using nlang::NetTcpResolveRelease;
using nlang::NetTcpResolveStart;
using nlang::NetTcpResolveWait;
using nlang::NetTcpSetKeepAlive;
using nlang::NetTcpSetNoDelay;
using nlang::NetTcpSetRecvBufferSize;
using nlang::NetTcpSetSendBufferSize;
using nlang::NetTcpShutdownWrite;
using nlang::NetTcpWrite;

namespace {

//TcpListener accept-queue depth (the backlog every listener API hides
//behind a constant). Sized for burst accepts: one listener must absorb
//thousands of simultaneous connects while the acceptor drains at its
//own pace (Node listens with 511, Go with the system maximum; Windows
//clamps the effective depth to its own cap). 64 overflowed the 10k
//benchmark (tools/net_bench/net_bench_10k.n): dropped SYNs pushed
//clients past their connect timeout.
constexpr int kNetListenBacklog = 512;

//The listen backlog: _tcpBind's optional third argument (M-5 — a
//connect storm overflows the 512 default, the 10k benchmark's own
//retry loop is the evidence); missing or non-positive falls back to
//the default.
int ListenBacklog(const uint8_t* a, int argc) {
    if (argc > 2) {
        const int asked = ArgInt(a, 2);
        if (asked > 0)
            return asked;
    }
    return kNetListenBacklog;
}

//Records the failure text for _lastErrorText under the calling
//context's id (R10: the -4 code carries its message through the
//state, not through raiseException; M10 keys it per context). Takes
//the state mutex — call only while it is NOT already held.
void SetNetError(NativeHost* h, const std::string& text, int code = 0) {
    NetExecState* st = NetState(h);
    std::lock_guard<std::mutex> g(st->m_mutex);
    st->m_lastErrorText[h->currentContextId(h)] = text;
    st->m_lastErrorCode[h->currentContextId(h)] = code;
}

// nowMs: the host's monotonic millisecond clock — the same clock
// domain as the park deadlines (R12: the script converts relative
// timeouts to absolute deadlines with it). Pure clock read, but on
// the blocking channel like every other net native (no channel mix).
void NowMs(NativeHost* h, uint8_t* ret, const uint8_t*, int) {
    ReturnLong(ret, h->nowMs(h));
}

// lastErrorText: the text recorded by the most recent -4 failure of
// THIS context (M10: keyed by context id and erased on read — the
// script's _throwNet consumes its text exactly once, a co-context's
// failure never surfaces here, and a read entry never lingers to be
// mistaken for a fresh failure). Empty text when this context has no
// failure pending.
void LastErrorText(NativeHost* h, uint8_t* ret, const uint8_t*, int) {
    NetExecState* st = NetState(h);
    const int self = h->currentContextId(h);
    std::lock_guard<std::mutex> g(st->m_mutex);
    auto it = st->m_lastErrorText.find(self);
    if (it == st->m_lastErrorText.end()) {
        ReturnString(h, ret, std::string());
        return;
    }
    const std::string text = it->second;
    st->m_lastErrorText.erase(it);   //consumed on read (M10)
    ReturnString(h, ret, text);
}

// lastErrorCode: the OS error number behind _lastErrorText's text
//(I-5): same per-context keying and erase-on-read. 0 when this
//context has no failure pending or the failure carried no OS code.
void LastErrorCode(NativeHost* h, uint8_t* ret, const uint8_t*, int) {
    NetExecState* st = NetState(h);
    const int self = h->currentContextId(h);
    std::lock_guard<std::mutex> g(st->m_mutex);
    const auto it = st->m_lastErrorCode.find(self);
    if (it == st->m_lastErrorCode.end()) {
        ReturnInt(ret, 0);
        return;
    }
    const int code = it->second;
    st->m_lastErrorCode.erase(it);   //consumed on read (M10)
    ReturnInt(ret, code);
}

// Named error codes: the OS error number for the two failure
// modes programs branch on by name — a bind collision (AddrInUse) and
// an unresolvable host (HostNotFound). The script layer exposes these
// as the static constants SocketException.AddrInUse and
// SocketException.HostNotFound; the natives resolve them to the
// current OS's value so the named constants stay platform-correct
// without a platform probe in the script layer. Pure constant reads:
// no state, no channel (a const initializer may run before any net
// operation, so they must not touch the per-context error store).
void ErrAddrInUse(NativeHost* h, uint8_t* ret, const uint8_t*, int) {
    ReturnInt(ret, NetErrAddrInUseCode());
}

void ErrHostNotFound(NativeHost* h, uint8_t* ret, const uint8_t*, int) {
    ReturnInt(ret, NetErrHostNotFoundCode());
}

// toBytes/fromBytes: the module-internal UTF-8 converters (r1 note 5:
// builtin packages never import each other, so net.n's convenience face
// carries its own copy; the public face stays io.toBytes/fromBytes).
// Same narrow-cell convention as the io natives (task 5 semantics):
// byte cells are int32 carrying the value in the low byte.
void NetToBytes(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    const std::string text = ArgString(h, a, 0);
    const int32_t len = static_cast<int32_t>(text.size());
    const int32_t handle = NewArray(h, NEK_Byte, len);
    NativeArrayView view;
    h->getArrayView(h, handle, &view);
    int32_t* cells = static_cast<int32_t*>(view.data);
    for (int32_t i = 0; i < len; ++i)
        cells[i] = static_cast<unsigned char>(
            text[static_cast<size_t>(i)]);
    ReturnInt(ret, handle);
}

void NetFromBytes(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    NativeArrayView view;
    ArgArray(h, a, 0, &view);
    if (view.rank != 1
        || (view.elemKind != NEK_Byte && view.elemKind != NEK_UByte)) {
        Raise(h, NEXC_IOException,
            "net._fromBytes: expected a rank-1 byte array");
        return;
    }
    const int32_t* cells = static_cast<const int32_t*>(view.data);
    const int64_t o = view.offset;
    const int64_t step = view.strides[0];
    std::string content;
    content.reserve(static_cast<size_t>(view.elemCount));
    for (int64_t i = 0; i < view.elemCount; ++i)
        content.push_back(static_cast<char>(static_cast<unsigned char>(
            cells[o + i * step])));
    ReturnString(h, ret, content);
}

// tcpBind: open, bind, listen on a numeric endpoint (host names are
// rejected with kNetErrArg — the script layer resolves them on the
// pool first, external review Important 2); the address family comes
// from the text (host "::" opens a dual-stack listener: NetBind
// clears IPV6_V6ONLY for it); port 0 is system-assigned and read back
// through _tcpLocalPort. Migrated from the VM intrinsic (task 6): the
// Raise became the R10 code + last-error text; the script creates the
// TcpListener object around the returned slot handle.
void TcpBind(NativeHost* h, uint8_t* ret, const uint8_t* a, int argc) {
    NetExecState* st = NetState(h);
    const std::string host = ArgString(h, a, 0);
    const int port = ArgInt(a, 1);
    if (!NetIsNumericAddress(host)) { ReturnInt(ret, kNetErrArg); return; }
    //Idempotent through a once flag (ruling R4); every net native
    //needs the socket subsystem up (Winsock on Windows).
    NetPlatformInit();
    std::vector<NetEndpoint> endpoints;
    if (!NetResolve(host, port, endpoints) || endpoints.empty()) {
        std::string text;
        int code = 0;
        NetLastErrorInfo(text, code);
        SetNetError(h, text, code);   //the script's _throwNet composes
        ReturnInt(ret, kNetErrPlatform);   //"net: <context> failed: "
        return;
    }
    const NetEndpoint& ep = endpoints.front();
    const int fd = NetOpenTcpStream(ep.family);
    if (fd < 0 || NetBind(fd, ep.address, port) != 0
        || NetListen(fd, ListenBacklog(a, argc)) != 0) {
        //Read the OS error before the cleanup close: a successful
        //closesocket resets it to 0 (I-5 — the pre-fix text on this
        //path was FormatMessage(0), "operation completed").
        std::string text;
        int code = 0;
        NetLastErrorInfo(text, code);
        if (fd >= 0)
            NetClose(fd);
        SetNetError(h, text, code);   //the script composes the context
        ReturnInt(ret, kNetErrPlatform);
        return;
    }
    int32_t handle = 0;
    {
        std::lock_guard<std::mutex> g(st->m_mutex);
        handle = st->m_slots.Create(fd, kNetKindTcpListener);
    }
    ReturnInt(ret, handle);
}

// tcpLocalAddress: the bound address text; the empty string (string
// has no null value — 0.13.4) on a closed slot or a getsockname
// failure, which the script maps through _throwNet. Address text is
// never empty, so "" is an unambiguous failure sentinel.
void TcpLocalAddress(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    NetExecState* st = NetState(h);
    std::lock_guard<std::mutex> g(st->m_mutex);
    auto* slot = st->m_slots.Lookup(ArgInt(a, 0));
    if (!slot) {
        st->m_lastErrorText[h->currentContextId(h)] = "socket closed";
        ReturnString(h, ret, std::string());
        return;
    }
    const std::string text = NetLocalAddress(slot->fd);
    if (text.empty()) {
        { std::string errText; int errCode = 0;
          NetLastErrorInfo(errText, errCode);
          NetSetErrorLocked(st, h, errText, errCode); }
        ReturnString(h, ret, std::string());
        return;
    }
    ReturnString(h, ret, text);
}

// tcpLocalPort: the system-assigned port (port-0 bind); negative R10
// code on failure.
void TcpLocalPort(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    NetExecState* st = NetState(h);
    std::lock_guard<std::mutex> g(st->m_mutex);
    auto* slot = st->m_slots.Lookup(ArgInt(a, 0));
    if (!slot) {
        ReturnInt(ret, kNetErrClosed);
        return;
    }
    const int port = NetLocalPort(slot->fd);
    if (port < 0) {
        { std::string errText; int errCode = 0;
          NetLastErrorInfo(errText, errCode);
          NetSetErrorLocked(st, h, errText, errCode); }
        ReturnInt(ret, kNetErrPlatform);
        return;
    }
    ReturnInt(ret, port);
}

// tcpClose: idempotent. MarkClosed runs under the mutex (deferred
// while waiters remain, ruling R5); wakeIoWaiters runs after the
// unlock — the close-side wake of the lost-wakeup window closure
// (plan task 7 discipline, applied to the skeleton's close as well).
void TcpClose(NativeHost* h, uint8_t* ret, const uint8_t* a, int) {
    NetExecState* st = NetState(h);
    const int32_t handle = ArgInt(a, 0);
    int fd = -1;
    {
        std::lock_guard<std::mutex> g(st->m_mutex);
        fd = st->m_slots.FdOf(handle);
        st->m_slots.MarkClosed(handle);
    }
    if (fd >= 0)
        h->wakeIoWaiters(h, fd);
    ReturnInt(ret, 0);
}

}  //namespace

// Module entry point. Every net native registers on the blocking
// channel: the r1 contract releases the GIL around the call, which is
// what makes the slot-table mutex (R9) both necessary and sufficient.
NLANG_DEFINE_NATIVE_INIT {
    regBlocking(registry, "net", "_nowMs", &NowMs);
    regBlocking(registry, "net", "_lastErrorText", &LastErrorText);
    regBlocking(registry, "net", "_lastErrorCode", &LastErrorCode);
    regBlocking(registry, "net.tcp", "_tcpBind", &TcpBind);
    regBlocking(registry, "net.tcp", "_tcpLocalAddress", &TcpLocalAddress);
    regBlocking(registry, "net.tcp", "_tcpLocalPort", &TcpLocalPort);
    regBlocking(registry, "net.tcp", "_tcpClose", &TcpClose);
    regBlocking(registry, "net.tcp", "_tcpAccept", &NetTcpAccept);
    regBlocking(registry, "net", "_tcpResolveStart", &NetTcpResolveStart);
    regBlocking(registry, "net", "_tcpResolveWait", &NetTcpResolveWait);
    regBlocking(registry, "net", "_tcpResolveEndpoint", &NetTcpResolveEndpoint);
    regBlocking(registry, "net", "_tcpResolveRelease", &NetTcpResolveRelease);
    regBlocking(registry, "net.tcp", "_tcpConnectTry", &NetTcpConnectTry);
    regBlocking(registry, "net.tcp", "_tcpRead", &NetTcpRead);
    regBlocking(registry, "net.tcp", "_tcpWrite", &NetTcpWrite);
    regBlocking(registry, "net.tcp", "_tcpShutdownWrite", &NetTcpShutdownWrite);
    regBlocking(registry, "net.tcp", "_tcpIsClosed", &NetTcpIsClosed);
    regBlocking(registry, "net.tcp", "_tcpPeerAddress", &NetTcpPeerAddress);
    regBlocking(registry, "net.tcp", "_tcpPeerPort", &NetTcpPeerPort);
    regBlocking(registry, "net.tcp", "_tcpSetNoDelay", &NetTcpSetNoDelay);
    regBlocking(registry, "net.tcp", "_tcpSetKeepAlive", &NetTcpSetKeepAlive);
    regBlocking(registry, "net.tcp", "_tcpSetSendBufferSize", &NetTcpSetSendBufferSize);
    regBlocking(registry, "net.tcp", "_tcpSetRecvBufferSize", &NetTcpSetRecvBufferSize);
    reg(registry, "net", "_toBytes", &NetToBytes);
    reg(registry, "net", "_fromBytes", &NetFromBytes);
    reg(registry, "net", "_errAddrInUse", &ErrAddrInUse);
    reg(registry, "net", "_errHostNotFound", &ErrHostNotFound);
    //The 20 datagram natives live in net_udp.cpp (registration hook:
    //net_udp.h) — kept out of this TCP-centric entry TU. The 6 ICMP
    //natives likewise live in net_icmp.cpp (hook: net_icmp.h).
    nlang::NetRegisterUdpNatives(registry, reg, regBlocking);
    nlang::NetRegisterIcmpNatives(registry, reg, regBlocking);
    return NLANG_HOST_ABI_VERSION;
}
