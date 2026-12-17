# v0.13.21设计spec：用户定义泛型struct＋约束面打磨批（概要设计）

状态：草案v1（2026-12-17），待独立评审循环。
事实底座：temp/v21/research_notes.md（探针A-F节，Release ncc 0.13.20亲测）。
用户既定裁定：合理性优先、不向下兼容；语言/编译器层面不符主流者须客观审核是否调整，现状不是设计依据。

## 〇 背景承载

- 泛型完善（六）：用户定义泛型struct（`struct Pair<K, V>`）。
- 约束面打磨批四项：多约束合取、`T: number`字面量混合、约束违反诊断锚定使用处、枚举入`ordered`。
- 文档清偿：`number`解锁面的关系四臂两语言漏列；窄种类折叠语义已在册（ea108283核验，只核不改）。
- roadmap v0.13.21条目随spec冻结批同步修正：删「struct是紧凑布局」现状误述（代码实况＝统一8字节槽）、
  补Go为首要参照、**「超界编译期拒」改按D-6分臂实况**（合成行mint编译期＋共享体运行期可捕获诊断
  ——roadmap现文「超界编译期拒」随M-1推翻而失准）。
- wire bump：master线NCU 2.34→2.35（dev线2.34内容不同，合并时另行对账——见风险R-3）。
- 同版吃紧时沿a/b插版先例拆v0.13.21a（spec评审后裁决）。

## 一 现状（探锚）

1. `struct Pair<K, V> { ... }`文法拒绝（struct声明无TypeParams臂）。
2. `T: number`下`a + 1`拒（`operator '+' cannot be applied to a type parameter`）。
3. `T: number`下关系四臂已可用——手册漏列。
4. 枚举实参入`ordered`拒，且诊断钉约束声明行非使用行。
5. struct＝字段＋构造器，无方法（探针钉死）——泛型struct零方法机制负担。
6. **struct布局实况：统一8字节槽**（field i居cell 2i，无偏移表）——与roadmap「紧凑布局」前提不符，
   该前提从未落进代码。非泛型struct同样不紧凑。
7. struct元素数组＝1 cell句柄（`ArrayElemCells`对RTK_Struct返回1），数组面不受记录布局影响。
8. 三族（序列化/判等/稳定化）＋GC全部按structIdx行工作——行键是设计杠杆。

## 二 主流对照（Go为首要参照——用户2026-12-17裁定：NLang的泛型和C++/Rust不太一样）

**Go（首要参照）**：GCShape Stenciling with Dictionaries（Go 1.18落地，Taylor/Griesemer设计，
实现文档＝go.googlesource.com/proposal `design/generics-implementation-gcshape.md`）。同一gcshape
（同底层类型或同为指针）共享一份编译体；每次调用携带一个**字典**——类型描述符与派生信息的隐藏实参，
让单份函数体服务多个类型参数。Russ Cox「泛型三难」（2009）框定了解空间：拖累编译器
（C/C++/Rust单态化——编译慢、体积膨胀）、拖累执行（Java擦除装箱——运行慢）、拖累程序员（不提供泛型）。
Go的定夺是折中：按形状部分单态化＋字典运行期分派。

**NLang既有泛型已经是Go形状**（本版不是引入新模型，是既有模型的自然延伸）：
- 单份共享体——NLang比Go更激进：**每声明一份体**（Go是每gcshape一份），全部实例化共享；
- 帧描述符cell＋对象/数组上的实例化描述符戳≈Go的字典——只是常驻帧内而非随调用传隐藏实参；
- T字段统一8字节槽≈Go「所有指针同一形状」——为单份体服务的**有意统一形状**；
- 种类分派op臂（OP_Add_T族）≈Go字典内的运算符派生信息。

**Go对泛型struct的处理正是D-2的先例**：每个实例化类型在编译期物化自己的具体布局与类型描述符
（`Pair[int,string]`是独立的具体类型，reflect可分辨），而方法体按shape共享——布局按实例化
具体化、代码共享，两者并行不悖。NLang struct无方法，需要物化的只有记录行本身。

**两侧对照（次要）**：单态化（C++/Rust——每实例化整类型重编，布局编译期定死，无运行期泛型机制）
与运行期实例化（CLR——装载期`CollectLayoutFieldMetadata`按需布局＋每值类型独立JITted代码；
Swift——单份泛型代码＋VWT携size/stride/拷贝销毁函数指针，元数据运行期生成）。
历史锚点：Swift早期`class Foo<T> { var item: T? }`报"non-fixed class layout"未实现而struct形态可行
——类布局须固定（字段偏移烤进共享方法），值类型布局可随实例化变化；CLR同理（引用类型共享代码、
值类型各一份）。

**对本版的指向**：NLang字节码VM无JIT重编译，纯运行期布局计算（CLR/Swift路径）须引入VWT式
间接层——与「无特别大关键性能损失下坚持KISS」相悖；纯单态化放弃体共享，代价整数量级。
**Go先例证明「布局按实例化编译期具体化＋代码共享」是主流已验证的解**：实例化点编译期mint
一张synthesized struct行——布局编译期定死进wire、运行期零布局计算、方法机制为零（struct无方法）、
VM零新增间接层。这是NLang既有「描述符行只携身份」架构的自然延伸，非另辟蹊径。

约束面（打磨批四项）逐项对照：多约束——Java `T extends A & B`、Rust `T: A + B`、C#多`where`、
Go约束集（union元素`~T | T1 | T2`形）全支持，NLang系（四）显式递延项、扩展形制已记录；
字面量混合——主流静态泛型（C#/Java/Rust）均无种类分派泛型，NLang的T op T种类分派模型已超前
（Go字典为操作符携带派生信息同属运行期分派），字面量混合是其自然外延；
诊断锚定使用处——C# CS0311/CS0314、javac均指使用点，NLang现状（钉声明行）不符主流；
枚举入ordered——Java枚举天然Comparable、C#枚举实现IComparable，枚举有序是主流，NLang拒之系缺口。

**布局密度对照**：C# Sequential/Rust repr(Rust)/Go结构体均按字段宽对齐打包；NLang统一8字节槽对
4字节种类浪费2倍、对sub-4字节种类浪费8倍以上。嵌入/自动化定位下struct的存在意义正是密度——
统一槽是实现副产物，非语言承诺（手册未承诺任何槽宽）。

## 三 设计

### D-1 struct字段布局：本版一次性收紧为cell粒度紧凑布局（裁定方向，待评审定稿）

**问题**：roadmap前提（紧凑）与代码实况（统一8字节槽）不符——两者都不能当设计依据；按用户指令
以合理性与主流为准独立裁决。

**内存模型前提（用户2026-12-17确认）**：NLang的struct实例本身就是堆记录，与class实例同机理
（AllocStructOnHeap自分片空闲表分配）——不是栈值、不内联进属主记录；嵌套struct字段与
struct元素数组同样是1 cell句柄指向独立记录。**本版不改这个模型**：紧凑化的对象是记录内
每字段的cell配给，不是内联化。

**裁定方向**：非泛型与泛型struct统一走一套新布局引擎——
- 每字段cell配额按种类：8字节种类（long/ulong/double）2 cell；其余标量（int/uint/float/short/
  ushort/char/byte/ubyte/bool）与枚举1 cell；字符串/类/接口/数组/嵌套struct字段＝句柄1 cell（不变）。
- 行内新增逐字段offset表（cell偏移），`FindFieldOffset`与其全部消费点从`2*i`改读偏移表。
- **字节级打包明确不做**：cell堆的访存原语是int32，sub-word位操作使每个字段读写付移位掩码成本，
  而主流对齐打包的动因（硬件对齐）在cell堆不存在；1 cell粒度对主流密度已取大头（int/long零浪费），
  byte类字段残余4倍浪费记录为已知取舍。KISS裁定，非现状辩护。

**影响面**（轮2复审补全：字段op与类记录共享）——OP_LoadField/OP_StoreField为struct与class
记录**共用**（类字段读取同发射OP_LoadField，EmitExprMemberFieldLoad.cpp:89-105；类记录同住
m_structHeap，AllocClassOnHeap cell 0=classIdx）。行相对化的op臂必须**按槽位种类分支**：
`m_slotKinds=RTK_Struct`走行偏移表，class槽走既有烤死偏移路径——形态1（改既有op语义）须把
类发射位（EmitClassFieldLoad/Store与类字段初始化器等一切类字段发射点）与struct发射位一并过盘，
形态2（泛型struct专属op对）则类路径零触碰。两形态的成本差按此项重估。其余清单不变：
编译端FindFieldOffset（FieldOffsets.cpp）与位置式初始化列表臂（EmitInitListAggregate.cpp:120-124
直乘stride——改读FindFieldOffset同源偏移表）；VM端AllocStructOnHeap、MarkStructFields、
StructValuesEqual、Serialize/DeserializeStructFields、CopyStructInPlace/DeepCopyStruct、装箱payload臂、
宿主桥ResolveHostField（VmExecutorHostBridge.cpp:392的fieldIndex*2——embed
ObjectProxy::getField/setField对宿主用户可见，随行偏移表改）；wire struct行（＋offset/width通道）。
数组面零影响（句柄1 cell）。验收面补三腿：位置式初始化列表往返、embed宿主字段读写往返、
**类字段读写回归腿**（形态1必含，防op改判伤及类路径）。

### D-2 泛型struct机制：实例化点编译期mint合成行（Go先例背书）

**Go先例**：Go对泛型struct类型的每个实例化在编译期物化自己的具体布局与类型描述符，
方法体按shape共享——「布局按实例化编译期具体化＋代码共享」是Go 1.18以来的既定机制；
NLang的对应物＝实例化点mint合成struct行，且struct无方法、物化面更小。

**与Go的一处关键差异（首轮评审H-1裁定）**：Go共享的只有方法体——每个实例化的字段偏移都是
具体类型自己的编译期常量（unsafe.Offsetof语义），不存在「一份代码服务多布局」；NLang的
struct构造器体与类方法体一样单次编译共享，一个ctor体要服务布局互异的多张合成行，
烤死的字节偏移不可用。裁定＝**模板struct的ctor体内字段访问发射为行相对寻址**：
字段位不烤偏移常量，发射「字段序数」；op在运行期由记录头structIdx查该行偏移表。
形态二选一（实施计划首任务以现有op表空间与发射通道成本定）：
- 形态1：OP_LoadField/OP_StoreField语义升级为「行相对」——fieldOff操作数改解释为字段序数，
  运行期查行偏移表取真实cell偏移（**零开销快路径仅在纯统一跨度行成立**——D-1混合配额下
  long/int行的偏移表对序数非线性，非仿射行必须走查表；「退化为序数×跨度」的快路径判定
  以行内配额是否单一为准，实施计划首任务核）；
- 形态2：泛型struct专属新op对（OP_LoadFieldT/OP_StoreFieldT）——泛型模板行发射新op，
  非泛型struct保持既有op与烤死偏移。
形态1改既有op语义（VM改动集中两臂＋发射端），形态2零语义改动但加op对与发射分叉。
**「VM零改动」口径就此撤销**（首轮评审判定成立），如实记为「VM字段op两臂按行偏移表分派」。

**模板行占位字段的cell配额**：模板行不参与分配（合成行才分配），占位字段（RTK_TypeParam）
在模板行偏移表记「待定」；偏移表计算只在合成行mint时运行。模板行的fieldDefaults不携带
T字段项（T字段不带初始化器——既有拒绝继续成立），合成行的零值由具体kind沿
AllocStructOnHeap既有零化与嵌套分配环（VmExecutorAlloc.cpp:62-68）产生——无需开放位
解析器参与。

- 模板struct行携TypeParams＋占位字段（kind=RTK_TypeParam＋序数，镜像类字段通道fieldClassIndices）。
- 实例化点（`Pair<int, string>`出现在任何声明/表达式位）按规范描述符拼写mint一张**合成struct行**：
  全部字段kind代入为具体种类，经D-1布局引擎定偏移；行注册表按描述符拼写去重（镜像类实例化行通道）。
- **三族与GC零改动**（相对首轮稿「VM零改动」的精确化）：序列化/判等/稳定化/GC/AllocStructOnHeap
  全部按structIdx行工作，合成行就是structIdx行；需要动的只有字段访问op两臂的寻址方式（H-1裁定）
  与模板ctor体的发射形态。这是选合成行方案（对立方案＝三族各加T臂运行期分派）的决定性理由：
  改动集中字段寻址一处，不散布三族。
- struct无方法，无方法编译负担；构造器通道＝既有ctor索引机制，合成行mint时把模板ctor行克隆为
  合成行自己的ctor行号（发射与调用点按行号解析——镜像类实例化行通道先例），避免全局ctor索引表
  膨胀。
- 跨模块：消费单元自行mint合成行，身份经描述符拼写行（既有通道）；生产方模板行随NCU声明面走；
  消费方mint的合成行作为普通struct行序列化进消费方镜像（wire面即覆盖），其name取规范描述符拼写
  （结构数组序列化以行name为自描述键，跨模块往返两侧mint同名行）。
- **开放位嵌套struct字段的拒绝（独立论证，首轮评审H-3改写）**：类机制接纳开放位字段
  （`class Sub<T> { public Wrap<T> f; }`绿——类字段是擦除8字节槽，开放位零成本）；合成行模型
  需要具体行号才能算布局，开放位嵌套struct字段在mint时无法代入。裁定＝拒绝并具名诊断
  （`cannot lay out the struct instantiation ... : the argument of field "f" is an open
  type parameter; instantiate through a closed instantiation instead`）。**类/struct不对称**
  须写进手册（struct字段类型提及开放参数的嵌套struct实例化被拒，类字段不受此限）——
  这是布局模型差异的自然后果，非任意限制。开放位作**顶层实参**（`struct Box<T>`被
  `class Cls<U>`体内以`Box<U>`实例化）同样拒绝（合成行无法闭合）。
  T字段默认值/零记录：合成行kind已是具体种类，零值由AllocStructOnHeap既有零化环产生；
  fieldDefaults本身零改动。

### D-3 文法：struct声明TypeParams臂

镜像class声明形：`struct Name<TypeParams> { fields; ctors }`；与D-5多约束共用约束产生式扩展。
约束位关键词拦截（`T: int`错位文案）沿（四）D-1既定纪律一并覆盖struct臂。

### D-4 构造与实例化

`Pair<int, string> p = Pair<int, string>(1, "a");`——构造调用按既有struct构造通道，
分配走合成行号；无声明目标的裸名构造沿类机制先例拒绝（诊断点名拼写要求）。

### D-5 多约束合取

- 拼写：`T: Pred & number`——**`&`分隔**（Swift先例）。逗号在尖括号内与参数分隔符冲突
  （`<K: A, B, V>`歧义），排除；`+`是算术记号，约束位排除。
- 约束产生式向列表生长：（四）D-1预留的扩展形制；族约束与名义约束可合取，
  多个名义约束语义＝实参须到达**每一个**名义目标（类链/接口链各自行走）。
- wire：约束块单值扩「计数前缀＋列表」，NCU 2.35。
- 冲突/重复约束（`T: number & number`）**同形折叠**（同一约束出现多次按一次计）；
  异形约束合取全部保留逐一检查——不可满足的合取（如两互斥名义目标）是**合法声明**，
  实例化点无实参可满足时报具名诊断（Java/C#先例：约束集语义＝合取，满足性是实例化点的事）。
  （首轮评审L-2裁定落地，不再递延评审轮。）

### D-6 `T: number`字面量混合

- 契约：`a + 1`在T:number体内合法；字面量按**该实例化的T种类**定域（与T op T同构）、
  结果类型仍T；窄种类按既有域回绕语义（§4.12.12）。
- 超界字面量的拒绝位点（首轮评审M-1重推——「实例化咽喉编译期拒」臂前提为假：T字段初始化器
  今天整体被拒，不存在每实例化编译的检查位）：
  - **一切单次编译共享体**（方法体、struct ctor体、自由函数体；T字段初始化器若未来解禁亦同）
    ＝**运行期具名可捕获诊断**（超界字面量＝可捕获具名异常，镜像既有除零语义；
    算术结果窄域静默回绕保持既有语义——两态分开表述，首轮评审Info项采纳）。
    理由：共享体只编译一次，「编译期拒」在该位置物理上不存在检查点——这是单份体模型的必然，
    Go字典路径同构（运行期分派即运行期检查）。
  - **合成行mint**（约束检查位）＝编译期——仅覆盖泛型struct字段位（若字段提及T的默认值形态，
    随D-2占位字段默认值裁定自然处理）。
- 跨参数形`k + v`维持拒（单op单序数位的技术边界不变）；关系臂同律（`a < 3`与`a + 1`同裁定）。
- 泛型自由函数体与类方法体同臂（单次编译共享体，运行期诊断）。

### D-7 约束违反诊断锚定使用处

检查已在实例化/调用点执行——诊断改钉**写错实参处**，附注约束声明位置（`...; the constraint is
declared at <file:line>`）。属诊断文案族，「已知限制」不动。

### D-8 枚举入`ordered`

- 编译期：枚举RTK入ordered族接纳集；`number`不入（枚举无数值运算语义——与bool不入族同理）。
- 运行期：T关系臂switch加枚举臂，按底层整型值比较（Java Comparable/C# IComparable先例）。
- `bool`维持不入族（既定裁定）。
- **文档连带（首轮评审M-4）**：§4.12.12族成员句随本项作废改写——现行「没有其他种类进入任何一族：
  `bool`、枚举、结构体……都被拒」中「枚举」须移出拒绝清单（zh:314/en:713-715两语言）；
  D-10清单补入该句。

### D-9 wire与版本

- NCU 2.34→2.35：struct行＋offset/width通道；模板struct行TypeParams；约束块列表化。
  NCU章（formats/28-ncu.md）按§28.1「整章重写」惯例随本版重写（首轮评审M-4补入）。
- 旧镜像按既有重编译诊断拒收，无迁移。
- `VERSION`→0.13.21；CHANGELOG中英成对；手册§4.7（struct）＋§4.12新增小节中英成对
  （首轮评审L-1：struct是§4.7，§4.8是类）。

### D-10 文档清偿（并入本版）

- 手册zh/en＋CHANGELOG：`number`解锁面补列关系四臂`< <= > >=`（实测钉死）。
- 手册zh/en §4.12.12族成员句：枚举移出拒绝清单（D-8连带）。
- 泛型struct规格入册（§4.7/§4.12新小节，中英成对）；类/struct开放位不对称写明（D-2裁定）；
  已知限制核对（「泛型struct不支持」条目解除）。
- 新产生式的bison冲突增量沿（四）D-A台账纪律记录（Info项采纳）。

## 四 验收面（e2e骨架，实施计划细化）

- 泛型struct：实例化往返（各字段种类全谱）、嵌套struct实参、跨模块密封布局、合成行去重、
  无声明目标裸名拒、开放位拒。
- 布局收紧：既有struct全族回归绿（行为不变、密度改善不破坏语义）；序列化roundtrip、
  深值判等、容器稳定化、装箱/GC照常。
- 多约束：族∩名义、多名义、冲突诊断、跨模块约束列表wire。
- 字面量混合：`a + 1`/`a < 3`各实例化定域、超界两臂（合成行mint编译期检查／共享体运行期
  可捕获诊断）、窄域回绕。
- 诊断锚定：写错实参行＋附注声明行。
- 枚举入ordered：全关系四臂×枚举、bool仍拒、number仍拒枚举。

## 五 风险

- R-1 布局收紧触碰全部struct消费点——逐点有explore锚点清单，但e2e回归面大；
  实施计划须按消费点分任务并先跑全量struct族基线。
- R-2 同版承载泛型struct＋布局收紧＋约束四项，体量大——若评审判吃紧按既定先例拆v0.13.21a
  （候选切分：布局收紧独立成a版先行，泛型struct骑其上）。
- R-3 分支格式对账：dev线2.34与master线2.34内容不同，下一次双线合并时需统一重编号
  （合并期问题，本版按master线2.35推进并在roadmap挂账）。
- R-4 约束列表wire扩列触碰stub三臂重建——镜像v0.13.19通道，风险低但须三臂对称验证。

## 递延项（每条带独立理由，非现状辩护）

- **容器负载优化（数组等容器内嵌/专区分配struct元素）**（用户2026-12-17指出方向）：当前
  struct元素数组与嵌套struct字段均为1 cell句柄指向独立堆记录——每元素独立分配/回收是容器
  场景的真实优化空间。不并入本版的独立理由：它改变GC根集走查（MarkStructFields按行、
  容器标记按元素句柄）、容器负载布局（ArrayElemCells）与元素别名/稳定化语义三条独立轴，
  是一个自成一体的设计面；且与泛型struct正交（非泛型struct元素同样受益）。按开工封版惯例，
  立roadmap挂账条目，需求成熟时独立设计。


## 六 评审记录

（**编号纪元注记**：轮1评审时旧稿的D-9=枚举常量探针（已删除）、D-10=wire、D-11=文档；
轮1修订后重编号为D-9=wire、D-10=文档。本节引述按各自纪元原文记录，正文以现编号为准。）

**轮1（2026-12-17，独立代理，判定「须修订后再评」：3 High、4 Medium、2 Low、2 Info；
探针p01-p17归档temp/review_v21/）**——采信并修订：
- **H-1**：D-1×D-2交互未裁决（共享ctor体烤死字节偏移与逐实例化布局互斥；模板行占位字段配额未定）
  →D-2裁定「行相对寻址」（形态1/2二选一留实施计划首任务），「VM零改动」口径撤销改「三族与GC零改动
  ＋字段op两臂行偏移分派」，模板行占位字段「待定」＋fieldDefaults不携T字段项入文。
- **H-2**：D-9前提不可复现（评审者p06a与我复跑均绿；原始红探针系构造器不匹配假象）
  →D-9删除；教训「探针不归档不可作现状断言」落研究底座。
- **H-3**：「沿类机制先例拒绝开放位」为假（类接纳开放位字段，§4.12.4 Node<T>先例）
  →改写为独立论证＋类/struct不对称写进手册＋开放位顶层实参同拒。
- **M-1**：D-6「实例化咽喉」臂前提为假（T字段初始化器今天整体被拒）→分臂重推：
  一切共享体＝运行期诊断，合成行mint＝编译期，自由函数体同臂入文。
- **M-2**：D-1影响面漏三处（OpLoadField/OpStoreField本身、位置式初始化列表臂、宿主桥
  ResolveHostField）→影响面清单补全＋验收面补两腿。
- **M-3**：合成行运行期存在与命名身份未裁决→消费方mint合成行作为普通struct行序列化进
  消费方镜像、name取规范描述符拼写（结构数组序列化行name自描述键）入文。
- **M-4**：D-11清单不全（§4.12.12族成员句枚举移出、NCU章整章重写）→D-8连带句＋D-9补入。
- **L-1**：struct章节号§4.8→§4.7；**L-2**：重复约束裁定本轮落地（同形折叠＋不可满足合取合法）。
- **Info**：bison冲突台账承诺入D-10；「可捕获」措辞分态；28-ncu.md 2.33与代码2.34差异＝R-3范畴。
- 评审者未能评估项：D节主流调研未联网复核（我已按Go参照重调研修正）、dev线2.34差异（R-3挂账）。

**轮2（2026-12-17，独立代理scoped复审，判定「须再修订」：轮1九项处置全部ADDRESSED零回归；
修订自身暴露六处新缺陷——2 Medium、3 Low、1 Info，全部1-3行编辑量）**——采信并修订：
- **缺陷1（M）**：验收面字面量混合腿仍写死轮1前的「咽喉拒」死术语→改「合成行mint编译期／
  共享体运行期可捕获诊断」两臂实况。
- **缺陷2（M）**：D-1影响面漏OP_LoadField/OP_StoreField与class记录共享（类字段读取同发射
  OP_LoadField、类记录同住m_structHeap）→行相对化须按槽位种类分支保类路径；形态1须过盘一切
  类字段发射位、形态2类路径零触碰、两形态成本差按此项重估；验收面补类字段读写回归腿。
- **缺陷3（L）**：形态1「退化为序数×跨度」快路径断言在混合配额行为假（偏移对序数非仿射）→
  改「快路径仅统一跨度行成立，混合行必须查表」。
- **缺陷4（L）**：roadmap同步项漏M-1翻转的第二处矛盾（「超界编译期拒」失准）→同步句补入。
- **缺陷5（I）**：「零值走StructKindFieldZero」命名错位（该机理是开放位解析器，合成行零值
  实走AllocStructOnHeap零化环）→两处改述。
- **缺陷6（L/I）**：评审记录混用两个编号纪元→加纪元注记。
轮2判定路径：缺陷1-6修复后即达冻结面，无需再全量复审（轮2原文：「a quick fix pass
addressing 1-6 should reach freeze-ready without another full review round」）。
