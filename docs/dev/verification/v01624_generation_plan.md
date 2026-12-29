# v0.16.24 生成证明义务不中途停止，与全仓库统计工具

基准为dev的`637b80e6`（v0.16.19）。[总体设计](v01620_onward_design.md)第5.2节与第3节第3条。本版由主会话实现（改动验证器的生成核心）。

## 1. 目标与边界

目标：

1. 生成证明义务时遇到不认识的写法不再中止：记一条未支持诊断（带类别标识、写法、位置），放弃该写法可能改变的变量的已知信息，继续生成。
2. 依赖未知信息的义务记为无法判定（`Unknown`，原因注明），不依赖的照常判定；函数结论按规则表为「未能检查完」（有`Failed`时仍为有缺陷，缺陷优先）。
3. 统计工具一条命令对仓库语料逐个函数报告结论，列出每个函数里全部未支持的写法。「哪些写法算未支持」只有一个出处：生成器的分派表。

非目标：

- 不新增可推理的写法（那是第二批的事）；不改变已支持写法的推理结果。
- 不改求解方式（仍是每义务一进程，第二批改）。

## 2. 设计决定

0. **机制勘察（2026-12-28对HEAD实测）**：中止点唯一咽喉＝`BuildPlan`（`src/compiler/verification/MutexWriters.inc:44`的catch把`Diagnostic`填进`plan.error`）；`Diagnostic`已带`category`（默认`unsupported_construct`，`include/nlang/compiler/Verification.h:67`），v0.16.23已通输出面；`Encoding.cpp:107`见`plan.error`整体抛`Unsupported`——本版要把这个整体抛改成「前置义务照常求解、后置义务记Unknown」；`ContractPair`基线路径（`Verification.cpp:445`）catch同形。改造集中在三处，无需动`Reject`的每个调用点。
1. **中止改继续**：`src/compiler/verification/`里`[[noreturn]] Reject`改为可恢复形式：记诊断、把当前`State`置为「受污染」、表达式求值返回一个新的不受约束符号。`Solver::Verify`不再因`plan.error`整体返回；`plan.error`退役。
2. **污染的传播**：受污染的`State`继续走后续语句；此后`GoalAt`产生的义务标记为受污染，不送求解器，直接记`Unknown`（原因「依赖未支持写法之后的未知状态」）。已不受污染路径（如未支持之前的分支）的义务照常求解。受污染不回退：一旦状态被污染，该路径后续义务全部无法判定（保守，符合总体设计第3节第3条）。
3. **放弃已知信息**：未支持写法处，当前函数作用域内的局部变量、接收者字段、数组元素事实全部转为不受约束的新符号；路径条件保留。「取任何值，而不是取默认值」落实为：新符号出现在`values`里时标记`"unknown"`。
4. **「不放弃已知信息」的风险面**：污染前生成的义务保持原结论；污染只向前传播。固定样本逐条对照是唯一的回归网。
5. **统计工具**：`tools/verification_census.py`。用v0.16.23的标识从`ncc --verification-index`取得本次编译的全部函数，生成临时策略文件逐文件运行（在临时目录，不写仓库），聚合输出JSON与终端摘要；参数固定（`--timeout-ms 5000`、Debug或Release二进制显式传入）。原始JSON可复现：含工具指纹、语料指纹。
6. **类别标识**：未支持诊断的`category`复用v0.16.23的登记；分派表每一条未支持路径都有唯一标识，统计工具按它聚合。

## 3. 验收

1. 总体设计例4的`probe`：报告含`assertion Failed`（反例`a = -1`）、`nonzero_divisor Failed`（反例`b = 0`）、`statement Unsupported`（位置第4行），函数结论「有缺陷（另有1处未支持）」。
2. 负对照一：未支持写法之前的断言为假时仍报`Failed`（不被污染吞掉）。
3. 负对照二：未支持写法之后的断言既不报`Failed`也不报`Verified`，记`Unknown`且不产生误导性反例。
4. 固定样本（`tests/verification`各脚本依赖的既有样例）逐条结论与v0.16.23一致；新出现的义务只是此前被吞掉的部分。
5. 统计工具一条命令对examples与stdlib输出可复现报告；对照基线：未支持比例与2026-12-25普查同口径可比较（函数首处未支持数）。
6. **T2收尾**（用户裁定本版跑发布级检查）：ASan全套、IDE树全量ctest、全量e2e、慢测试、文档各腿、Release构建与Release e2e，多树可并行、e2e串行；任一红则整批作废重扫。

## 4. 实施顺序

1. 先写验收1至3的用例（`check_reports.py`或新`check_generation.py`），先红。
2. `Reject`改造与污染传播，绿。
3. 固定样本对照批跑，处理差异。
4. 统计工具，与2026-12-25普查数字对照。
5. T2收尾。
6. 验证记录。

## 5. 复审要点

- 污染必须不彻底不可靠：任何「放弃已知信息」遗漏（旧符号版本残留）会把不可靠结论当已证明；复审沿`State`的每个字段核对污染时是否全部失效。
- 受污染义务不送求解器：出现「污染后仍`Verified`」即为缺陷。
- `plan.error`退役后，`VerifyCommand`、NIDE、Python工具不得再读该字段。
- 统计工具不另建「什么算未支持」的清单。

## 验证记录

2026-12-29，dev，VS2022 Debug，ncc 0.16.26（v0.16.24实现），Z3 5.5.0，Python 3.13。开工前`git rev-parse --show-toplevel`输出`E:/cases/nlang/dev`；HEAD含v0.16.20收尾提交之后的验证线提交。

### 实现

- `Reject`仍在表达式或语句内部抛出，但入口统一接住：`Read`把未解析操作数记为`expression`诊断并返回新的不受约束符号；`Block`把语句失败记为`statement`诊断并以污染前的状态继续；`Run`接住函数级失败。`State.tainted`沿路径向前传播，`GoalAt`/`Arithmetic`给之后的义务打`tainted`标记。
- `Solver::Verify`不把受污染义务送求解器，直接记`Unknown`（原因「depends on unsupported construct」）；污染前生成的义务照常求解。入口`Unknown`时跳过可行域查询。`plan.error`从`ProofPlan`退役，改为`diagnostics`与`entryUnknown`；`Encoding`、`VerifyCommand`、`ContractAudit`、`CaptureBaseline`/`ExtractContracts`同步改写。
- 诊断自带`property`（`statement`/`expression`/`function`）与既有`category`；报告按`function`→`checks`列出。`VerifyCommand`在`ReportFunction`末尾追加诊断行；`VerifySelected`的「no proof obligations」判定改为看`diagnostics`而非`plan.error`。
- 互斥写入审计：子方法出现「unprotected field write」时，读取方法的持锁稳定性假设撤销，`heldMutex`/`protectedFields`清空，受污染义务记`Unknown`；`check_mutex`的「隐藏未加锁写入者」用例恢复通过。
- 新增`tests/verification/check_generation.py`与`verification_generation_tests`；新增`tools/verification_census.py`。

### 验收

1. 例4的`probe`：`assertion Failed`（`a = -1`，第2行）、`nonzero_divisor Failed`（`b = 0`，第3行）、`statement Unsupported`（第4行）；函数结论`defective`；`totals.Unsupported = 1`。`check_generation.py`通过。
2. 负对照一（未支持之前的断言）：`assertion Failed`保留，未支持语句单列，结论`defective`。通过。
3. 负对照二（未支持之后的断言）：`assertion Unknown`，无`values`，结论`incomplete`，无`Failed`。通过。
4. 固定样本：全族`verification_.*_tests`与`contracts_checker_offline`共29条，最终29/29通过，总耗时677.96秒。首轮出现的3处差异均为旧期望把「整体中止」当作入口未支持：`untrusted-io`改为入口Feasible＋`expression Unsupported`＋`normal_return Unknown`；`project-0`的`top`同样保留入口并新增`expression Unsupported`/`normal_return Unknown`；pilot的`stdlib_io`目标改为`expression Unsupported`。`verification_samples.py`与`verification_pilot.py`已按新报告更新；`check_audit`、`check_pilot`、`check_mutex`通过。
5. 普查：`python tools/verification_census.py --ncc <ncc> --z3 <z3> --output new.json`，97个源文件、75个标量返回的自由函数；69个有首处未支持，6个没有证明义务，14个单文件分析失败，0个崩溃，0个缺失；未支持比例0.92。首处未支持类别（稳定标识）：`unbound_scalar` 42、`unsupported_construct` 25、`unsupported_statement` 2。与2026-12-25基线（72个函数、62个未支持、比例0.861、6个无义务、3个分析失败、1个缺失）相比，函数数增加3、未支持增加7；原因是2026-12-29的语料已含v0.16.21至v0.16.25的提交，且本版不再在第一处未支持处中止。统计口径相同（标量返回的自由函数、每函数第一处）。
6. T2发布级门禁（ASan全套、IDE树全量ctest、全量e2e、慢测试、文档腿、Release构建与Release e2e）未在本轮执行；本记录只报告Debug T0与普查结果。按计划留到版本收口，由主会话在对应树上统一跑并作废重扫。

### 复审与遗留

- 普查的标量返回过滤与2026-12-25同口径；类方法与构造函数（索引`body`为null）不在逐函数普查里，它们属于类不变量路径，需另用类级策略检查。14个分析失败均为单文件缺少同目录依赖或既有字段解析失败，不计崩溃。
- `MutexWriters.inc`的增量构建依赖：修改`.inc`后MSBuild未重编`Verification.cpp`，本轮用touch强制重编才验证到修复。建议把该`.inc`显式加入编译目标的源列表或在门禁里做受影响目标的全量重编；否则增量构建可能带旧对象。
- 受污染义务的`Unknown`原因统一为「depends on unsupported construct」；未使用更细的分类。`plan.error`退役改变了`ProofPlan`的公共字段，外部消费者已全部改读`diagnostics`/`entryUnknown`。
- `verification_census.py`的原始JSON含工具指纹、语料指纹、逐文件诊断与结论，可复现；报告只允许新建。
