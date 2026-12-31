# v0.17.3 结构化main的行为变更审计

基线：`bb14a5e1`。方法：扫描`tests/e2e/*.n`中调用`thread.spawn`、但文件中没有`join/get/detach/cancel`的用例，逐条确认main收口后的结果；全量e2e（2731条）已通过。

## 必须更新期望

| 用例 | 旧行为 | 新行为 |
| --- | --- | --- |
| `thread_fail_unjoined` | main返回0，运行结束单独报告未观察失败 | 子失败被域采用，main Failed → 101；`main-done`仍输出；stderr为`Runtime error: Exception: task exploded` |
| `exception_caused_by_join` | main返回0，运行结束报告原因链 | 同上 → 101；stderr为`Runtime error: Exception: task wrap`（原因链保留在异常对象中，宿主首行只打印顶层消息） |
| `selectany_selfref` | stderr文案`a future cannot be awaited by its own context` | 拒绝范围扩到祖先，文案`selectAny cannot await itself or an ancestor` |

## 等待后自然结束（无需修改）

`stdlib_http_pool`、`stdlib_http_client`、`stdlib_http_conc`、`stdlib_http_cancel`、`stdlib_http_drain_close`、`stdlib_http_reject503`、`stdlib_http_stream`、`stdlib_http_timeout`、`stdlib_net_window`、`stdlib_web_middleware_styles`、`stdlib_web_session_conc`、`stdlib_web_sse_frames`：main在返回前关闭listener/连接或等待响应，子任务随之终结；结构化收口只是把“已发生的等待”显式化，退出码不变。

`future_selectany_import`、`thread_failure_observed`：子任务在main返回前已终结；`failure()`已观察，收口不改变结局。

## 新增用例

`conc_domain_wait`（main等待子任务）、`conc_domain_fail`（采用失败→101）、`conc_domain_detach`（脱离后立即退出）、`conc_domain_cancel`（取消收口中的父域→子树取消）。

## 结论

除上表三条期望外，全部spawn不join的既有用例在结构化收口下仍以原退出码结束；没有出现挂死。不可中断的`BlockedNative`会拖长收口（`shutdown_signal_passthrough`已改为等待`after-native`），这是设计明示的边界。
