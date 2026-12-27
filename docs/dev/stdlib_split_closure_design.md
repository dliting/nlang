# 标准库拆分候选的测量结案概要设计

状态：已裁定，随 v0.16.27 落账。目标版本：v0.16.27。日期：2026-12-27。

关联材料：
- `docs/roadmap.md` 第 228 行候选条目原文（拆分之前先用 `tools/stdlib_module_graph.py` 测量模块之间的引用关系）。
- `tools/stdlib_module_graph.py`：roadmap 指定的测量工具，第二节数字全部出自它 2026-12-27 的实测。
- `docs/dev/stdlib_module_split_design.md`：v0.13.18 大文件多模块拆分的既往事实（模块即文件、环硬拒、无 re-export、谁移出谁改 import）。
- `tools/source_size_guard/allowlist.json`：stdlib 仅有的两枚 pin。
- 用户 2026-12-27 两条裁定：包的架构拆分参考其他主流现代语言；http 已经拆过就不必再拆，roadmap 可能没有跟上已交付的现实。

## 一、任务

roadmap 第 228 行列了三个继续拆分的候选：`stdlib/regex.n`、`stdlib/web.n` 的包级核心、http 核心接口化之后的传输层。该条目自带一条义务：拆分之前先测量。本设计执行那条义务，并按用户裁定用主流语言做架构对照，然后逐候选落账。

## 二、测量结果

`tools/stdlib_module_graph.py` 对候选文件的实测（2026-12-27）：

| 文件 | 行数 | 超五百线 | SCC 测量 |
|---|---|---|---|
| `stdlib/regex.n` | 319 | 否 | 单一 SCC `{Match, Regex}` |
| `stdlib/web.n` | 455 | 否 | SCC `{RequestContext, Middleware}`；`FuncMiddleware`、`DispatchLink`、`Route` 各自独立 |
| `stdlib/http.n` | 410 | 否 | `HttpException`、`HttpHeaders`、`HttpRequest`、`HttpResponse`、`HttpDate` 五个类全独立 |
| `stdlib/http/conn.n` | 559 | 是（pin 560） | `HttpConn` 与 `HttpConnPolicy` 同文件（v0.13.18 拆分叶） |
| `stdlib/http/server.n` | 368 | 否 | `HttpServer` 独立 |
| `stdlib/web/router.n` | 461 | 否 | `Router` 独立 |

全库扫描：stdlib 没有未钉的超 500 行文件。仅有的两枚 pin（`http/conn.n` 560、`regex/parser.n` 502）都是 v0.13.18 拆分叶子的设计上限，不是新债。

## 三、主流语言对照

按用户裁定对照三个主流实现：

- Python 的 `http` 包：根模块只放状态码与少量常量，实质内容按角色分子模块（`client`、`server`、`cookies`）。
- Go 的 `net/http`：单一扁平包，文件按角色分，所有名字都在包级。
- Express：中间件链与路由表都在核心包里，角色件在外围。

对照结论：nlang 两个包在 v0.13.14/18 拆分后的形状与主流一致。web 的根留的是「中间件链 + 请求上下文 + 路由行」这一框架内核，角色子模块（router、session、form、static、sse、app）已经在外。http 的根留的是消息类型这一 Go 式内核，角色子模块（server、client、wire、conn）已经在外。剩余的独立类是内核的组成部分，不是拆残的尾巴。

## 四、裁定

1. **regex.n 否证结案**。`Match` 与 `Regex` 互引成单一 SCC，类级拆分在机制上不可行（环硬拒）。319 行低于 500 线上限，也没有尺寸压力。候选留档关闭。
2. **web.n 不再拆**。内核 SCC 不可分；根 455 行低于上限，拆分换不来尺寸收益。三个独立类里，`Route` 是被 e2e 语料 15 处以上直接引用、并被诊断文案钉住的公共句柄（`web.Route.use:`），移动它只会换拼写与文案；`FuncMiddleware` 与 `DispatchLink` 是框架内部适配器，注释明言不面向用户。把内核成员再拆出去会把框架最中心的契约散到更多文件里，主流对照里也没有这样做的先例。候选留档关闭。
3. **http 机械拆分已交付，本版不再动**（用户 2026-12-27 裁定）。v0.13.14 落地点分多模块包能力，v0.13.18 完成七个大文件的拆分，http 在其中。传输层条目维持原样：它的前置条件「核心接口化」尚未交付，属于未来版本的工作，本版既不做接口化也不做传输层。
4. **roadmap 第 228 行据此改写**：三个候选全部结案，条目记录测量结果与本文出处。

## 五、交付物

1. 本设计文档。
2. roadmap 第 228 行改写。
3. stdlib 代码零改动：测量与对照都不支持拆分，不为拆而拆。
