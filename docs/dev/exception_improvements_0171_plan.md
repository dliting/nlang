# v0.17.1 取消根与协作取消基础——实施计划

状态：实施计划（详细设计），2026-12-30，基线`33f3f9e0`。设计与八轮评审见[概要设计](exception_improvements_0171_design.md)；本计划把设计落成可执行步骤、文件与测试。待独立评审后编码。

## 1 前置与约束

- 本版只做取消根、协作取消（运行/queued、join/get/selectAny、timer、BlockedNative）；同步原语与IO停泊取消归0.17.2。
- 每步TDD：先写失败测试/探针，再实现，再全量回归。
- 不向下兼容：`Throwable`根、所有异常构造器、NCU/宿主ABI变更随批。
- 里程碑提交；版本完成后刷新手册基线、推送`dev`与annotated tag（source only），构建物不推送。

## 2 里程碑

### M1 类模型、编译器与VM类型面

文件：

- `stdlib/lang.n`：新增`Throwable`（`private native`构造器；message/backtrace/cause:Throwable）、`Cancelled : Throwable`（私有构造器、reason）；`Exception : Throwable`；八类子类构造器统一`(string, Throwable cause = null)`。
- 库异常构造器同步`Throwable`：`stdlib/concurrent.n`、`json.n`、`system.n`、`net.n`、`url.n`、`regex/error.n`、`gzip.n`、`http.n`（`HttpException(message,status,Throwable)`等）。
- 编译器：`StatementResolverTypes.cpp`的`IsExceptionSubclass`/`CommonAncestorOf`（throw根`Exception`、catch根`Throwable`）；`StatementResolverException.cpp`的`CheckCatchDeadArms`（`Cancelled`不在任何`Exception`臂内）、`throw e`/`throw;`规则；`ExprResolverBuiltinClasses.cpp`的私有构造/合成零参抑制；`SnTryStmt`/`EmitStmtTry`的类型根。
- VM：`VmExecutor.cpp`/`VmExecutor.h`的`CacheBuiltinClassIndexes`新增`m_throwableClassIdx`/`m_cancelledClassIdx`；`VmExecutorRaise.cpp`的异常字段布局；catch匹配/`IsInstanceOf`（现有实现已按`superClassIdx`走，无需改匹配器）；NCU类表与minor提升（`CompiledModule.h`的`NCU_FORMAT_MINOR`、`src/core/ModuleLoaderRecordsClasses.cpp`、`NcuLinkerRecords`）、装载器地板、宿主ABI。
- 宿主：`NLang.h`新增`nlang::Cancelled : public std::exception`；`InterpreterImpl.cpp`的`TranslateNLangThrow`按异常对象字段/类型分支。
- 验证器：`include/nlang/compiler/Verification.h`、`src/compiler/verification/*`、`src/tools/ncc/VerifyCommand.cpp`的`exception_escape`/`runtime_assert`——`CatchBody`根沿`Throwable`、`Cancelled`非缺陷（随catch根在M1一次改齐）。
- 字段顺序约束：`Throwable`必须按message、backtrace、cause（reason最后）声明——VM字段偏移是硬编码的（`VmExecutorRaise.cpp`、`InterpreterImpl.cpp`），顺序漂移即错位。

步骤：

1. 写编译期测试：catch命中矩阵（`Throwable`/`Exception`/`Cancelled`/`Sub|Throwable`/顺序/不可达/`when`/泛型实例化）、`throw Cancelled`/`throw Throwable`/`new Throwable`/`new Cancelled`编译错误、`catch (Throwable e)`内`throw e;`错误与`throw;`可用、用户const异常、库构造器。
2. 改`lang.n`/库/编译器/VM类表；跑编译面与现有异常e2e。
3. 跑NCU/loader旧制品拒收（类表字段/包格式/未知字段）。`nlang::Cancelled`类型与`TranslateNLangThrow`分支在M1定义，运行时映射测试移到M2（M1尚无`Cancelled`实例产生路径）。

### M2 取消对象、交付与取消唤醒

文件：

- `VmScheduler.h/.cpp`：`ExecutionContext`的`cancelRequested`/`cancelDelivered`/`cancelMaskDepth`/`cancelReason`/`cancelExcHeapIdx`；`ContextState::Cancelled`；取消唤醒（等待表移除、`selectAny`等待者表清理、置`Runnable`/落地入队、状态校验）；已定局快路径识别`Cancelled`（`VmSchedulerJoin.cpp`、`ParkForJoinAny`、`WakeSelectAnyWaiters`）。
- `IntrinsicsThread.cpp`/`IntrinsicsFuture.cpp`/`IntrinsicsPromise.cpp`：`thread.cancel`/`isCancelled`、`Future.cancel`/`isCancelled`；join/get/`isDone`/`selectAny`的`Cancelled`；`failObserved`在实际观察时置位；取消唤醒独立于失败（`rethrowKind`/`rethrowExcHeapIdx`）；`stdlib/thread.n`声明。
- `VmExecutorOps.cpp`/`VmExecutorOpsControl.cpp`/`VmExecutorOpsUnwind.cpp`/`VmExecutorRaise.cpp`：入口/回边/挂起前取消轮询（独立于配额/`HasOtherRunnable`、`NestDepth()==0`门控）、入口在处理器查找try内先于`ConsumeResumeThrow`、清理掩码、`Cancelled`对象在目标入口从恢复的`EvalStack`创建/root、backtrace、`throw;`；`VmExecutorBlockingNative.cpp`在`nativeExc`重抛之后的返回路径轮询。
- `VmExecutorGCRoots.cpp`：`ctxRoots`3→4（新增`cancelExcHeapIdx`根，随`ExecutionContext`字段）；`VmExecutorDebug.cpp`的`ContextStateName`新增`Cancelled`分支（否则`-Wswitch`报错、ndb打印unknown）。
- `VmExecutorFailure.cpp`：`FailContextContained`按类分支；`MarkCancelled`完整终端迁移；主上下文不清`UnwindFrames()`、130报告读对象backtrace；派生上下文clear+`ReleaseContextClaims`/`WakeForClassInit`；未观察报告跳过`Cancelled`；C++ `nlang::Cancelled`。

步骤：

1. 写失败e2e/单测（文件见§3映射）：运行中/排队/join/get/sleep/selectAny/BlockedNative取消；`catch (Cancelled)`清理/吞取消/`throw;`；掩码内挂起；帧落地前后取消；目标握手前结束；多joiner同一对象；selectAny自身取消；取消后被GC收集；主取消130及仍有存活子任务时的teardown/派生取消不报告；host `call()`拒绝与`nlang::Cancelled`映射；嵌套窗口；多载体。
2. 实现调度器/执行器/intrinsics/thread.n；逐步转绿。
3. 跑ASan（取消+GC收集）与多载体；修竞态。
4. 清理失败/defer/finally/filter的替换链与终态回归。

### M3 用户可见面、ABI与门禁

文件/步骤：

1. 手册/规范：§8（类层次、throw/catch根、`catch (Exception)`不吞取消、`Cancelled`字段/reason、130）、§10（cancel/isCancelled/Future.cancel、取消与defer/finally、未观察取消、同步/IO停泊的0.17.1界限、运行中取消+同步park携带异常的Failed边界）、§8.3内建异常表、embedding API；中英成对。
2. `VERSION`→0.17.1、双语`CHANGELOG`、`docs/roadmap.md`状态；`SYNC_BASELINE`。NCU minor/宿主ABI/类表及验证器`exception_escape`/`runtime_assert`的`CatchBody`沿`Throwable`、`Cancelled`非缺陷统归M1，M3只做文档与记录，不重复改ABI。
3. 门禁：每里程碑T0（受影响Debug单测+编译面+VM面+对应e2e）；M2收尾T1（全Debug单元+e2e+ASan+IDE，VM内存风险族）；手册/CHANGELOG/VERSION。T2留0.17.11收口（逐版源码tag不触发T2）。
4. 完成后提交、刷新手册基线，推送dev与`v0.17.1` annotated tag（source only，非发布门禁）。

## 3 测试矩阵

| 面 | 用例 |
| --- | --- |
| 编译 | 三层catch命中表；`catch (Sub|Throwable)`合法；死臂；`throw e`/`throw;`；私有构造；用户/库异常；NCU/loader |
| 运行中取消 | 入口/回边/长循环；独立于配额与其他runnable |
| 停泊取消 | join/get/sleep/selectAny；帧落地前/后；状态校验；旧唤醒 |
| 非目标停泊 | ParkedSync/ParkedIo/ParkedClassInit/ParkedPromise上`thread.cancel`→false、`isCancelled`无先前请求保持false |
| GC | 取消对象/终态后`cancelExcHeapIdx`仍root，随后被GC正确收集
| 主取消teardown | 主上下文取消时仍有存活spawned任务：派生不报告、125清窗口、130退出 |
| 结果 | isFailed/failure/isCancelled/isDone；join/get同一对象；多joiner；selectAny下标 |
| 清理 | catch(Cancelled)清理/吞/throw;；掩码每种退出；defer/finally/filter替换；清理中挂起 |
| 边界 | BlockedNative（native异常优先）；host call窗口拒绝；嵌套toString/宿主回调/when；主130；派生不报告 |
| 回归 | v0.13.23的defer/finally/filter/cause/backtrace/exit101；既有并发/异常e2e；ASan；多载体 |

验收→测试映射（e2e族`tests/e2e/conc_cancel_*`，单测分别为编译器/VM/intrinsics/调度器族）：

- 编译矩阵/私有构造/throw规则 → 编译器单测（`tests/compiler/exception_*`）。
- 运行中/回边/入口 → `conc_cancel_running`。
- join/get/sleep/selectAny/timer、非目标停泊`cancel`→false → `conc_cancel_parked`。
- 结果（isFailed/failure/isCancelled/isDone/多joiner同一对象/selectAny下标） → `conc_cancel_result`。
- 掩码/清理/defer/finally/filter → `conc_cancel_cleanup`。
- 边界（BlockedNative/宿主/嵌套/when） → `conc_cancel_boundary`。
- 主取消130/派生不报告/teardown → `conc_cancel_main`。
- GC/多载体重压 → `conc_cancel_gc` + ASan矩阵。
- 回归 → 现有异常/并发e2e族。

## 4 门禁与提交

- 每里程碑：先测试失败→实现→全量受影响测试→提交（英文Conventional Commits）。
- M2收尾：T1（全Debug单测/e2e、ASan单元与内存风险e2e、IDE树）；任一红整批重扫。
- M3收尾：手册同步、VERSION/CHANGELOG、NCU/宿主ABI、`manual_sync_check`刷新；推送`dev`与`v0.17.1` annotated tag（source only），构建物不推送。
- 0.17.11收口时跑T2发布级全套；本版不提前跑。

## 5 风险与开放

- 取消与停泊握手/旧唤醒/selectAny等待者表/GC根的竞态：ASan+多载体压测。
- 主取消130与C++ `nlang::Cancelled`的宿主行为：M2用真实宿主测试钉。
- 同步/IO停泊的0.17.1界限、运行中取消后同步park携带异常的Failed边界：手册明示。
- `Throwable`根/all ctors/NCU/host ABI的破坏面：M1一次改齐，旧制品地板拒收。
- 清理掩码/清理中挂起/跨任务Cancelled：e2e逐项钉。
- 计划评审后再编码；若评审改变裁决，先回写概要设计再改本计划。
