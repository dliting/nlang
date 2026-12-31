# v0.17.4 多失败聚合与清理抑制——实施计划

状态：实施计划，2026-12-30，基线`8474027a`。设计经三轮评审。待计划评审后编码。

## 1 M1 布局、ExceptionGroup、宿主与报告

- `stdlib/lang.n`：`Throwable`加`suppressed: List<Throwable>`；`Cancelled.reason`顺延到cell9；新增`ExceptionGroup : Exception`（exceptions + native ctor）。
- `include/nlang/core/Intrinsics.h`：`INTR_ExceptionGroup_Ctor`（新编号）；更新编号注释。
- `src/compiler/builder/BindingTable.cpp`：`ExceptionGroup/3`。
- `src/vm/VmExecutorIntrinsics.cpp`：Throwable/Exception/子类/Cancelled ctor 写cell7空List；Cancelled reason→cell9；新增ExceptionGroup分支（cell1/3/5/7/9，拒绝null/空列表）。
- `src/vm/VmExecutorRaise.cpp`：BuildNlangException/BuildCancelled补cell7空List、reason→cell9；`FormatExceptionReport(heapIdx)`（组逐条、suppressed去重）。
- `src/vm/VmExecutor.cpp`：`m_exceptionGroupClassIdx`缓存。
- `include/nlang/embed/NLang.h`/`src/embed/InterpreterImpl.*`：`nlang::ExceptionGroup`（inner快照）；`ThrowTranslated`直接构造；reason字段索引4；README/公共API同步。
- `src/tools/nvm/main.cpp`：未捕获NLangThrow走`"Runtime error: " + FormatExceptionReport(heapIdx)`；首行仍以`Runtime error:`开头（保留既有stderr外壳）。
- 测试：布局/构造/backtrace/cause/宿主组捕获/e2e `exception_group_throw`；同批审计既有stderr（7个.run.stderr、exit-code/nlang工具/IDE用例、run-end sidecars），M1内完成，不推迟。

## 2 M2 清理抑制

- `src/vm/VmExecutorOpsUnwind.cpp::LinkReplacementJunction`：cause写入后，在Container锁内把older追加到newer.suppressed（去重）；identity/环守卫跳过；`FinishDrainedDomain`聚合也用同一append助手。
- `src/vm/VmExecutor.h`：`AppendExceptionField(excIdx,cellOffset,value)`等助手声明。
- 测试：defer/finally/when替换、连续替换列表、cause+suppressed报告去重、取消进suppressed、GC窗口；e2e `exception_suppressed_cleanup`。

## 3 M3 任务域聚合与报告

- `VmSchedulerDomain.cpp`：FinishDrainedDomain按设计D2分支；注入**域异常操作回调**（建组 + 给既有异常追加suppressed）；用`CollectUnobservedFailures`替换现有`AdoptDomainFailure`（一次收集全部，再按D2选择并统一标记观察）；父Failed/Cancelled/无对象规则。
- `VmScheduler.h`：`std::function`域异常操作成员（makeGroup/appendSuppressed）与setter；GC不受影响（子上下文根）。
- `VmExecutor.h/.cpp`：`BuildExceptionGroup(list)`与`AppendSuppressed(excIdx, childExc)`（Container锁，不抛/降级）。
- `VmExecutorFailure.cpp`：运行结束报告走FormatExceptionReport。
- e2e：`conc_domain_multi_fail`；更新受报告格式影响的stderr期望（审计）。
- 测试：1/2/3失败、观察过、父Failed/Cancelled、嵌套组、工厂降级、ASan。

## 4 文档/门禁

- 报告格式定稿：nvm首行`Runtime error: <Class>: <message>`；组子项`  - <Class>: <message>`；抑制段标题`Suppressed:`；组内不递归展开cause/suppressed。\n- 手册§8.2/§8.3/§10.5.2、embedding；VERSION/CHANGELOG/SYNC_BASELINE；roadmap。
- T1：全Debug单测+e2e、ASan（异常/GC/域）、IDE树；逐版源码tag非发布门禁，T0/T1即可打；T2（Release构建/Release e2e/慢测试/文档五腿）留0.17.11。
- 推送dev与`v0.17.4` annotated tag（source only）。

## 5 风险

- 布局变更先由布局测试钉住；所有硬编码偏移一次改齐。
- 报告去重与组嵌套。
- 调度器工厂锁序/不抛。
- e2e stderr审计。
