# 泛型签名跨模块完整化与限定泛型拼写（v0.13.14）实施计划

状态：详细设计（2026-11-27制定）。依据概要设计`docs/dev/generic_signature_design.md`（f92f717d，第三轮勘正随31b96fb8入册）与M4根因备忘`temp/g14plan/M4_ROOTCAUSE.md`。事实底座：temp/g14plan/RESULTS.md（M族假象澄清＋公开形复测）、temp/g14_review/（评审探针）、temp/g13_probe/与temp/g13m_probe/（原始探针，判读须带撤回头）。计划评审走循环完善流程（第三方对抗评审到零Medium以上收敛），执行层为TDD任务分解。

**目标**：公开泛型类/接口跨模块导入不再中毒；implements边经线格式序列化；限定泛型拼写`lib.Pipe<int>`逐位落地；lambda实参进`func<T,T>`形参的两段式调用点推断；struct func字段直接调用的表示层修复（M4）。

**架构**：NCU v2.23→v2.24，TypeDesc新增两类实例化叶（RTK_GenericClassInst=27、RTK_GenericInterfaceInst=28），写侧路由实例化壳骑模板表行，读侧合成与源码同构的实例化类型表达式喂既有复制管线；implements边每边TypeDesc编码。文法逐位补「限定链＋类型实参」臂（plain-`'<'`与OT_TypeLt分位裁定）。推断改两段式：先绑T再代换进延迟实参目标。M4按备忘共享尾方案参数化修复。

**技术栈**：C++17/Flex/Bison（无新增依赖）；测试用真实编译与VM执行。

**Spec**：docs/dev/generic_signature_design.md。

## 任务总览与依赖

```
T1线格式基座 → T2写侧路由 → T3读侧合成+限定基解析(R4冒烟) → T4 implements边
T3 → T5文法逐位(D6递延论证)
T6 D7推断(独立)   T7 M4修复(独立)
T1..T4 → T8伪造wire判决形
全部 → T9验收面转正与回归钉 → T10手册与版本
```

T6与T7不依赖线格式族（L1b单模块症在推断层、M4症在发射器），与T1..T4并行无冲突；顺序执行时排在T5后避免插花改同批门禁。

## 全局约束

- 不向下兼容（全局裁定）：NCU_FORMAT_MINOR 23→24，装载侧地板同移，无迁移代码。
- 真实测试非mock：编译器真实编译`.n`、VM真实执行字节码；D5装置走真实产物＋字节手术，生产代码零测试钩子。
- 测试超时≤3min；新增ctest条目当任务内跑一次取得junit后用`tools/gate_time_check.py record`登记计时行并入`tests/gate_time_reference.txt`，不留手写TIMEOUT占位。
- 门禁：每任务收尾跑T0受影响族（影响映射未命中→保守回退Debug全量单测）；ASan/IDE树/全量e2e/手册五腿归收口批（T2门禁）一次做。任一门禁红＝该批全部结果作废重扫。
- 注释统一英文；术语标准化；magic number入常量；智能指针RAII；`nlang::`命名空间。
- 探词语料转正遵循密封布局（per-module staging、lib .ncu入imports/、入口.ncu与lib同目录、-I只指imports/，见temp/g14plan/RESULTS.md）。
- 提交：git add逐文件点名（CLAUDE.md、docs/superpowers/、temp/、.claude/本地独占untracked绝不add）；提交信息英文Conventional Commits，结尾`Co-Authored-By: Claude Code <noreply@anthropic.com>`。
- M4族与缺陷7①族的验收一律带运行输出断言：编译通过≠健康（spec R5）。
- 手册同步是任务完成定义的一部分：T10前先跑`tools/manual_sync_check.py`，基线以来每个提交逐个判定入册，提交手册后`--update`刷新基线。

## 评审重点（本计划测试未覆盖、最可能咬人的输入类）

1. **嵌套两层实例化的跨模块往返**（`Box<Wrapper<int>>`作字段/形参/返回）：深度帽逐层吃深度、读侧递归合成，若写侧新臂漏镜像帽或读侧递归无保护即在该深度爆。验收语料落位：嵌套两层跨模块语料（T3-S5）＋深度帽行为测试（T2-S3编译语料，帽上降级断言）。
2. **消费侧自有同名模板与导入模板并存**（消费方自声明`Box<T>`同时导入`lib.Box`）：限定基解析若漏模块锚定会误绑本地模板。防误绑钉在T3。
3. **T完全不可推断形**（`runTwice((x)->x+1, (y)->y*2)`全部实参为lambda且无显式实参）：两段推断第一段零来源，必须落「不可推断」明确诊断而非lambda缺期望类型的级联噪声（spec D7/评审Low-9）。诊断钉在T6。
4. **M4修复面的捕获/提升字段不变量**：裸形`EmitDelegateCalleeLoad`对NF_Promoted/NF_Ref捕获有显式拒绝，struct共享尾不得绕开该契约；`this.h(14)`（结构体构造体内）与`w.p.h(14)`链式接收者两形必须随修复自动可达。覆盖钉在T7。
5. **推断与显式实参、默认参数混用**（`runTwice<int>((x)->x+1, 20)`与带默认参数的泛型函数）：两段推断与既有单段路径、绑定实参通道的交互。回归面i1b/pgenfn＋新增混用形在T6。

## Task 1：线格式基座（D1编码/D1b校验/D4版本/R3落值/VM消费面承接）

**文件**：
- 改：`include/nlang/runtime/RuntimeTypeCodes.h`（26行RTK_ByrefBase块后）
- 改：`include/nlang/core/CompiledModule.h:197`（NCU_FORMAT_MINOR）
- 改：`include/nlang/core/TypeDesc.h`（wire-form文档块:57-75）
- 改：`src/core/TypeDesc.cpp`（AppendTypeDescBytes/解析双臂）
- 改：`src/core/TypeDescIndices.cpp`（ValidateTypeDescIndices:15/RemapTypeDesc:44）
- 改：`src/core/ModuleLoader.cpp:142-173`（静态字段desc校验臂）
- 改：`src/vm/VmExecutorGCRoots.cpp:142-151`（MarkStaticSlotRoots白名单加27/28两臂——评审C-1：新kind的VM运行时消费面）
- 改：`src/vm/VmExecutorDebug.cpp:33`、`src/vm/VmExecutorDebugStatics.cpp:95`（debug kind-name与FormatDebugStaticCell加27/28显示臂，heap域渲染同RTK_Class）
- 测：`tests/test_vm/test_generic_descriptor.cpp`（roundtrip）、`tests/test_vm/test_nculoader.cpp`（校验臂）

**设计**：
- VM运行时消费面承接（评审C-1，亲核证据链）：`MarkStaticSlotRoots`（VmExecutorGCRoots.cpp:142-151）对静态槽desc的kind按白名单路由GC root标记，27/28不加臂则miss即`continue`——静态槽持有的堆引用永不被root标记，GC churn下被静态字段引用的实例被sweep→悬垂堆索引→静默错值/崩溃。受击机制：`BuildStaticFieldTypeDescs`（RegisterClass.cpp:144-152）用同一个BuildTypeDesc结果填`staticSlots[i].type`（VM消费）与`cc.staticFields[si].type`（装载侧消费面——今日无校验，T1-S4补循环后方成校验面，评审I2-1措辞勘正）——今天`static Box<int>`实例化fall through落RTK_Class（TypeDescBuild.cpp:200）root正常，T2改落27后同程序即失标，属「现有健康面被静默破坏」（spec R5最高危族）；接口族28同理击中接口常量槽（RegisterInterfaces.cpp:105同形态入staticSlots）。修法＝白名单加27/28两臂（与RTK_Interface臂同注释族，v0.13.9 Task 12 D14先例）；debug显示两处顺带（VmExecutorDebug.cpp:33 kind-name、VmExecutorDebugStatics.cpp:95 FormatDebugStaticCell heap渲染臂）。消费面扫掠边界（亲核）：数组元素行elemKind走RuntimeTypeKind擦除分类（Types.cpp:26，实例化落RTK_Class），27/28不流入arrays行——VmExecutorGCMarks.cpp:165容差族无需扩；VmExecutor.cpp:188预分配只对RTK_Struct，安全；装箱分派/HostBridge字段走runtime record kind非desc kind，不受击。验收钉在T2（静态泛型字段＋churn语料）。
- 值表（R3已亲核：20..26占用、27/28空闲、0xFB起哨兵块）：`RTK_GenericClassInst = 27`（类族实例化叶，锚定模板类表行）、`RTK_GenericInterfaceInst = 28`（接口族实例化叶，锚定模板接口表行）。独立双值裁定依据：本文件族区分惯例即独立值（RTK_Class=4/RTK_Interface=25、RTK_Byref=22/RTK_ByrefCell=24先例），叶自描述免族判别字节，读写双侧switch臂与既有两族平行。不采用单值＋族判别位形态（每叶多一字节且非本文件惯例）。
- wire形态：`u8 kind; u16 模板表行索引; u8 实参数; N个嵌套实参TypeDesc`（N＝u8实参数字节；不查表推N——ParseOne是纯wire层函数无模块表上下文，且装载时序函数记录先于类/接口表读入（ModuleLoader.cpp:131-136），解析时无行arity可查。显式count字节与RTK_Func的paramCount先例同构（TypeDesc.cpp:32），保持TypeDesc语法长度自明）。N与模板行arity的一致性校验落T3合成臂（模板行typeParamNames在手，不一致照上游构造bug throw；ValidateTypeDescIndices只收counts查不了行arity）——其语义伪造形「模板arity不匹配」按spec D5/T8归可选不计判决必配；N超255时append臂报清晰上限诊断而非写N mod 256的难懂trailing拒绝（模板行typeParamCount是u16〔ModuleSaverRecordsClasses.cpp:153-156〕而wire实参数是u8，255以上模板必撞；kMaxParamDescCount上限先例同型〔ModuleLoaderRecords.cpp:242〕，RTK_Func的u8 paramCount同形，评审I3-2）；ValidateTypeDescIndices两族臂只校验行索引越界。行索引语义随kind自明（类族指classes表、接口族指interfaces表）。
- D2序数语义（spec将定序裁定下放本计划）：RTK_TypeParam叶的typeParamOrdinal＝该叶所属模板声明行内的类型参数序（typeParamNames下标），两侧同源——写侧取声明AST序，读侧以模板行typeParamNames定长为准重建叶名。嵌套实例化中的开放T叶（如`class C<T> implements Wrapper<T>`边里的T）ordinal指向外层行自己的参数序。T1 roundtrip测试用「实例化实参含TypeParam叶」形钉住字节保真；该语义的端到端钉（写侧取序→跨模块序列化→桩重建→解析绑定）由T4的开放T implements边语料承载（见T4）。
- D1b：ValidateTypeDescIndices与RemapTypeDesc各加两臂——类族臂对classes表越界校验、接口族臂对interfaces表校验（接口表为空时镜像kNoInterfaceCount哨兵惯例，TypeDesc.h:43）；NcuLinker合并经classMap/interfaceMap重映射，miss即照`.at()`抛（上游构造bug，不静默别名）。静态字段TypeDesc读入后补ValidateTypeDescIndices覆盖（ModuleLoader.cpp:142-173校验块加一圈循环，评审Low-7推荐形态）。边界声明（评审I3-1记档）：`staticSlots[i].type`是静态槽独立wire段自带的第二份desc拷贝（ModuleLoader.cpp:265+每槽length-prefixed TypeDesc），S4循环只覆盖cc.staticFields侧，两份wire字节分叉属伪造面而非本版新增——27/28在VM侧无typeIdx解引用点（MarkStaticSlotRoots按kind路由、FormatDebugStaticCell只按kind、OpStoreStatic只对RTK_Struct读typeIdx），分叉无内存安全面。
- 深度帽纪律（spec §三）：嵌套实例化逐层吃深度，与容器臂同kMaxTypeDescDepth＝8降级（RTK_NonSerialized）。解析侧同受帽保护（既有读侧帽机制覆盖新臂即可，无需新逻辑）。
- 版本：MINOR 23→24，装载侧地板随NCU_FORMAT_MINOR常量自动同移（ModuleLoader.cpp:54）。连锁既有测试红（M-2亲核）：test_nculoader.cpp:470 `PatchMinorVersion(dir/"old.ncu", 24)`硬编码「one above the v2.23 current」——版本提升后24=current、该伪造模块正常装载、断言必红；同文件:589的`14`是地板下形不受影响。S2同批改:470为`NCU_FORMAT_MINOR + 1`（:946相对常量先例），并grep全仓其他「当前版本+1语义硬编码」的测试用例。

**TDD步骤**：
- [ ] S1 写失败测试：test_generic_descriptor.cpp新增进程内roundtrip——手工构造类族/接口族实例化desc（含嵌套实参、TypeParam实参），经AppendTypeDescBytes（src/core/TypeDesc.cpp:43）写出→ParseTypeDescBytes（:230）读回→结构相等断言；含NonSerialized叶wire往返形（手工模拟帽上降级的编码结果——帽行为本身由T2-S3的编译语料测试，此处只验降级叶编码）。运行：`ctest -C Debug -R test_generic_descriptor`。预期：FAIL（新臂不存在，kind字节按未知kind拒绝或断言红）。
- [ ] S2 实现双臂（append/parse）与常量、版本提升；同步改test_nculoader.cpp:470为`NCU_FORMAT_MINOR + 1`（版本连锁红处置，见设计节）。同命令。预期：PASS。
- [ ] S3 写失败测试：test_nculoader.cpp——装载含RTK_GenericClassInst越界行索引/接口族越界的模块（真实编译产物经字节手术改desc字节）→装载拒绝；静态字段desc越界形（现状静默、改后拒绝）。运行：`ctest -C Debug -R test_nculoader`。预期：FAIL。
- [ ] S4 实现ValidateTypeDescIndices两臂＋RemapTypeDesc两臂＋静态字段校验循环。同命令。预期：PASS。
- [ ] S5 `ctest -C Debug -R test_nculinker`全绿（合并重映射臂不破坏既有路径；本任务不改test_nculinker.cpp，回归由ctest覆盖）。
- [ ] S6 提交：`git add include/nlang/runtime/RuntimeTypeCodes.h include/nlang/core/CompiledModule.h include/nlang/core/TypeDesc.h src/core/TypeDesc.cpp src/core/TypeDescIndices.cpp src/core/ModuleLoader.cpp src/vm/VmExecutorGCRoots.cpp src/vm/VmExecutorDebug.cpp src/vm/VmExecutorDebugStatics.cpp tests/test_vm/test_generic_descriptor.cpp tests/test_vm/test_nculoader.cpp`；`feat(wire): add v2.24 generic-instance TypeDesc leaves with dual-family validation and VM consumer arms`。

## Task 2：写侧实例化路由（缺陷1写侧＋缺陷7①写侧）

**文件**：
- 改：`src/compiler/codegen/TypeDescBuild.cpp:82`（NK_ClassDecl臂）与`:71`（NK_InterfaceDecl臂）
- 改：`src/compiler/codegen/RegisterInterfaces.cpp:221-228`（InterfaceSlotFor）
- 测：temp/g14_review/ifinst_field/ifinst_param/ifinst_ret转正语料（同模块接口实例化三形）；裸模板接口名两形（ifinst_bare_tmpl_field/param）不入本任务清单——它们走声明路径今天就不抛（InterfaceSlotFor查得到模板行），负钉价值随T3守卫转红后兑现（评审I-7）。

**设计**：
- NK_ClassDecl臂：实例化特判从内建三件（List/Dict/Array）扩到用户泛型实例化——`IsGenericInstantiation()`的类落RTK_GenericClassInst（模板行索引经ClassSlotFor取：行键裸BaseName骑模板行纪律已存在，Slots.cpp:192-196，不动）；模板声明本身（IsGenericDeclaration非实例化）仍落RTK_Class（模板行自身签名合法）。
- NK_InterfaceDecl臂：镜像ClassSlotFor的骑模板行纪律——实例化壳路由到模板接口表行；RegisterInterfaces.cpp:221-228的InterfaceSlotFor对实例化壳不再miss即抛，改为取模板接口行。写侧顺序：先路由表行再BuildTypeDesc取行索引（同一任务内闭环，避免中间态产出的.ncu含未定义行引用）。
- func类型实例化（IsFuncType）与既有RTK_Func通道互斥性：func类型类永不为用户泛型实例化（GetGenericClassDecl合成），不改。

**TDD步骤**：
- [ ] S1 转正语料落`tests/e2e/`（同模块三形，各带运行断言）。写失败测试：编译ifinst_field形。预期：FAIL——现状`Compiler internal error: NLang backend: interface without a table index`（缺陷7①写侧抛出）。
- [ ] S2 实现接口臂骑模板行＋ClassDecl臂用户泛化。预期：三形编译运行全绿。
- [ ] S3 新增深度帽行为测试（评审M-5：帽逻辑在BuildTypeDesc，T1的wire层roundtrip测不出帽行为）：编译9层嵌套实例化声明语料，断言产物装载成功且帽上desc降级为RTK_NonSerialized（帽＝`depth >= kMaxTypeDescDepth`=8，N层链的臂运行在depth 0..N-1——9层链第9层臂才在depth 8触发降级，8层不触发；既有先例deep_generic_param_desc_degrade.n以10层留裕量同型，评审M2-3边界勘正）——漏镜像帽的后果＝loader拒绝ncc自己写的模块（TypeDesc.cpp:180-181读侧depth检查throw）。预期：新语料全绿（T2本就实现帽；RED保证由T1的NonSerialized叶编码形与既有读侧帽测试交叉钉）。
- [ ] S4 新增GC生存验收钉（评审C-1端到端）：`static Box<int>`静态泛型字段＋churner语料（static_slot_gc_survive.n同族形态），运行断言churn后字段值完好。预期：若T1的VM白名单臂漏做则RED（churn中实例被sweep→读回null/复用记录）；臂已做则GREEN——两任务互锁，此钉双向守护。
- [ ] S5 对照e2e既有接口/类泛型族全量回归（`ctest -C Debug`接口族条目）。预期：全绿。
- [ ] S6 提交：`fix(codegen): route generic class/interface instantiation shells onto template table rows in TypeDesc`（语料文件逐一点名add）。

## Task 3：读侧合成与限定基解析＋R4冒烟（缺陷1读侧/D1c/缺陷7②守卫）

**文件**：
- 改：`src/compiler/builder/CompiledModuleStubSupport.hpp:150-154`（SynthTypeExprFromDesc新两臂）
- 改：`src/compiler/builder/ExprResolverValues.cpp:56`（裸用守卫扩NK_InterfaceDecl臂）
- 改：`src/compiler/builder/ExprResolverGenericUse.cpp:135-151`（限定基模板解析臂，FindDeclaredGenericTemplate）
- 测：temp/g13_probe/pgen转正（R4冒烟载体）、temp/g14_repin/piface_v1（零使用中毒形，转绿验收）、temp/g14_review/ifinst_typearg、防误绑语料（新写）、嵌套两层跨模块语料（新写，评审M-4——spec R4「验收语料覆盖嵌套两层」的落位：lib字段/返回位签名提及`Box<Wrapper<int>>`，消费侧重建后使用＋运行断言）

**设计**：
- SynthTypeExprFromDesc：RTK_GenericClassInst臂合成「与源码`Box<int>`同构」的SnGenericTypeExpr（模板名节点＋按行typeParamNames重建的实参子树，嵌套递归同构），喂既有实例化复制管线（ExprResolverGenericInstantiation）；RTK_GenericInterfaceInst臂同构合成（接口模板）。两合成臂入口校验实参数N与模板行typeParamNames数一致——不一致照上游构造bug throw（wire实参数与行arity的一致性判决落此臂，评审L2-1落位）。合成后经管线解析，类侧裸用守卫（ExprResolverValues.cpp:56，只查NK_ClassDecl）不再触发；守卫同步扩NK_InterfaceDecl臂（缺陷7②：裸模板接口名作类型从静默通过转清晰诊断，点名接口）。
- D1c限定基解析：FindDeclaredGenericTemplate单名作用域查找Miss限定基（`lib.Box`）。补模块锚定查找臂——限定基走到导入模块锚定（NF_Imported桩的模块上下文）取模板行；合成节点形状（限定基＋实参）的解析路由：限定基SnFieldExpr的模板查找走模块锚定，实参子树走既有解析。**该臂同时服务类型位与调用位接收者**（评审L-5）：`lib.identity<int>(7)`的接收者解析走同一模块锚定查找，由T5文法臂产形＋本臂共同打通——spec D1c「模块限定调用路径接受显式类型实参接收者」的承接在两任务间分工，T3出查找臂、T5出文法形与验收语料。防误绑：消费侧自有同名`Box<T>`与`lib.Box`并存语料钉「本地模板不遮蔽导入模板」（NamedTypeExprFromKey注释点名风险）。限定基所指模块未导入时落「未导入模块」明确诊断而非内部错误（评审Info-13），诊断原文钉语料。
- R4冒烟（spec R4，本任务首验收）：pgen语料——lib公开`Box<T>`＋`makeBox`，消费侧`Box<int> box = lib.makeBox(5)`＋运行断言。该语料绿＝「CompleteTemplateForInstantiation对NF_Imported桩幂等」假设成立＝整个D1读侧设计的前提被证实。若红：根因排查后回spec补设计（桩侧实例化窗口是否需要消费侧模板行重建），不得带病续接后续任务。
- 消费侧裸名构造`Box<int>()`（既有裸名构造臂＋合成节点＋裸名实例化解析）验收钉（spec §四）。

**TDD步骤**：
- [ ] S1 转正pgen/piface_v1语料。写失败测试：跑piface_v1（lib零Box使用导入）。预期：FAIL——现状`imported from module 'lib': Error: The class "Box" is a generic declaration...`整包中毒。
- [ ] S2 实现SynthTypeExprFromDesc两臂。跑piface_v1。预期：PASS（零使用导入绿）。
- [ ] S3 跑pgen（R4冒烟）。预期：PASS——若红按设计节处置。
- [ ] S4 写失败测试：防误绑语料（消费侧自声明`Box<T>`导入`lib.Box`两用）。预期：先按新断言FAIL（若误绑）或直接PASS（若天然不误绑）；无论何者，语料入库为回归钉。
- [ ] S5 实现D1c模块锚定臂（若S4红）＋守卫接口扩臂；ifinst_bare_tmpl负钉改判（静默通过→守卫诊断点名接口）；未导入模块诊断语料钉；嵌套两层语料（`Box<Wrapper<int>>`签名重建使用＋运行断言）。全量e2e泛型族回归。预期：全绿。
- [ ] S6 提交：`feat(stub): synthesize generic-instance type expressions from v2.24 TypeDesc leaves; extend bare-use guard to interface templates`。

## Task 4：implements边序列化（缺陷2/D3）

**文件**：
- 改：`src/core/ModuleSaverRecordsClasses.cpp`（类记录access字节之后加implements块）
- 改：`src/core/ModuleLoaderRecordsClasses.cpp`（ReadClassRecords:17——类记录尾部流序读入implements块；ModuleLoader.cpp:133只是调用点，评审M2-2勘正归属）
- 改：`src/core/ModuleLoader.cpp`（:142-173装载校验块补边desc校验循环——边desc入已校验surface，spec D1b纪律）
- 改：`include/nlang/core/CompiledModuleRecords.h`（CompiledClass:265加implements边desc成员——saver写循环/装载读循环/校验/桩读取四侧的传输载体，评审M3-1结构归属）
- 改：`src/core/NcuLinker.cpp`（RemapClassMetadata:294-333补边desc逐边重映射循环，fieldTypeDescs:322先例同型——T1的RemapTypeDesc臂是递归机器不自遍历边，合并调用点在此，评审M3-1；T8的linker判决形由此承载；TypeDescIndices.cpp本身T4零改动——RemapTypeDesc臂随T1交付，评审L4-1归类勘正）
- 改：桩侧AddImplements（`src/compiler/builder/CompiledModuleStubMembers.hpp`，g13m D语料消费侧重建）
- 测：temp/g13m D探针转正（导入类实例`as`导入接口）、temp/g14_review/xiface（泛型接口implements边跨模块main_cast）、ctrl6同模块对照语料转正（g14_review/ctrl6_genimpl_public.n，评审L-8——同模块实例化边健康回归钉持久化）、开放T边语料（新写，评审M-3——D2序数语义的唯一端到端钉）

**设计**：
- 类记录插入点＝**access字节之后（记录真行尾）**（评审L-2亲核：现记录尾序templateFlag＋typeParamNames〔ModuleSaverRecordsClasses.cpp:147-161〕→access〔:163-166〕，「行尾」即access后；不再写「templateFlag族之后」的二义表述）。`u16 count`＋每边一条TypeDesc：裸接口边RTK_Interface、实例化边RTK_GenericInterfaceInst叶（开放T实参位RTK_TypeParam承载——spec D3勘正措辞；类族27不出现在边位，边恒为接口语义）。
- 桩合成AddImplements接同模块对端接口桩；消费侧合成实例化边经T3管线。边数据经`CompiledClass`新成员四侧传输（saver写循环→装载读循环→校验→桩读取，评审M3-1结构归属）；合并侧在RemapClassMetadata补逐边重映射循环（fieldTypeDescs:322先例同型——T1的RemapTypeDesc臂是递归机器不自遍历，逐边调用点在NcuLinker类合并pass）。写侧序列化实例化边依赖T2（BuildTypeDesc接口臂不再抛出）——依赖链满足。
- 语义验收（NLang无`is`）：`as`导入接口＋空值检查惯用法。g13m D形诊断消除＝`Invalid cast: class Widget as interface Greeter`转绿。
- 开放T边语料（评审M-3）：lib声明`class C<T> implements Wrapper<T>`，边desc里的T叶ordinal＝外层行自己的参数序（D2裁定），跨模块序列化→消费侧桩重建→解析绑定后实例化使用/`as`，运行断言。这是T1手工roundtrip（只钉字节保真）补不上的读写同源端到端钉——写侧取序错或读侧重建错名在此暴露（跨模块契约检查才暴露的静默错类型族）。

**TDD步骤**：
- [ ] S1 转正g13m D语料（lib含implements边，消费侧`as`）。写失败测试。预期：FAIL——现状Invalid cast。
- [ ] S2 实现写侧access后块＋CompiledClass边成员＋读入＋合并重映射循环＋桩AddImplements（文件清单全侧，评审L4-2措辞补齐）。预期：PASS。xiface main_cast同批绿（泛型接口实例化边跨模块）。
- [ ] S3 同模块对照回归（ctrl6转正语料：`class Impl implements Wrapper<int>`边＋契约检查＋运行）。预期：全绿（写侧新增不破坏同模块路径）。
- [ ] S4 开放T边语料运行（评审M-3端到端钉：`class C<T> implements Wrapper<T>`跨模块重建使用）。预期：PASS（D2序数读写同源首次端到端验证；红则回T1序数裁定重审）。
- [ ] S5 提交：`feat(wire): serialize implements edges as per-edge TypeDesc records with stub rebuild`。

## Task 5：文法逐位（条目7限定拼写/D6递延/构造位族）

**文件**：
- 改：`src/compiler/grammar/nlang.y`（QualifiedType:2698-2709、AsGenericTarget:3141-3146、ImplementsName:2097-2106、MemberExpr家族泛型接收臂、构造臂参照:2983-2991同族、TypeName过期注释修正）
- 改：冲突台账逐位登记（`docs/dev/grammar_conflicts.md`，以条目内容对表历史坐标350/351/353）
- 测：逐位e2e矩阵（R1清单成员）：声明位`lib.Pipe<int>`、`as`位、implements位、调用位`lib.identity<int>(7)`、构造位`lib.Box<int>(5)`、静态接续`lib.Box<int>.静态`、裸名构造`Box<int>()`；负钉：`as y < z`裸形（今天语法错误，改后仍红且诊断位不变）、`x as lib_qp.Widget < z`限定形（今天合法比较，改后须红——不向下兼容原则内有意收窄）、implements位裸模板名（守卫诊断点名接口——T3已落，本位验语法通路）。

**设计**：
- Type/HeadType位、`as`位（AsGenericTarget）、implements位（ImplementsName）各补「限定链＋类型实参」臂，走plain-`'<'`（类型语境先例＝ImplementsName裸名泛型臂nlang.y:2098-2106，含mid-rule `parser.Scanner().IncGenericDepth()`）。HeadType既有裸名臂缺mid-rule深度自增的预存在不对称：顺带补齐（同批同一通道，成本一行）。
- 调用位与构造位：MemberExpr家族补泛型接收臂（`lib.identity<int>(7)`、`lib.Box<int>(5)`、静态接续）；探针现有终结符`(`已覆盖扫描侧（probe终结符集{'.','('}钉在ScriptScanner.cpp:280-284）。消费侧裸名构造`Box<int>()`走既有裸名臂＋T3合成节点，验收钉语料即可（非新文法）。
- D6递延论证（按「不随手记已知限制」独立论证后入册）：ParenHeadType组参数位限定泛型显式递延。论证：①该孪生产生式明文裁定省略plain-`'<'`泛型臂（nlang.y:2808-2822注释：保`（mPos < mCpCount）`比较习惯）；②唯一通道OT_TypeLt须探针终结符集扩展为「`>`后随标识符」，而该扩展会误射合法比较对——`g(a < b, c > d, e)`形命中「标识符`<`体`>`后随标识符」的探针模式（探针上下文无关，看不见解析器位相），把合法双比较实参误读为泛型实参表；③解析器→扫描器中途通道（IncGenericDepth先例）无法在组参数位区分「泛型头」与「比较实参」两读法，两读并存需独立冲突台账轮次，与本版面不成比例。递延项随已知限制入册（T10）并在roadmap登记。
- 文法验收门：bison -v冲突数与台账对表，新臂零新增冲突（或台账登记新冲突及消解）；`as y < z`负钉诊断落点复核（报错落在`<`开启泛型读法后的`;`）。

**TDD步骤**：
- [ ] S1 写逐位失败测试：逐位正形e2e语料（声明位/as位/implements位/调用位/构造位/静态接续六新臂位，裸名构造为既有臂验收钉不属RED面）＋三位负钉语料落库。跑正形。预期：FAIL（语法错误逐位复现，落点与spec §四钉死一致）。
- [ ] S2 实现各臂（Type/HeadType/as/implements一批，调用/构造/静态接续一批，分两次commit便于台账定位回归）。预期：正形全绿；负钉全红且诊断落点断言通过。
- [ ] S3 bison -v对表台账；全量e2e回归（重点：`as`位与TypeName共享LALR归约的既有比较程序、HeadType位既有比较形）。预期：零未登记新冲突，回归全绿。
- [ ] S4 提交（两批）：`feat(grammar): add qualified generic type spellings across type/as/implements positions`、`feat(grammar): add qualified generic receiver arms for call and construction positions`。

## Task 6：D7两段式调用点推断（缺陷4/L1b/L2b）

**文件**：
- 改：`src/compiler/builder/TypeArgInference.cpp/.h`（推断跳过延迟实参臂）
- 改：`src/compiler/builder/ExprResolverInvoke.cpp:434-461`（ResolveDeferredArgs代换步）与`:135-152`（CollectDeferredArgs契约注释更新）
- 改：`src/compiler/builder/ExprResolverInvokeDiag.cpp:157-169`（不可推断诊断）
- 测：temp/g13m_probe/l1b/staging/main/main.n与temp/g13m_probe/l2b/staging/{lib_l2b,main}/语料转正（单模块＋跨模块）；i1b/pgenfn既有正钉回归；T不可推断形（新写）；混用形（显式实参＋lambda，新写）

**设计**：
- 两段式（spec D7）：第一段`InferTypeArgsForCall`跳过延迟实参（UntypedLambdaOf/UntypedInitListOf名册即CollectDeferredArgs的同一谓词，两处共用一个谓词函数防漂移）——从非lambda实参与显式类型实参绑T；第二段在ResolveDeferredArgs里，绑定完成但InferredTarget发布前，把已推断类型实参代换进延迟实参的形参类型树（`func<T,T>`→`func<int,int>`）——代换复用既有实例化复制管线的参数替换通道（FillInstanceWindow同族逻辑，不另造替换器）。
- 单模块与跨模块同管线（L2b消费侧诊断级联随推断修复自然消失——cascade为果非因，FINDINGS判读）。
- T零来源形：`runTwice((x)->x+1, (y)->y*2)`全部lambda无显式实参——第一段零来源，落「类型实参不可推断」明确诊断（点名函数名与不可推断的类型变量），不是「lambda缺期望类型」级联噪声（评审Low-9）。
- R2交互面：i1b（无lambda推断）、pgenfn（导入泛型函数显式＋推断实参）、显式实参＋lambda混用形、带默认参数泛型函数——全量回归＋新增混用钉。

**TDD步骤**：
- [ ] S1 转正L1b语料。写失败测试：编译＋运行`runTwice((x)->x+1, 20)`断言22（`g(g(20))`＝`21+1`）。预期：FAIL——三症原文（无期望函数类型/T不绑定/级联污染）。
- [ ] S2 实现两段式。预期：L1b绿（rc＝22）。
- [ ] S3 L2b跨模块＋i1b/pgenfn回归＋不可推断形＋混用形。预期：L2b绿；回归全绿；不可推断形落指定诊断（语料断言诊断原文含函数名与类型变量名）。
- [ ] S4 提交：`fix(resolver): two-stage call-site inference binding T before deferred lambda targets`。

## Task 7：M4修复（缺陷5，形态＝备忘共享尾方案）

**文件**：
- 改：`src/compiler/codegen/EmitExprMemberCall.cpp:202-234`（EmitMemberDelegateInvoke参数化by行偏移）
- 改：`src/compiler/codegen/EmitExprMember.cpp:301-315`（struct臂InvokeExpr臂）与`:346-371`（subscript-element两臂镜像）
- 测：temp/g14plan/m4r转正（运行断言42＝14×3）；新写链式`w.p.h()`、下标`arr[0].h()`、构造体内`this.h(14)`三形；m4a/m4b回归钉；m1p/m6p公开形回归钉（类字段/跨模块不受扰）。

**设计**（备忘§修复形态，temp/g14plan/M4_ROOTCAUSE.md）：
- EmitMemberDelegateInvoke唯一decl种类依赖是偏移计算（FindClassFieldOffset vs FindFieldOffset）；发射尾（OP_LoadField入预声明ESC_HeapIndex callee槽→EmitCallArgs slotBase=0→EmitDelegateDispatch→OP_ParaEnd）类/struct字节同构。参数化为「调用方算好偏移」：类侧FindClassFieldOffset、struct侧FindFieldOffset（各自带既有not-found throw纪律，Round-12先例）。一条共享尾零重复。
- struct臂加InvokeExpr内层臂，bRawRefResult穿线与类臂同（EmitExprRef.cpp:401以true入本dispatch）；非委托绑定（IsDelegateInvoke假/Field()空）throw内部错误——struct无方法，非委托invoke到臂即解析/发射契约破裂（接口臂先例EmitExprMemberCall.cpp:146-149的no-bound-method throw），静默no-op正是本缺陷形态，不变量替代之。
- subscript-element两struct/class臂同尾路由（防镜像臂重开洞；两臂当前对InvokeExpr内层同为静默形态）。
- 走查器对称性既有（InvokeExprPeakDepth:160对struct接收者委托invoke已计callee槽＋实参槽——备忘§3），无走查器改动。

**TDD步骤**：
- [ ] S1 转正m4r。写失败测试：编译＋运行，断言返回42。预期：FAIL——现状rc=2空输出（备忘机制链）。
- [ ] S2 实现参数化＋struct臂＋不变量throw＋subscript镜像。预期：m4r绿；链式/下标/this三形绿；m4a/m4b/m1p/m6p回归全绿。
- [ ] S3 `ctest -C Debug`发射器族回归（member/func值族）。预期：全绿。
- [ ] S4 提交：`fix(codegen): emit delegate invoke for struct func fields instead of silently dropping it`。

## Task 8：D5伪造wire尾判决形

**文件**：
- 测：`tests/test_vm/test_nculoader.cpp`（模板行越界/坏ordinal/版本越界）、`tests/test_vm/test_nculinker.cpp`（implements边desc越界重映射形）
- 装置：真实编译产物＋字节手术（PatchMinorVersion先例test_nculoader.cpp；test_ref_ops.cpp追加尾先例）。生产代码零改动（除T1已落的校验臂）。

**设计**（spec D5裁定：测试侧字节手术，非生产旗标）：六判决形——templateFlag清/置（模板行冒充/非模板行冒充模板）、RTK_GenericClassInst行越界（类族＋接口族各一，共两形）、TypeParam坏ordinal实例化叶、implements边TypeDesc越界、版本越界（地板）。断言装载侧拒绝（明确诊断）或行为正确。「行索引在界但指向非模板行」「模板arity不匹配」两语义伪造形：无内存安全面，落干净诊断层，可选不计判决必配。

**TDD步骤**：
- [ ] S1 写判决形测试（手术装置各自独立fixture，勿同批多形互染）。RED预期逐形分列：行索引越界与implements边越界形预期FAIL（T1臂若漏则静默通过）；坏ordinal形预期「行为正确」出口（消费侧既有防御降级int32占位，CompiledModuleStubSupport.hpp:140-144）——即此形今天可能直接绿，绿即证该面已覆盖；版本越界形随T1版本提升由既有版本门拒绝（ModuleLoader.cpp:55-64），预期绿。
- [ ] S2 补校验臂遗漏面（T1臂若已全覆盖则本步为空，测试转绿即证）。预期：全PASS（逐形拒绝诊断断言）。
- [ ] S3 提交：`test(wire): forged v2.24 tail fixtures pin loader/linker rejection verdicts`。

## Task 9：验收面转正与回归钉

**文件**：
- 新：`tests/e2e/`语料族转正（spec §六全清单逐条落位）
- 改：`tests/CMakeLists.txt`（ctest登记；仅当新增独立ctest条目时登记计时行——e2e语料经manifest.txt注册不产生新条目、既有ctest条目内的新case无需登记）
- 影响映射登记（tools/gate_tiers.txt族面）

**清单**（spec §六逐条对表，全部带运行断言）：
- 跨模块泛型类：pgen（T3已转）＋`Box<T>`字段/`as`实例化类型/导入类实例`as`导入接口（T4 D语料）＋裸名实例化全链。
- 泛型接口族：ifinst三形绿（T2）＋裸模板接口名红且诊断点名接口（T3）＋ifinst_typearg绿＋跨模块`lib.Wrapper<int>`签名往返三形＋xiface main_cast绿（T4）。
- 限定拼写：T5逐位正形矩阵（六新臂位）＋三负钉（T5）＋裸名构造钉（T3既有臂验收）＋防误绑钉（T3）＋implements裸形负钉（非必配）。
- lambda族：l1b/l2b（T6）＋m4r（T7）＋健康回归钉m1p/m2p/m3p/m6p/g0p/M5/B/C1＋lambda_cross_module既有回归＋T不可推断诊断钉。
- 伪造wire判决形（T8六判决形：templateFlag清/置、类族越界、接口族越界、坏ordinal、implements边越界、版本越界）。
- 既有泛型族e2e全量回归（spec §六回归护栏条：泛型双实例化/嵌套泛型/跨包同名模板既有条目全绿）。
- 未导入模块可见性诊断（评审Info-13；实现随T3-S5，本任务只登记ctest条目）。

**TDD步骤**：
- [ ] S1 全清单逐条落库（已转正语料复核命名一致）；ctest登记跑通全量。预期：全绿。
- [ ] S2 计时行登记（仅当S1产生新独立ctest条目时——e2e语料经manifest注册不产生新条目，本步可为空；有新条目则逐条目取得junit后record，评审L2-2条件化）。预期：gate_time_reference无缺行无占位。
- [ ] S3 提交：`test(e2e): promote v0.13.14 acceptance corpora with runtime-output assertions`。

## Task 10：手册、版本与收口

**文件**：
- 改：`docs/user_manual/`（语言规格泛型章/函数值章：限定拼写四形、泛型接口实例化、implements限定形、lambda推断链；「已知限制」逐条核对——D6入册、其余条款核对可否解除）
- 改：`VERSION`（0.13.14）、`CHANGELOG.md`（中英成对）
- 改：内建面".n"文件核对（用户可见类/函数面）
- 跑：`tools/manual_sync_check.py`基线判定→编辑→`--update`刷新基线（手册基线amend陷阱条目：基线由下一次手册提交承载）

**步骤**：
- [ ] S1 基线判定：跑manual_sync_check.py，基线以来每个提交逐个判定（语言面/标准库面/诊断文案/退出码/ABI五类），全部体现在本次编辑。
- [ ] S2 手册编辑（含snippet页级审计＋缩略语自查纪律：改含snippet页立即跑页级snippets审计与style单测）。
- [ ] S3 VERSION＋CHANGELOG（中英成对）。
- [ ] S4 提交：`docs(manual): sync the generics and function-value chapters for v0.13.14`（提交后--update刷新基线＋核no drift）。

## 收口批（版本收口一次做，按门禁纪律）

- 停靠层（T1）：Debug全量单测＋全量e2e＋IDE树全量ctest（含Qt族）＋ASan单测＋ASan内存风险e2e子集（子集从tools/gate_tiers.txt运行时派生）。
- 收口层（T2，仅版本收口一次，本版为功能版本走默认完整形态）：T1各腿＋ASan全量e2e＋Release构建与e2e＋慢测试＋docs五腿，兼制品生产。T2-lite仅适用于「各线分支门禁已过、合并C++面仅剩冲突修复」的形态，本版不适用。
- VERSION提升须重建每个腿执行的配置（docs腿吃--master-tree的Release——计时混淆条目）。
- 收口批前重配置＋全量重建全部腿树（分支切换陈旧树条目）。
- 版本收口第一步＝合并双线roadmap（双会话分工条目）。

## 评审与修订记录

- 2026-11-27制定（主会话）：计划前事实全部亲核——RTK值表（R3：20..26占用、27/28空闲、哨兵块0xFB起，独立双值裁定）；M4根因（备忘temp/g14plan/M4_ROOTCAUSE.md，白盒钉EmitExprMember.cpp:301 struct臂静默no-op）；D6递延论证（探针终结符集{'.','('}亲核于ScriptScanner.cpp:280-284＋组参数位比较误射形`g(a < b, c > d, e)`独立论证）；R4冒烟定pgen载体；D7坐标（CollectDeferredArgs/ResolveDeferredArgs/InferTypeArgsForCall）；e2e语料布局惯例（lib.n/main.n/order.txt）。
- 2026-11-27第一轮第三方对抗评审（第三派实例交付，前两派死于API配额429零交付；约30组坐标/机制全亲核）：**1Critical＋5Medium＋9Low＋7Info**。Critical-1＝VM静态槽GC root白名单对新kind 27/28零承接（MarkStaticSlotRoots白名单miss即continue，静态泛型字段从root正常降为GC churn下悬垂——「现有健康面被静默破坏」，主会话独立核实成立且扩扫VM消费面：GC roots白名单＋debug kind-name＋FormatDebugStaticCell三处受击、arrays行elemKind走RuntimeTypeKind擦除不受击）；M-1＝T1 wire形态「按族查表取行arity」与ParseOne纯wire层＋装载时序矛盾（亲核成立：ReadFunctionRecords先于表读入，改wire显式u8实参数字节——RTK_Func的paramCount先例同构）；M-2＝版本提升令既有TestMinorAboveFloorRejected必红（亲核成立：test_nculoader.cpp:470硬编码24，改NCU_FORMAT_MINOR+1随S2同批）；M-3＝D2序数语义无端到端钉（T4补开放T implements边语料）；M-4＝嵌套两层验收声称与清单脱节（T3-S5落位）；M-5＝深度帽行为测试错位（帽逻辑在BuildTypeDesc，T1 wire层测不出帽行为，测试移T2-S3编译语料）。Low九条全修：L-1（S6 add清单去掉未改的test_nculinker.cpp）、L-2（implements块插入点明确为access字节后）、L-3（T9补回归护栏条）、L-4（正形计数措辞改逐位矩阵）、L-5（D1c调用位分工明文）、L-6（先例行号137→146-149）、L-7（备忘:87→:91）、L-8（ctrl6入T4转正清单）、L-9（T8 S1改逐形分列RED预期）。Info七条全收：I-3（debug显示臂随C-1顺带入T1文件清单）、I-4（计时行条件化措辞）、I-6（五→六判决形计数）、I-7（裸模板接口两形移出T2清单随T3守卫转红）、其余坐标/论证/算术核验通过无改动。spec侧跟进项：§三D3「行尾」措辞随L-2同句勘正、R7补「RTK值扩展的运行时消费面清单」条款——随计划提交同批落spec。待复审（第二轮）确认闭合后进编码。
- 2026-11-27第二轮闭合验证（同一评审实例续审，六项round-1处置判定全部闭合＋新面对抗扫出修订自身引入的接口不一致）：**4Medium＋3Low＋3Info**。第一轮六处置闭合判定：C-1实质闭合（T1文件清单/设计节/T2-S4互锁钉三面吻合，消费面扫掠经其扩扫核验完备无漏——kind分派三处受击＋RTK_Struct-only两处天然跳过＋NcuLinker.cpp:341既有staticSlots重映射臂自动覆盖合并面）；M-2/M-3/M-4干净闭合；M-1/M-5闭合质量被新缝拉尾。新Medium四条（均主会话独立核实成立后修复）：M2-1＝T1-S6的git add点名清单漏掉文件清单新加的三个`src/vm/`文件——C-1修复逃不出提交边界且后续任务add清单不收留（照「逐文件点名」纪律执行即漏提交，ctest跑工作树红绿照常，缺提交到远处才暴露；S6补三文件＋提交信息点名VM消费面臂）；M2-2＝T4「对应读入」文件归属错——ReadClassRecords实在`src/core/ModuleLoaderRecordsClasses.cpp:17`（ModuleLoader.cpp:133只是调用点，2026-10-22并发线合并后一表一TU拆分），文件清单改双行点名（读入＋校验块补边desc循环）；M2-3＝T2-S3帽语料边界算术差一——帽是`depth >= kMaxTypeDescDepth`=8，N层链臂运行在depth 0..N-1，8层全不触发降级（「帽上降级」断言必假），改9层并记边界算术（既有先例deep_generic_param_desc_degrade.n正是10层留裕量）；M2-4＝spec D1的wire形态句未随M-1同步（权威spec仍教「u16行索引＋递归实参」无count字节，单独推演即复现M-1错误）——spec补「u8实参数字节＋M-1裁定依据」短句。Low三条全修：L2-1（N-vs-arity校验落点定案＝T3合成臂throw〔typeParamNames在手〕，撤「D5判决形之一」与T8/spec可选分类对齐）、L2-2（T9-S2计时行条件化「本步可为空」）、L2-3（T4桩侧文件名错拼勘正为CompiledModuleStubMembers.hpp）。Info三条：I2-1（:59「装载校验面」措辞勘正为「今日无校验、T1-S4后方成校验面」）、I2-2/I2-3（本轮新验坐标全数属实、VM消费面扫掠完备性确认——记档无改动）。待第三轮闭合验证。
- 2026-11-27第三轮闭合验证（同实例续审）：round-2八项处置全部干净闭合（M2-1 add清单与文件清单逐一对齐、M2-2双行点名与ReadClassRecords:17实核吻合、M2-3九层边界算术与TypeDescBuild.cpp:45帽条件一致、M2-4 spec与计划wire形态逐字对齐；附带自洽验证：T3-S2「零使用导入绿」预期有机制依据——piface_v1语料lib自带实例化签名即中毒载体，T2落27叶＋T3合成泛型节点后不再触守卫）。新发现**1Medium＋4Info**。M3-1＝T4文件清单漏两个传输链文件（主会话独立核实成立）：①边数据的结构归属无承接——`CompiledClass`实在`include/nlang/core/CompiledModuleRecords.h:265`（CompiledModule.h只有vector成员声明），saver/loader/linker/stub四侧全挂在该未声明成员上；②合并调用点无承接——接口行索引重映射发生在`RemapClassMetadata`（NcuLinker.cpp:294-333，fieldTypeDescs:322/staticFields:326先例同型），T1的RemapTypeDesc臂是递归机器不自遍历边，必须在此逐边调用，且T8已列「test_nculinker.cpp implements边越界重映射形」而其生产代码无家——修复＝文件清单补两行（CompiledModuleRecords.h＋NcuLinker.cpp）＋设计节补四侧传输与逐边重映射句。Info四条：I3-1（staticSlots[i].type是静态槽独立wire段第二份desc拷贝〔ModuleLoader.cpp:265+每槽length-prefixed〕，S4循环只覆盖cc.staticFields侧——27/28在VM侧无typeIdx解引用点分叉无内存安全面，边界声明已入D1b节）、I3-2（wire u8实参数把实例化arity钉在255而模板行typeParamCount是u16〔ModuleSaverRecordsClasses.cpp:153-156〕——超255模板写N mod 256成难懂trailing拒绝；修复＝append臂加kMaxParamDescCount式上限诊断〔先例ModuleLoaderRecords.cpp:242，RTK_Func的u8 paramCount同形〕，句已入wire形态节）、I3-3（T3合成臂arity throw无强制测试家、唯一载体是T8可选语义伪造形——与D5/T8可选分类自洽，无改动）、I3-4（本轮新核坐标全数属实：AddImplements是真SnClassDecl方法〔ExprResolverTypes.cpp:373等五处调用点〕、spec D1(b)/R3泛名与计划具体双值无冲突）。待第四轮闭合验证（M3-1两行清单补丁无设计面改动）。
- 2026-11-27第四轮闭合验证（同实例续审）：**零新Medium+，收敛。** M3-1处置三面落位全部实核闭合（文件清单双行＋设计节双句＋T8承载句；T4→T8依赖链闭合——六侧传输链逐一对账：saver写循环→CompiledClass结构成员→装载读循环→装载校验→合并重映射→桩读取，每侧一个文件无一侧无家）；I3-1/I3-2坐标与落位属实（kMaxParamDescCount先例引用属实、上限诊断归属append臂自洽）；I3-3无改动处置正确。本轮仅**2Low＋4Info**，均单行级：L4-1＝T4清单TypeDescIndices.cpp行「T1臂复用」却列在「改」归类自相矛盾（该文件T4零改动）——行移出改清单、NcuLinker行尾注明；L4-2＝T4-S2步骤措辞未含CompiledClass边成员与合并循环两新扩工作面——措辞补齐；Info四条（T4八改文件与六侧传输链对账无新缝、T1 add清单10文件依旧对齐、T4无显式add清单属计划一贯形态由全局纪律句承载非新缝、spec D3「经既有RemapTypeDesc先例」措辞与NcuLinker新循环无漂移）记档无改动。按循环完善判据（仅Low/Info即收敛、无须完整复审），**计划达到零Medium+收敛线，进入编码实现**；两条Low随本轮修订顺手带走，评审循环退出。
