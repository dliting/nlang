# v0.17.1 取消根与协作取消基础——概要设计

状态：概要设计（spec），2026-12-30，基线`33f3f9e0`；经八轮独立架构评审后修订（第一轮C1–C3/I1–I6/M1–M4，第二轮C-new-1/C-new-2/I-new-1–I-new-5/M-new-1–M-new-3，第三轮C1/I1–I5/M1–M4，第四轮C-1/I-1–I-5/M-1–M-4，第五轮New-1–New-6，第六轮C-1/I-1–I-4与Minor，第七轮入口try/FailContextContained/native优先级/M2，第八轮历史注记/主回溯/native轮询位置，见§7）。本版只做取消机制本身；同步原语与IO停泊的取消、结构化任务域、失败聚合、异步回溯分别留给0.17.2–0.17.5。

## 1 目标与边界

目标：

1. 新增`Throwable`根，`Exception`与`Cancelled`为直接子类；`catch (Exception)`不捕获取消，`catch (Cancelled)`显式处理，`catch (Throwable)`捕获全部。用户`throw`仍只接受`Exception`；取消由`thread.cancel`/`Future.cancel`产生。
2. 协作取消：运行中的任务在安全点收到`Cancelled`；**join/get/selectAny、timer**的停泊在取消时被唤醒并抛出`Cancelled`；`BlockedNative`在native返回后交付；`defer`/`finally`照常运行；取消交付一次，`catch (Cancelled)`/清理区不被重复取消。
3. `thread.cancel(Thread)`/`Future.cancel()`/`thread.isCancelled`/`Future.isCancelled`；取消不是失败：`isFailed`为false、`failure`为null、运行结束报告不列入未观察失败。
4. 未捕获的`Cancelled`在任务根进入独立终态；主上下文使用独立退出码（方向130），不与异常缺陷的101混同。

本版**不含**：mutex/semaphore/channel等同步原语的停泊取消（已提交交接与唤醒状态机）；ParkedIo停泊取消（`parkForIo`的重试协议需要native返回码，归0.17.2）；两者与停泊原语一同设计。任务域/scope/默认结构化spawn（0.17.3）；多失败聚合（0.17.4）；异步因果回溯（0.17.5）；宿主侧取消API（0.17.10）。

## 2 事实底座

- 异常面与实现：`stdlib/lang.n`、§8规范、`exception_improvements_v01323_design.md`；`VmExecutorRaise.cpp`、`VmExecutorOpsUnwind.cpp`、`VmExecutorFailure.cpp`、`VmExecutorOpsDefer.cpp`；`CreateBacktraceList`在`VmExecutorOpsControl.cpp`。
- 调度：`VmScheduler.h`的`ExecutionContext`、`ParkSignal`、`ConcContext`状态；`VmSchedulerJoin.cpp`（join/selectAny）、`VmSchedulerTimer.cpp`（sleep）、`VmSchedulerIo.cpp`（IO停泊）；`VmSchedulerSync.cpp`的五个同步域唤醒（本版只读不改）。
- 线程/Future：`IntrinsicsThread.cpp`、`IntrinsicsFuture.cpp`、`IntrinsicsPromise.cpp`；`ReportUnobservedSpawnedFailures`。
- 规范：§10.1/§10.5/§8.1/§8.2/§8.3；嵌入：`embedding-api.md`。

## 3 设计裁决

### D1 `Throwable`根与捕获矩阵

```
Object
└── Throwable        (const; message/backtrace/cause[Throwable])
    ├── Exception    (const; 八类内建异常与用户异常)
    └── Cancelled    (const; reason; VM创建，私有构造器)
```

- `Throwable`是const基类，显式声明`private native Throwable(...)`：语言会为未声明构造器的类合成公开零参构造器，必须显式私有化，否则`new Throwable()`可编译并经`cause`/`catch`流通。解析器/文法必须对`new`施加私有访问检查，并抑制合成零参构造器；若现机制不支持，则用等价私有构造标记，二者在计划中钉死（M-4）。`cause`字段类型从`Exception`改为`Throwable`。**所有**异常构造器统一为`(string message, Throwable cause = null)`：`Exception`、八类内建异常、库异常（`HttpException(message, status, Throwable cause)`等）与用户异常模板；不保留`(string, Exception)`双重重载，避免`null`字面量歧义。
- `Cancelled`声明`private native Cancelled(...)`（或等价的私有构造标记），用户`new Cancelled`是编译错误；VM经类索引直接分配，不经过用户构造器。用户可通过`catch (Cancelled)`读取字段，不能构造。
- 用户`throw`仍要求操作数静态类型为`Exception`或其子类；`throw Cancelled`/`throw Throwable`是编译错误；`throw;`重抛当前对象，类型不变，可在`catch (Cancelled)`与`catch (Throwable)`内使用。
- `catch`类型位接受`Throwable`、`Exception`、`Cancelled`及各自子类。匹配按类层次：`catch (Exception)`不命中`Cancelled`，`catch (Throwable)`命中全部；`catch (Exception | Cancelled e)`绑定最近公共祖先`Throwable`；顺序/不可达、`when`、泛型实例化规则不变。
- 编译器：`IsExceptionSubclass`改为两个判定——throw根`Exception`、catch根`Throwable`；`CommonAncestorOf`上限改为`Throwable`；`CheckCatchDeadArms`/`SnTryStmt`/`EmitStmtTry`同步。死臂覆盖必须把`Cancelled`分支视为**不在任何`Exception`臂内**：`catch (DomainException | Throwable e)`合法，`Throwable`覆盖`Cancelled`，不得误报不可达（I-4）。`throw e;`（非`throw;`）在`catch (Throwable e)`中因`e:Throwable`不满足throw根而报编译错误，重抛只能写`throw;`（M-2）。`OP_Throw`不做运行期根校验，根约束由编译期与VM内建抛出点（只抛`Exception`/`Cancelled`）保证。
- VM：新增`m_throwableClassIdx`/`m_cancelledClassIdx`；catch匹配/`IsInstanceOf`沿新层次；内建类索引按名称解析，NCU类表行序按新层次重排（装载器地板负责拒收旧制品，不承诺行号稳定）。

### D2 `Cancelled`对象与回溯

- `Cancelled`字段：`message`、`backtrace`、`cause`、`reason`（0.17.1为`"user"`；0.17.3加`"parent"`/`"scope"`；后续`"timeout"`/`"host"`）。`message`由VM合成。
- 取消交付点：**目标上下文自己的安全点**（入口/回边/挂起前）。调度器/唤醒路径只做三件事：从等待表移除、清等待者自己的`selectAnyTargets`/`joinResultDst`、把目标置`Runnable`并入队；**不建堆对象、不拍backtrace**。目标恢复后在自己的入口安全点检查`cancelRequested`，从已恢复的`EvalStack`创建`Cancelled`并抛出；运行中被取消的任务同样在下一个安全点创建。停泊帧的backtrace因此总是目标的栈（含park站点），不依赖移帧窗口；`ParkForJoin`置状态而帧未落地时只置请求，帧落地/唤醒后由目标入口创建。`CaptureBacktraceOnFirstThrow`只在backtrace为空时补拍；`Cancelled`对象带非空backtrace，等待者不得把自己的栈写成它的首拍。对象创建后存入`cancelExcHeapIdx`作为GC根，**持久到run teardown**（不只到目标终态），多个join/get重抛同一对象、不因读取清除（New-1/New-4/I-5）。
- `join`/`get`把目标持有的同一个`Cancelled`对象重抛进等待者；backtrace指向目标的取消点。

### D3 取消状态机与API

- `ExecutionContext`新增：`cancelRequested`（粘性，成功请求后为真）、`cancelDelivered`（一次性，首次交付后为真）、`cancelMaskDepth`（清理/处理器区计数）、`cancelReason`、`cancelExcHeapIdx`（`Cancelled`，GC根）；新增`ContextState::Cancelled`。
- 交付一次：安全点检查只有在`cancelRequested && !cancelDelivered && cancelMaskDepth == 0`时抛`Cancelled`；交付时置`cancelDelivered`。`catch (Cancelled)`、`catch (Throwable)`体中以及取消展开的`defer`/`finally`将`cancelMaskDepth`加一，清理中的函数调用/循环不再被重复取消；**处理器/清理区的每一种退出——正常、`return`、`break`、`continue`、`throw;`、抛新异常——都递减掩码**，不只在`throw;`。清理中显式发起的挂起照常工作（挂起不是退出点）。**掩码>0时在挂起中到达的本上下文取消不交付**（挂起命中不绕过掩码），处理器退出、掩码归零后的下一个安全点再交付；否则`catch (Throwable)`处理普通异常时会在`sleep`中被取消（M3）。从别的任务join来的`Cancelled`不受本上下文的掩码抑制（它不是本上下文的请求），清理中join已取消任务会抛该任务的`Cancelled`，见D4。
- `thread.cancel(Thread) -> bool`：目标处于Runnable/排队、BlockedNative、ParkedJoin/ParkedTimer/selectAny等待时置请求，必要时唤醒，返回true。**0.17.1对ParkedSync（mutex/semaphore/channel）、ParkedIo、ParkedClassInit、ParkedPromise返回false，不置请求**——这些停泊的取消与IO重试协议归0.17.2；白盒语义是**没有先前请求时**`isCancelled`保持false，`thread.cancel`可从另一上下文实测；若任务运行中已被请求取消、随后停在这些原语上，则请求粘性保留（见下条窄竞态），不能笼统写成“保持false”。已Finished/Failed/Cancelled或已请求返回false。自我取消允许；主上下文（id 0）允许。`thread.isCancelled`读取请求或终态；`Future.cancel`/`Future.isCancelled`同义；Promise产生的Future的`cancel`返回false。
- 宿主`call()`窗口内上下文不交付取消：`thread.cancel`返回false（确定性拒绝，不延迟）。
- 运行中被请求取消的任务若随后到达同步原语：挂起前的检查通常已在park之前交付`Cancelled`；只有“检查之后、`ParkForSync`之前”的窄竞态会把互斥/许可交给它，随后在醒来后的第一个安全点交付；只有**已经处于ParkedSync时**才返回false留待0.17.2。手册按此精确描述，不写“0.17.2再交付”这种与码不符的笼统说法。
- 取消被`catch (Cancelled)`吞掉且函数正常返回时，任务终态为Finished，`isCancelled`仍反映请求；结构化任务域在0.17.3重新施加取消。取消逃出任务根才进入`Cancelled`终态。

### D4 协作检查与可取消停泊

- 运行中检查：独立取消轮询在`RunFrames`入口、每个循环回边、每次挂起操作之前执行；**不复用`CheckSchedulerQuota`的配额/`HasOtherRunnable`短路**——取消检查不受回边预算与“是否有其他可运行上下文”影响（C1）。取消交付门控`NestDepth()==0`（与GC同）：`toString`/宿主回调/`when`过滤器等嵌套求值窗口内只置请求，窗口退出后交付，不在宿主ABI不预期展开的窗口中抛（I-2）。
- 可取消停泊：`ParkedJoin`（含`selectAny`）与`ParkedTimer`。取消时调度器在既有等待表/定时器表下移除或标记条目；帧落地/唤醒只负责入队，**不创建对象**；`Cancelled`由目标入口安全点创建/root（D2、下条）。
- 停泊帧落地与取消的职责分离（C-1/New-1）：`ParkContextFrames`（调度层）搬帧/发布/入队，不建堆对象；取消唤醒只移除等待、清等待者表、置`Runnable`并入队（`!framesParked`时不直接入队，由`ParkContextFrames`落地时看到`Runnable`+请求后入队，**不得只发布`framesParked`而不入队**）；`Cancelled`由目标恢复后在**自己的入口安全点**从已恢复的`EvalStack`创建/root/抛出（D2）。取消在置`ParkedJoin`之后、帧落地之前到达时置请求并置`Runnable`，目标经落地入队后入口交付。目标在握手前结束的竞态由“入口安全点唯一交付”解决：wake只决定唤醒/失败/取消的入队，不创建对象；join结果与取消请求同时在场时，入口先交付`Cancelled`（取消优先），`joinResultDst`/失败结果丢弃，`failObserved`不置位（New-2）。
- `selectAny`：清空等待者自己的`selectAnyTargets`/`joinResultDst`；取消成员按失败成员的既有形状处理——写获胜下标、清等待者表、**不arm rethrow**；只有单目标`join`/`get`使用`rethrowKind`/`rethrowExcHeapIdx`（I2）。等待者自身被取消时，取消唤醒与目标入口都清空其`selectAnyTargets`/`joinResultDst`（它们指向停泊帧，不得悬挂）（New-6）。唤醒路径先校验期望状态，已`Cancelled`的上下文不得被旧唤醒改回`Runnable`。
- 取消唤醒独立于失败：`WakeJoiners`的cancel种类把`cancelExcHeapIdx`交给等待者，`ArmResumeRethrow`接受取消对象；`DeliverJoinResults`只在Finished写结果；取消路径不写结果槽，`get`/`join`抛`Cancelled`。不得借用`failed=true`/`failExcHeapIdx`通道（C-new-1）。
- **同步原语与ParkedIo不在本版**：mutex/semaphore/channel的已提交交接与唤醒（`VmSchedulerSync.cpp`、`IntrinsicsMutex/Semaphore/Channel`）本版不修改；`ParkedIo`的`parkForIo`重试协议（`WakeForIo`置`ioParkArmed`、native重入返回1重试）本版不修改。两者与停泊原语的取消/交接状态机归0.17.2；本版不触碰“已提交交接不回滚”与native重试语义。运行中已请求取消的任务若在检查后、`ParkForSync`前进入同步停泊，窄竞态按D3；若该停泊随后因channel关闭等携带`resumeExcHeapIdx`异常醒来，本版**不规定本上下文取消与该异常的前后优先级**，按既有异常结束；0.17.2同步取消时统一优先级（I5）。手册注明此界限。
- BlockedNative：取消请求置位；native返回后，**无native异常时**在`RestoreStolenFrames`之后的返回路径显式取消轮询（此时`EvalStack`已恢复），后再入口交付`Cancelled`；否则无回边的阻塞native返回任务会直接跑到根、终态Finished而`isCancelled`为true（I-2）。`FinishBlockingNative`在`nativeExc`重抛之前、看不到`nativeExc`，**不能在那里轮询**（轮询必须放在`VmExecutorBlockingNative.cpp`的`nativeExc`重抛之后）。**native自身异常优先于取消**：先抛`NLangThrow`，取消请求粘性，异常被处理器接住后的下一个安全点再交付；异常逃出根则目标`Failed`且`isCancelled`为true，取消不交付（0.17.1手册明示）。
- 清理中的跨任务取消：`defer`/`finally`（掩码>0）join一个已取消任务会抛该任务的`Cancelled`；它不是本上下文的请求，掩码不抑制；清理可以显式`catch (Cancelled)`处理。未处理时该`Cancelled`按既有替换链取代在飞`Cancelled`，cause链接，目标终态仍为`Cancelled`（终态不因取消替换取消而降级为Failed）；报告显示两层`Cancelled`。
- 多载体：`cancelRequested`/`cancelDelivered`用原子；等待表/定时器/IO表仍由各自锁与调度锁保护，遵循既有锁序；`Cancelled`对象进入GC根集，多载体ASan覆盖。
- 清理失败：`defer`/`finally`/filter在取消展开中抛`Exception`时，按既有替换链取代`Cancelled`；`Cancelled`进入cause链；目标终态从`Cancelled`改为`Failed`，join/get抛出新失败。

### D5 与catch/finally/defer的交互

- `catch (Cancelled)`可清理并`throw;`继续取消；`catch (Exception)`不命中；`catch (Throwable)`命中。处理器体与清理区按D3的掩码不被重复取消。
- `finally`照常运行且仍禁止字面throw；`defer`照常运行。`defer`/`finally`/filter抛出`Exception`的目标终态为`Failed`（见D4）。
- `when`过滤器在取消查找前求值；过滤器内挂起期间取消保留在飞对象；过滤器抛出按既有替换链。`Cancelled`不作为缺陷进入`exception_escape`的失败结论；`CatchBody`沿`Throwable`层次。

### D6 结果、报告与退出码

- `FailContextContained`按逃逸对象类分支：`Cancelled`→目标终态`Cancelled`（不调用`MarkFailed`，但仍执行`UnwindFrames().clear()`与`ReleaseContextClaims`→`WakeForClassInit`，否则持class-init声明的被取消任务会吊死等待者并留下陈旧unwind记录）；**主上下文例外：不清`UnwindFrames()`**——`FormatBacktrace()`读它，主取消的130报告改读异常对象自己的backtrace字段；派生上下文才clear+release。`Exception`→既有`Failed`。`RootEscapingException`分类前的`failExcHeapIdx`早写是跨窗口的唯一GC根，**所有异常保留**；分类为`Cancelled`时把对象移到`cancelExcHeapIdx`并清`failExcHeapIdx`（M2修正）。`MarkCancelled`必须完整复刻`MarkFailed`的终端迁移：`ReleaseHeldIfCurrent`、`NotifyGateWaiters`、主上下文stop request、清`failExcHeapIdx`、把对象存`cancelExcHeapIdx`；不能只存对象（I-3）。**`MarkCancelled`不wake joiners**——`MarkFailed`本身也不wake，取消终态的wake由`FailContextContained`/取消终态路径用cancel种类单独发出（New-5）。`ReportUnobservedSpawnedFailures`不报告`Cancelled`。
- 入口取消检查必须在`RunFramesInner`处理器查找`try`**内部**、`ConsumeResumeThrow`之前执行：`Cancelled`在那里抛出才落入`RouteThrowJunction`/unwind与`catch (Cancelled)`；在try外抛会绕过恢复帧的catch，任务直接终止而不是清理。
- `failObserved`在**实际观察**（join/get返回/抛出失败）时置位，不在`WakeJoiners`发现停泊者时置位；取消在入口先于失败的join交付时，失败仍unobserved，运行结束报告不丢（New-3）。**顺序钉死（I-3）**：恢复目标后的入口取消检查先于`ConsumeResumeThrow`；失败重抛前调用`MarkFailureObserved`；取消arm清`resumeThrowExcIdx`/`rethrowOnResume`，确保取消优先时失败不被误标已观察、正常重抛时失败被标记已观察。
- **所有已定局快路径把`Cancelled`当已定局（I1）**：`IntrinsicsThread`的join/isFailed/failure、`IntrinsicsFuture`的get/isDone、`IntrinsicFutureSelectAny`的decided-now探测（M-1）、`VmSchedulerJoin`的finished/failed判定、`ParkForJoinAny`/`WakeSelectAnyWaiters`都识别`state == Cancelled`；否则cancel后join/get永久停泊、isDone为false、selectAny漏赢家。
- `isFailed`对`Cancelled`返回false；`failure`返回null；`isCancelled`返回请求/终态；`join`/`get`抛出目标`Cancelled`；`Future.isDone`对已取消返回true；`selectAny`把已取消成员视为已定局（下标可获胜，`get`抛`Cancelled`）。
- 取消逃出派生上下文根：进入`Cancelled`终态，不向宿主/入口传播，不报告；等待者按上条观察。取消逃出非目标上下文（例如join者）同样进入其自身`Cancelled`终态，不报告。
- 未捕获`Cancelled`在主上下文：进程以**130**终止（128+SIGINT，与缺陷的101区分），报告`Runtime error: Cancelled: <message>`并带backtrace。C++宿主新增`nlang::Cancelled : public std::exception`（与`nlang::Exception`并列，不靠继承；保留`std::exception`基类，既有`catch (std::exception)`仍能捕获），携带message/backtrace/reason。`TranslateNLangThrow`必须读取**异常对象自己的backtrace/reason字段**（不读`executor.Backtrace()`），并按类分支返回/抛出独立的`nlang::Cancelled`；当前返回`Exception`的调用点需按类型分支重构（I-1）。`run()`/`call()`的未捕获取消抛它。`nlang`脚本工具的无入口脚本仍按空脚本退出0，其余运行期取消走130（M1）。
- 调试器：nide F5与ndb `catch on`对`Cancelled`抛出点生效；展开窗口不暂停的既有规则不变。

### D7 ABI、格式与用户可见面

- NCU：类表新增`Throwable`/`Cancelled`，`Exception`基类改为`Throwable`，`cause`类型改变；NCU minor按现行值提升一位，装载器地板拒收旧制品；类表行序按新层次重排，不承诺旧行号。GC根数组`ctxRoots`由3扩到4，容纳`cancelExcHeapIdx`。
- 宿主ABI：`Throwable`/`Cancelled`层次与`cause`类型进入宿主ABI；C++宿主新增`nlang::Cancelled : public std::exception`（message/backtrace/reason，backtrace取自异常对象字段），`run()`/`call()`的未捕获取消抛它；`nlang::Exception`保持脚本异常类型；`TranslateNLangThrow`按类分支。`Throwable`/`Cancelled`的私有构造器与VM直接分配进入类表；C ABI的status/error句柄留0.17.10。
- 手册/规范：§8（类层次、throw/catch根、`catch (Exception)`不吞取消、`Cancelled`字段/reason、退出码）、§10（cancel/isCancelled/Future.cancel、取消与defer/finally、未观察取消、同步原语取消的0.17.1界限）、§8.3内建异常表、embedding API（未捕获取消）；中英成对；VERSION/CHANGELOG/SYNC_BASELINE。
- 标准库：`lang.n`新增`Throwable`/`Cancelled`并调整`Exception`/八类子类构造器；**所有库异常类的cause参数同步为`Throwable`**——`concurrent.ChannelClosedException`、`json.JsonException`、`system.DateTimeException`、`net.SocketException`/`TimeoutException`、`url.UrlException`、`regex.RegexException`、`gzip.GzipException`、`http.HttpException(message,status,Throwable)`等；`concurrent`并非“不变”。`thread.n`新增`cancel`/`isCancelled`与`Future.cancel`/`isCancelled`（I4）。
- 验证：`exception_escape`/`runtime_assert`的`CatchBody`沿`Throwable`；`Cancelled`不产生缺陷。推断摘要/错误码留给后续版本。

## 4 替代方案与否决理由

- `Cancelled : Exception`＋边界重抛（Kotlin/Java）：宽catch仍可吞取消；否决。采用Python/Trio的分离根。
- 非类信号（复用`ParkSignal`）：无法复用catch/finally/defer/backtrace/报告/调试器；否决。
- 预抢占式取消：VM帧/锁/GC根不安全；否决。
- 0.17.1一次收下同步原语取消：已提交交接需要每个原语的状态机与跨域锁协议；本版收窄到非交接停泊，0.17.2单独设计（评审I5）。
- 未捕获取消沿用101：取消不是缺陷；采用独立码（方向130）。
- 把取消计入`isFailed`/未观察失败：取消是显式控制；否决。
- 保留`(string, Exception)`重载：与`(string, Throwable)`产生`null`歧义；统一为`Throwable`。

## 5 验收

1. 类/捕获矩阵：三层catch命中表；`catch (Exception)`不吞`Cancelled`，`catch (Throwable)`命中；`catch (Exception | Cancelled)`绑定`Throwable`；`when`/泛型实例化/顺序/不可达不回归；`throw Cancelled`编译错误；`new Cancelled`编译错误；`throw;`在`catch (Cancelled)`重抛同一对象。
2. 一次性交付/清理掩码（C1）：取消→`catch (Cancelled)`中循环/调用函数/挂起→不被重复取消；清理后`throw;`继续；`defer`/`finally`中循环/调用不被重复取消。
3. 运行中取消：长循环/入口/挂起前检查；目标抛`Cancelled`，backtrace指向取消点；`defer`/`finally`按LIFO/恰一次。
4. 可取消停泊：`join`/`get`/`sleep`/`selectAny`被唤醒并抛`Cancelled`；取消轮询独立于`CheckSchedulerQuota`的配额与`HasOtherRunnable`短路（C1）；取消唤醒走**独立于失败的通路**，等待者恢复时携带目标的`Cancelled`，结果槽不写；`selectAny`的取消成员写获胜下标、清等待者表、**不arm rethrow**（C3/C-new-1/I2）；已定局快路径（join/get/isDone/selectAny/ParkForJoinAny）识别`Cancelled`（I1）；旧唤醒不把`Cancelled`改回`Runnable`；调度层搬帧/发布/入队、不建堆对象；取消对象只在目标入口安全点从恢复的`EvalStack`创建/root，停泊backtrace取自该栈（含park站点），等待者不重拍（C-1/New-1/I-new-1）；取消在帧落地前置请求+`Runnable`，落地必须入队；目标握手前结束由入口唯一交付，取消优先、失败结果丢弃（New-2）；BlockedNative在`FinishBlockingNative`/`RestoreStolenFrames`显式轮询后交付（I-2）；host `call()`窗口、`ParkedSync`/`ParkedIo`/`ParkedClassInit`/`ParkedPromise`在没有先前请求时`thread.cancel`返回false且`isCancelled`保持false（C2/I5/M-new-1/M4）。IO与同步原语归0.17.2。
5. 一次性交付的边角：取消被`catch (Cancelled)`吞掉后`return`/`break`/抛新异常，掩码每种退出都递减、不泄漏（I-new-2）；掩码>0时挂起中到达的本上下文取消暂不交付（M3）；清理中join已取消任务抛该任务的`Cancelled`，清理可显式catch，未处理时按替换链保持`Cancelled`终态（I-new-3）；`new Throwable()`/`new Cancelled()`编译错误（I-new-4）；运行中请求取消后进入同步park的窄竞态按D3；若该park携带自己的异常醒来，本版不规定优先级（I-new-5/I5）；所有库异常构造器为`(…, Throwable cause)`（I4）；主取消130与`nlang::Cancelled : public std::exception`（M1/M-new-3）；`RootEscapingException`不把`Cancelled`写`failExcHeapIdx`（M2）。
6. 第四轮边角：`MarkCancelled`完整复刻终端迁移（主stop/held release/gate waiters）（I-3）；多个join/get重抛同一`Cancelled`对象（I-5）；`IntrinsicFutureSelectAny`的decided-now探测识别`Cancelled`（M-1）；`catch (DomainException | Throwable e)`不被误报不可达，`Cancelled`不在任何`Exception`臂内（I-4）；`catch (Throwable e)`内`throw e;`编译错误、`throw;`可用（M-2）；嵌套求值窗口（`toString`/宿主回调/`when`）内取消不交付、窗口退出后交付（I-2）；C++ `nlang::Cancelled`的backtrace取自异常对象字段（I-1）；`new Throwable()`/`new Cancelled()`的私有检查与合成零参抑制钉死（M-4）。**第七轮边角**：入口`Cancelled`在`RunFramesInner`处理器查找`try`内、`ConsumeResumeThrow`之前抛出并被`catch (Cancelled)`接住（不得在try外抛）；取消arm清`resumeThrowExcIdx`/`rethrowOnResume`；BlockedNative的native异常优先、取消请求粘性，native异常逃出根则目标Failed且isCancelled true；`FailContextContained`的Cancelled分支执行`UnwindFrames().clear()`与`ReleaseContextClaims`/`WakeForClassInit`；普通Exception的`failExcHeapIdx`早写保留，分类为Cancelled时移根。
7. 结果/报告：`isFailed=false`/`failure=null`/`isCancelled`/`isDone`；join/get抛同一`Cancelled`；未观察取消不报告；取消逃出非目标上下文不报告（I1）；未捕获主取消130与报告——主上下文不清`UnwindFrames()`，130报告读异常对象自己的backtrace，派生上下文才clear+ReleaseContextClaims（I-new）；C++宿主`nlang::Cancelled`（M-new-3）；运行中取消后停在同步park并携带自身异常可终态Failed且isCancelled true，手册明示（M-3/I5）；BlockedNative的轮询在`nativeExc`重抛之后，native异常优先、取消粘性（I-new）。
8. 清理失败：defer/finally/filter在取消中抛`Exception`→目标`Failed`、`Cancelled`入cause、join/get抛新失败；既有替换链/成环守卫不回归。
9. 门禁：受影响Debug单测/编译面/VM面；并发e2e（新的`conc_cancel_*`，含取消后被收集的ASan腿、多载体）；IDE树（调试器异常中断）；手册/CHANGELOG/VERSION；NCU/宿主ABI；验证器；0.17.1完成后推送dev与annotated tag（source only）。

## 6 风险与开放问题

- 停泊回溯从`ctx->frames`拍摄的实现与GC根；取消交付与唤醒的竞态；多载体ASan。
- `Throwable`根/`cause`类型/NCU/宿主ABI是破坏性变更；所有异常构造器、用户异常模板、库签名与C++映射需同步。
- 主上下文取消/退出码、宿主`run()`的C++映射在计划阶段定稿。
- 清理掩码边界：`catch (Cancelled)`吞掉后继续、`throw;`、清理中再取消、清理抛异常。
- `selectAny`的目标表清理与旧决策；Promise Future的cancel语义；自我取消。
- 同步原语取消（0.17.2）与结构化任务域（0.17.3）的接口需预留：本版的`cancelRequested`/`Cancelled`/掩码可复用，但不得提前实现交接状态机。

## 7 独立评审处置（2026-12-30）

- C1：采用粘性`cancelRequested`＋一次性`cancelDelivered`＋`cancelMaskDepth`；`catch (Cancelled)`/`catch (Throwable)`/清理区不被重复取消；验收2。
- C2：0.17.1收窄到非交接停泊；同步原语`thread.cancel`返回false，已提交交接状态机归0.17.2；验收4。
- C3：`selectAny`清空目标表；唤醒路径校验期望状态；旧唤醒不得复活`Cancelled`；验收4。
- I1：`FailContextContained`按逃逸对象类分支；`Cancelled`终态不进入`Failed`/未观察报告；验收5。
- I2：`Cancelled`backtrace在目标交付点拍摄：运行中取`EvalStack()`；停泊的统一改由第五轮“入口从恢复后的EvalStack拍摄”（历史处置，现行见D2）。对象存`cancelExcHeapIdx`；验收3/4。
- I3：BlockedNative纳入；host `call()`窗口确定性返回false；验收4。
- I4：所有构造器统一`(string, Throwable)`；`Cancelled`私有构造器、VM直接分配；验收1。
- I5：0.17.1范围收窄；同步原语取消独立为0.17.2（路线图同步）。
- I6：验收补C1/C2/C3/I1/I2/I3/I6场景、ASan取消+收集、多载体、非目标上下文取消。
- M1：删除“`ThrowNlangException`根校验”表述；根约束由编译期与VM内建抛出点保证。
- M2：区分throw根`Exception`/catch根`Throwable`，更新两个编译器辅助函数与死臂检查。
- M3：删除NCU类索引稳定的承诺；按名称解析、行序重排、地板拒收。
- M4：验证面只做`CatchBody`沿`Throwable`与`Cancelled`非缺陷；不宣称推断摘要。

第二轮评审（2026-12-30）处置：

- C-new-1：取消唤醒独立于失败通路；新增`rethrowKind`/`rethrowExcHeapIdx`，等待者恢复抛`Cancelled`，结果槽不写；不借用`failed=true`/`failExcHeapIdx`。
- C-new-2：ParkedIo取消依赖`parkForIo`重试协议，0.17.1不含；与同步原语一起归0.17.2。
- I-new-1：停泊帧backtrace在`ParkContextFrames`移帧同一临界区拍摄；`framesParked`窗口内只置请求；等待者不重拍。
- I-new-2：`cancelMaskDepth`在处理器/清理区的每种退出（正常/return/break/continue/throw;/新异常）递减。
- I-new-3：清理中join已取消任务抛该任务`Cancelled`；未处理时替换链保持`Cancelled`终态，报告两层取消。
- I-new-4：`Throwable`显式`private native`构造器（避免合成公开零参构造器）。
- I-new-5：明确运行中请求→同步park的窄竞态交付；只有已在ParkedSync时返回false。
- M-new-1：ParkedClassInit/ParkedPromise的`thread.cancel`返回false且不置请求。
- M-new-2：`selectAny`清空等待者自己的`selectAnyTargets`/`joinResultDst`，不称“目标表”。
- M-new-3：主取消退出码定为130；C++宿主新增`nlang::Cancelled`，不靠继承映射。

第三轮评审（2026-12-30）处置：

- C1：取消轮询独立于`CheckSchedulerQuota`的配额/`HasOtherRunnable`短路，入口/回边/挂起前都检查。
- I1：所有已定局快路径（join/get/isDone/selectAny/ParkForJoinAny）识别`Cancelled`。
- I2：`selectAny`成员取消写下标、清等待者表、不arm rethrow；仅单目标join/get用`rethrowKind`。
- I3：帧落地后的执行器侧握手创建/root/唤醒；空帧窗口只置请求，不在调度层建堆对象。（已被第五/七轮取代：唤醒只入队，对象在目标入口创建，见D2/D4。）
- I4：所有库异常构造器同步`(…, Throwable cause)`；`concurrent`不是“不变”。
- I5：同步park携带自身异常（如ChannelClosed）时的取消优先级归0.17.2；0.17.1手册注明界限。
- M1：`nlang::Cancelled : public std::exception`，`TranslateNLangThrow`按类分支。
- M2：`RootEscapingException`分类前不写`failExcHeapIdx`；`Cancelled`路由到`cancelExcHeapIdx`，`MarkCancelled`清空`failExcHeapIdx`。（已被第七轮取代：普通Exception的早写保留为GC根，分类为Cancelled时移根，见D6。）
- M3：掩码>0时挂起中到达的本上下文取消暂不交付，掩码归零后的下一安全点再交付。
- M4：`ParkedSync`的`isCancelled`保持false限定为“没有先前请求”。

第四轮评审（2026-12-30）处置：

- C-1：落地/取消握手单一所有者；`ParkContextFrames`不提前发布`framesParked`，执行器持GIL搬帧/建对象/发布/入队，避免双对象/无对象入队。
- I-1：`TranslateNLangThrow`读异常对象自己的backtrace/reason，按类抛出独立`nlang::Cancelled`；调用点按类型分支。
- I-2：取消交付门控`NestDepth()==0`，嵌套求值窗口内只置请求。
- I-3：`MarkCancelled`完整复刻`MarkFailed`的终端迁移（held release/gate waiters/主stop/清failExcHeapIdx）。
- I-4：死臂覆盖把`Cancelled`视为不在任何`Exception`臂内；`catch (Sub | Throwable)`合法。
- I-5：`cancelExcHeapIdx`持久到目标终态，多个join/get重抛同一对象。
- M-1：`IntrinsicFutureSelectAny`的decided-now探测识别`Cancelled`。
- M-2：`catch (Throwable e)`内`throw e;`编译错误，只能`throw;`。
- M-3：手册明示“运行中取消后停在同步park并携带自身异常可Failed且isCancelled true”。
- M-4：`new`私有构造检查与合成零参构造器抑制在计划中钉死。

第五轮评审（2026-12-30）处置：

- New-1：取消对象只在目标自己的入口安全点从已恢复的`EvalStack`创建；调度器/wake不建堆对象、不拍backtrace；`ParkContextFrames`只搬帧/发布/入队。
- New-2：目标握手前结束的竞态由“入口安全点唯一交付”解决；join结果与取消同时在场时取消优先，`joinResultDst`/失败结果丢弃。
- New-3：`failObserved`在实际观察（join/get返回/抛出失败）时置位，不在`WakeJoiners`发现停泊者时置位；取消先于失败join交付时失败仍unobserved。
- New-4：`cancelExcHeapIdx`持久到run teardown，不只到目标终态；终态后join/get仍重抛同一对象。
- New-5：`MarkCancelled`不wake joiners；取消终态wake由`FailContextContained`/取消终态路径用cancel种类单独发。
- New-6：`selectAny`等待者自身被取消时清空其`selectAnyTargets`/`joinResultDst`，避免悬挂目标。

第六轮评审（2026-12-30）处置：

- C-1：取消在帧落地前到达时置请求并置`Runnable`；`ParkContextFrames`落地必须入队，不得只发布`framesParked`；目标入口唯一交付。
- I-1：§5/§7中“落地握手中建对象/拍backtrace”的旧措辞改为“调度层不建堆，目标入口从恢复的EvalStack创建/拍摄”。
- I-2：`RestoreStolenFrames`/`FinishBlockingNative`显式取消轮询，避免无回边阻塞native返回后直接Finished。
- I-3：入口取消检查先于`ConsumeResumeThrow`；失败重抛前`MarkFailureObserved`；取消arm清`resumeThrowExcIdx`/`rethrowOnResume`。
- I-4：M2只约束`Cancelled`；普通`Exception`的`failExcHeapIdx`早写是跨窗口GC根，保留；分类为`Cancelled`时移根。
- Minor：GC根数组`ctxRoots`由3扩到4（增加`cancelExcHeapIdx`）；§7早期I2条已标注被第五轮取代。

第七轮评审（2026-12-30）处置：

- I-1：删除“帧落地后执行器侧握手创建/root对象并唤醒”的残留；唤醒只入队，对象在目标入口创建。
- 入口try：`Cancelled`在`RunFramesInner`处理器查找try内、`ConsumeResumeThrow`之前抛出，确保`RouteThrowJunction`/catch可见。
- FailContextContained：Cancelled分支补`UnwindFrames().clear()`与`ReleaseContextClaims`/`WakeForClassInit`。
- BlockedNative：native异常优先、取消粘性；异常逃出根则Failed且isCancelled true。
- M2：普通Exception的`failExcHeapIdx`早写保留（GC根）；分类为Cancelled时移根，删除“不写”的矛盾句。
- §5补入口try、resume-throw清除、native优先级、FailContextContained bookkeeping、M2的验收。

第八轮评审（2026-12-30）处置：

- 历史注记：§7第三轮I3/M2条标注已被第五/七轮取代，不再视为现行裁决。
- 主回溯：`FailContextContained`的Cancelled分支对主上下文不清`UnwindFrames()`，130报告读对象自己的backtrace；派生上下文才clear+ReleaseContextClaims。
- native轮询位置：`FinishBlockingNative`在`nativeExc`重抛前且看不到它，轮询必须放在`nativeExc`重抛之后的返回路径；native异常优先。
- §5补主回溯与native轮询的验收。

## 8 参考

- 现有：`exception_improvements_v01323_design.md`、`concurrency_design.md`、§8/§10规范、`VmScheduler*`、`IntrinsicsThread/Future`、`embedding-api.md`。
- 现代：Trio `Cancelled`继承`BaseException`；Python 3.11 `ExceptionGroup`；Kotlin/Swift/Java Loom取消；Rust `panic`/`Result`分离；Midori errors-as-values。
- 理论：结构化并发（Smith）；取消作为独立信号；异常安全（Abrahams）。
