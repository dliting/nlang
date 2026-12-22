# v0.14.0 概要设计：dev线合并代码全面审核＋类/枚举限定符成员缺失候选

**状态**：概要设计（spec），**冻结**（2026-12-20；版本承载裁定2026-12-21改为v0.14.0）。三轮独立评审收敛：第1轮3H/5M/5L/2I（`temp/v25/spec_review_r1.md`）、第2轮新1H/4M/3L（`spec_review_r2.md`）、第3轮N1-N8全FIXED＋3L机械修正后判ready（`spec_review_r3.md`）。
**基线**：master树`12ebea94`（v0.13.24合并态），NCU v2.36，宿主ABI 13。

## 0 版本定位

v0.13.25承载两件事：

1. **A线（审核）**：对**经f5711d31真正并入master的dev侧新内容**做一轮架构师级全面审核。动机：该批代码的dev侧实施期代理死/接管频繁、部分批次无独立评审轮记录，现在已是master正本的一部分，须按master线质量门补审。审核以行为正确性与架构合理性为主、以测试有效性为辅，产出为缺陷清单＋修复批，不是重写。
2. **B线（功能）**：清偿挂账「限定符是类名或枚举名时，成员缺失没有候选可点名」——限定名成员解析失败时的反查候选只按「模块→成员」组织；限定符是类名/枚举名时只报裸miss。本版给两臂候选索引新增「属主类型→成员」的查询维度，并扫清随挂账登记的两个盲区（泛型类行键擦除、消费端接口占位镜像）。

## 1 A线：审核对象与边界

### 1.1 审核宇宙（按血统与内容谓词双重界定）

**血统界**：合并对象＝`95d3e0b9 ^29bbcc65`＝161个提交。这是dev侧对master而言的**真新内容**。旧观感区间（合并基以来的211个dev祖先提交）中有**50个master线提交**随`d6a703de`单次合并回流dev（master线内容对master不是新面，不审——含泛型方法v0.13.20全部实现，其契约spec两轮评审已冻结于master线）；另有**12个工作树提交**（7个L7产品提交＋2 docs＋3 fix(tests)）随同合入，其中产品提交全部在审计面内（见L7行）。

**内容谓词界**：161提交中，**触及`src/`、`include/`、`stdlib/`产品源码的提交全部入审**（`src/tools/`同顶层`tools/`一样属工具面，排除条款一并点名），不看提交类型词——类型词会漏掉实打实的产品代码（第1轮评审实证：`ce304d6f perf(vm)`分派分段选路、`6d83b9a9 refactor(vm)`帧位置改导、`10601eae fix(disasm)`约800行src/core重构都是产品面）。仅动`tools/`、`src/tools/`、`tests/`、`CMakeLists.txt`、docs的提交**显式排除**（d201d3ce构建配置、d265a5f9门禁工具、e158d55f守卫、9个fix(tests)等）。

**分派纪律（范围表必须划分谓词产出）**：主会话先按内容谓词从161提交生成逐件清单，然后**每件指派到六行之一或排除台账**——六行点名单的并集必须恰好等于谓词产出（不漏不重），指派结果落`temp/v25/`审核台账。逐件指派时已知的两个注意点：`7d191f98`（编译器/langservice TU拆分）是纯产品refactor、无行名点它——归L2行（可见性与索引扫描面所在）；`ec88d638`（stdlib拆包守卫与工具混合批）按其产品部分归L1（`ee310c18`只涉及编译器源码，不重派L1）。**行内区间是导航不是边界**：L5的文法与AST地基提交（`a3b27efd` defer/when文法AST、`6f6c629c` 硬保留字、`0538cee6` 备选与过滤器校验）在`1efcccf2..cae25dcf`区间之外，简报生成时按点名单全量带入，不按区间截断。

**功能线分组**（按真合并面重新对表）：

| 线 | 内容 | 关键提交 | dev侧既有评审 |
|---|---|---|---|
| L5 异常面 | defer/when过滤器/类型备选/可捕获拆箱/退出码101/展开期静默/首拍backtrace＋文法AST地基（`a3b27efd`/`6f6c629c`/`0538cee6`）＋收尾重构（`31fcf762`死回退删除、`13058c90`wire哨兵命名） | 点名单全量（区间仅导航）：`a3b27efd`..`cae25dcf` | spec三轮评审冻结（`exception_improvements_v01323_design.md`） |
| L7 泛型struct后续 | 文法模板行/合成行/合取/字面量混合/位运算族/诊断锚定/枚举ordered/NCU2.35 | `23df2dc3`/`e9700564`/`d36226f9`/`70f95bd1`/`173b10d2`/`4837297c`/`7e502516`（7个） | **无**：契约spec（`generic_struct_design.md`）至今为草案，实施已先于冻结交付——本线审出spec级缺陷的概率最高 |
| L6 行号表＋反汇编 | 逐函数行号表/断点绑定/OP_DebugInfo退役/分派分段选路（`ce304d6f`）/帧位置改导（`6d83b9a9`）/反汇编打印机表重构（`10601eae`，13文件约800行） | `954840a0`..`58569f4b`＋上述三个 | spec已定稿但无评审轮记录（`debugger_position_metadata_design.md`） |
| L2 访问控制与导入诊断＋索引面 | 顶层protected同包放宽；包级protected类型入返回类型；模块作用域成员达类体；子模块缺失点名；langservice TU拆分（`7d191f98`） | `121bcb26`/`987137e0`/`ee310c18`/`0db0d3fa`/`7d191f98` | 随v0.13.14d/v0.13.18计划两轮评审（间接） |
| L1 stdlib拆包 | http/json/net/web/regex/tensor六包拆分＋打包深度＋接线（行内混有guard/tools类提交，分派时只审其产品源文件部分，工具改动按内容谓词界排除） | `5cd1d89d`/`4f3e9de0`/`972f92a5`/`0fd62452`/`9fee677c`/`08f1a9bd`/`03c4bb97`/`1bdab553`等 | 计划两轮评审（冻结spec与计划在案） |
| L3 web路由中间件 | 路由行返回＋表级中间件＋分组 | `5502da78`/`7a1cbf4f`/`cca9ae12` | 独立spec＋第三方评审零严重零重要——**抽审** |

**优先级**（评审薄弱度×出错后危害）：**L5最高**（VM最深控制流面，dev实施期代理反复接管）→ **L7**（新语言面＋wire，且契约spec未冻结）→ **L6**（执行路径分派）→ **L2**（可见性正确性，直接影响程序语义）→ **L1**（机械拆分为主，有布局检查器与符号钉子守卫）→ **L3**（抽审即可）。

### 1.2 审核方法与产出

- **两维评审**：每线先审「行为正确性」（以该线spec/计划为契约；L7契约未冻结——该线的契约基准降级为「master线spec草案＋已交付测试面」，发现spec级缺陷直接升级为设计问题处理，不受本节末条不重写原则约束），再审「架构合理性」（SOLID、尺寸守卫、注释与实现一致、重复代码）。
- **代理分工**：每线一个独立评审代理（fresh context），输入＝该线提交清单＋契约文档路径＋关键文件锚点（锚点由主会话从提交diff生成，不由代理自己扫描发现）；报告落`temp/v25/`。主会话逐项独立核实后处置，不做表面迎合。
- **修复批纪律**：审核发现的High/Medium当版修复（TDD，红→绿）；Low/Info入台账由用户裁量，但按「当版解决为主」尽量消化。修复后跑受影响族T0，收口T2。
- **不重写原则**：各线契约spec已评审冻结者（L5、L1、L2、L3）不改设计裁决；L7契约未冻结，spec级缺陷升级处理（见上）。

### 1.3 验收

- 六条功能线各有独立评审报告落盘，主会话逐项核实处置；
- High/Medium缺陷全部修复并有红→绿测试证据；
- 收口T2门禁全绿（含慢测试与制品生产；或按既有裁定显式选T2-lite并记理由）。

## 2 B线：类/枚举限定符成员缺失候选

### 2.1 问题事实（master树代码核实，第1轮评审逐条复验）

- 反查唯一入口`SubModulesDeclaringMember`（`src/compiler/BuildEnvironment.cpp:363`）：源码臂`ProbeLibrarySubtree`只取`SymbolIndex`文件级符号（`SymbolKind`仅Function/Type两值，扫描器只记录模块级函数头＋类型声明头，`include/nlang/langservice/SymbolIndex.h:59-62`）；制品臂`ImageDeclaresMember`只按五张顶层声明表的`<模块>.<成员>`键匹配（`:225-265`）。
- 限定符为类名/枚举名的链在`TryResolveQualifiedTypeValue`成员查不到时静默decline（`ExprResolverQualified.cpp:284-287`），落到`ExprResolverTypes.cpp:206`裸`Cannot resolve the field`。
- 盲区3：泛型模板行按擦除拼写键（裸名），键匹配看不见（`BuildEnvironment.cpp:208-210`注释自证）；盲区4：接口表无import list，占位行防护是**键形**而非档位——占位行按生产者的限定名键控（`VmBackend::RegisterForeignInterfacePlaceholders`，键形≠候选的`<模块>.<成员>`键）、自有行在前、行无内容；占位行wire上携带FA_Public，档位测试挡不住它（loader直接拒收FA_Default字节）。枚举式扫描须保持同等防护（B2评审轮事实修正：原「own-range＋档位挡住」及`:216-224`旧注释表述有误，注释已同批改）。

### 2.2 方案

**候选面＝限定拼写可达的成员**（挂账明言本批不得引入「错指路」，故不可枚举实例成员）：

- **制品臂（行枚举，零NCU bump——数据全部现成在wire上）**：
  - **类行**：`staticFields`（`CompiledStaticField`含name/access/isConst——实例字段表`fieldNames`**不得**作候选源，它是自有实例字段，不可经`Type.member`引用）；静态方法＝`methodIndices`中**静态位取函数行**`functions[idx].isStatic`（静态位**不在**`methodAccess`也不在`methodVirtual`——前者仅FA_*档位、后者仅virtual 0/1，`RegisterClassMethods.cpp:44-47`、`CompiledModuleStubMembers.hpp:87`）的项，并**跳过构造函数项**（构造函数也在`methodIndices`中，`CompiledModuleRecords.h:378-386`幽灵方法警告）。
  - **枚举行**：`enumNames`（常量，可见性随类型`enumAccess`）——**枚举方法不属候选面**（B3评审事实修正：文法`EnumMethod`无static臂，`Type.method`形态对枚举方法在调用与引用两形下均被拒——枚举即错指路，违背本行「不得引入错指路」的硬约束；枚举方法miss保持原措辞）。
  - **接口行**：`staticMethodIndices→functions`（静态方法）＋`constants`（接口常量）——**实例方法签名表（`instanceMethods`）不属候选**：实例方法须经接口类型接收者调用，不可经`IFoo.member`限定拼写引用（手册`interface.md:45`：经接口名可达的是`IMath.twice`/`IMath.base`两类）。
  - **struct行**：**无可枚举候选**——NLang的struct没有静态成员这一成员种类（文法`StructMember: StructField | StructCtor`仅字段＋构造函数，手册明言struct声明静态成员是编译期错误，wire上`CompiledStruct`无任何静态/方法表）。struct限定符的miss保持区别性措辞（如「type has no static members to name」），**不得**为凑候选而枚举实例字段——`pkg.Point.x`经类型名不可达，枚举即错指路。
  - **模板行**：类与接口的`isTemplate`行、struct的非空`typeParamNames`行（`CompiledStruct`无isTemplate字段，模板性由该表派生）与普通行同等枚举——盲区3由此天然覆盖。
- **可见性规则（两层门，缺一即错指路）**：第一层＝**属主类型行自身的access字节**（`cls.access`等；「note never advises a spelling the accessor's tier refuses」，`BuildEnvironment.cpp:170`）——私有类＋公开成员整体拒绝；第二层＝成员档字节（类静态字段`staticFields[i].access`、类方法`methodAccess`、枚举方法`enumMethodAccess`）。无成员档字节者随类型：枚举常量随`enumAccess`、接口成员随接口行。两层的public/protected同包规则与`OwnRangePubliclyDeclares`同款。
- **源码臂（扫描器扩展）**：`SymbolIndex`新增**类型成员记录**（静态/常量字段、方法头带访问档、枚举常量；记录集与制品臂候选面同构——接口实例方法与struct实例字段不记录），存储契约钉死：**独立存储区**，被既有四面孔（`Resolve`/`CompletePackage`/`Packages`/`HasPackage`）排除——否则成员名会污染现有模块级miss注记（`ProbeLibrarySubtree`匹配不看kind），或经`HasPackage`→`IsLibraryPackage`→`LongestKnownModulePrefix`劫持限定链路由（`ExprResolverQualified.cpp:40-65`）。**新增第三个`SymbolKind`值**保住IDE补全/hover面的`kind==Function`过滤。新查询面按「包→类型名→成员名」组织。
- **发射点**：新`MaybeLogTypeMemberHint`，挂**终态**miss两处——通用成员路径中接收者已解析为类型decl的标识符miss点（裸名回退的尾臂）与invoke失败臂（`FFR_FuncNameNotFound`）。限定类型值路由的decline臂**不**发射（B3评审High裁决：该decline非终态——通用路径仍可经模块变量臂解析该链，发射即把可编译代码判死；`type_member_module_var_resolves` exit=7回归腿钉死）；接入既有`LogReportedClassLevelDiag`去重键族防双报。措辞沿用D-9注记族；struct限定符miss的区别性措辞同族。
- **盲区4**：占位行防护＝生产者键形＋表序＋行无内容（非档位——占位行wire上为FA_Public，见§2.1盲区4修正），制品臂行枚举按同形延伸：类/枚举/函数表用own-range界，接口表靠键形比较。

### 2.3 裁定点

1. ~~枚举常量可见性~~**已裁**：成员无独立档，随类型`enumAccess`（wire注释`CompiledModule.h:473-484`在案；`FindAdmittedModuleType`先拒类型则成员问题不发生）。
2. 「成员存在但属主档位拒绝」臂：发可见性措辞还是静默——**留实施计划层裁**（真设计选择）。
3. 源码臂扫描器扩展对`module_import_tests`/`import_parse_tests`两qtest族的影响面——实施计划层补腿。
4. 嵌套限定（`pkg.Type.inner.M`深层链）成员提示是否截断到直接属主——**留实施计划层裁**。

### 2.4 验收

- e2e：类/枚举/接口三接收者的成员缺失各出候选注记（源码与制品两供给面）；**struct接收者出区别性措辞**（无静态成员面可点名，不出候选清单）；泛型模板行成员照常点名；私有类型整体不出注记；实例字段/构造函数/接口实例方法不出注记；
- 单测：`SubModulesDeclaringMember`新维度＋`SymbolIndex`新查询面＋四面孔排除契约的行为测试；
- 受影响面清单含**门禁侧诊断分类器**（`19c37f01`/`dbdc3a27`的channel/prefix分类腿可能被新注记族挪动）；
- IDE树qtest绿＋IDE树全量ctest；manual同步（诊断面变化进手册对应章节）；source_size_guard clean。

## 3 任务序与版本收口

- Task 0：合并门禁收尾（IDE树/ASan树构建＋ctest；与本spec评审并行）；
- Task 1-6：A线按L5→L7→L6→L2→L1→L3逐线评审＋修复批（每线评审报告→主会话核实→修复TDD→受影响族T0）；
- Task 7-11：B线实施计划→TDD实施（扫描器独立存储→制品臂行枚举→发射点→e2e/手册）；B线的RED用例写在A线修复后的树上（任务序天然保证）；
- Task 12：版本收口——VERSION/CHANGELOG（中英成对）/手册基线/新增ctest条目计时行登记/T2门禁（或显式T2-lite并记理由）＋慢测试统一跑。

## 4 风险与对策

- **审核输入错误风险**（第1轮评审实证过的失效模式）：范围表在派代理前必须经独立评审冻结，代理简报锚点由主会话从提交diff生成而非代理自查；
- **审核发现量大**：若某线High集中，修复批可溢出为独立小版本承载，B线不受阻塞——按「当版解决为主」尽量消化；
- **源码臂存储污染**（B线最大单点实现风险）：独立存储＋四面孔排除＋第三kind值，qtest两族＋IDE树全量ctest兜底；
- **错指路风险**：候选面两层可见性门（属主类型档＋成员档），e2e负例腿（私有类型、实例字段、构造函数）钉死；
- **两线并行度**：A线评审代理可并行（每线独立），修复批串行防冲突。
