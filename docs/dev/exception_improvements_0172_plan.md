# v0.17.2 停泊取消：同步原语与IO——实施计划

状态：实施计划（详细设计），2026-12-30，基线`80cdc536`。设计经五轮独立评审，见[概要设计](exception_improvements_0172_design.md)§6。待计划评审后编码。

## 1 前置与约束

- 复用0.17.1的`cancelRequested`/`cancelReason`/`Cancled`/`SetCancelPending`骨架；不重做取消根。
- 先同步原语（M1），再IO（M2）；每步TDD，先写失败测试/探针。
- 已交接不回滚：kAcquired/kValue/kClosed只置请求+`suppressCancelOnce`，操作先返回。

## 2 M1 同步原语停泊取消

文件：

- `VmScheduler.h`：`ExecutionContext`新增`suppressCancelOnce`；`parkHandle`扩展同步用途；声明`SetCancelPending`/`RequestCancelState`。\n- `VmSchedulerJoin.cpp`：`RequestCancel`接受`ParkedMutex/Semaphore/ChanRecv/ChanSend`并实现`SetCancelPending`/`RequestCancelState`（仅对应Parked*且`framesParked`入队）。\n- `IntrinsicsThread.cpp`/`IntrinsicsFuture.cpp`：`thread.cancel`/`Future.cancel`入口先取`state`/`parkHandle`（GIL下），`SetCancelPending`后按需调用`CancelSyncWaiter`；`ParkedClassInit/Promise`仍false。
- `VmSchedulerSync.cpp`：`ParkForMutex/Semaphore/ChanRecv/ChanSend`接收`parkHandle`并在同一临界区登记；唤醒路径`WakeForMutex/Semaphore/ChanRecv/ChanSend`在已交接唤醒时置`suppressCancelOnce`；`kCancelled`项跳过。
- `IntrinsicsMutex.cpp`/`IntrinsicsSemaphore.cpp`/`IntrinsicsChannel.cpp`：取消判定入口`CancelSyncWaiter`（执行器成员）：kPending→`kCancelled`戳；kCommitted→删条目；kAcquired/kValue/kClosed/无条目→Handoff；Sync外`AbortPark`/交付；recheck扩展支持`kCancelled`；已交接唤醒置suppress；`parkHandle`清理。
- `VmExecutorOps.cpp`：`RunFramesInner`首次迭代局部标志门控入口交付（仍在`NLangThrow` try内）；`suppressCancelOnce`仅`NestDepth()==0`消费。
- `VmExecutorRaise.cpp`：`DeliverCancelledIfPending`增加suppress/首次/终态清理；suppress只在`NestDepth()==0`且`cancelMaskDepth==0`时消费（mask>0保留），不置`cancelDelivered`、不消耗请求。
- `VmExecutor.h`：`CancelSyncWaiter`与相关声明。

步骤：

1. 写失败e2e/单测：kCommitted mutex/semaphore/channel取消；kPending登记窗口取消；unlock/release/send/recv/close与取消两序；已交接唤醒后取消（lock/recv正常返回、下一安全点取消、无锁/许可泄漏）；close异常进入handler不被抢；无条目窗口。
2. 实现阶段判定/戳/唤醒/抑制；逐项转绿。
3. 回归0.17.1取消矩阵、并发e2e、ASan（多载体+GC）。

## 3 M2 IO停泊取消

文件：

- `NativeHost.h`：`NLANG_HOST_ABI_VERSION` 13→14；`parkForIo`契约补返回2。
- `VmScheduler.h`：`ioParkCancelled`/`ioResumePending`/`ioAbortedForCancel`字段与声明。\n- `VmSchedulerIo.cpp`：`ParkForIo`/`WakeForIo`置/清`ioResumePending`。\n- `VmSchedulerJoin.cpp`：`RequestCancel`的ParkedIo与Runnable+ioResumePending两窗口；仅framesParked入队。
- `VmExecutorNativeCallbacks.cpp`（NativeParkForIo）：取消先于armed；返回2并置aborted；清armed。
- `VmExecutorBlockingNative.cpp`：aborted→清标志+交付Cancelled；成功提交→清标志、返回结果；清ioResumePending。
- natives：`src/native/io/io_native.cpp`、`src/native/net/net_icmp.cpp`、`net_jobs.cpp`、`net_tcp.cpp`（`NetParkOutcome::kNetParkCancelled`，`NetParkTail`新增该分支：释放claim、不写错误码；`net_udp.cpp`经同一`NetClaimAndPark`/`NetParkTail`路径，纳入验证）。
- 模块注册/ABI检查与全部native重编。

步骤：

1. 写失败探针/e2e：io.parkForIo取消返回2无重试；已唤醒未重入（ioResumePending）取消；原生系统调用先成功（结果保留、下一安全点取消）；net accept/recv取消claim释放；close竞争；残留标志。
2. 实现ABI/标志/分支；逐项转绿。
3. ASan（IO/并发/GC）、多载体。

## 4 测试矩阵

| 面 | 用例 |
| --- | --- |
| Mutex | kCommitted取消；kPending戳；unlock两序；已交接后取消+defer释放；无条目窗口；tryLock不受影响 |
| Semaphore | 零许可取消；release两序；许可不丢 |
| Channel | recv/send取消；kValue后取消值不丢；kClosed异常先入handler；close两序；无第二上下文继承`resumeThrowExcIdx` |
| IO | parkForIo返回2；ioResumePending；系统调用先成功；claim释放（TCP与UDP）；close竞争；标志残留 |
| 生命周期 | isCancelled/isDone/isFailed；join/get同一对象；ASan；多载体 |
| 回归 | 0.17.1矩阵；并发/IO e2e；ClassInit/Promise仍false；二次入队/重复唤醒探针 |

## 5 门禁与提交

- M1收尾：T0+受影响ASan/IDE（VM内存风险族，M1结束跑T1的Debug/ASan/IDE子集）。
- M2收尾：T1（全Debug单测+e2e、ASan、IDE）；手册/CHANGELOG/VERSION/SYNC_BASELINE（`docs/user_manual/{zh,en}/specification/10-concurrency/index.md`§10.5.1、`library/18-concurrency-classes/thread.md`与`future.md`的cancel表）。
- 完成后提交、刷新基线，推送`dev`与`v0.17.2` annotated tag（source only）；T2留0.17.11。

## 6 风险

- 阶段/戳/抑制竞态：每原语用现有phase表，测试覆盖同窗竞争。
- IO双分派：取消只入队framesParked；阻塞原生窗口原地交付。
- ABI 14：四个调用点漏处理2→错误重试/claim泄漏。
- 已交接锁/许可由用户清理区释放，文档明示。
- 计划评审后再编码；若裁决变化，先回写概要设计。
