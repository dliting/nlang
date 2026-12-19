# master并入dev：双线合并设计（v0.13.24，2026-12-19立档冻结；三轮独立评审收敛：首轮1 High＋9 Medium、二轮1 Medium＋3 Low全部落笔，第三轮修正面复核PASS）

## 一、性质与完成判据

master线自合并基`8ba8a9e6`（dev线合并提交`44200c0b`的第二父，v0.13.19约束批中段的e2e钉点）以来的62条提交并入dev线：v0.13.19批收尾尾段（版本stamp与手册批`ea108283`、wire版本下限钉`3d958042`、roadmap采共享台账两笔）、v0.13.20方法级类型参数全量（2026-12-17交付）、v0.13.21用户定义泛型struct＋约束面打磨批全量（2026-12-19交付）。合并版本定为**v0.13.24**（用户裁定，接续两线已交付的0.13.23）。dev线自合并基以来的145条提交（v0.13.18 stdlib拆包、v0.13.22调试位置、v0.13.23异常面及台账重组）为在岸内容，不重发不占号。

本spec预演数字钉锚：origin/master@`93e9bf4c`、dev@`1bcd26bc`（2026-12-19晨fetch）。master线无v0.13.21 tag、分支仍可前进：执行日先fetch重跑预演；若master前进，新增提交按用户指令（「github上master推送的所有修改」）一并并入，逐新增提交按本spec原则补裁决后更新计划层hunk表。

完成判据：合并工作树通过T0影响映射Debug层门禁＋停靠层（编译器/VM/文法/序列化全动，defer、异常、GC族皆在影响面）；制品NCU格式统一为合并后单值v2.36；VERSION/CHANGELOG双文/手册/roadmap同步到v0.13.24；双线全部提交零静默丢失（按方向特定验收）。合并批只落本地提交；推送与打tag待用户单独授权（§七）。

## 二、合并前置与裁决原则

- 预演基实测（`git merge-tree 8ba8a9e6 origin/master dev`，钉锚见§一，非估计）：66个双侧共改文件，其中**36个**带真实文本冲突（**67个hunk**）；真modify/delete冲突仅**1组**（master把`StatementResolverSwitchTry.cpp`改名拆出、dev同文件改它——真merge的rename检测〔R066，已实测〕会把旧文件并入新`StatementResolverSwitch.cpp`）；其余删除均为单侧干净动作随侧携带：dev删Disassembler三头件（`Calls.h`/`Prim.h`/`Walk.cpp`）与`xacc_fn_private`三件（改名拆为`_qualified`/`_unqualified`，master对旧路径无改动已核实）、master删`err_catch_generic_type.n`（被`err_catch_bare_type_param.n`取代）。冲突hunk分布：`test_nculoader.cpp`8、`28-ncu`手册章中英11（6＋5）、`Disassembler.cpp`3＋`DisassemblerCalls.cpp`3、`CompiledModuleRecords.h`3、CHANGELOG双文6（3＋3）、`ModuleSaverRecordsFuncs.cpp`2、`EmitStmtTry.cpp`2、`test_vm.cpp`/`test_nculinker.cpp`/`roadmap.md`各2、其余23文件单发（NcuLinker三件、`ModuleLoaderRecords`、文法、`BytecodeOps`/`Strides`、三个VM文件〔`CallFrame.h`、`VmExecutorFrames.cpp`、`VmExecutorOps.cpp`〕、手册四个index、SYNC_BASELINE、VERSION、门禁三件等）。本节数字是2026-12-19钉锚时点的读数，仅作方法记录；执行日以fetch重演为准，dev侧自`1bcd26bc`后的新提交一并计入。
- 每个冲突hunk的裁决以合并基`8ba8a9e6`的三方归属为准（`git merge-file --diff3`重建），不用两侧表面文本猜归属；git报干净的文件同样过**第二类静默丢失扫描**（合并批验收腿，方向特定），最少点名清单：两侧各新增的同符号翻译单元（§三.C2的链接碰撞是本类代表）、干净双侧共改的重头语义面（`VmExecutor.h`、`VmBackend.h`、`ExprResolver.h`、`ExprResolverMemberFields.cpp`——两侧改动正交时git自动并收，须逐处核语义无遮蔽）、`BytecodeOps`/`BytecodeStrides`/`OpCodeTable`对两侧新枚举的一致性、families清单、`gate_time_reference.txt`行集、`allowlist.json`、CMake的TU清单与stdlib拷贝清单（configure期快照）、`gate_python`解析器站点全集、手册index交叉引用、roadmap整文件节序。
- 面裁决总则：语言语义冲突以**两版spec**为准绳（`generic_method_type_params_design.md`、`generic_struct_design.md`、`exception_improvements_v01323_design.md`）；dev线在岸语义不让步，但master线已交付的用户可见语言面（v0.13.20/21全部承载项）一条不丢——「dev不让步」不得消解成静默删master特性（catch实例化解禁即此类，见C2/C3）；共享台账条目级择新，不整段覆盖。
- 并入范围先跑泄漏扫描（docs/superpowers、会话产物等不入库，既定惯例）。

## 三、冲突面（按预演实测归类）

**A. 制品格式（NCU）**——两线格式号撞车两次：dev的v2.34=defer/catch filter记录、v2.35=函数行号表；master的v2.34=ownDesc通道（函数记录的method-own表＋try块行携catch实例化描述符行）、v2.35=struct布局通道＋模板struct行＋约束列表。两侧从同一v2.33各自独立递增，同号两义互不兼容。**裁决：合并制品一刀切升v2.36**，承载两侧全部编码增量——行号表、defer/filter记录、ownDesc调用通道与method-own表、try块行实例化描述符行、struct布局通道、模板struct行、约束合取列表；制品不向下兼容为既定原则，v2.34/v2.35作为两线分支内格式号封存进git史。改动文件：`CompiledModuleRecords.h`（`TryBlock`行与函数记录的wire结构宿主）、`NcuLinkerRecords/Remap`、`ModuleSaver/LoaderRecords`、`CompiledModule`格式常量（`NCU_FORMAT_MINOR`单点）、`28-ncu`手册章按2.36统一改；`CompiledModule.h`格式史注记两侧合流按序重写，代码注释中「v2.34/v2.35 bump」字面引用（`BytecodeOps.h`等处）列入注释清扫面一并改。master侧版本下限钉（`3d958042`）为相对常量断言，与2.36兼容（已核实）。
**B. opcode枚举**——master尾插`OP_Default_T`、`OP_CheckLiteralDomain`、`OP_BitAnd/Xor/Or/Not_T`（6枚）；dev删`OP_DebugInfo`、尾插`OP_DeferPush/BlockEnter/BlockExit/Done`、`OP_FilterResult`（5枚）。**裁决：并集保留，`OP_DebugInfo`删除随dev，尾插两组按master组在前、dev组在后的单一序定死**（base 125枚——枚举声明、名字表125条〔`static_assert`对`OP_Count`钉死〕、strides组对125个opcode各恰提及一次（另有一处`OP_Count`哨兵引用），三路闭合；并集=125−1＋11=**135枚**）；strides表、`OpCodeTable`、Disassembler打印面按合并后枚举重核。调用族操作数扩展共三处：`OP_CallStatic`第四操作数ownDescIdx、`OP_CallMethodDirect`第三操作数ownDescIdx（bound直调，接收者填owner语境）、`OP_CallMethod`按名调用第三操作数ownDescIdx——与dev的调用帧改动在同一函数面，逐hunk按spec融合。
**C. Disassembler重构交叠**——dev线把反汇编重构为`DisassemblerTable.h`＋`DisassemblerPrinters.h`，删除旧件`DisassemblerCalls.h`/`DisassemblerPrim.h`/`DisassemblerWalk.cpp`（`Calls.cpp`/`Prim.cpp`留作printer宿主）；master同期改过`DisassemblerCalls.cpp`/`Prim.cpp`（v0.13.20/21的own操作数打印行＋`RTK_TypeParam`名）。**裁决：dev架构为底座，master侧增量（三处own=打印、一处RTK名）按合并后语义迁入新架构**，旧头三件维持删除。
**C2. 语句解析器文件拓扑交叠（唯一modify/delete）**——合并基的`StatementResolverSwitchTry.cpp`：master删除它并rename拆出`StatementResolverSwitch.cpp`（switch/case＋微修）＋新增`StatementResolverTry.cpp`（try/catch/throw）；dev保留该文件但把try/catch/throw/defer半区迁入自建新文件`StatementResolverException.cpp`（v0.13.23的备选臂`GateCatchTypeArms`、死臂检查`CheckCatchDeadArms`、`RegisterCatchVariable`、`Access(SnDeferStmt)`）。**危险机制：两侧的新文件同时定义`Access(SnTryStmt)`/`Access(SnCatchClause)`/`Access(SnThrowStmt)`——双侧各自新增git不报冲突，原样双收即同名成员函数双定义、链接即断**，本组列入第二类静默丢失扫描必查。**裁决：真merge的rename检测把dev对旧文件的改动并入`StatementResolverSwitch.cpp`（两侧都删了try半区，switch侧微修保留）；try/catch/throw/defer取dev的`StatementResolverException.cpp`为唯一家；master`StatementResolverTry.cpp`废弃不入树**，其中`ArgTreeHasOpenLeaf`＋闭合实例化catch解禁（d9b69e3d，v0.13.20的D-8裁定）作为语义增量迁入dev文件。`RejectGenericCatchType`语义冲突（master放行闭合实例化、dev全拒）的裁决依据是dev线自己roadmap的v0.13.23条目「P1-4（catch按实例化区分解禁）由v0.13.20（五）承载」——合并树采master语义：闭合实例化放行、bare type parameter与open leaf拒绝；master两臂诊断文案按dev按臂报告结构改写。旧`StatementResolverSwitchTry.cpp`两侧路径都终结。
**C3. try/catch语义融合（最重语义面，两侧spec交叠）**——`EmitStmtTry.cpp`（2 hunk）、`VmExecutorFrames.cpp`、`VmExecutorOps.cpp`、`CallFrame.h`（各1 hunk）四处冲突同源：master的实例化身份匹配（`excClassIdx`＋`excDescRowIdx`标量对）×dev的过滤器/备选（`typeRows`向量＋`filterPc`＋按臂pending状态）。tryBlocks行**形状**是真设计决定。**裁决：dev逐臂结构为底座**——catch子句的臂向量（v2.34的typeIndices行）保留，master的实例化描述符行折入每臂（每臂携自己的classIdx＋descRowIdx身份），`filterPc`随行保留；分派循环按臂先做实例化身份匹配、再做过滤器（dev的每异常×每子句至多一次语义不变），LCA绑定沿dev。发射面（EmitStmtTry）与帧状态（CallFrame）同批融合。诊断取master两臂新句、按dev按臂报告改写。哨兵不新造：非泛型臂沿master的`kNoInstDescriptor`（0xFFFF）现值，catch-all沿dev的`kCatchAllTypeRow`现值——两哨兵各归其位，不引入第三种记号（具体编码属实施计划层）。
**D. 文法**（`nlang.y`，master+325行、dev+124行）——master的约束列表`&`、enum入ordered、泛型struct声明段；dev的defer/when、裸try块`WrapBodyParagraph`、catch备选`A | B`。两侧改动产生式段不同，预演仅1个冲突hunk；按产生式融合后**全量重跑bison，冲突数对表**（0.13.17先例：融合文法须实数钉死）。两线现行台账基线：dev 74 s/r＋38 r/r（2026-12-12重测）、master 74 s/r＋51 r/r（2026-12-18重测）、合并基＝74/38——融合文法按实测定新台账条目并逐冲突态`-v`审计归因，两侧冲突族全部保留在册。
**E. 版本与台账**——VERSION取0.13.24；CHANGELOG双文成序律＝**交付日期倒序**（现行文件即此序，非新发明：[0.13.22]〔12-18〕居[0.13.23]〔12-14〕之上系收口时序既态；同日之内后stamp者居上——[0.13.24]〔12-19合并stamp〕置[0.13.21]〔12-19〕之上即此律），终序：[0.13.24]、[0.13.21]、[0.13.22]、[0.13.20]、[0.13.23]、[0.13.18]、[0.13.19]顺列；[0.13.19]节**取master侧**（0.13.21清偿批回填了关系四臂句，dev侧无此回填）。[0.13.24]节语言面承载master全部用户可见项：泛型方法、泛型struct、约束面四项（合取列表、字面量混合、诊断锚定、enum入ordered）、catch闭合实例化匹配、`default(T)`、用户泛型lambda注解。台账叙述注意区分：dev历史`42c2ac27`曾短暂以0.13.24编号行号表交付、同日`56c79a4a`修正为0.13.22，与本合并版号撞形无关。roadmap条目级择新：v0.13.20/21取master现值并按交付事实收口（master侧条目仍写「spec冻结」态）、v0.13.22/23与0.14.x节取dev现值；roadmap为三线共享单文件，master与tensor-simd工作树的副本随各自同步时点更新，不属本合并批动作。
**F. 手册**——双侧共改文件12个（02-grammar、declarations、08-exceptions、28-ncu、specification index、known-limitations，中英各六）＋SYNC_BASELINE，逐文件按面并集融合；另有master单侧改动的手册面随侧并入（§4.12族——generics.md的泛型struct/方法类型参数节、struct.md），dev单侧改动面随dev在岸。master手册无新章无重排，全部为既有章修订；§4.12.14泛型struct、约束列表、方法类型参数为master新增面，§8.9/§10.9/defer章为dev在岸面。28-ncu按v2.36重写。SYNC_BASELINE冲突hunk取dev值（`e8d6fb40`，先例口径），本批按`manual_sync_check.py`对两线用户可见变更逐提交判定后统一体现在本次编辑并重刷基线。
**G. 测试与门禁设施**——families清单（36/66/69）、`gate_time_reference.txt`、`allowlist.json`、`gate_tier.sh`、`gate_selftest.sh`双侧各加行，取并集后按合并实测重标定（计时行新增条目按record --from-junit配方补）；`tests/CMakeLists.txt`与三个`src/*/CMakeLists.txt`并集（master新拆TU＋dev新拆TU共存）；master新e2e语料（err_gen_*族＋err_catch_bare_type_param）与dev新语料（dbg_pos_*族）全收。门禁解释器解析分叉同批统一：master抽了`tools/gate_python.sh`共享解析器（override变量名`NLANG_GATE_PY`），dev走`NLANG_GATE_PYTHON`环境变量——两线其余全部站点（CMake、计时键、selftest、sandbox）本来就用`NLANG_GATE_PYTHON`。**裁决：采master的解析器架构（三级解析＋Windows形态输出），override变量名统一为`NLANG_GATE_PYTHON`**（单一名字，不向下兼容既定原则下不做双名桥接）。

## 四、版本号与收口

- `VERSION`→`0.13.24`；CHANGELOG[0.13.24]节记：master线v0.13.20/21并入dev的合并版，语言面承载见§三.E，制品NCU v2.36；宿主ABI不变（两线均`NLANG_HOST_ABI_VERSION 13u`，已核实）。
- 合并批只落本地提交；**推送与tag v0.13.24待用户单独授权**（推送留发布时点，既定纪律）。
- 门禁分层：合并冲突解收尾跑T0影响映射Debug层＋停靠层（本合并触及异常展开/defer链/序列化族，全部在内存风险族）；版本收口批（用户授权tag后执行）＝IDE树全量ctest＋Debug全量e2e＋慢测试腿＋手册五腿＋Release构建与Release e2e（终检兼制品生产），并附check-complete/孤儿ctest/超时项三扫。**全部腿树合并后重新configure再重建**（CTestTestfile、拷贝清单、TIMEOUT帽均为configure期快照；本次两侧各新增TU与ctest条目，是快照陷阱最高发场景）。
- ASan腿先复核后顶替：v0.13.22入坞实录的ASan欠账根因是本机当时配VS2019（AGENTS规定统一VS2022）；本合并面（异常展开＋defer链＋NCU序列化改写）恰是ASan最要紧的内存风险族——收口前先以VS2022重建asan腿验证能否治愈，治愈则正跑；不治才沿用build-dev顶替欠账并记录。

## 五、全面审核腿（用户指令）

合并冲突解完成后，对**本分支（dev线）引入的全部修改**——合并基以来dev侧145条提交的面与本次合并融合的结果——做第三方全面审核：架构＋代码质量双维（独立评审代理，非自我审查），覆盖v0.13.18/22/23三版交付面与合并融合点。发现项按循环完善流程处置：Medium及以上修复并回归门禁，Low/Info级修正后进入下一阶段。

## 六、执行顺序（详细设计留给实施计划）

1. 本spec循环完善（独立评审轮次到零新发现）→冻结。
2. 实施计划：67个冲突hunk逐hunk归属核对表（按§二三方重建法）、opcode并集序表、NCU 2.36编码清单（§三.A七项增量）、C2/C3语义迁移的逐臂核对表、CHANGELOG/roadmap/手册融合序、第二类静默丢失点名全表、门禁腿清单（含慢测试与IDE树收口批）。
3. 编码实施：工作树未提交面核查→fetch重演预演（master前进即补裁决）→泄漏扫描→`git merge origin/master`（无冲突文件自动合并）→逐hunk裁决→C2双新增防碰撞核对→第二类静默丢失扫描（双侧方向各一遍）→版本stamp与台账定稿→手册批→门禁（Debug层＋停靠层）→全面审核腿→本地提交。推送/tag/收口批在用户授权后执行。

## 七、待用户确认

- 推送与tag v0.13.24的授权时点（默认合并批本地落commit即止）。
- C3的tryBlocks行形状裁决（dev逐臂向量为底座、实例化描述符折入每臂）如无异议随spec冻结。
- master与tensor-simd工作树的roadmap副本同步时点（各自线的会话负责，本合并批不动它们的树）。
