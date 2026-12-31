# v0.17.4 多失败聚合与清理抑制——概要设计

状态：概要设计（spec），2026-12-30，基线`8474027a`。承接[0.17.3任务域](exception_improvements_0173_design.md)。经三轮独立评审（§6）。

## 1 范围

- `ExceptionGroup`：携带多个失败异常的普通异常；任务域收口时多失败聚合成它。
- `Throwable.suppressed`：清理/过滤器替换时被替换的在飞异常进入新异常的抑制列表。
- 父任务自身失败时，子失败进入父异常的`suppressed`；父正常结束且多子失败时失败为`ExceptionGroup`（≥2），单子失败保持原样。
- 不含：异步因果回溯（0.17.5）、错误码（0.17.5+）、panic/sealed（0.17.11）。

## 2 决策

### D1 类与布局

- `Throwable`新增第4个字段`suppressed: List<Throwable>`（cell7）。字段次序固定：message/backtrace/cause/suppressed。const类。
  - `Cancelled.reason`由cell7移到cell9。
  - 所有构造器与`BuildNlangException`、`BuildCancelled`初始化cell7为**可用空List**；`INTR_Cancelled_Ctor`写reason到cell9。
  - 宿主从VM对象读字段的索引：message 0、cause 2、reason 3→4（`InterpreterImpl::ThrowTranslated`）。**C++ `nlang::Exception`自身布局不变**。
- 新增`const class ExceptionGroup : Exception`：
  - `public List<Exception> exceptions;`（cell9）
  - `public native ExceptionGroup(string message, List<Exception> exceptions, Throwable cause = null);`
  - 构造分支：cell1 message、cell3 可用空List backtrace、cell5 cause、cell7 空suppressed、cell9 exceptions；拒绝null/空exceptions（抛`Exception`）。
- 基础设施：`INTR_ExceptionGroup_Ctor`（追加新编号，并更新Intrinsics注释）、`BindingTable`的`ExceptionGroup/3`行、`VmExecutorIntrinsics`构造分支、`m_exceptionGroupClassIdx`缓存。
- `ExceptionGroup`是`Exception`子类：`catch (Exception)/(Throwable)`捕获，`catch (Cancelled)`不；用户可构造与`throw`。
- 宿主新增`class nlang::ExceptionGroup : public nlang::Exception`，`std::vector<std::string> inner() const`；`ThrowTranslated`在类名`ExceptionGroup`时**直接构造并抛出**该子类（不经按值返回的基类翻译，避免切片），`inner()`在翻译时快照每组`"Class: message"`。

### D2 任务域聚合

`FinishDrainedDomain`收集所有`failObserved==false`的子失败（按childId升序），然后：

1. 父`Failed`且`domainExcHeapIdx>0`：保留父异常；把收集项追加到父异常的`suppressed`；全部标记`failObserved`。
2. 父`Failed`且无异常对象：收集数≥2→建组并作为父失败；==1→采用该子异常；==0→保持Failed(0)（仅致命路径）。采用的子项标记`failObserved`。
3. 父`Finished`：≥2→建组；==1→采用该子异常；==0→保持Finished。采用/入组的子项标记`failObserved`。
4. 父`Cancelled`：收集项追加到取消对象的`suppressed`并标记`failObserved`；取消终态不变。若取消对象缺失（未交付即收口），只标记观察、不聚合。
5. 组工厂由执行器注入调度器（`std::function<int32_t(const std::vector<std::pair<int,int32_t>>&)>`），在GIL内调用并按需取Container锁（GIL→Container合法）。工厂**不得抛异常**：失败时降级为第一个可用失败；仍无可用则保持原结局。
- 组消息`"<N> task(s) failed"`；组内顺序按childId。
- 只有未观察失败参与；join/get/failure观察过的不参与。
- 取消作为清理替换异常时按D3进入抑制列表。

### D3 清理与过滤器抑制

- `LinkReplacementJunction(newer, older)`保持cause链接，**同时**把`older`追加到`newer.suppressed`（按句柄去重）：
  - identity/双向包含守卫命中：既不链接也不追加（同一对象/环，不是替换）。
  - 链式替换不压平：E3←E2、E2←E1 → `E3.suppressed=[E2]`、`E2.suppressed=[E1]`；cause链保持E3→E2→E1。
  - 先写cause，再在Container锁内追加suppressed；两者由在飞异常栈帧根住。
- defer/finally展开与`when`过滤器抛异常都走该junction。
- 传播的异常仍是`newer`；`suppressed`只承载被替换者。`Cancelled`可作为任一侧（List<Throwable>）。

### D4 报告

- 新增`VmExecutor::FormatExceptionReport(int32_t heapIdx)`：首行`Class: message`；`ExceptionGroup`逐条`  - Class: message`；`Suppressed:`段列出**不在cause链上且未输出过**的抑制项（强制去重）；组内子项不递归展开cause/suppressed（0.17.5）。
- nvm的未捕获`NLangThrow`：取`heapIdx`调用该函数；非NLangThrow保持原样。
- 运行结束未观察失败报告复用同一函数。
- 宿主`nlang::ExceptionGroup::inner()`返回快照列表。

### D5 GC/ABI

- `suppressed`/`exceptions`由既有class字段表GC扫描自动追踪；聚合窗口内子异常由各子上下文的`failExcHeapIdx`根住（上下文在关停前不移除）。
- 宿主C++ `nlang::Exception`布局不变；新增`ExceptionGroup`子类；无C ABI变化。NCU无wire变化；VERSION→0.17.4。

### D6 状态与边界

- 允许组内嵌套组，不展开。
- `suppressed`是普通List字段：VM内部追加，用户可读取（读取语义同其他List字段）；用户修改会反映到后续报告，但不受支持。
- join/get重抛组对象本身；组内子异常不单独标记观察（整组一次）。
- 空组/null构造拒绝。

## 3 测试

- 布局：Throwable新字段、Cancelled.reason偏移、ExceptionGroup.exceptions、宿主reason索引；旧异常构造/backtrace/cause回归；空List→追加→GC窗口。
- 抑制：defer/finally/when替换；连续多次替换的顺序与每对象列表；cause+suppressed不重复报告；取消作为suppressed。
- 聚合：父Finished 2/3子失败→组（childId序）；单子失败→原异常；父Failed+子失败→父suppressed；父Cancelled+子失败→取消suppressed且只报父；无对象Failed回退；观察过的不参与；嵌套组；工厂降级；GC窗口。
- 报告：nvm未捕获组逐条；运行结束组；宿主`catch (const nlang::ExceptionGroup&)`与`inner()`；suppressed去重。
- 边界：空/null构造拒绝；catch(Exception)捕组；throw组；ASan多载体；0.17.3域矩阵回归。
- e2e：`conc_domain_multi_fail`、`exception_suppressed_cleanup`、`exception_group_throw`；既有stderr期望逐条审计。

## 4 文档/门禁

- 手册§8.2/§8.3/§10.5.2、embedding API；VERSION/CHANGELOG/SYNC_BASELINE；T1；T2留0.17.11。
- 完成后推送`dev`与`v0.17.4` annotated tag（source only）。

## 5 风险

- 字段插入是破坏性布局变更：硬编码偏移、宿主字段索引、构造器intrinsic、GC与类表同批改；布局测试先钉。
- 聚合工厂锁序（GIL→Container）与失败窗口GC；工厂不抛、降级。
- 报告格式变化影响既有e2e stderr，逐条审计。
- suppressed与cause双写：报告去重必须可靠。

## 6 评审记录

第一轮（2026-12-30）处置：补ExceptionGroup intrinsic/Binding/构造分支；BuildCancelled与Cancelled ctor布局（reason→cell9、suppressed cell7）；suppressed与cause并存、报告去重、链式不压平；宿主组翻译与inner快照；工厂不抛/降级；父Failed无对象、Cancelled父规则；FormatExceptionReport接入；junction锁/根化。

第二轮（2026-12-30）处置：D3/D4把报告去重写成强制要求；D2补Cancelled/Failed无对象的规范规则；宿主改为ThrowTranslated直接构造子类、inner快照；组构造器补cell3空backtrace；明确宿主C++布局不变仅VM字段索引变化；D6说明suppressed字段可写但不支持。

第三轮（2026-12-30）确认：上述条款均已在正文落地，无剩余Critical/Important。
