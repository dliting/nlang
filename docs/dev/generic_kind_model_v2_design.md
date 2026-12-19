# 描述符实参种类模型v2（v0.13.16）概要设计

状态：第二轮评审通过（2026-12-02；第一轮不通过——3条Critical＋7条Medium全数吸收，第二轮通过、F1/F2两条Low随批吸收，详见§六），转入实施计划阶段。范围＝路线图v0.13.16条目：清偿0.13.8收官递延的「描述符实参种类模型v2」（驱动用例：转型`x as T`的T为接口类型实参时永不匹配）——实参种类引入RTK_Interface/RTK_Func＋implements遍历＋数组元素种类配对（RegisterArrayTypes通道）；一并承载四条0.13.15递延裁决（implements边枚举不对称、容器T槽与Object入口分派重整、e2e清单物理拆分、T0影响映射补行，后两条为工具面随实施计划走）。事实底座：temp/g16/（2026-12-02探针矩阵，28个探针、每探针单文件单目录、含对照腿，全部Debug树实测）＋temp/g16_review/（第一轮评审补充探针r1–r8与运行产物；第二轮r9–r11b，主会话独立复跑与补充探针在temp/g16/verify/）；0.13.15交付的v2.29运行期先例（OpCheckCastInterface/OpCheckCastFunc/typeDescConstants池）；docs/dev/generic_inherit_object_boxing_design.md（D-E穿线环境、D-K分派预告、F-C1直转通道downgrade封洞先例、D-G句柄直通）。

## 一、缺陷清单（全部实测钉死，2026-12-02探针）

1. **接口/func绑定的as-T恒抛**。`Caster<IPrint>`的`o as T`对合法实现者抛`InvalidCastException`（探针A acc=20：asT与keep全抛）；`Caster<func<int,int>>`同形（探针B acc=2）。机理：`AsReferenceMatchesArg`（VmExecutorOpsAsTypeParam.cpp:132）只有String/Struct/Class/Array四臂，接口/func绑定落恒false；接口绑定经`InterfaceArgOf`伪装成RTK_Class＋rowRef=-1，Class臂拿0xFFFF行永不命中；func绑定经`Func<...>`面类实例化通道伪装，与RTK_Func堆记录永不合。0.13.8驱动用例实证。
2. **拼写通道的实例化元素数组实参四类破损**（探针N1/N2/O/P；根因`TypeArgSpelling.cpp:259`——ArrayArgOf包`elem.spelling`，而嵌套实例化元素该字段只是模板头名，完整形须经CanonicalArgSpelling重建）：
   - 类形（O）：`Caster<Box<int>[]>`编译运行过，但绑定对自身形状的`Box<int>[]`恒抛（acc=10）——被伪造的裸「Box」叶nested空，行粒度路径按设计拒叶匹配带stamp的实例化元素（假阴性）。
   - 接口形（P）：`Caster<Pred<int>[]>`**接受**`Pred<string>[]`数组（acc=5）——裸「Pred」叶经D14桥接走行粒度比较，跨实例化混淆（假阳性，健全性漏洞）。修拼写后该形翻**恒拒**（nested非空无stamp即false，缺陷10同病）——D-1拼写修复与D-4元素身份补齐必须同批，缺一即死绑定。
   - func形（N2）：`Caster<func<int,int>[]>`产出corrupt镜像——加载侧「corrupt descriptor spelling: unresolved link key 'func'」，编译验证rc=1，形态完全不可用。
   - 标量/裸类/裸接口元素（`int[]`/`Doc[]`/`IPrint[]`）拼写完整不受影响（N1 acc=1、探针E2全绿）——既有语料无实例化元素数组绑定条目（alias_array_typearg钉标量别名形），修复无已钉预期可伤。
3. **wire层func元素数组行无签名身份**。RegisterArrayTypes对func元素落（RTK_Func, elemTypeIdx=0xFFFF）——`func<int,int>[]`与`func<string,int>[]`的arrayTypes行相同；直路混乱今天被两道编译拒绝挡住（Object存储拒＋as数组文法缺口），行合并本身真实存在（nlink按（elemKind, elemTypeIdx, rank）合并行，两个签名共享一行）。
4. **as-target文法缺口只剩func形**。`ow as func<int, int>[]`语法错误（探针J face2）；`as int[]`/`as Doc[]`都过（探针M acc=5）；**`as Box<int>[]`今天编译运行全绿**（评审探针r7——初稿把类形当缺口属未测误记，FINDINGS自注「同形未测」，spec把未测当已测）。缺口＝数组目标位与func拼写的组合，非数组目标全家、非类实例化元素组合。另有**实例化接口目标面**：`o as Pred<int>`编译拒（评审探针r8：「Invalid cast: `class Object as interface Pred` is not allowed」，EmitExprCastBox.cpp:145-146注释证实resolver今天拒实例化接口目标；裸接口目标已通——0.13.15 D-H）。
5. **func种类直调链崩溃**。`fs[0](5).toString()`与`fs.get(0)(5).toString()`（List get同形）触发编译器Debug断言崩溃（rc=3）：`SnFieldExpr::IsDataExpr`的`m_pField`空断言（SnExpressions.cpp:115）经`SwitchContextToReceiver`——解析`.toString`成员时func种类的下标/get访问接收者被误当字段表达式。触发条件＝①调用接收者是func种类的下标/get访问表达式（局部变量与字段形态都不触发，对照腿G1-G4/I5全绿）②调用结果上再链成员访问。既有语料只覆盖foreach形态，直调链全族未钉（探针F1/F3/H3；探针J证诊断发出后仍崩）。
6. **implements边枚举实参不对称**（0.13.15收官递延1）。基类边（v2.27）声明处显式拒绝枚举实参（`RejectEnumBaseArguments`，src/compiler/builder/ExprResolverBuiltinClasses.cpp:272调用、定义:187）；implements边（v2.26）照收（`class En implements Pred<Color>`编译运行过）。wire层TypeDesc的枚举臂退化为无索引RTK_Int32（标量臂「kind字节即止」，TypeDesc.h:80-81）——`Pred<Color>`与`Pred<int>`的边实参在wire层不可区分。**注**：CompiledModule自v2.4就有enumKeys名表（CompiledModule.h:402），C2注释「无枚举名表」所指即缺TypeDesc线臂；描述符拼写通道（BuildTypeArgOf/FindEnum）今天已保枚举名并解析行号（探针K证值位枚举绑定as-T过）。另：TypeDesc.h头注释的wire清单未列RTK_Interface臂而TypeDesc.cpp:71-77实有臂（评审L1——加RTK_Enum臂时顺手补全注释）。
7. **枚举值运行期身份擦除（既定语义，非缺陷）**。装箱int直转Color过（探针K face4 acc含+64）——枚举值在值层完全擦除为int32（RuntimeTypeKind枚举→RTK_Int32既定映射、转型通道按种类比较），as-T枚举绑定经AsBoxedToArg的tag匹配同样按种类（face1过）。v2不动值层。
8. **as-T通道的无描述符直通是活的类型混淆洞**（第一轮评审C1新钉，r6/r6b实证）。`ClassInstantiationMatches`的`!actual ||`分支（VmExecutorOpsAsTypeParam.cpp:61-66，注释自认descriptor-less操作数降级）对**实例化绑定**无条件放行：`Caster<Box<int>>`的`o as T`收`Sub : Box<string>`实例静默放行（r6 acc=9——同一操作数的直转`oss as Box<int>`正确拒，**两通道判决相反**），下游经int视图读字段产生静默错值（r6b val=1，读出句柄位——程序从未存过1）。0.13.15已在直转通道把同款规则定性为类型混淆洞并封死（F-C1「携带edge的行禁用downgrade放行」），as-T通道副本漏封；初稿事实底座把它反向记载为「要保持的护栏」已勘正。直通仅对**裸类绑定**（nested空）是合法形态——普通实例不带描述符，行检查即身份。
9. **func与预置容器基类位实参仅准入、深层语义是host error**（第一轮评审C2 r3实证；第二轮评审r9扩展到预置容器族，主会话Debug二进制独立复跑一致）。`class Use : Box<func<int,int>>`编译过（探针D仅8行、只钉准入），运行期`ou as Box<func<int,int>>`抛不可捕获的「NLang VM: generic base edge argument kind is not expressible」（VmExecutorOpsCastEnv.cpp:205-210 default臂）；`class Use : Box<List<int>>`同形同臂（r9：编译过、`ou as Box<List<int>>`抛同款host error）——该位点注释宣称func与预置List/Dict都「在声明处被拒」，三类**全部**实测准入＝过期注释（func r3、List r9、Dict r11同形同臂）。r10/r11b钉清健康分界：`Caster<List<int>>`与`Caster<Dict<string,int>>`值位as-T都自匹配过、跨实例化正确拒（各acc=9），List/Dict实例的**绑定侧描述符通道已存在且健全**——缺陷面仅限边转换器缺臂，无需绑定通道重整。该位点注释实为三句（func、预置List/Dict、**RTK_NonSerialized退化**——第二轮评审F2）：前两类已证伪，第三句（深度≥`kMaxTypeDescDepth`=8时退化RTK_NonSerialized，TypeDescBuild.cpp:195-198）准入路径与三类相同、同样疑似过期但未实测——注释修正**整段重写**，验收族先钉深嵌套退化形探针再按结论处置第三句。同位点牵连两形：D-3把枚举边实参改写RTK_Enum后`as Box<Color>`将落同一default臂；`Pred<func<int,int>>`绑定（r2实证准入）的实例化接口行走也将遇见func叶。
10. **接口实例化元素的直转face形今天恒拒自身形状**（第一轮评审C3，r5实证）。`oPi as Array<Pred<int>>`对自身形状抛InvalidCastException（acc=2）——stamp通道只盖类元素：`ElemDescriptorIndexFor`只认NK_ClassDecl（DescriptorSpelling.cpp:162-168），接口实例化元素恒kNoInstDescriptor；`ArrayElemArgMatchesTarget`对nested非空实参无stamp即恒false。绑定通道的P形今天靠拼写破损「假阳性过」（缺陷2），D-1修拼写后若不补元素身份将翻恒拒——死绑定面。
11. **func实参位的`&`位可拼且比较通道无标志承载**（第一轮评审M1，r1实证）。`Caster<func<int, int&>>`今天编译运行全绿；TypeArgDesc无ref标志字段（TypeArgSpelling.h），v2比较臂会把`func<int,int&>`与`func<int,int>`判等——须编译点具名诊断拒绝（否则制造新判等漏洞）。
- **对照健康位**（回归护栏族）：接口实参值位/基类位准入且存储分派正常（A/C）；基类位接口实参的运行期转型语义**完全正确**（C2 acc=9——BoundArgsMatch拼写比较通道自洽）；**裸**接口元素数组完全正常（E2十一行全对）；func值进Object槽全正常（L acc=71：入口过、直转回过、转回调用对、错签名正确拒——func记录是堆引用裸记录进槽）；`Caster<int[]>`数组绑定as-T正常（N1）；普通List<IPrint>非const容器正常（F2）；`as Box<int>[]`直转目标全绿（r7）。**探针D形（func基类位）不在护栏族**——见缺陷9，v2转正。

## 二、主流语言对照与取舍（延续用户裁定原则：按主流支持程度）

| 议题 | C#（reified） | Java（擦除） | 裁定 |
|---|---|---|---|
| 接口作类型实参的运行期检查 | 方法表interface map（每类接口子表；现代实现为virtual stub dispatch＋内联缓存），`is`/cast走成员资格判定 | 擦除后不可查，靠插入checked cast | **链上implements遍历**——运行期行走器已由0.13.15 v2.29交付（`ClassChainImplementsFace`：类链逐行扫implementsEdges，接口无extends子句故边锚==目标行即全部事实），本版接进as-T比较臂 |
| func/委托作类型实参的运行期检查 | 委托是具名sealed类，类型身份编译期定，`is`查委托类型本身；委托相等=（方法,目标）恒等 | 函数式接口＝普通接口 | **签名结构比较**——NLang的func是擦除记录（运行期无具名委托类），按位签名比较取`OpCheckCastFunc`（v2.29）既有判定：池行目标＋记录侧经实例化行代换＋逐位ref标志与拼写比较 |
| 枚举作类型实参 | 完全reified：装箱枚举知道自己类型，`is Color`拒绝装箱int | Class对象保留枚举身份，泛型擦除值 | **两层裁定**：值层维持int32擦除（既定语义，转型通道既有行为）；wire层补枚举身份（新RTK_Enum线臂携enumKeys行）——实例化身份在拼写比较通道有意义，值比较按种类 |
| 数组元素为泛型实例化时的行身份 | 运行期类型句柄含元素签名 | 擦除（`Pred[]`不分实例化） | **行键补签名维度**——arrayTypes行对func元素以typeDescConstants池行为elemTypeIdx；类实例化元素的行身份＋分配期stamp双通道维持；接口实例化元素补stamp（D-4——stamp通道今天只盖类元素） |
| as目标位的拼写接受度 | `is`/`as`接受一切可拼写类型（含数组） | 同 | **对称开口**——实参位收的拼写as目标位也收；类实例化元素数组形今天已绿（r7），待开口面＝func元素数组文法臂（J face2）＋实例化接口目标（r8，resolver今天拒） |

业内共通点：**成员资格/签名判定在赋值或转型点做，不在每次成员调用重复**。NLang的拼写通道（CanonicalArgSpelling逐位比较）是既有C2先例的路线，本版全部比较臂沿用同一通道，不引入第二比较机制。

## 三、设计

- **D-1 拼写模型：实参种类原生化**。TypeArgDesc的resolvedKind词汇表扩为原生收接口与func。**伪装位点普查**（第一轮评审M2——不止初稿点名的两处）：
  - ①`InterfaceArgOf`（TypeArgSpelling.cpp:240-247，裸接口与实例化接口两臂）：由RTK_Class＋rowRef=-1伪装改为**RTK_Interface＋rowRef=接口表行**（拼写字符串不变——link key照旧）。
  - ②装载侧`ResolveLinkKeyLeaf`接口分支（GenericInstDescriptor.cpp:167-174，rowless准入）：同步改携行号——0.13.8预埋的「consumers are class-row scoped」注释随之了结。
  - ③装载侧`ParseArgRange`嵌套实例化分支（GenericInstDescriptor.cpp:219）：对**一切**嵌套头硬设RTK_Class/rowRef=-1——`Pred<int>`绑定的根描述符今天装载为RTK_Class，D-2接口臂对实例化绑定永不触发；须改判：接口头→RTK_Interface＋行、func头→RTK_Func（见下）。
  - ④运行期`EdgeArgLinkKeyToTypeArg`（VmExecutorOpsCastEnv.cpp，边叶转换器）：default臂今天对func/枚举/预置容器实例化抛host error（缺陷9位点，r3/r9实证），随D-2/D-3补臂（见D-2末条）。
  - **新`FuncArgOf`臂**：BuildTypeArgOf识别func类型实参（今天经`Func<...>`面类实例化通道伪装），拼**RTK_Func＋nested携逐位实参**（拼写序：返回类型第一位——与`func<R, P1, ..., Pn>`书面形态一致）。装载侧`ParseArgRange`的嵌套实例化分支识别头名「func」为内建行less模板头（GenericInstDescriptor.cpp:224已预埋该知识），改判RTK_Func。**位序约定显式钉死**（防按位错位类缺陷）：描述符nested按拼写序（return首位）；wire池行与func记录侧按既有约定（params声明序、return末位，TypeDesc.h:63-65）——两序互转只发生在比较适配层一处，注明映射。
  - **ArrayArgOf根治（缺陷2）**：包装改`ArrayArgSpelling(CanonicalArgSpelling(elem), rank)`——实例化元素（类/接口/func）的完整拼写进数组实参，四类破损（O假阴性/P假阳性/N2 corrupt）同根收口。可逆性由CanonicalArgSpelling既有契约保证（结构定拼写，TypeArgSpelling.h:87-89）。**与D-4元素身份补齐同批交付**——修拼写而不补接口实例化元素的stamp，P形从假阳性直落恒拒（缺陷10）。
  - **词汇表配对不变量**（N2的教训成文）：编译侧与装载侧的拼写词汇必须同表读写——「producer拼出的行，parser必须认识」单向缺失即corrupt镜像（func现状）；该不变量入装载期校验。
  - **func实参内`&`限定位（确定交付，非勘察项——第一轮评审M1）**：`Caster<func<int, int&>>`今天编译运行全绿（r1）——`&`位实参可拼已钉；TypeArgDesc无ref标志字段，放行即制造`func<int,int&>`≡`func<int,int>`的判等漏洞。**实参位拼写不收`&`**：编译点具名诊断拒绝（诊断文案入验收），`&`语义由直转通道的池行承载（既有分工维持）。
- **D-2 as-T比较臂（接口、func与Class臂封洞）**。`AsReferenceMatchesArg`新增两臂＋Class臂直通收窄，判定原语复用0.13.15既有件：
  - **Class臂直通收窄（缺陷8，第一轮评审C1）**：`ClassInstantiationMatches`的`!actual ||`直通对**实例化绑定**（arg.nested非空）是类型混淆洞——收窄为「nested空的裸类绑定维持直通（普通实例不带描述符，行检查即身份——今日绿形的合法面）；nested非空的实例化绑定须**正向证明**：operand自身带描述符则直比（既有），否则沿擦除链superClassEdge走F-C1穿线代换环境，在锚定目标模板行的边处以累积环境代换边实参后与绑定nested逐位比较（封闭边直比、开放位经operand自身描述符解析）——`Sub : Box<int>`实例（合法无描述符形）经其行的封闭边过，`Sub : Box<string>`实例经边比较必拒；环境无法解析开放位则拒（可捕获）」。RED＝r6/r6b（静默放行＋错值读取），验收补负钉。今日单层绿形（`w as Box<int>`过）由叶子绑定臂等价保持（descriptor intern池拼写相等即描述符相等的既有保证）。
  - **RTK_Interface臂**：operand须是RTK_Class记录（接口值运行期即类记录句柄），`ClassChainImplementsFace(operand类行, arg.rowRef)`判成员资格——裸绑定（驱动用例T=IPrint）即此。**实例化绑定**（T=Pred<int>）＝**新写implementsEdge环境行走**（第一轮评审M3修正：`ResolveGenericEnvironment`只走superClassEdge链，implementsEdges是另一张表，D-E机制不含此路——复用的是代换原语级件，非整个环境遍历）：在链行走中扫到锚定目标接口的边时，边实参（RTK_GenericInterfaceInst叶的nested，经`EdgeArgToTypeArg`）先经环境代换开放位（RTK_TypeParam序数属拥有者行——operand行是实例化则以自身描述符绑定，否则沿链上行累积）再与绑定nested逐位比规范拼写（C2先例通道）。非类operand（装箱/数组/视图）答「否」为可捕获`InvalidCastException`（镜像OpCheckCastInterface的公民拒），null穿透（OpAsTypeParam既有）。
  - **RTK_Func臂**：operand须是RTK_Func记录，比较经`RenderFuncRecordArgs`解析记录侧擦除签名（泛型记录经MakeFunc配对不变量的实例化行代换）后与绑定nested逐位比规范拼写（位序按D-1映射适配）——`FuncRecordMatchesTarget`的判定规则本体复用，目标侧从绑定nested构造（描述符通道不携`&`限定符，按位比较限规范拼写——v2.29已文档的通道既有界，非新增缺口）。非func operand可捕获拒。
  - **`EdgeArgLinkKeyToTypeArg`补全（缺陷9位点，第一轮评审C2＋第二轮r9）**：default臂补**RTK_Func臂**（嵌套签名→TypeArgDesc，与D-1装载侧func头同构）、**RTK_Enum臂**（见D-3）与**预置容器（List/Dict）面类实例化边的转换臂**（r9实证同臂host error；r10/r11b证绑定侧已健全，仅缺边臂；种类已决——第二轮评审勘察②：复用既有RTK_List=8/RTK_Dict=9描述符专属臂（TypeDesc.h:26-27，线格式各携T／K,V嵌套，装载侧三件套臂齐全TypeDesc.cpp:237-242，编译器生产侧TypeDescBuild.cpp:193-220已在写），转换器臂镜像RTK_Array臂（CastEnv.cpp:195-203：nested逐个转TypeArgDesc＋叶名取kBuiltinListTypeName/kBuiltinDictTypeName常量而非表行名——RTK_List臂无typeIdx可借行名），合成拼写须与绑定侧CanonicalArgSpelling逐字符一致——**零新wire臂、零R1波及**）——`class Use : Box<func<int,int>>`形（探针D准入、r3运行host error）、`class Use : Box<List<int>>`形（r9）与`class Use : Box<Dict<string,int>>`形（r11）从准入即死转正为全链可用；该位点的过期注释（「func与预置List/Dict在声明处被拒」——三类全部实测准入）同批修正。
  - D14桥接条款（src/vm/VmExecutorOpsArrayCheck.cpp:159-160的「row是RTK_Interface而arg伪装RTK_Class」）随伪装废除整体移除，接口臂直判RTK_Interface。
- **D-3 枚举实参：升级携带名字＋C2拒绝解除**（0.13.15递延1裁决，推荐案）。
  - **wire臂**：TypeDesc线格式新增**RTK_Enum：u16 typeIdx（enumKeys行）**（线格式新臂而非给标量臂加字节——标量臂「kind字节即止」是位定位契约，追加字节会错位全部消费者；新臂由AppendTypeDescBytes/ParseTypeDescBytes/ValidateTypeDescIndices三件套收编，nlink合并按既有FindEnum去重重映射（NcuLinker.cpp:174既有））。`BuildTypeDesc`的枚举臂由裸RTK_Int32改写RTK_Enum＋行号；**运行期`EdgeArgLinkKeyToTypeArg`补RTK_Enum臂**（VmExecutorOpsCastEnv.cpp——边叶转TypeArgDesc：enumKeys行→拼写=枚举名、resolvedKind=RTK_Int32，与绑定侧BuildTypeArgOf的枚举臂成对，比较按拼写）；RuntimeTypeKind的值层映射（枚举→RTK_Int32）不动——**身份层与值层分工**：描述符/边/池承载身份，值比较按种类（探针K钉的既有行为维持）。
  - **C2拒绝解除**：`RejectEnumBaseArguments`整体移除（其存在理由「边无法携带枚举身份」由新线臂消解）；`class Sub : Box<Color>`合法化，`as Box<Color>`与`as Box<int>`经拼写通道可区分；implements边枚举照收与基类边统一——三位置（值位/基类边/implements边）对枚举实参同一语义：准入、wire携名、值比较按种类。
  - 替代案（对齐拒绝）：implements边也拒枚举实参——收缩一个今天可编译运行的主流形态（C# `class En : IPred<Color>`合法），与「现状不是设计依据」相悖，仅当评审认定wire臂成本超预期时取。
- **D-4 数组元素种类配对（RegisterArrayTypes通道）**。两类元素身份补齐：
  - **func元素**：arrayTypes行**elemTypeIdx改指typeDescConstants池行**（该func签名的RTK_Func行，发射器既有注册通道EmitExprCastBox.cpp:131同源）——`func<int,int>[]`与`func<string,int>[]`行键可分。
  - **接口实例化元素（缺陷10，第一轮评审C3）**：`ElemDescriptorIndexFor`扩NK_InterfaceDecl（DescriptorSpelling.cpp:162-168）——实例化接口元素分配期挂GenericInstDescriptor stamp（镜像类元素机制，行身份走既有RTK_Interface＋接口行、实例化身份走stamp）；裸接口元素不挂（无实参可比）。D-1修拼写使P形nested非空后，stamp是该形自匹配的唯一证明——两者同批，缺一即死绑定。
  - 消费面：装载/nlink——池行重映射既有（NcuLinkerRecords.cpp:65-77），arrayTypes行引用池行须新增重映射调用点（逐字段点名纪律，F-L1先例）；装载校验臂补池行越界判决形。`ArrayElemArgMatchesTarget`补func臂（行池签名与绑定nested逐位比规范拼写）；接口stamp臂既有（nested非空→stamp拼写比较，类元素同款路径直用）。布局分类消费方（ArrayHeaderCells族）：接口/func元素本就是统一引用槽，**布局零变化**；census确认无布局消费方按func行的elemTypeIdx分派（布局按elemKind走）。ndb显示/格式化/GC扫描census（R8式普查入实施计划首任务）：新行身份只影响身份显示面，不新增堆形态。
- **D-5 容器T槽与Object入口分派重整**（0.13.15 D-K预告＋递延2）。分派表按种类一次性定死并成文：**装箱种类＝{12标量, string, enum（按int32 tag）, struct（副本，0.13.15 D-G）}；裸记录＝{class, interface, func, array}**。**修改面勘正（第一轮评审M4）**：BoxTypeTagOfKind/ObjectSlotBoxTagOfKind（EmitPrimOps.h）是NodeKind键控的编译期谓词、对接口/类节点已有确定回答，**不是**本项修改面；运行期BoundaryKindBoxes白名单对裸记录天然直通（VmExecutorOpsDescriptor.cpp:329-331）也无需改。真实必改位点＝**RTK键控的封闭switch**：实例描述符序列化器（VmExecutorSerInstDesc.h——标量/String/Struct/Class/Array五臂，未知kind即throw）补RTK_Interface/RTK_Func臂（D-1原生化后环境里出现原生种类，漏臂＝装箱面序列化直接throw）；全RTK封闭switch的普查（R2）由实施计划首任务census钉死。struct的容器边界（OP_Box_TypeArg保裸记录）与Object入口（OP_Box_ObjectTypeArg装箱副本）**维持0.13.15 D-K裁定不变**——递延2的「拆分」即分派表＋封闭switch补臂的形式化收敛，非语义再裁。
- **D-6 func直调链崩溃修复**（独立既有缺陷，随本版交付，合理性优先）。接收者上下文分类（SwitchContextToReceiver族）不得把func种类的下标/get访问表达式误当字段表达式——解析`.成员`链时func调用结果的接收者分类修为表达式接收者。RED语料＝探针F3/H3形（数组下标与List get两形＋对照腿G1-G4/I5防误伤护栏）；具体修位（SnExpressions.cpp:115断言上游的接收者分派）由实施计划按RED-GREEN钉。
- **D-7 as-target开口（缺陷4，第一轮评审M6/M7勘正）**。两个待开口面（类实例化元素数组形**已绿**——r7，仅转回归钉）：
  - **func元素数组文法臂**：`as func<R, P...>[]`——**消费OT_TypeLt的臂直加as族**（func关键字经扫描器关键字规则发出generic-open标志，其后的`<`恒以OT_TypeLt到达解析器——nlang.l:392-420；AsGenericTarget两臂只消费plain `'<'`，够不到func拼写——nlang.y:3669-3686，plain `'<'`的func臂是死代码），镜像nlang.y:3518-3540既有func裸目标臂与:3563-3583泛型目标数组孪生臂（OT_Brackets/OT_BracketsND）的形态纪律，`>>`拆分由扫描器深度计数承担，冲突增量逐状态入台账。运行期直转经既有数组检查op按行身份比较（func行走D-4池签名）。
  - **实例化接口目标（r8）**：`o as Pred<int>`——resolver今天拒（EmitExprCastBox.cpp:145-146）；**对称开口**：resolver收实例化接口目标，运行期成员资格经D-2的implementsEdge环境行走＋实参逐位比较（与④实例化接口绑定共享同一行走——机制同建，开则同开；裸接口目标0.13.15 D-H已交付，本项是其实例化扩展）。
- **D-8 不做的**：Object→func元素存储维持编译拒绝（探针J face1）——直存形态工作、Object绕行无语料需求，放开须按存储点加运行期签名检查（struct/class元素的行检查是查表、func是签名比较，代价不对称），row身份修复后无健全性压力，维持拒绝并在手册已知限制面记录理由；接口extends子句（NLang接口无extends，非本版语言面）；值层枚举reification（装箱携枚举身份）——既定擦除语义维持；公开泛型类导入中毒族（g13，dev线0.13.17/18范围）；lambda推断链（L1，dev线）。

## 四、验收面

- **接口绑定as-T族**：裸绑定（A探针转正：合法实现者过、非实现者抛、null穿透）；实例化绑定（`Pred<int>`实现者**自匹配过**、`Pred<string>`必抛——④纳入本版）；开放边形（`class Wrap<T> implements Pred<T>`＋`Wrap<int>`实例的成员资格）；跨单元形；**Class臂封洞负钉**（r6/r6b转正：`Caster<Box<int>>`＋`Sub : Box<string>`实例的as-T必抛＋下游读值断言；`Sub : Box<int>`合法无描述符形必过）。
- **func绑定as-T族**：正确签名过、错签名抛、null穿透、泛型func值经实例化行代换（B探针转正）；**`&`位诊断负钉**（r1转正：`Caster<func<int, int&>>`编译拒＋具名诊断）；**func基类位全链钉**（探针D/r3转正：`class Use : Box<func<int,int>>`的`ou as Box<func<int,int>>`运行期过——今天host error）；**预置容器基类位全链钉**（r9/r11转正：`ou as Box<List<int>>`与`ou as Box<Dict<string,int>>`运行期过——今天host error；r10/r11b的`Caster<List<int>>`/`Caster<Dict<string,int>>`值位形态列回归护栏）；**深嵌套退化形实测探针**（第二轮评审F2：九层嵌套Box的基类位实参经编译器深度退化（`kMaxTypeDescDepth`=8→RTK_NonSerialized，TypeDescBuild.cpp:195-198）到达同default臂——先钉该形准入与运行行为，再据结论处置位点注释第三句）。
- **枚举实参族**：值位绑定回归钉（K探针转正：as-T按种类过、装箱int直转枚举维持过——值层擦除语义钉）；`class Sub : Box<Color>`合法化（RED：今天C2拒）；`as Box<Color>`过而`as Box<int>`抛（实例化身份钉）；implements边同形；嵌套递归形（`Box<List<Color>>`）。
- **数组实参族**：`Caster<Box<int>[]>`自匹配（RED：acc=10恒抛）、拒`Box<string>[]`；`Caster<Pred<int>[]>`**自匹配过**（RED：修拼写后无stamp即恒拒——缺陷10）＋拒`Pred<string>[]`（RED：今天健全性漏洞假阳性）；`Caster<func<int,int>[]>`加载并工作、拒错签名数组（RED：corrupt）；`Caster<int[]>`/`Caster<IPrint[]>`回归钉（N1/E2转正）；**直转face形自匹配**（`oPi as Array<Pred<int>>`过——r5今天恒拒）。
- **行身份族**：两个func签名数组行可分＋跨单元nlink合并后仍可分（池行重映射钉）；装载校验新判决形（伪造wire尾装置扩展：池行越界、enumKeys行越界）。
- **崩溃修复族**：`fs[0](5).toString()`/`fs.get(0)(5).toString()`编译运行绿（RED：今天崩）；对照腿G1-G4/I5全绿护栏。
- **as-target族**：`ow as func<int,int>[]`过＋错签名抛（RED：今天语法错误）；`as int[]`/`as Doc[]`回归钉；**`as Box<int>[]`回归钉**（r7已绿面防回归）；**`o as Pred<int>`过＋`o as Pred<string>`抛**（r8开口面，RED：今天编译拒）。
- **分派重整回归族**：L探针全形转正（func/Object槽往返）；C2基类位接口实参转型族；0.13.15 D-E穿线转型族全复绿；6/7/9验收e2e全绿（路线图明文回归护栏）；装箱/拆箱/cast既有e2e零翻转。
- **手册**：casts章（接口/func/枚举绑定的as-T语义、as目标位新拼写）、泛型章（枚举实参与实例化元素数组实参）、known-limitations核对（Object→func元素存储拒绝的理由面）；VERSION升0.13.16、CHANGELOG记行为变更面（C2拒绝解除＝形态由拒转收，显式标注）。
- **工具面随行**（0.13.15实施台账递延3/4）：e2e清单物理拆分（`tests/e2e/families/`按族文件＋runner启动期排序glob拼接，逻辑范围名`manifest.txt`不变，计时表与tier_coverage_check免再生成）；T0影响映射补转型/装箱族行（CastInfo.cpp/ExprResolverCast.cpp/EmitExprCast.cpp/EmitPrimOps.h，按影响映射守卫自身守则收窄）。

## 五、风险与开放问题

- **R1 wire格式变更**（NCU v2.30）：RTK_Enum新臂＋arrayTypes池行引用＋描述符种类原生化——装载/linker重映射调用点逐字段点名（F-L1纪律）、伪造wire尾装置扩新判决形、跨单元合并测试必跑；不向下兼容（既定原则），ncc/nvm同版本联动。
- **R2 消费方普查**：arg.resolvedKind切换位点＋elemKind/elemTypeIdx消费方＋RTK_Enum/RTK_Interface/RTK_Func在全部TypeDesc/TypeArgDesc消费者switch——R8式census入实施计划首任务（漏臂＝显示/拷贝/格式化/序列化类缺陷）。**已点名的真实位点清单**（第一轮评审M5勘正——初稿的「帧布局消费方须映RTK_Enum入int32槽族」是幽灵：VmClassLayout读fieldTypeKinds旧存储层通道（VmClassLayout.cpp:41），永远见不到TypeDesc的kind，两层通道平行不交叉）：装载校验ValidateTypeDescIndices、线三件套（Append/Parse/Validate）、nlink的RemapTypeDesc与合并、`EdgeArgLinkKeyToTypeArg`（D-2/D-3补臂）、实例描述符序列化器（D-5补臂）、ndb显示/流/Intrinsics逐位点census。
- **R3 实例化绑定的环境行走**：implementsEdge行走是**新遍历**（第一轮评审M3勘正——非D-E复用），开放位解析、多级链＋operand自身是实例化的组合形需语料覆盖（0.13.15第三轮五形走查先例）；裸绑定不受累（ClassChainImplementsFace直用）；Class臂封洞的穿线行走复用D-E既有机制（superClassEdge链——F-C1同路）。
- **R4 规范拼写变更的intern键影响**：ArrayArgOf改包CanonicalArgSpelling使实例化元素数组实参的intern键变（描述符池按拼写去重）——两侧同producer自洽；已核既有语料无该族条目，零翻转面。
- **R5 文法冲突**：as目标位func数组臂的`>>`拆分与扫描标志——冲突增量逐状态入台账（D-A先例）。
- **R6 崩溃修复的接收者分派波及**：SwitchContextToReceiver族改动须带对照腿护栏（G1-G4/I5），防其他种类接收者误伤。
- **R7 直通收窄的今日绿形保持**：`!actual`直通收窄只动nested非空绑定，且其中「operand自身带描述符」形不变（描述符直比臂既有）——裸类绑定（nested空）与自身描述符形合起来即既有泛型as-T e2e的全部分布（泛型类实例化的OpNew描述符附着是既有机制）；合法无描述符形（`Sub : Box<int>`实例）经穿线环境保持绿。负钉（r6/r6b）与正钉（合法无描述符形）双钉必配。
- **开放问题（第一轮评审后收口）**：①D-3枚举裁决维持推荐「升级携带名字＋解除C2拒绝」；②as-target开口＝func数组文法臂＋实例化接口目标（M7裁决：不留暗面，与④机制同建同开）；③D-8 Object→func元素存储维持拒绝（评审未翻案）；④实例化接口绑定**纳入本版**（成本按M3重估：新写implementsEdge行走、复用代换原语级件——与D-7的r8面共享行走，两面合并成本可控）。

## 六、评审与修订记录

- **第一轮第三方对抗评审（2026-12-02，评审员独立重跑必跑探针六个全部复现＋自写补充探针r1–r8，语料与运行产物temp/g16_review/）**：结论**不通过，需修订后再评**。三条Critical全数吸收：
  - **C1**（as-T通道`!actual`直通＝活的类型混淆洞，r6实证静默放行、r6b实证静默错值；0.13.15 F-C1已封直转侧、as-T侧漏封；初稿事实底座反向记为「护栏」）→ 缺陷8＋D-2 Class臂收窄（正向证明＝描述符直比或穿线环境）＋R7＋验收负钉。
  - **C2**（探针D仅钉准入，深层语义r3实测host error；`EdgeArgLinkKeyToTypeArg`位点不在任何修改面清单，D-3/④必经）→ 缺陷9＋D-1位点普查④＋D-2边转换器补全＋D-3点名RTK_Enum臂＋过期注释修正。
  - **C3**（接口实例化元素无stamp＝死绑定面，r5实证直转face形恒拒；D-1修拼写后P形从假阳性翻恒拒而验收无自匹配钉）→ 缺陷10＋D-4接口元素stamp补齐＋验收自匹配钉。
  - Medium七条同批吸收：M1（`&`位r1实证可拼——诊断升确定交付项）、M2（伪装位点四处非两处——D-1普查表）、M3（「复用D-E」失实——implementsEdge行走是新遍历，④成本重估）、M4（D-5机制错层——真修改面是序列化器RTK封闭switch非NodeKind谓词）、M5（R2帧布局风险是幽灵——VmClassLayout读fieldTypeKinds旧通道，真实清单点名）、M6（`as Box<int>[]`r7实证已绿——D-7收窄到func形）、M7（`o as Pred<int>` r8未裁决暗面——D-7对称开口，与④机制同建同开）。Low/Info（L1 TypeDesc.h头注释缺RTK_Interface臂、L4探针计数16→28勘正、L2必跑探针复现记录采信）随批落实。
  - 主会话独立核实承重声明后采信：EdgeArgLinkKeyToTypeArg default臂及其过期注释、ElemDescriptorIndexFor只认NK_ClassDecl、VmClassLayout读fieldTypeKinds、r7类形自跑复现（首跑失败系探针文件名双点笔误——ncc从文件名取模块名，点为命名空间分隔符；教训入FINDINGS头）。
- **第二轮第三方对抗评审（2026-12-02，本稿＝吸收后修订稿＋r9–r11b扩展；r9/r10两枚评审补充探针主会话已用Debug二进制独立复跑逐字一致（temp/g16/verify/），r11/r11b为Dict孪生补充实测）**：结论**通过**，进入实施计划阶段，按流程规则（Low级收口免第三轮全文复审）收口。Critical/Medium零；Low两条随批吸收：
  - **F1**（容器基类位边的wire承载种类悬而未决）→ 勘察确认**既有通道齐全**：RTK_List=8/RTK_Dict=9为描述符专属wire种类（TypeDesc.h:26-27，线格式各携T／K,V嵌套），装载侧臂（TypeDesc.cpp:237-242）与编译器生产侧（TypeDescBuild.cpp:193-204已在写RTK_Dict）都在，缺的只有运行期边转换器臂——D-2落定为镜像RTK_Array臂补List/Dict臂、叶名取kBuiltinListTypeName/kBuiltinDictTypeName常量、配对拼写以绑定侧CanonicalArgSpelling为准，**零新wire臂、零R1波及**。
  - **F2**（该default臂位点注释实为三句，第三句RTK_NonSerialized退化句与三类同准入路径、同样疑似过期）→ 注释修正扩围为**整段重写**，验收族加钉深嵌套退化形实测探针，按实测结论处置第三句。
  - 评审员同时核对通过：工具链无漂移（HEAD d99977b0）、r5/r6复跑一致、第一轮3C+7M全数真吸收（C2超额）、nlink FindEnum位点属实、双点输出名机制属实、Dict与List的wire臂同形。其保留裁决项随实施计划落实：R7的语料普查断言（先普查后定）、ndb/流/Intrinsics面census（设计层已定位，计划点名）。
