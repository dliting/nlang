# v0.17.3 结构化任务域——概要设计

状态：概要设计（spec），2026-12-30，基线`bb14a5e1`。承接[0.17.2停泊取消](exception_improvements_0172_design.md)。第一轮独立评审后重写（C1–C4/I1–I8，见§6）。

## 1 范围与域的定义

- 默认结构化`spawn`：子任务属于创建它的**任务域**，域结束前必须收口。
- 显式`thread.detach(t)`脱离域；脱离后与既有分离任务一致。
- 根域收口：main结束前等待/取消其子任务，再按0.17.1/0.17.2路径报告/退出。
- 不含：多失败聚合（0.17.4，本版取确定性的第一个未观察失败）、函数/块级嵌套域（后续版本）、异步回溯（0.17.5）。
- **任务域＝执行上下文**（main或spawn上下文）。`thread.spawn`在创建时把新上下文登记到当前上下文；子任务自己的子任务属于子任务。函数返回不是域边界，任务结束才是；函数内spawn后把句柄交给调用方仍合法。

## 2 决策

### D1 登记、脱离与祖先约束

- `IntrinsicSpawn`：同一GIL临界区内设`child->parentId=self`、把`child`加入`self->children`；spawn返回前登记已可见。
- `thread.detach(Thread t) -> bool`：GIL下从父`children`删除、清`parentId`；父`ParkedDomain`且删除后空则按D3完成收口。已终结或已脱离返回false。本版不提供`Future.detach`：有返回值的任务用`join/get`收口，需要fire-and-forget时spawn `func<void>`。
- **禁止祖先join**：`thread.join`/`Future.get`对目标为自身或自己的祖先（沿`parentId`链上溯）报宿主级执行期错误。否则子任务join一个`ParkedDomain`祖先会永久停泊。`selectAny`同样拒绝祖先成员。

### D2 域收口：待定结局与最终迁移

上下文根返回（`resultCell`已写）、根异常或取消时，**无条件进入`BeginDomainDrain`**（由它决定内联完成还是停泊）：

1. 记录待定结局`domainOutcome`（Finished/Failed/Cancelled；Failed保留原异常对象，Cancelled保留`Cancelled`对象）以及失败父的原始`failExcHeapIdx`。
2. 状态 → `ParkedDomain`；**不入运行队列**（根帧已返回，入队会重跑根函数）。
3. 子任务终结由`NotifyChildTerminal`驱动；当**存活子任务为空且失败台账已无未观察项**时，在**同一调度器临界区内内联完成父的终端迁移**（见D3），不经过队列。

结局规则：

- `Finished`：不取消子任务，等待自然结束。若存在未观察失败子任务（含根返回前就已失败的）→ 父改为Failed，取**子任务id最小**者的异常对象（确定性；`domainFailures`见D4）。已观察失败不改变父结局。\n- 停泊期间收到取消请求：`domainOutcome`升级为Cancelled（若原为Finished）；原为Failed则保留Failed（失败优先于后到的取消）。
- `Failed`：进入停泊前先取消全部子任务（D5），等待全部终结，父保持**原失败对象**；子任务失败不覆盖。
- `Cancelled`：取消全部子任务，等待终结，保持Cancelled；不改变`cancelExcHeapIdx`。

### D3 调度状态、内联完成与主线循环

新增`ContextState::ParkedDomain`，并新增：

- `BeginDomainDrain(id, outcome, excIdx)`：先按D4采用台账——若存活`children`为空，则**不进入`ParkedDomain`**：有未观察失败且outcome为Finished→内联`FinishDrainedDomain`为Failed；否则内联完成原outcome，返回“已终结”。只有存活`children`非空才设状态/待定结局并返回“已停泊”。进入停泊前若`cancelRequested`先取消全部子任务。
- `NotifyChildTerminal(childId)`：从父`children`删除；失败子任务写入父`domainFailures`（**即使父尚未ParkedDomain**；台账保留到父终态）。若父`ParkedDomain`且存活`children`空且账无**未观察**项 → **内联**`FinishDrainedDomain(parent)`；Finished父若台账有未观察失败则先升级为Failed：
  - 按待定结局迁移终端（Finished/Failed/Cancelled）；
  - `DeliverJoinResults` + `WakeJoiners`（与`MarkFinished`/`MarkFailed`一致）；
  - 释放held/焦点门等待；
  - main：此时才置`m_stopRequested`并通知；派生上下文：向自己的父域递归`NotifyChildTerminal`。
- `MarkFinished`/`MarkFailed`/`MarkCancelled`不再对main无条件置停：仅当上下文**没有未观察失败台账且无存活children**时置停；有未观察台账的`Finished`必须先升级为Failed；域收口路径由`FinishDrainedDomain`置停。`MarkCancelled`也调用`NotifyChildTerminal`。\n- `FinishDrainedDomain`在迁移前保留`resultCell`与原始`failExcHeapIdx`，迁移后调用`DeliverJoinResults`/`WakeJoiners`（与0.17.1一致，保证`ArmResumeRethrow`读到原异常）。终端迁移与父通知由一个助手完成：`MarkFinished`/`MarkFailed`/`MarkCancelled`的直接终端路径与`FinishDrainedDomain`各调用一次，**不得双重通知父域**；`FinishDrainedDomain`用原始状态写入，不再调用`Mark*`。

`CarrierLoop`：main窗口返回后，若main状态是`ParkedDomain`则**继续循环**等待子任务；只有main已终结（Finished/Failed/Cancelled）才break。`RunContextWindow`在`MarkFinished`之后**仅当上下文已终结**才执行`DeliverJoinResults`/`WakeJoiners`；进入`ParkedDomain`时跳过，由`FinishDrainedDomain`负责。`FailContextContained`新增main分支：有存活子任务/失败台账→取消子任务、进入域收口并返回false（`CarrierLoop`继续）；无子任务→保持原rethrow。`FailContextFatal`走无收口的致命迁移（`MarkFailed`直接终结），不得留下半收口的`ParkedDomain`。`RunPrimaryCarrier`在`JoinAndCollect`之后检查main终态：Failed → 以`failExcHeapIdx`抛`NLangThrow`给宿主（101）；Cancelled → 抛取消对象（130）；Finished → 返回`resultCell`。

### D4 失败记录与传播

- 父在`ParkedDomain`期间维护`domainFailures`：每条`(childId, excHeapIdx)`；子任务Failed终结时追加。父停泊期间这些句柄是GC根（`ctxRoots` 4→5，新增`domainFailureRoots`的标记入口；实现可用一个根列表）。
- 最终迁移时，对`domainFailures`按childId升序找第一个**当前**`failObserved==false`的子任务；采用其异常对象（copy句柄，不移动子任务自己的根）。采用时把该子任务的`failObserved=true`，运行结束的未观察失败报告只报父（若父未被观察），不重复报子。
- 已观察失败（join/get/failure）不参与父结局。
- Cancelled终态不算失败。
- 多失败聚合、suppressed留0.17.4。

### D5 取消域

- `RequestCancelTarget`（执行器统一入口，0.17.2已存在）新增`ParkedDomain`分支：`SetCancelPending`后调用`CancelDomainChildren(id)`——GIL下对`children`取快照，逐个`RequestCancelTarget(child, "parent")`。子任务自身是`ParkedDomain`时递归。
- 调度器`RequestCancel`也接受`ParkedDomain`（置请求、不迁移状态）；执行器入口负责子任务快照，调度器不回调执行器。
- 父在根返回前已`cancelRequested`：`BeginDomainDrain`进入前先`CancelDomainChildren`。
- 不可取消的停泊：`ParkedClassInit`子任务会等到初始化结束（最终必然终结）；`ParkedPromise`上下文不是spawn子任务（Promise ctor创建，无父域），不进入`children`；`BlockedNative`在native返回后交付。因此收口最终可终止，但可能等待不可中断的阻塞原生。
- 子任务取消逃出为Cancelled终态 → 通知父，不传播失败。

### D6 结果、报告与状态审计

- `isDone`对`ParkedDomain`为false；`join`/`get`在收口完成后由`FinishDrainedDomain`的wake正常交付；`join`/`get`目标为`ParkedDomain`时继续停泊。
- `isFailed`仍只读`state==Failed`（探针语义不扩）；`ParkedDomain`期间为false。`isCancelled`在`ParkedDomain`期间读请求，取消后终态保持Cancelled。
- 未观察失败报告：采用后子任务`failObserved=true`，父若未被观察则由父报一次；detach子任务独立报告。
- 所有终端判定谓词（`RequestCancel`、`ParkForJoinAny`、`isDone`、`isFailed`、`SetCancelPending`、`ArmResumeRethrow`）逐一审计`ParkedDomain`。

### D7 GC

- `domainFailures`保存的异常句柄必须被GC根住（父停泊期间子任务可能已死）。`MarkSchedulerRoots`遍历父`domainFailures`，与`ctxRoots`并列；`ctxRoots`扩到5或单独遍历，评审钉实现位置。

## 3 测试

- 基本：main spawn后返回 → 等待子任务；子任务副作用先于退出；函数内spawn后返回句柄给调用方不触发收口。
- 失败：未观察失败 → 父Failed（main 101）；join观察后父正常；两失败取最小id；采用后只报父不重复；GC在采用窗口内回收验证。
- 取消：取消ParkedDomain父 → 子任务Cancelled、父Cancelled（main 130）；子任务ParkedMutex/Channel/IO同样被取消；根返回前父已取消。
- 失败父：根抛出 → 子任务取消、父原异常（101）；子任务后失败不覆盖。
- detach：脱离后main立刻退出；父ParkedDomain时detach唤醒；脱离失败独立报告；逾期detach返回false。
- join/selectAny：join一个ParkedDomain目标等到收口；祖先join/selectAny为宿主级错误。
- 生命周期：嵌套域（子再spawn）、isDone/isFailed/isCancelled、多载体、ASan。
- 回归审计（必须逐条更新）：`thread_fail_unjoined`（0→101，报告只报父；失败台账使其在子任务已终结后仍生效）、`stdlib_http_pool`（main关闭listener后服务任务自然结束）、其余spawn不join的e2e确认等待不挂死。

## 4 文档/门禁

- 手册§10.1/§10.5.1补默认结构化、域收口、detach、祖先join约束；`thread.md`增`detach`。
- VERSION 0.17.3、双语CHANGELOG、SYNC_BASELINE；T1（Debug全量+e2e+ASan+IDE）；T2留0.17.11。
- 完成后推送`dev`与`v0.17.3` annotated tag（source only）。

## 5 风险

- main收口是行为变更：逐条审计spawn不join的e2e，尤其`thread_fail_unjoined`与`stdlib_http_pool`。
- `ParkedDomain`内联完成与joiner唤醒、父域递归通知、main停机的多路径竞态：全部在同一调度器临界区完成。
- 失败采用与`failObserved`、GC根、重复报告。
- 取消子任务必须经执行器统一入口；调度器锁内不得取原语侧表。
- 不可中断的BlockedNative会拖长收口；文档明示。

## 6 评审记录

第二轮评审（2026-12-30）处置：\n\n- 失败台账跨根返回保留：子任务在任何时刻失败都写入父`domainFailures`，收口门为“存活children空且无未观察台账”；`thread_fail_unjoined`按台账→101。\n- `RunContextWindow`尾部只在已终结时Delivery/Wake；`FailContextContained`新增main收口分支，`FailContextFatal`走无收口致命路径。\n- 停泊期间取消把`domainOutcome`升级Cancelled；`MarkCancelled`调用`NotifyChildTerminal`。\n- `FinishDrainedDomain`先保留resultCell/failExcHeapIdx再迁移/唤醒。\n- `isFailed`不扩语义；detach子树文档化。\n\n第一轮评审（2026-12-30）处置：

- C1/C2：main不再在`MarkFinished`无条件置停；`CarrierLoop`在main为`ParkedDomain`时继续；收口完成由`FinishDrainedDomain`内联终结并置停，不入队、不重跑根。
- C3：main根异常也进入域收口（不再提前rethrow）；`RunPrimaryCarrier`在收口后按main终态向宿主抛101/130。
- C4：`FinishDrainedDomain`调用`DeliverJoinResults`/`WakeJoiners`，ParkedDomain目标的join/get可醒。
- I1/I2：改为`domainFailures`按childId最小选未观察失败；采用时把子任务`failObserved=true`，避免重复报告；终态时重读观测位。
- I3：禁止join/selectAny祖先（沿parentId）。
- I4：`CancelDomainChildren`放执行器`RequestCancelTarget`，调度器只置请求，无反向依赖。
- I5：明确ClassInit会最终终结、Promise不是spawn子任务、BlockedNative可能延迟收口。
- I6：列出必须更新的e2e（thread_fail_unjoined、http_pool等）。
- I7：补main收口后宿主报告/退出码/resultCell规则。
- I8：`domainFailures`句柄GC根，copy不move；采用后观测位。
- Minor：detach API定为`thread.detach(Thread)`；补状态谓词审计清单与相应测试。
