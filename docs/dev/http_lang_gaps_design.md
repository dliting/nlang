# HTTP库实施遗留的语言面缺口清偿设计

概要设计（spec）。锚定提交`9e4742d6`（分支`dev`，VERSION 0.13.13a）；事实面探针`temp/lang_gaps_probe/`（2026-11-29以该提交的Release构型直调`ncc build`/`nvm`复测，判决索引在`results.log`，诊断逐字在各探针同名`.ncc.err`）。交付版本**v0.13.13b**（dev线下一补丁，避开master线在编的0.13.14泛型完善（一）；后缀先例0.13.12a/0.13.13a）。逐文件改动清单、NCU记录形状与版本号的落点、e2e语料全清单与门禁批次切分属实施计划，另文。

## 一、问题与目标

roadmap「HTTP库实施期间的语言层面缺口」三条（`docs/roadmap.md`远期特性，2026-11-09实测登记）：

1. 文件级变量不能与`main()`并存（现报`top-level statements cannot be combined with an explicit main() function`，共享计数器只能塞进只装静态字段的持有类）；
2. 类类型形参的实参不能写`f(null)`（须先声明一个值为null的局部变量再传）；
3. 同类`static const`不能用于实例字段初始化器。

三条同属一族：**声明处的接线面没有把该接的类型或身份接进去**——缺口1是文件级变量声明被当成脚本语句（声明身份缺失），缺口2是实参位的null策略没有给引用类型形参授接受条目（标记在位、接桥缺条目），缺口3是初始化器判定没接上类里已有的可折叠性谓词（折叠漏接）。这与v0.13.13a清偿的web框架五条（`docs/dev/web_framework_lang_gaps_design.md`）是同一族的延续。

目标：按合理性优先（现代主流语言的通行做法、逻辑自洽、程序员易用）一次清偿三条；不向下兼容（2026-09-14全局裁定）；三条都不记入手册「已知限制」。

## 二、事实面（2026-11-29于`9e4742d6`的`build-dev` Release构型复测）

探针以直调`ncc build`＋`nvm`实测（编译腿rc=1为`ncc`判决，接受腿rc为程序退出码）；下表「现状」列均为判决原文或其等值缩写，逐字文本见探针目录的`.ncc.err`与`results.log`。

### 缺口1：文件级变量

| 拼写 | 现状 | 对照腿 |
|---|---|---|
| `int counter = 0;`＋自由函数＋`main()`（p1） | rc=1，main处报`top-level statements cannot be combined with an explicit main() function; move the statements into main() or remove main()` | 同文件改`public static`持有类＋`main()`绿（p1i，rc=3）——即roadmap点名的绕行形制 |
| `static int counter = 0;`＋`main()`（p1b） | 同上（line 4, char 1） | — |
| 仅文件级变量＋语句、无`main()`（p1c） | 绿（rc=4）：变量当脚本语句，合成入口按序执行 | — |
| `static int x = 1;`＋语句、无`main()`（p1d） | rc=1，`Static local variables must be declared inside a function.` | — |
| 脚本形制下文件级变量＋引用它的函数（p1h） | rc=1×3，`Cannot resolve the field: counter.`——变量是合成入口的局部，声明的函数看不见 | — |
| 被import的单元含文件级变量（lib1g.n＋use1g.n） | rc=1，`imported unit "…lib1g.n" contains top-level statements` | — |
| 仅一条`int counter = 2;`、无任何语句的文件（p1e，新增探针） | 绿（rc=0）：今天按脚本形制编译，合成入口体就是那条声明 | D-1的入口翻转判据（此行为按不向下兼容裁定改变） |

补充事实：`Foo f();`（零参构造**表达式语句**）＋`main()`仍应报并存错（`tests/e2e/err_top_level_zero_arg_with_main.n`在册）——缺口1不得把语句放进来；`tests/e2e/top_level_workaround.n`（rc=5）已经在脚本形制下使用**类类型**的文件级变量`Base base = Base(5);`——「文件级变量仅限标量」不是现状也不是约束的既有证据；§6.1现文「at the top level it is a compile-time error」与§3.1现文「There are no top-level variables」是手册侧的两处对应句。

### 缺口2：`f(null)`实参

| 拼写 | 现状 | 对照腿 |
|---|---|---|
| `take(null)`，形参`Node`类（p2c） | rc=1，`The function invoke "take(0)" is not compatible with the declaration.`＋`Argument 1 of "take" has type "Int32"; "class Node" expected.` | 先声明`Node n = null;`再传绿（p2b/p2d，roadmap点名的绕行） |
| `take(null)`，形参接口（p2j）／函数类型（p2m） | 同族拒绝（`"interface Iface" expected`／`"class func<Int32, Int32>" expected`） | — |
| `take(null)`，形参数组（p2k）／`Object`（p2l） | 绿（rc=7）——这两族今天已走桥 | — |
| `return null;`（p2e）／数组元素`[null]`（p2f）／形参默认值`Node n = null`（p2g） | 全绿——赋值、return、初始化器、默认值四路都已走桥 | — |
| `Box(null)`构造调用实参（p2r，新增探针） | rc=1，`no constructor of class "Box" matches the argument list`——构造调用臂今日整体拒，诊断走构造匹配形状 | 先声明`Node n = null;`再传绿（p2t，rc=7）——局部中转绕行对构造臂同样成立 |
| `s.take(null)`方法调用实参（p2s，新增探针） | rc=1，`The function invoke "take(0)" is not compatible with the declaration.`——方法调用臂与普通调用臂同拒 | 先声明`Node n = null;`再传绿（p2u，rc=7）——局部中转绕行对方法臂同样成立 |
| `takeS(null)`，形参`string`（p2n） | rc=1，`cannot be null: string is a value type; use "" or string.EMPTY.`（另有前置类型拒绝一行） | 该专臂按设计保留（§4.4矩阵string行） |

根因：null字面量在语法层脱化为`Int32`零值＋`NF_NullLiteral`标记（`nlang.y:3039`）；赋值、return、初始化器、默认值四路经`CastInfo`通道携带标记过桥（`CastInfo.cpp:141/286/318`）。实参位同样有自己的显式null策略判定点`NullBindingVerdict`（`ExprResolverBinding.cpp:89`）：数组臂直接放行（p2k绿的来源），`string`臂发专诊断（p2n专诊断的来源），其余臂按注释明示「Class/interface formals fall through to the distance calculation」落入`CalcTypeDistance`打分阶梯（函数类型形参以`class func<…>`建模——p2m诊断`"class func<Int32, Int32>" expected`为证——同经此道）（`ExprResolverCast.cpp:248`），而这条阶梯是纯类型层测试（`CanImplicitlyBind`，`ExprResolverInvokeDiag.cpp:249`另要求转换种类属于自动放行族），完全不看标记，`Int32`×类没有对应档位即判不可容——**标记没有被丢弃，缺的是实参位给它授接受条目这一步**。§4.4转换矩阵早已承诺「值为null字面量且目标是引用类型」对一切引用类型成立，`formats/28-ncu.md`的线格式null记录也与类型无关；**唯独实参这条臂漏接**，spec面无需新增承诺。

### 缺口3：实例字段初始化器

| 拼写 | 现状 | 对照腿 |
|---|---|---|
| 本类裸拼写`BASE`（p3g）／本类限定`CfgQual.BASE`（p3h）／他类限定`Knob.BASE`（p3i）的`static const`（可折叠道）入实例字段初始化器 | 三拼写全拒：`the initializer of field "size" must be a constant expression.`（字段名随探针字段而变，下同） | 函数体内读限定`static const`绿（p3j，rc=16）；构造器体内赋值实例字段再读出绿（p3p，rc=10，新增探针）；字面量初始化器绿（p3f） |
| 复合表达式`Knob.BASE + 1`入实例字段初始化器（p3q，新增探针） | rc=1，同一诊断 | 纯字面量算术`3 + 4`（p3r，新增探针）同拒——现契约边界是「单一常量」，任何运算组合都不在折叠域 |
| 枚举成员`Color.RED`入实例字段初始化器（p3n，新增探针） | rc=1，同一诊断 | — |
| 限定`static const`入**struct**字段初始化器（p3o，新增探针） | rc=1，同一诊断 | — |
| 实例字段引用／`this.a`／静态成员**调用**（p3k/p3l/p3m） | 同拒 | 在册语料`class_field_init_nonconst`与`err_struct_field_init_nonconst`钉的就是「必须为常量表达式」——这三臂是应保留的负例 |

根因：初始化器判定器`FieldInitializerChecks.hpp ClassifyConstantInitializer`只收字面量；类里另有一枚已实现的`static const`折叠性谓词（同文件`StaticConstFoldsAtCompileTime`，服务`static const`自身折叠与构造器默认值面）没有接到初始化器判定——折叠域是漏接，不是缺失。

## 三、业界先例

- **文件级变量是声明不是语句**（D-1的方向）：C++命名空间作用域变量（[basic.scope.namespace]）与全局变量具静态存储时长；Kotlin顶层属性（官方文档「程序基础」章：顶层函数与顶层属性编译为文件门面类的静态成员，其可见性规则与包作用域其他顶层声明一致）；Go包级变量（包作用域，先于`main`初始化）；Rust顶层项一律声明形。四者的共同点是「文件级变量＝声明、静态存储、与文件级函数同可见性」，分歧在初始化时机（C++程序启动期且跨TU次序不定即有名的static initialization order fiasco；Go依赖序启动期 eager；Kotlin在文件门面类加载时）。
- **null字面量直传引用形参**（D-2）：Java的null类型可转一切引用类型（JLS §5.1.9引用类型转换，经§5.3方法调用上下文同样适用）；C#、Kotlin、Swift的null/nil字面量在任何引用形参位直传。NLang §4.4矩阵是本承诺的同一形状，缺的只是实参臂的实现。
- **折叠静态常量入成员初始化器**（D-3）：C++的默认成员初始化器在常量可折叠处编译期折叠，限定访问的`static constexpr`成员与枚举数（enumerator）都在常量表达式文法内（[expr.const]）；枚举数是各语言的常量（Java枚举常量、C++ enumerator、Go iota序列）。Java的实例初始化器允许任意表达式，比NLang的「常量表达式」契约宽，NLang不跟（见D-3边界）。

## 四、逐项裁决

### D-1（缺口1）文件级变量升格为模块变量

- **裁决**：文件级的变量声明是一等**声明**（下称*模块变量*），不再是脚本语句。其存储与初始化语义＝§4.8.8静态字段的完整语义：初始化器可选（缺省取类型默认值）、惰性求值（对该模块的首次使用触发，恰一次）、初始化异常在使用处可捕获且重试、循环等待以`InitializationException`（§8.3）报在读取处、struct类型走深拷贝值语义、GC根扫描照静态面覆盖。实现载体＝编译期为该单元生成隐藏的模块静态持有（与程序员今天手搭的「只装静态字段的持有类」同形），全套既有设施原样复用。
- **类型面**：与静态字段可持有的全部类型同集——标量、`string`、类引用、struct、数组、函数类型皆可。理由：设施本就统一承载这个面（机制零增量）；`top_level_workaround.n`语料已经依赖类类型的文件级变量（收紧会把在册绿腿改红，且说不出理由）；Kotlin/Go/C++的顶层变量皆无类型限制。「仅标量与string」的早期草案形制予以**撤销**——它没有独立理由，其配套诊断「此类请用类的静态字段」与「模块变量就是静态字段」的事实自相矛盾。
- **修饰符**：裸拼写默认`public`，可带`private`/`protected`（与顶层函数§7.1同形）；`static`标志在文件级接受且无效果（沿§7.1顶层函数既有约定——模块变量本来就是静态存储，标志冗余但无害，拒绝它反而与函数面不对称）；`const`修饰生效＝`static const`语义（可折叠道编译期折叠，否则惰性道只读）。文件级变量声明位于任何函数体之外，`this`不在作用域，无「引用实例」可言。
- **可见性**：限定名可见规则照搬顶层函数（§3.6）——同单元内裸名恒可见且**与声明顺序无关**，跨单元裸名仅限同目录规则；限定拼写`p.v`经import门（§3.3/§3.6），声明访问（§7.1）在门上叠加。同单元无序可见沿用顶层函数的实测形状（先声明的函数体内解析后声明的函数，互相递归绿，p4），与Kotlin/Go的包级声明形制一致；§3.5「referring to a local name before its declaration is a compile-time error」一臂限定函数内局部名，程序作用域成员本就不受声明位置约束——手册同步时在§3.5页把这个界线写明，不留两条句子的表面矛盾。惰性初始化协议把初始化触发在**执行期**首次读取处，可见性与初始化时刻无关，因此无序可见不产生「读在初始化前」的歧义。被import单元含模块变量一律放行（它是声明不是语句，import门的「含顶层语句」臂只拒语句），持有类绕行就此退役。
- **命名冲突**：同一裸名池内两个模块变量同名＝编译错误（§3.7「同种同名」面的自然扩展）；模块变量与顶层函数同名＝编译错误——二者在值位置都要竞争（函数值可被引用、可作一等值，§7.4），无上下文消歧规则，判冲突比留歧义清晰；模块变量与类型名共存照§3.6「值绑定不遮蔽类型绑定」，无需新规则。
- **脚本形制与入口**：模块变量不构成脚本体（§3.2「脚本体由顶层语句构成」的定义收窄为真语句）；由此**仅含变量声明、无任何语句**的文件不再有入口——今天它按脚本形制编译通过（合成入口体就是那条声明），此行为翻转：单独构建时落入§3.2既有的无入口构建臂（「A build whose units supply no entry produces a library package with no entry record」，§3.9），不再是可执行形制。按不向下兼容裁定：入口的意义是「有可执行语句」，纯声明文件本就是库形制，手册已为它备好落点。p1c型脚本行为不变：模块变量的初始化发生在首次读取处，与语句序天然一致。
- **§6.1联动**：静态局部规则句「The declaration may appear in a function or method body; at the top level it is a compile-time error, and so is one inside a generic class or method (§4.12).」中顶层一臂改写为文件级声明形制；泛型类/方法内拒绝臂同句不动（该句是同文里唯一陈述此拒绝的位置，§4.12章只是被指针引用的泛型章，并不重述它）。诊断句`Static local variables must be declared inside a function.`失去顶层触发臂——实施计划期先核lambda体等其余形态是否仍可达，不可达则整条退役（在册语料`err_static_local_toplevel.n`随§六翻转），仍可达则按剩余形态改写措辞。
- **NCU**：模块变量以顶层成员的声明记录进编译单元镜像（与顶层函数记录同层）；初始化器不进镜像的消费面——它属定义单元的惰性初始化代码，跨模块读模块变量只依赖其声明类型（与§4.8.8静态成员跨模块访问同形）。需要新增内容kind还是复用既有记录形状、NCU格式版本是否提升，计划期钉（§28章随之）。
- **否决的备选**：
  - 仅标量/string类型——见「类型面」，撤销；
  - 入口时刻急切初始化（脚本体首/`main()`前缀跑模块初始化）——引入第二套初始化时机心智（与§6.1/§4.8.8的惰性道不同形），跨单元初始化序与初始化异常逃逸进程序启动的形制都要另立，C++的静态初始化序乱局即其前车之鉴；惰性道的首次使用语义对p1c等全部在册腿给出同值行为；
  - 保留「脚本局部」表示、仅放宽与`main()`的并存门——救不了p1h（函数仍看不见变量）与被import臂，缺口没闭合。

### D-2（缺口2）null字面量实参接入既有引用转换桥

- **裁决**：实参绑定层认`NF_NullLiteral`标记：目标是引用类型（类、接口、函数类型、数组、`Object`）时，带标记的`Int32`零值经与赋值/return/初始化器同一转换桥放行（§4.4矩阵兑现）；无标记的裸`Int32`实参仍拒，诊断措辞「…only the null literal converts…」原样保留（`assign_int_to_class`、`assign_int_to_interface`、`assign_enum_to_class`、`subscript_store_int_to_class_elem`、`container_prim_to_arrayelem_store_reject`、`container_store_int_to_class_elem_reject`六枚在册钉不破）。`string`形参保持专诊断（p2n）。
- **重载决议**：null字面量以「null→引用类型」的隐式转换参与§7.3既有的决议——可行性判定（§4.4隐式转换可及）与打分（每个转换步一跳、总分最小者胜出、并列即歧义诊断）全部沿用，不新增选择语义；null同时适配多个引用重载时所得即§7.3规则的自然结果，实施计划期补钉该形态语料。
- **范围**：普通调用、构造调用、方法调用的实参位同一通道一并放行（§4.4的承诺不分调用拼写）；跨模块声明的形参在消费方按声明类型解析，NCU不参与实参表达式。
- **理由**：矩阵早已承诺、机制已有桥、缺口只是实参这条臂的策略判定点没给引用形参授接受条目——在判定点补条目即全臂闭合；这是三缺口里改动面最小的一条。
- **否决的备选**：继续要求先落带类型局部再传——正是roadmap点名的转嫁；泛化`Int32`→类实参（连裸`0`都放行）——破坏「只有null字面量可转」的既有契约与六枚在册钉（名单见「裁决」条），制造int/引用混淆。

### D-3（缺口3）折叠静态常量与枚举成员入字段初始化器

- **裁决**：类与struct的字段初始化器（§4.8.3/§4.7.2）接纳可编译期折叠的成员引用——编译期折叠道的`static const`（本类裸拼写、类型名限定、跨模块`p.K.M`限定三拼写，访问规则与§4.8.8对限定拼写的既有约定同形）与枚举成员。折叠为字面量后进入既有构造注入路径：**不新增任何求值时刻**，扩大的只是折叠域（判定器接上已存在的折叠性谓词）。
- **边界（裁决）**：惰性道的`static const`（初始化器不可折叠，如`static Registry anchor = Registry()`）仍拒入字段初始化器，沿用现诊断`the initializer of field "x" must be a constant expression.`。理由：其一，实例初始化器的「常量表达式」契约应当保持构造零失败面——惰性道读取可能触发`InitializationException`（§4.8.8循环协议），字段默认值在构造期抛出对使用者是意外失败；其二，跨模块消费方要为非常量成员引用重建初始化期读取，NCU载荷代价买不回动机案例（roadmap点名的是常量）；其三，逃逸通道平顺——构造器体内赋值实例字段本来就能读（p3p绿），手册§4.8.3已把「不得引用字段或`this`」画在同一句里，语义自洽。
- **复合表达式仍处折叠域外（裁决）**：`Knob.BASE + 1`今日拒（p3q），D-3后仍拒——纯字面量算术`3 + 4`今日同样拒（p3r）。现契约的边界从来是「单一常量」（单一字面量，可带一元负号），不是「可折叠的常量表达式」；D-3后边界平移为「单一字面量或单一可折叠成员引用」，两个形制下复合拼写都在界外。放开运算符组合是独立的语言面决策，届时应把字面量臂与成员引用臂同批抬高，而不是只为新开的成员引用臂放宽；动机案例有直接写值与构造体内赋值两条平平顺顺的逃逸通道。折叠域扩大后此界线的诊断文案不变，实施计划期为`Knob.BASE + 1`与`3 + 4`两形各钉一条拒绝腿（见§八）。
- **负例保持**：实例字段引用、`this`、任何调用、普通（非常量）静态字段读取仍拒；`class_field_init_nonconst`与`err_struct_field_init_nonconst`在册钉不动。
- **理由**：枚举数与折叠`static const`是各语言的常量（§三），C++的默认成员初始化器就在常量可折叠处折；NLang的折叠性谓词已为`static const`自身折叠与构造器默认值面（v0.13.13a D-5）服役，初始化器判定漏接是遗漏而非设计。
- **否决的备选**：放行一切静态字段读取——丢掉「常量表达式」契约，字段默认值随初始化时刻漂移、构造期可抛，失败面从编译期挪到运行期；把初始化器改为运行期表达式注入——改变注入是「克隆折叠字面量」的既有形状，牵动GC与异常路径，为窄收益付宽代价。

## 五、跨缺口不变量与实现落点（概要）

- 三条修法共享同一形状：**在咽喉点接上既有通道**——D-1接的是文件级声明的路由与静态字段设施，D-2接的是实参绑定与既有转换桥之间的标记，D-3接的是初始化器判定与既有折叠性谓词。均不新增求值时刻、不新增诊断家族、不新增语言心智。
- D-1落点（概要）：语法层需扩一条臂——裸拼写与`static`/`const`形制已有parse路径（文件级变量今天借`Statement`→`LocalDeclStmt`通道，`nlang.y:1197`），但访问修饰符拼写（`public`/`private`/`protected`）在`TopItem`（`nlang.y:757`）没有对应的变量臂，今天根本parse不了，需新增带修饰符的顶层变量臂（先例是承载带修饰符顶层函数的`TopModFunc`臂）；声明路由改在入口合成与声明解析段（`ModuleBuilder.cpp:228`的脚本体判定收窄为真语句、import门只拒语句），lowering落模块静态持有并登记GC根；解析在程序作用域加模块变量臂（与顶层函数臂同层，`StatementResolverDecls.cpp`族）；冲突检查扩模块变量面（`DuplicateFieldChecker`族）。
- D-2落点（概要）：实参显式null策略判定点`NullBindingVerdict`（`ExprResolverBinding.cpp:89`）给类/接口/函数类型形参授接受条目（数组臂与`string`专臂在位不动）；带标记实参在绑定修复段经与赋值/return/初始化器同层的`CastInfo`桥放行。类型层双闸`CanImplicitlyBind`（`ExprResolverInvokeDiag.cpp:249`）只见类型不见标记，计划期一并处置（改为表达式层测试或在其标记臂上旁路）。`CalcTypeDistance`阶梯**不加**null→引用档：null字面量的类型就是`Int32`，类型层档位无法与裸`0`区分——在类型层开档就丢掉了「裸`Int32`仍拒」的落点，故授接受只发生在认得到标记的表达式层。构造调用与方法调用实参位共用同一绑定通道，一并生效。
- D-3落点（概要）：`FieldInitializerChecks.hpp ClassifyConstantInitializer`接折叠性谓词与枚举成员臂；`ClassFieldInitializerInjection`复用克隆注入。struct注入路径同臂扩域。
- NCU：D-1的声明记录是唯一可能触线格式面的改动（复用静态字段记录形状则2.23版本不动，新增kind则§28随批升版，计划期钉）。
- 语言面之外的联动仅一条：web框架批遗留的「框架侧改写形制回改」（roadmap在册悬账）——模块变量落地后框架共享状态可从持有类改回文件级变量，属后续框架批次，不在本spec范围。

## 六、用户可见面判定（手册同步基线五类）

- **语言面**：D-1新增声明形制（§3.1成员列表、§3.2脚本体定义与无入口翻转、§3.5程序作用域成员的无序可见界线、§3.6查找清单、§3.7冲突句、§6.1顶层臂、§3.2的imported单元臂放行）；§8.3的`InitializationException`条枚举「a read of an initializer-bearing static — class, interface or static local」需增补模块变量一员（模块变量走同一初始化协议，§四D-1）；D-2兑现§4.4既有承诺（正文不改）；D-3改写§4.8.3与§4.7.2的初始化器句（复合表达式仍在界外，句面以「单一字面量或单一可折叠成员引用」划界）。
- **诊断文案**：`Static local variables must be declared inside a function.`退役或改写（§四D-1）；`only the null literal converts…`与`cannot be null: string is a value type…`原样保留。
- **退出码**：无变化。
- **标准库面**：无变化。
- **ABI/线格式**：NCU声明面随D-1（版本决策见§五）。
- 手册页（中英成对）：`03-program-structure/index.md`（§3.1/§3.2/§3.5/§3.6/§3.7）、`04-types/class.md`（§4.8.3）、`04-types/struct.md`（§4.7.2）、`06-statements/index.md`（§6.1）、`08-exceptions/index.md`（§8.3的`InitializationException`条枚举）、按需`formats/28-ncu.md`与`reference/common-errors.md`。诊断措辞与源码逐字比对后入册；全称不折行。

## 七、版本与登记

- VERSION升至**0.13.13b**，CHANGELOG立条；roadmap远期条目（2026-11-09登记的三条）改写为清偿形制，设计指针落本文档；手册`docs/user_manual/SYNC_BASELINE`按纪律随手册提交推进。

## 八、测试策略（概要）

- **单元测试**：D-1的声明路由/命名冲突/可见性谓词；D-3的折叠性判定（折叠`static const`三拼写、枚举成员、惰性道/实例/`this`/调用四类负例）；D-2的实参null策略授受与绑定守卫（`NullBindingVerdict`类/接口/函数臂、带标记/无标记两向、`string`专臂与裸`Int32`两负向——档位阶梯不动，见§五落点）。
- **e2e accepts**：模块变量与`main()`并存并跨函数共享读写；脚本形制回归腿（`top_level_workaround.n`预期值不动）；`const`模块变量；类类型模块变量；`private`模块变量的跨单元拒绝与同单元放行；import单元模块变量的限定读写；null实参五族（类/接口/函数/数组/`Object`）**与普通调用、构造调用（`Box(null)`形，今日p2r拒）、方法调用（`obj.take(null)`形，今日p2s拒）三个实参位的交叉**；先声明的函数体内读写后声明的模块变量（同单元无序可见腿，p4已证函数同形）；折叠`static const`与枚举成员入类/struct初始化器（裸/限定/跨模块限定）。
- **e2e rejects**：仅变量声明无语句的文件按§3.2/§3.9的无入口构建形制处理（不再产出可执行入口，构建结局以现臂为准钉腿）；模块变量与顶层函数同名报冲突；惰性道`static const`入初始化器仍报「must be a constant expression」；复合拼写`Knob.BASE + 1`与字面量算术`3 + 4`入初始化器仍报同一诊断（p3q/p3r现状即预期终态）；实例字段引用/`this`/调用三负例在册不动；裸`0`实参传类形参仍报「only the null literal」；`string`形参null实参专诊断。
- **翻转**：`err_static_local_toplevel.n`（顶层`static`＋`main()`）按D-1的`static`无效果裁定翻为接受腿（预期rc按语料体值），语料注释同批修正（其现注释引用的§5.2章号亦陈旧）。
- **门禁**：收尾按T0/T1影响映射跑Debug层（编译器单测族＋受影响e2e族）；触及NCU形状时并跑格式一致性腿；ASan/IDE/全量e2e/手册五腿按收口批纪律一次执行。
