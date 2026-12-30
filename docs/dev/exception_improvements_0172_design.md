# v0.17.2 停泊取消：同步原语与IO——概要设计

状态：概要设计（spec），2026-12-30，基线`80cdc536`。承接[0.17.1取消根](exception_improvements_0171_design.md)未含的两块：同步原语停泊取消与IO停泊取消。第一轮独立评审后修订（C1–C3/I1–I3，见§6）。

## 1 范围

- 让`thread.cancel`/`Future.cancel`接受**已在**`ParkedMutex`/`ParkedSemaphore`/`ParkedChanRecv`/`ParkedChanSend`/`ParkedIo`的目标，并交付`Cancelled`。
- 保持既有“已提交交接不回滚”：取消只取消**等待**，不撤销已经发生的所有权/许可/值/关闭结果。
- IO：`parkForIo`新增“取消、勿重试”返回码，原生模块清理后返回，VM在返回后交付`Cancelled`。
- 不含：`ParkedClassInit`/`ParkedPromise`（0.17.3+）、任务域/聚合、取消掩码的代码生成（0.17.1的一次性交付已保证处理器不重复取消）。

## 2 决策

### D1 取消只取消等待

- **可取消的等待**：登记后尚未发生交接的等待者——`kPending`（登记→迁移窗口）与`kCommitted`（已提交停泊、正等待唤醒）。取消删除登记或打取消戳，目标在恢复入口抛`Cancelled`。
- **已交接（committed handoff）**：`kAcquired`（互斥所有权/信号量许可已移交）、`ChannelWaiter::kValue`/`kClosed`（值/关闭异常已交付）。取消**不回滚**，操作按原语义完成；取消延迟到该操作恢复后的下一个安全点。
- 已交接的互斥/许可必须让调用正常返回：脚本可能在`lock()`之后才注册`defer unlock`，在调用点抛`Cancelled`会让锁无人释放。**交接方**（unlock/release/send/recv/close）在唤醒已交接等待者时置`suppressCancelOnce`；恢复入口消费它一次、跳过取消，让内在函数返回，此后第一个安全点交付。取消在唤醒之后才到达时看到的是普通`Runnable`：只置请求，不改变状态，由同一`suppressCancelOnce`兜住。\n- 入口取消只在每次`RunFrames`调用开始时检查一次（处理器查找之前、`ConsumeResumeThrow`之前），用一个“首次进入”局部标志门控`RunFramesInner`的`for(;;)`循环：第一轮消费`suppressCancelOnce`并尝试交付；处理器进入后循环回顶**不再**交付。已交接的`ChannelClosedException`先进入处理器，处理体开始执行后由回边/下一次调用交付取消，不抢在`catch`体之前。`suppressCancelOnce`因此覆盖整个“恢复→交接结果→进入处理器”过程。交付点仍位于`NLangThrow`处理器查找的`try`内（`catch (Cancelled)`可达）；回边交付不受该“首次”标志门控。

### D2 各原语

| 原语 | 可取消等待（kPending/kCommitted） | 已交接（不取消等待） |
| --- | --- | --- |
| `Mutex.lock` | kPending：打`kCancelled`戳，载体recheck消费后`AbortPark`并抛`Cancelled`；kCommitted：删除等待项、唤醒、入口抛`Cancelled` | `kAcquired`：交接方唤醒时置`suppressCancelOnce`，`lock()`照常返回持有锁，下一个安全点取消；锁由`defer`/`finally`释放 |
| `Semaphore.acquire` | 同Mutex | 许可已移交：照常返回持有许可；下一个安全点取消；调用方清理区释放 |
| `Channel.recv` | kPending打戳/kCommitted删除，入口取消 | `kValue`/`kClosed`：交接方唤醒时置`suppressCancelOnce`，值/关闭异常照常返回或重抛；下一个安全点取消 |
| `Channel.send` | 同recv（发送者阶段） | 值已被取走/close收走：发送完成，下一个安全点取消 |

取消戳`kCancelled`只由取消方设置，由停泊载体的recheck消费：**在Sync段内**删除条目并识别`kCancelled`，**释放Sync之后**再`AbortPark`并直接`DeliverCancelledIfPending()`（此时请求已置好，抛`Cancelled`）；不得在Sync段内调用调度器/容器。解锁/release/交接方遇到`kCancelled`项必须跳过（绝不把所有权交给它），继续找下一等待者或释放。

### D3 唤醒与锁序

- 既有域序是**Sync域 → 调度器GIL**：调度器方法从不取Sync锁，执行器Sync段从不调用调度器。
- 新增执行器`CancelSyncWaiter(handle, targetId, kind)`：在Sync域内判定阶段——
  - kPending：置`kCancelled`，返回`InWindow`（不迁移调度器状态）；\n  - 条目不存在（交接方已删、尚未`WakeForX`的窗口）：返回`Handoff`——只置请求与`suppressCancelOnce`，不迁移状态，等待中的`WakeForX`完成入队；
  - kCommitted：删除条目，返回`Wake`；
  - kAcquired/kValue/kClosed：返回`Handoff`（请求在进入Sync前置好；`suppressCancelOnce`由交接方在唤醒时置，避免“取消晚于唤醒”漏网）。
  所有阶段都必须先置好粘性请求：取消入口在内在函数内**已持GIL**，路径是GIL→Sync；`SetCancelPending`只是字段写入，不是新的加锁点，也不存在Sync→GIL嵌套。否则recheck可能在“戳已置、请求未置”之间消费戳并裸返回。随后：
  - `Wake`：释放Sync后调用`RequestCancelState(id)`——只做状态翻转+入队（请求已置，不再检查幂等）；
  - `InWindow`/`Handoff`：释放Sync，不再迁移状态。
- `Wake`前条目已删除，后续unlock/close找不到它，**不会二次入队**。`RequestCancelState`只对仍处于对应Parked*的目标翻转，且仅当`framesParked`为true时入队（否则由停泊载体在落帧临界区补推）；已解除停泊/已终态退化为no-op。
- `SetCancelPending`：置`cancelRequested`/`cancelReason`，不迁移状态、不入队；调用时GIL已由内在函数持有，无需再取。
- 取消戳的消费在停泊载体的recheck内完成（同一载体线程），消费顺序固定为：删除条目→`AbortPark`→`DeliverCancelledIfPending()`（见D2）。

### D4 IO停泊

- `NLANG_HOST_ABI_VERSION` 13→14：`parkForIo`返回`2`表示“已取消，清理并返回，勿重试”。0=停泊，1=唤醒后重试，语义不变。
- 取消`ParkedIo`：删除`m_ioWaits`项（不撤销其他等待者的fd兴趣），状态Runnable，置`ioParkCancelled`、`ioResumePending`、清`ioParkArmed`、**置`suppressCancelOnce`**（恢复入口先跳过一次取消，让原生重入）；**仅当`framesParked`为true时入队**——阻塞原生停泊期间帧仍由载体持有，入队会让另一载体与仍在执行的native双重分派，此时由native返回后`RunBlockingNative`原地交付（该路径的交付点就是原地调用，入口的`suppressCancelOnce`保留或清掉均不影响正确性，实现选择清掉）。若取消到达时上下文已是`Runnable`但`ioResumePending`仍置位（`WakeForIo`已唤醒、原生尚未重入）——同样置`ioParkCancelled`与`suppressCancelOnce`，不迁移状态、不入队。`ioResumePending`在原生重入或`RunBlockingNative`返回时清除。fd兴趣按既有窄化/close回收，取消不新增内核调用，也不额外通知`m_ioCv`（≤10ms轮询切片）。
- `NativeParkForIo`重入顺序：**先查`ioParkCancelled`（清标志、清armed、置`ioAbortedForCancel`、返回2），再查`ioParkArmed`（返回1）**。原生在调用`parkForIo`之前会先做一次非阻塞系统调用：若它已成功，属于**已交接**——保留结果，取消留到下一个安全点；只有系统调用会阻塞、走到`parkForIo`时才返回2中止。
- 原生模块四个调用点全部处理2：`io.parkForIo`直接返回；`net_icmp`/`net_jobs`显式`==2`分支退出循环；`net_tcp`新增`NetParkOutcome::kNetParkCancelled`——释放方向claim、不写net错误码、直接返回。
- `RunBlockingNative`在native返回（无native异常）后：若`ioAbortedForCancel`置位——清标志、清`ioParkCancelled`，交付`Cancelled`；若native成功返回而`ioParkCancelled`仍在（系统调用抢在`parkForIo`前完成）——清标志，返回结果，取消留到下一个安全点。其余情况沿用0.17.1轮询。native异常优先。

### D5 优先级

- 可取消等待：取消优先，入口抛`Cancelled`。
- 已交接：交接结果先完成（普通返回/`ChannelClosedException`）；`suppressCancelOnce`只在恢复入口跳过一次取消，`resumeExcHeapIdx`/`rethrowOnResume`保持原样，由`ConsumeResumeThrow`正常消费（不清、不吞）。下一次安全点交付`Cancelled`，请求粘性保留。
- 若已交接任务在下一个安全点前结束，终态按其结果（Finished/Failed），`isCancelled`仍为true（请求存在）；与0.17.1“运行中取消后停在同步park”的边界一致。
- native自身异常先于取消（0.17.1既有）。多个取消请求合并；`Cancelled`只交付一次。

### D6 句柄与标志生命周期

- 同步停泊必须让调度器能定位侧表：执行器在**推入等待者条目的同一Sync临界区**内写`parkHandle`（绝不早于push，否则取消会看到“无条目”而漏迁移）；`ParkFor*`之后仍持有它直到离开停泊。取消路径凭`parkHandle`调用`CancelSyncWaiter`；唤醒/recheck提交/`AbortPark`后在Sync内清`parkHandle`。join/classinit复用同一字段时按`state`判定，绝不跨状态读取。
- `suppressCancelOnce`只在`NestDepth()==0`的`RunFrames`首次入口消费一次：无请求则清掉返回；有请求则清掉并跳过本次交付。嵌套窗口入口不消费（避免外层守卫被内层提前吃掉）；`cancelMaskDepth>0`时也保留到下一个`NestDepth()==0`入口；上下文终态时清掉，避免复用残留。它**不**设置`cancelDelivered`，不消耗请求；终态上下文不再进入入口。
- `cancelMaskDepth`仍无代码生成点（0.17.1起即为占位）；本版不改其语义，评审记录标为已知占位，待处理器清理版本实现。

### D7 结果与报告

沿用0.17.1：取消终态`isFailed=false`/`isDone=true`，`join`/`get`重抛同一对象，未观察不报告；main未捕获130；C++ `nlang::Cancelled`不变。`isCancelled`在请求存在时即为true，包括已交接但尚未交付的窗口。

## 3 测试

- 互斥：kCommitted正常停泊取消；登记窗口（kPending）取消——recheck消费戳、`AbortPark`、抛`Cancelled`且不误持有锁；unlock与取消竞争两序（先取消→unlock跳过kCancelled；先unlock→kAcquired照常持有、下一安全点取消、defer释放）；tryLock不受影响。
- 信号量：零许可kCommitted取消；release与取消竞争两序（许可不丢、不重复交付）。
- 通道：空通道recv kCommitted取消；满通道send取消；交接（kValue）后取消——值不丢、结果正确、下一安全点取消；close与取消竞争——kClosed时`ChannelClosedException`先抛出且不吞、下一安全点取消；close先于取消→正常关闭异常。
- IO：`io.parkForIo`取消返回2且无重试；已唤醒但原生未重入时取消（`ioResumePending`窗口）——原生仍重入并返回2，claim释放；原生系统调用先成功时——结果保留、下一安全点取消、字节不丢；`ioParkCancelled`/`ioAbortedForCancel`残留清理；net accept/recv取消不泄漏claim；close与取消竞争。
- 唤醒后取消：unlock/release/send/recv/close已交接并唤醒、目标尚在Runnable时取消——`lock()`/`recv()`照常返回，下一安全点抛`Cancelled`，无死锁/无第二上下文继承`resumeThrowExcIdx`；已交接的`ChannelClosedException`进入处理器、不被打断。
- 无条目窗口：交接方已删条目、尚未`WakeForX`时取消——只置请求与suppress，随后唤醒正常入队，无“条目消失”内部错误。
- 生命周期：`isCancelled`/`isDone`/`isFailed`；join/get同一对象；ASan+多载体；阻塞native清理无泄漏。
- 回归：0.17.1取消矩阵；并发/IO e2e；`thread.cancel`对ClassInit/Promise仍false；二次入队/重复唤醒探针。

## 4 ABI/文档/门禁

- `NLANG_HOST_ABI_VERSION` 14；NativeHost.h的`parkForIo`契约补“2 = cancelled, do not retry”；四个native调用点全部处理2并重编；NCU无wire改动。
- 手册§10.5.1去掉“同步/IO不取消”的界限，补kCommitted/kAcquired语义、已交接结果优先、清理责任；`thread.cancel`表更新；中英成对。
- VERSION 0.17.2、双语CHANGELOG、SYNC_BASELINE；受影响Debug单测/e2e、ASan（并发/IO/GC）、IDE树；T2留0.17.11。
- 完成后推送`dev`与`v0.17.2` annotated tag（source only）。

## 5 风险

- 阶段判定与旧唤醒竞态：kPending戳/kCommitted删除/已交接跳过三态必须在Sync域内一次判定；测试覆盖取消与unlock/release/send/recv/close的同窗竞争。
- 二次入队：删除kCommitted后其唤醒方找不到条目；kPending戳的消费与AbortPark必须在同一载体线程完成。
- `suppressCancelOnce`只跳过一次入口取消，不得吞掉已arm的`ChannelClosedException`；与0.17.1入口顺序一致。
- IO返回2：四个调用点漏一处即错误重试或阻塞；ABI 14拒收旧模块。
- committed锁/许可由用户清理区释放；文档明示，不替用户释放。

## 6 评审记录

第一轮评审（2026-12-30）处置：

- C1：重定义可取消集合——kPending（登记窗口）∪kCommitted（已停泊）；kAcquired/kValue/kClosed为已交接，不删条目。
- C2：kPending不能在Sync域直接删除（recheck会报条目消失或裸返回）；改为`kCancelled`取消戳，recheck消费→`AbortPark`→直接交付`Cancelled`。
- C3：已交接取消不再翻转/入队（避免二次入队）；新增`SetCancelPending`只置请求。
- C3/D5：入口取消先于`ConsumeResumeThrow`，所以已交接路径用`suppressCancelOnce`跳过一次入口取消，交接结果（值/关闭异常）先完成，下一次安全点再取消；不吞已arm异常。
- I1：net_tcp新增`kNetParkCancelled`；icmp/jobs显式`==2`退出；io.parkForIo直接返回。
- I2：`NativeParkForIo`先查取消再查armed；`RunBlockingNative`清残留`ioParkCancelled`。
- I3：确认Sync→GIL锁序成立；取消路径按“Sync判定/清理→释放→调度器”拆分。
- Minor：补二次入队/重复唤醒、登记窗口、就绪armed后取消、残留标志测试；NativeHost契约补2。
