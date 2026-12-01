# v0.13.14d 标准库大文件改多模块包（首拆`stdlib/http.n`）概要设计

## 一、引言

`web`包已按点分多模块包落地（用户裁定2026-11-19，分层裁决见docs/dev/web_framework_design.md的D-28与§6.1）：包级模块`stdlib/web.n`装载被公开面点名的核心类型，三枚子模块`web.form`、`web.static`、`web.sse`只单向import包级模块。配套的机制全部已交付——npkg点分成员、限定名按最长模块路径优先的解析与折叠诊断（D-29）、`import p.*;`并入整棵子树（D-29规则2）、IDE递归索引——本版拆http不需要任何新语言机制；诊断反查建议（D-9）是一次诊断文案补强，不动语言面。

`stdlib/http.n`是全树最大的源文件（实测2436行），远期特性条目指定的首个拆分对象；web线收口（v0.13.13c）即它的排期前提。本版把web包已定型的形态照搬到http：需要裁决的只是http自身的拆点在哪（三.三实测互引矩阵给证据），以及把web拆分时的一次性构建特例改成逐单元通用规则（D-6）。

web拆分时远期条目写下「这笔已随web子模块落地时改掉，后续拆分不再付费」；实测现状是`CMakeLists.txt`的收集按web逐包点名硬编码，这条承诺要到本版通用化之后才真正兑现。用户裁定（2026-12-01）：本版把包括web包拆包 arm在内的构建收集全部改成通用方式，尽量零硬编码，使第三方库组织自己的多级包结构与内建标准库走同一机制。

## 二、目标与范围

### 2.1 本版做

- `stdlib/http.n`拆成包级模块`stdlib/http.n`（协议核心，约2080行）与子模块`stdlib/http/client.n`（客户端层，约375行，7枚用户可见名随之下沉，见D-2/D-3）；
- 预置包构建与新鲜度检查去掉web逐包点名的特例，改成「单元＋单元目录」的通用收集规则——内建标准库与第三方库的多级包从此走同一机制（D-6）；
- 编译器限定名成员缺失诊断增加子树反查建议，点名缺失的子模块import行（D-9）；
- 拆分互引分析脚本参数化后落`tools/`（D-7），供regex.n等后续拆分校验拆点；
- 引用下沉名的全部e2e用例、示例与`tools/http_perf`模板同步import行与限定拼写；
- 手册23-http（中英）、`docs/dev/stdlib_public_surface.md`、roadmap、CHANGELOG、VERSION、SYNC_BASELINE同步。

### 2.2 本版不做

- **拆`regex.n`／`web.n`**：形态与工具已通用化，但每包拆点要各自的互引矩阵与用户面裁决；捆绑拆分把用户可见面与验证面在一个版本里放大数倍。http单包拆分已是一次标准库面用户可见变更。
- **接口化打破核心互引**：两个互引对焊住核心（三.三），拆成更细的模块须改已文档化的公开API；API形态演进应携自己的理由立项，不为文件行数服务（D-5）。
- **编译器语言面、VM与ABI改动**：导入环硬拒、折叠诊断、通配并树、点分成员打包、IDE递归索引都是web拆分时代既有能力（三.一），VM、语言面与打包线格式零改动；编译器本版只做诊断文案扩容（D-9反查建议），构建工具补齐逐单元通用化。
- **向下兼容**：`import http;`加`http.get(...)`的旧拼写不留过渡别名（既定原则）；限定拼写的miss由诊断点名补救import（D-9），裸名直调的miss报既有诊断、按手册模块归属说明迁移。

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
- 未迁移的旧拼写编译即红：限定拼写`http.get(...)`的miss由D-9反查建议点名补`import http.client;`（实测既有诊断不点名子模块，见D-9前提取证）；不留过渡别名。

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
| `tests/test_langservice/test_symbol_index.cpp:125-155` | `Packages()`位置pin的`namespaces[2]`期望值`"http"`改`"http.client"`，其余12位与计数不动 | `Packages()`按自由函数面列包名，自由函数面随client整体下沉（三.五）；跑测钉死实际形态再改值 |
| 第三方库路径 | 无需改动，本版验收钉住两实例 | 多级包机制已交付并被钉死（三.五末段）：用户`.nproj`成员表写相对子目录路径、`ncc build -p`打包、消费方任意深度点分解析——本版CMake通用化补上的是「内建stdlib也走这条通用路」，两实例同形即第三方便利性的证明 |

### D-7 拆点分析脚本进`tools/stdlib_module_graph.py`

原型为本版实测脚本`temp/http_ref_matrix.py`（产出三.三矩阵）。提升两点：输入参数化（文件或目录，供regex.n/web.n复用）；顶层class/func区间自动解析（不写死行号）。定位是拆分验收的核对工具与语料外文档证据，D-1的形态裁决仍以D-28为准，脚本只提供「拆点是否顺从import DAG」的实测数据。

### D-8 文档面同步清单（完成定义）

手册23-http中英（示例import行zh:25/:130/:265、自由函数拼写zh:42/:339-344、HttpClient用法zh:167/:275-279/:313，EN侧对应行位随版核对、新增「模块归属」小节）、27-web.md中英对http的交叉引用核对（zh:36围栏逐字重现`examples/web_hello.n`、zh:498围栏对应`examples/web_upload.n`，两围栏的`import http;`在zh:36/:498、客户端名使用行在zh:106/:521的`http.request`，与示例源文件同批修改——载体配对，九）、D-9新诊断文案属手册同步五类中的「诊断文案」判定类（手册若引用该处理由句则同批改）、`tests/e2e/stdlib_web_qualified_names.n`头注释与`tests/e2e/manifest.txt:2707`的「flat library package」文字改写、3.9.4包清单表中英（`docs/user_manual/{zh,en}/specification/03-program-structure/packages.md`zh:131-145/en:295-311区：`http.npkg`行补`http.client`；同表`web.npkg`行今日仍只列`web`系web拆分遗留的清单漂移，按「中级以下当版修复」一并补三枚子模块，库单元计数句zh:129/en:294随之从十四改十八）、`docs/dev/stdlib_public_surface.md`模块归属列、CHANGELOG、VERSION、SYNC_BASELINE。

### D-9 诊断反查建议：限定名成员缺失点名子模块

前提取证（评审第1轮I-3与第2轮N-1探针，`temp/spec_probe/`实测）：既有工具链的限定名miss分散在三处发射点，都不点名子模块——**函数miss**（迁移旗舰形`http.get(...)`：23枚语料的自由函数腿与手册zh:42/:339-344全是这形）由`src/compiler/builder/ExprResolverInvokeDiag.cpp:239`报`The function "X" does not exist or is not accessible.`，消息连包名都不带；**类型miss**由`ExprResolverQualified.cpp:207`与`ExprResolverTypes.cpp:113`报`Type 'X' is not a member of package 'P'.`。三.一的折叠诊断只在用户**主动写出**点分模块名（`web.form.App`）而未import时触发。因此「旧拼写编译即红、诊断指路迁移」在既有工具链下不成立，本版补上：反查钩子覆盖上述三处限定miss分支，在「包前缀解析成功但成员未找到」时反查`p`的已知子树模块（点分模块归属已在模块表与SymbolIndex中，三.五IDE同源），成员唯一命中时在诊断追加`Add 'import p.<sub>;' (or 'import p.*;')`式补救句（函数miss句同时补包名上下文），多模块命中列举候选，零命中保持现有诊断原文。范围限定限定名miss：裸名直调（23-http示例`HttpClient cli = HttpClient();`，zh:167/:275-279/:313）的反查须扫全部已import包的子树、易被子模块里的公开内部辅助名巧合命中误导（stdlib无文件级私有、顶层声明一律公开，三.一——真实担忧如`web`的`FuncMiddleware`类辅助名撞上用户裸名），其miss报既有诊断、按手册模块归属说明迁移（2.2的承诺面即按此边界写）。改动仅诊断文案——语言面、模块格式与ABI零改动，与2.2边界一致；诊断措辞实施时按「理由句复用诊断不变片段」既有纪律定稿。防误伤钉位：函数miss消息在既有测试与手册里逐字钉住逾十处（`tests/e2e/err_refbind_return_method_value.txt`整行对拍、`manifest.txt`三处、`test_module_import.cpp`六处、`test_threads.cpp`、`interface_private_member.n`、手册`class.md`），这些场景全是零命中或非包限定调用——补包名只许发生在「包前缀解析成功且子树命中」分支，不得无条件追加，验收9的零命中反向用例兜底。当版修复的理由：「移7枚名而编译器不动」的迁移体验要靠这条指路才自解释（中级以下问题当版修复），且D-29已有「诊断点名补救import」的折叠诊断先例，成本限于三处miss分支＋同包子树扫描。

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

1. 全新configure＋构建树：`http.nproj`两成员、`http.npkg`含`http/client.n`；web包制品与拆分前逐字节对拍不变（D-6通用化行为保持——成员表按「单元在前、子模块随后」既有次序生成，防成员序漂移假报）；
2. 内建与第三方同形（用户裁定的验收面）：`CMakeLists.txt`标准库打包段不再按包名点名（web三处特例分支为零，打包面只剩布局决策表＋通用单元目录arm）；第三方多级包既有钉测试全绿作回归（`test_thirdparty.cpp`三级场景、`proj_name_visibility`）；
3. e2e：`stdlib_http`族全绿（选例含stdlib_http_/stdlib_web_/http_三组）；漏改import的文件编译红且诊断指路；
4. 单测：library_index/langservice/library_source/stdlib_tests/ncu_package五族绿；`kStdlibSymbolPin`=340不动，若动先钉增删来由；`test_symbol_index`的`Packages()`位置pin按实测形态更新（`namespaces[2]`→`"http.client"`，计数与其余位不动）；
5. 门禁分层：子任务收尾跑T0影响映射的Debug层；stdlib属预置包变更，IDE树全量ctest随版本收尾批次；仅超时/文档类失败按既有裁定单测重跑；
6. 文档五腿绿；`tools/manual_sync_check.py`漂移清零（本版编辑含标准库面判定）；
7. `tools/stdlib_module_graph.py`对`stdlib/http.n`复现三.三矩阵（工具自证），对`stdlib/regex.n`产出下一拆点的引用分析（通用性自证）；
8. 手册与示例围栏代码经docs管线编译运行通过（build腿自带）；
9. D-9诊断：编译器单测先红后绿，覆盖全部三处发射点——限定函数miss（旗舰形`http.get(...)`，诊断含补出的包名）、限定类型miss（`HttpClient`）在子树命中时点名缺失的`import http.client;`补救句；子树零命中时三处诊断保持原文（反向用例防建议泛化误报）。

## 九、风险与对策

- **陈旧npkg假红/假绿**：ncc从exe目录上行发现stdlib，改stdlib源后复跑语料前须重打该树stdlib.npkg（既有配方）；本版不动native，无exe重链需求。
- **import迁移漏改**：实施按计划列全引用7名的文件清单；编译诊断是兜底闸（限定miss由D-9反查建议直书补救import行）。
- **陈旧判定镜像漏改**：stdlib源新鲜度判定存在三份镜像拷贝（CMake、`gate_freshness.py`、`run_e2e_tests.py`＋其守卫测试），任一漏改都让`http/client.n`过期静默逃逸；D-6表逐处点名，验收1的全新建树与语料复跑共同兜底。
- **通配语义漂移**：`import http.*;`从单模块等价变成两模块并树，`stdlib_web_qualified_names.n`头注释、`tests/e2e/manifest.txt:2707`描述行与手册对应句须同批改——用例本身保持绿，陈旧文字不会报错，只能靠清单核对。
- **载体配对**：27-web.md zh:36围栏逐字重现`examples/web_hello.n`（源文件注释自陈）、zh:498围栏对应`examples/web_upload.n`；两围栏的`import http;`在zh:36/:498、客户端名使用行在zh:106/:521（`http.request`）；手册围栏与示例import行必须同批提交，否则载体配对检查红。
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
