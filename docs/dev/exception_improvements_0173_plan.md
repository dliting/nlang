# v0.17.3 结构化任务域——实施计划

状态：实施计划，2026-12-30，基线`bb14a5e1`。设计经四轮独立评审，见[概要设计](exception_improvements_0173_design.md)§6。待计划评审后编码。

## 1 M1 调度器域核心

文件：

- `VmScheduler.h`：`ContextState::ParkedDomain`；`ExecutionContext`新增`parentId=-1`、`std::vector<int> children`、`domainOutcome`(枚举)、`domainExcHeapIdx`、`std::vector<DomainFailure>{childId,excIdx}`。
- `VmSchedulerJoin.cpp`（或新`VmSchedulerDomain.cpp`，注意500行）：`RegisterChild(parent,child)`、`DetachChild(childId)`、`NotifyChildTerminal(childId)`、`BeginDomainDrain(id,outcome,excIdx)`、`FinishDrainedDomain(ctx)`、`CompleteTerminal(ctx,state,excIdx,notifyParent)`。
- `VmScheduler.cpp`：`MarkFinished/Failed/Cancelled`改走`CompleteTerminal`（直接终端、通知父域一次）；main停机关口改为“无未观察台账且无存活children”。
- `VmSchedulerDomain.cpp`新增并加入CMake；函数按50行预算拆分（`BeginDomainDrain`/`FinishDrainedDomain`各不超过50行）。\n- `VmExecutorGCRoots.cpp`：`ctxRoots` 4→5（domainExcHeapIdx）并遍历父`domainFailures`（经调度器访问器），白盒GC测试放test_vm。

步骤：

1. 写白盒单测（test_vm）：注册/detach/通知/台账采用/内联完成/双重通知探针；无活子+台账→Failed；有活子→park→最后一个终结→内联迁移+唤醒joiner。
2. 实现；跑 test_vm/threads。

## 2 M2 执行器接线

文件/步骤：

1. `IntrinsicsThread.cpp::IntrinsicSpawn`：登记parent/children（同GIL）。
2. `VmExecutor.cpp::RunContextWindow`：根返回后调用`BeginDomainDrain(Finished)`；已终结才`DeliverJoinResults`/`WakeJoiners`；main `ParkedDomain`继续循环（CarrierLoop break改按终态）。
3. `VmExecutorFailure.cpp`：`FailContextContained`新增main分支——(a)失败：有存活/台账→取消子任务、进入Failed收口、返回false；无→原rethrow；(b)取消：main的Cancelled分支同理进入Cancelled收口，不得提前rethrow。`FailContextFatal`无收口致命迁移。
4. `VmCarrierPool.cpp::RunPrimaryCarrier`：JoinAndCollect后按main终态抛`NLangThrow`（Failed）/取消对象（Cancelled）。
5. `IntrinsicsThread.cpp::RequestCancelTarget`：`ParkedDomain`→SetCancelPending+升级outcome+`CancelDomainChildren`（快照递归）。根返回前已取消的上下文在`BeginDomainDrain`由执行器先调用`CancelDomainChildren`（调度器不回调执行器）。
6. 祖先join：`IntrinsicJoin`/`IntrinsicFutureGet`/`CollectSelectAnyTargets`拒绝自身或祖先（沿parentId）。
7. `thread.detach`：Intrinsics.h新id、BindingTable、`thread.n`声明、编译器签名（Thread参数，返回bool）、`IntrinsicThreadDetach`；目标是`ParkedDomain`或已终结时返回false（拒绝脱离正在收口的子树，避免孤儿）。\n8. 谓词审计：`isDone`、`ParkForJoinAny`、`SetCancelPending`、`ArmResumeRethrow`、`RequestCancel`逐一加`ParkedDomain`分支/文档，清单进PR说明。

步骤：先写失败e2e（§3基本/失败/取消/detach/祖先），再实现，逐项转绿。

## 3 M3 回归、文档、门禁

- 产出`docs/dev/v0173_e2e_audit.md`：枚举全部spawn不join的e2e文件、子任务终止条件、预期（等待后结束/需detach/需更新期望）；更新`thread_fail_unjoined`为101且报告只报父；确认`stdlib_http_pool`等等待可结束。
- 手册§10.1/§10.5.1、thread.md；VERSION/CHANGELOG/SYNC_BASELINE；roadmap状态。
- T1：全Debug单测+e2e、ASan（域/GC/取消，含全量ASan e2e取消矩阵）、IDE树子集；T2留0.17.11。逐版源码tag不是发布门禁，T0/T1即可打。
- 推送`dev`与`v0.17.3` annotated tag（source only）。

## 4 测试矩阵

| 面 | 用例 |
| --- | --- |
| 收口 | main等待子；函数内spawn返回句柄不收口；嵌套域 |
| 失败 | 未观察→父Failed(101)；观察后正常；两失败取最小id；采用后只报父；GC采用窗口 |
| 取消 | 取消ParkedDomain→子树Cancelled、父Cancelled(130)；ParkedMutex/Channel/IO子任务；根返回前已取消；停泊期间取消升级outcome |
| 失败父 | 根抛→子取消、父原异常；子后失败不覆盖 |
| detach | 脱离即走；ParkedDomain时唤醒；逾期false；脱离失败独立报告；脱离ParkedDomain子树 |
| join | join ParkedDomain等到收口；祖先join/selectAny宿主级错误 |
| 回归 | 0.17.1/0.17.2矩阵；全量e2e行为变化清单 |

## 5 风险

- main语义变更：先改测试期望并全量e2e验证。
- 收口/取消/失败/通知竞态：全部在调度器临界区，单次通知助手。
- 台账GC根与观测位。
- 不可中断BlockedNative拖长收口。
