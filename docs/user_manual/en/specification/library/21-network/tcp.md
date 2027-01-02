# 21.2 The Transmission Control Protocol (TCP) Classes

TCP (Transmission Control Protocol) is the connection-oriented,
ordered, reliable byte stream. `TcpListener` accepts incoming
connections; `TcpStream` is one established connection. The parking
and timeout convention, the one-operation-per-direction rule and
the closed-handle rule are §21.1: every blocking method parks the
calling context, raises
`TimeoutException` at its deadline, and raises `SocketException` on
a closed or failed socket.

## TcpListener

| Member | Shape | Semantics |
|---|---|---|
| `TcpListener.bind(host, port, backlog = 512)` | static → `TcpListener` | Binds and listens on `host:port`; `backlog` is the accept-queue depth handed to the operating system (raise it before a connect storm — a full queue refuses further connects; the kernel clamps the value, and Windows loopback holds only about 200 pending connections no matter how large the request, so a client seeing a refused connect under a storm retries). Raises `SocketException` when the address is in use or unavailable |
| `TcpListener.bind(port)` | static → `TcpListener` | Shorthand for `bind("0.0.0.0", port)` — all interfaces |
| `accept(timeoutMs = 0)` | → `TcpStream` | Waits for the next connection and returns it as its own `TcpStream`; parks until one arrives or the deadline passes |
| `localAddress()` | → `string` | The bound address |
| `localPort()` | → `int` | The bound port — the system-assigned port when `bind` used port `0` |
| `setRecvBufferSize(bytes)` | — | Requests the receive buffer size for connections accepted from this listener; set it before those connections are established to take effect |
| `close()` | — | Stops listening; idempotent. Connections already accepted are unaffected |

`accept`'s `TimeoutException` is a polling tool, not an error: a
server loop that also watches a shutdown flag catches it and loops
again — the shipped `examples/net_echo_server.n` does exactly this,
and closing the listener ends the loop through `SocketException`.

## TcpStream

| Member | Shape | Semantics |
|---|---|---|
| `TcpStream.connect(host, port, timeoutMs = 0)` | static → `TcpStream` | Resolves `host` and establishes a connection, trying every resolved address in turn; the resolution and the wait both park the caller (§21.1); raises `TimeoutException` when the deadline passes before any address answers, `SocketException` when resolution fails or every connection attempt is refused |
| `read(buf, timeoutMs = 0)` | → `int` | Fills up to `buf.length` bytes of a non-empty `buf` and returns the count; `0` means end of stream — the peer closed its write side; an empty `buf` raises `SocketException`, because `0` is reserved for that end-of-stream signal. Bytes arrive in order; one `read` may return fewer bytes than asked for. Bytes already sitting in the stream's receive window (below) are handed out first, before the socket is touched, so nothing arrives out of order |
| `write(data, count = -1, timeoutMs = 0)` | → `int` | Sends `count` bytes of `data` — all of it when `count` is `-1`; parks until the bytes are handed to the stack. `timeoutMs` bounds the whole write-all: if the peer stops reading and the deadline passes, raises `TimeoutException` with part of the payload already sent |
| `write(s, timeoutMs = 0)` | → `int` | Text shorthand: encodes `s` as Unicode Transformation Format (UTF-8) bytes and sends them, with the same timeout behavior as the byte overload |
| `readLine(timeoutMs = 0)` | → `string` | Reads up to and past the next `\n`, strips it (and a preceding `\r`), and returns the line; the partial line when the stream ends mid-line, and the empty string when it ends with nothing read — an empty line and end of input look the same here (`string` has no `null` value, §4.3), so `read` returning `0` is the end-of-input signal; a NUL byte inside the line is ordinary content — only the `\n` ends a line |
| `readExactly(count, timeoutMs = 0)` | → `byte[]` | Reads exactly `count` bytes into a fresh array; raises `SocketException` when the stream ends early — the right tool for a `Content-Length`-framed body. It takes bytes from the receive window (below) whenever the window holds any, and any bytes that arrive beyond `count` stay in the window for the next read rather than being lost |
| `peekFilled(minBytes = 1, timeoutMs = 0)` | → `byte[]` | Waits until the stream's receive window (below) holds `minBytes` bytes, until the window is full at `WINDOW_CAP`, or until the peer stops sending, then returns the window's contents as a view; parks until one of the three holds or the deadline passes. `minBytes` below `1` raises `SocketException`; a threshold above `WINDOW_CAP` is satisfied by a full window — assembling successive full windows is the caller's job. A wait that ends at its deadline raises `TimeoutException`; the one way a view comes back shorter than `minBytes` without a timeout is end of stream, so an empty view means the peer closed its write side and the window has drained. After `close()` raises `SocketException`, even while window bytes remain |
| `consume(count)` | — | Tells the stream the caller consumed the first `count` bytes of the last `peekFilled` view, so the next view starts after them. `count` outside `1…unconsumed` raises `SocketException` — no silent clamping. After `close()` raises `SocketException`, even while window bytes remain |
| `TcpStream.WINDOW_CAP` | `static const int` = `8192` | The bound of the stream's receive window (below) |
| `shutdownWrite()` | — | Half-close: sends the end-of-stream marker to the peer while the read side stays open (below); a later write raises `SocketException` |
| `close()` | — | Closes the connection; idempotent. A parked reader on the peer sees end of stream |
| `isClosed()` | → `bool` | Whether this handle has been closed |
| `isEof()` | → `bool` | Whether the end of this stream has been observed on the peer's side — a `read` returning `0` is the observation, and a `TimeoutException` never sets the flag, which is how a caller separates "the peer is done" from "nothing has arrived yet". Sticky: it stays true after `close()` and after later reads. Orthogonal to `isClosed()`, which reports only the local side; a peer close that no read has reached yet stays `false` until some read runs |
| `peerAddress()` / `peerPort()` | → `string` / `int` | The remote end |
| `localAddress()` / `localPort()` | → `string` / `int` | The local end |
| `setNoDelay(on)` | — | Disables Nagle batching, for latency-sensitive protocols |
| `setKeepAlive(on)` | — | Enables TCP keep-alive probes |
| `setSendBufferSize(bytes)` / `setRecvBufferSize(bytes)` | — | Requests the socket buffer sizes |

## The receive window

A protocol parser usually needs to look at the bytes a stream has
already delivered before it can decide how many more to wait for —
an HTTP request reader cannot know where the headers end until it
sees `\r\n\r\n`. `peekFilled` and `consume` are that pair. Each
`TcpStream` keeps one internal receive window, bounded by
`WINDOW_CAP`: `peekFilled` fills it, parking until the threshold is
met, the window is full, or the peer stops sending, and hands back a
view of what it holds; `consume(count)` then says "the first `count`
of those bytes are used — drop them," and the next view starts after
them.

The view aliases the window instead of copying it, and its length is
frozen the moment it is returned: the bytes stay readable after
later window operations, but an older view is no longer
authoritative — re-read `peekFilled` after each `consume` to see the
current state. Growing the window beyond the caller's threshold is
automatic and invisible; a line or body longer than `WINDOW_CAP` is
assembled by `readLine`/`readExactly` across refills, and a caller
using `peekFilled` assembles from successive full windows.

The window is invisible to `read`, `readLine`, and `readExactly`:
they take window bytes first and only then touch the socket, so
bytes never come back out of order and a half-parsed message leaves
its remainder buffered, not lost. After `close()` both `peekFilled`
and `consume` raise `SocketException` even while the window still
holds unread bytes: a closed connection has no future, and serving
stale buffered bytes would hide that.

## End of stream and half-close

`read` returning `0` is the ordered end of the byte stream: the
peer called `shutdownWrite` or `close`. Either side can close only
its write side with `shutdownWrite` — the classic request/response
shape, where the client signals "request complete" while still
reading the reply.

The three reading members — `read`, `readLine` and `readExactly` —
answer the three ways a wait can end, and `isEof()` and `isClosed()`
keep the answers apart:

- **The deadline passes.** Each raises `TimeoutException` and
  leaves both flags alone: "no bytes yet" is not "no more bytes
  ever". Bytes already sitting in the receive window stay in the
  window for the next read.
- **The peer ends the stream.** Each records the observation, so
  `isEof()` answers `true` from then on. `read` answers `0`, and
  later reads answer `0` too; `readLine` returns the partial line
  exactly as it arrived — a trailing `\r` with no `\n` behind it
  stays ordinary content — or the empty string when the line was
  never started, where `isEof()` is what separates that empty
  string from an empty line off a live peer; `readExactly` raises
  `SocketException` naming how much of the count arrived
  (`net: connection closed after 3 of 9 bytes`).
- **The connection is closed locally.** `close()` voids the window
  residue, so all three raise `SocketException`
  (`net: socket closed`) even while buffered bytes remain;
  `isClosed()` turns `true`, while an end of stream no read has
  observed stays `false` — closing your own side says nothing
  about what the peer sent.

The echo round trip in one process — bind, connect, accept, one
line each way, half-close, self-exit:

```nlang
import io;
import thread;
import net;
import net.tcp;

class Echo {
    public TcpStream conn;
    public void run() {
        string line = conn.readLine(5000);
        conn.write("echo:" + line + "\n");
        conn.close();
    }
}

int main() {
    TcpListener srv = TcpListener.bind("127.0.0.1", 0);
    Echo e = Echo();
    TcpStream cli = TcpStream.connect("127.0.0.1", srv.localPort(), 5000);
    e.conn = srv.accept(5000);
    Thread t = thread.spawn(e.run);

    cli.write("morning\n");
    cli.shutdownWrite();              //half-close: done writing
    string reply = cli.readLine(5000);
    io.printLine("server says: " + reply + "\n");
    cli.close();
    thread.join(t);
    srv.close();
    return 0;
}
```

The same shape at server scale — an accept loop spawning one
virtual thread per connection, a thousand of them at once — is the
shipped `examples/net_echo_server.n` and `examples/net_conc_bench.n`;
`examples/net_http_mini.n` layers line framing and
`Content-Length` bodies on top.
