# stdlib public surface audit (0.13.18 recomputation)

Effective access of every top-level declaration in the stdlib
sources, recorded for the cross-module access-control rollout and
recomputed mechanically for the seven package splits of 0.13.18
(json, net, regex, web, web/form, http, tensor). Effective access
follows the language rule: a declaration with no access prefix
defaults to public. The package-level tier introduced with this
release (spec D-2) is spelled `protected` on a top-level
declaration: same-package sibling modules reach it through an
admitting import, callers outside the package do not; no stdlib
top-level declaration spells `private`. One section per module.

Prelude files (`lang.n`, `containers.n`) are compile-time-inline
and excluded from the standard library's packages; they are audited
here for completeness but their members are not importable package
surface.

## concurrent.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | Mutex | public |
| class | Semaphore | public |
| class | ReentrantMutex | public |
| class | AtomicInt | public |
| const class | ChannelClosedException | public |
| class | Channel | public |
| class | WaitGroup | public |

Verdict: all 7 top-level declarations public; nothing to
hide.

## containers.n (prelude)

| Kind | Name | Effective access |
|------|------|------------------|
| class | List | public |
| class | Dict | public |
| class | Set | public |

Verdict: all 3 top-level declarations public; nothing to
hide.

## fs.n

| Kind | Name | Effective access |
|------|------|------------------|
| native function | exists | public |
| native function | isFile | public |
| native function | isDirectory | public |
| native function | size | public |
| native function | listFiles | public |
| native function | makeDirs | public |
| native function | remove | public |
| native function | join | public |
| native function | readBytes | public |
| native function | readFloats | public |
| native function | writeBytes | public |
| native function | modifiedTimeMs | public |

Verdict: all 12 top-level declarations public; nothing to
hide.

## gzip.n

| Kind | Name | Effective access |
|------|------|------------------|
| const class | GzipException | public |
| native function | _gzipCompress | public |
| native function | _gzipDecompress | public |
| function | compress | public |
| function | decompress | public |

Verdict: all 5 top-level declarations public; nothing to
hide.

## http.n

| Kind | Name | Effective access |
|------|------|------------------|
| const class | HttpException | public |
| class | HttpHeaders | public |
| interface | HttpBodySource | public |
| class | HttpRequest | public |
| class | HttpResponse | public |
| class | HttpDate | public |

Verdict: all 6 top-level declarations public; nothing to
hide.

## http/body.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | HttpBodyReader | public |

Verdict: all 1 top-level declarations public; nothing to
hide.

## http/client.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | HttpClient | public |
| const | DEFAULT_MAX_HEADER_BYTES | protected |
| function | readResponse | protected |
| function | defaultClient | public |
| function | get | public |
| function | post | public |
| function | put | public |
| function | del | public |
| function | request | public |

Verdict: 9 top-level declarations; 7 public, 2 protected
(package-internal, spec D-2): `DEFAULT_MAX_HEADER_BYTES`, `readResponse`.

## http/conn.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | HttpConnPolicy | protected |
| class | HttpConn | public |

Verdict: 2 top-level declarations; 1 public, 1 protected
(package-internal, spec D-2): `HttpConnPolicy`.

## http/conn_buffer.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | HttpConnBuffer | protected |

Verdict: 1 top-level declarations; 0 public, 1 protected
(package-internal, spec D-2): `HttpConnBuffer`.

## http/pool.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | HttpPool | public |

Verdict: all 1 top-level declarations public; nothing to
hide.

## http/server.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | HttpServer | public |

Verdict: all 1 top-level declarations public; nothing to
hide.

## http/wire.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | HttpParser | public |

Verdict: all 1 top-level declarations public; nothing to
hide.

## io.n

| Kind | Name | Effective access |
|------|------|------------------|
| native function | print | public |
| native function | write | public |
| native function | eprint | public |
| native function | hasInput | public |
| native function | readLine | public |
| native function | readToken | public |
| native function | readChar | public |
| function | readInt | public |
| function | readLong | public |
| function | readFloat | public |
| function | readDouble | public |
| function | readBool | public |
| native function | readFile | public |
| native function | writeFile | public |
| native function | appendFile | public |
| class | ByteStream | public |
| class | FileStream | public |
| native function | parkForIo | public |
| native function | toBytes | public |
| native function | fromBytes | public |
| function | base64Encode | public |
| function | base64Decode | public |
| function | base64UrlEncode | public |
| function | base64UrlDecode | public |

Verdict: all 24 top-level declarations public; nothing to
hide.

## json.n

| Kind | Name | Effective access |
|------|------|------------------|
| const class | JsonException | public |
| enum | JsonKind | public |
| class | JsonText | public |
| class | JsonValue | public |
| class | JsonNull | public |
| class | JsonBool | public |
| class | JsonNumber | public |
| class | JsonString | public |
| class | JsonArray | public |
| class | JsonObject | public |

Verdict: all 10 top-level declarations public; nothing to
hide.

## json/parse.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | JsonParser | public |
| function | parse | public |

Verdict: all 2 top-level declarations public; nothing to
hide.

## lang.n (prelude)

| Kind | Name | Effective access |
|------|------|------------------|
| const class | Exception | public |
| const class | NullPointerException | public |
| const class | DivByZeroException | public |
| const class | IndexOutOfBoundsException | public |
| const class | AssertionException | public |
| const class | IOException | public |
| const class | InvalidCastException | public |
| const class | InitializationException | public |
| class | Object | public |
| class | String | public |
| class | Array | public |

Verdict: all 11 top-level declarations public; nothing to
hide.

## math.n

| Kind | Name | Effective access |
|------|------|------------------|
| native function | sqrt | public |
| native function | sin | public |
| native function | cos | public |
| native function | tan | public |
| native function | asin | public |
| native function | acos | public |
| native function | atan | public |
| native function | atan2 | public |
| native function | pow | public |
| native function | exp | public |
| native function | log | public |
| native function | absi | public |
| native function | absf | public |
| native function | mini | public |
| native function | maxi | public |
| native function | minf | public |
| native function | maxf | public |
| native function | clampi | public |
| native function | clampf | public |
| native function | floor | public |
| native function | ceil | public |
| native function | round | public |
| native function | random | public |
| native function | srand | public |
| native function | randomi | public |
| native function | randomBytes | public |

Verdict: all 26 top-level declarations public; nothing to
hide.

## net.n

| Kind | Name | Effective access |
|------|------|------------------|
| const class | SocketException | public |
| const class | TimeoutException | public |
| native function | _nowMs | public |
| native function | _lastErrorText | public |
| native function | _lastErrorCode | public |
| native function | _toBytes | public |
| native function | _fromBytes | public |
| function | _throwNet | public |
| native function | _tcpResolveStart | public |
| native function | _tcpResolveWait | public |
| native function | _tcpResolveEndpoint | public |
| native function | _tcpResolveRelease | public |
| function | resolveList | public |
| native function | _ping | public |
| native function | _icmpBind | public |
| native function | _icmpSendTo | public |
| native function | _icmpRecvFrom | public |
| native function | _icmpLastRecvAddress | public |
| native function | _icmpClose | public |
| function | ping | public |
| class | IcmpSocket | public |

Verdict: all 21 top-level declarations public; nothing to
hide.

## net/tcp.n

| Kind | Name | Effective access |
|------|------|------------------|
| native function | _tcpBind | protected |
| native function | _tcpLocalAddress | protected |
| native function | _tcpLocalPort | protected |
| native function | _tcpClose | protected |
| native function | _tcpAccept | protected |
| native function | _tcpConnectTry | protected |
| native function | _tcpRead | protected |
| native function | _tcpWrite | protected |
| native function | _tcpShutdownWrite | protected |
| native function | _tcpIsClosed | protected |
| native function | _tcpPeerAddress | protected |
| native function | _tcpPeerPort | protected |
| native function | _tcpSetNoDelay | protected |
| native function | _tcpSetKeepAlive | protected |
| native function | _tcpSetSendBufferSize | protected |
| native function | _tcpSetRecvBufferSize | protected |
| class | TcpListener | public |
| class | TcpStream | public |

Verdict: 18 top-level declarations; 2 public, 16 protected
(package-internal, spec D-2): `_tcpBind`, `_tcpLocalAddress`, `_tcpLocalPort`, `_tcpClose`, `_tcpAccept`, `_tcpConnectTry`, `_tcpRead`, `_tcpWrite`, `_tcpShutdownWrite`, `_tcpIsClosed`, `_tcpPeerAddress`, `_tcpPeerPort`, `_tcpSetNoDelay`, `_tcpSetKeepAlive`, `_tcpSetSendBufferSize`, `_tcpSetRecvBufferSize`.

## net/udp.n

| Kind | Name | Effective access |
|------|------|------------------|
| native function | _udpBind | protected |
| native function | _udpSendTo | protected |
| native function | _udpConnect | protected |
| native function | _udpSend | protected |
| native function | _udpRecv | protected |
| native function | _udpRecvFrom | protected |
| native function | _udpLastRecvAddress | protected |
| native function | _udpLastRecvPort | protected |
| native function | _udpSetBroadcast | protected |
| native function | _udpJoinMulticast | protected |
| native function | _udpLeaveMulticast | protected |
| native function | _udpSetMulticastTtl | protected |
| native function | _udpSetTtl | protected |
| native function | _udpSetSendBufferSize | protected |
| native function | _udpSetRecvBufferSize | protected |
| native function | _udpLocalAddress | protected |
| native function | _udpLocalPort | protected |
| native function | _udpPeerAddress | protected |
| native function | _udpPeerPort | protected |
| native function | _udpClose | protected |
| class | UdpSocket | public |

Verdict: 21 top-level declarations; 1 public, 20 protected
(package-internal, spec D-2): `_udpBind`, `_udpSendTo`, `_udpConnect`, `_udpSend`, `_udpRecv`, `_udpRecvFrom`, `_udpLastRecvAddress`, `_udpLastRecvPort`, `_udpSetBroadcast`, `_udpJoinMulticast`, `_udpLeaveMulticast`, `_udpSetMulticastTtl`, `_udpSetTtl`, `_udpSetSendBufferSize`, `_udpSetRecvBufferSize`, `_udpLocalAddress`, `_udpLocalPort`, `_udpPeerAddress`, `_udpPeerPort`, `_udpClose`.

## regex.n

| Kind | Name | Effective access |
|------|------|------------------|
| const class | Regex | public |
| const class | Match | public |

Verdict: all 2 top-level declarations public; nothing to
hide.

## regex/charset.n

| Kind | Name | Effective access |
|------|------|------------------|
| function | parseClass | protected |
| function | classAtom | protected |
| function | posixClass | protected |
| function | posixRanges | protected |
| function | addPerlRanges | protected |
| function | addClsRange | protected |
| function | parseQuotedSpan | protected |
| function | isPerlClassLetter | protected |
| function | controlValue | protected |
| function | digitEscapeValue | protected |
| function | escapeOctal | protected |
| function | isOctal | protected |
| function | parseHexEscape | protected |
| function | hexDigit | protected |

Verdict: 14 top-level declarations; 0 public, 14 protected
(package-internal, spec D-2): `parseClass`, `classAtom`, `posixClass`, `posixRanges`, `addPerlRanges`, `addClsRange`, `parseQuotedSpan`, `isPerlClassLetter`, `controlValue`, `digitEscapeValue`, `escapeOctal`, `isOctal`, `parseHexEscape`, `hexDigit`.

## regex/compile.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | RECompile | protected |

Verdict: 1 top-level declarations; 0 public, 1 protected
(package-internal, spec D-2): `RECompile`.

## regex/error.n

| Kind | Name | Effective access |
|------|------|------------------|
| const class | RegexException | public |
| function | quoteMeta | public |

Verdict: all 2 top-level declarations public; nothing to
hide.

## regex/nodes.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | RENode | protected |
| class | REBuilder | protected |
| const class | REProg | protected |
| const | kMaxNestHeight | protected |
| const | kCpDot | protected |
| const | kCpStar | protected |
| const | kCpPlus | protected |
| const | kCpQuestion | protected |
| const | kCpLParen | protected |
| const | kCpRParen | protected |
| const | kCpPipe | protected |
| const | kCpColon | protected |
| const | kCpBraceOpen | protected |
| const | kCpBraceClose | protected |
| const | kCpComma | protected |
| const | kCpBracketOpen | protected |
| const | kCpBracketClose | protected |
| const | kCpCaret | protected |
| const | kCpMinus | protected |
| const | kCpDollar | protected |
| const | kCpEqual | protected |
| const | kCpLess | protected |
| const | kCpGreater | protected |
| const | kCpMin | protected |
| const | kCpExcl | protected |
| const | kCpUnitSep | protected |
| const | kCpShiftOut | protected |
| const | kCpSlash | protected |
| const | kCpAt | protected |
| const | kCpUnderscore | protected |
| const | kCpGrave | protected |
| const | kCpTilde | protected |
| const | kCpDel | protected |
| const | kCpSpace | protected |
| const | kCpUpperF | protected |
| const | kCpLowerF | protected |
| const | kCpMax | protected |
| const | kChD | protected |
| const | kChS | protected |
| const | kChW | protected |
| const | kChLowerD | protected |
| const | kChLowerS | protected |
| const | kChLowerW | protected |
| const | kChUpperA | protected |
| const | kChUpperB | protected |
| const | kChB | protected |
| const | kChZ | protected |
| const | kChA | protected |
| const | kChUpperP | protected |
| const | kChM | protected |
| const | kChLowerI | protected |
| const | kFlagFold | protected |
| const | kFlagLine | protected |
| const | kFlagDot | protected |
| const | kAllFlags | protected |
| const | kChF | protected |
| const | kChN | protected |
| const | kChX | protected |
| const | kChUpperQ | protected |
| const | kChUpperE | protected |
| const | kChR | protected |
| const | kChT | protected |
| const | kChV | protected |
| const | kCodeBell | protected |
| const | kCodeBackspace | protected |
| const | kCodeTab | protected |
| const | kCodeLF | protected |
| const | kCodeFF | protected |
| const | kCodeCR | protected |
| const | kCodeVT | protected |
| const | kCpZero | protected |
| const | kCpSeven | protected |
| const | kCpEight | protected |
| const | kCpNine | protected |
| const | kCpUpperA | protected |
| const | kCpUpperZ | protected |
| const | kCpLowerA | protected |
| const | kCpLowerZ | protected |
| const | kMaxRepeatCount | protected |
| const | kRepl | protected |
| const | kAsciiLim | protected |
| const | kContLo | protected |
| const | kContHi | protected |
| const | kContMask | protected |
| const | kLead2Lo | protected |
| const | kLead2Hi | protected |
| const | kLead3Lo | protected |
| const | kLead3Hi | protected |
| const | kLead4Lo | protected |
| const | kLead4Hi | protected |
| const | kMin2 | protected |
| const | kMin3 | protected |
| const | kSurrLo | protected |
| const | kSurrHi | protected |
| const | kMin4 | protected |
| const | kUniMax | protected |
| function | decodeUtf8 | protected |
| function | contAt | protected |
| function | cpWellFormed | protected |
| function | byteOfCp | protected |
| function | errAt | protected |
| function | isAlnumCp | protected |

Verdict: 102 top-level declarations; 0 public, 102 protected
(package-internal, spec D-2): `RENode`, `REBuilder`, `REProg`, `kMaxNestHeight`, `kCpDot`, `kCpStar`, `kCpPlus`, `kCpQuestion`, `kCpLParen`, `kCpRParen`, `kCpPipe`, `kCpColon`, `kCpBraceOpen`, `kCpBraceClose`, `kCpComma`, `kCpBracketOpen`, `kCpBracketClose`, `kCpCaret`, `kCpMinus`, `kCpDollar`, `kCpEqual`, `kCpLess`, `kCpGreater`, `kCpMin`, `kCpExcl`, `kCpUnitSep`, `kCpShiftOut`, `kCpSlash`, `kCpAt`, `kCpUnderscore`, `kCpGrave`, `kCpTilde`, `kCpDel`, `kCpSpace`, `kCpUpperF`, `kCpLowerF`, `kCpMax`, `kChD`, `kChS`, `kChW`, `kChLowerD`, `kChLowerS`, `kChLowerW`, `kChUpperA`, `kChUpperB`, `kChB`, `kChZ`, `kChA`, `kChUpperP`, `kChM`, `kChLowerI`, `kFlagFold`, `kFlagLine`, `kFlagDot`, `kAllFlags`, `kChF`, `kChN`, `kChX`, `kChUpperQ`, `kChUpperE`, `kChR`, `kChT`, `kChV`, `kCodeBell`, `kCodeBackspace`, `kCodeTab`, `kCodeLF`, `kCodeFF`, `kCodeCR`, `kCodeVT`, `kCpZero`, `kCpSeven`, `kCpEight`, `kCpNine`, `kCpUpperA`, `kCpUpperZ`, `kCpLowerA`, `kCpLowerZ`, `kMaxRepeatCount`, `kRepl`, `kAsciiLim`, `kContLo`, `kContHi`, `kContMask`, `kLead2Lo`, `kLead2Hi`, `kLead3Lo`, `kLead3Hi`, `kLead4Lo`, `kLead4Hi`, `kMin2`, `kMin3`, `kSurrLo`, `kSurrHi`, `kMin4`, `kUniMax`, `decodeUtf8`, `contAt`, `cpWellFormed`, `byteOfCp`, `errAt`, `isAlnumCp`.

## regex/parser.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | REParser | protected |

Verdict: 1 top-level declarations; 0 public, 1 protected
(package-internal, spec D-2): `REParser`.

## regex/vm.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | RESim | protected |

Verdict: 1 top-level declarations; 0 public, 1 protected
(package-internal, spec D-2): `RESim`.

## system.n

| Kind | Name | Effective access |
|------|------|------------------|
| native function | wallMs | public |
| native function | monoMs | public |
| const class | DateTimeException | public |
| const class | DateTime | public |

Verdict: all 4 top-level declarations public; nothing to
hide.

## tensor.n

| Kind | Name | Effective access |
|------|------|------------------|
| function | full | public |
| function | full | public |
| function | full | public |
| function | full | public |
| function | full | public |
| function | full | public |
| function | full | public |
| function | full | public |
| function | arange | public |
| function | arange | public |
| function | arange | public |
| function | arange | public |
| function | uniform | public |
| function | uniform | public |
| function | arange | public |
| function | relu | public |
| function | relu | public |
| function | crossEntropyLoss | public |
| function | crossEntropyLoss | public |
| function | sigmoid | public |
| function | sigmoid | public |
| function | softmax | public |
| function | softmax | public |
| function | softmax | public |
| function | softmax | public |

Verdict: all 25 top-level declarations public; nothing to
hide.

## tensor/kernel.n

| Kind | Name | Effective access |
|------|------|------------------|
| native function | fullI | public |
| native function | fullL | public |
| native function | fullF | public |
| native function | fullD | public |
| native function | fullDimsI | public |
| native function | fullDimsL | public |
| native function | fullDimsF | public |
| native function | fullDimsD | public |
| native function | arangeI | public |
| native function | arangeL | public |
| native function | arangeF | public |
| native function | arangeD | public |
| native function | strideViewI | public |
| native function | viewSumI | public |
| native function | exp | public |
| native function | exp | public |
| native function | log | public |
| native function | log | public |
| native function | add | public |
| native function | add | public |
| native function | add | public |
| native function | add | public |
| native function | sub | public |
| native function | sub | public |
| native function | sub | public |
| native function | sub | public |
| native function | mul | public |
| native function | mul | public |
| native function | mul | public |
| native function | mul | public |
| native function | div | public |
| native function | div | public |
| native function | div | public |
| native function | div | public |
| native function | addScalar | public |
| native function | addScalar | public |
| native function | addScalar | public |
| native function | addScalar | public |
| native function | subScalar | public |
| native function | subScalar | public |
| native function | subScalar | public |
| native function | subScalar | public |
| native function | mulScalar | public |
| native function | mulScalar | public |
| native function | mulScalar | public |
| native function | mulScalar | public |
| native function | divScalar | public |
| native function | divScalar | public |
| native function | divScalar | public |
| native function | divScalar | public |
| native function | rsubScalar | public |
| native function | rsubScalar | public |
| native function | rsubScalar | public |
| native function | rsubScalar | public |
| native function | rdivScalar | public |
| native function | rdivScalar | public |
| native function | rdivScalar | public |
| native function | rdivScalar | public |
| native function | neg | public |
| native function | neg | public |
| native function | neg | public |
| native function | neg | public |
| native function | maxAxis | public |
| native function | maxAxis | public |
| native function | minAxis | public |
| native function | minAxis | public |
| native function | reluGrad | public |
| native function | reluGrad | public |
| native function | tanh | public |
| native function | tanh | public |
| native function | gather | public |
| native function | gather | public |
| native function | gather | public |
| native function | gather | public |
| native function | argmax | public |
| native function | argmax | public |
| native function | argmax | public |
| native function | argmin | public |
| native function | argmin | public |
| native function | argmin | public |
| native function | eq | public |
| native function | eq | public |
| native function | eq | public |
| native function | eq | public |
| native function | oneHot | public |
| native function | uniformF | public |
| native function | uniformD | public |
| function | add | public |
| function | add | public |
| function | add | public |
| function | add | public |
| function | sub | public |
| function | sub | public |
| function | sub | public |
| function | sub | public |
| function | mul | public |
| function | mul | public |
| function | mul | public |
| function | mul | public |
| function | div | public |
| function | div | public |
| function | div | public |
| function | div | public |
| native function | max | public |
| native function | max | public |
| native function | max | public |
| native function | max | public |
| native function | min | public |
| native function | min | public |
| native function | min | public |
| native function | min | public |
| native function | sum | public |
| native function | sum | public |
| native function | sum | public |
| native function | sum | public |
| native function | sum | public |
| native function | sum | public |
| native function | sum | public |
| native function | sum | public |
| native function | max | public |
| native function | max | public |
| native function | max | public |
| native function | max | public |
| native function | min | public |
| native function | min | public |
| native function | min | public |
| native function | min | public |
| native function | mean | public |
| native function | mean | public |
| native function | mean | public |
| native function | mean | public |
| native function | mean | public |
| native function | mean | public |
| native function | mean | public |
| native function | mean | public |
| native function | dot | public |
| native function | dot | public |
| native function | dot | public |
| native function | dot | public |
| native function | transpose | public |
| native function | transpose | public |
| native function | transpose | public |
| native function | transpose | public |
| native function | transpose | public |
| native function | transpose | public |
| native function | transpose | public |
| native function | transpose | public |
| native function | flatten | public |
| native function | flatten | public |
| native function | flatten | public |
| native function | flatten | public |
| native function | slice | public |
| native function | slice | public |
| native function | slice | public |
| native function | slice | public |
| native function | broadcastTo | public |
| native function | broadcastTo | public |
| native function | broadcastTo | public |
| native function | broadcastTo | public |
| native function | reshape | public |
| native function | reshape | public |
| native function | reshape | public |
| native function | reshape | public |
| native function | concat | public |
| native function | concat | public |
| native function | concat | public |
| native function | concat | public |
| native function | matmul | public |
| native function | matmul | public |
| native function | matmul | public |
| native function | matmul | public |
| function | max | public |
| function | max | public |
| function | min | public |
| function | min | public |

Verdict: all 175 top-level declarations public; nothing to
hide.

## thread.n

| Kind | Name | Effective access |
|------|------|------------------|
| native function | spawn | public |
| native function | join | public |
| native function | isFailed | public |
| native function | failure | public |
| native function | yield | public |
| native function | id | public |
| native function | sleep | public |
| class | Thread | public |
| class | Future | public |
| class | Promise | public |

Verdict: all 10 top-level declarations public; nothing to
hide.

## url.n

| Kind | Name | Effective access |
|------|------|------------------|
| const class | UrlException | public |
| const class | Url | public |
| function | percentEncode | public |
| function | percentDecode | public |
| function | formEncode | public |
| function | formDecode | public |

Verdict: all 6 top-level declarations public; nothing to
hide.

## web.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | Middleware | public |
| class | FuncMiddleware | public |
| class | DispatchLink | public |
| class | RequestContext | public |
| class | Route | public |

Verdict: all 5 top-level declarations public; nothing to
hide.

## web/app.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | App | public |

Verdict: all 1 top-level declarations public; nothing to
hide.

## web/form.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | FormOptions | public |
| class | FormFile | public |
| class | FormData | public |

Verdict: all 3 top-level declarations public; nothing to
hide.

## web/form/body.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | Form | public |

Verdict: all 1 top-level declarations public; nothing to
hide.

## web/form/multipart.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | MultipartBody | public |

Verdict: all 1 top-level declarations public; nothing to
hide.

## web/media_type.n

| Kind | Name | Effective access |
|------|------|------------------|
| const | OCTET_TAB | protected |
| const | OCTET_SEMICOLON | protected |
| const | OCTET_EQUALS | protected |
| const | OCTET_SPACE | protected |
| const | OCTET_QUOTE | protected |
| function | readMediaType | protected |
| function | mediaTypeParam | protected |

Verdict: 7 top-level declarations; 0 public, 7 protected
(package-internal, spec D-2): `OCTET_TAB`, `OCTET_SEMICOLON`, `OCTET_EQUALS`, `OCTET_SPACE`, `OCTET_QUOTE`, `readMediaType`, `mediaTypeParam`.

## web/multipart_scan.n

| Kind | Name | Effective access |
|------|------|------------------|
| const | DEFAULT_MAX_PART_HEADER_BYTES | protected |
| function | matchDelimiter | protected |
| function | findDelimiter | protected |
| function | scanPartHeaders | protected |
| function | trimPrecedingBreak | protected |

Verdict: 5 top-level declarations; 0 public, 5 protected
(package-internal, spec D-2): `DEFAULT_MAX_PART_HEADER_BYTES`, `matchDelimiter`, `findDelimiter`, `scanPartHeaders`, `trimPrecedingBreak`.

## web/pattern.n

| Kind | Name | Effective access |
|------|------|------------------|
| function | shapeMatches | protected |
| function | splitPath | protected |
| function | joinFrom | protected |
| function | literalRun | protected |
| function | isLiteral | protected |
| function | isWildcardSegment | protected |
| function | covered | protected |
| function | parsePattern | protected |
| function | rejectPattern | protected |

Verdict: 9 top-level declarations; 0 public, 9 protected
(package-internal, spec D-2): `shapeMatches`, `splitPath`, `joinFrom`, `literalRun`, `isLiteral`, `isWildcardSegment`, `covered`, `parsePattern`, `rejectPattern`.

## web/router.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | Router | public |

Verdict: all 1 top-level declarations public; nothing to
hide.

## web/session.n

| Kind | Name | Effective access |
|------|------|------------------|
| function | hexEncode | protected |
| class | ValueBag | public |
| class | Session | public |
| class | SessionStore | public |
| class | MemorySessionStore | public |

Verdict: 5 top-level declarations; 4 public, 1 protected
(package-internal, spec D-2): `hexEncode`.

## web/sse.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | Sse | public |

Verdict: all 1 top-level declarations public; nothing to
hide.

## web/static.n

| Kind | Name | Effective access |
|------|------|------------------|
| class | StaticFiles | public |

Verdict: all 1 top-level declarations public; nothing to
hide.

## Package-internal names after the seven splits

181 protected top-level names in total (384 public): every one of them
was an implementation detail of one module that its sibling
modules must reach and outside callers must not. The 43 internal
names counted at design time (net 36, regex 6, web 1) plus the
new-leaf shared names point-fined per wave are all here; the
reverse arm — a same-package sibling resolves and calls each name
through the exact submodule import — is pinned by the per-wave
e2e corpora and the 0.13.18 access-tier tests, and the forward arm
(outside the package the qualified name is refused) by the
package-boundary corpora of the same waves.

| Module | Protected names |
|--------|-----------------|
| http/client.n | `DEFAULT_MAX_HEADER_BYTES`, `readResponse` |
| http/conn.n | `HttpConnPolicy` |
| http/conn_buffer.n | `HttpConnBuffer` |
| net/tcp.n | `_tcpBind`, `_tcpLocalAddress`, `_tcpLocalPort`, `_tcpClose`, `_tcpAccept`, `_tcpConnectTry`, `_tcpRead`, `_tcpWrite`, `_tcpShutdownWrite`, `_tcpIsClosed`, `_tcpPeerAddress`, `_tcpPeerPort`, `_tcpSetNoDelay`, `_tcpSetKeepAlive`, `_tcpSetSendBufferSize`, `_tcpSetRecvBufferSize` |
| net/udp.n | `_udpBind`, `_udpSendTo`, `_udpConnect`, `_udpSend`, `_udpRecv`, `_udpRecvFrom`, `_udpLastRecvAddress`, `_udpLastRecvPort`, `_udpSetBroadcast`, `_udpJoinMulticast`, `_udpLeaveMulticast`, `_udpSetMulticastTtl`, `_udpSetTtl`, `_udpSetSendBufferSize`, `_udpSetRecvBufferSize`, `_udpLocalAddress`, `_udpLocalPort`, `_udpPeerAddress`, `_udpPeerPort`, `_udpClose` |
| regex/charset.n | `parseClass`, `classAtom`, `posixClass`, `posixRanges`, `addPerlRanges`, `addClsRange`, `parseQuotedSpan`, `isPerlClassLetter`, `controlValue`, `digitEscapeValue`, `escapeOctal`, `isOctal`, `parseHexEscape`, `hexDigit` |
| regex/compile.n | `RECompile` |
| regex/nodes.n | `RENode`, `REBuilder`, `REProg`, `kMaxNestHeight`, `kCpDot`, `kCpStar`, `kCpPlus`, `kCpQuestion`, `kCpLParen`, `kCpRParen`, `kCpPipe`, `kCpColon`, `kCpBraceOpen`, `kCpBraceClose`, `kCpComma`, `kCpBracketOpen`, `kCpBracketClose`, `kCpCaret`, `kCpMinus`, `kCpDollar`, `kCpEqual`, `kCpLess`, `kCpGreater`, `kCpMin`, `kCpExcl`, `kCpUnitSep`, `kCpShiftOut`, `kCpSlash`, `kCpAt`, `kCpUnderscore`, `kCpGrave`, `kCpTilde`, `kCpDel`, `kCpSpace`, `kCpUpperF`, `kCpLowerF`, `kCpMax`, `kChD`, `kChS`, `kChW`, `kChLowerD`, `kChLowerS`, `kChLowerW`, `kChUpperA`, `kChUpperB`, `kChB`, `kChZ`, `kChA`, `kChUpperP`, `kChM`, `kChLowerI`, `kFlagFold`, `kFlagLine`, `kFlagDot`, `kAllFlags`, `kChF`, `kChN`, `kChX`, `kChUpperQ`, `kChUpperE`, `kChR`, `kChT`, `kChV`, `kCodeBell`, `kCodeBackspace`, `kCodeTab`, `kCodeLF`, `kCodeFF`, `kCodeCR`, `kCodeVT`, `kCpZero`, `kCpSeven`, `kCpEight`, `kCpNine`, `kCpUpperA`, `kCpUpperZ`, `kCpLowerA`, `kCpLowerZ`, `kMaxRepeatCount`, `kRepl`, `kAsciiLim`, `kContLo`, `kContHi`, `kContMask`, `kLead2Lo`, `kLead2Hi`, `kLead3Lo`, `kLead3Hi`, `kLead4Lo`, `kLead4Hi`, `kMin2`, `kMin3`, `kSurrLo`, `kSurrHi`, `kMin4`, `kUniMax`, `decodeUtf8`, `contAt`, `cpWellFormed`, `byteOfCp`, `errAt`, `isAlnumCp` |
| regex/parser.n | `REParser` |
| regex/vm.n | `RESim` |
| web/media_type.n | `OCTET_TAB`, `OCTET_SEMICOLON`, `OCTET_EQUALS`, `OCTET_SPACE`, `OCTET_QUOTE`, `readMediaType`, `mediaTypeParam` |
| web/multipart_scan.n | `DEFAULT_MAX_PART_HEADER_BYTES`, `matchDelimiter`, `findDelimiter`, `scanPartHeaders`, `trimPrecedingBreak` |
| web/pattern.n | `shapeMatches`, `splitPath`, `joinFrom`, `literalRun`, `isLiteral`, `isWildcardSegment`, `covered`, `parsePattern`, `rejectPattern` |
| web/session.n | `hexEncode` |

## tensor/index.n

| Kind | Name | Effective access |
|------|------|------------------|
| native function | gather1d | public |
| native function | gather1d | public |
| native function | gather1d | public |
| native function | gather1d | public |
| native function | where | public |
| native function | where | public |
| native function | where | public |
| native function | where | public |
| native function | whereYScalar | public |
| native function | whereYScalar | public |
| native function | whereYScalar | public |
| native function | whereYScalar | public |
| native function | whereXScalar | public |
| native function | whereXScalar | public |
| native function | whereXScalar | public |
| native function | whereXScalar | public |
| function | where | public |
| function | whereYScalar | public |
| function | where | public |
| function | whereYScalar | public |
| function | where | public |
| function | whereYScalar | public |
| function | where | public |
| function | whereYScalar | public |
| function | where | public |
| function | whereXScalar | public |
| function | where | public |
| function | whereXScalar | public |
| function | where | public |
| function | whereXScalar | public |
| function | where | public |
| function | whereXScalar | public |
| native function | where | public |
| native function | where | public |
| native function | where | public |
| native function | where | public |
| native function | sort | public |
| native function | sort | public |
| native function | sort | public |
| native function | sort | public |
| native function | argsort | public |
| native function | argsort | public |
| native function | argsort | public |
| native function | argsort | public |
| native function | takeAlongAxis | public |
| native function | takeAlongAxis | public |
| native function | takeAlongAxis | public |
| native function | takeAlongAxis | public |
| native function | unique | public |
| native function | unique | public |
| native function | unique | public |
| native function | unique | public |
| native function | uniqueCounts | public |
| native function | uniqueCounts | public |
| native function | uniqueCounts | public |
| native function | uniqueCounts | public |
| native function | scatter | public |
| native function | scatter | public |
| native function | scatter | public |
| native function | scatter | public |
| native function | scatterScalar | public |
| native function | scatterScalar | public |
| native function | scatterScalar | public |
| native function | scatterScalar | public |
| native function | scatterInto | public |
| native function | scatterInto | public |
| native function | scatterInto | public |
| native function | scatterInto | public |
| native function | scatterIntoS | public |
| native function | scatterIntoS | public |
| native function | scatterIntoS | public |
| native function | scatterIntoS | public |
| native function | scatterAdd | public |
| native function | scatterAdd | public |
| native function | scatterAdd | public |
| native function | scatterAdd | public |
| native function | scatterAddInto | public |
| native function | scatterAddInto | public |
| native function | scatterAddInto | public |
| native function | scatterAddInto | public |
| function | scatter | public |
| function | scatterScalar | public |
| function | scatter | public |
| function | scatterScalar | public |
| function | scatter | public |
| function | scatterScalar | public |
| function | scatter | public |
| function | scatterScalar | public |
| native function | assignInto | public |
| native function | assignInto | public |
| native function | assignInto | public |
| native function | assignInto | public |
| native function | assignIntoS | public |
| native function | assignIntoS | public |
| native function | assignIntoS | public |
| native function | assignIntoS | public |

Verdict: all 96 top-level declarations public; nothing to
hide.

## tensor/device.n

| Kind | Name | Effective access |
|------|------|------------------|
| native function | streamCreate | public |
| native function | streamCreate | public |
| native function | streamDestroy | public |
| native function | streamPush | public |
| native function | streamPop | public |
| native function | streamJoin | public |
| native function | toDevice | public |
| native function | toDevice | public |
| native function | toDevice | public |
| native function | toDevice | public |
| native function | toDevice | public |
| native function | toDevice | public |
| native function | toDevice | public |
| native function | toDevice | public |
| native function | toHost | public |
| native function | toHost | public |
| native function | toHost | public |
| native function | toHost | public |
| native function | backend | public |
| native function | deviceCount | public |

Verdict: all 20 top-level declarations public; nothing to
hide.
