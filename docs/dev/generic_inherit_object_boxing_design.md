# 泛型继承实例化基类与Object完整装箱面（v0.13.15）概要设计

状态：评审收敛（2026-11-30；三轮评审当日相继完成，继承半场第三轮复核通过——事实清单18语料独立重跑全部复现、D-C映射裁定经对抗推演成立、装箱半场（§四D-G/D-I/D-J/D-L）无中高级问题；继承半场两条Critical与六个Medium全数吸收，评审语料收编temp/g15_review/，详见文末评审记录）。范围＝路线图v0.13.15条目：9）类继承泛型实例化作基类（含0.13.1概要设计D1遗留的「定义模板参数→对象描述符实参位」映射裁决）；struct进`Object`位（含「装箱副本还是记录引用」裁决，用户指示2026-11-30扩为struct/interface/func三族一并收口）。事实底座：temp/g15_probe/（2026-11-30探针矩阵，18个语料，含对照腿）；0.13.14交付后的机制面（RTK_GenericInst叶、限定泛型拼写、v2.25 implements边TypeDesc、v2.26模板行尾）；docs/dev/generic_signature_design.md（0.13.14）；docs/dev/value_type_reference_design.md（`&`表示与记录稳定化，0.13.9交付）；主流取证（ECMA-335实例化类型携带运行期恢复确切类型的充分信息、泛型基类extends子句携带对声明类型自身形参的实例化；C#装箱＝复制语义、拆箱复制出、错型InvalidCastException；Java擦除、TS结构化）。

## 一、缺陷清单（全部实测钉死，2026-11-30探针）

1. **类继承位文法缺泛型臂**。`class Sub : Box<int>`与`class Wrap<T> : Box<T>`均语法错误，报错精确落在`<`记号（g1/g2语料）。`ClassInheritOpt`只有`':' TypeName`臂（nlang.y:2351）；`TypeName`与`as y < z`比较拼写共用LALR归约、不能直接加泛型臂（ImplementsName注释载明该约束）——同族先例`ImplementsName`的四臂形态（裸名/限定×OT_TypeLt/plain-`'<'`＋mid-rule `IncGenericDepth`，0.13.1c＋0.13.14 T5）即本项模板，类继承位与implements位同样无歧义（`':'`后的`<`只能开类型实参）。
2. **struct三入口拒绝进`Object`**。初始化与赋值报`Incompatible type "p"`（s1/s3语料），实参报`Argument 1 of "take" has type "struct Point"; "class Object" expected.`（s2语料；实参入口另有钉语料tests/e2e/boxed_arg_struct_reject.n，manifest:373——本版交付后该钉翻转，见§五）。拒绝点＝`CastInfo.cpp`的Object臂只收标量族＋string（`(ScalarPrimIndexOf(srcKind) >= 0 || srcKind == NK_String)`），struct落`TCK_None`。运行时表示＝`RTK_Boxed`槽（slot[0]=typeTag、slot[1]=值位）；GC现状（第一轮评审L1勘正）：`MarkBoxedPayload`（VmExecutorGCMarks.cpp:16-19）已trace装箱string的载荷句柄，实际跳过规则是「标量载荷跳过＋string载荷已trace」——struct箱是第三臂（载荷记录句柄trace），非从零开洞。
3. **interface值进`Object`拒绝**。`Argument 1 of "take" has type "interface Greeter"; "class Object" expected.`（s5语料）。出向`o as Greeter`同样编译期拒绝：``Invalid cast: `class Object as interface Greeter` is not allowed.``（s8语料，TCK_None路径）。
4. **func值进`Object`拒绝**。`Argument 1 of "take" has type "class func<Int32, Int32>"; "class Object" expected.`（s6语料，经具型局部变量绕开func引用的期望类型门后仍是Object转换拒）。出向更早死于文法：`o as func<int, int>`语法错误（s10语料）——0.13.14的as位限定臂只收具名/限定拼写（AsGenericTarget族），函数类型拼写`func<...>`无臂。
5. **数组入`Object`实现已通、手册宣称拒绝**。`Object o = nums; int[] back = o as int[];`编译运行全通（s7语料，len=3），实参入口同通（s4语料）——手册§4.11.1「数组……不可赋值给`Object`」与实现矛盾，§4.11.4的出向描述则是准确的。裁定：实现为准、手册§4.11.1的数组列举随本版勘正（主流一致：C#/Java数组皆对象，数组本就是记录句柄，入Object零成本）。
6. **装箱值的equals是恒等语义**。`Object o = 5; Object other = 5; o.equals(other)`返回0（s11语料）——与C#装箱值相等语义相反（`((object)5).Equals((object)5)`为true），与本语言容器深值比较先例（0.13.9期③，`List<struct>.contains`值相等）不一致，也违背手册「equals返回1当两者指代相等对象」的值承诺在装箱面上的自然读法。裁定随§四D-J收口。

7. **基类构造链是文档化既定语义、非缺口**（c1–c4语料，2026-11-30）：`super(7)`显式基构造链工作（c1打印7）；派生类无论有无显式构造器，无`super(...)`时基类构造器一律不运行（c2/c3打印0）——手册§4.8.6明文裁定「祖先的构造器不会自动调用：没有显式`super(...)`时，继承的字段保持其默认值」，与C#/Java的隐式链调是有意的语义分歧，本版**不引入**隐式链。c4对照（solo类构造器打印3）确认机制健康。泛型基的构造面因此只是`super(...)`的解析通道问题：实参按位匹配**实例化基的构造器**（封闭形`super(5)`匹配`Box<int>(int)`；开放形`super(v)`的实参类型T经壳代换解析）——本版须验证该解析对壳构造器工作，无新机制设计。探针纪律再证：c1首轮裸声明成员全部「not accessible」假象（构造器/方法默认私有，0.13.14 M族教训的再次应验）——探词语料一律显式public。

8. **显式`Object`基今天合法**（第一轮评审M4，k3语料）：`class Sub : Object`编译运行全绿——手册§4.8.5只规定无显式基类的类隐式扩展`Object`，没有显式基禁止；face基拒绝为真（k4语料：`"String" is a builtin face class; it cannot be extended`）。初稿「显式`Object`基拒绝维持」钉的是不存在的现状。裁定：维持合法（主流一致——Java `extends Object`、C#显式`object`基、TS `extends Object`皆合法），负钉清单删除该项。
9. **泛型体Object入口对struct是句柄直通**（第一轮评审I1，k1语料）：泛型体内`Object o = tValue;`（T绑struct）编译运行全绿——直通记录句柄、无拷贝。这是与具体代码语义的潜在不一致（字典模型「一体一律」原则要求共享体与具体实例化行为一致）；本版D-K补struct箱臂后该形转为装箱副本——对今天绿的形是行为变更，CHANGELOG标注＋验收钉带拷贝独立性断言。
10. **struct出向拒绝**（评审I2补引，s9语料）：``Invalid cast: `class Object as struct Point` is not allowed.``——D-H出向设计的缺陷面grounding。

对照健康位：开放T实例化作模板类字段类型全通（g3对照腿——`class Wrap<T> { Box<T> b; }`编译运行绿）；implements位实例化边同模块健康（0.13.14已修）；装箱标量`toString`/`getHashCode`可用（s11）。

## 二、主流语言对照与取舍（延续用户裁定原则：按主流支持程度）

| 议题 | C# | Java | TypeScript | 裁定 |
|---|---|---|---|---|
| 类继承泛型实例化作基类（封闭形`class Sub : Box<int>`） | 支持（封闭构造类型可作基类） | 支持 | 支持 | 引入（条目9本体） |
| 开放形`class Wrap<T> : Box<T>` | 支持（基类实例化引用自身形参，IL extends携带`Box<!0>`） | 支持（运行期擦除为裸Box） | 支持 | 引入；NLang运行时非擦除（描述符带实参），取.NET式结构性编码，Java式擦除不适用 |
| 基类携带实参的线编码 | 类布局父类型即实例化签名（GENERICINST族） | 无（擦除） | — | 取D3 implements边同构编码（每边TypeDesc），见D-D |
| struct进Object | 装箱＝**复制**（箱与源独立、拆箱复制出、错型InvalidCastException） | 无用户值类型 | 无struct | **装箱副本**（见D-G四条理由） |
| interface/func进Object | 皆引用类型，赋值即引用（无装箱） | 皆对象 | 皆对象 | **句柄直通**（interface/func值运行期本就是记录句柄，无装箱语义可言） |
| 装箱值equals | 值相等（`((object)5).Equals((object)5)`为true） | `Integer.valueOf(5).equals(...)`值相等 | — | 装箱值统一值相等（标量箱行为变更，CHANGELOG标注，见D-J） |

## 三、继承实例化基类设计

- **D-A 文法**：`ClassInheritOpt`补四臂，逐字镜像`ImplementsName`——`IdentifierExpr OT_TypeLt TypeList '>'`、`IdentifierExpr '<' {IncGenericDepth} TypeList '>'`、`QualifiedType OT_TypeLt TypeList '>'`、`QualifiedType '<' {IncGenericDepth} TypeList '>'`；既有`':' TypeName`臂维持（非泛型基）。臂挂使用位自身产生式、不上`TypeName`（该约束维持）；类继承位`<`无歧义（同implements位），扫描器零改动。冲突增量逐状态入台账。封闭形与开放形共用同一文法臂——文法不区分实参是否含类型参数名，开放性由resolver按名字解析归类。
- **D-B resolver**：基名经泛型使用路径解析（SnGenericTypeExpr→既有实例化复制管线，GenericInstanceRegistry）。**封闭形**`Box<int>`：Sub（非模板、自有行）声明行`SuperClass`绑`Box<int>`实例化壳，与`implements Wrapper<int>`绑实例化接口（0.13.1c先例）同构。**开放形**`class Wrap<T> : Box<T>`：Wrap模板行声明期绑的是**开放边**——声明期校验（实参中的名字须可解析为本类类型参数或封闭类型）；开放边不落任何「每实例化点」记录——字典模型下实例化不产生独立类行（`Slots.cpp`既有裁定），`Wrap<Dog>`实例全riding Wrap模板行，基信息由行级两条通道承载（见D-D）；`FillInstanceImplementsEdges`的开放T边管线（`ExprResolverGenericInstantiation.cpp`）复用其**名字节点与序数绑定机制**。**两层表述（第二轮F-M1）**：线层——不落每实例化点记录（M2维持，实例riding模板行）；壳层——既有快照通道升级为**代换快照**：`CreateInstanceShell`/`FillInstanceWindow`现状把`tmpl.SuperClass()`原样快照到壳（`ExprResolverGenericInstantiation.cpp:110/199`），开放形会复制未代换的`Box<占位符>`壳——升级为镜像`FillInstanceImplementsEdges`/`SubstitutedEdgeTypeArg`既有代换机制：声明期模板自身SuperClass物化为`Box<本类形参>`壳（开放形`super(v)`实参的「经壳代换」依赖它），实例化点按实参代换快照。壳链承重（r2b探针：继承成员分发、可赋值walk、继承字段写读全走壳SuperClass链）——无代换快照则类型面编译期即断；布局偏移面不受累（克隆计数一致）。多级链（`class Sub : Wrap<int>`且`Wrap<T> : Box<T>`）沿擦除行链自然成立，验收钉两层。
- **D-C 描述符实参位映射（0.13.1 D1遗留裁决）**：基边实参按**基类的形参序**拼写；实参位中的开放名字引用**拥有者类（派生类）自己声明的类型参数序数**（RTK_TypeParam承载，D2/D3纪律的基类位应用）——`class Wrap<T, U> : Box<U>`的边＝`RTK_GenericInst(模板行Box, [RTK_TypeParam(U的序数)])`，序数属于Wrap。实例化Wrap时按Wrap自己的绑定表代换序数——按位读取的唯一真源是「基的形参序＋拥有者的序数命名空间」两条规则，错序与具体实参在两规则下都无歧义。验收钉反序用例（`Box<U, T>`形态）。
- **D-D 线格式（NCU v2.26→v2.27）**：`CompiledClass`增`superClassEdge`（单个TypeDesc，**仅当基是泛型实例化时写**）——非泛型基维持`superClassIdx`单通道（99%情形零wire增长、零消费面churn）。**两通道分工（C1裁定）**：`superClassIdx`一律写**擦除基模板行**——封闭形Sub行指Box模板行、开放形Wrap模板行也指Box模板行，泛型实例化基一律不落Object隐式臂（字典模型下实例布局取自模板行`Fields(templateRow)`，模板行superClassIdx落Object＝每个实例剥掉基字段——C1）；`superClassEdge`承载拼写与绑定（RTK_GenericInst叶锚基模板行＋递归实参，0.13.14 D1既有编码；开放形实参RTK_TypeParam承载拥有者类自身形参序数）。**消费侧按边种类双路径＋边优先裁定（M1）**：全封闭边→`SynthTypeExprFromDesc`合成实例化类型表达式→既有实例化管线重建壳→绑`SuperClass`；含RTK_TypeParam开放位→重建`AddImplementsName`式名字节点＋typeParamNames绑定（边内序数即拥有者typeParamNames尾表下标，消费侧按本类形参表重解析）——镜像既有开放边消费管线；**边优先于`LinkSuperclassStub`的名字解析**（名字通道解不了泛型拼写，两通道并存时边通道裁决，桩链同名误绑由模板行锚排除）。`ValidateTypeDescIndices`/`RemapTypeDesc`的GenericInst类族臂0.13.14已有（函数臂复用），但**调用点是逐字段点名的新代码**（F-L1）：superClassEdge需新增装载校验调用点（`ModuleLoader.cpp`既有模式）＋合并重映射调用点（`NcuLinkerRecords.cpp`逐字段点名模式）；新增装载期一致性判决**edge锚行==superClassIdx行**（伪造wire尾装置新判决形，入R6清单；miss即`.at()`抛出的既有纪律）。
- **D-E 运行时**：布局走`VmClassLayout` superClassIdx链零改动——链上每行（含模板行）本就承载实例布局（字典模型既有），擦除链决定字段拼接、尺寸与vtable合并，与绑定无关；基字段访问沿既有通道。`typeName`经壳拼写键（TypeArgSpelling既有）。**转型（C2裁定：cast-time structural resolution）**：现状`OP_CheckCast`先按擦除链比对行身份、再`CheckCastInstantiation`比较operand**自身**描述符——`Sub as Box<int>`的operand描述符是Sub，直接比对假负抛出；且no-descriptor downgrade规则（"subclass of an instantiation"无描述符即放行，`VmExecutorOpsObjects.cpp`今日不可达分支）会被本特性激活成类型混淆洞（`Sub : Box<int>`经该规则可放行成`Box<string>`）。裁定（第三轮修订，F-C1）：**穿线代换环境遍历**——从operand自身行出发：叶子行的形参由operand自身描述符绑定（叶子是实例化时）；每沿擦除链上行一步，经该行的superClassEdge把**进入行的形参序数**绑定到（当前环境代换后的）edge实参；在edge锚==目标锚的行，用累积环境代换edge内RTK_TypeParam开放位后与目标实参逐位比较（封闭位直比，无须任何描述符）；锚不同继续上行；叶子行==目标锚行时由叶子绑定直接比较（同模板判别形，`List<int> as List<string>`即此形——整体取代的叶子绑定臂对今日形的等价性由descriptor intern池保证：同规范拼写必同指针，`GenericInstDescriptor.cpp:293-312`「spelling equality IS descriptor equality」）。初稿的「用operand自身描述符代换」在多级链失效——非泛型Sub实例描述符恒为null（`OpNew`仅descIdx非0xFFFF时挂描述符，`VmExecutorOpsObjects.cpp:149-160`），`Sub : Wrap<int>`＋`Wrap<T> : Box<T>`的`sub as Box<int>`会被初稿规则打成假负；且单层形恰好对、C2钉全落单层——错误算法可带全绿钉面出货。「描述符缺失即抛」收窄为**开放位无法从环境解析时才抛**；现行`CheckCastInstantiation`的descriptor直比臂（`VmExecutorOpsObjects.cpp:386-390`）由环境遍历的叶子绑定臂**整体取代**（不保留双机制门控分层——叶子绑定即现状直比语义，今日单层绿形行为不变，`w as Box<int>`通过、`w as Box<string>`抛均复现；用户裁定2026-11-30：合理性优先、不需要向下兼容，以单机制简洁为准）；**携带edge的行禁用downgrade放行**维持（洞封死）。该环境遍历与序列化器T字段臂共用同一运行期原语（D-E2）。**构造链零改动**：`super(...)`是唯一基初始化通道（手册§4.8.6既定裁定，事实7），本版只验证`super(...)`实参对实例化基构造器的按位匹配（封闭形`super(5)`、开放形`super(v)`实参T经壳代换），无隐式链工作。预置面：face基拒绝维持（`RejectPreludeFaceUse`）；显式`Object`基**合法维持**（事实8——今日全绿、主流一致，壳基不触碰该面）。
- **D-E2 序列化器T字段臂（第二轮新增消费面，F-C2）**：`SerializeTypeArgField`现状直接拿**声明行（Box）命名空间**的序数映射**接收者描述符（Wrap命名空间）**实参（`VmExecutorSerInstDesc.h:115-118`），依赖「接收者行==T字段声明行」不变量——C1后必然破裂：开放错位形`Wrap<int,string>`（恰为D-C反序钉形）静默按标量读句柄位写流（错值），封闭形`Sub : Box<int>`接收者无描述符响败（合法实例不可序列化）。裁定：T字段臂改经**同一穿线代换环境**解析字段序数（封闭形接收者经行superClassEdge封闭实参解析、无须描述符；开放形经链上edge逐级映射到接收者描述符），写读两侧对称。验收补两钉：反序形round-trip钉、Sub实例round-trip钉。GC面无恙（TypeParam臂保守双域trace已核，`VmExecutorGCMarks.cpp:58-64`）——损坏仅在流与重建实例。
- **D-F 继承位的诊断族**：裸模板基`class Sub : Box`——裸用守卫（0.13.14已扩类/接口双族）经基名解析路径自然触发，落provide-type-arguments诊断（探针复核预期，实施计划验证）；实参数不匹配基形参数——具名诊断（arity错配）；基不是类（接口/struct/enum作基）——既有`is not a class type`维持；继承环检查＝**模板级实例化图**新检查（`class Wrap<T> : Box<Wrap<T>>`形经实例化间接成环，名字链walk查不到）＋装载侧链校验兜底（`VmClassLayout`"corrupt class super chain"既有失败臂，环/超深链装载期拒绝）——两级都钉（L2，实施计划落地）。深基是开放模板（`class Sub : Wrap`漏实参同裸用）；基实参含外层不可见名字——既有名字解析诊断。

## 四、Object完整装箱面设计

- **D-G 种类入口表**（初始化/赋值/实参三入口同一判定，落CastInfo的Object臂扩容）：
  - 标量/string/enum：装箱（既有）。
  - **struct：装箱副本**——分配新记录＋逐字段深拷（与值赋值同一拷贝语义），Object引用此后指该副本。四条理由：①主流一致（C#装箱复制、Swift existential复制值类型、Java无值类型无反例）；②与本语言值语义纪律一致——赋值/传参/容器出入的每个存储边界都是副本，Object入口不例外；③「记录引用」会让Object成为全语言唯一隐式别名转换，违背「struct默认独立」与`&`设计的显式引用原则（引用语义已有显式通道`Point&`，Object不该偷带第四种隐式别名面）；④副本语义下`Object o = p; p.x = 9;`不影响o，无远距作用。装箱后箱载荷成为无别名孤本（Object无成员写路径、拆箱复制出），不可变性是表示的自然性质无须守卫。
  - **interface/func：句柄直通**——值本就是记录句柄（class实例句柄/闭包记录句柄），Object槽存句柄，零分配零拷贝；`OP_Box_TypeArg`的「引用种类直通」先例（0.13.1a容器边界）同纪律。interface槽GC现状经实现计划核实（预期已按class句柄分类）。
  - 数组：句柄直通（实现现状已通，本版只勘正手册面，D-⑤）。
- **D-H 出向（`as`）**：
  - `o as Point`（struct）：恒等检查（箱的struct身份）＋复制出（深拷）——错型抛可捕获`InvalidCastException`（诊断原文钉语料）；`o`为null时同族抛出（装箱面null无目标身份，与class downcast的null接受面**不同**——struct拆箱无null形态，诊断文案指明）。
  - `o as IMy`（interface）：**新运行时机制**（M3——`implementsEdges`自v2.25装载但src/vm零消费面，不存在可复用的运行时implements链walk；CastInfo:270族是编译期检查，不属此通道）：VM侧按operand类行的implementsEdges沿super链逐行membership检查，目标接口按其extends闭包展开比对（闭包形态实施计划按既有接口记录钉）；错型`InvalidCastException`。拆箱结果的句柄经既有resultCell扎根通道进根集（GC不变量，实施计划核对——L4）。
  - `o as func<int, int>`：**文法臂**（AsGenericTarget族补函数类型拼写，s10缺口）＋运行期检查（箱/记录是func记录且签名匹配——签名匹配的判定通道随实施计划按函数值记录的既有签名元数据钉死）。函数值equals维持恒等（函数值相等语义未定义——0.13.14已登记，不随本版扩张）。
  - `o as int[]`等数组出向：既有（s7语料转正为回归钉）。
- **D-I 运行时表示**：struct箱＝`RTK_Boxed`槽扩展——slot[0]=typeTag（新struct箱tag）、slot[1]=struct身份索引（struct表行）、slot[2]=新记录句柄（箱内孤本）。**GC分类必改项**：箱扫描按tag分派——标量箱维持跳过，struct箱trace slot[2]（记录自身按struct字段布局扫描，引用种类字段天然覆盖）——「装箱槽不持引用」的跳过规则改为tag感知，镜像`&`设计的GC分类改动清单方法论（根集/求值区带/静态槽三处核对）。嵌套struct字段沿既有记录扫描走。深拷执行体复用值赋值的拷贝语义（`OpCopyStruct`族）。随实现同步更正`BoundaryKindBoxes`注释（`VmExecutorOpsDescriptor.cpp`，"every reference kind…passes through"在struct臂落地后过期——过期注释当场改，F-I1）。
- **D-J 装箱值协议面**：
  - **equals统一值相等**（装箱值全族：标量箱＋struct箱）：标量箱由恒等改值相等是行为变更（s11现状0→1），C#/Java装箱值相等语义一致、手册equals承诺的自然读法、容器深值比较先例同向——CHANGELOG标注行为变更＋存量核查提示（波及面收窄（L3）：字典键的自定义equals分派v0.13.0起已按值相等走，本项变化仅限`Object`槽装箱值的`equals()`调用面〔标量箱恒等→值相等〕与getHashCode哈希源——不是字典键机制变化）。struct箱equals＝字段深值比较（③期容器深值比较同构规则：值字段递归、string按内容、引用字段按句柄）。
  - **getHashCode一致性**：equals改值相等则getHashCode必须值哈希（equals相等的两箱哈希须相等——手册协议契约），标量箱哈希改按值；struct箱按字段值递归哈希（string按内容哈希、引用字段按句柄——与equals规则同构）。
  - **toString**：struct箱默认字段渲染（格式形如`Point{x=1, y=2}`，确切文案实施计划定稿）；标量箱维持现值渲染；func箱恒等渲染。
  - interface箱：协议分派落到底层实例（直通即实例本身，零新代码）。
- **D-K 泛型体内入口**：`Object o = tValue;`（T的绑定运行期定）经`OP_Box_TypeArg`通道——该op已有标量箱/引用直通分派，本版补struct箱臂（深拷）。**显式行为变更（I1，k1语料）**：今天泛型体Object入口对struct绑定是句柄直通（k1全绿）——本版struct箱臂使该形转装箱副本；裁定依据＝字典模型统一行为纪律（同一语法面不应随绑定种类改变入口语义：标量绑T已装箱，struct绑T无理由分裂）；CHANGELOG标注＋验收钉带拷贝独立性断言。0.13.16的种类模型v2落地后此分派随v2重整，本版不预付v2种类（RTK_Interface/RTK_Func实参种类是v0.13.16范围）。
- **D-L 不做的**：struct进interface位（struct不implements，无此面）；数组出向改动（既有已通）；装箱值的成员写路径（Object无成员写，箱孤本自然不可变）；标量箱toString/getHashCode格式变更（只改equals/hash一致性所需的哈希源，渲染面不动）。

## 五、验收面

- **继承实例化基类**：封闭形全链（`super(5)`构造、继承字段访问、`sub as Box<int>`正转型、`box as Sub`下行成功形、错型下行抛异常）；开放形（`class Wrap<T> : Box<T>`带`super(v)`、`Wrap<Dog>`实例的T字段携Dog、`as Box<Dog>`、typeName拼写）；描述符映射反序钉（`class Wrap<T, U> : Box<U, T>`形）；两级链（`Sub : Wrap<int>`、`Wrap<T> : Box<T>`）；无`super(...)`的派生类构造钉（基字段保持默认值——既定语义的壳形回归钉，c2/c3语料转正）；跨模块全链（lib导出`Box<T>`＋限定基`class Sub : lib.Box<int>`＋消费侧壳重建＋合并重映射）；消费侧自有同名模板并存防误绑钉（0.13.14 D1c先例纪律）；负钉族（裸模板基诊断、arity错配诊断、face基拒绝维持）＋显式`Object`基合法维持正钉（事实8）；C2双方向钉（`Sub as Box<int>`经edge解析通过、`Sub as Box<string>`错型抛——downgrade洞封死回归钉）；第二轮钉补（F-M2）：两级链转型双方向钉（`Sub : Wrap<int>`＋`Wrap<T> : Box<T>`下`sub as Box<int>`通过／`sub as Box<string>`抛——F-C1失效形钉死）、downgrade洞真实形钉（`Wrap<Dog> w; Object o = w; o as Box<Cat>`必抛——模板行开放edge＋描述符缺失激活路径，现钉形走封闭直比不经此路）、跨模块开放形消费重建钉（lib导出`Wrap<T> : Box<T>`＋消费侧`Wrap<Dog>`全链——M1开放位消费路径）、序列化round-trip两钉（反序形＋Sub实例，D-E2）；模板上模板组合形两钉（`class Sub2<Q> : Wrap<Q>`＋`Wrap<T> : Box<T>`下`Sub2<Dog>`实例`as Box<Dog>`通过／`as Box<Cat>`必抛——「叶子描述符播种＋两级edge穿线」唯一机制形，第三轮Low钉补）。
- **Object面**：struct三入口正向＋装箱副本独立性钉（`Object o = p; p.x = 9; (o as Point).x == 1`）；拆箱round-trip；错型拆箱抛`InvalidCastException`（捕获面）；null拆箱诊断；interface入＋出（implements检查正/错型两形）；func入＋出（文法臂＋运行检查）；数组round-trip回归钉（s7转正）；协议钉（装箱struct toString渲染、equals值相等〔含两箱同值相等、字段变异后不等〕、getHashCode一致性契约、标量箱equals变更钉）；`Dict<Object>`装箱struct键钉；GC压力钉（含string/class字段的struct箱在GC下存活——直击D-I扫描臂）；泛型体入口钉（OP_Box_TypeArg struct臂，含k1形装箱副本独立性断言——I1行为变更回归钉）；负钉（interface/func/struct外无新种类开口——无第四扩张）。
- **手册**：§4.11重写（根类容纳句＋装箱节增struct/句柄直通族＋拆箱节增三族）；§4.11.1数组列举勘正（事实5）；泛型章继承节新写（含开放形与映射纪律的用户视角表述）；casts页同步；known-limitations逐条核对清偿；CHANGELOG行为变更面（标量箱equals、`x as lib.Pipe < z`同款不向下兼容收窄如有）。
- **回归护栏**：既有装箱/拆箱/cast e2e**除显式翻转清单外全绿**（M5裁定——翻转即行为变更显式化，不许混在"全绿"里）：`boxed_arg_struct_reject`（manifest:373）与`func_object_box_reject`（manifest:1279）由拒改通；g3对照腿转正；泛型双实例化/嵌套泛型既有e2e全绿；0.13.14全部验收面复绿（壳管线是其超集）。

## 六、风险与开放问题

- **R1**：`ClassInheritOpt`四臂的冲突增量——逐状态入台账，未解释新增即门禁红（文法纪律既有）。
- **R2（评审修订）**：实例化管线基类臂与既有边臂的交互（嵌套实参`Wrap<T> : Box<List<T>>`、两级链）——验收语料逐形钉；继承环检查钉模板级实例化图（编译期）＋装载侧链校验（`VmClassLayout`既有失败臂）两级（D-F，L2）。
- **R3**：GC箱扫描臂——tag感知改造的正确性直击内存安全，ASan树e2e＋GC压力测试必跑（无旗标形态＋churner拉宽窗，既有纪律）；标量箱跳过路径不变是回归底线。
- **R4（评审收窄）**：标量箱equals行为变更的波及面（L3：字典键机制不在波及内——v0.13.0起键equals已按值走；实际波及＝`Object`槽装箱值`equals()`调用面＋getHashCode哈希源＋既有测试断言）——全量测试扫描`equals`相关断言，CHANGELOG显式标注；实施计划先列波及清单再动手。
- **R5**：静默错值族纪律——Object面全部验收钉**运行输出**而非仅编译（0.13.14 R5教训延续）。
- **R6**：消费侧super边壳重建的合并重映射——模板行越界/实参越界判决形入伪造wire尾装置（0.13.14 D5装置的基类位扩展）；新增判决形**edge锚行==superClassIdx行**（F-L1，装载期一致性）。
- **R7**：func出向签名匹配的判定通道——函数值记录的签名元数据形态未勘察（实施计划首任务勘察钉死；若签名无运行期形态，退化裁定＝只查func记录身份不查签名，显式递延并论证）。
- **R8（评审新增，M6）**：struct箱tag的运行时消费面——ndb显示（`VmExecutorDebug.cpp`三处＋`VmExecutorDebugSlots.cpp`三处）、格式化（`VmExecutorFormat.cpp`两处）、`CloneValueCarrier`（`IntrinsicsContainer.cpp`）、`Object.toString`/`GetHashCode`箱臂（`VmExecutorIntrinsics.cpp`）、流对象——新tag必须落入全部分派位点，普查清单由实施计划首任务钉死（漏臂＝显示错型/深拷丢字段类缺陷；行号以实施时点勘察为准，台账禁记派生地址）。
- **开放问题（评审裁定项）**：①标量箱equals值相等化是本版行为变更（D-J）——推荐收口（语言一致性与主流一致），替代方案＝维持恒等、接受标量/struct两族装箱equals语义分裂；②func出向若签名匹配通道成本超预期，退化裁定的可接受性（R7）；③struct箱toString渲染格式（`Point{x=1, y=2}`提案）。

## 七、评审与修订记录

- **第一轮第三方对抗评审（2026-11-30，语料收编`temp/g15_review/`）**：事实清单18语料独立重跑全部复现；D-C映射裁定经对抗推演成立；装箱半场（§四D-G/D-I/D-J/D-L）无中高级问题。继承半场两条Critical（C1模板行superClassIdx落Object剥基字段；C2转型双方向失效＋downgrade洞激活）与六个Medium（M1消费侧双路径与边优先裁定、M2「每实例化点落壳SuperClass」叙述违背字典模型、M3接口出向是新运行时机制非复用、M4显式Object基现状误钉〔已改事实8〕、M5既有负钉翻转须显式清单化、M6 struct箱运行时消费面清单）全数吸收；Low/Info级（L1 GC叙述勘正、L2环检查两级化、L3波及面收窄、L4拆箱扎根核对、I1泛型体struct绑T行为变更显式化、I2语料引用勘正、I3引号风格）同批落实。本稿为吸收后第二轮草案。
- **第二轮继承半场重审（2026-11-30，同一评审员，语料temp/g15_review/probes/含r2b_shell_super_const.n等）**：推演点3（消费侧双路径与边优先）、5（D-K裁定）成立；点1部分成立（布局/偏移/虚分派/GC/隐式Object臂五面健康，**序列化器T字段臂是C1打破不变量的新消费面**＝F-C2）；点2不成立（**C2代换机制在两级链失效**＝F-C1——operand自身描述符代换对无描述符的派生实例假负，且C2钉全落单层、错误算法可带全绿钉面出货）；点4部分成立（线层闭环、**壳层快照未代换**＝F-M1）。全数吸收：D-E改穿线代换环境遍历（含`actual!=target`臂门控声明），D-E2新增序列化器消费面（两钉），D-B两层表述（壳层代换快照），D-D调用点三件套与装载判决形（F-L1），§五钉补四族（F-M2），R6增判决形，D-I过期注释（F-I1）。
- **用户裁定（2026-11-30，第二轮修订期间）**：合理性优先、不需要向下兼容——D-K装箱副本（泛型体struct绑T由直通改装箱副本）与D-J标量箱equals（恒等改值相等）两处行为变更按此定案，CHANGELOG照记（告知义务不变，兼容性不构成否决理由）；D-E对现行比较臂取单机制整体取代而非门控分层亦按此裁定。
- **第三轮继承半场复核（2026-11-30，同一评审员）**：**通过**——零Critical、零Medium。五形走链全部验证（两级封闭、单层开放、downgrade洞形、单层封闭、模板上模板`Sub2<Q> : Wrap<Q>`）与穿线环境算法一致且无新洞；整体取代不吞任何今日绿形（硬证据：descriptor intern池按规范拼写去重，指针直比恒等于逐位直比，既有泛型cast e2e零翻转）；D-E2序列化五形闭环（含T字段多级深处、嵌套T字段、读侧对称）；壳层/线层两层自洽；第二轮四族钉缺全封。余Low（模板上模板组合形两钉）＋Info（叶子行比较显式化句）随批落实。评审循环干净退出，进入实施计划阶段；装箱半场全程免复审。
- **待办**：无——spec评审收敛。
