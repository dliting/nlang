# v0.17.5 异步因果回溯——概要设计

状态：概要设计（spec），2026-12-31，基线`e101ff1b`。承接[0.17.4聚合](exception_improvements_0174_design.md)。经两轮独立评审（§6）。

## 1 范围

- 异常对象新增`asyncBacktrace: List<string>`：记录跨任务的因果链——谁在何处spawn、谁在何处join/get等待、任务域在何处收口了哪个子任务。
- 报告、宿主与调试器展示这条链；同步`backtrace`保持"抛出上下文"不变。
- 不含：错误码/类别（后续）、跨进程追踪、把async链并入同步帧。

## 2 决策

### D1 字段与布局

- `Throwable`新增第5个字段`asyncBacktrace: List<string>`（cell9）。次序：message(1)/backtrace(3)/cause(5)/suppressed(7)/asyncBacktrace(9)。
  - 自有字段后移：`Cancelled.reason`→cell11；`ExceptionGroup.exceptions`→cell11。
  - 更新：所有构造器、`BuildNlangException`、`BuildCancelled`、`BuildExceptionGroup`（cell9空async、cell11 exceptions）、`FormatExceptionReport`读组列表cell9→11、宿主reason字段索引5（message0/backtrace1/cause2/suppressed3/async4/reason5）。
  - `stdlib/lang.n`补字段声明与顺序注释；NCU无wire变化；VERSION→0.17.5。
- 可见性：`asyncBacktrace`是公开只读约定（VM写入）；用户可读取，修改会反映到报告但不支持（同`suppressed`）。

### D2 spawn站点

- `ExecutionContext`新增`spawnSite`/`awaitSite`/`drainSite`（`std::string`，`funcName (file:line)`）。
- `IntrinsicSpawn`在登记child的同一GIL临界区内，由**执行器**读取`PositionOfFrame(EvalStack().back())`写入`ctx->spawnSite`（调度器不读求值栈）；根main为空。
- 站点一次写入，不随帧移动变化。

### D3 异步因果条目

条目为稳定文本，追加到异常的`asyncBacktrace`（完整字符串去重）。**追加助手**`AppendAsyncTrace(excIdx, text)`：Container锁内`CreateNewString`并直接push到cell9列表；新字符串在append完成前由调用者持有的exc句柄与在飞异常根保护。

1. **阻塞等待**：join/get在`ParkForJoin`前由执行器写`self.awaitSite`；目标失败被唤醒时（`ArmResumeRethrow`）追加`"awaited by <awaitSite> from task <selfId>"`。多joiner各自有awaitSite，共享对象按字符串去重。非阻塞快径（目标已Failed的join/get）在抛前就地读取当前帧位置并追加。
2. **selectAny**：等待者在`ParkForJoinAny`前写awaitSite；赢家唤醒后若目标Failed，其`get()`沿用D3.1（等待者尚未调用get时，selectAny本身只返回下标，不追加）。
3. **域收口**：执行器在`BeginDomainDrain`入口记录父的`drainSite`（当前根帧位置；main同样）。调度器在采用/聚合时调用注入回调`OnDomainAdopt(parentId, childId, excIdx, groupExcIdx)`；执行器据上下文读取`spawnSite`/`drainSite`，向子异常追加`"child task <childId> spawned at <site> failed while task <parentId> drained at <site>"`，向组追加`"aggregated <N> child failures while task <parentId> drained at <site>"`。
4. 父自身失败收到的子失败（进入`suppressed`）与取消父的子失败（进入取消对象`suppressed`）同样追加对应条目。
5. 组内子异常保留各自链；组自身条目不展开子链。
6. 回调在GIL内执行；Container锁序GIL→Container与既有构造路径一致。

### D4 报告

- `FormatExceptionReport`顺序固定：首行 → 组子项 → `Suppressed:` → `Caused by:` → `Async cause:`（每条`"\n  via " + entry`）。该顺序与0.17.4现有实现一致（suppressed在cause前），只新增末段；0.17.4 stderr期望不需改顺序。
- nvm未捕获与运行结束报告都调用该函数；宿主翻译也读取同一链生成`asyncTrace()`，三处独立输出但同一数据源。
- 组内的async条目只列组自身；子异常链通过对象读取。

### D5 宿主

- `nlang::Exception`新增`std::vector<std::string> asyncTrace() const`（翻译时快照）；`nlang::ExceptionGroup`继承并保留0.17.4承诺的**直接构造**（`ThrowTranslated`对`ExceptionGroup`构造子类、填充inner/asyncTrace，不再被0.17.4的基类路径绕过）。
- `nlang::Cancelled`也新增`asyncTrace()`（取消对象可携带子失败链）；`ThrowTranslated`的Cancelled分支读取cell9快照。
- 快照在翻译时完成，不依赖执行器生命周期。

### D6 调试器

- `DebugStopInfo`新增`int32_t exceptionHeapIdx = 0`；`FireOnThrow`把当前异常句柄写入停止负载（0=无）。
- `IVmDebugView`新增`std::vector<std::string> ExceptionAsyncTrace(int32_t heapIdx) const`；ndb的`Throw:`输出块（`DebugSession.cpp` 的抛停打印）在该句柄>0时追加`Async cause:`行；无异常/空链不输出。
- 调试器只在暂停点读取，不逐指令采集。

### D7 GC与边界

- `asyncBacktrace`由class字段表GC扫描；字符串句柄在列表内被追踪；无新增根。聚合窗口子链由子上下文`failExcHeapIdx`根住。
- 同一异常被多个joiner等待时链可增长（文档说明）；去重按完整字符串。
- 嵌套求值窗口内spawn/await仍记录站点。

## 3 测试

- 布局：第5字段、reason/exceptions后移、宿主reason索引、组列表cell11；旧backtrace/cause/suppressed回归；空List→追加→GC窗口；布局单元测试先行。
- 等待：阻塞join被唤醒后的追加（ArmResumeRethrow路径）、非阻塞快径、get、多joiner两条await、selectAny后get。
- 域：采用单失败链、聚合组条目、父失败suppressed子链、取消父子链。
- 报告：顺序（组→Suppressed→Caused by→Async）、去重、组不展开；0.17.4 stderr回归。
- 宿主：`asyncTrace()`快照、ExceptionGroup直接捕获、Cancelled链。
- 调试器：ndb抛停`Async cause`行（CLI交互验证）。
- e2e：`exception_async_join`、`conc_domain_async_chain`（sidecar stderr）。
- 命令：Debug单测/test_vm、异常与并发e2e族；ASan并发/异常e2e；IDE debugger。

## 4 文档/门禁

- 手册§8.3/§10.5.2、embedding、debugging文档；VERSION/CHANGELOG/SYNC_BASELINE；T1；T2留0.17.11。
- 推送dev与`v0.17.5` annotated tag（source only）。

## 5 风险

- 字段插入：硬编码偏移/host索引/ctor/组报告/GC同批改，布局测试先钉。
- 阻塞等待的awaitSite必须在park前写入并在ArmResumeRethrow消费。
- 调度器回调需携带parentId/childId/excIdx，执行器负责取站点与建字符串。
- 报告新增段与e2e stderr审计。
- 调试器需要新的停止负载字段并交互验证。

## 6 评审记录

第一轮（2026-12-31）处置：awaitSite在park前写入、ArmResumeRethrow追加；drainSite在BeginDomainDrain记录；域回调扩为OnDomainAdopt(parentId,childId,excIdx,groupExcIdx)；DebugStopInfo新增exceptionHeapIdx、ndb抛停输出接入；宿主ExceptionGroup直接构造与Cancelled asyncTrace；补FormatExceptionReport组列表cell11、报告顺序保持0.17.4；async追加助手含CreateNewString/锁序；spawnSite由执行器写；补阻塞唤醒/报告顺序/调试器测试。

第二轮（2026-12-31）确认：以上条款均落在正文，剩余为Minor（组内async不展开、selectAny仅get时归属已写明），无Critical/Important。
