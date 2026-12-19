# v0.13.14d 标准库大文件改多模块包（首拆`stdlib/http.n`）概要设计

## 一、引言

`web`包已按点分多模块包落地（用户裁定2026-11-19，分层裁决见docs/dev/web_framework_design.md的D-28与§6.1）：包级模块`stdlib/web.n`装载被公开面点名的核心类型，三枚子模块`web.form`、`web.static`、`web.sse`只单向import包级模块。配套的机制全部已交付——npkg点分成员、限定名按最长模块路径优先的解析与折叠诊断（D-29）、`import p.*;`并入整棵子树（D-29规则2）、IDE递归索引——本版拆http不需要任何新语言机制；诊断反查建议（D-9）是一次诊断文案补强，不动语言面。

`stdlib/http.n`是全树最大的源文件（实测2436行），远期特性条目指定的首个拆分对象；web线收口（v0.13.13c）即它的排期前提。本版把web包已定型的形态照搬到http：需要裁决的只是http自身的拆点在哪（三.三实测互引矩阵给证据），以及把web拆分时的一次性构建特例改成逐单元通用规则（D-6）。

web拆分时远期条目写下「这笔已随web子模块落地时改掉，后续拆分不再付费」；实测现状是`CMakeLists.txt`的收集按web逐包点名硬编码，这条承诺要到本版通用化之后才真正兑现。用户裁定（2026-12-01）：本版把包括web包拆包 arm在内的构建收集全部改成通用方式，尽量零硬编码，使第三方库组织自己的多级包结构与内建标准库走同一机制。

## 二、目标与范围

### 2.1 本版做

- `stdlib/http.n`拆成包级模块`stdlib/http.n`（协议核心，约2080行）与子模块`stdlib/http/client.n`（客户端层，约375行，7枚用户可见名随之下沉，见D-2/D-3）；
- 预置包构建与新鲜度检查去掉web逐包点名的特例，改成「单元＋单元目录」的通用收集规则——内建标准库与第三方库的多级包从此走同一机制（D-6）；
- 编译器限定名成员缺失诊断增加子树反查建议，点名缺失成员所在子模块的点分拼写、以及尚缺的那条import行（D-9）；
- 拆分互引分析脚本参数化后落`tools/`（D-7），供regex.n等后续拆分校验拆点；
- 引用下沉名的全部e2e用例、示例与`tools/http_perf`模板同步import行与限定拼写；
- 手册23-http（中英）、`docs/dev/stdlib_public_surface.md`、roadmap、CHANGELOG、VERSION、SYNC_BASELINE同步。

### 2.2 本版不做

- **拆`regex.n`／`web.n`**：形态与工具已通用化，但每包拆点要各自的互引矩阵与用户面裁决；捆绑拆分把用户可见面与验证面在一个版本里放大数倍。http单包拆分已是一次标准库面用户可见变更。
- **接口化打破核心互引**：两个互引对焊住核心（三.三），拆成更细的模块须改已文档化的公开API；API形态演进应携自己的理由立项，不为文件行数服务（D-5）。
- **编译器语言面、VM与ABI改动**：导入环硬拒、折叠诊断、通配并树、点分成员打包、IDE递归索引都是web拆分时代既有能力（三.一），VM、语言面与打包线格式零改动；编译器本版只做诊断文案扩容（D-9反查建议），构建工具补齐逐单元通用化。
- **向下兼容**：`import http;`加`http.get(...)`的旧拼写不留过渡别名（既定原则）；限定拼写的miss由诊断点名补救拼写与尚缺的import（D-9），裸名直调的miss报既有诊断、按手册模块归属说明迁移。

### 2.3 版本落点

版本号0.13.14d（用户指定）。dev线`VERSION`现为0.13.13c，master线2026-11-30已打tag v0.13.14（泛型完善一）；双线版本号合流顺序属发布机制，版本收尾一并处理，此处仅记。roadmap随本spec落盘补v0.13.14d条目并改写远期条目（见十）。

## 三、关键事实（实测勘察）

### 3.1 约束性先例与既有机制

- **web分层裁决（D-28）**：包级模块import自己的子模块即编译期硬拒的import循环（探针原文`Error: import cycle detected: k -> k.w -> k`）；组件必import包级模块，故**包级模块的公开面所点名的类型只能留在包级模块内**。`StaticFiles.serve(ctx)`、`Sse`、`Form.parse(ctx)`只单向点名核心，所以能出去；反向把入口`App`挪进子模块会让`web.App`拼写失效，代价由每个用户代码付。
- **既有用户形态**：引用子模块的类型要再import那一枚子模块或写`import web.*;`；未import的限定链报折叠诊断`Module 'k.w' is not imported. Add 'import k.w;' (or 'import k.*;')`（D-28代价段与D-29）。
- **通配并入子树**：D-29规则2令`import p.*;`一律并入`p`及其全部子模块，库包与项目包同等——`import http.*;`在本版拆后将覆盖`http`与`http.client`两模块。
- **单向是惯例不是约束**：`stdlib/web/sse.n`根本不import包级`web`也编译通过；「包级import自己子模块」只要无反向边即合法。本版取纯单向（client.n import http），不用这格灵活性。
- **无文件级私有、无re-export**：stdlib顶层声明一律公开（`docs/dev/stdlib_public_surface.md:70-92`）；包级模块不能把子模块成员再导出为自己的公开面——「掏空包级模块当门面」不可行，谁移出谁改import。
- **http.n无native绑定**：纯nlang写在`net.n`的TcpStream/TcpListener之上（`docs/dev/http_library_design.md:424`），拆分是纯源搬家，不触native、不触ABI。

### 3.2 http.n现形制（实测2436行）

| 声明 | 行区间 | 行数 | 用户面 |
|---|---|---|---|
| HttpException | 15–21 | 7 | 手册§23.8 |
| HttpHeaders | 27–140 | 114 | 手册§23.3 |
| HttpRequest | 142–166 | 25 | 手册§23.2 |
| HttpResponse | 168–236 | 69 | 手册§23.2（分帧字段指向§23.4） |
| HttpParser | 241–691 | 451 | 手册正文提及（`MODE_*`与`splitTokens`，:78/:110） |
| HttpDate | 694–715 | 22 | 公开未入手册 |
| HttpBodyReader | 721–895 | 175 | 手册§23.4成员表 |
| HttpConn | 903–1591 | 689 | 公开未入手册 |
| HttpServer | 1600–1905 | 306 | 手册§23.5 |
| HttpPool | 1915–2073 | 159 | 公开未入手册 |
| HttpClient | 2078–2391 | 314 | 手册§23.6 |
| 自由函数defaultClient/get/post/put/del/request | 2393–2436 | 44 | 手册§23.7 |

HttpDate/HttpConn/HttpPool公开但未入手册，代码注释自陈「not part of the documented user surface」（`stdlib/http.n:938-940,1476-1480`）。

### 3.3 类型互引实测矩阵

按类区间统计顶层声明区内对其他类型名的引用（脚本`temp/http_ref_matrix.py`，D-7参数化进`tools/`；括号为引用出现次数）：

- HttpException → 无
- HttpHeaders → HttpException(1)
- HttpRequest → HttpHeaders(2), HttpBodyReader(1)
- HttpResponse → HttpHeaders(2), HttpBodyReader(1)
- HttpParser → HttpException(33), HttpHeaders(5), HttpRequest(2), HttpResponse(2)
- HttpDate → 无
- HttpBodyReader → HttpParser(5), HttpConn(2), HttpPool(2), HttpException(1)
- HttpConn → HttpResponse(12), HttpRequest(9), HttpParser(8), HttpException(5), HttpBodyReader(1), HttpServer(2), HttpDate(1)
- HttpServer → HttpConn(9), HttpRequest(5), HttpResponse(5)
- HttpPool → HttpConn(17), HttpException(1)
- HttpClient → HttpResponse(10), HttpRequest(8), HttpParser(8), HttpHeaders(5), HttpException(4), HttpPool(4), HttpBodyReader(2), HttpConn(4)
- 自由函数 → HttpClient(3), HttpRequest(5), HttpResponse(5)

由此得拆点判定：

1. **两个互引对**：HttpBodyReader⇄HttpConn（reader构造形参`HttpConn`:742与字段:729，conn侧:1520）；HttpConn⇄HttpServer（conn构造形参与字段:935/:947，server连接表与调度:1650/:1674/:1742）。互引类型按D-28硬约束只能同模块。
2. **单一强连通分量（SCC，7类）**：{HttpRequest, HttpResponse, HttpParser, HttpBodyReader, HttpConn, HttpServer, HttpPool}，约1874行——messages字段点名bodyReader，bodyReader点名conn/pool，conn点名messages/parser/server，server点名conn/messages，parser点名messages。在import DAG里是一个不可再分的整体，即D-28意义上「被引最深的核」。
3. **叶子（被引而零外引）**：HttpException（7行，被5处声明引用）、HttpHeaders（114行，只引exception）、HttpDate（22行，仅`HttpConn.writeResponse`、`stdlib/web/static.n:92/:102`与2枚用例引用）。
4. **纯消费者（引他而不被引）**：HttpClient＋6枚自由函数（约358行）——全文件唯一的大块下沉切面，位置与`web.form`完全同构（只单向点名核心）。

### 3.4 消费者

- **web线零改动**：`web.n`与`web/*`引用HttpResponse/HttpRequest/HttpServer/HttpException/HttpHeaders/HttpDate/HttpParser，不引用HttpClient——客户端下沉不触碰web线任何import。
- import http的源共40个：examples五枚（http_hello/http_conc_bench/http_sse/web_hello/web_upload）、`tools/http_perf/srv_nlang.n.in`、e2e三十四枚（stdlib_http_*十七＋stdlib_web_*十七）。按7名实测引用分账（`temp/client_name_users.txt`）：23枚需改（examples全部5枚＋e2e 18枚＝stdlib_http六枚client/conc/pool/redirect/stream/cancel＋stdlib_web 12枚），17枚原样（服务端与线格式类用例＋perf模板）。
- `tests/test_compiler/test_module_import.cpp`夹具内嵌`import http;`，逐个夹具核对是否引用客户端名。
- 手册23-http.md现行自由函数拼写为模块限定`http.get(...)`（:42,:339-344），`HttpClient`构造见:167/:275-279/:313——迁移后拼写`http.client.get(...)`。
- 下沉的类名不只以裸名出现：**限定类名`http.HttpClient`同样是消费者**，实测唯二文件三处——`tests/e2e/stdlib_web_middleware_styles.n:223`（形参类型）、`:550`与`tests/e2e/stdlib_web_static_files.n:460`。迁移规则必须同时覆盖「`http.<名>(`」调用形与「`http.HttpClient`」类型形，改写为`http.client.HttpClient`；语料自检的正则若只含调用形，会在迁移后有一批文件不再含任何被匹配token，自检反而失真（评审第2轮C-2/I-3，实测11枚掉出）。
- `tests/e2e/stdlib_web_qualified_names.n`不引用客户端名，:13的`import http.*;`用例拆后依旧绿（通配从一模块扩为两模块，不报错）；随版要改的是其头注释「Only the flat library packages http and json」（:7-10）与`tests/e2e/manifest.txt:2707`的对应描述行——陈旧文字会掩盖形态变化（九）。

### 3.5 构建与测试设施现状

- **CMake web专用**（`CMakeLists.txt:283-355`）：web子模块的glob（`NLANG_STDLIB_WEB_SOURCES`）、build树`make_directory`＋逐枚拷贝、nproj拼接的`if(domain STREQUAL "web")`分支共三处按web点名；单元清单侧`NLANG_STDLIB_HTTP_UNITS http`（:302）与「单元→`<unit>.n`一对一」（:336-339）保持。安装侧`install(DIRECTORY stdlib/)`（:487）已递归。
- **新鲜度检查镜像同一特例**（`tools/gate_freshness.py:155`）：`STDLIB_SOURCE_PATTERNS = ("stdlib/*.n", "stdlib/web/*.n")`，注释自陈是镜像CMake的「top-level units and the web package's dotted sub-module arm」。
- **e2e runner镜像同一特例**（`tests/e2e/run_e2e_tests.py:331`）：陈旧npkg守卫的源模式同为`('stdlib/*.n', 'stdlib/web/*.n')`，其行为由`tests/e2e/test_runner_package_guard.py`钉住（`make_repo_with_submodule`造`stdlib/web/static.n`夹具、注释自陈web子模块臂）。两处与gate_freshness须同批改，否则`http/client.n`的过期判定缺失（评审第1轮I-1）。
- **断言冒烟已通用**（`tools/debug_assert_smoke.sh:68-72`）：实测扫`$build_dir/stdlib/*.nproj`逐域打包，无需改。
- **测试族登记**（`tools/test_families.txt:79-95`）：`stdlib_http`族src为单文件`stdlib/http.n`；web族先例是补一行`family stdlib_web src stdlib/web/*.n`（:93）。族登记显式是设计，src规则机制已支持glob。
- **符号总数pin**：`kStdlibSymbolPin = 340`在两文件定义（`tests/test_compiler/test_library_index.cpp:36`、`tests/test_langservice/test_symbol_index.cpp:29`），`tests/`内连同引用行共12行（定义2＋引用10），`docs/dev/`另有与本版无关的历史提及；钉的是stdlib符号总数，拆分只移声明不增删，预期不动，实施跑测证实。
- **langservice包清单pin**（`tests/test_langservice/test_symbol_index.cpp:125-155`）：`TestCompletion`钉`Packages()`为13项位置序列（`namespaces[2]=="http"`等逐位断言）；`Packages()`按自由函数面列包名，拆后`http`失去自由函数面、`http.client`接管，该位期望值须随版改（计数仍13，原位替换）。
- **npkg容器测试与stdlib无关**（`tests/test_vm/test_ncu_package.cpp`）：自造临时包做容器格式往返，不读stdlib成员清单，无需改。
- **IDE零改动**（`src/langservice/SymbolIndex.cpp:261-294`）：`LoadLibraryDir`已递归扫描并按点分模块归属符号。
- **第三方多级包已交付并被钉死**：模块路径的唯一来源是文件相对搜索根的路径、每目录一段点分（手册3.9.1:9,:19-22，`gfx/color/deep.n`→`gfx.color.deep`）；三级第三方场景测试在位（`tests/test_vm/test_thirdparty.cpp:427-476`三级可寻址、父包不开子包、缺成员具名，:482-494多段包`native`编译期拒绝）；三级通配解析测试（`tests/test_compiler/test_import_parse.cpp:220-224`）；源码布局三级e2e（`tests/e2e/proj_name_visibility/main.n:9`）。npkg点分成员路径随web包生产使用、格式见手册29章。第三方组织多级包不需要任何语言或打包改动——缺的只是内建stdlib的构建收集一直按包特例进行（D-6清零）。

## 四、调研结论与出处

- Java`java.net.http`：公开API在包根（HttpClient/HttpRequest/HttpResponse/HttpHeaders），实现类（HttpClientImpl、ConnectionPool、SocketTube、受限头部规则）全部放不导出的`jdk.internal.net.http`——https://blog.csdn.net/qq_21383435/article/details/158181980 、https://blog.csdn.net/weixin_34072296/article/details/164618194 、https://www.qumuban.com/115939.html 、https://www.jb51.net/program/296850hpg.htm
- Go`net/http`：公开入口在包根，transport/readRequest等实现以小写包私有隐藏——https://juejin.cn/post/7235818900817330233
- 共同形态是「被引最深的核＋公开词汇留在用户面对根的拼写，上层与实现退进子层」。NLang里module＝file、无包内可见性聚合、无re-export，根的聚合只能由「包级模块持核、通配并入子树」表达——这一落法已由D-28裁决并随web落地，本版直接引用，不重新论证。

## 五、架构裁定

### D-1 形态照搬web包，不新增机制

对应关系逐项复用已交付形态：`http.n`（包级核）↔`web.n`；`http/client.n`（只单向点名核心的子模块）↔`web/form.n`、`web/static.n`、`web/sse.n`。用户import与限定拼写（`import http.client;`、`http.client.get(...)`、`import http.*;`）、折叠诊断、npkg点分成员、IDE归属全部走D-28/D-29既有规则；VM、打包线格式、ABI零改动，编译器仅诊断文案（D-9）。本版新增的只有三样：http自身的拆点裁决（D-2/D-4）、构建工具的逐单元通用化（D-6）与诊断反查建议（D-9）。

### D-2 拆点：客户端层下沉

- `stdlib/http/client.n`（模块`http.client`）：`HttpClient`类（含静态字段`shared`:2090）与自由函数`defaultClient`/`get`/`post`/`put`/`del`/`request`，约375行（含自有文件头与import块）。
- `stdlib/http.n`（模块`http`）：其余十枚声明——SCC核心七类＋HttpException/HttpHeaders/HttpDate，约2080行。
- import方向：`client.n → import http;`单向；核心不import client。两文件的import清单按体实际引用定（client至少`http`，gzip/url等其余以编译诊断钉死），实施计划逐条核实。
- **对远期条目原设想的修正**：条目预期把线格式件HttpParser（451行）与HttpConn（689行）移出去。实测矩阵（三.三）显示这两类与messages/bodyReader/server/pool同处一个SCC——要出去就得整体挪走五类；核心是被引最深的核，挪出包级等于全体用户改import（无门面，三.一）。拆点顺import DAG，只存在于纯消费面：客户端层。

### D-3 用户可见面：7枚名下沉

| 现状拼写 | 拆后拼写 |
|---|---|
| `import http;`＋`http.get(url)` | `import http.client;`＋`http.client.get(url)` |
| `import http;`＋`HttpClient cli = HttpClient();` | `import http.client;`（裸名合法） |
| `import http.*;`＋任意 | 不变（通配并入两模块） |

- 属标准库面用户可见变更：VERSION升0.13.14d、CHANGELOG、手册与`stdlib_public_surface.md`同步、SYNC_BASELINE按「标准库面」判定。
- 7枚用户可见名有对应`.n`文件（`http/client.n`本身），符合「用户可见内建类要有.n文件」。
- 未迁移的旧拼写编译即红：限定拼写`http.get(...)`的miss由D-9反查建议点名改写成`http.client.get(...)`并补`import http.client;`（实测既有诊断不点名子模块，见D-9前提取证）；不留过渡别名。

### D-4 词汇三件（HttpException/HttpHeaders/HttpDate）留包级

逐个成本收益裁决，均不成立：HttpHeaders是手册示例逐次构造的词汇（23-http §23.3表），挪走让每个用户多一行import换核心减114行；HttpException是所有诊断的根类型（被5处声明引用），7行收益最小、牵动面最大；HttpDate被`web/static.n:92/:102`与两枚用例引用，挪走连web线也要改。这不是「现状如此」：D-28同族论证已确立「公开面点名的词汇留包级」，且已接受包级模块仍在1200行级的行数现实（`web.n`），http核心更大属线格式与加固规则的行数现实，再切的独立出路见D-5。

### D-5 接口化打破互引：递延为独立候选

若把两个互引对改开——`HttpBodyReader`构造形参`HttpConn`与`attachPool(HttpPool, bool)`改抽象字节源＋归还回调、`HttpConn`构造形参`HttpServer`改生命周期回调接口——可再切成core约885行／transport约1160行／client约375行三块。递延的独立理由：触及已文档化的构造面与流式/cancel e2e语料，属API形态演进（为可测性与可替换性），应携自己的理由立项而不是给文件行数当附庸；收益上限仍留一枚1160行的文件，并不接近平衡。列入远期候选（十）。

### D-6 打包零硬编码：内建与第三方多级包同一机制（本版通用性所在）

用户裁定（2026-12-01）：拆包收集方式不得按包名硬编码；本版把web包的拆包arm一并通用化，第三方库组织自己的多级包结构与内建标准库走同一机制。

| 处 | 改动 | 理由 |
|---|---|---|
| `CMakeLists.txt:283-355` | web逐包点名的三处（子模块glob :289-290、build树拷贝分支 :320-330、nproj拼接分支 :343-348）退役，改成对每个单元通用的「单元目录」arm：单元`<unit>`若存在目录`stdlib/<unit>/`即glob其`*.n`（`CONFIGURE_DEPENDS`），build树建同名目录逐枚保持相对路径拷贝，并按「单元在前、子模块随后」的成员序往该单元nproj追加`<File path="<unit>/<name>"/>` | 拆包形态自此由目录承载：http自动命中，regex.n等新拆分与任意新包都零CMake改动。「包成员＝表行＋目录内容」，逐包特例清零。收集深度为单元子目录一级（D-28形态即包级＋直属子模块）；第三方源码包的模块路径本就支持任意深度（手册3.9.1，`gfx/color/deep.n`三级钉测试），更深嵌套出现时把该arm的glob改递归即可，且两份新鲜度镜像（`tools/gate_freshness.py`与runner）的单段通配同须改多段——收集工具的三处同步扩展点，不是语言限制，消费侧零改动 |
| 打包布局决策表（`CMakeLists.txt:294-308`） | 保留：`NLANG_STDLIB_DOMAINS`＋每域单元清单是打包归属的决策登记（spec D4——`concurrent`包收`concurrent.n`/`thread.n`两单元不可机械推导），一行一决策 | 要消灭的是按包重复的glob/拷贝/nproj特殊分支，不是决策本身；决策表＋通用arm后，新增多级包＝加一行表，或给既有单元加目录（零改表） |
| `tools/gate_freshness.py:155` | `STDLIB_SOURCE_PATTERNS`改`("stdlib/*.n", "stdlib/*/*.n")`，注释同步改写 | `glob.glob`单段通配恰好覆盖任意单元子目录，杜绝逐包补pattern |
| `tests/e2e/run_e2e_tests.py:331`＋`tests/e2e/test_runner_package_guard.py` | runner的`_fail_on_stale_tools`源模式同改成通用通配，配套守卫测试的web夹具随之通用化（三.五已核实runner与守卫测试两处） | 与`gate_freshness.py`三处必须同批改：三处是同一镜像的三份拷贝，漏改任一处都会让新子目录源码静默逃过过期判定 |
| `tools/test_families.txt` | 仿web先例（:93）补一行`family stdlib_http src stdlib/http/*.n` | 族登记显式是设计，src glob机制已有 |
| `tools/debug_assert_smoke.sh:68-72`、`tools/gate_freshness_test.py:219`、`tests/test_vm/test_ncu_package.cpp`、`kStdlibSymbolPin`数值、IDE | 无需改动 | 三.五已逐处核实（前者本就逐nproj通用；总数pin移声明不增删；守卫自测夹具以`stdlib/web/static.n`驱动判定，新pattern`stdlib/*/*.n`同级命中——点名登记防误判其需改或误红） |
| `tests/test_langservice/test_symbol_index.cpp:125-155` | `Packages()`位置pin的`namespaces[2]`期望值`"http"`改`"http.client"`，其余12位与计数不动；同文件`TestLoadsRealStdLib`的分包账目注释把`http 6`一段改记为`http.client 6` | `Packages()`按自由函数面列包名，自由函数面随client整体下沉（三.五）；跑测钉死实际形态再改值。该文件自陈「A surface change updates the constant AND the breakdown comment」，账目注释与pin值属同一次改动 |
| `tests/test_vm/test_stdlib_layout.cpp:65-80` | `ExpectedMembers`的`if (domain == "web")`臂改成逐单元推导（每单元＋其同名目录里每枚`.n`对应的点分子模块），并以「非web单元目录」夹具用例先钉红再通用化 | 按包名点名的第四处硬编码（计划阶段实测发现，本轮补入）：拆后`http.npkg`多出`http.client`成员，特例不认它就报「unexpected member」；改成目录驱动后内建与第三方多级包的成员核对同形，且不再随下次拆分再红 |
| 第三方库路径 | 无需改动，本版验收钉住两实例 | 多级包机制已交付并被钉死（三.五末段）：用户`.nproj`成员表写相对子目录路径、`ncc build -p`打包、消费方任意深度点分解析——本版CMake通用化补上的是「内建stdlib也走这条通用路」，两实例同形即第三方便利性的证明 |

### D-7 拆点分析脚本进`tools/stdlib_module_graph.py`

原型为本版实测脚本`temp/http_ref_matrix.py`（产出三.三矩阵）。提升两点：输入参数化（文件或目录，供regex.n/web.n复用）；顶层class/func区间自动解析（不写死行号）。定位是拆分验收的核对工具与语料外文档证据，D-1的形态裁决仍以D-28为准，脚本只提供「拆点是否顺从import DAG」的实测数据。

### D-8 文档面同步清单（完成定义）

手册23-http中英（示例import行zh:25/:130/:265、自由函数拼写zh:42/:339-344、HttpClient用法zh:167/:275-279/:313，EN侧对应行位随版核对、新增「模块归属」小节）、27-web.md中英对http的交叉引用核对（zh:36围栏逐字重现`examples/web_hello.n`、zh:498围栏对应`examples/web_upload.n`，两围栏的`import http;`在zh:36/:498、客户端名使用行在zh:106/:521的`http.request`，与示例源文件同批修改——载体配对，九）、D-9新诊断文案属手册同步五类中的「诊断文案」判定类（手册若引用该处理由句则同批改）、`tests/e2e/stdlib_web_qualified_names.n`头注释与`tests/e2e/manifest.txt:2707`的「flat library package」文字改写、3.9.4包清单表中英（`docs/user_manual/{zh,en}/specification/03-program-structure/packages.md`zh:131-145/en:295-311区：`http.npkg`行补`http.client`；同表`web.npkg`行今日仍只列`web`系web拆分遗留的清单漂移，按「中级以下当版修复」一并补三枚子模块，库单元计数句zh:129/en:294随之从十四改十八）、`docs/dev/stdlib_public_surface.md`模块归属列**与其段落判定句**（拆表后`## http.n`段的
「Verdict: all 17 top-level declarations public」(:92)须按段各自判定为10与新段的7（实测现表17行
＝11枚类含`HttpClient`＋6枚自由函数，下沉7枚后`## http.n`余10枚），行数自检不含
这句）、CHANGELOG、VERSION、SYNC_BASELINE。

计划阶段实测补入四处包列举句（都属web拆分就已失实、拆后更失实的清单面，按「中级以下当版修复」并入本批）：`docs/user_manual/{zh,en}/cli-tools/ncc.md`「标准库的十三个包…以及各自只含同名模块的…」句（zh:42/en:64-73，`web.npkg`早已非单模块、拆后`http.npkg`亦然）、`docs/user_manual/{zh,en}/getting-started/install-layout.md`的`stdlib\`布局句（zh:13/en:15，从此另有子目录源码）、`docs/user_manual/{zh,en}/specification/library/11-conventions.md`§11.1的包列举句（zh:7/en:5，补一句两包各带自己的点分子模块）、`README.md`/`README.zh-CN.md`的标准库段（en:225-227/zh:207-208把源码形态写成`stdlib/*.n`，实测`stdlib/web/`三枚子模块早已在该glob之外）。**三种计数语义不同，别互相"对齐"**：清单守卫`tools/nlang-docs/tests/test_manual_inventories.py`的`_stdlib_standard_count()`把`stdlib/*.n`的**顶层**文件名去掉预置的`lang`/`containers`（实测顶层16枚`.n`，拆包不新增顶层文件）＝14枚标准包，其正则只钉「N个(标准)包」/「N (standard) packages」这一**紧邻**形状（实测对守卫点名的八枚清单文件逐文件跑两条正则，恰命中4处，全是「十四个包」形状：`README.md:225`、`README.zh-CN.md:207`与`{zh,en}/specification/library/11-conventions.md:7/:5`），故紧邻形状的「十四个包」类说法受CI钉住；「十三个（领域/库）包」类说法的数字与「包/packages」之间隔着限定语、守卫够不到，数字一律不动的理由只是档案数没变，由实施批的档案行数自检与人工核对兜底；packages.md那句「合计包含十四个库单元」按**成员表条目**计数（现值14＝13枚档案行里`concurrent.npkg`占两枚、其余各一枚，加web三枚子模块与`http.client`＝18），该短语不含「个包」因而不在守卫射程内，正确性由表内条目总数自检兜底；install-layout那句「十四个运行期库单元」同样不在射程，而它已经在web拆分时失实（实测现17枚、拆后18枚），本批改成不数数的说法；同句里的「十三个已编译领域包」也不在射程（数字与「包」之间隔着「已编译领域」，且守卫算的是标准包数14而非档案数13），保留它的理由是档案数没变，由实施批的档案行数自检与人工核对兜底。

### D-9 诊断反查建议：限定名成员缺失点名子模块

前提取证（评审第1轮I-3与第2轮N-1探针，`temp/spec_probe/`实测）：既有工具链的限定名miss分散在三处发射点，都不点名子模块——**函数miss**（迁移旗舰形`http.get(...)`：23枚语料的自由函数腿与手册zh:42/:339-344全是这形）由`src/compiler/builder/ExprResolverInvokeDiag.cpp:239`报`The function "X" does not exist or is not accessible.`，消息连包名都不带；**类型miss**由`ExprResolverQualified.cpp:207`与`ExprResolverTypes.cpp:113`报`Type 'X' is not a member of package 'P'.`。三.一的折叠诊断只在用户**主动写出**点分模块名（`web.form.App`）而未import时触发。因此「旧拼写编译即红、诊断指路迁移」在既有工具链下不成立，本版补上：反查钩子覆盖上述三处限定miss分支，在「包前缀解析成功但成员未找到」时反查`p`的已知子树模块（点分模块归属已在模块表与SymbolIndex中，三.五IDE同源），成员命中时在诊断追加补救句：先点名能真正解析的点分拼写`p.<sub>.<member>`，本TU尚未被import门放行的候选再附import行（函数miss句同时补包名上下文），多模块命中列举候选，零命中保持现有诊断原文。**点分拼写是补救句的主干、import行只是补充**：实测`import p;`只授予包根自有成员、`import p.*;`只把子模块纳入限定拼写的许可范围而不把子模块名并入包前缀（`temp/d9_probe*/`，两种import配`p.<member>`都仍miss），而`p.<sub>.<member>`配`import p.<sub>;`或`import p.*;`实测编译通过（该实测夹具的包根不带同名成员；带同名叶子时类型面的点分拼写另有遮蔽缺口，见D-10，补注文案本身不受影响）——只要求补import的文案在用户照做之后仍然红，等于没指路。补注文案按import门分两栏、每栏再分唯一命中与多命中，共四形（实施与测试都以此为准，不得自行改写措辞）：
未获准import·唯一命中`(note: "%s" is provided by module '%s'; write '%s.%s' and add 'import %s;' (or 'import %s.*');)`、
未获准import·多命中`(note: "%s" is provided by modules %s; write '<module>.%s' and add 'import <module>;' (or 'import %s.*');)`、
已获准import·唯一命中`(note: "%s" is provided by module '%s'; write '%s.%s';)`、
已获准import·多命中`(note: "%s" is provided by modules %s; write '<module>.%s';)`。
唯一命中形按序取成员名、子模块路径、子模块路径与成员名（带import行时再附子模块路径、包路径），多命中形按序取成员名、候选列举与成员名（带import行时再附包路径），其拼写与import都以`<module>`占位代替逐一点名；候选列举按模块路径字典序生成（保证可逐字断言、不随模块表插入序漂移）。两栏不混列：已获准的候选出现在「add 'import …'」句里就是自相矛盾（那条import本就在文件里），而候选全为已获准时不出补注则等于把用户照第一轮建议改完import之后剩下的那条无声miss留给他自己猜，那正是最需要拼写的时刻。措辞照既有同族`MaybeLogPackageHint`的
`(note: "%s" is provided by package '%s'; add 'import %s';)`（`ExprResolverStdLib.cpp:238-239`）对齐，
只把"package"换为"module"，补救子句再按上面的解析事实多出拼写段与通配形；补注本身也是用户可见文案，须由单测**逐字整行**钉住四形，
只断言"含模块名"这类子串不足以钉住措辞与标点形状。范围限定限定名miss：裸名直调（23-http示例`HttpClient cli = HttpClient();`，zh:167/:275-279/:313）的反查须扫全部已import包的子树、易被子模块里的公开内部辅助名巧合命中误导（stdlib无文件级私有、顶层声明一律公开，三.一——真实担忧如`web`的`FuncMiddleware`类辅助名撞上用户裸名），其miss报既有诊断、按手册模块归属说明迁移（2.2的承诺面即按此边界写）。改动仅诊断文案——语言面、模块格式与ABI零改动，与2.2边界一致；诊断措辞实施时按「理由句复用诊断不变片段」既有纪律定稿。防误伤钉位：函数miss消息在既有测试与手册里逐字钉住逾十处（`tests/e2e/err_refbind_return_method_value.txt`整行对拍、`manifest.txt`三处、`test_module_import.cpp`六处、`test_threads.cpp`、`interface_private_member.n`、手册`class.md`），这些场景全是零命中或非包限定调用——补包名只许发生在「包前缀解析成功且子树命中」分支，不得无条件追加，验收9的零命中反向用例兜底。当版修复的理由：「移7枚名而编译器不动」的迁移体验要靠这条指路才自解释（中级以下问题当版修复），且D-29已有「诊断点名补救import」的折叠诊断先例，成本限于三处miss分支＋同包子树扫描。

### D-10 D-9实施期实测出的可达性边界与遗留缺口

D-9实施时按「补注指的路必须真能走」这条标准实测了两面的可达性，实测件`temp/d9_probe10/`、`temp/d9_probe11/`、`temp/d9_probe12/`、`temp/d9_probe13/`与`temp/d9_names.txt`。裁决记录在此，不改D-9的四形文案。

- **候选只列可公开获准的声明**（已实现并逐字钉位）：私有成员补上import也拿不到，点名它就是把用户往编译错误里再引一次；因此反查的候选过滤按公开性把关，钉位`qualifiedPrivateTypeMissInSubmoduleStaysSilent`、`qualifiedPrivateFuncMissInPackageTableStaysSilent`与公开的对照臂`qualifiedPublicTypeMissInSubmoduleStillAdvised`、`qualifiedPublicFuncMissInPackageTableStillAdvised`（四张类型表与函数面各一枚）。
- **包根占用同名叶子时，子模块的类型绑不上**（本版新发现的缺陷，非D-9引入）：`temp/d9_probe10/`A/B、`temp/d9_probe11/`F/G/I与`temp/d9_probe12/`K实测——包根与子模块（或两个兄弟包）声明同一枚顶层类型名时，产物成员表里那行点分类型在册（ndisasm对拍`pa.Shared`与`pa.inner.Shared`并存），消费者写`p.<sub>.<Type>`却报`Type 'X' is not a member of package 'p.<sub>'.`，同一TU里先解析的那枚能绑、后一枚丢；class/struct/enum/interface四表同病，自由函数面按点分表键解析故不受影响（`temp/d9_probe10/`D、`temp/d9_probe12/`N实测rc=0），源面（导入路径上放`.n`源码）也不受影响（`temp/d9_probe11/`H实测rc=0）。根因在消费者侧桩重建：`CompiledModuleNodeBuilder`的类型桩循环按**叶子名**跳过导入桩（`nameExistsInRoot`，站点注释`//R10-1`——每个产物镜像都带内建类，不跳过就撞上`DuplicateFieldChecker`），而`ModuleRegistry::FindModuleType`只在根作用域内按属主筛成员，桩被跳过就永远查不到。stdlib零暴露：实测`stdlib/`全部`.n`的64枚顶层类型名无一枚跨模块共享，缺口只打到第三方多级包。
  **裁决**：本版不改类型名解析语义，D-9的候选过滤也不加「建议的拼写能否绑」这条抑制条件——理由是该形态下根作用域那枚同名件本就不可绑（私有，或被遮蔽），miss自己又点不出任何候选，不点名子模块就把D-9要消灭的那条无声miss又放回去——点名它给出的是「唯一可指的信息」，不是「照写就能编过」的保证：遮蔽形态下那枚公开同名件同样绑不上，代价见本条末句；缺陷以`qualifiedSubModuleTypeShadowedByRootNamesakeStaysUnreachableToday`钉位（含控制臂：根未遮蔽的同名件用点分拼写可绑），根治登记`docs/roadmap.md`远期「标准库大文件改多模块包」条目的第四笔代价。代价：同名遮蔽形态下补注给出的点分拼写在根治落地前编译不过（那条miss自己不点名候选，不会给出第二个错候选）。两条根治路线与各自的待裁决问题一并登记：允许根作用域并列同叶子名（须裁裸名遮蔽规则并放宽`DuplicateFieldChecker`），或把外部类型移出根作用域、按模块建索引（`ModuleRegistry::HolderFor`是先例）并证明detached类型桩在声明与codegen全链可用。
- **四处同源遗留**（各按实测登记，不进本版范围）：
  1. 源面只对自由函数出注——`SymbolIndex`只索引文件级自由函数声明，源面上的类型miss既无反查也无反查可依据的索引（`temp/d9_probe11/`H/h_prefix实测无补注，而产物面F/prefix、G/prefix都有）。两面同形要把类型声明也索引进langservice，属IDE同源面的独立改造。
     同一处索引还只认**签名行本身即以`;`或`{`收尾**的写法：`kDecl`（`src/langservice/SymbolIndex.cpp:203-204`）按整行匹配，参数表与名字都必须在同一行内闭合，因此体压在同一行的紧凑写法与把`{`放到下一行的写法都不入索引，参数表折行的写法同理；实测同一子模块的三枚同形辅助函数（`temp/t6_r5/s1/`，逐腿诊断见`temp/t6_r5_shapes_report.txt`），只有多行体形出注，紧凑一行形与换行`{`形只剩裸miss。stdlib源全部是标准多行形，故本缺口只影响第三方与用户代码的紧凑写法；产物面按成员表反查，不受写法影响。收口方式与上一句同源（索引改走真正的解析器），登记在同一改造里。
  2. 类与枚举的成员miss不出注——字段/枚举成员miss走`ExprResolverTypes.cpp:195-197`那条发射点，报`Cannot resolve the field: X.`后只接`MaybeLogPackageHint`与`MaybeLogVisibilityHint`，没有子模块补注。理由是这条反查的候选查找只面向**模块级**成员（源面索引文件级自由函数声明，产物面按`<module>.<member>`键查成员表），限定符是类名或枚举名时根本没有模块级候选可点名：实测`http.HttpHeaders.nope`与`json.JsonKind.Nope`都只报裸miss，而同形限定下的类型miss`http.HttpClient`照常出注（`temp/t6_r5/`四腿，`temp/t6_r5_report.txt`）。把成员级候选也纳入反查要另建一张按属主组织的成员表，属IDE同源面的同一改造。附带实测一例边界：`http.HttpHeaders.get`（叶子名`get`恰是子模块`http.client`的自由函数）报的是`bound method reference "get" requires an expected function type.`——类限定的`X.m`先按成员引用折叠，压根不走到miss分支，因而也不出注。
  3. 产物面的泛型类对反查不可见——`temp/d9_probe13/`P/Q同形对照：非泛型类的行按点分键入表（`gq.inner.Plain`）因而出注，泛型类的行按裸名入表（`Box`）因而零命中。它落在v0.13.14条6）「TypeDesc无用户泛型实例化编码」的同一段线上，与该版一并收口。
  4. 接口桩行泄漏——`VmBackend::RegisterForeignInterfacePlaceholders`（`src/compiler/codegen/RegisterInterfaces.cpp:205-216`）把导入单元的接口行也登记进消费者，接口桩循环是五张表里唯一没有「自有区段」切口的臂（`CompiledModule`有functionImports/structImports/classImports/enumImports而无接口对应项），于是接口名按包前缀也能绑、私有接口也不例外，钉位`packageQualifiedSubModuleInterfaceBindsLeakilyToday`（该钉位翻成「miss＋补注」形的开关就是线格式补上接口import计数，与v0.13.14条6）的接口线格式表同源）。

## 六、目标形态

| 模块 | 路径 | 内容 | 约行数 | 用户import |
|---|---|---|---|---|
| 包级`http` | `stdlib/http.n` | 核心SCC七类＋HttpException/HttpHeaders/HttpDate | ~2080 | `import http;`（拼写全部不变） |
| 子模块`http.client` | `stdlib/http/client.n` | HttpClient＋defaultClient/get/post/put/del/request | ~375 | `import http.client;`（新增）或`import http.*;` |

- 打包：`http.nproj`成员表由1项变2项（`http.n`＋`http/client.n`），`http.npkg`新增点分路径成员`http/client.n`——通道已由web拆分验证（npkg点分成员与提取，v0.13.12）。
- 数据流：用户代码→`http.client`（请求装配、连接池调度、重定向与超时）→`http`（消息构造、线格式解析与加固、连接状态机、服务器）。web线→仅`http`（三.四），层间单向。

## 七、影响面清单

- 源码：`stdlib/http.n`（删客户端段）、`stdlib/http/client.n`（新）；
- 构建：`CMakeLists.txt`（D-6通用化）；
- 工具与门禁：`tools/gate_freshness.py`、`tools/test_families.txt`、`tools/stdlib_module_graph.py`（新）、`tests/e2e/run_e2e_tests.py`＋`tests/e2e/test_runner_package_guard.py`（陈旧包守卫模式通用化，D-6）；
- 编译器：限定名miss诊断反查建议，覆盖三处发射点（函数miss`ExprResolverInvokeDiag.cpp:239`、类型miss`ExprResolverQualified.cpp:207`/`ExprResolverTypes.cpp:113`，D-9），配套单测用例；
- 语料与示例：e2e三十四枚＋examples五枚＋perf模板一枚（按引用名单逐个定，缺import即红可兜底）、`tests/test_compiler/test_module_import.cpp`夹具核对、`tests/e2e/stdlib_web_qualified_names.n`（头注释）＋`tests/e2e/manifest.txt:2707`（描述行）、`tests/test_langservice/test_symbol_index.cpp`（`Packages()`位置pin）；
- 文档：手册23-http中英、27-web交叉核、3.9.4包清单表中英、library-mechanism核、`docs/dev/stdlib_public_surface.md`、`docs/roadmap.md`、`CHANGELOG.md`、`VERSION`、`docs/user_manual/SYNC_BASELINE`。

## 八、验收标准

1. 全新configure＋构建树：`http.nproj`两成员、`http.npkg`含`http/client.n`；web包制品与拆分前**在同一棵构型树内**逐字节对拍不变（D-6通用化行为保持——成员表按「单元在前、子模块随后」既有次序生成，防成员序漂移假报）。跨构型树不作逐字节要求，因为它恒不成立：每枚`.ncu`映像内嵌各参与编译源文件的绝对路径，成员行的校验和按FNV-1a覆盖该路径（`src/core/NcuPackageWriter.cpp:22`），换一棵树取值即变；跨树的判据定为成员级对拍——逐个成员比对模块路径、解压后的载荷字节与逐字节比较语义；
2. 内建与第三方同形（用户裁定的验收面）：`CMakeLists.txt`标准库打包段不再按包名点名（web三处特例分支为零，打包面只剩布局决策表＋通用单元目录arm）；第三方多级包既有钉测试全绿作回归（`test_thirdparty.cpp`三级场景、`proj_name_visibility`）；
3. e2e：`stdlib_http`族全绿（选例含stdlib_http_/stdlib_web_/http_三组）；漏改import的文件编译红且诊断指路；
4. 单测：library_index/langservice/library_source/stdlib_tests/ncu_package五族绿；`kStdlibSymbolPin`=340不动，若动先钉增删来由；`test_symbol_index`的`Packages()`位置pin按实测形态更新（`namespaces[2]`→`"http.client"`，计数与其余位不动）；
5. 门禁分层：子任务收尾跑T0影响映射的Debug层；stdlib属预置包变更，IDE树全量ctest随版本收尾批次；仅超时/文档类失败按既有裁定单测重跑；
6. 文档五腿绿；`tools/manual_sync_check.py`漂移清零（本版编辑含标准库面判定）；
7. `tools/stdlib_module_graph.py`对`stdlib/http.n`复现三.三矩阵（工具自证），对`stdlib/regex.n`产出下一拆点的引用分析（通用性自证）；
8. 手册与示例围栏代码经docs管线编译运行通过（build腿自带）；
9. D-9诊断：编译器单测先红后绿，覆盖全部三处发射点——限定函数miss（旗舰形`http.get(...)`，诊断含补出的包名）、限定类型miss（`HttpClient`）在子树命中时点名成员所在子模块的点分拼写，并按import门决定那句带不带import补救行（未获准时拼写与import都在、已获准时只剩拼写），四形各有逐字用例；多命中候选按模块路径字典序列举；子树零命中时三处诊断保持原文（反向用例防建议泛化误报）。

## 九、风险与对策

- **陈旧npkg假红/假绿**：ncc从exe目录上行发现stdlib，改stdlib源后复跑语料前须重打该树stdlib.npkg（既有配方）；本版不动native，无exe重链需求。
- **import迁移漏改**：实施按计划列全引用7名的文件清单；编译诊断是兜底闸（限定miss由D-9反查建议直书点分拼写与所缺的import行）。
- **陈旧判定镜像漏改**：stdlib源新鲜度判定存在三份镜像拷贝（CMake、`gate_freshness.py`、`run_e2e_tests.py`＋其守卫测试），任一漏改都让`http/client.n`过期静默逃逸；D-6表逐处点名，验收1的全新建树与语料复跑共同兜底。
- **通配语义漂移**：`import http.*;`从单模块等价变成两模块并树，`stdlib_web_qualified_names.n`头注释、`tests/e2e/manifest.txt:2707`描述行与手册对应句须同批改——用例本身保持绿，陈旧文字不会报错，只能靠清单核对。
- **载体配对**：27-web.md zh:36围栏逐字重现`examples/web_hello.n`（源文件注释自陈）、zh:498围栏对应`examples/web_upload.n`；两围栏的`import http;`在zh:36/:498、客户端名使用行在zh:106/:521（`http.request`）；手册围栏与示例import行必须同批提交。这条没有自动门禁兜底：T2的`T2-carrier`腿是
`gate_time_check.py check-carrier`的「计时表↔腿命令行」配对，不比对围栏与示例；docs腿只钉围栏
自身可编译可运行，Release e2e只钉示例能跑，两面对同一条漂移各自都绿。因此它靠同批提交这一
纪律保证，而不是靠红了再改。
- **手册围栏漂移**：23-http示例程序经docs管线编译校验，正文与围栏同批修改（手册snippet既有纪律）。
- **符号pin漂移**：340若动，钉明增删符号后才改值，防pin静默失效。

## 十、后续拆分与远期条目处置

- `stdlib/regex.n`（实测2024行）：下一候选，方法=D-1形态＋D-7矩阵实测拆点；
- `stdlib/web.n`（1529行）：包级核已按D-28定型，如需再拆先做web线自身矩阵与分层裁决；
- `docs/roadmap.md`远期条目改写：登记本版裁决与落点，保留regex.n/web.n候选与D-5接口化候选；
- 本拆分过程中新发现的中低级问题当版修复，不推后。

## 修订记录

- 2026-12-01：初稿。勘察与设计一体（互引矩阵实测于`temp/http_ref_matrix.py`，先例引据web_framework_design.md D-28/D-29），待用户评审。
- 2026-12-01（同日，用户指示「尽量不要硬编码，保证第三方库也可以方便的组织自己的多级包结构」）：D-6从「去web特例」升格为「打包零硬编码：内建与第三方多级包同一机制」——web拆包arm一并通用化为「单元目录」收集，布局决策表保留为决策登记，第三方路径核实已在位（三.五末段）并列入验收第2项。
- 2026-12-01（评审第1轮，Critical 0｜Important 3｜Minor 7，逐条实测核验后处置）：新增D-9诊断反查建议（I-3探针实测既有诊断不点名子模块，「诊断指路迁移」原为不实断言）；D-6表与三.五补陈旧包守卫的runner侧镜像`run_e2e_tests.py:331`＋`test_runner_package_guard.py`（I-1）；langservice`Packages()`位置pin从「无需改动」移入影响面并给出期望值改法（I-2，`kStdlibSymbolPin`引用行数同批核准为12）；路径与行号修正（`stdlib_public_surface.md`在`docs/dev/`、`gate_freshness.py:155`、HttpDate引用方为`web/static.n`而非`web.n`）；23-http用户面列按实测标题编号改错（HttpHeaders实为§23.3等，L-2）；`qualified_names.n`从「等价断言须改」修正为「用例保持绿、改头注释与manifest描述行」（L-6）；九补载体配对与镜像漏改两条风险。
- 2026-12-01（评审第2轮，Critical 0｜Important 1｜Minor 2｜Low 4，逐条实测核验后处置）：N-1——D-9发射点从「成员未找到」单点扩为实测的三处限定miss分支（函数miss`ExprResolverInvokeDiag.cpp:239`消息不带包名、类型miss`ExprResolverQualified.cpp:207`/`ExprResolverTypes.cpp:113`），验收9同步钉三形；N-2——「23-http示例一律限定」失实（zh:167/:275-279/:313为裸名直调），D-9范围理由与2.2承诺面按裸形无指路边界改写；N-3——27-web围栏客户端名实位zh:106/:521（`http.request`）补入D-8与九；N-4——pin行数措辞限定`tests/`内；N-5——「逐域」统一为「逐单元」（收集arm按单元、决策表按域，二者粒度不同）；N-6——守卫自测`gate_freshness_test.py:219`列入无需改动行并登记理由；N-7——D-6表注明单元目录一级是收集工具扩展点而非语言限制，`qualified_names.n`头注释锚点修正为:7-9。
- 2026-12-01（评审第3轮，Critical 0｜Important 0｜Minor 0｜Low 4，**判定收敛**）：L-1——锚点:7-9仍差一，被引句跨:7-10，两处改齐；L-2——登记函数miss消息的既有逐字钉位（e2e/单测/手册逾十处），限定「补包名」只发生在包前缀解析成功且子树命中的分支；L-3——深嵌套扩展点补上两份新鲜度镜像的同批同步；L-4——「子模块私有词汇」与三.一「无文件级私有」自斥，改按「公开内部辅助名巧合命中」表述。4条Low均当批落实，spec定稿进入实施计划阶段。
- 2026-12-01（实施计划阶段，计划自审实测出五处spec缺口/落点更正，逐条回写spec）：P-1——D-6补入第四处按包名硬编码`tests/test_vm/test_stdlib_layout.cpp:65-80`（成员表核对仅`domain == "web"`时扫子模块目录；拆后`http.npkg`多出的`http.client`会被判成unexpected member），落地方式为先以「非web单元目录」夹具钉红再改目录驱动；P-2——D-8补入三处包列举句（`cli-tools/ncc.md`中英、`getting-started/install-layout.md`中英、`library/11-conventions.md`中英，前两处web拆分时即已失实）并登记两个计数的不同语义（「十四个包」＝清单守卫按`stdlib/*.n`顶层单元数所钉、「十八个库单元」＝按成员表条目计数且在守卫射程外），防被互相"对齐"改红守卫；P-3——D-9落地形态裁定为「原诊断之后另起一行`(note: …)`补注」，沿用同族`MaybeLogPackageHint`/`MaybeLogModuleHint`机制而非拼接主诊断文案，收益是九段点名的12处逐字钉位即便落在命中分支也不会被改写；P-4——验收5/6的门禁落点更正：手册五腿与IDE树全量ctest同属收口级门禁，由版本收尾的**一次完整T2**承载（T2-lite跳过IDE ctest、ASan单测、plain-Debug e2e与perf窗，用它还得单跑IDE腿，反而更贵；手册五腿两档都跑），子任务侧只跑T0影响映射层加docs快检；P-5——验收3补一条examples直跑腿：`NLANG_E2E_MANIFEST`只换清单、语料根仍钉`tests/e2e`（`run_e2e_tests.py:352-364`），五枚受影响examples搭不上该通道，故拆包任务按runner同款命令各编各跑（退出码与期望串取自`tests/e2e/examples_manifest.txt:42/43/44/55/60`），完整覆盖落在吃两份清单的T2 Release e2e腿；P-6——`test_symbol_index.cpp`的分包账目注释与`kStdlibSymbolPin`按该文件自陈的「constant AND breakdown comment」同批改（`http 6`→`http.client 6`），并入D-6对应行；`tests/test_compiler/test_library_index.cpp`共用同一pin（:36）且有同一段`http 6 (…)`归属说明（:84-86，面归属按文件路径段取自:94-95），三处必须同批，否则留下一句关于归属的假话而无声。
- 2026-12-01（实施计划评审第1轮，Critical 0｜Important 4｜Minor 4｜Low 6，逐条对仓核验后处置）：I-1——RED/GREEN跑ctest前必须重建该测试目标，否则qtest旧二进制里根本没有新用例，「看见红」这步静默退化成`PASS rc=0`（计划Task 4 Step 3/5补`--target module_import_tests`）；I-2——函数miss消息的逐字钉位有一半在e2e面上（`manifest.txt:1866/:2027/:2538`的期望stderr列、`err_refbind_return_method_value.txt:2`整行对拍、`interface_private_member.n:4`自陈依赖同一形态），既不在http语料子清单的过滤器内、`refbind`也不是ctest条目（`-R`打空是rc=0假绿），故计划Task 4另生成含这五枚条目的子清单；I-3——docs的snippet审计把```text围栏引用的诊断逐字比对到`ncc`的实际stderr且吃master树**Release**二进制，Task 4改完编译器后树上的Release ncc仍是旧货，故Task 5先重建`ncc nvm`（npkg目录与配置无关，不必按配置重打包）；I-4——改了编译器变换单元的子任务必须有T0影响映射收尾，手挑条目会把miss路径回归推到收口批（届时按「一批全废重扫」代价更大）；Minor——符号账目的同族文件`test_library_index.cpp`补入D-6与P-6；`stdlib_public_surface.md`的段落判定句补入D-8；「否则载体配对检查红」不实（T2的`T2-carrier`腿钉的是计时表与腿命令行的配对），九段改述为「无门禁兜底、靠同批提交纪律」；计划关注点的步骤锚点（成员序对拍在Step 7不在Step 5、陈旧npkg防护是重建＋npkg名核对而非「哈希核对」、陈旧文字改在Step 6不在Step 8）与「三份镜像都有夹具红」（CMake臂只走绿路）一并修正。Low——`Url.parse`客户端段内为4处（非5处）；完整T2不必带`--docs`（`gate_tier.sh:815`的`t2()`自设`DOCS=1`）；Task 6全新建树的制品对拍改为**本步现取同配置参照**，不跨配置跨任务比哈希。L-6四处写死`import http;`的编译器夹具（`test_module_import.cpp:1115/:1138/:1216/:1241`）实测只用`HttpResponse.reasonPhraseFor`/`HttpParser.MODE_LENGTH`/`HttpBodyReader.READALL_WINDOW`，全留包级`http`，核过记档免复审。
- 2026-12-01（实施计划评审第1轮落实后的自复核，实测出三处计划缺陷，逐条回改计划）：S-1——Task 2的承诺面缺口：关注点2写着「Task 2 Step 7核对建树内单元拷贝确实存在」，而Step 7原文只比npkg哈希，Step 1也没留`.nproj`副本（「与改前逐字节相同」没有比对基线可用）。补Step 1带走13枚`.nproj`副本、Step 7加两条核对——`cmp`逐枚比nproj（实测无DIFF行即成员表与成员序未漂），以及按`stdlib/*/*.n`清单核对建树里对应拷贝在册（实测3枚：`web/form.n`、`web/sse.n`、`web/static.n`；nproj的`<File path="web/form.n"/>`按nproj所在目录解析，见`src/tools/ncc/ProjectFile.cpp:37,62`，故缺拷贝＝打包器在打包步就地报错，这一步把归属定位到拷贝臂本身；Task 3拆完再跑应变4枚）。S-2——两枚派生e2e子清单生成器（计划Task 3 Step 8、Task 4 Step 5）用`if l and not l.startswith('#')`筛行，而`tests/e2e/manifest.txt`里有8行空行，空行的`l.split()[0]`抛`IndexError`（实测复现，两枚生成器同病）；改成runner自己的读法（`run_e2e_tests.py:889-896`的清单读法：逐行`strip()`后跳过空行与`#`注释行，
条目行按`split(None, 2)`取列；:411-415那段属`parse_env_gates`，不是清单读法）。S-3——生成器写出未指定`newline`，工作树的`manifest.txt`是CRLF，写出文件行尾带`\r`，计划那条锚定`grep -c "^name$"`自检恒为0（假红）；补`newline='\n'`并把两处的期望值写成实测数（Task 3子清单34条＝`stdlib_http_*`17＋`stdlib_web_*`17，清单里无`http_`前缀条目；Task 4子清单39条＝那34条＋五枚逐字钉位）。
- 2026-12-01（实施计划评审第2轮，Critical 1｜Important 2｜Minor 5｜Info 1，报告落盘`temp/plan_review_r2.md`，逐条对仓实测后处置；语料自检那条在该评审的回报正文里编作C-2/I-3，三.四的消费者条目即按该编号引用）：C-1——Task 4的RED/GREEN与T0收尾腿指向`build-dev`，而qtest族两枚条目（`module_import_tests`/`import_parse_tests`）只在IDE树注册：实测master构型（`NLANG_BUILD_IDE=OFF`）`ctest --show-only -C Debug`在册167条、IDE构型201条，差的34条全是IDE专用且含这两族；该构型下`--target module_import_tests`在VS生成器直接报工程文件不存在、`&&`短路使ctest根本不跑，即便强跑`-R "module_import"`也是零匹配、rc=0，「四条新用例均红」与`GATE d9_red: PASS`一个不可观察、一个恒真。改：涉及这两族的构建与ctest腿一律指`F:/nlang-builds/dev/build-ide`并带`-C Debug`（Task 2 Step 8的`import_parse`一支同源换树，即I-2；Task 4 Step 3/5/7同步），并写成全局约束一句；「T0保守回退只吃`--master-tree`，故不构成这两族兜底」同批登记（计划补记第4条，与`docs/dev/gate_timing_design.md:345`已登记的Qt族映射盲区同源）。I-1——Task 3 Step 4「改后用同一正则重扫并与迁移前清单对拍、diff为空」在成功迁移上必红：实测该正则迁移前恰命中23枚，改写生效后有11枚（`examples/web_hello.n`、`examples/web_upload.n`与九枚`stdlib_web_*`）不再含任何被匹配token，diff恒缺11行；根因是改写规则只覆盖调用形`http.<名>(`而漏了限定类名形`http.HttpClient`（实测唯二文件三处）。改：规则补类型形改写、重扫正则加`http.client.`形态，两枚模拟脚本`temp/i3_recheck_sim.py`／`temp/i3_recheck_sim2.py`实测掉出数从11枚归零且反向漏改仍能报出；三.四补「限定类名同样是消费者」条目并写明自检正则须两形齐含。M-1——Task 4 Step 3期望码rc=4错，ctest条目失败的判决码是8（`gate.sh`原样转发被验命令退出码），改rc=8。M-2——公开面拆表行数自检差一：实测`docs/dev/stdlib_public_surface.md`的http表17行＝11枚类＋6枚自由函数，本版下沉的7名正是`HttpClient`加那6枚函数，故拆后为10＋7，判定句改「all 10 …」＋新段「all 7 …」。M-3——Task 2 Step 7无端把`http.npkg`剔出哈希对拍：该刻拆包未发生、ncc未动，其输入一字未变，等式对它同样成立；改回13枚全比（实测`build-dev/stdlib/`下13枚npkg与13枚nproj齐备，nproj侧由`cmp`逐枚对拍）。M-4——全局`temp/`纪律「每任务收尾即删」与跨任务工件（`temp/client_name_users.txt`、`temp/pkg_baseline/`）互斥，补「被后续步骤点名的工件在其最后消费者之后才可删」。M-5——runner清单读法的行号锚点落在`parse_env_gates`（`run_e2e_tests.py:411-415`），改钉:889-896。N-1——零匹配退出码经本机复跑钉死：`ctest --test-dir build-dev -C Debug -R "test_stabilize_copy"`实测零条匹配、打印「No tests were found!!!」、rc=0，计划的「实测为准」括注落实为该实测值；评审建议的「每条ctest腿`--show-only`计数为0即判红」守卫本版不做（每腿须自带条目全集与所在树，同一族在不同树在册状态不同，属门禁工具链通用改造），以「换树＋点名条目＋实测该条目在该树在册」三件套替代并登记为门禁线既有待办（补记第7条）。本轮落实后的自复核另实测出三处评审未覆盖的计划缺陷：一是`tools/test_impact.py`的`tests/**`臂把exe目标名当ctest条目名输出（实测`tests/test_vm/test_stabilize_copy.cpp`出`unit test_stabilize_copy`且rc=0即「已映射」，不走rc=3的全量回退；`--show-only -R "test_stabilize_copy"`实测0条、剥前缀`-R "stabilize_copy"`1条），只改测试文件的T0轮单测腿因此选空、ctest零匹配rc=0、判决行仍`PASS`＝红被静默吞掉，而Task 4/Task 6的T0腿正依赖它，故新增Task 2 Step 9先以`tools/test_impact_test.py`打红（`GATE test_impact_selftest: FAIL (1)`）再改按剥`test_`前缀的条目名核心（实测无一条条目以`test_`开头，而`stdlib_layout`不带`_tests`后缀、补后缀会打空）；二是D-8漏列第四处包列举句`README.md:226`／`README.zh-CN.md:208`的源码形态句`stdlib/*.n`；三是`install-layout.md`的「十四个运行期库单元」在web拆分时就已失实（实测运行期库单元现17枚、拆后18枚），它与清单守卫射程内的「十四个包」是两种语义，前者改成不带具体数目的说法、后者数字不动（补记第8条）。
- 2026-12-01（实施计划评审第3轮，Critical 1｜Important 1｜Minor 2｜Low 2；报告只经回报正文送达、未落盘`temp/`，下列编号按该正文，逐条对仓实测后处置）：C-1（称本工作树缺计划点名的web专用收集与新鲜度站点）——驳回，四处实测俱在且正是D-6要改的对象：`CMakeLists.txt:289`的`file(GLOB NLANG_STDLIB_WEB_SOURCES CONFIGURE_DEPENDS …)`与:320的拷贝臂、:324/:344的两处nproj臂、`tools/gate_freshness.py:155`的`STDLIB_SOURCE_PATTERNS = ("stdlib/*.n", "stdlib/web/*.n")`、`tests/e2e/run_e2e_tests.py:331`的同款成对模式、`tests/test_vm/test_stdlib_layout.cpp:65-80`的`if (domain == "web")`成员推导臂。M-1（称npkg与nproj数目不等、「13枚全比」必红）——驳回，实测`build-dev/stdlib/`下13枚npkg与13枚nproj齐备。L-1（称e2e腿会被runner的陈旧exe守卫先拦掉、顺序未定）——驳回，计划已把守卫所需的删净重建排在语料复跑之前，全局约束的native改动条与Task 4的Files段都自陈了该因果（`run_e2e_tests.py:266`的`_fail_on_stale_tools`）。L-2（称计划断言examples清单为105条）——驳回，全文无此数目，唯一的「105」是源码锚点`ExprResolverTypes.cpp:105-118`，而`tests/e2e/examples_manifest.txt`实测60行。M-2——报告到达前本轮改稿已覆盖同一事实，核对确认无需再改。I-1——成立并已落实：D-9新增的两条补注文案是用户可见文案，计划此前只写「含义相符」而未钉逐字文本，等于把措辞留给实现者；Task 4 Step 2的四条用例改为**逐字整行**对拍两条补注（唯一命中形带模块路径，多命中形按模块路径字典序列举候选，否则该用例flaky），措辞与同族`ExprResolverStdLib.cpp:238-239`的既有补注对齐，D-9同步写死两形文案与参数序。顺带纠正本spec自身的一处失实归因：原文称九段有「12处逐字钉位」，实测12是`kStdlibSymbolPin`的引用行数（三.五），而miss文案的逐字钉位是函数形13处／6枚文件、类型形8处／5枚文件，两形计数已按实测写进计划补记第1条。本轮唯一成立项已落实、其余五条经实测驳回；按「中级以上须循环到零新发现」续开第4轮。
- 2026-12-01（实施计划评审第4轮，Critical 0｜Important 1｜Minor 2｜Info 1，报告落盘`temp/plan_review_r4.md`；四条经本会话独立实测**全部成立**、无驳回项，逐条落实）：发现2（Important）——Task 3 Step 8与Task 4 Step 5的e2e命令把仓根相对的exe路径当runner位置参数，本机实测`subprocess.run(['build-dev/src/tools/ncc/Debug/ncc.exe', …])`直接`FileNotFoundError: [WinError 2] 系统找不到指定的文件`，改绝对正斜杠路径即`rc=0`：runner不abspath（`run_e2e_tests.py:758`直取`args[0]`，全文件仅`:98`与`:360`两处abspath），且`:1204-1206`的编译步把cwd换到该条目输出目录，而陈旧工具守卫的`os.path.isfile`按进程cwd（仓根）解析相对路径、照样放行，故症状是子清单逐条编译失败而非一次拒绝。两处的三枚exe参数改绝对正斜杠路径并就地写明理由与实测值；同时记明`tools/gate_tier.sh:131-154`的`abs_tree`早已根治同一形态（其注释`:131-137`就是「相对树交给runner按`tests/e2e`解析、腿读成rc=2」的教训），故`gate_tier`各e2e腿与计划所有`--master-tree build-dev`写法无恙，Task 3那段由bash在仓根直接执行的Release示例循环同样不必改。发现1（Minor）——install-layout的「十三个已编译领域包」、README的「thirteen domain packages」/「十三个领域包」与packages.md的「十三个库包」被写成「清单守卫钉住」，实测守卫两条正则只认「N个(标准)包」/「N (standard) packages」这一**紧邻**形状，对守卫点名的八枚清单文件恰命中4处（`README.md:225`、`README.zh-CN.md:207`、`{zh,en}/specification/library/11-conventions.md:7/:5`）、全是「十四个包」形状，十三系各句因数字与「包/packages」之间隔着限定语而0命中；且`_stdlib_standard_count()`返回的是**标准包数14**（顶层16枚`.n`去预置`lang`/`containers`），不是D-8与Task 5 Step 4括号所说的「档案数13」。计划四处与spec D-8同句一并改述：紧邻形受CI钉住，隔限定语形够不到守卫、其保持原数的理由只是档案数没变，由实施批的档案行数自检与人工核对兜底。发现3（Minor）——全局约束第3条把陈旧工具守卫锚成`run_e2e_tests.py:315-364`，实测守卫本体在`:266`的`_fail_on_stale_tools`（扫描段`:285-300`、报错rc=2），`:315-349`是nproj在场检查、`:352-364`是`_manifest_configs`，锚点改`:266-300`。发现4（Info）——「`--docs`是给T0/T1手工加腿用的」半句失实：`docs_legs`只被`t1`/`t2`/`t2_lite`调用（`gate_tier.sh:812/:867/:905`），`t0`全程不调用，T0传`--docs`被静默吞掉（该失配已在`docs/dev/gate_timing_design.md:346`登记），改成「只对t1/t2/t2_lite生效，T0加了会被吞」。本轮存在Important级发现，按「中级以上须循环到零新发现」续开第5轮。
- 2026-12-01（实施计划评审第5轮，Critical 0｜Important 1｜Minor 3，报告落盘`temp/plan_review_r5.md`；四条经本会话独立实测**全部成立**、无驳回项，逐条落实）：I-1——Task 3 Step 4第二步的「只用裸名的文件补`import http.client;`」这条规则与实测的import语义冲突，也与该步自己的Expected=23冲突：父import不授予子模块限定名，实测`import web;`配`web.static.StaticFiles(".")`报`Error: Module 'web.static' is not imported. Add 'import web.static;' at the top of this file before using type 'StaticFiles'.`、rc=1（探针`temp/r5_p2_parent_import_child_qual.n`，本机`build-dev`的Debug ncc），反向亦成立（`import web.static;`配`web.hexEncode(raw)`报`Error: Package 'web' is not imported.`，探针`temp/r5_p3_child_import_parent_qual.n`）；按那条错规则，23枚客户端名使用者中只用限定形的10枚（`examples/web_hello.n`、`examples/web_upload.n`与stdlib_web_的form_urlencoded、middleware_styles、multipart_roundtrip、routes_matrix、session_basic、sse_frames、static_files、upload_e2e）拿不到import、e2e逐枚编译红，自检计数也只能得13（实测23枚分形＝裸名10枚＋限定13枚）。规则改成「23枚每一枚都在既有`import http;`之后补一条」，且`import http;`一枚都不删（实测23枚今天都恰有一条，且迁完23/23仍用到包级名）。M-1——Task 3 Step 5的文档围栏由「替换」改「插入」：zh:36/en:71那段是`examples/web_hello.n`的逐字镜像，示例同时用到包级名（:68的`HttpServer`、:70的`HttpResponse`）与客户端名，替换掉`import http;`会让围栏既编不过又失逐字复现性。M-2——`--docs`那句在第4轮登记为已修而**实际未落盘**（本轮grep到旧文原样还在），本轮真落：`docs_legs()`只被`gate_tier.sh:812/:867/:905`调用、`t0()`体内计数0。M-3——「工作树的`manifest.txt`是CRLF」失实：实测该文件纯LF、`\r`计数0；子清单带`\r`的真因是Windows上Python文本模式**写出**默认译`\n`（实测默认写=`b'a\r\nb\r\n'`，带`newline='\n'`才得`b'a\nb\n'`），两处归因已改写。本轮另自查出一处评审未覆盖的自检缺陷：Task 5 Step 3那条「`grep -c '^| '`逐表数」的packages.md自检永远凑不出18（按行计数，标题行与`| --- | --- |`分隔行都命中，实测zh整文件19行＝包清单表15行＋第二张表4行，成员挤在单元格行内测不出来），换成按「第二列含`.npkg`」限定档案行、按行内反引号对数计成员的awk配方，实测拆前中英各`archive_rows=13, member_entries=14`、拆后应为13/18。本轮存在Important级发现，按「中级以上须循环到零新发现」续开第6轮。
- 2026-12-01（实施计划评审第6轮，Critical 0｜Important 1｜Minor 1，报告只经回报正文送达、未落盘`temp/`；两条经本会话独立实测**全部驳回**）：I-1（称Task 3 Step 8的`.nproj`路径清单不存在、消费者普查与12枚对不上）——驳回：Task 3 Step 8（语料实跑）通篇没有`.nproj`路径清单，它自己的两个数恰好实测对上——子清单34条＝`stdlib_http_*`17＋`stdlib_web_*`17（逐条计数），五枚示例的退出码与期望串锚点`tests/e2e/examples_manifest.txt:42/43/44/55/60`逐字命中（`http_hello 0 ok`、`http_conc_bench 0 done`、`http_sse 0 stopped`、`web_hello 0 ok`、`web_upload 0 ok`）；计划里全部`.nproj`提法（`:207`/`:317`/`:459`/`:966`）指的都是**建树制品**，而建树确有13枚（`ls build-dev/stdlib/*.nproj | wc -l`＝13，mtime与该批`.npkg`同为最近一次构包时刻）。M-1（称清单守卫的英文正则0命中、并漏登记`library/23-http.md:5`站点）——驳回：直接import守卫模块、用**它自己编译出的两条正则**跑**它自己点名的8枚`CLAIM_FILES`，实测恰4处＝中文版2＋英文版2（`README.md:225`「standard fourteen packages」、`README.zh-CN.md:207`「十四个包」、`library/11-conventions.md:5`「fourteen packages」与`:7`「十四个包」），与计划既有四处归属和「恰命中4处」完全一致；`library/23-http.md`不在`CLAIM_FILES`里、页内也无该形状的句子（实测该页无「十四个」字样）。该轮前提来自我派单正文里未经实测的断言（我写了「实测13枚`.nproj`全含`import http;`」，实测0枚含——`.nproj`是`CMakeLists.txt:336-350`生成的XML源文件清单，import只存在于`.n`源码里），派单断言越权充作实测值是本轮与后两轮的共同病根。0项成立，按「中级以上须循环到零新发现」本可收敛，为排除评审一直只对着派单而非计划原文这一偏差，另开第7轮并要求每条发现逐字引用计划原文。
- 2026-12-01（实施计划评审第7轮，Critical 1｜Minor 1（另2条Missing级），报告只经回报正文送达、未落盘`temp/`；成立项0）：C-1（称Task 2 Step 1的nproj census与Step 7的「12枚→13枚」等式皆假绿）——驳回：计划里没有那条census，全文`12枚`只出现在`:966`与`:983`两处、都在讲除`http.npkg`外另12枚产物的哈希对拍；也没有任何「12→13」等式，Step 7本来就是`for f in temp/pkg_baseline/*.nproj`逐枚`cmp`（实测13枚nproj与13枚npkg齐备，见`http.nproj`＝`<File path="http.n"/>`单项、`web.nproj`＝web加三枚子模块四项），13枚包名清单逐字就是计划`:209`那句。M-1（称packages.md成员计数句锚点不存在、两页grep不到`十四`/`fourteen`）——驳回：句子在两处都在，zh:129「这些包合计包含十四个库单元：」与en:294-295「The packages contain fourteen / library units:」，正是计划引用的那两句；该轮用的是「十四个包」/「fourteen packages」这条**受守卫的另一种形状**去grep，而那形状在这两页本就不出现（两页说的是「库单元」不是「包」）。计划的锚点由`en:292-295`收紧为`en:294-295`。Missing级两条（称Task 3漏一枚web语料、`examples/web_upload.n`未进清单）亦驳回：Task 3 Step 4的自检正则实测命中23枚（examples五枚＋e2e18枚），23枚逐枚实测各恰一条`import http;`，`web_upload.n`在其中。顺带把这枚真实边界钉进计划：`tests/e2e/stdlib_web_qualified_names.n:13`用的是`import http.*;`（通配形，不是`import http;`），:19/:30只点`http.HttpParser.MODE_LENGTH`与`http.HttpResponse.reasonPhraseFor(404)`两枚包级名、拆后仍在`http`，故无需改动；它也是十七条`stdlib_web_*`里唯一不带`import http;`的那枚（实测其余16枚各恰一条），「为何十七条web语料只有16枚进23枚清单」到此为止。0项成立。
- 2026-12-01（实施计划评审第8轮，Critical 1｜Minor 1，报告只经回报正文送达、未落盘`temp/`；两条**全部驳回**，计划评审就此收敛）：C-1（称建树只有12枚`.nproj`、ncc早已改产`module_list.json`，故Step 1采集与Step 7对拍空跑）——驳回：`ls build-dev/stdlib/*.nproj | wc -l`＝13（concurrent/fs/gzip/http/io/json/math/net/regex/system/tensor/url/web），mtime与该批`.npkg`同为2026-12-01 11:39；写它们的是**CMake**（`CMakeLists.txt:336-350`正是D-6要通用化的那条nproj拼接臂）而不是ncc，`find build-dev -name module_list.json`零命中。「nproj已被module_list.json取代」在本仓无据。Step 7的逐枚`cmp`恰好就是那条臂的成员表核对，不空跑。M-1（称两枚packages.md表成员条目实测各28行／26枚）——驳回：zh包清单表实为131–145行＝标题1＋分隔1＋档案行13，成员条目14枚（`concurrent.npkg`一行两枚），第二张表自153行起；en同形。故「档案13枚不变、成员14→18」成立，Step 3那条自检配方（限档案行＋按行内反引号对数）就是实测口径。本轮0项成立，且第6/7/8三轮共6条发现经独立实测全部驳回、零确认——共同病根是评审引用的是我派单正文里的转述而非计划原文，逐字引用要求落实后新发现归零。按「中级以上须循环到零新发现」判定计划评审收敛：第5轮四条已落实，其后三轮零确认；剩余的计划面风险改由实施期门禁核（每任务RED/GREEN与逐任务评审真跑工具链，比再派一轮读者更能验命令锚点）。
- 2026-12-01（实施阶段Task 4第三方评审2条Minor＋实施会话独立复核新发现1条Important，逐条实测后处置）：Minor-1（称补注挂在「成员已找到但不可访问」的折叠诊断上会给出不可执行的补救句，建议给发射点传`bDenied`旗标）——**驳回**：补注点名的点分拼写在import到位后即编译通过（`temp/d9_probe*/`实测`q.parts.Gear`配`import q.parts;`与配`import q.*;`都rc=0），折叠分支上这条建议同样可执行，压掉它只是删掉有用信息；Minor-2（称`ImportGateAllows`那半条过滤分支无单测覆盖）——**成立**，补两枚用例（未获准候选与已获准候选各一形），与文案逐字钉位同批。新发现（Important，实施会话按两形探针取证）：**只补import的建议永不落地**——`import p;`与`import p.*;`都不让`p.<member>`解析（实测两形都仍miss、rc=1），能解析的是`p.<sub>.<member>`（rc=0），而旧文案在此状态下要么给出永不生效的import建议、要么在候选全为已获准时干脆不出补注，用户照建议改完import之后只剩一条无声miss。故D-9文案按import门分栏重写为四形：点分拼写成为补救句主干，import行只对尚未获准的候选出现，候选全为已获准时仍出补注、只给拼写；措辞与参数序、2.1与2.2的两句、D-3的旧拼写句、九段兜底闸句与验收9同步改写，实施侧四形各有逐字整行用例（共八条，RED阶段落七条红：零命中那条反向用例断言的是「miss原文在且无补注行」，
补注未实现时两半都成立，故它按设计在RED阶段即绿，作用是在GREEN阶段防误伤）。
- 2026-12-01（实施阶段Task 4收尾复核，第三方评审结论「No Critical and no Important findings」＋2条Minor，另实施会话按可达性实测新增D-10）：**D-10整节新增**，登记三件事——候选过滤按公开性把关的裁决与四枚钉位、同名叶子遮蔽缺陷（根因`nameExistsInRoot`按叶子名跳过导入类型桩、`FindModuleType`只在根作用域按属主筛；四张类型表同病、函数面与源面不受影响、stdlib零暴露）与其裁决（本版不改语义、补注文案不加「建议能否绑」的抑制条件、以`qualifiedSubModuleTypeShadowedByRootNamesakeStaysUnreachableToday`钉位、根治入roadmap远期该条目的第四笔代价）与代价（遮蔽形态下补注的点分拼写在根治前编不过）、以及源面类型面与声明写法面／类与枚举成员面／产物面泛型类／接口桩四处同源遗留（第4处由版本收口评审补记，实测件`temp/t6_r5/`）。Minor-1（称折叠诊断上的补注给出不可执行补救句，建议传`bDenied`旗标）——**结论仍驳回、驳回证据更正**：原引`temp/d9_probe*/`的`q.parts.Gear`两形rc=0取自包根不带同名成员的夹具，同名叶子存在时点分**类型**拼写确实编不过（`temp/d9_probe10/`A/B、`temp/d9_probe11/`F/G，函数面rc=0不受影响），故那句「折叠分支上这条建议同样可执行」只在D-10缺陷修复后成立；补注照出的理由改按D-10记（根作用域那枚同名件本就不可绑，miss自己又点不出别的候选，故子模块那枚是唯一可点名的候选——照建议写能否编过是另一件事，见D-10该条末句），旗标仍是D-10落地时的顺带决定。
- 2026-12-08（v0.13.17双线合并收尾）：**D-10的同名叶子遮蔽缺陷已随本次合并落地**——master线0.13.14（NCU v2.26）改掉了根因：`CompiledModuleNodeBuilder`的类型桩循环不再按叶子名跳过导入桩（同名类型桩按`RegisterExternalStubs`属主标记共存于根作用域，`FindModuleType`属主过滤扫描直达子模块；`DuplicateFieldChecker`豁免不同裸名池的同名类型；prelude镜像行改按`isPreludeMirror`旗标整体跳过）。D-10裁决里登记的两条根治路线中第一条（允许根作用域并列同叶子名＋裁裸名规则＋放宽`DuplicateFieldChecker`）即master线已交付形态；裸名规则按0.13.14裁定为「自身单元优先、纯外来自同名碰撞报歧义」。钉位`qualifiedSubModuleTypeShadowedByRootNamesakeStaysUnreachableToday`随之改写为`qualifiedSubModuleTypeBindsPastRootNamesake`（点分拼写编译通过且运行期派发到子模块的`Hidden`（h()=6）而非包根私有的同名件（h()=5），对照臂不变）。D-9裁决中「遮蔽形态下补注的点分拼写在根治前编不过」的代价句就此清偿：补注给出的点分拼写在合并树上照写即编过。roadmap的「标准库大文件改多模块包」条目里第四笔代价与拆分spec布局条件4的相应改写见`docs/dev/stdlib_module_split_design.md`同批修订。Minor-2（称`ImportGateAllows`那半条过滤分支无单测覆盖）——成立，已由`qualifiedFuncMissWithSubmoduleImportedNamesSpellingOnly`的精确名与通配两臂加`qualifiedMissWithAllSubmodulesImportedNamesSpellingOnly`钉住（三条用例，多于评审点名的两枚）。
