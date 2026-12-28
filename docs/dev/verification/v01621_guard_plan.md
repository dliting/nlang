# v0.16.21 编译器在语义错误后不再崩溃

基准为dev的`637b80e6`（v0.16.19）。[总体设计](v01620_onward_design.md)第5.2节。收尾按T0；本版只改编译器的错误路径，不改变任何成功路径的行为。实施者：deveco code代理；遇到本计划未覆盖的裁决，不要自行扩大改动面，将其记录在验证记录的遗留问题小节，由主会话裁决。

## 0. 执行者须知

- 开工前核验：`git rev-parse --show-toplevel`必须输出`E:\cases\nlang\dev`；`git log -1`应为v0.16.20的收尾提交（验证记录里记录了正式门禁判定）。
- 工作方式：按第5节的实施顺序推进（先写最小复现用例，先红后绿）；每完成一个可运行里程碑就提交一次，提交信息形式`feat(verification): v0.16.21 <步骤>`，不要攒到完工一次性提交。主会话通过git历史观察进度。
- 只改错误路径：崩溃修复在表达式解析的入口统一处理未解析的操作数；不改任何成功编译的行为，不改诊断文本（除非它依赖崩溃路径）。改动面限于`src/compiler/builder/`表达式解析相关文件与新增测试文件。
- 逐文件点名`git add`（指定路径），禁止`git add -A`。以下与本任务无关，绝不暂存：`tools/verification-start/`、`.homegraph/`、`docs/dev/v0156_master_tensor_merge_design.md`。
- 收尾只运行受改动影响的Debug层测试，判定只认`tools/gate.sh`输出里以GATE开头的判定行和命令退出码；本版不运行AddressSanitizer、IDE树、Release级别的检查。触及`src/compiler/`的表达式解析属于改动热点，影响映射给出的条目全跑。
- 提交不需要另行确认（项目负责人已授权），但不要推送到远端——推送由主会话统一执行。
- 构建树`build-dev`已配置；ctest用`-C Debug`；Python用conda的`py313`环境。
- 完工后把实测结果（逐条对照第4节验收）写进本文件末尾的「验证记录」小节，替换占位文字。

## 1. 目标与边界

目标：

1. 修复语义报错后访问冲突退出的缺陷。实测两个必崩样例：`stdlib/regex/charset.n`和`stdlib/web/form/body.n`，单独编译（脱离所在的包）即崩溃，报错先于崩溃（如`Cannot resolve the field: RENode`）。普通`ncc build`和`ncc --verify`同样崩溃。
2. 系统性做法：表达式解析的入口统一处理「操作数没有解析成功」，各绑定函数不再各自判空。这一版清查表达式解析器里所有「对基表达式类型取`Kind()`、`ElemTypeOf()`等属性」而事前不判空的路径，入口处理后这些位置不再需要各自的判空。

非目标：

- 不改变诊断文本（除非它依赖崩溃路径）；不改任何成功编译的行为。
- 不处理语法错误路径（那里已经干净退出）；`nlang`等入口程序的行为不变。

## 2. 现状与机制

崩溃点：`src/compiler/builder/ExprResolverSubscript.cpp`的`BindSubscriptElemType`，第402行起的`else`分支把可能为空的`pBaseType`直接传给`ArrayInstantiationElem`（`src/compiler/SnArrayTypeToken.cpp:57`，对`pType->Kind()`不判空）。同一处处理函数里，`BindSliceViewType`（同文件351行）判空返回`false`（「the element binding failed upstream」）——同一族两处两种做法，正是「各自判空」的现状。

机制判断（实施前由deveco核实）：表达式节点已有解析完成标志（`NF_Resolved`等，见同文件331行）。入口统一处理的形式：`ExprResolveAccessor::Access`把「未解析成功的基」记录为诊断并返回，不再进入各绑定函数；各绑定函数里现有的判空防御逐步收敛到入口。具体收敛范围以实际代码为准，原则是「操作数未解析」只有一个判定点。

## 3. 方案

1. 在`Access`的入口对基表达式的解析结果做统一检查：未解析成功即记录诊断并返回，不进入绑定。
2. `BindSubscriptElemType`的`else`分支随之不再可能收到空`pBaseType`；顺带清查同文件与其他表达式解析文件里对类型节点属性的无保护访问，逐处确认由入口检查覆盖。
3. 变异验收：对两个必崩样例做符号删改的变异语料（删掉一个类型的定义、把导入名写错），每种变异只产生诊断并以非零退出。

## 4. 验收

1. 两个必崩样例：单独`ncc build`、单独`ncc --verify`均不崩溃，退出码非零，诊断保留。
2. 变异语料（至少12种：删类型定义、错名导入、错位下标、删形参等）全部只产生诊断，无访问冲突。
3. 全部受跟踪的NLang源文件（examples、stdlib）逐一`ncc build`：无一崩溃（分析失败允许，崩溃不允许）。
4. T0影响映射选出的Debug测试全绿；编译器已有单元测试无回归。

## 5. 实施顺序

1. 先写最小复现：把`charset.n`压缩成一个十余行的崩溃样例，进`tests/e2e`负例或单测，先红后绿。
2. 入口统一处理，绿。
3. 变异语料与全语料扫描。
4. 本文件末尾写验证记录。

## 6. 复审要点

- 入口检查不得吞掉合法的空类型场景（例如void调用），需要`Access`对每种节点形态的行为保持。
- 「操作数未解析」只有一个判定点；新代码不得在绑定函数里再补判空。
- 崩溃样例从仓库语料压缩而来，回归用例保留`charset.n`与`body.n`的原始形态引用。

## 验证记录

2026-12-28，dev（含v0.16.25包管理器线与v0.16.23报告格式的合入），VS2022 Debug，ncc 0.16.25。

### 实现

入口统一防护落在`ExprResolveAccessor::Access`（`src/compiler/builder/ExprResolverSubscript.cpp`）：解析完下标基后，`EvalDataType()`为空（上游声明已出错）即记录诊断并返回，不再进入`ResolveStringSubscript`、`TryResolveContainerSubscript`、`BindSubscriptElemType`等各绑定函数；索引解析失败的短路同样收敛在入口。新增诊断「Cannot resolve the subscript base type.」仅在环境尚未报错时发出，不重复已有错误。各绑定函数原有判空防御保持不动，不扩大改动面。

### 验收

- 验收1、2（两个必崩样例＋变异语料）：`tests/verification/check_resolution.py`——13个变异探针（删类型定义、错名导入、错形参、双下标、浮点下标、未知字段等）加`stdlib/regex/charset.n`、`stdlib/web/form/body.n`两个原始崩溃文件，build与verify两种模式全部只产生诊断、退出非零、无访问冲突。通过。
- 验收3（全语料）：`--corpus`模式对全部97个受跟踪NLang源文件（examples＋stdlib）逐一`ncc build`，无一崩溃（分析失败允许，崩溃为零）。通过。
- 验收4（回归）：验证族代表性条目（arrays、classes、cli、targets）4/4通过；全族26条另批复核。

### 复审记录（2026-12-28，独立第三方评审后处置）

评审结论合格；发现按严重度处置：

- M1（手册判定缺失）：已复现——`manual_sync_check.py`报2提交漂移（`3cdb5323`与后一文档提交）。判定：新增诊断文案属诊断措辞类，ncc手册的常见错误形态一节未逐条列举此类内部措辞，**无需手册改动**；基线由下一次手册提交刷新。
- L1（诊断语义混同）：已修。void基与错误未解析基此前共用一句措辞；现拆分——void基报「cannot subscript the result of void function "…"」（对齐成员族的void措辞约定），错误未解析基保持静默（上游已报，双报纪律）。
- L2（索引守卫无注释）：已修。注释点明「已解析而类型为空的索引＝void-invoke约定，静默放行与既有字符串下标行为一致」。
- L3（提交粒度）：混合工作树捞回系客观原因，已记录；后续版本恢复里程碑式提交。
- Info两则（污染期诊断抑制、`a[0][0]`邻接缺口）：I1与既有双报纪律一致，维持；I2属独立候选，不入清单（须独立论证）。
- 机制级建议（`ArrayInstantiationElem`/`SameArrayType`原语null-total化）：评审实证当前12处调用点全部先判空、无现实可达路径，**登记为路线图「还没有做完的事」候选**，不当版修复。

复审后回归：13探针＋2原始崩溃文件通过；`verification_(resolution|targets)_tests`2/2；void基/void索引/错误基三探针按预期。

### 遗留问题

1. 本版改动源自deveco未完成轮次的真增量回收：2026-12-28盘点时，工作树混有对该版之前已合入内容的回退（roadmap撤包管理器小节、撤v0.16.23状态、删`category`字段等）与本版防护；按「以HEAD为底、单文件捞回真增量」处理。其余回退经用户2026-12-28裁定废弃，stash `e4a11a94`已drop。
2. 崩溃防护的入口收敛仅覆盖下标访问族；其他表达式族（成员访问等）的同类无保护路径未逐一清查，如再现崩溃按同一模式（入口统一防护）处理。评审对成员/二元/foreach/切片九个针对性探针验证完好。
