# 异常机制与结构化并发路线（0.17.x）

状态：路线图（line spec），2026-12-29。用户采纳“先A后B”，版本从0.17.1起。详细设计在各版设计文档，详细实施在各版计划；本文件只列方向、版本与完成定义。

## 原则

- 合理性优先，不以现状为设计依据。
- 不向下兼容；为合理设计可以改语言面、VM、NCU与宿主ABI。
- 不吸收现代语言中不合理的特性；只吸收经独立论证的部分。
- 先A（结构化并发与协作取消），再B（错误信息模型、静态摘要与Result）；C（代数效应/可恢复异常）只研究、不排期。
- 每版独立可交付；完成即推送`dev`与annotated tag（source only），构建物不推送。

## 范围

- A：取消独立于普通异常；结构化任务域；协作取消；失败聚合；异步因果回溯。
- B：稳定错误码/类别/上下文与错误目录；推断每函数“可能抛出”摘要；`Option`/`Result`与后续`?`/`try`传播。
- 其他：嵌入/FFI的C错误ABI；收口项（sealed/穷尽catch、`panic`/`fatal`、`AutoCloseable`/`using`）逐项裁决。

## 非目标

- 不引入Java checked exceptions或Swift typed throws。
- 不把取消做成普通`Exception`；不以`go`式分离spawn为默认；不做`async`/`await`着色。
- 不把`Result`做成唯一错误通道或VM原语；不做C++异常跨ABI。
- 不把代数效应/可恢复异常排进近版本。

## 版本

| 版本 | 主题 | 依赖 |
| --- | --- | --- |
| 0.17.1 | 取消根与协作取消基础：取消独立于`Exception`；`thread.cancel`/`Future.cancel`；运行/join/get/timer/selectAny/BlockedNative检查；defer/finally；同步原语与IO停泊不含 | 0.16.26 |
| 0.17.2 | 停泊取消：mutex/semaphore/channel的已提交交接与IO的parkForIo重试协议 | 0.17.1 |
| 0.17.3 | 结构化任务域：默认结构化spawn、子任务寿命、域退出join/取消、显式detach、根域收口 | 0.17.2 |
| 0.17.4 | 多失败聚合与清理抑制：`ExceptionGroup`、任务域多失败、defer/finally/filter的suppressed | 0.17.3 |
| 0.17.5 | 异步因果回溯：等待/join/域退出链进入异常回溯与调试器 | 0.17.3 |
| 0.17.6 | 并入master线：验证v0.16.31至v0.16.35、npkg、张量设备线与门禁自动化；不新增异常功能 | 0.17.5 |
| 0.17.7 | 错误码、类别、上下文与目录：运行时与验证诊断统一，链式匹配 | 0.17.6 |
| 0.17.8 | 推断抛出摘要：每函数may-throw进入index/IDE/文档，不做checked类型 | 0.17.7 |
| 0.17.9 | `Option`/`Result`标准库：类型与`tryGet`/`tryParse`/`tryCompile` | 0.17.8 |
| 0.17.10 | `?`/`try`传播表达式 | 0.17.9 |
| 0.17.11 | 嵌入/FFI C错误ABI：status/error句柄，native/host不依赖跨语言C++异常 | 0.17.10 |
| 0.17.12 | 收口与逐项裁决：sealed/穷尽catch、panic/fatal、using/AutoCloseable、T2全套 | 0.17.1–0.17.11 |

## 每版完成定义

1. 概要设计（独立评审无中高级问题）→实施计划→TDD实现。
2. 收尾跑受影响Debug测试与对应e2e；触及VM调度/GC/异常等内存风险族时加跑ASan；调试器面加跑IDE树。
3. 用户可见变更同步`VERSION`、双语`CHANGELOG`、中英手册与`SYNC_BASELINE`；NCU/宿主ABI随批记档；验证器的`exception_escape`/`runtime_assert`与推断摘要同步。
4. 完成后提交并刷新手册基线，再推送`dev`与该版annotated tag（`NLang <version> - <summary> (source only)`）；构建物不推送。
5. 0.17.11按发布级T2收口（ASan全套、IDE全量ctest、全量e2e、慢测试、文档五腿、Release构建与Release e2e），任一红整批作废重扫。逐版`v0.17.x` tag是源码快照、非发布门禁，每版T0/T1即可打。

## 不吸收摘要

Java checked exceptions与Swift typed throws（改为推断摘要）；把取消当作普通Exception/Error（宽catch会吞）；`go`式分离spawn为默认与`recover`控制流（结构化默认、显式detach）；`async`着色；只把`Result`当唯一错误通道；C++异常跨FFI；静默吞失败与`.NET AggregateException`式await。

## 研究项

C：代数效应/effect handlers统一异常/取消/异步/defer，以及可恢复异常（condition/restart）。只做研究，不排版本。

## 详细设计索引

各版设计、计划与验证记录在立项时建立，链接追加于此。当前已有：[v0.17.1取消根与协作取消基础](exception_improvements_0171_design.md)、[v0.13.23异常面冻结设计](exception_improvements_v01323_design.md)、[并发设计](concurrency_design.md)、[异常规范](../../user_manual/zh/specification/08-exceptions/index.md)。
| 0.17.12 | 收口与逐项裁决：sealed/穷尽catch、panic/fatal、using/AutoCloseable、T2全套 | 0.17.1–0.17.11 |

