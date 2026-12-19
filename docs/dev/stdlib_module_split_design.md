# 标准库大文件多模块拆分概要设计

状态：待评审。目标版本：v0.13.18（2026-12-02排期时提议为v0.13.17，该号位随2026-12-08第四次双线合并成版被占用，按版本顺延惯例改列）。日期：2026-12-02。

关联材料：
- `docs/dev/http_pkg_split_design.md`：v0.13.14d「点分多模块包」能力落地的概要设计，本spec沿用其约束（模块＝文件、环硬拒、无re-export、谁移出谁改import）并只在其解锁的空间里裁决。
- `docs/roadmap.md`「标准库大文件改多模块包」远期条目（四笔代价与regex.n留档矩阵）与「顶层`protected`放宽到同包」条目（两条待裁决要点、验收债两条e2e臂）。
- `temp/t9_class_shapes.md`：四个超500行类的成员级实测（本轮拆分的阻塞点与达标路径的唯一实测依据）。
- `temp/t10_layout.py`：四条件布局检查器本体（D-5要提升入`tools/`的那份），`temp/t10_layout.txt`／`temp/t10_layouts.json`是它的逐包实测输出，`temp/t10_json_breaks_check.txt`是「断离声明的必要性」的正反对照，`temp/t10_regex_error_into_ir.txt`是把`RegexException`与`quoteMeta`并入`regex/nodes.n`的等价变体实测（第四节regex条引它）。
- `temp/t11_part_cost_survey.md`：部件（part）机制的实现成本勘察。
- `temp/t12_probe/`／`temp/t12_import_forms.py`：跨模块拼写准入的十枚只编译探针，与按导入写法统计的语料普查。
- `temp/t13_form_uses.py`／`temp/t14_diag_prefixes.py`：`web.form`面的语料用法清单，与逐包「旧限定拼写」和「诊断文案里的限定前缀」两种改写面的普查。
- `temp/t15_import_census.py`：按区分区（stdlib内／tests内）的导入写法普查，2.6节全部数字出自它，逐条定义写在文件头。
- `temp/t17_stdlib_importer_union.py`：跨包importer的去重数（2.6节那条「去掉同时依赖两个被拆包的文件之后是6枚文件」与tests列去重后的154枚）。
- `temp/t23_manual_spelling_changes.py`／`temp/t24_net_import_lines.py`：手册改写面行数（2.9节与第五节的en 71行／zh 60行）与`import net;`写法分布的普查，判定式写在文件头。
- `temp/t25_spec_verify_report.md`：本轮概要设计的第三方独立核查报告，逐条给「符合／不符／查无证据」与出处；文中「评审第1轮M/L/I」标记指向该报告的条目号，四条Medium与三条Low已在本文落实。
- `temp/t26_spec_rereview_report.md`：第2轮独立复核报告（只验收第1轮整改是否落实、专找整改新引出的矛盾），文中「评审第2轮M/L/I」标记指向该报告的条目号；同一轮的自查发现另记`temp/t26_my_findings.md`，标记为「自查F-x」。
- `temp/t27_spec_rereview3_report.md`：第3轮独立复核报告（只验收第2轮整改、专找整改新引出的矛盾，零中高级新问题），文中「评审第3轮Low/Info」标记指向该报告的条目号；同一轮的自查发现另记`temp/t27_my_findings.md`，标记为「自查F-2／F-3」。
- `temp/t27_census_today.txt`／`temp/t27_t17_today.txt`：本轮再次复跑`temp/t15_import_census.py`与`temp/t17_stdlib_importer_union.py`的当日输出，2.6节那句浮动说明与9枚次／184／6／154四个数的复核件。

## 一、目标与范围

用户已定的裁定，本spec逐条落实：
1. 「stdlib/http.n 2073」这类超过500行的文件都要拆分，增加可读性与可维护性；web库也要拆。
2. 不需要「包根保持唯一入口」：合理性优先，参考主流语言实现。
3. 包根的行数下限不是公开类自身的行数，可以更低（拆成接口与实现时，下限是接口函数加注释的行数）。
4. 拆完后要对http与web做模块划分优化，消除循环引用。

范围：全仓`stdlib/`下超过500行的七个文件（门禁口径，`splitlines()`计数）——`http.n` 2073、`regex.n` 2024、`web.n` 1529、`web/form.n` 1161、`net.n` 803、`json.n` 726、`tensor.n` 530。近界的`url.n` 491与`web/static.n` 489本轮不动，防回长由守卫承担（D-4）。

非目标：不改任何运行语义与算法；不改公共API形态（不引入接口/抽象类，那是v0.13.14d D-5候选另案）；语言面只新增「同包可见性」一档（D-2），其余全部是源码重组；不触碰`tensor-simd`分支的张量后端线。

## 二、关键事实（实测勘察）

### 2.1 超标文件普查

| 文件 | 行数（门禁口径） | 顶层名数 | 其中公开 | 拆后最大单文件（见第四节） |
|---|---|---|---|---|
| `stdlib/http.n` | 2073 | 10 | 10 | ≈471（`http/conn.n`，含HC-1变体＋HC-2） |
| `stdlib/regex.n` | 2024 | 10 | 10 | ≈490（`regex/parser.n`） |
| `stdlib/web.n` | 1529 | 12 | 12 | ≈460（`web/router.n`） |
| `stdlib/web/form.n` | 1161 | 5 | 5 | ≈273（`web/form/body.n`，含F-A＋F-B） |
| `stdlib/net.n` | 803 | 60 | 60 | 437（`net/tcp.n`） |
| `stdlib/json.n` | 726 | 12 | 12 | 374（`json.n`根） |
| `stdlib/tensor.n` | 530 | 57 | 57 | 312（`tensor.n`根） |

stdlib现在没有任何`private`顶层声明：跨模块共用的名字今天全是`public`，这是「公开面稀释」这条代价的真实起点，也是D-2的独立理由来源。

### 2.2 拆分合法性的四条条件

一个划分只有同时满足以下四条才成立，已由`temp/t10_layout.py`逐包实测：
1. **模块图无环**：导入环是编译错误（诊断文本形如`import cycle detected: pa.m -> pb.m -> pa.m`，见`tests/test_compiler/test_module_import.cpp:5161`）。
2. **每个模块文件≤500行**。
3. **移出包根的每个公开名都落到新的限定拼写**：这就是用户可见的迁移清单（roadmap四笔代价的第一笔）。
4. **移出名不被包根同名件遮蔽**：v0.13.14d登记时这是编译器硬障碍（D-10缺陷：包根占同名叶子时点分拼写绑不上，`qualifiedSubModuleTypeShadowedByRootNamesakeStaysUnreachableToday`钉位）。2026-12-08双线合并（v0.13.17）并入master线0.13.14的v2.26导入碰撞策略——同名类型桩按属主共存于根作用域，点分拼写经属主过滤直达子模块——硬障碍随之消除（钉位改写为`qualifiedSubModuleTypeBindsPastRootNamesake`，含运行期身份臂），roadmap四笔代价里的第四笔随之清偿。本条就此保留为**布局可读性约束**而非编译器约束：同名叶子逼消费者记住哪枚属主胜出，布局避开它零成本；本轮七个包的布局实测**零同名冲突**（含与既有兄弟文件`web/form.n`、`web/static.n`、`http/client.n`的对拍）。

### 2.3 包根的内容下限规则

包根最小内容F＝「从保留集K可达」∩「能回写到K」的单元集合，即保留集的强连通分量加上穿过它绕回来的路径。理由：若u∈F点名v∉F，则v可达但无法回到K，于是v所在模块永远不导入包根——它是合法叶子。

由此，「包根必须装下其引用闭包」是**上界**（包根在完全不导入任何子模块的极端假设下需要多少行），不是下限；下限只是可行性预检（它被条件2蕴含）。判定规则因此是`(无环)∧(各模块≤500)∧(无同名遮蔽)`，包根下限作为诊断量打印。

实测反差最能说明这条规则的收益：regex的干净布局（`Regex`＋`Match`留根，引擎全部出根）包根下限299行、根实际317行，而按朴素闭包算出的上界是1981行——若把闭包当下限，这个本来合法的布局会被误判为拆不动。

### 2.4 逐包四条件判定（`temp/t10_layout.txt`）

| 包 | 结论 | 唯一阻塞点 | 包根下限 | 移出的公开名 | 可降为同包可见的名 |
|---|---|---|---|---|---|
| json | 今日即可拆 | 无 | 347 | 2（`JsonParser`、`parse`） | 0 |
| net | 今日即可拆 | 无 | 138 | 3（`TcpListener`、`TcpStream`、`UdpSocket`） | 36（`_tcp*`/`_udp*`原生声明） |
| tensor | 今日即可拆 | 无 | 139 | 50（全是用户API：`add`…`matmul`） | 0 |
| web | 差一个大类 | `web/router.n` 567（`Router`） | 385 | 7（`App`、`Router`、会话族5枚） | 1（`hexEncode`） |
| web/form | 差一个大类 | `web/form/body.n` 598（`Form`） | 351 | 2（`Form`、`MultipartBody`） | 新叶名见D-2 |
| regex | 差一个大类 | `regex/parser.n` 920（`REParser`） | 299 | 2（`RegexException`、`quoteMeta`） | 6（`RE*`引擎类型）＋新叶名 |
| http | 差一个大类 | `http/conn.n` 874（`HttpConn`＋`HttpBodyReader`） | 242 | 5（`HttpParser`、`HttpConn`、`HttpBodyReader`、`HttpServer`、`HttpPool`） | 新叶名见D-2 |

「唯一阻塞点」列给的是成员级外提**之前**该模块的实测行数（达标路径见2.5节，外提后的各模块行数见第四节）；「包根下限」列是保留集闭包的实测行数（2.3节口径），「1167／2050」这类断边前的数只在实测日志里出现，不进本表。

三个关键读数：
- 七个文件没有一个需要「把整包塞回一个文件」：四个卡住的包各自只卡在一个大类上，且包根下限全部远低于500行。
- 把`RegexException`留在包根会触发五模块环并把下限推到1945行（实测`regex_exception_in_root`变体）：异常类型的归属必须一起裁决，不能只搬引擎。
- 「不断离任何边」时json、web、http三包成环，net、regex、web/form、tensor四包无环（实测`json_no_breaks`报`json.parse -> json`且包根下限692行越帽、`web_no_breaks`报`web.router -> web.app -> web`、`http_no_breaks`报`http.server -> http.wire -> http.pool -> http.conn -> http`）。需要断离的边数是json 1条、web 2条、http 5条，其余四包0条：**断离不是优化，是拆分的必要条件**，这正是用户「消除循环引用」裁定的技术形态。断离的边都是「留在原处的名字点名搬出者」这一向（第四节逐条列），环的另一半来自搬出模块回指包根。

### 2.5 阻塞大类的成员级实测（`temp/t9_class_shapes.md`）

| 类 | 区域行数 | 达标路径 | 拆后本类行数 | 公共API |
|---|---|---|---|---|
| `HttpConn` | 689 | HC-1搬出成帧/环形缓冲/关闭（193，变体含`writeAll`＋`writeHeadAndBody`共232）＋HC-2把`readResponse`并入既有`http/client.n` | ≈469–498（HC-1单独），≈445–471（叠加HC-2） | 不变 |
| `REParser` | 914 | 纯数据外提极限只到626行，必须三叶：`regex/nodes.n`≈355、`regex/charset.n`≈320–340、`regex/parser.n`≈490（`REBuilder`/`RENode`/`REProg`/`decodeUtf8`/常量块同迁，枚级构成见第四节regex） | ≈490 | 不变（限定名重路由） |
| `Router` | 558 | R-A：模式工具落`web/pattern.n`叶子（106＋头≈116），以原始参数API落叶子 | ≈447（余量53） | 完全不变 |
| `Form` | 596 | F-A`web/media_type.n`≈147（顺删死码`mediaTypeOf`）与F-B`web/multipart_scan.n`≈192可叠加 | ≈263（三文件263/192/147） | 完全不变 |

两条事实约束了拆分的物理形态：NLang没有分部类或扩展成员，同文件拆类不减行数，零件必须落到别的文件；`HttpConn`的172行服务端会话簇搬不进`http/server.n`（t9实测判定），只能留在`http/conn.n`或下沉叶子。

### 2.6 公开面实测：谁真的会看见改名

- 引用各包（含其子模块）的`.n`语料数，按区分开（`temp/t15_import_census.py`普查2496个`.n`＝stdlib的20枚＋入库的tests语料2476枚（`git ls-files -- 'tests/*.n'`），两数相加恰等于扫描数，说明普查当时`tests/temp/`层为空、并不含测试期生成件；该层本身随手头跑过哪些测试浮动，脚本对`stdlib`与`tests`两片目录按`rglob`递归扫且不排除该层（评审当日复跑时该层76枚、扫描数变2572；本轮再次复跑时该层已增至两百余枚、扫描数2734，而那些生成件只import`lib`/`io`这类临时模块、没有一枚写这七包的import，故扫描总数随手头批次浮动的同时各包分列数不变），所以实施计划复跑普查时要按当时现值重跑核对，本轮复跑的分列数与本节各列一致（评审第2轮L-3、第3轮Info-1），各包自己那枚超标源文件不计入本行（`stdlib/http.n`不算`http`的importer），包内兄弟模块算（`stdlib/http/client.n`算）；每行是「stdlib内＋tests内」）：json 1＋11、net 1＋55、regex 0＋17、web 2＋17、web/form 0＋0、http 5＋34、tensor 0＋50。web/form是唯一一枚没有直接导入者的包：没有一条语料写`import web.form…`，点名它名字的6枚语料全靠`import web.*;`到达，宽口径提及数才是下表那一列的0＋6（自查F-2，第四节web/form条与验收4同此）。stdlib那一列是本波必须同批改的内部引用者，只盯tests会漏；这一列分列相加是9枚次，去掉同时依赖两个被拆包的文件（`stdlib/web.n`用`http`与`json`，`stdlib/web/form.n`与`stdlib/web/static.n`用`web`与`http`）之后是6枚文件——`stdlib/http.n`、`stdlib/http/client.n`、`stdlib/web.n`、`stdlib/web/form.n`、`stdlib/web/sse.n`、`stdlib/web/static.n`。去重数由`temp/t17_stdlib_importer_union.py`实测（按import语句的包名前缀判依赖，子模块导入折进父包，同包兄弟模块互导也计入），逐包结果与本节各分区import总数相等；tests列同样按文件去重后是154枚（分列相加184）。
- 这些语料用的导入写法（同一脚本，同一口径。三种写法不互斥：一个文件可以同时有精确包根导入与精确子模块导入，所以末列importer合计按文件去重，不等于前三列相加）：

| 包 | 精确包根`import pkg;` | 递归通配`import pkg.*;` | 精确子模块`import pkg.sub;` | 只提包名（宽口径） | importer合计 |
|---|---|---|---|---|---|
| json | 1＋11 | 0 | 0 | 1＋1 | 12 |
| net | 1＋55 | 0 | 0 | 3＋1 | 56 |
| regex | 0＋17 | 0 | 0 | 0＋9 | 17 |
| web | 2＋8 | 0＋8 | 0＋1 | 1＋0 | 19 |
| web/form | 0 | 0 | 0 | 0＋6 | 0 |
| http | 5＋33 | 0＋1 | 0＋19 | 3＋4 | 39 |
| tensor | 0＋50 | 0 | 0 | 0＋2 | 50 |

  http那19枚精确子模块导入者全部同时也有精确包根导入，因此「只用精确包根」的是19枚（5枚stdlib＋14枚tests）。「只提包名（宽口径）」列与前四列同出自`temp/t15_import_census.py`、同按文件去重，判据最宽：文件文本里出现包名子串即计入，连字符串里的`http://`也算，所以它只用来回答「哪些语料其实没碰这个包」，不进迁移面。
- 另有两种口径，与importer数不可互推：旧限定拼写`pkg.名`的**出现处**普查（`temp/t14_diag_prefixes.py`，stdlib与tests两处，字符串态另计）在tests内为json 8文件56处、net 6／7、regex 1／8、web 25／307、web/form 6／45、http 3／3、tensor 88／173，stdlib内另有http 1文件3处、tensor 1文件1处。一个importer可以有多处出现，一处出现也不必来自本包的importer（经别的包通配到达的语料同样写限定名）。落在字符串字面量里的出现属诊断面，见2.9节。

- `web/form`没有任何一条`import web.form;`：6枚语料全靠`import web.*;`加限定名`web.form.*`使用form面（`temp/t13_form_uses.py`逐文件列出导入行与拼写），其中5枚还把`"web.form.Form.parse: …"`整句钉进断言（2.9节）。
- tests里直接写`_tcp*`/`_udp*`原生名的语料：2个；写`RE(Parser|Sim|Compile|Builder|Prog|Node)`的语料：0个；用户手册提到这两族：0处。
- tensor语料以限定形调用内核（实测`tests/e2e/array_abi_v10.n`写`tensor.strideViewI(a, 3, 2, 1)`），50枚移出名全部是用户API；手册19-tensor页教的是同一种写法，其第9行明写「每个函数都以全限定名调用（`tensor.add(a, b)`）」。

结论：net与regex的内部名改名在包外几乎无冲击（只有2枚语料直接写`_tcp*`原生名，regex的8处集中在1个文件里）；web虽然importer只有19枚，旧限定形的出现处却是tests内最多（25文件307处），机械改写量最大；tensor的50枚改名则是全网冲击（50枚语料加手册页）。导入写法决定改写的**形状**而不只是数量（2.7节），所以每包的迁移清单必须按写法与分区分别列出。公开面稀释的量级必须由D-2收口。

### 2.7 已落地的跨模块拼写模型（手册规则＋十枚探针复核）

一条导入写法放行哪些拼写，决定「名字搬出包根」在调用点要不要改写。这套规则手册已规范性写明（§3.8「import声明」的可见性表与说明，以及§3.9.3「限定名」小节），门的实现在`ModuleRegistry.cpp:257-272`的`IsModuleImported`（同时看精确集与通配集）与`ModuleRegistryGate.cpp:32-72`的`ApplyWildcardImport`（按递归前缀登记子模块）。三档准入由`temp/t12_probe/`的十枚只编译探针在当前树上逐条实测复核，结论与手册一致：

| 导入写法 | 子模块类名的非限定形 | 子模块自由函数名的非限定形 | 子模块限定名 |
|---|---|---|---|
| `import pkg;`（精确包根） | 否 | 否 | 否 |
| `import pkg.*;`（递归通配） | 是 | 否 | 是 |
| `import pkg.sub;`（精确子模块） | 是 | 是 | 是 |

- 精确包根只打开根模块自身，根之下的模块一个都不进导入面：`import http;`之后无论非限定用`HttpClient`还是写`http.client.HttpClient`都判红（探针p7、p8）。
- 递归通配把整棵子树装进导入面，但只填类型不填函数：`import web.*;`之后`web.form`的类`FormOptions`可非限定使用（p1、p4判绿），而`http.client`的自由函数`defaultClient()`判红并报「Function 'defaultClient' is not visible here. It lives in module 'http.client'. Add an explicit import ('import http.client;') or qualify the call ('http.client.defaultClient').」（p11）。§3.9.3写明了这条不对称（「`lib`的自由函数只有`lib.f()`这一种拼写可用，裸名要等一条显式导入。类型名不受这条限制——模块一经装载，其类型即可按非限定名访问」）；而§3.8写作「通配导入不贡献任何非限定名——仅放行限定调用」，未提类型例外，两页措辞不一致，本次一并对齐（中英成对，见第五节）。
- 精确子模块导入两种拼写都给（p3、p9判绿）。
- 未经导入时限定名同样判红：「Module 'web.form' is not imported. Add 'import web.form;' at the top of this file before using type 'FormOptions'.」（p2）。

对拆分的含义要把「留在包根的名字」和「搬出包根的名字」分开算，两者的用户可见代价不同量级：
- **留在包根的名字不受重组影响**：精确包根导入继续贡献根模块自身名字的非限定形与限定形（探针p6精确包根＋根模块名判绿、p5通配＋根模块名判绿），这些语料一个字都不用改。
- **搬出包根的类**：通配语料里仍可非限定使用，只失去旧的限定拼写（`web.App`→`web.app.App`）；精确包根语料里非限定形与限定形**一并失去**（探针p7、p8判红，报错分别是「Cannot resolve the field: HttpClient」与「Module 'http.client' is not imported.」），必须补一条子模块精确导入才两种拼写都回来（p9判绿）。
- **搬出包根的自由函数**：通配语料里连非限定拼写也失去（p11判红），精确包根语料同样两种皆失。

精确包根写法在2.6节里占绝大多数（json 12／12、net 56／56、regex 17／17、tensor 50／50），所以「补一条子模块精确导入＋改限定拼写」是本波迁移清单的主形态，不是可选优化；把「通配语料保住非限定形」当普遍结论会同时低估精确语料的改写量、又把根模块名误算进改动面。D-2的池语义裁决以这套现成规则为基准，不另造第二套解析规则。

### 2.8 宿主侧事实

- **原生绑定按`(ns, name)`两元组注册**（例：`regBlocking(registry, "net", "_tcpRead", …)`，`src/native/net/net_native.cpp:322`、`src/native/tensor/tensor_native.cpp:202-204`，`include/nlang/vm/NativeHost.h:356-361`）。原生声明随文件搬迁时，宿主侧ns字符串要同步——这是roadmap四笔代价之外的**第五笔**，属宿主改动，不改npkg行格式。
- 跨模块**准入判定**只有一个咽喉点：`ModuleRegistry::ForeignNamespaceAccessDenied`（`src/compiler/builder/ModuleRegistry.cpp:444-461`），由`AccessAdmitted`（`src/compiler/builder/ExprResolver.h:47-54`）与`FindAdmittedModuleType`（同文件:61-74）两处调用点调用，再与`SnField::AllowAccess`按声明档位和访问者类属关系给出的结果合成放行（源码注释把后者称作geometric规则）；其注释已把「同包兄弟模块在此比较包路径」记为递延的一半（即roadmap的D5.2）。门管的对象是`SnField`成员（类、枚举、函数），stdlib今天没有模块级自由变量（顶层`const`全是`const class`，实测`stdlib/**/*.n`），因此不涉及另一套变量解析路径。
- 同一条「命名空间级成员只有`FA_Public`可达」的规则还写在**not-found提示的候选过滤**里，而且两条臂各写一遍：制品臂`ProbeMemberTableSubtree`（`src/compiler/BuildEnvironment.cpp:305-330`）读打包好的包，它经`ImageDeclaresMember`（同文件:199-246）逐张成员表调`OwnRangePubliclyDeclares`（同文件:169-183，判行上的访问字节是否`FA_Public`）；源码臂`ProbeLibrarySubtree`（同文件:256-293，:282按符号索引的`DeclAccess::Public`过滤）读散装源码目录，而符号索引忠实记录声明写出的访问从句（`src/langservice/SymbolIndex.cpp:82-97`，未写从句按`Public`），因此两臂今天都只认`public`。两臂由`SubModulesDeclaringMember`（同文件:338，:348调源码臂、:351调制品臂）合并，编译器里唯一的调用者是`MaybeLogSubmoduleHint`（`src/compiler/builder/ExprResolverStdLib.cpp:299-333`）。这条过滤决定限定名拼写解析失败时要不要列出「加一条import」的候选模块，注释明写「never advises a spelling the consumer could not use even after adding the import」与「没有同包`protected`规则可以放宽（一个包对导入者就是外来的）」。这条过滤还有一个消费者身份的盲点：合并两臂的`SubModulesDeclaringMember`只接`(包路径, 成员名)`两个参数（同文件:338-356），拿不到访问者是谁，因此它无从区分「同包消费者」与「包外消费者」；D-2要的「同包广告、包外沉默」必须先把消费者模块路径传进来（扩参，或在`MaybeLogSubmoduleHint`调用点按同包前缀过滤）。两臂今天也不对称：源码臂只查函数（同文件:253-255的注释写明），制品臂经成员表同时覆盖类与函数（`ImageDeclaresMember`，同文件:199-246），于是同一个拼写在打包好的包里有候选、在散装源码里没有。D-2改门之后这三处判定（门＋两条候选臂）与下条的裸名判定必须同批改，否则可达性已经变了而候选名单或裸名池仍按旧规则走。

候选名单的发射点只有两个，且都以**包限定形**为触发拼写：函数面`ExprResolverPackageAdmission.cpp:263`（只在限定调用的名字整体找不到时才发），类型面`LogModuleTypeNotFound`（`ExprResolverQualified.cpp:203-213`，:212转`MaybeLogSubmoduleHint`），后者由三条路共用——限定类型表达式（`ExprResolverTypes.cpp:114`）、限定值访问（`ExprResolverQualified.cpp:229`）与`new pkg.T(...)`（`ExprResolverNew.cpp:435`）。裸名不经这条候选过滤，走的是另外两条提示：`ExprResolverTypes.cpp:200`的`MaybeLogPackageHint`（`ExprResolverStdLib.cpp:227-242`）只报包名、不列子模块；它失败后同文件:204与函数调用面`ExprResolverInvokeMatch.cpp:176`改走`MaybeLogVisibilityHint`（`ExprResolverMemberFields.cpp:436-482`），那条按名字在别的模块里的函数声明给出「它住在模块X，补一条`import X;`或改限定形」的建议，只覆盖函数、不覆盖类名，也不经两臂过滤。`MaybeLogSubmoduleHint`还要求包路径非空（`ExprResolverStdLib.cpp:304`）。今天非`public`的候选被两条臂一起滤掉，`tests/test_compiler/test_module_import.cpp:1944`的`qualifiedPrivateTypeMissWithSubmoduleImportedStaysSilent`钉住「连`write 'pv.inner.Secret';`这种短形也不广告」；D-2落地后这条要拆成两臂：同包消费者重新得到广告，包外消费者保持沉默。线格式早已分开存放包名与模块名。
- **裸名准入另有咽喉点，且今天不测访问档位**：`IsBareVisible`（`src/compiler/builder/ExprResolverMemberFields.cpp:341-359`）是裸名池的归属侧判定，四条放行分支——无主符号、同模块、被精确导入、同目录共享裸名池——没有一条看访问修饰符；跨模块准入就是精确导入闸，通配不灌裸名池，2.7节那条「通配不放行子模块自由函数裸名」的不对称正是实现在这里。函数与模块变量共用这条规则（同文件:361-364的注释把v0.13.13b D-1的模块变量裸名臂归到它）。今天stdlib顶层名一律`public`（下条），所以没有分歧。**2026-12-09计划评审第2轮（N3）勘误本条对D-2落地形态的原文**：原文「D-2落地后这里必须按档位＋是否同包判定」与「判定改在一处、提示自动跟着一致」作废——`IsBareVisible`是**通道谓词**，只回答「这名经既有机制是否已裸名可达」（无主／同模块／精确导入／同目录池四条通道），档位由门①独担，而解析点都先进门再走通道（解析路径先判`AccessAdmitted`后询通道，`ExprResolverInvokeMatch.cpp:71-73`；`FindCrossUnitModuleVarField` :387-391同样通道之后还要过`AccessAdmitted`），所以①放宽后，D-2裁决2承诺的两种形态——同包兄弟模块的`protected`名「经精确导入后」与「经同目录裸名池」裸名可用——不改②一字自动判绿。在四条通道之后追加「同包protected放行」分支等于造出第四条无导入、无目录的通道，违背裁决2「不新增第二套名字解析模式」，并致档位倒挂（无通道时`protected`裸可达而`public`反而不可达）、函数与模块变量两面分裂（模块变量臂没有该分支）、Task 8的`import web.session;`要求失去守卫。裸名面真正的改动在`MaybeLogVisibilityHint`的候选过滤（同文件:455-460，今天只以`IsBareVisible`过滤候选）：包外的`protected`属主**即便通道已放行也应进入具名说明集合**（包外消费者加了属主的精确导入再裸点`protected`名，今天落进无说明的静默not-found），且它那一句「Add an explicit import」对包外消费者点`protected`名时建议的是一个加了也无效的动作，与该提示「从不广告消费者加了导入也用不上的拼写」的承诺（`src/compiler/BuildEnvironment.cpp:185-188`）相抵，故文案按访问者身份与档位分叉，分叉条件是候选属主为`FA_Protected`且与访问者不同包（属诊断文案面，见第五节）。
- 未写访问从句的命名空间级成员由解析器提升为`FA_Public`（`SnField::OnAddedToParent`，转引`src/compiler/BuildEnvironment.cpp:161-166`的注释），这正是2.1节「跨模块共用名今天全是`public`」的成因，也是D-2需要非公开档位的由来。
- 验收债（`docs/roadmap.md:175(b)`登记，两笔分属不同前提）：其一是把今天`xacc_fn_private`那种把限定名与非限定名写进同一表达式、只报得出第一条诊断的e2e腿拆成两条，各自钉住自己那条诊断——这笔与D-2无关，现下就能偿；其二是「protected同包可用」的两条臂（限定名、非限定名各一形），在包＝模块的现表示下与`private`当场不可区分，只有D-2的档位落地后才成立，故随本裁决清偿。D5.7的伪造产物项按同一登记（`docs/roadmap.md:176`）由单元测试承载（`tests/test_compiler/test_type_access_prefix.cpp`、`tests/test_vm/test_nculoader.cpp`），不另建e2e腿。
- 手册现在四处按「protected与private重合」写明现状（中英成对），并把放宽记为未来工作的句子在zh侧只有一处（§7.1），en侧有其对应句：§4.8.2访问修饰符（`docs/user_manual/zh/specification/04-types/class.md:37-49`）、§7.1声明形式（`07-functions/index.md:11`，明写「把`protected`放宽到同包的其余模块是未来的工作」）、§3.9.3模块同一性与装载（`03-program-structure/packages.md:100`）、以及`03-program-structure/index.md:90`与`:97`的两处交叉引用。
- 部件机制勘察（`temp/t11_part_cost_survey.md`）：编译器已经把多个翻译单元合并成一棵AST并逐节点、逐函数保源归属（`CompiledFunction::sourceFile`自v1.9起序列化），npkg成员表按模块路径键、部件不产额外交付物，重复顶层声明诊断已具备（`DuplicateFieldChecker.hpp:250-303`）；代价集中在发现层「文件路径→模块路径」的五处镜像（`DeriveModulePath`、`FindLibrarySourceMatches`、`SubtreeUnitModulePaths`＋`LibraryUnitModulePath`、`SymbolIndex::PackageUnderRoot`/`LoadLibraryDir`、`CMakeLists.txt:327-351`的unit目录glob）与`ModuleRegistry.cpp:128`的「翻译单元序＝模块下标」契约。语法、词法、stdlib里今天没有任何include/part指令。
- **模块路径深度在语言层没有上界**：`DeriveModulePath`（`src/compiler/builder/ModuleRegistry.cpp:54`）按相对路径逐段点分，库源码解析把点分名直接映射成目录链（`src/compiler/BuildEnvironment.cpp:94-108`的`FindLibrarySourceMatches`），符号索引用递归目录遍历（`src/langservice/SymbolIndex.cpp:297-330`的`LoadLibraryDir`，注释已把「嵌套目录是包段」写明）。三段模块路径今天已在语料里用着（`tests/e2e/proj_name_visibility/main.n:9`的`import my.foo.bar;`）。受限的只是标准库的**打包约定**停在单元目录的一层子目录：写死一层的共有**四处位置，分布在两类文件（CMake与Python）三个文件**里。CMake侧两处：子模块glob只收一层（`file(GLOB stdlib/<unit>/*.n)`，`CMakeLists.txt:330-331`），落点与nproj登记按文件名而非相对路径（`get_filename_component(... NAME)`与`${unit}/${name}`，同段:340-346，深一层的文件会被压回一级目录，登记出的模块名跟着错）；单元清单`NLANG_STDLIB_<域>_UNITS`（:288-302）不含通配，本身要改的是它的注释口径而不是内容。Python侧两处：`tools/gate_freshness.py:156`的`STDLIB_SOURCE_PATTERNS = ("stdlib/*.n", "stdlib/*/*.n")`与`tests/e2e/run_e2e_tests.py:402`同一对pattern的内联副本——两者用`glob.glob`，其`*`**不跨**路径分隔符，深一层的文件于是被静默看不见。反例是`tools/test_families.txt`的族映射（`stdlib/http/*.n`、`stdlib/web/*.n`，见:82-83、:94-95）：它经`tools/test_impact.py`的`fnmatch.fnmatch`匹配，`*`**跨**分隔符，实测`fnmatch.fnmatch('stdlib/http/form/body.n', 'stdlib/http/*.n')`为真，所以嵌套层无需补臂，只有新建包根才需要新族条目。CMake段自己的注释已把这件事登记好：「Depth is one level (the D-28 package shape); going deeper means a recursive glob here plus the same widening in the two freshness mirrors (gate_freshness.py, run_e2e_tests.py) — a collection-tool extension point, not a language limit.」（`CMakeLists.txt:315-321`；引文里的D-28是v0.13.14d登记的包形态裁定号，不是本spec的裁定）。注意这条注释自己登记的也是三处（它的glob加两处镜像），漏掉了它下面那段落点/登记位置，因此不能拿它当核对清单。四处缺一处就是「新鲜度守卫看不见新文件」那个假红假绿家族，所以D-8按这四处一起改。

### 2.9 诊断文案里嵌着模块限定名

stdlib的诊断惯以「声明处模块路径＋成员名」作前缀。按字符串态计数（`temp/t14_diag_prefixes.py`只数落在字符串字面量里的出现），本轮移出名在stdlib自身的前缀共27处，分布在三个文件：`stdlib/web.n` 9处（`"web.Router: routes must be registered before the first request."`、`"web.App.useSessions: no session store configured."`等）、`stdlib/web/form.n` 17处（v0.13.17并入后复测，比原勘察数多一处，含`MultipartBody`族四条前缀；`"web.form.Form.parse: missing boundary parameter."`、`"web.form.MultipartBody.addField: name must not be empty."`等）、`stdlib/http.n` 1处（`"http.HttpServer." + face + ": already started by this instance."`——前缀由串接拼出，机械改写必须认得这种形态）。这27处是stdlib源码侧的形态；native宿主侧另有tensor的前缀面。tensor的诊断由native宿主抛出，前缀串写在`src/native/tensor/`里——实测（仪器`temp/t18_r3_instrument.py`按当日moves清单锚定，按出现处而非按行计数）：`"tensor.<name>:"`直书前缀48行共49处（其中41行42处属本轮移出名、7处属`full`/`arange`/`uniform`等包根留驻名，`tensor_reduce.cpp:71`一行携双前缀），另有不带冒号的who组件前缀11行共13处（9行11处属移出名、2处留驻）——who组件是`Raise`、`ReadIndexArray`、`ReadIntList`、`CollectIntCells`的前缀实参，运行期拼进消息头部（如`TensorKernels.h:232`），同属用户可见文本。第三形态是家族级`"tensor: …"`（不带成员名）25处（`tensor_activation.cpp` 1、`tensor_binary.cpp` 12、`tensor_reduce.cpp` 11、`TensorKernels.h:169`——`BroadcastShapes`的广播失败前缀，经`add`/`eq`等移出名实现路径抛出），**裁定留驻，理由独立**：该文本只含存续的包根、不含成员名，本节判定式（某行以包限定形拼出搬出名、或拼出新模块段）本就把它划在否定类，与json/regex源码侧裸前缀（不含模块路径、不入改写面）同族——留驻不违背上一条N2裁定，N2的改写触发器（文本嵌出根名字的拼写）在这类文本上根本不触发。其前缀指称的是「tensor包」整体：包根存续、用户导入行仍是`import tensor;`，改成`tensor.kernel:`会把标签指向用户从未书写的模块段。json、regex、http、net四包的同风格家族级前缀（实测`stdlib/json.n` 10、`stdlib/regex.n` 3、`stdlib/http.n` 38、`stdlib/net.n` 11行，按行grep）一并随该裁决留驻——五包一条裁决闭合，家族级文本面不入本波任何改写与重钉台账。json与regex源码侧的前缀不用模块路径；`net` native唯一前缀`net._fromBytes:`（`net_native.cpp:177`）与http native零前缀，都携留驻名。tensor的名字搬出包根后，native前缀必须与限定名同批改写，改写面覆盖带成员名拼写的两形态（直书与拼接）——同名函数的新拼写与它抛出的文本才闭合（2026-12-09第2轮评审N2裁定采「同批改写」：本节「搬出一个公开名的用户可见面包括它抛出的文本」覆盖native，web.form的前缀改写是先例；稳定身份豁免无独立理由，不采）。

名字搬出包根，前缀就得跟着改，而e2e语料把这些句子**整句相等**地钉住：web.form面5枚语料23处（v0.13.17并入后复测）、web面4枚语料20处、`stdlib_tensor_reshape_negdim.n` 1处（`e.message != "tensor.reshape: shape dim is negative"`，随native前缀改写重钉为`e.message != "tensor.kernel.reshape: shape dim is negative"`）、`stdlib_http_drain_close.n` 1处（`msg.startsWith("http.HttpServer.start: already started")`）。另有两枚钉的是家族级前缀文本，随2.9节留驻裁决一字不动、登记为现状钉住（改前即绿、改后即绿）：`stdlib_tensor_nd2.n:34`整句断言`e.message != "tensor: shape mismatch (2x2 vs 3x1)"`（该语料在普查41枚内，其`tensor.add`调用面照改`tensor.kernel.add`、断言文本不动）、`stdlib_tensor_length_mismatch_throws.run.stderr:1`（`.run.stderr`旁证文件按子串语义断言运行期stderr，`run_e2e_tests.py:67-69`、:951-972）。手册也成对引用这些原文与示例拼写。受影响行数按这条判定式实测：某行以包限定形拼出一个本波搬出包根的名字，或拼出一个本次新增的模块段；`temp/t23_manual_spelling_changes.py`扫全套手册页（中英各自），留在原处的名字的限定形不计（`web.Route`、`web.static.StaticFiles`、`tensor.arange`等），已经存在的模块段限定形也不计（`http.client`、`web.sse`）。结果（en／zh）：27-web 39／35（`web.App`族16／13、`web.form.Form`族17／17、该页顺带点到的`http.HttpServer`族6／5）、26-json 3／3、23-http 2／1、25-regex 1／1、19-tensor 23／19、`05-expressions/operators.md` 3／1，合计en 71行／zh 60行。写明判定式是必要的：同一页换谓词能测出16、39、63这类各自自洽却互不相同的数。

net走的是另一个方向：三个公开类名在全套手册里0处以限定形出现，21-network各页的示例一律「`import net;`＋非限定名」（`import net;`这种导入行en 4处、zh 4处，另有en 2处、zh 2处说明句也提到该写法，实测`temp/t24_net_import_lines.py`），用到这三个名的en 27行／zh 24行示例要靠补一条`import net.tcp;`或`import net.udp;`才继续成立。这三枚类型搬出包根后，精确包根导入不再贡献它们的非限定形（2.7节），所以net的手术在导入行而不在限定形。

因此「搬出一个公开名」的用户可见面不止调用点拼写，还包括它抛出的文本。诊断文案属手册同步五类里的「诊断文案」一类，前缀改写与语料重钉必须同批完成（第五节、验收9）。

## 三、架构裁定

### D-1 拆分形态用真子模块，不引入部件（part）文件

部件＝「多个文件编成一个编译单元」。本轮不引入，理由按合理性而非成本：
1. **公开面方向相反**。部件只把文件合并、不改变可见性档位，于是今天「跨模块共用名只能`public`」的稀释被固化：本轮需要的叶子（`web/pattern.n`、`web/media_type.n`、`web/multipart_scan.n`、`http/conn_buffer.n`、`regex/nodes.n`、`regex/charset.n`）在部件形态下都必须公开，反而**新增**公开名；子模块＋同包可见性把这些压回包内，公开面净减少。
2. **环的可见性**。部件让环在编译单元内部隐形存续，与用户「消除循环引用」的裁定相抵；子模块强制引用方向显式化，实测断离的五条http边与两条web边就是环的真实位置。
3. **不减单类行数**。本轮四个阻塞点全是单个类超标（2.5节），部件既不能让一个类跨文件分部（NLang无分部类），也不改变「零件必须落到别的文件」这一物理约束；达标路径只有成员级外提一条，而外提的落点在部件形态下仍是另一个部件。
4. 主流语言的对应做法是把命名空间与声明可见性解耦（Java包级私有、Go小写导出、C#`internal`），而不是合并文件（Dart`library`/`part`、C#`partial class`、Fortran子模块）。Dart官方文档自己也把`part`当例外：官方建议「避免使用部件，而是创建小型库」，并说明「`part`关键字不能用于隐藏代码，它继承了与库相同的可见性，它所做的就是将一个文件分割成多个文件」（dart.dev语言文档，转引自https://cloud.tencent.com/developer/ask/sof/106606433，2026-12-02检索）。

成本上部件并非昂贵（2.8节勘察：代价集中在发现层「文件路径→模块路径」的五处镜像与「翻译单元序＝模块下标」契约，语法、词法、线格式与交付格式几乎不用改），因此这条裁定成立在设计合理性而非工程量；若将来出现「单个类大到必须跨文件」的真实需求，部件可另案复议，届时按勘察结论落地。

### D-2 顶层`protected`放宽到同包，兑现roadmap的待裁决项

语义：`protected`顶层声明对**同一包**内的兄弟模块可见，对包外仍不可见；`private`仍是本模块独享，`public`不变。本波可搬的顶层声明只有类、枚举与函数（stdlib没有模块级自由变量，2.8节），门的对象始终是`SnField`成员。

改动面有四处而不是一处。同一条「命名空间级成员只有`FA_Public`可达」今天被写在三个地方，各自独立成立（门＋两条候选臂，定位都在2.8节）；第四处是裸名面（2.8节「裸名准入另有咽喉点」那条）：`IsBareVisible`今天根本不测访问档位，2026-12-09计划评审第2轮N3裁定**对它零改动**——它是通道谓词，档位由门①独担（解析点先判`AccessAdmitted`后走通道），本波在裸名面的改动点是`MaybeLogVisibilityHint`的候选过滤与文案分叉，而非该谓词本身（第1轮评审L-3「这里也是改动点」的方向成立，落点在提示咽喉而非谓词）。四处清单：

1. **限定名准入**：`ModuleRegistry::ForeignNamespaceAccessDenied`，跨模块成员访问的唯一咽喉点。
2. **裸名池准入**：`IsBareVisible`（`ExprResolverMemberFields.cpp:341-359`），今天完全不测访问档位，函数与模块变量的裸名都归它。
3. **not-found候选过滤的制品臂**：`ProbeMemberTableSubtree`经`ImageDeclaresMember`／`OwnRangePubliclyDeclares`读打包好的包。
4. **not-found候选过滤的源码臂**：`ProbeLibrarySubtree`读散装源码目录。

四处必须同批改：少改1是放宽不生效，少改2是限定形与裸形给出两种答案，少改3或4是可达性已放宽而候选名单仍按旧规则漏掉某个模块。3与4共用的合并入口`SubModulesDeclaringMember`不带消费者身份（2.8节），要按「同包广告、包外沉默」分叉就得先把它扩参。线格式与npkg行格式不动——访问字节本来就在线上，只是判定规则放宽。

roadmap登记的两个待裁决点，裁决如下：
1. **「同包」＝同一包根：两模块路径按点分段的首段相同**（`net.tcp`与`net.udp`同包、`web.form`与`web.form.body`同包、`web.session`与`web.form.multipart`也同包——分属`web`包的两条分支），不按一次`.nproj`构建边界比较。理由：可见性是编译期由模块路径决定的性质，`.nproj`只是某次构建的装配清单，第三方散装源码布局（文件不在任何`.nproj`里）必须给出同样答案；且现状门本就按导入方单元的模块路径判定，按包根判定是最小的改动面。边界细则：按完整段比较而非字符串前缀——`net`与`network.x`不同包（首段`net`≠`network`）；单段模块自身即包根（模块`web`与`web.app`同包）。实施计划若把这条形式化成「真前缀∨去尾段相等」两条规则，会漏掉`web.session`×`web.form.multipart`这类跨枝形态——那正是第四节web/form条点名的D-2第一个真实用例，形式化必须覆盖它（2026-12-09计划评审F1勘误）。
2. **非限定名池与通配导入语义不变，可见性只管放行**：兄弟模块`import net.tcp;`后按非限定名调用同包`protected`名，与今天公开名的用法一致；同目录兄弟模块之间的裸名池同样放行同包`protected`名且不新增导入要求（那条臂按目录相等判定，档位只是新加的闸门，`ModuleRegistry.h:208-214`），于是`stdlib/web/form.n`根继续裸用`stdlib/web/session.n`的`hexEncode`；包外单元导入到`protected`名得到与今天相同的`ForeignNamespaceAccessDenied`具名诊断，通配导入对包外仍只带出`public`名（通配不放行子模块自由函数的非限定形，是2.7节的既有规则，本裁决不动它）。理由：不新增第二套名字解析模式，包外可见面不扩大，因此不存在「放宽导致包外撞名」的新风险面。

配套：手册四处等价说明中英改写（§4.8.2、§7.1、§3.9.3与`03-program-structure/index.md`的两处交叉引用，见2.8节定位）；补D5.7欠的两笔验收债（`xacc_fn_private`拆成限定名、非限定名两条e2e腿，与D-2无关；`protected`同包两形各一腿，随本档位）；四臂成对钉住（同包可达、包外拒绝且诊断具名、限定名形、非限定名形／通配导入形，逐臂定义见验收5）；再加一臂钉not-found提示的候选过滤：同包消费者写**包限定形**（`pkg.T`、`pkg.fn(...)`或`new pkg.T(...)`）而未导入兄弟模块时，须把那个模块列为候选；包外消费者写同一拼写时不得列为候选。裸名形不在这一臂之内——裸名不经两臂候选过滤，走的是包级提示`MaybeLogPackageHint`与函数面建议`MaybeLogVisibilityHint`这两条（分工与定位见2.8节）；裸名侧的承诺由验收5的裸名臂单独钉。这条承诺是双向的：既有「从不广告消费者加了导入也用不上的拼写」，反过来漏掉候选会让同包用户看到「没有这个名字」而它其实在兄弟模块里。承载位置沿用`docs/roadmap.md:176`对「伪造产物项」的既有处理口径（这类项归单元测试、不另建e2e腿），本臂需要一份多模块包制品，同归单元测试；宿主选`tests/test_compiler/test_module_import.cpp`——该文件已有把两模块包成一个包的语料形态（`buildPrivateMemberPackage`，同文件:403-431），制品臂在其上加一枚`protected`变体，源码臂用库源码目录形态；现有的`qualifiedPrivateTypeMissWithSubmoduleImportedStaysSilent`（同文件:1944）拆成同包广告／包外沉默两臂。

三条配套裁决：
- **两臂候选语义必须对齐**：源码臂今天只查函数（`BuildEnvironment.cpp:253-255`的注释），制品臂同时覆盖类与函数（`ImageDeclaresMember`，同文件:199-246）。本波把源码臂补上类型候选，让同一个拼写在打包好的包与散装源码里得到同一个答案。理由不是「现状不对称所以改」，而是那条候选承诺本来就不该只对打包形态成立：第三方散装源码（含stdlib源码目录）的用户写`pkg.T`时同样需要被告知模块在兄弟文件里。这属D-2档位落地的固有组成部分，不算新增特性，也不改变npkg线格式。
- **声明写法面同批补齐（2026-12-09计划评审I1补入，兑现roadmap v0.13.18条目「本次排期补入，spec评审时须补进D-2交付面」的登记）**：符号索引`SymbolIndex.cpp:203-204`的函数签名正则按整行匹配，紧凑一行体、`{`另起一行与参数表折行的声明进不了候选（实测件`temp/t6_r5/s1/`；stdlib源全是标准多行形，缺口只打到第三方与用户源码包）。扫描器补声明续行拼接，与源码臂类型候选改造同批——读的是同一份索引、跑的是同一族候选测试；只补类型候选而不认非标准写法，新承诺仍只对标准多行形成立。验收：三种非标准写法（折行参数表、`{`另起一行、紧凑一行体）的`protected`声明在散装源码形态进入同包候选并带正确档位，包外仍沉默。
- **裸名建议文案按访问者分叉**：`MaybeLogVisibilityHint`那句「Add an explicit import ('import X;')」在包外消费者点包内`protected`裸名时建议的是一个加了导入也无效的动作（2.8节）。裁决：包外消费者不得得到该建议，改发一条具名说明（形如「Function 'f' lives in module 'M' but is not public there; only modules of package 'P' may use it unqualified.」——两槽分开取：`M`为该函数所在模块路径，`P`为所属包名即模块路径按点分段的首段，`net.tcp`案例须读作package 'net'而非module 'net.tcp'），同包消费者保留现句，因为那条建议确实有效。取具名说明而非沉默：沉默会让用户以为根本没有这个名字，而它确实在兄弟模块里，只是档位不对——与not-found候选臂「不漏掉同包用户」的取向一致。文案改动属手册五类里的「诊断文案」，须与钉文语料同批改（第五节）。

这条裁决的实际收益分两部分，前一部分已实测、后一部分待实施计划点齐：
- **既有顶层内部名43枚**可直接留包内：net移出39名里36名（公开面只剩3枚类名），regex移出8名里6名（只剩`RegexException`与`quoteMeta`），web移出7名里1名（`hexEncode`）。前两组枚数出自`temp/t10_layouts.json`各布局的`protected`清单并经`temp/t10_layout.txt`的「package-protected on move」行核对；`hexEncode`是自由函数，实测只有包内在用（`stdlib/web.n:1136`本模块一处、兄弟模块`stdlib/web/form.n:123`、:1049、:1124三处裸用），包外语料与手册0处，故由本spec判定降级；它还没写进布局文件的`protected`清单，实施计划落地时补上。降级后它的公开面计数也要跟着改：`docs/dev/stdlib_public_surface.md:552`那行与两枚宿主测试的预期值（`tests/test_langservice/test_symbol_index.cpp:77`、:137与`tests/test_compiler/test_library_index.cpp:92`都把「web的公开函数只有`hexEncode`一枚」钉成计数）都按新档位重算。
- **本波新建的六枚叶子模块**（`web/pattern.n`、`web/media_type.n`、`web/multipart_scan.n`、`http/conn_buffer.n`、`regex/nodes.n`、`regex/charset.n`）还要新增一批顶层共用名，按`temp/t9_class_shapes.md`的逐叶清单点定为二十枚量级（`web/pattern.n`8枚段级判定、`web/multipart_scan.n`4枚扫描器、`web/media_type.n`2枚加常量、`http/conn_buffer.n`1枚辅助类，`regex/charset.n`的段级辅助函数若干；`regex/nodes.n`装的是已计入43枚的既有类型）。它们都需要包内可见而不是公开，逐枚准确数在实施计划里点齐，不沿用本节的量级。

不放宽，则这两部分全部成为用户可见改名或新增公开面——这是本条裁决的独立理由，也是公开面净减与净增的分界。

### D-3 包根内容与下限

沿用v0.13.14d的「无文件级私有、无re-export、谁移出谁改import」，加上2.3节的下限规则：包根只保留「保留集及其回边」所需的单元，其余一律出根。本轮不采用「接口/实现分离」进一步压低包根（那是v0.13.14d D-5候选），但按用户裁定，包根下限取「接口函数＋注释」路线在原理上可行，已登记为递延（第八节）。

### D-4 500行守卫扩到stdlib

`tools/source_size_guard/check_source_size.py`今天只扫`src/`、`include/`与`tools/*.py`。扩臂：
- 新增扫描面`stdlib/*.n`与`stdlib/*/*.n`，只施文件长度规则（500行）。函数长度规则不适用于`.n`：现有语料里上百行的成员函数是常态（例：`HttpConn.writeResponse`所在簇），本轮治文件面，函数面另案。
- `allowlist.json`新增可选`"maxLines"`字段，语义为**该文件只准降不准升**的封顶。守卫先于拆分落地：今天超500行的七个文件必须靠一条`maxLines`豁免才能进扫描，豁免值取现值，于是它们既不阻塞本轮，又被钉成「只准降」；每拆完一个包就把该包各文件的封顶下调到新值，「拆完」因此是可门禁验证的事实而不是口号。**未超500行的stdlib文件不需要条目**——500行规则本身已经管住它们，再加`maxLines`只是重复同一数字；`url.n` 491、`web/static.n` 489正属此类，它们的回长空间被锁在500行以内，无需钉值。
- `tests/e2e/*.n`不入扫描（语料长度是测试内容的属性，不是可维护性负债）。
- 封顶语义与豁免理由在`check_source_size_test.py`里先写测试再实现（TDD）。

### D-5 模块分析器工具化

`temp/t10_layout.py`提升为`tools/`常驻工具，与v0.13.14d D-7的`tools/stdlib_module_graph.py`分工明确：图分析器答「哪些区域不可分」，布局检查器答「我提的这个划分能不能拆」（每函数自由区、包根下限、逐模块行数、公开面与同名清单）。提升时修掉勘察期发现的表示缺陷：自由区被合并成一块、区域行重复计数、`enum`无区域归属、**同名重载被折叠**（已修：按名归组，一个顶层名的全部重载必须同模块——在调用点上它们是一个可调用面，因此按名计的规模与移动天然覆盖全部重载）。`--regions`与`--layout`两种模式保留，测试用现有七个包的布局钉形。

### D-6 原生注册键随声明搬迁

`net`与`tensor`的原生声明移入子模块后，宿主侧注册ns字符串改为新模块路径（`"net.tcp"`、`"net.udp"`与`"tensor.kernel"`——`tensor`的50份注册对应`tensor/kernel.n`一枚模块，见第四节）。这是第五笔代价（roadmap四笔之外），登记进roadmap同一条目。约束：宿主注册名与`.n`声明的`(模块路径, 名)`必须同源，防止漂移的钉由net/tensor的e2e族与`kStdlibSymbolPin`符号计数共同承担（第五节）。

**注册键之外的编译器侧同源消费点（2026-12-09计划评审F3补裁）**：全编译器grep实测，除宿主注册外唯一写死stdlib包根字面串的消费点在数组运算符下沉`ExprResolverArrayOps.cpp`两处——导入闸`ImportGateAllows(curModule, "tensor")`（:262）与候选表`ModuleFunctions("tensor", fnName)`（:332，按模块路径精确匹配）。内核出根后两处若不同批改，`import tensor;`过闸但候选空、`import tensor.kernel;`候选在而闸不过，两种拼写全灭，`a + b`数组运算符面（v0.13.7交付、op_*系e2e钉住）整面破坏。裁决：**数组运算符下沉是包级特性，由tensor包的导入驱动**——准入判定改查「tensor包已导入」（`import tensor;`、`import tensor.*;`、`import tensor.<包内任一模块>;`任一即驱动），候选表改查`tensor.kernel`；诊断句「Package 'tensor' is not imported. Add 'import tensor;'」在该规则下建议仍有效、保持不变。用户可见规则（「数组算术需要导入tensor包，任意一种导入形态即可」）写进手册`05-expressions/operators.md`（2.9节判定式该页en 3行／zh 1行一并覆盖）。既有op_*语料两群分记（2026-12-09第2轮评审N1修正，按当日moves清单实测）：10枚是纯裸运算符与包根留驻名引用（`import tensor;`＋裸运算符、不点名移出名、不在普查迁移面内），它们在Task 11必须**零改写仍绿**——这是本裁决的红先行与回归钉；另9枚共22处以限定形点名移出名（`argmax`/`argmin`/`gather`/`max`/`sub`/`sum`/`oneHot`/`eq`等，在普查41文件迁移面内），随各包迁移波次同批改写限定拼写并补`import tensor.kernel;`——包级驱动规则只豁免裸运算符调用面，不豁免点名形。

### D-7 tensor拆分包排在本波最后

tensor.n只有530行却背着50枚纯用户API改名与50份语料（2.6节），单位行数收益的改名代价最高；且`E:/cases/nlang/tensor-simd`工作树正在改同一文件族。因此排在波末，排在0.14.x张量线开工之前完成，或与该线协调合并顺序。

### D-8 模块目录深度按模块路径逐段映射，标准库打包约定改为递归

`web/form`包拆到三段模块（`web.form.body`、`web.form.multipart`）需要`stdlib/web/form/body.n`这一层目录。语言与工具链的解析层对深度本就无关（2.8节：点分名映射目录链、符号索引递归遍历、三段路径语料已在用），只有标准库打包约定停在「单元目录的一层子目录」。裁决：按`CMakeLists.txt:315-321`注释自拟的那条路线走——stdlib打包段的单元glob改为递归（`file(GLOB_RECURSE ... stdlib/<unit>/*.n)`），nproj登记与npkg落点改用「相对stdlib根的路径」而不是`basename`，于是`stdlib/web/form/body.n`登记为`web/form/body.n`、解析成模块`web.form.body`；两处新鲜度镜像的pattern同步加`"stdlib/*/*/*.n"`。四处位置（2.8节清单：CMake的子模块glob与落点/nproj登记，两处新鲜度镜像的pattern）必须同批改，缺任一处就是守卫看不见新文件的假红假绿家族；`tools/test_families.txt`的族映射因走`fnmatch`而不必补臂（同节实测）。改完由验收2端到端证明。

被否的替代方案有两条。一是把深度做进单元清单（加一条带斜杠的`web/form`单元条目）：`stdlib/web/*.n`的glob照样会把`form.n`当web的子模块登记，与`web/form`单元自己登记的`web/form.n`撞成重复条目，于是还得再加一条「既是别的单元的根就不作子模块」的排除规则——为一个包引入一条新规则，不如递归glob这一条改动，且递归形态顺带覆盖未来更深的包。二是把这两枚模块压进web包（`web/form_body.n`之类一级文件）：代价是用户可见拼写变成`web.form_body.Form`（比`web.form.body.Form`难读），且其同包可见名会扩散到整个web包而非只在`web.form`内。深度本身不是理由，命名与可见范围才是。

### 交付阶段与顺位

阶段一（无语言面风险，先行）：守卫扩臂与封顶钉死（D-4）、分析器工具化（D-5）。阶段二（语言面）：同包可见性档位与四臂e2e、手册四处同步（D-2）。阶段三：逐包拆分，同一包的成员级外提先于模块搬迁，每包一个收尾批次，不跨包混拆。顺位：json（无需外提、2枚改名×12枚importer）→ net（无需外提、3枚公开改名＋36枚靠档位收口）→ web（断2条边、`Router`外提一叶`web/pattern.n`）→ web/form（不断边、`Form`成员级外提两叶）→ regex（不断边、`REParser`外提两叶`regex/nodes.n`＋`regex/charset.n`，连语法核`regex/parser.n`共三枚新子模块——只算`REParser`相关，按包级口径第四节给regex新增六枚，2.5节）→ http（断5条边、`HttpConn`外提一叶`http/conn_buffer.n`，另把`readResponse`并入既有`http/client.n`）→ tensor（50枚改名）。这里的叶子数一律只数成员级外提出来的同包可见叶子，类体留驻与整类搬迁的模块不计（`web/router.n`、`regex/parser.n`是拆类后的类体留驻，`http/wire.n`是整类搬走）。json到regex五包按「需不需要成员级外提→成员级外提叶子数→公开改名枚数×受影响语料数」递增，叶子数相等时由后一档破平（json 2枚×12枚对net 3枚×56枚；web/form 2枚×6枚对regex 2枚×17枚。第三档取importer数时json/net/regex就是2.6节那三个数，web/form没有直接importer、改按点名其名字的6枚语料计，两种取法都不改它排在regex之前（自查F-2））；其余先后各有一条独立理由，不存在覆盖全部七包的单条排序键（自查F-1）：`web`先于`web/form`虽与主键同向，真正的驱动量却是`hexEncode`的落点——先拆web时该函数进`stdlib/web/session.n`，`stdlib/web/form.n`三处裸用与新落点同在`stdlib/web/`一层、裸名池照常覆盖，web那批对form零改动；先拆form则随`MultipartBody`走的两个调用点要先补一条`import web;`改限定名，等web那批再搬时同两处二次改写（第四节web条、web/form条）。`http`排在`regex`之后逆主键（成员级外提一叶对两叶），靠两条实测事实定：断5条边为本波最多，且172行`HttpConn`服务端会话簇搬不进`http/server.n`（2.5节实测），是七包里唯一必须给留根内容重新划界的一包（第四节http条）。`tensor`按D-7压轴（单位行数收益的改名代价最高，且`tensor-simd`工作树正在改同一文件族），排在0.14.x张量线开工之前。断边数只在那一处作为独立理由出场，其余先后不由它定（json断1条边却排在一条不断的net之前：两包前两级键全部打平，是第三档2枚×12＜3枚×56定的序，断边数根本不在这组键里（评审第3轮Low-2））。

## 四、逐包目标形态

口径说明：2.1节与下文的整文件行数、包根行数取门禁口径（`splitlines()`，比布局检查器的`split("\n")`口径少1行）；子模块行数是检查器`temp/t10_layout.txt`按名对既有代码区域的求和。两者都不含新文件自己的文件头与导入行，按每文件约10行另计；带≈的行数出自`temp/t9_class_shapes.md`的成员级折算。布局检查器给模块起的名字是它自己的分组名（`regex.parse`把REParser语法核与字符类算作一叶、`regex.ir`＝`REBuilder`＋`RENode`＋`REProg`），第四节的目标模块名按t9的成员级形状细化，一个检查器模块可以由两枚目标模块承接（`regex.parse`拆成`regex/parser.n`＋`regex/charset.n`），一枚目标模块也可以收来自多个检查器模块的段落（`regex/nodes.n`除`regex.ir`之外还接走`regex.parse`区内的常量块与`regex.vm`区内的`decodeUtf8`，见第四节regex条），因此内容是按段落流动而非名字一一对应：无环与「哪一叶越帽」的判定出自检查器实测，把越帽的那叶再拆细之后的逐叶行数按t9折算（评审第1轮I-2、第2轮L-4）。

### json（726行）
`json.n` 374（根）＋`json/parse.n` 352（`JsonParser`、`parse`）。包根下限347。需断离一条：`JsonNumber`→`JsonParser`——`stdlib/json.n:230`的数值合法性校验调`JsonParser.validNumberToken`，而`json/parse.n`造值必点名根，两边不断就成环。实测对照见`temp/t10_json_breaks_check.txt`：声明这条断离的布局判VERDICT OK（`json`375行、`json.parse`352行、下限347、无环）；把断离去掉的`json_no_breaks`布局报`json.parse -> json`环、下限692越帽、判NOT SPLITTABLE AS PROPOSED：环把`JsonParser`逼回包根，「root must hold」清单从10枚涨到11枚，12枚顶层名里只剩`parse`一枚真出根（评审第1轮L-1）。公开改名2枚。`JsonException`与`JsonText`都留在包根（实测两枚都在「root must hold」清单里）。语料面：12个importer全部用精确包根导入（2.6节），点名`JsonParser`或`parse`的须补`import json.parse;`；普查到8个文件56处旧限定形，手册26-json页另有3行示例写`json.parse(text)`。

### net（803行）
`net.n` 181（`IcmpSocket`、异常族、`ping`、`resolveList`与ICMP/解析辅助）＋`net/tcp.n` 437＋`net/udp.n` 185。包根下限138。断离：无（实测无环）。公开改名3枚，36枚原生声明按D-2留同包可见；宿主注册ns改两处（D-6）。两个直用原生名的语料随可见性收口改写为类API。语料面：56个importer全部用精确包根导入（2.6节），点名`TcpListener`/`TcpStream`/`UdpSocket`者须补`import net.tcp;`或`import net.udp;`；普查到6个文件7处旧限定形。

### web（1529行）
`web.n` 415（`RequestContext`、`Route`与`Middleware`/`FuncMiddleware`/`DispatchLink`三件套）＋`web/router.n` ≈460（只装`Router`）＋`web/pattern.n` ≈116（同包可见）＋`web/session.n` 332（`Session`、`SessionStore`、`MemorySessionStore`、`ValueBag`与`hexEncode`）＋`web/app.n` 215（`App`）。包根下限385。需断离两条。`RequestContext`→`App`：t9实测该边挂的是死成员`m_app`（`stdlib/web.n:72`声明、:94赋值后全类未读），删两行即可，代价是公共构造器`RequestContext(App, List<Middleware>)`少一个形参：stdlib内只有`App`自身构造它（`stdlib/web.n:1453`），但tests另有两枚语料直接构造这枚公开构造器（`tests/e2e/stdlib_web_group.n:183`与`stdlib_web_group_conflict.n:94`的`web.RequestContext(app, {})`），删形参须连这两枚一起改（评审第1轮M-1）。`Route`→`Router`：`stdlib/web.n:386`的`public Router table`回指字段，读点只有同类的`refuseLateUse`（:404读`table.served`），写点只有`Router`自己的`entry.table = this`（:783），实测除这三处外全仓无人读写，改成`Router`下翻`served`时向各行传播一个布尔、字段随之收本模块私有。把`Route`随`Router`一起搬出可以省掉这条改写，但两枚同模块之后该文件实测≈495–505、贴500帽无余量（同一算法见`temp/t9_class_shapes.md:281`的R-B布局，那里称`web/routing.n`），且`web.Route`这个限定形今天真有消费者（tests内4枚语料16处用它：`stdlib_web_group.n:256`一枚、`stdlib_web_group_conflict.n:213`两处、`stdlib_web_route_handle.n`八处、`stdlib_web_route_use.n`五处，拼写不止`row =`一种；这16处按2.6节「出现处」口径计，含两处注释（`stdlib_web_route_handle.n:75`、:130）与断言里的诊断原文串两处（:155、`stdlib_web_group_conflict.n:224`），活代码里的类型拼写是12处；手册两行诊断原文en`27-web.md:506`／zh:348也引它。评审第1轮L-2、第2轮I-1），搬走连这些拼写与诊断前缀都要跟着改，故取`Route`留根。`web/router.n`的≈460已含把段级匹配工具提为`web/pattern.n`这一步：不提取时该模块实测567行越帽，`temp/t10_layout.txt`的`web`布局因此判NOT SPLITTABLE AS PROPOSED。公开改名7枚，`hexEncode`可降同包可见。两包今天的引用关系是单向的：`web.n`不引用`web/form.n`（实测`stdlib/web.n`的导入清单里没有`web.form`），而`stdlib/web/form.n:55`有`import web;`并三处裸用`hexEncode`（:123、:1049、:1124）。于是两包的拆分不对称：web包一侧不受form影响；form那侧的导入缺口出在被搬走的两枚模块上——它们落进`stdlib/web/form/`之后与`stdlib/web/`不再同目录，其中只有`web/form/multipart.n`带走的`hexEncode`两处裸用要补一条`import web.session;`，`web/form/body.n`不带这条裸用（第四节web/form条）；至于本包新建的两枚叶子`web/media_type.n`与`web/multipart_scan.n`，它们落在`stdlib/web/`一层，与`session.n`同目录，裸名池照常覆盖（「新叶」一词全文只指这两枚加`web/pattern.n`等四枚，见D-2收益段）。本包装`hexEncode`的时机也因此与form无关：先拆web时form包根文件`stdlib/web/form.n`的三处裸用与新落点同在`stdlib/web/`，一行都不用改（评审第1轮M-4、第2轮M-1）。语料面：10枚用精确包根`import web;`、8枚用通配`import web.*;`、1枚用`import web.static;`（2.6节）——通配语料里类名的非限定形续存、`web.App`与`web.Router`旧限定形失效，精确包根语料凡点名7枚移出名须补子模块导入，`hexEncode`作为自由函数在两种通配写法下都失去非限定拼写（2.7节）；旧限定形在tests内出现于25个文件307处，是本波机械改写量最大的一包，`web.n`自身9处诊断前缀与4枚语料的20处整句钉文随迁改写（2.9节）。

### web/form（1161行）
`web/form.n` 413（`FormOptions`、`FormData`、`FormFile`）＋`web/form/body.n` ≈273（`Form`，经F-A＋F-B叠加到263）＋`web/form/multipart.n` ≈160（`MultipartBody`）＋`web/media_type.n` ≈147（同包可见，顺删死码`mediaTypeOf`）＋`web/multipart_scan.n` ≈192（同包可见；点名`http.HttpHeaders`，兄弟子模块点名其他包根只需`import http`，不回指本包）。包根下限351。断离：无。公开改名2枚。语料面：6枚语料没有一条`import web.form;`，全靠`import web.*;`（2.6节）——`Form`类名的非限定形在通配下续存（2.7节），但5枚语料写的限定名`web.form.Form`须改为`web.form.body.Form`（6枚语料里`web.form.*`限定形共45处，2.6节口径）；`web/form.n`自身17处诊断前缀与这5枚语料的23处整句钉文同批改写（2.9节，v0.13.17并入后复测）。D-8把这两枚模块落进`stdlib/web/form/`之后，它们与`stdlib/web/`不再同目录，而同目录裸名池按目录相等放行（`ModuleRegistry::ShareBarePool`，`ModuleRegistry.h:208-214`），于是`MultipartBody`的两处`hexEncode`裸用（`stdlib/web/form.n:1049`构造器取边界、:1124`resolveBoundary`重掷）随它进`stdlib/web/form/multipart.n`之后必须补一条`import web.session;`，再按D-2的同包`protected`裸名规则解析——这是D-2那条承诺要服务的第一个真实用例。包根里的`FormFile.saveTo`（:123）与`hexEncode`的新落点`stdlib/web/session.n`同在`stdlib/web/`一层，裸用不变；两枚新叶`web/media_type.n`与`web/multipart_scan.n`也落在`stdlib/web/`，同样不受影响。`import web.*;`能否放行三段模块`web.form.body`的类名，由验收2端到端钉住。

### regex（2024行）
`regex.n` 317（`Regex`＋`Match`，二者互引必须同处，与roadmap留档矩阵的`Match`⇄`Regex`结论一致）＋`regex/parser.n` ≈490＋`regex/charset.n` ≈330＋`regex/nodes.n` ≈355（`REBuilder`/`RENode`/`REProg`/`decodeUtf8`/常量块）＋`regex/compile.n` 165＋`regex/vm.n` 373＋`regex/error.n` 34（`RegexException`、`quoteMeta`）。`regex/compile.n`与`regex/vm.n`两行的数与`regex/nodes.n`的构成有重叠：`decodeUtf8`（声明在`stdlib/regex.n:1438`，属RESim区，≈20行）与`RECompile.kMaxRepeatCount`（:1198，属RECompile区）已按t9:190记进nodes.n，因此165与373是检查器按原始区域的求和，拆后两枚实为`regex/compile.n` ≈163、`regex/vm.n` ≈353——两处都远在帽内，逐叶最大值仍是`regex/parser.n` ≈490（评审第2轮L-1）。`regex/error.n`的34行不在那两处重叠之内：它是该模块自身区域的检查器求和，本波正是把它从nodes.n的折算里减出，才让nodes.n落到≈355（评审第3轮Low-1）。包根下限299、按朴素闭包的上界1981。断离：无（`RegexException`出根后引擎不再点名根，实测无环）。公开改名2枚，6枚引擎类型按D-2留同包可见，nodes/charset两叶同包可见。等价变体也实测过：把两枚一起并入`regex/nodes.n`（在检查器里即给`regex.ir`那一叶加东西），模块图同样无环、该叶得249行（＝现取布局`regex.ir`的215行加两枚的34行）、包根下限仍是299，两种取法的差别只剩「异常与公开辅助」落在哪一叶（`temp/t10_regex_error_into_ir.txt`；该布局同样报`regex.parse`一叶越帽，与现取布局同源，都由上面的`regex/parser.n`＋`regex/charset.n`细化承接）。取`regex/error.n`是为把「异常与公开辅助」压进最浅的叶子（评审第2轮I-2）。`REBuilder`（`stdlib/regex.n:114-185`，72行）随`RENode`/`REProg`同放`regex/nodes.n`：`REProg`的构造器直接取它（:233），`RECompile`的发射函数也只在1201–1333单向点名它（`Regex`不点名），布局检查器实测的`regex.ir`叶正是这三枚（215行、无环，`temp/t10_layout.txt`）。`temp/t9_class_shapes.md:190`那份nodes.n折算里含`stdlib/regex.n:14-48`整块35行——t9:118的区域表只把它标成「`RegexException`(14–48, 35)」，块内其实还含`quoteMeta`（类体:14-18、函数:20-44；按行号闭区间是35行，检查器按区域归属求和得34行），本波把整块改放`regex/error.n`，于是按同一形状减35行、加`REBuilder`72行，得≈355，仍在帽内（评审第1轮M-3、第2轮L-2）。语料面：17个importer全部用精确包根导入（2.6节），点名`RegexException`或`quoteMeta`者须补`import regex.error;`；普查到的旧限定形只有1个文件8处，全是公开辅助`quoteMeta`（`tests/e2e/stdlib_regex_quote.n:7-13、:16`），补导入之后再改拼`regex.error.quoteMeta`（精确包根够不到子模块，2.7节）；实测以六枚引擎类型的限定形拼写的语料0枚（2.6节「写`RE(Parser|Sim|Compile|Builder|Prog|Node)`的语料：0个」），故D-2把引擎类型降同包可见不波及任何既有语料（评审第1轮M-2）。

### http（2073行）
`http.n` 265（`HttpHeaders`、`HttpRequest`、`HttpResponse`、`HttpDate`、`HttpException`）＋`http/wire.n` 454（`HttpParser`）＋`http/conn.n` ≈445–471（`HttpConn`，HC-1变体＋HC-2）＋`http/conn_buffer.n` ≈205–232（成帧与环形缓冲叶子，同包可见）＋`http/body.n` ≈190（`HttpBodyReader`）＋`http/server.n` 313＋`http/pool.n` 167；`readResponse`并入既有`http/client.n`（375行）。包根下限242。

需断离的五条反向点名（实测清单），机制都是「让被点名者不再持有指向者」：
1. `HttpBodyReader`→`HttpConn`：body reader改由窄接口/回调取字节，不再持连接对象。
2. `HttpBodyReader`→`HttpPool`：同上，池信息不进body层。
3. `HttpConn`→`HttpServer`：服务端会话簇（172行，t9判定搬不进`http/server.n`）留在`http/conn.n`或由叶子承接，不把server类型牵进conn。
4. `HttpRequest`→`HttpBodyReader`、5. `HttpResponse`→`HttpBodyReader`：根类型只交数据，body类型下沉。

风险面见第七节（`HttpParser.WRITE_SLICE`常量拆后零消费者、随拆退役，切片上限改由`http/conn_buffer.n`私有单源——评审M5）。公开改名5枚。语料面：38枚（5枚stdlib＋33枚tests）以精确包根`import http;`导入，其中19枚已同时带`import http.client;`、另有1枚tests语料用通配（2.6节），点名5枚移出名者须补对应子模块导入；旧限定形普查到tests内3个文件3处、stdlib内1个文件3处，另有1枚语料1处`"http.HttpServer.start: …"`钉文（2.9节）。

### tensor（530行）
`tensor.n` 312（`full`、`arange`、`uniform`、`relu`、`sigmoid`、`softmax`、`crossEntropyLoss`族）＋`tensor/kernel.n` 218（50枚名字的全部重载）。包根下限139。断离：无。公开改名50枚。50枚语料全部用精确包根`import tensor;`导入并以`tensor.name(...)`限定形调用（2.6节），而精确包根够不到任何子模块（2.7节），故每枚都要补`import tensor.kernel;`并把限定名改写为`tensor.kernel.name(...)`；普查到tests里88个文件173处旧限定形（含文件头说明里的提及），stdlib内另有1处。手册19-tensor页的示例与「每个函数都以全限定名调用」一句同步改写。宿主注册ns随D-6同步。数组运算符下沉（`a + b`等，v0.13.7交付）不受内核出根影响：按D-6补裁由tensor包导入驱动（任意导入形态），候选改查`tensor.kernel`；op_*语料按D-6补裁两群处置：纯裸运算符与包根留驻名的10枚零改写仍绿，点名移出名的9枚22处随迁补`import tensor.kernel;`改写限定形，手册`05-expressions/operators.md`的`tensor.add(a, b)`类讲解行（2.9节判定式en 3行／zh 1行）改新限定形并写明驱动导入规则；native消息前缀按2.9节N2裁定随移出名同批改写为`tensor.kernel.<名>`（出现处口径53处＝直书42＋拼接who组件11，包根留驻名9处不动），家族级`tensor:`前缀25处按2.9节裁决留驻，唯一钉文语料`stdlib_tensor_reshape_negdim.n`同批重钉为`tensor.kernel.reshape:`拼写。排波末（D-7）。

### 依赖方向

目标形态下各包的模块级引用单向：包根导入子模块，子模块只导入更浅的叶子与`io`等其他包根；无任何模块级环（实测七包布局，含与既有兄弟文件的同名对拍）。http与web的环在断离后消失，即用户裁定的「消除循环引用」在模块层成立；类内互引（如`HttpConn`⇄`HttpParser`同模块内的正常耦合）不受影响，也不应影响。

## 五、影响面清单

- **手册（中英成对，specification树）**：四处「protected与private重合」的现状说明（§4.8.2、§7.1、§3.9.3，加`03-program-structure/index.md:90`与`:97`两处交叉引用，逐页定位见2.8节）改为分层语义，把该放宽记为未来工作的句子（zh侧见§7.1「把`protected`放宽到同包的其余模块是未来的工作」，en侧对应句同步）改写掉；「语言规格」的可见性与模块导入小节同步；逐包公开面按新限定拼写更新。两处额外的措辞修正：§3.8「import声明」的通配行与「通配导入不贡献任何非限定名——仅放行限定调用」一句补上类型例外，与§3.9.3「限定名」小节的既有表述对齐（这条不对称正是本波迁移成本的形状，2.7节实测；en与zh两页成对改）；library章按新限定拼写与诊断原文逐页判定，行数按2.9节那条判定式实测（`temp/t23_manual_spelling_changes.py`：合计en 71行／zh 60行，逐页分布同节），含19-tensor页的全限定形示例与「每个函数都以全限定名调用」一句。「已知限制」复核：不新增条目（模块重组属实现层，语言面新增档位已由手册正文承接）；`reference/known-limitations.md:42`那条讲的是「类型与全局字段没有导入门」（公共类型名共享一个命名空间），与访问档位无关，故本次不解除。
- **公开面真源**：`docs/dev/stdlib_public_surface.md`按七包新布局重算。该表按模块逐条记顶层声明的档位，`hexEncode`那行（:552）的`public`改成`protected`即由它承载；它不列类成员，所以第四节删掉的`Route.table`公开字段不在该表之内；手册也不提它（实测27-web页只有两处`web.Route.use`诊断原文，全库`.table`0处），因此删掉该字段的用户可见面只有`CHANGELOG.md`一条记录（实测tests与手册都无人读它）。用户可见的每个内建类/函数仍有对应`.n`可查。
- **语料迁移**：importer基数按区分列与跨包去重后的文件数都在2.6节（stdlib去重后6枚、tests去重后154枚），此处只记迁移规则本身。stdlib那6枚必须与tests同批改，漏一枚就是打包后才在e2e里炸；同一枚文件同时依赖两个被拆包时（2.6节点名的那三枚），要等两个包的搬迁波次都到位才算改完，分两批改就要动两次import。改写形状由导入写法决定（2.7节三档实测）：留在包根的名字一条语料都不用改；精确包根导入方（json 12、net 56、regex 17、web 10、tensor 50、http 38）凡点名搬到子模块的名字都要补一条子模块精确导入；通配导入方（web的8枚`import web.*;`语料，其中6枚同时点名`web/form`的名字，两数是包含关系不是相加；http 1枚）保住类名的非限定形，但旧限定拼写与自由函数的非限定形须改写。stdlib自身的兄弟模块也在迁移面上：模块落进更深目录之后，同目录裸名池不再覆盖它，裸用者须补一条精确导入（`stdlib/web/form/multipart.n`的两处`hexEncode`即此形，第四节；net两枚子模块体内75处留根顶层声明引用同形（枚名分布见实施计划Task 6），补`import net;`承载，实施计划Task 6）。这条与v0.13.14d的「谁移出谁改import」同族，只是触发方从「声明搬出模块」换成「使用方换目录」。普查口径分家：`temp/t15_import_census.py`按写法与分区数importer，`temp/t14_diag_prefixes.py`按旧限定形的出现处计数（字符串态归诊断面，下条单列；其余归代码面，含文件头说明里的提及），两者不可互推。真正改写的文件＝点名到移出名那部分（v0.13.14d的先例是40 importer里改23）；每包迁移清单在实施计划里逐枚名实测，不得估算。
- **诊断文案**：搬出包根的名字，其诊断前缀里的模块路径跟着改——stdlib自身27处，tensor native宿主侧另有本轮移出名的53处（41行42处直书`tensor.<name>:`前缀加9行11处拼接who组件，形态与分布见2.9节，N2裁定覆盖该文本面）；家族级`tensor:`前缀25处随2.9节留驻裁决不动，另有nd2与length_mismatch两枚家族级钉文同随留驻不动、不计入改写与重钉台账；钉文语料共11枚45处以整句相等或前缀匹配钉住（web.form面5枚23处、web面4枚20处、tensor 1枚1处、http 1枚1处），tensor那一枚随native前缀改写重钉为`tensor.kernel.reshape:`拼写；`stdlib/http.n:1833`的前缀与native的who组件都由串接拼出，改写须认得这种形态。前缀改写、语料重钉与手册引用必须同批完成，任一滞后都当场判红。
- **打包与构建**：npkg按模块路径键、按域分包（v0.13.14d之后没有单一`stdlib.npkg`）。一层子目录`stdlib/<unit>/*.n`今天自动进包；`web/form/`这一嵌套层需要D-8的四处位置放宽（`CMakeLists.txt:330-331`的子模块glob与:340-346的落点/nproj登记、`tools/gate_freshness.py:156`与`tests/e2e/run_e2e_tests.py:402`两处pattern，见2.8节）。`tools/test_families.txt`的stdlib族映射按一层通配收（`stdlib/http/*.n`、`stdlib/web/*.n`，见:82-83、:94-95），其匹配走`tools/test_impact.py`的`fnmatch.fnmatch`、`*`跨分隔符，故嵌套层已被覆盖，只有新建包根才需要新族条目（2.8节实测）。`.n`不在工具源后缀之列（`tests/e2e/run_e2e_tests.py:269`），所以stdlib改动不触发陈旧工具守卫，但复跑语料前必须重打该树的stdlib包，防旧包假红假绿；宿主注册ns改动（D-6）会触发该守卫，按既有配方清旧exe重建。
- **宿主**：`src/native/net/net_native.cpp`、`src/native/tensor/tensor_native.cpp`的注册ns字符串；`include/`公共头无改动（可见性门与注册键都是实现细节），故README与ABI说明不动，但`kStdlibSymbolPin=340`与`Packages()`位置钉要按新布局重算。`hexEncode`降同包可见还不在上述两钉之内：三枚测试按「每包公开自由函数清单」钉形（`tests/test_langservice/test_symbol_index.cpp:77`、:137与`tests/test_compiler/test_library_index.cpp:92`都写着「web 1（`hexEncode`）」），降级后web那一格按既有的http先例掉出清单——`http`的六枚自由函数搬进`http/client.n`之后，`Packages()`里那一格拼成`http.client`、光秃秃的`http`就不在清单里了（`tests/test_compiler/test_library_index.cpp:84-87`的注释自陈这一先例）。json的`parse`与regex的`quoteMeta`同理换成`json.parse`、`regex.error`那一格。
- **IDE**：符号索引的库目录装载已是递归遍历（`src/langservice/SymbolIndex.cpp:297-330`，注释把「嵌套目录是包段」写明），嵌套模块无需改动索引代码，预期零代码改动；仍按门禁策略在版本收口批跑IDE树全量ctest（含Qt族），并按验收2核嵌套模块在符号索引里可见。
- **版本与记录**：`VERSION`次版本提升（v0.13.18），`CHANGELOG.md`记录；`docs/user_manual/SYNC_BASELINE`随手册提交刷新，漂移清零。
- **roadmap**：第五笔代价（原生注册键）、「顶层`protected`放宽到同包」条目结案、tensor拆分包的排序结论一并登记。

## 六、验收标准

1. `stdlib/**/*.n`全部≤500行（守卫`splitlines()`口径），守卫扩臂已生效。七个超标文件的`maxLines`封顶分两次落点记录：守卫扩臂那一批先按**拆分前**的实测值登记（那时文件尚未动，登记本身就是基线），此后每拆完一个包，在**该包自己的收尾批**里把封顶下调到同树重建后的实测值。基线与拆后值分处两个提交，回长才会落在两次测量之间被抓现行；把封顶一次性写成拆后实测值等于什么都没钉。
2. 七包模块级引用图无环：由`tools/`布局检查器在测试里对最终布局断言，且ncc打包`stdlib`通过（环是编译错误，编译通过即第二重证明）。三段模块`web.form.body`与`web.form.multipart`须能从打好的包里按限定名解析出来（语料实编译），并在符号索引里可见——这一条同时验证D-8的四处位置放宽已生效（新文件既进了包、也被两处新鲜度守卫看见）；且`import web.*;`之后须能非限定使用`web.form.body`的类名（既有6枚语料正是这种写法，2.6节），把三段深度下的通配准入一并钉住。
3. 公开面：`stdlib_public_surface.md`与预置包实际可达面一致；移出名清单与手册一致；43枚既有内部名（net的36枚、regex的6枚与web的`hexEncode`）按D-2不再从包外可达，本波六枚新叶子模块的顶层共用名同样不得从包外可达（枚数按D-2收益段点齐后逐枚核对）；反向臂同时成立：这些降级名在同包兄弟模块里经精确导入后仍可解析、可调用。
4. 语料：七个受影响包的e2e族全绿，文件基数按区分列（2.6节）：tests内json 11、net 55、regex 17、web 17、tensor 50、http 34，web/form的6枚经`import web.*;`到达（精确导入者为0）；stdlib内以这些包为依赖的`.n`分列相加9枚次、去重后6枚文件（json 1、net 1、web 2、http 5，regex与tensor没有）须同步改绿（其中三枚同时依赖两个被拆包，两波各自到位才算改完，见五节语料迁移条）。两枚直用`_tcp*`/`_udp*`的语料改走类API后仍绿。
5. 同包可见性：e2e四臂在位（同包可达、包外拒绝且诊断具名、限定名形、非限定名形／通配导入形）。通配那条同时钉住反向臂——D-2不得把「通配导入下子模块自由函数的裸名」翻绿：这条否定今天只有2.7节的探针p11与手册§3.9.3在讲，测试里没有：`tests/test_compiler/test_module_import.cpp`涉及通配导入的34枚测试中20枚判红，判红的对象是限定名拼法的候选提示、包折叠、同名遮蔽与通配写法自身的拒绝（零匹配、程序包不满足通配）等，没有一枚打裸名可见性；全文件只有一处断言引用「is not visible here」这条诊断（`bareCrossDirectoryRejected`，同文件:3417），但它钉的是跨目录裸名在**没有任何导入**时的情形（语料只有`int main() { return help(); }`，`help`住在另一个目录的`utils.helper`），既不经通配导入也不经精确导入，因此它管不到「通配导入下裸名」这一形。因此这条臂要在该文件补一形。not-found候选臂同样归单元测试：同包消费者写包限定形而未导入兄弟模块时须列出该模块，包外消费者写同一拼写不得列出，制品臂与源码臂各两形（类型限定形与函数限定形各一，源码臂补上类型候选之后必须由这两形分别钉住，见D-2的配套裁决；承载位置见D-2配套）。裸名臂另钉两形：同包兄弟模块经精确导入后裸名可用（同目录裸名池那一形也在内，D-2裁决2），以及包外消费者裸点同包`protected`名时得到D-2配套裁决那条按访问者分叉的具名说明，而不是那句「Add an explicit import」。D5.7的两笔债分别结案：`xacc_fn_private`拆出的限定名与非限定名两条腿、`protected`同包两形两条腿。
6. 原生绑定：`net`与`tensor`的e2e族绿，宿主注册ns与`.n`声明同源（符号计数钉重算）。
7. 手册：中英成对、五腿配方过、`SYNC_BASELINE`刷新后无漂移。
8. `VERSION`与`CHANGELOG.md`已提升记录；roadmap三处登记完成。
9. 诊断文案：搬迁名字的诊断前缀与其新限定拼写一致（stdlib自身27处，tensor native宿主侧53处＝直书42＋拼接11，按出现处口径），11枚钉文语料（45处）随之重钉并仍绿，家族级前缀25处及其两枚现状钉（nd2整句、length_mismatch旁证）按留驻裁决保持原样仍绿；手册引用的诊断原文同批更新（2.9节、第五节）。

## 七、风险与对策

| 风险 | 对策 |
|---|---|
| `http/conn_buffer.n`叶子需要写切片上限常量（65536），叶子不能点名根内`HttpParser` | 评审M5裁决落定：`HttpParser.WRITE_SLICE`拆后零消费者，公开常量随本波退役，上限只存叶子私有份、孪生耦合随之消失；若日后回潮需两处取值，退回HC-1非变体形态（`HttpConn`≈498，仅2行余量）并在守卫里按该值钉死 |
| tensor 50枚改名×50语料的机械改写面大 | 排在波末；改写脚本化并逐包对拍`stdlib_public_surface.md`；与`tensor-simd`线协调先后 |
| 同包可见性放宽意外放行包外访问，或四处判定改漏一处导致可达性与候选名单不一致 | 咽喉点改动＋四臂e2e＋候选臂与裸名臂的单元测试（含候选臂「包外不得列出」形与裸名臂的新文案形）；四处判定的定位逐条写进实施计划；`FA_*`校验上界与访问级别判定沿用既有层级常量，不新增档位 |
| 拆分中途某包只拆一半就提交，留下环或超行 | D-4的封顶与布局检查器在每包收尾时跑；每包一个收尾批次，不跨包混拆 |
| 陈旧构型树导致的假红/假绿（改stdlib源、改宿主注册后） | 复跑语料前重打该树stdlib包并按e2e陈旧工具守卫清旧exe重建 |
| D-8放宽的四处之外，仍有按「stdlib源码只有一层子目录」写死的假定（清单装配、缓存键、IDE工程等未逐一勘察的位置） | web/form是本波第一个需要嵌套目录的包，也是这类假定最早暴露的位置：验收2从打好的包里端到端证明`web.form.body`与`web.form.multipart`可按限定名解析且在符号索引可见。若仍有漏网处，退回D-8已登记的扁平落点（把这两枚模块压进web包的一级文件），其余六个包不受牵连 |
| 与`tensor-simd`分支在`tensor.n`上冲突 | tensor拆分包最后做；合并前先做泄漏扫描与差分对拍 |
| 诊断前缀改了而语料钉文没改（或反之）：e2e当场判红，失败信息只是整句不等，定位费时 | 前缀、语料重钉、手册引用三处同批提交；改写脚本按`temp/t14_diag_prefixes.py`的普查清单逐处核销，收尾批次必跑web、web/form与http的e2e族 |

## 八、后续与递延

- **接口/实现分离进一步压低包根**（v0.13.14d D-5候选）：本轮不改公共API形态，故不做；若将来采用，包根下限可降到「接口函数＋注释」行数（用户裁定的路线），json与http的根最可能受益。
- **http残留互引对**（`temp/t6_graph_http_core.txt`）：拆包后仍在类层的互引对逐对给出处置结论，归入接口化另案。
- **函数长度规则扩到`.n`**：需先普查语料分布再定阈值，本轮不做。
- **部件机制**：本轮不用（D-1）；若将来出现单个不可分大类必须跨文件的情形，按`temp/t11_part_cost_survey.md`的结论落地，成本集中在发现层五处镜像与翻译单元序契约。
- **`url.n` 491、`web/static.n` 489**：不拆；已低于500行，无需豁免条目，回长空间由D-4的文件长度规则直接锁住。
- **tensor拆分包**：排本波末位（D-7），须在0.14.x张量线开工前完成或与其协调。
