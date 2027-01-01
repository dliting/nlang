# v0.17.5 异步因果回溯——实施计划

状态：实施计划，2026-12-31，基线`e101ff1b`。设计经两轮评审。

## M1 布局与async字段

- `stdlib/lang.n`：Throwable加`asyncBacktrace: List<string>`；Cancelled.reason/ExceptionGroup.exceptions顺延cell11。
- `VmExecutorIntrinsics.cpp`/`VmExecutorRaise.cpp`/`VmExecutorAggregate.cpp`：所有ctor/Build写cell9空List、组cell11；`FormatExceptionReport`组列表读cell11。
- `InterpreterImpl.cpp`：reason索引5；ExceptionGroup直接构造并填inner/asyncTrace；Cancelled读取async；`NLang.h`加`asyncTrace()`。
- 测试：布局先钉（test_vm布局用例/新e2e），旧异常回归；空List→追加→GC。

## M2 站点与等待链

- `VmScheduler.h`：ExecutionContext加`spawnSite/awaitSite/drainSite`。
- `IntrinsicsThread.cpp`：spawn写spawnSite；join阻塞前写awaitSite；非阻塞快径就地追加。
- `IntrinsicsFuture.cpp`：get同；selectAny等待前写awaitSite。
- `VmExecutor.cpp`：ArmResumeRethrow追加`awaited by ...`；`AppendAsyncTrace`助手（Container锁、CreateNewString）。
- 测试：阻塞唤醒/非阻塞/get/多joiner/selectAny。

## M3 域、报告、调试器

- `VmExecutor.cpp`/`VmExecutorFailure.cpp`：BeginDomainDrain写drainSite；域回调`OnDomainAdopt(parentId,childId,excIdx,groupExcIdx)`（扩展SetDomainExceptionOps）；执行器追加子链与组条目。
- `VmExecutorAggregate.cpp`：FormatExceptionReport末尾`Async cause:`段（顺序组→Suppressed→Caused by→Async）。
- `IDebugHooks.h`/`VmExecutorDebug.cpp`：DebugStopInfo.exceptionHeapIdx；`IVmDebugView::ExceptionAsyncTrace`；`DebugSession`抛停输出追加。
- e2e：`exception_async_join`、`conc_domain_async_chain` + stderr sidecars；0.17.4 stderr回归。
- 文档/版本/CHANGELOG/SYNC_BASELINE/debugging；T1（Debug全量+e2e、ASan、IDE debugger）；tag/push source only。

## 风险

- 布局一次改齐；awaitSite在park前写；回调携带ID；报告顺序与e2e审计；调试器负载字段向后兼容（默认0）。
