# 方法级类型参数（泛型完善（五））＋打磨批三项 概要设计

版本：v0.13.20。状态：**已冻结（2026-12-11）**——两轮评审循环收敛（轮1控制器代行修 4 中级；轮2第三方独立评审 0 高 6 中全部修净，四条主干〔双槽核心/重路由/catch 原语复用/重释通道〕经独立推演成立，终判「一轮修改后可冻结」→修订完成即冻结）。
事实底座：六语言调研（2026-12-11，temp/t11/research_notes.md）＋两路仓内探针（泛型函数基础设施／打磨批面，2026-12-11，file:line 锚点已织入正文）。全部现状引文实测钉死，非推断。

## 〇、背景与版本承载

- 路线图条目（docs/roadmap.md:246）：成员方法声明自有类型参数（`List<T>` 上 `map<R>` 形态）；主要工作量在名字解析与调用点实参推断；v0.12.3「方法级类型参数非目标」裁定随本版推翻（合理性优先）；验收 e2e 钉推断与显式拼写两形态。
- v0.12.3 原裁定原文（docs/dev/generics_design.md:80-81）：「类成员方法级自有类型参数非目标（方法已乘类级T）」＋「不做表达式位置的显式实参调用语法（文法歧义治理成本远超收益）」。推翻论证：①六主流语言全部支持——Go 1.27（2026-08-19 发布，提案 #77273）补齐最后一块，且放行的恰是 NLang 方法形态（具名类型上的具体方法，接口方法仍禁）；路线图 246 行撰写时依据的 Go 旧立场已过期，此为补强非削弱。②「方法已乘类级T」不覆盖类无关的方法级参数化用例（`map<R>`——R 非类参数）。③显式拼写的「歧义成本」裁定先于扫描器探针机制存在——`obj.m<int>(x)` 形状今天已在武装集（探针终结符 `(`）且文法已按构造形状解析，前提消解。
- **现状修正（探针实证）**：游离函数的名后显式拼写**今天已存在**（`f<int>(x)` 裸形／`lib.f<int>(x)` 限定链形，经构造形状→改写器路径，见一.2）——0.13.1a D5「不引入 `max<int>(...)`」的裁定已在后续版本被实践推翻。（五）的显式拼写工作只剩**方法面**。
- **版本承载裁定**：v0.13.20＝（五）本体＋打磨批三项（catch 实例化解禁／default(T)／lambda 类型注解泛型拼写；路线图 248 行三项均系「把既有语义/既有机制拼写出来」的有界工作，量级并入成立）。（六）用户定义泛型 struct **不入本版**：路线图 247 行明文「实施前须独立概要设计评审」，per-instantiation 记录布局牵动序列化、深值比较、记录稳定化三族随布局走，是整版量级载荷，不满足「工作量不大」并入条件；按依赖序顺延独立设计环。裁定记台账。

## 一、现状面（探针钉死）

**1. 声明面（文法）**
- 游离泛型函数：类型参数表在**名字后、括号前**且为**必需括号形**——`TopGenericBareHeader: HeadType TT_Identifier TypeParams '(' ...`（nlang.y:1046-1069；注释 1037-1046：「A REQUIRED TypeParams bracket on arms of its own — NOT the optional TypeParamsOpt the class head uses」）；修饰符变体 `TopGenericModHeader`（nlang.y:1115-1153，8 臂）。约束内联在括号内逐参数：`TypeParam: TT_Identifier ConstraintOpt`（nlang.y:2428）、`ConstraintOpt: ':' TypeConstraint`（:2443）。`ApplyTypeParams`（nlang.y:512-528）把名字/约束拆成 index 对齐双向量挂声明。
- **成员方法今天不能解析类型参数表**：`ClassMember`（nlang.y:2792-2959）的全部方法臂（基础臂 2792、`'&'` 孪生 2806、NodeFlags 变体 2815/2823、AccessType Type 2832、KT_Void 臂 2850-2873）均无 `TypeParams`；构造器臂（2887-2910）与字段臂（2912-2959）不涉。`TypeParams` 只出现在 TopGenericBareHeader/TopGenericModHeader/类头（ClassDeclCore nlang.y:2330/2342）/接口头（2672）。
- 接口成员：`InterfaceMember: AccessType NodeFlagsNonEmpty Type TT_Identifier '(' FormalParamList ')' FunctionBodyOrSemi`（nlang.y:2695）——**无自有类型参数位**。

**2. 调用面（文法＋改写＋推断）**
- 裸调用 `f(x)`：`InvokeExpr: TT_Identifier '(' ConcreteParamList ')'`（nlang.y:3999）。接收者调用 `obj.m(x)`：`MemberExpr: Expression '.' InvokeExpr`（nlang.y:3971-3976）。值调用臂 nlang.y:3691-3693。
- **名后显式拼写（游离函数已有）**：`name<int>(x)` 先按构造形状解析——`Expression: QualifiedGenericReceiver '(' ConcreteParamList ')'`→SnNewExpr（nlang.y:3672-3680）；`QualifiedGenericReceiver = IdentifierExpr OT_TypeLt TypeList '>'`（裸）`| MemberExpr OT_TypeLt TypeList '>'`（限定链，nlang.y:3948-3969，v0.13.14 T5 注释）。随后改写器 `MaybeRewriteGenericFunctionCall`（ExprResolverGenericRewrite.cpp:72-101）：裸形经 `FindAdmittedGenericFunctionInAncestor`、限定形经 `MaybeRewriteQualifiedGenericCall`（:198-222，只认 `reg.ModuleFunctions` 模块限定游离函数），重写为 SnInvokeExpr＋`SetExplicitTypeArgHead`（:66）。语句位孪生臂 nlang.y:1535。静态接收者限定拼写 `S<int>.m()` 臂 nlang.y:3977-3984。
- **方法接收者显式拼写的缺口**：`obj.m<int>(x)` 同样解析为构造形状，但改写器不认方法接收者——落具名报错。机制面＝扩展同一改写族，**零文法新增**。
- 扫描器：探针武装集终结符 ∈ {`.`, `(`, `[`}（ScriptScanner.cpp:285）；`obj.m<int>(` 命中（终结符 `(`）；`>>` 拆分对 OT_TypeLt 生效（nlang.l:343-381）；身份救回 `m_bForceComparisonReads`（ScriptScanner.cpp:264）兜底比较链误判。
- 推断器：`InferTypeArgsForCall`（TypeArgInference.cpp:296-345）——实参静态类型对形参类型树逐叶合一（`UnifyFormalExpr`/`UnifyFormalLeaf`，占位符按序数绑定），返回位对赋值目标合一（`UnifyReturnPosition` :221）；元数来自 `TemplateTypeParamArity`（:285，读声明自有名字）。显式实参经 `m_explicitTypeArgs` 预置绑定（:319-323），头部经 `ResolveExplicitTypeArgHead`（ExprResolverInvokeMatch.cpp:48, 80-93 → `TryResolveGenericTypeArgs` ExprResolverGenericUse.cpp:49）。候选扫分：`ScoreInvokeCandidate`（ExprResolverInvokeMatch.cpp:194-220）泛型臂委派 `ScoreGenericCandidate`（ExprResolverGenericRewrite.cpp:244-281，元数门＋推断）；胜者实参随调用走 `SetInferredTypeArgs`（ExprResolverInvokeMatch.cpp:69）。**方法与游离函数共享同一 `MatchInvokeAgainst` 管道**（FindFuncByInvoke→MatchInvokeAgainst；方法候选经 CollectInvokeCandidates/WalkScopeChainForCandidates，ExprResolverInvokeScopes.cpp:110-165，类 NameDict＋超类链＋约束目标臂）。
- 重载：声明级允许共存（`SnFunction::ConflictedWith`，SnData.cpp:256-278——仅签名完全相同才冲突，调用点检测歧义；v0.13.20修复：签名经registry行恒等关系比较——占位符按表种类＋序数，实例化shell按模板＋实参树（shell的intern键还含类型实参引用标志位；数组token按秩＋元素行递归），值面比较前先比自有类型参数个数（同值面不同自有表＝合法重载族，高元成员未拼写全参时不参与推断）——同形泛型声明的重复不再逃逸，先前指针比较把重复读成合法重载，调用点全灭「ambiguous call」）；**同类内虚方法族禁混合签名**（`CheckVirtualNameUniformity`，ModuleBuilderMethodContracts.cpp:267-304——按名分派捡第一个同名方法）。

**3. 帧与分派**
- 帧隐藏描述符槽＝`CallFrame::instDesc`（CallFrame.h:39-46）：每帧一槽，全记录统一；`kInstDescNone=0xFFFF`/`kInstDescForwardCaller=0xFFFE`（BytecodeOps.h:9-10）。
- 补填三源规则（VmExecutorFrames.cpp:53-66, 76-111）：接收者头描述符胜出（实例方法，VmExecutorOpsCalls.cpp:169-176/227-231）；0xFFFE 继承调用方自身槽；表行索引对调用方帧组合。非泛型记录跳过整条规则。
- 体读取：`ContextInstDescOf()`（VmExecutor.h:1106-1108）返回执行帧槽；T 操作臂经 `ContextTypeArgOf(ordinal)`（VmExecutorOpsDescriptor.cpp:56-62）按序数取实参种类；组合行读同槽（VmExecutorOpsCompose.cpp:32,77）。
- 方法调用 opcode **无描述符操作数**：`OP_CallMethod(methodNameStringIdx, callParamBase)`（BytecodeOps.h:97）、`OP_CallMethodDirect(funcIdx, callParamBase)`（:98）、`OP_CallIntrinsic(intrinsicId, callParamBase)`（:99）按名/直调/内建均无 descIdx；`OP_CallStatic(funcIdx, callParamBase, descIdx)`（:64-67，无接收者直调带 descIdx——评审轮1修正：原稿锚点张冠李戴）。接收者头读槽的门＝`callee.isGeneric && callee.isInstanceMethod`（VmExecutorOpsCalls.cpp:173-175 直调臂、:227-231 按名臂）；OP_CallMethod 内嵌 intrinsic 臂（:215-218）与 native 臂（:221-225）**不压被调帧**（新操作数在两臂天然无处可装）。

**4. wire（NCU 2.33）**
- 函数记录已有 `isGeneric`/`typeParamNames`/`typeParamConstraints` 字段（CompiledModuleRecords.h:200；写者 ModuleSaverRecordsFuncs.cpp，读者 ModuleLoaderRecords.cpp）；约束块骑三类模板行（类/接口/函数，(四) D-4，NCU 2.33）。
- **方法与游离函数同一张函数表**（`methodIndices` 引用同一表，CompiledModuleRecords.h:296-307）；方法记录今天**恒写空名字表＋孤 0**：`FillGenericRecordMeta`（VmBackendSignatures.cpp:55-83）仅三类臂置 isGeneric（属主类行泛型／属主接口行泛型／`func.IsGenericDeclaration()` 游离函数臂），注释明言「Member records keep the empty vector: their parameters belong to the owner row」；写者 72-76 同语义。类行平行数组（methodIndices/methodAccess/methodVirtual）不携方法级类型参数信息。
- 实例化词典模型：单实现记录＋运行期描述符（「a generic free function has no mint throat」ExprResolverInvoke.cpp:409-410；「the template record serves every call; the row is what varies」EmitExprCore.cpp:287-292）；调用点行 mint `FreeCallDescriptorIndexFor`（DescriptorSpelling.cpp:215-227 → DescriptorRowIndexFor :148-177，按完整拼写 interned 去重）；类/接口实例化编译期 mint 两阶段发布（ExprResolverGenericInstantiation.cpp:244-288，`GenericInstanceRegistry::InstanceKey`）。
- `PushFrameCore` 帧清零：`fr.localsBuf.assign(func.localsSize, 0)`（VmExecutorFrames.cpp:97,140）；字符串 0 句柄＝不朽空串（VmExecutorStrings.cpp:6-9）——零初始化即默认值。

**5. 约束机器（(四) 交付面）**
- 面经 `ReadDeclaredConstraintFace` 按 `NK_Function`/`NK_ClassDecl`/`NK_InterfaceDecl` 三类开关（TypeParamConstraintChecks.cpp:81-113）；方法记录＝NK_Function——**机器面天然覆盖方法行**。
- 调用点门 `RejectViolatedFuncTypeArgs`（ExprResolverInvoke.cpp:414-417，注释「a generic free function has no mint throat, so this shared success tail … is its single checkpoint」——共享成功尾＝游离函数唯一检查点）；实参点门族＋开放位传递走查 `CheckOpenPositionTypeArgs`；惰性绑定 `ResolveTypeParamConstraintTargets`（Checks.h:237-242，幂等）；跨模块 stub 重建喂同一 pass。

**6. 打磨批三项现状**
- **catch**：`CatchClause: KT_Catch '(' Type TT_Identifier ')' Statement`（nlang.y:1919-1921）；Type 位含 OT_TypeLt 与普通 `'<'` 双开括臂（nlang.y:3319-3379，3389-3397 注释把 catch 列入「无歧义类型位置」）——**实例化拼写今天能解析**，随后被具名拒：`RejectGenericCatchType`（StatementResolverSwitchTry.cpp:350-365）——「catch type cannot be a generic instantiation: exception dispatch matches the template row and cannot tell instantiations apart」（:367-377 调用点，先于「catch 类型须 Exception 子类」检查）。运行期匹配＝类行索引走超类链（EmitStmtTry.cpp:105-114 求行＋`tryBlocks.push_back({tryStart, tryEnd, handlerPc, excClassIdx, catchOff})` :135-136；VmExecutorFrames.cpp:158-183 线性扫描首中即胜；`IsInstanceOrSubclass` 走 `superClassIdx` 链，VmExecutorOpsObjects.cpp:360-373）——**描述符全程未参与**。测试腿：tests/e2e/err_catch_generic_type.n（families/65-net-io-shutdown.txt:34 注册 `compile_error cannot tell instantiations apart`）。
- **default(T)**：`default` **已是保留字**（nlang.l:261 `KT_Default`；保留字表 01-lexical.md zh:34/en:45），文法现仅 switch 默认 case 用（nlang.y:2114-2118）——**关键词征用成本为零**，无 default 表达式节点/产生式/解析臂。默认值表＝specification/03-program-structure/declarations.md:87-104（整型0/float·double 0/bool false/char 码点0/string 空串/enum 底层0/struct 逐字段默认/引用型 null）；泛型 T 字段读默认值语义已写手册 §4.12.2（zh generics.md:33，en :60-67）。零值发射现状：标量/类/数组局部零初始化＝帧推帧清零（EmitStmtDecl.cpp:87-88「Class and array types start as null (0)」）；struct 局部＝`OP_AllocStruct`（:97-107）；struct 字段默认＝注册期 `ExtractDefaultValue` 逐字段（RegisterStructs.cpp:51-53）＋分配期 `MaterializeDefaultValue`（VmExecutorAlloc.cpp:69-83）；类字段默认＝解析期构造器注入（ClassFieldInitializerInjection.cpp）。
- **lambda 注解**：`ParenHeadType`（nlang.y:3535-3567）接受内建泛型实例拼写（`IdentifierExpr OT_TypeLt TypeList '>'`——仅扫描旗标集内建名）而**刻意省略普通 `'<'` 臂**（nlang.y:3516-3517）——用户泛型 `(Box<int> b)` 按比较表达式解析，到参数门 `InvalidLambdaParameterList`（ExprResolverLambda.cpp:25, 254-279；:267-270 具名报错）。手册已知限制条目在位（zh known-limitations.md:38，en :109-115）。泛型类型位置的中途 `IncGenericDepth` 孪生臂先例＝nlang.y:3322/3333/3442/3479（「the mid-rule IncGenericDepth … feeds it exactly like the base-position twin」）。

## 二、主流对照与取舍（调研 2026-12-11，出处见 temp/t11/research_notes.md）

| 议题 | 主流形态 | 裁定 |
|---|---|---|
| 支持面 | 六语言全支持（Go 1.27 补齐，仅具体方法形态） | **做**——路线图既定，0.12.3 裁定推翻（论证见〇） |
| 声明位置 | Java 返回前／C#·TS 名后／Swift 名与箭头间／Kotlin fun 后 | **名后**——随游离函数先例（`TopGenericBareHeader` 名后必需括号形），`TypeParams` 非终结符复用 |
| 调用点显式 | Java 见证形 `obj.<T>m(x)`；C#/TS/Kotlin 名后形；Swift 仅推断 | **名后形 `obj.m<int>(x)`**——随游离函数既有名后形（构造形状→改写路径已解析该形状）；Java 见证形无仓内先例、与名后声明形错配，不做 |
| 推断 | 六语言推断为主；**部分推断零支持**（全推断或全显式） | 推断臂为主＋显式全量拼写；部分推断不做 |
| 推断合一 | C# 精确匹配（v0.13.1a 已采） | 沿用既有合一（T 直接出现／`T[]`／嵌套实例化逐层／仅返回位从赋值目标） |
| 同名遮蔽 | Java 允许（JLS 8.4.4，lint 反对）；C# 允许但警告 CS0693、形参同名硬禁 CS0412 | **同名拒绝**——NLang 无 lint 层，编译期拒绝是唯一保护点；先例＝成员名与类型参数名冲突既已拒（generics_design.md:62-63），规则镜像扩展 |
| override | C# 界面不得改、约束继承不得重述（CS0460）；Java 桥方法 | **同形类型参数表方可覆盖**——按名分派捡第一个同名记录，签名双射的自然延伸；虚方法族签名统一性（CheckVirtualNameUniformity）扩展到类型参数形状 |
| 接口成员 | Java/C#/Kotlin/TS 允许；Go 1.27 明确禁（分而治之） | **v1 递延**——Go 1.27 同形先例；接口成员签名经实例化窗口克隆（FillInstanceWindow/FillInstanceMembers），方法占位符穿越克隆是独立机制问题＋无主线用例；记 roadmap 递延 |
| 泛型构造器 | Java 允许、C# 禁 | **非目标**——`new` 位推断是独立面，C# 同拒先例 |
| 约束 | Java/C# 方法类型参数可带约束 | **做**——(四) 机器按行携带且按 NK_Function 开关，方法行＝函数行天然复用（现状面 5） |
| 静态方法 | C#/Java 泛型 static | **做**——无接收者直调臂（OP_CallStatic 已带 descIdx），与游离函数同形 |
| 运行期 | Java/Kotlin 擦除；C# reified；NLang 词典模型 | **词典模型不动**——单记录＋帧描述符，按名分派天然相容，无 Go 式无界实例化问题 |

## 三、设计

- **D-1 声明文法**。成员方法臂族增**必需括号孪生态**（随 `TopGenericBareHeader` 先例——必需 `TypeParams` 各自成臂，不用类头的 `TypeParamsOpt`，nlang.y:1037-1046 注释纪律）：`R m<R>(R x)` 形；覆盖基础臂/`'&'`/NodeFlags/KT_Void 各变体（nlang.y:2792-2873 全枚举在实施计划展开）。约束拼写沿 (四)（`TypeParam: TT_Identifier ConstraintOpt` 复用）。构造器臂（2887-2910）不动（非目标）。**接口成员不动**（递延，见对照表）。扫描器零改动（声明位 `<` 无比较歧义）。文法冲突按既定台账纪律首任务钉计数。
- **D-2 调用点两形态**。
  - **推断臂（主路径）**：`obj.m(args)`——候选经既有 `MatchInvokeAgainst` 管道；被调签名含方法占位符叶时走 `ScoreGenericCandidate` 元数门＋`InferTypeArgsForCall` 合一（机制全部既有；方法候选只需携带自有名字表，`ApplyTypeArgs` 已在声明上挂对）。**方法推断只合一方法自有参数**：类级参数在具体实例化接收者上已被实例化窗口签名克隆替换（FillInstanceWindow），开放接收者上经帧上下文流动——两者都不进调用点推断。**func 值实参签名合一腿既有**（轮2 M5 实证：func 类型＝合成 SnClassDecl 实例化，UnifyFormalInstantiation 逐参递归合一——`list.map(func)` 招牌用例机制链在位；「func 形参携方法占位符」零语料，记待实施期验证）；**未注解 lambda 实参不参与方法参数推断**（lambda 无签名——用户面语义：R 须由其他实参、注解或显式拼写钉定，推断失败诊断文案面覆盖）。产出方法实参→mint 方法行进帧方法槽（D-4）。
  - **显式拼写臂**：`obj.m<int>(x)`／`this.m<int>(x)`／静态 `S.m<int>(x)`——文法零新增（已按构造形状解析），扩展 `MaybeRewriteGenericFunctionCall` 改写族增方法接收者三形态（值接收者实例方法／`this`／类名接收者静态方法）；改写后同样走显式头解析＋合一收尾。游离函数既有裸形/限定链形零变化。全量拼写（部分推断零主流支持）。推断失败诊断具名＋提示拼写形态（沿 D5 文案族）。
  - **改写优先序**：构造形状解析先于方法改写——既有先例（游离函数同路径）已裁定「构造读失败才改写」，方法臂继承同序（实施计划以现行 MaybeRewriteGenericFunctionCall 入口次序为准）。
- **D-3 名字规则**。方法类型参数名与类类型参数名同名拒；与形参名同名拒（CS0412 先例）；与成员名同名拒（generics_design.md:62-63 先例镜像）；与局部名交互按类级类型参数现行规则镜像（实施计划首任务实测钉死现行规则再镜像，不新造语义）。作用域：方法体内方法参数表优先，类级同名不可达（同名已拒，实际无遮蔽语义面）。
- **D-4 帧与分派（核心新机制面）**。裁定＝**双描述符槽，全记录统一**：
  - 语义分工：**槽一＝属主上下文**（泛型类成员＝类级实参，补填规则零变化——按名臂接收者头、静态臂调用点行、转发 0xFFFE 继承调用方槽一；游离函数＝恒空）；**槽二＝自有类型参数**（自有类型参数的游离函数与成员方法，一律调用方装配）。游离函数从「槽一装自有参数」**重路由到槽二**——统一「自有参数居槽二」不变量，消除两套槽义（词典模型不动，全部产物同批重编译，无兼容载荷）。
  - 帧：`CallFrame` 增第二槽（`instDesc` 旁 `ownDesc`）；帧布局 `__this｜形参…｜属主槽｜自有槽｜帧带区`（具体槽位实施计划定）。
  - 装配：**方法调用 opcode 增描述符操作数**——`OP_CallMethod`/`OP_CallMethodDirect` 增 `ownDescIdx`（自有参数方法＝表行索引，非泛型方法＝`kInstDescNone`，0xFFFE＝继承调用方槽二）；`OP_CallStatic` 增第二操作数（原 `descIdx` 续装属主槽）；（冻结后修订〔实施计划轮1 M1〕：out 孪生 opcode 已于 NCU v2.22 随 outMask/PTDF_Out 一并移除、`OP_CallFuncOut` 从未存在——无 out 臂可扩，本版仅扩三现存调用 op）；**委托/函数值通道对自有参数方法绑定期具名拒绝（v1，轮2 M2）**——`MakeBoundFunc`/`MakeVFunc` 恒写 kInstDescNone、无自有参数传递通道（其「descriptor rides the receiver-head channel」注释对自有参数方法为假），绑定期拒绝优于「编译过→运行期宿主错误」（OpMakeFunc 对泛型目标要求配对行的先例；实施计划核绑定期入口位点）。槽二两源规则＝表行对调用方帧组合／0xFFFE 转发／0xFFFF 空。OP_CallMethod 内嵌 intrinsic/native 臂不压被调帧，新操作数在两臂忽略（无帧即无槽）。
  - 序数编码：T 操作臂操作数（`ContextTypeArgOf` 的 paramOrdinal）携**槽选择位**——编译器在作用域解析期即知引用是类级 T 还是方法 T，编码进操作数（**轮2 M6 定形：高位置位封每表 127**——(四) op 族 paramOrdinal 实走 u16 wire、u8 只是读取端值域〔VmExecutorOpsDescriptor.cpp:56 读取端签名〕，高位置位零 wire 变更，拓宽 u16 须付 9 个 op 的格式变更不值；**语言面收窄 255→127 必须显式化**：序数 128-254 在高位置位方案下会静默变槽二标记，故 `kMaxGenericTypeParams` 改 127＋手册声明＋超限诊断具名，不埋在实施计划）；运行期按位路由到槽一/槽二，零查表。运行期改动收敛为「单口路由＋帧双格＋两直读点新口」——经 `ContextTypeArgOf` 的全部 T 操作臂与 (四) 10 op 臂自动跟随；**直读** `ContextInstDescOf` 的位点（组合行 VmExecutorOpsCompose.cpp:32,77；元素行 mint，OP_AllocArrayN 族 BytecodeOps.h:103-108——泛型方法体内 `T[]` 的元素行读对槽）须增槽二口（`ContextOwnDescOf` 同构）。签名类型树中的占位符叶、组合行转发项同编码。
  - wire：`typeParamNames`/`typeParamConstraints` 既有字段从「方法记录恒空」扩为「自有参数方法写实」（写者门 `FillGenericRecordMeta` 增第四臂＝方法自有参数；ModuleSaverRecordsFuncs.cpp:72-76 语义同步）；**新增 `methodOwnGeneric` 位**（评审轮1裁定修正：`isGeneric` 保持既有三臂判定零改动——它驱动槽一补填门 `callee.isGeneric && callee.isInstanceMethod` 的接收者头读〔VmExecutorOpsCalls.cpp:173-175〕，若同时承载「自有参数」语义，非泛型类上的泛型实例方法会在该门读非泛型类实例头＝垃圾读；新位驱动槽二装配与读取路由）。**NCU minor 升 2.33→2.34**：记录结构扩展（methodOwnGeneric 位＋方法记录非空名字表）＋D-8 tryBlock 结构扩展，同批一次升版。
  - GC：两槽同为模块级 interned 描述符指针，非堆对象——与槽一同规零新增（CallFrame.h:43-45 注释明文「Host memory — never GC-scanned」）。
- **D-5 约束参与**。方法自有约束：(四) D-1 拼写＋`ApplyTypeParams` 拆挂；声明面三类开关 `ReadDeclaredConstraintFace` 按 NK_Function 天然覆盖；检查落点＝调用咽喉 `RejectViolatedFuncTypeArgs`（共享成功尾扩展读方法自有约束，ExprResolverInvoke.cpp:414-417 单检查点先例）；开放位传递 `CheckOpenPositionTypeArgs` 与跨模块 stub 重建（函数行臂既有）自然覆盖。违反诊断沿 (四) 文案族。
- **D-6 override 契约**。签名双射扩展：类型参数表同形（数量同＋逐位占位符**序数等价**——轮2 M1 定形：既有签名比较全链指针比较〔TypeExprsIdentical，ModuleBuilderMethodContracts.cpp:44-52〕，override 两侧各自声明的占位符叶是指针不同节点、指针比较恒假（今天零正腿语料故从未暴露），比较器须增占位符位「叶为占位符＋声明内序数相等」等价臂；**类级参数叶同序数化等价**〔scope 裁定：类参数表在 override 契约下同形，序数即身份——类 T 叶与基方法类 T 叶按序数比较，非指针〕）；约束从基方法继承、不得重述（CS0460 站队）；`CheckVirtualNameUniformity` 扩展——虚方法族不得混排类型参数形状（按名分派捡第一个同名记录，形状混排即槽错读）；接口完备性走查同扩；**带自有类型参数的方法不得实现接口方法**（评审轮1补：v1 接口成员无自有类型参数〔递延〕，按名分派下实现方界面必与被实现方法等价——C# 同形规则「接口实现不得改界面」；违反具名诊断）。不同形覆盖具名诊断。
- **D-7 递延与非目标**（逐条独立理由）：接口成员自有类型参数（Go 1.27 分而治之先例＋克隆窗口穿越问题，记 roadmap 递延，不入手册已知限制）；泛型构造器（C# 同拒）；部分推断（零主流支持）；Java 见证形（无先例、与声明形错配）；`T x = default(T)` 本版仍拒——放开是独立语义扩展非拼写既有语义，但 (四) 的 T 字段拒绝文案与 D-9 落地后不再自洽（「无有意义 T 初值」），文案分臂改述（(四) M-6 同纪律）。
- **D-8 打磨批1：catch 实例化解禁**。语义：`catch (Box<int> e)` 按实例化身份匹配。机制：`RejectGenericCatchType`（StatementResolverSwitchTry.cpp:350-365）**只解除闭合实例化臂**——该门今天是 `IsGenericInstantiation() || IsTypeParamPlaceholder()`（:358）双形状拒；轮1裁定裸类型参数 `catch (T e)` 维持拒绝（种类依赖的动态匹配是独立语义面），轮2 M3 钉死**解禁仅限闭合实例化**（实参叶全部具体——tryBlocks 是静态结构，开放叶实例化如 `catch (Box<T> e)` 的描述符行无法按帧 mint，放行即静默永不接住；开放叶实例化与裸类型参数同臂维持拒绝，诊断分臂改述）；解除后「catch 类型须 Exception 子类」既有检查对实例化类型放行到其模板行；`tryBlocks` 条目增 `excDescRowIdx`（u16，0xFFFF＝无实例化约束——非泛型 catch 零变化）；运行期匹配＝既有类行超类链走查（`IsInstanceOrSubclass` 不动）＋条目有描述符行时**追加实例化身份判定**——复用 `as` 转型既有实例化身份原语族（VmExecutorOpsCastEnv 族，v0.13.15 种类模型 v2 后描述符已是完整对象身份；子类实例化两形态〔`MyBox<int>` 实例对 `catch (Box<int>)`〕经验证与转型语义一致——转型族走环境穿线非行同一性），保证 catch 与转型两表面一语义。验收：`throw new Box<int>` 被 `catch (Box<int>)` 接住、`catch (Box<string>)` 不接；裸类型参数与开放叶实例化仍拒；既有 e2e 腿 err_catch_generic_type.n 翻正（或按跑腿惯例改写为正向腿＋新负腿）。
- **D-9 打磨批2：default(T)**。语义＝既有默认值表的显式拼写（declarations.md:87-104 全表）。文法：`Expression` 增 `KT_Default '(' Type ')'` 主表达式臂——`default` 已是保留字（nlang.l:261），**零征用成本**；Type 位含普通 `'<'` 臂（nlang.y:3319-3379 无歧义类型位置家族，catch 同族），`default(List<int>)` 零扫描器改动可解析。解析：具体类型→编译期按种类定值（整型/float/bool/char/enum 常量；string 零句柄＝不朽空串（VmExecutorStrings.cpp:6-9）；引用型 null＝0；struct＝`OP_AllocStruct` 既有零值发射（EmitStmtDecl.cpp:97-107 先例））；类型参数 T（开放位）→新 op 臂 `OP_Default_T`（随 (四) op 家族机理；轮2 M4 补：**操作数与 T 操作臂同构携槽选择位**——「读帧描述符」成文于单槽世界，双槽下按引用来源路由：方法自有 T 走槽二、类级 T 走槽一，与 D-4 序数编码同一套规则；读对应槽按序数取实参种类，运行期种类分派产零值——struct 种类经种类模型身份定行后零值分配）。验收：逐类型族默认值＋泛型体内 `default(T)` 随实例化种类＋各类型与既有零初始化读值一致性腿。
- **D-10 打磨批3：lambda 注解泛型拼写**。主路径＝**既有 `FoldBareIdentifierParams` 箭头后重释通道扩展**（评审轮1改判：`int& x` 先按二元到达、箭头确认后重释的先例，nlang.y:3524 注释）——`(Box<int> b)` 今天按比较表达式到达为二元树，箭头确认 lambda 读法后把该树重释为 SnGenericTypeExpr＋参数名；嵌套拼写内层经扫描旗标名使深度计数生效、`>>` 正确拆分。**零文法改动、零冲突面**。不采「ParenHeadType 增普通 `'<'` 臂」——该形状系 3516-3534 头注释明文排除项（「'.'、'&'、'<' 在 twin 的标识符状态无类型侧存活性……保持 twin 无冲突」＝既定工程决策非疏漏），且 OT_TypeLt 在此位形探针无法武装（参数名标识符跟在 `>` 后不属终结集 {`.`,`(`,`[`}）。若重释通道实施证明形状不可判（深层嵌套二元树歧义等），该项整条退回已知限制（打磨项不阻版，回退裁定记台账），其余两项不受牵连。验收：注解实例化拼写编译过＋既有 bare 项/内建泛型注解/比较链三族零回归。
- **D-11 版本承载**。（六）泛型 struct 不入本版（〇节裁定）；打磨批三项随本版交付；roadmap 248 行三项交付记录随收口更新。

## 四、验收面（e2e 腿清单，实施计划逐腿展开）

- **推断族**：具体实例化接收者上 `map<R>` 各返回/参数位形态；嵌套实例化合一；仅返回位从赋值目标推断；**func 值实参签名合一腿（map 招牌用例）**；未注解 lambda 实参单独在场时推断失败具名诊断；推断失败具名诊断。
- **显式族**：`obj.m<int>(x)`／`this.m<int>(x)`／静态 `S.m<int>(x)` 全过；游离函数既有显式形零回归；部分拼写拒；比较链 `a < b > (c)` 身份救回零回归。
- **约束族**：方法参数 `R: number`/`R: Pred` 声明＋违反点诊断＋跨模块（stub 重建臂）。
- **override 族**：同形类型参数表覆盖过；数量/形状/约束重述三负腿。
- **名字族**：与类 T 同名拒、与形参同名拒、与成员名同名拒。
- **槽二族**：泛型方法读自有 T 各种类运算（(四) 10 op 臂对方法参数生效）；开放位转发（泛型方法内调泛型方法，T 流入方法实参）；**泛型方法递归调用自身（R 经 0xFFFE 转发链跨帧正确性）**；泛型类上的泛型方法双参数空间并存（类 T 走槽一、方法 R 走槽二）；非泛型类上的泛型实例方法（isGeneric 拆分位正反腿）；**自有参数方法绑定到委托/函数值被拒（绑定期具名诊断）**；游离函数重路由后既有全语料零翻。
- **回归族**：非泛型方法零变化（帧零变化＋opcode None 操作数）；(四) 全语料不翻；`S<int>.f` 限定拼写族零变化；虚方法族按名分派零回归。
- **打磨批族**：catch 实例化接住/不接住两腿＋裸类型参数与开放叶实例化仍拒腿＋非泛型 catch 零变化；default(T) 逐类型族＋开放位腿；lambda 注解实例化拼写腿＋既有三族零回归。
- **手册与版本**：泛型章方法级类型参数节＋default 表达式节＋catch 节修订＋lambda 已知限制解除，双语言同步（已知限制条目 zh:38/en:109-115 撤除）；VERSION/CHANGELOG；NCU 2.34 门禁腿；基线刷新。

## 五、风险与开放问题

- R1 文法冲突：成员方法孪生臂增量（必需括号形随先例，预计低危）；D-10 已改判重释通道（零文法改动），风险面转移为「比较树→类型头重释的形状可判性」（有既定回退）。
- R2 opcode 操作数扩展面广：OP_CallMethod/OP_CallMethodDirect/OP_CallStatic/out 孪生/委托通道逐臂同步——ncc/nvm 联锁，漏臂即位错读（按 9e/9f 全臂同步纪律逐臂清单化）；intrinsic/native 臂不压帧、新操作数忽略（非漏臂）。
- R3 序数槽选择位编码：**已定形（轮2 M6）**——高位置位封每表 127，零 wire 变更；语言面上限 255→127 收窄随本版显式化（kMaxGenericTypeParams 改 127＋手册＋超限诊断），不埋实施计划。
- R4 游离函数槽一→槽二重路由波及面：全部既有泛型游离函数语料重编译（无兼容载荷，但语料级重基线须全绿）。
- R5 约束机器死角审计：`ResolveTypeParamConstraintTargets` 属主作用域对方法自有参数的绑定域（方法体作用域 vs 类作用域）。
- R6 实例化窗口克隆保留方法占位符：`FillInstanceWindow`/`SubstituteTypeExpr` 须只替换类级叶、方法级叶原样穿越（8e-3/8e-4「ResolveFieldExprAs 覆盖」家族陷阱同类）。
- 开放问题（实施计划定形）：①槽二帧内具体槽位与 `AllocParamsAndDefaults` 布局；②改写族方法三形态的解析入口次序与构造读失败的判定次序；③D-8 转型原语族的具体接口形态；④D-9 struct 种类开放位的行定位。

## 六、评审与修订记录

- 2026-12-11：初稿。探针两路事实织入；游离函数显式拼写现状修正（0.13.1a D5 已被实践推翻，(五) 显式工作收窄到方法面）。
- 2026-12-11：评审轮1（报告 temp/t11/review_round1.md）。独立评审代理死于配额 429（重置窗口 11:34），控制器代行＋11 处锚点 Read 实证。修正：F1 opcode 锚点张冠李戴（CallStatic 实为 BytecodeOps.h:64-67）；F4 D-10 主路径改判（ParenHeadType 普通 `'<'` 臂系 3516-3534 头注释明文排除项，改走 FoldBareIdentifierParams 箭头后重释通道＝`int&` 先例，零文法改动）；F9 D-6 补「自有参数方法不得实现接口方法」；F10 isGeneric 双语义拆分（新增 methodOwnGeneric 位，原「isGeneric 语义含自有参数」字面实施会在非泛型类泛型实例方法上垃圾读接收者头）；低级五项（intrinsic/native 臂无帧注、compose/元素行直读点新口、GC 注释背书、递归验收腿、ContextTypeArgOf u8 签名实证）。
- 2026-12-11：评审轮2（第三方独立评审，报告 temp/t11/review_round2.md）。**终判：一轮修改后可冻结（0 高 6 中）**——四条主干（D-4 双槽核心、游离函数重路由、D-8 原语复用、D-10 重释通道）经独立推演全部成立。修净：M1 D-6 占位符比较须新「种类＋声明内序数」等价臂（既有比较全链指针比较，override 两侧占位符叶指针恒假——今天零正腿语料从未暴露）＋类级叶序数化 scope 裁定；M2 委托/函数值通道对自有参数方法绑定期具名拒绝（MakeBoundFunc/MakeVFunc 无传递通道，OpMakeFunc 先例）；M3 catch 解禁钉死「闭合实例化」（开放叶实例化 `catch (Box<T>)` 的描述符行无法静态 mint——tryBlocks 静态结构，放行即静默永不接住）；M4 OP_Default_T 操作数携槽选择位接 D-4 路由（「读帧描述符」成文于单槽世界）；M5 func 值实参合一腿实证既有＋验收补 map 招牌腿＋未注解 lambda 不参与推断语义写明；M6 序数高位置位封 127 定形（(四) op 族实走 u16 wire、u8 只是值域——高位置位零 wire 变更；语言面 255→127 收窄随本版显式化，防序数 128-254 静默变槽二标记）。修订完成，spec 冻结。
- 2026-12-11（冻结后事实修订，实施计划轮1评审发现）：计划轮1第三方评审（报告 temp/t11/plan_review_round1.md；判决「一轮修改后可冻结」——四条设计主干〔双槽核心/重路由/catch 原语复用/重释通道〕经独立验证全部成立，2 高 4 中 9 低均为计划完备性缺陷并已全部折入计划）发现 spec 两处引述过期：① D-4 装配节「out 孪生臂（9e 家族）同步扩」——out 三 opcode（OP_CallStaticOut/OP_CallMethodDirectOut/OP_CallDelegateOut）已于 NCU v2.22 随 outMask/PTDF_Out 移除、`OP_CallFuncOut` 从未存在，改述为「仅扩三现存调用 op」；② 一.6 catch 节 RejectGenericCatchType 定义行锚点 344→350 漂移修正。另经评审证据澄清：D-10「嵌套拼写」成立的范围是扫描旗标名头（内建），用户泛型嵌套仍扫描断（该残余以收窄条目形式留手册，实施计划 Task 11/13 已按此收口）。语义裁定零变化。
