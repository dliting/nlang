# NLang Roadmap

## 项目背景

NLang是一门面向嵌入与自动化场景的类型安全语言，配有字节码编译器和虚拟机，并作为探索AI友好语言特性的试验台演进。

所有的任务，在必要的时候可以改变语言、编译器和VM等设施，合理性优先，目前不需要向下兼容。改进语言、编译器和VM，是各阶段任务的目标之一。

> 各阶段的实施细节（commit号、opcode清单、陷阱记录）归档于git历史；本文件只保留阶段成果摘要。
> 2026-12-15合并：dev线与master线两份路线图合并为本份（取两线并集，两线已无互斥内容）；0.12.x–0.13.x条目的实施期叙事（探针取证、冲突台账、评审轮次）按上条原则归档git史，本文件保留成果摘要、未清偿递延与现行排期；同日移除「已完成阶段」一节（0.12以前的阶段进度是特定版本与分支的进度记述，dev与master两线不再共享，git史为记录），并按版本升序重组、已定版的排期内容归入相应版本条目。

---

## 版本史与排期（0.12.x起）

### 双线合并年表

- **2026-11-16双线分工预案**（docs/dev/dev_master_merge_design.md§七）：未执行，按历史文档保留，不再作为排期依据。
- **第一次合并（2026-11-23）**：合并基`d735f6c9`，dev的136条提交并入master；`[0.13.11]`段两侧条目融合为一个版本（json＋lambda审查修复批），NCU取v2.23、宿主ABI取13；手册格式章按dev侧重编号落位（26–29）。收口于2026-11-24。
- **第二次合并（2026-11-26，发布v0.13.13）**：`[0.13.12]`段两侧按面并集（包产物F1＋web框架＋lambda修复批），`[0.13.12a]`取dev逐字；后续功能版本顺延一位（原v0.13.13/14/15泛型完善改列v0.13.14/15/16）；手册web插为27章、格式章顺移28–30；`nlang_core`分层原样保全。
- **第三次合并（2026-11-30，随v0.13.14发布）**：dev 50条提交并入master（合并提交`f80d51e6`）；`[0.13.13a]`/`[0.13.13b]`取dev逐字；19处冲突裁决——延迟实参绑定统一为单入口`ResolveDeferredArgs`、文法冲突台账按产生式融合（合并文法实测74移进/归约＋12归约/归约）。
- **第四次合并（2026-12-08，v0.13.17）**：master线v0.13.14～v0.13.16并入dev（锚点＝标签`v0.13.16`解引用提交`906dec7c`；概要设计docs/dev/dev_line_merge_v01317_design.md）。0.13.16的版本号与发布归master线，dev线完整包含同一工作面、不占号不重发；NCU随并入跨线升到v2.32（v2.23→v2.32九连升）；e2e清单按master形态改为按族文件物理拆分；v0.13.14d的同名叶子遮蔽缺陷随v2.26导入碰撞政策清偿。

### 0.12.x：内建声明真源化收尾＋用户定义泛型（已交付）

- **v0.12.0**：数组/字符串声明面进预置包；用户定义泛型`class Foo<T>`完整落地。
- **v0.12.1**：闭括号配对修复，嵌套泛型`Box<Box<int>>`解锁。
- **v0.12.2**：数组/字符串声明面统一（预置面类String/Array声明方法面、resolver按声明校验），签名表退役改绑定表。
- **v0.12.3**：并发类拆分（thread.n/concurrent.n两包分工），语言核心与基础容器恒可见的§12.4一句话规则。
- **v0.12.4**：`const class`/`const struct`类型级不可变（NCU v2.12）；Exception不可变＋cause链＋失败报告沿链输出。
- **v0.12.5**：预置包拆分（语言核心`lang.n`、基础容器`containers.n`），builtins单体退役。
- **v0.12.6**：静态成员与静态局部，`static const`编译期折叠、初始化异常可捕获重试、循环import编译期禁止（docs/dev/static_members_design.md）。
- **v0.12.7**：数组/张量统一（单一`Array<T>`＋方括号静态秩标注与秩检查、O(1)视图/slice/广播、数组进Object、序列化数组内容＋调试器视图、fs二进制读取对；MNIST MLP验收0.897；docs/dev/array_tensor_design.md）。
- **v0.12.8**：网络库`net`包（TCP监听器/流、UDP、ICMP ping、DNS解析作业；ABI v11 IO停泊与工作池回调；docs/dev/net_library_design.md）。
- **v0.12.9**：合并发布（net并入主线、0.12.7打标后修复批收编、两轮对抗评审修复批）。

### 0.13.x线（已交付与在途）

- **v0.13.0**（已交付2026-11-08）：struct `==`/`!=`按字段深值比较（NCU v2.14，比较门拒绝排序/异类型/null），容器元素与Dict键深值、func按句柄三元组；用户模板接受struct类型实参；func类型作Dict键的门删除；手册已知限制清偿6条。
- **v0.13.1**（已交付2026-11-10）：运行时泛型类型参数信息——实例化描述符双载体（对象头部＋调用点隐藏实参）、`typeName(类型表达式)`、转型按描述符递归比较、`.ncu`模板表（宿主ABI v11→v12；docs/dev/generic_runtime_typeinfo_design.md）。静态字段补偿模式随本版写入规格。
- **v0.13.1a**（已交付2026-11-12）：静态引用T全面化＋游离函数泛型支持（帧隐藏描述符槽与调用点隐藏实参）。
- **v0.13.2**（已交付2026-11-12）：显式实例化拼写按形状规则判定＋相撞三类具名诊断；裸`T`默认值拒绝归一；类型参数上限255。
- **v0.13.3**（已交付2026-11-13，NCU 2.17→2.19）：类级抽象函数（无体声明即抽象、抽象隐含虚）＋泛型接口（逐实例化独立接口类型）；identity规则拼写歧义探针；数值宽度别名全覆盖；移除试验保留字`elseif`/`state`；收官修复先编译后运行宿主的泛型缺陷。
- **v0.13.4**（已交付2026-11-08）：String三方法＋Base64四编解码；`system`包（双时钟＋`DateTime`）与`url`包（RFC 3986）；null退出string值域＋`string.EMPTY`常量。
- **v0.13.5**（已交付2026-11-09；docs/dev/http_library_design.md）：纯NLang`http`包（消息模型/加固parser/每连接虚拟线程server/按origin连接池client/流式正文背压）＋`gzip`包；手册新增23/24章、格式章重编号25–27。
- **v0.13.6**：net/http性能——吞吐门槛达标收口（单连接1814、高并发5907 RPS，与Node.js比值0.17/0.35；判定口径docs/dev/net_http_perf_design.md，五方对拍docs/dev/http_perf_baseline.md与tools/http_perf/）；D5`TcpStream`接收窗口、D6无截止ping降权、D7超限拒绝交短工线程；net包POSIX编译缺口清偿＋`tools/posix_net_build_check.sh`。递延：D8 ping兴趣表停泊根治待平台等待形态定案；net族e2e的Linux实跑与该检查接入门禁随nlang整体支持Linux时一并做（tensor-simd线已在验收盒跑通Linux全量e2e，随该线并入主线后接入门禁，见0.14.x节）；`stdlib_net_ping_stress`的lost-wakeup钉子仍以时间赌局表述，待native确定性观测面落地后改写断言（2026-11-12裁定）。
- **v0.13.7**（已交付2026-11-14，真合并提交`14e824dd`）：位运算与复合位赋值；RE2家族线性正则引擎（后向引用与零宽断言拒绝，本机Go regexp对拍钉死）；双线合并统一opcode与NCU v2.19地板、手册格式章重建26–28（裁决docs/dev/v0137_merge_design.md）；并入tensor-simd线（工作版本0.14.0折叠入本版）。
- **v0.13.8**（已交付2026-11-14）：泛型术语统一（docs/dev/generic_term_reference.md）；跨模块访问控制private/protected/public、类与函数缺省public（D5.1；NCU 2.20访问字节）；描述符规范拼写的模板名改走包限定链接身份（条8）。条6/7/9经2026-11-23分解由v0.13.14/15承接。
- **v0.13.9**（master线，已交付2026-11-20；docs/dev/value_type_reference_design.md）：值类型引用`&`（局部/形参/返回/foreach四位置）、记录稳定化、out参数全面退役（NCU v2.22）、容器元素字段深值比较。递延：e2e分片执行成为T1默认形态前须先做分片与非分片判决集相等的A/B验证。测试收口债：五份工具自测语料的注册面——`gate_tier_test.py`已入ctest（`tests/CMakeLists.txt`），其余四份（`e2e_shard_test.py`/`test_impact_test.py`/`tier_coverage_check_test.py`/`check_source_size_test.py`）仍待挂入；D5.7验收两笔e2e臂已随v0.13.18清偿。
- **v0.13.10**（已交付2026-11-22；docs/dev/lambda_closure_design.md）：Lambda/闭包——期望类型通道定型、显式捕获（值/`&`引用/`const`/`static`/`this`）、循环头逐迭代绑定、display-class捕获合成（NCU v2.23）。
- **v0.13.11**（双线合并首版，2026-11-23；docs/dev/json_library_design.md）：纯NLang`json`包（RFC 8259严格文法、DOM值模型、类型化读写两形态序列化，零新增原生）；同版并入lambda审查修复批、`as`加宽与宿主ABI升13。
- **v0.13.12**（合并线，随v0.13.13发布；docs/dev/web_framework_design.md与docs/dev/package_artifact_design.md）：`web`包（路由/中间件/session/静态资源/SSE/表单解析，点分多模块形态D-28）；包产物的编译期消费与stdlib按领域十三包拆分F1（容器格式1.0→1.1，D5递延锚：stdlib自身DLL迁移随Linux部署形态定案）；D-29名称解析修复与not-imported诊断折叠到最长已知前缀；HTTP收尾两项（服务器优雅关闭、`TcpStream.read`区分超时与EOF）。`e2e_runner_timing_gate`三枚因本机IPv4环回ICMP劣化豁免为常态口径（2026-11-26用户裁定不解冻）。递延：`tools/nlang-docs/tests/test_snippets.py`（513行平铺语料）超源码规模守卫、列于allowlist，清偿动作（拆成两枚按主题的pytest语料）由本条承载（2026-11-21登记，`tools/source_size_guard/allowlist.json`指向此条）。
- **v0.13.12a**（dev线，已交付2026-11-25；docs/dev/library_layering_design.md）：`nlang_core`拆分——斩断`nlang_vm`↔`nlang_compiler`链接环，编译器建于core、VM回归纯执行；逐字节无用户可见变化（产物字节对拍验证）；分层守卫`tools/layering_guard.py`入树。
- **v0.13.13a**（dev线，已交付2026-11-28；docs/dev/web_framework_lang_gaps_design.md）：函数值族语言面缺口五条（期望类型进`func`形参默认值与构造实参位、调用并入通用后缀链、`Dict.getOrDefault`与`Set<T>`、构造默认值放行静态成员表达式）＋跨模块lambda默认值携带（NCU编码0x25/0x26/0xFC，格式2.23不变）。
- **v0.13.13b**（dev线，已交付2026-11-30；docs/dev/http_lang_gaps_design.md）：模块变量（懒惰初始化协议沿声明序）、`f(null)`类形参实参、字段初始化器折叠同类`static const`与枚举成员。
- **v0.13.13c**（dev线，已交付2026-12-01；docs/dev/web_route_middleware_design.md）：web路由级中间件与路由分组——三级链按「全局→外层分组→内层分组→路由级→handler」包裹、响应严格逆序；关表提前到分派入口＋三条守卫诊断；第三方评审零严重零重要。
- **v0.13.14**（master线，随第三次合并发布；docs/dev/generic_signature_design.md）：泛型完善（一）——TypeDesc用户泛型实例化编码与接口线格式表（条6）、限定泛型拼写`lib.Pipe<int>`解析（条7）、v2.26导入碰撞政策（同名类型桩带属主标记在根共存、裸名池自身单元优先、纯外来自同名碰撞报歧义）；lambda调用点推断链（L1）与struct func字段错值（M4）同版清偿。
- **v0.13.14d**（dev线，已交付2026-12-01；docs/dev/http_pkg_split_design.md）：首拆`stdlib/http.n`——核七类留包级模块、`HttpClient`与六个自由函数下沉子模块`http.client`；预置包打包改逐单元通用arm（打包零硬编码）；限定名成员缺失时反查点名缺失子模块的import行。反查留下的四处盲区归宿：源码臂类型候选与声明写法面两半边随v0.13.18清偿；泛型类行键擦除与消费端接口占位镜像归「限定符是类名或枚举名时」挂账条同批；同名叶子遮蔽的缺陷形已随第四次合并清偿。
- **v0.13.15**（master线，随第四次合并入dev）：泛型完善（二）——`class Sub : Box<int>`与`Wrap<T> : Box<T>`两类继承实例化作基类＋「定义模板参数→描述符实参位」映射裁决；struct入`Object`三入口（装箱副本vs记录引用随版裁定）。
- **v0.13.16**（master线，已交付2026-12-06）：泛型完善（三）——描述符实参种类模型v2（RTK_Interface/RTK_Func实参＋implements遍历＋数组元素种类配对，NCU v2.30→v2.32）；收尾批清偿三处先存缺陷：嵌套实例化拼写两侧键空间归一为描述符限定拼写（`14154d03`）、秩≥2数组作实参的切分计入方括号组深度（`fc833ecb`）、`Head<Args>[dims]`任意秩sized分配（`2770dae8`）。
- **v0.13.17**（2026-12-08）：第四次双线合并成版——见「双线合并年表」。
- **v0.13.18**（dev线，已交付2026-12-11；docs/dev/stdlib_module_split_design.md）：`stdlib/`超500行七枚源（http/regex/web/web.form/net/json/tensor）逐包拆成点分多模块包，布局判定`(无环)∧(各模块≤500)∧(无同名遮蔽)`、检查器入`tools/`；顶层`protected`放宽到同包——同包按模块路径前缀比较、四处同源判定面同批改、四臂验收（D-2）；native注册键随声明搬迁（第五笔结案，npkg行格式与ABI零改动）；随版清偿v0.13.9测试收口债(b)与v0.13.14d源码臂两半边；tensor-simd分支交叠协调移交该分支后续并入时点（2026-12-11裁定）。
- **v0.13.19**（master线，已交付2026-12-11）：泛型完善（四）类型参数约束——名义约束＋`number`/`ordered`种类约束一次成版（NCU v2.32→v2.33；`number`/`ordered`入保留字；手册§4.12.12中英成对；主批与收尾批`197fb020..3d958042`，第三方评审APPROVED）。种类约束按`number`/`ordered`两族关键字形态落地，Go式`~`记号未采用。后续排期见v0.13.20与v0.13.21条目。
- **v0.13.20**（master线，已交付2026-12-17，提交`6bec0c68`..`5ed28bb0`，NCU v2.33→v2.34）：泛型完善（五）——方法级类型参数（泛型方法）＋打磨批三项全量交付。成员方法声明自有类型参数（`List<T>`上的`map<R>`形态；构造器沿用所属类表），方法表与类表双命名空间、调用点推断＋全拼写（全有或全无）、`this`接收者转发、实例化接收者静态（`Tag<float>.echo<int>(5)`，收口批补`e4a2e7c1`＋静态Stub三臂对称贴标）、覆写/接口实现方法表同形契约、方法自有约束走调用点门、每表上限127（序数最高位改帧描述符槽位选择器）；打磨批1）catch按闭合实例化解禁（`d9b69e3d`，开放叶子仍拒）、2）`default(T)`（`51a76598`，struct实参零记录对齐`a4cd4026`/`1a23fdea`）、3）单层用户泛型lambda参数注解（`5ebdeddd`，嵌套用户泛型头保留为已知限制——扫描器闭尖括号深度仅对内建模板名武装）；拼写头绑定器上下文链fallback（`5ded0603`，`this.pick<T>`拼写头按调用方词法作用域解析）；T等矩阵腿按冻结语义对齐零记录默认值（`0d4c1f79`）。全量e2e 2598/0/2绿、fam62 91/91、Debug ctest 168/168。手册§4.12.13方法级类型参数、§3.2 default(T)、§8.2 catch实例化、§2.6 lambda注解、已知限制条目收窄，中英成对。
- **v0.13.21**（master线，已交付2026-12-19，提交`b511afa3`..`93e9bf4c`；spec冻结2026-12-17〔提交`b511afa3`〕两轮独立评审收敛，见docs/dev/generic_struct_design.md）：泛型完善（六）——用户定义泛型struct＋cell粒度布局收紧＋约束面打磨批。（六）`struct Pair<K, V>`按**实例化点编译期mint合成struct行**落地——Go先例背书（Go 1.18泛型对每个实例化编译期物化具体布局与类型描述符、代码共享；NLang既有泛型机理〔单份体＋帧描述符分派〕本与Go的GCShape＋字典同构）：合成行字段kind全部代入具体种类、经布局引擎定偏移，三族（序列化/深值比较/稳定化）与GC按structIdx行工作零改动；共享ctor体×逐实例化布局冲突经行相对寻址裁定消解（实施即该行相对形态：行偏移/宽度表＋行相对字段op随布局收紧同批落地）；开放位嵌套struct字段拒绝（类/struct不对称入册）。**布局收紧**：统一8字节槽系实现副产物非语言承诺，本版非泛型与泛型struct统一收紧为cell粒度紧凑布局（8字节种类2 cell、其余标量与枚举1 cell），字节级打包经成本论证不做。约束面打磨批四项：1）**多约束合取**——`&`拼写（Swift先例），同形折叠、不可满足合取合法，约束块单值扩列表随本版wire bump（NCU 2.34→2.35）；2）**`T: number`字面量混合**——`a + 1`按实例化种类定域、结果仍`T`，超界检查分臂（合成行mint编译期／一切共享体运行期可捕获诊断——「编译期拒」在单份共享体内物理上无检查点），跨参数形`k + v`维持拒；3）**诊断锚定使用处**——报错钉写错实参行、附注约束声明位置；4）**枚举入`ordered`**——按底层整型值比较（Java Comparable/C# IComparable先例），`bool`维持不入族。随批清偿文档面：`number`解锁的关系四臂（两语言漏列）、§4.12.12族成员句、NCU章整章重写、窄种类折叠语义核验（已在册）。前置条件种类模型v2已随v0.13.16交付。泛型线立场（2026-12-02登记，不再逐版重审）：「不做」三项——模板特化、型变放宽、变长类型参数——与C#static-abstract-operator运算符接口路线；取舍依据Go首要参照＋主流支持程度原则＋合理性优先裁定。交付实录（2026-12-19收口，`eafdca86`定版＋`93e9bf4c`刷手册基线）：打磨批四项与（六）同版承载，a/b插版阀未启用；lambda注解移交出口按20实录闭环——单层用户泛型lambda形参注解已随v0.13.20收口版交付（`5ebdeddd`）。
- **v0.13.22：调试位置与执行分离**（dev线，已交付2026-12-18，成版0.13.22，提交`5b687a46`..`23ae8da1`，NCU v2.34→v2.35）。逐函数行号表取代`OP_DebugInfo`：源码位置进入函数元数据，指令流不再携带位置指令。语句暂停位置改为分派循环对照行号表的到达检查——循环回边与空循环体与普通语句一样成为检查点；检查按段在编译期选定、仅在安装调试前端时进入分派路径，普通执行零锚点开销。断点、单步、回溯与ndisasm/`ndb x`的`; line N`注释一律按行号表定位：一条行断点绑定该行的一切暂停位置（`finally`体两份拷贝、`for`头三个位置共用同一id），无代码行绑定下一位置，恢复后原位首达豁免一次，抛出停止与未捕获回溯报抛出语句的行，`finally`的重抛暂停同报抛出语句的行，行号为u32、越过65535行精确，`--no-debug-info`只清空行号表。成版号与版本槽一致，均为0.13.22。各版在不同分支并行开发，收口序与编号序倒挂系既态：v0.13.23在其分支上2026-12-14先行收口。本条P3-8（回溯按指令偏移查源码行）随本版承载。原独立分支`debug-position`与工作树于2026-12-15注销：分支点`51f45fa8`本就在本线历史中、分支上无实现提交，仅有的设计文档与基准脚本已随注销入库。入坞实录（2026-12-18，批次`20261218-065533-6275`）：四棵树全量T1，除下列环境裁定外全绿。asan腿有欠账：本机Windows 11 26300配VS2019，ASan运行时不兼容，插桩二进制启动即被系统终止，asan单测腿以build-dev顶替跑通，e2e子集顶替亦绿。`T1-asan-unit`与`gate_time_check`的尺带红线（asan尺度0.199落在`[0.25,4.0]`带外）即此环境读数，按fail-closed设计照常报红。两条预算腿（`T1-debug-unit-budget`、`T1-ide-ctest-budget`）因顶替腿同机并发而读数污染。`T1-ide-ctest`仅`domainlocks_tests`一项红，系负载超时：该用例对线程调度敏感，单跑10.7秒通过（参考记录1.16秒），八分位CPU过载下实测181秒越过120秒上限，退出码仍为0。同日更早批次已复现同一超时，非本版改动引入，欠IDE树上该用例的一次超时重标定。docs五腿须经`NLANG_GATE_PYTHON`指给装有nlang-docs依赖的解释器（conda py313环境）。见[概要设计](dev/debugger_position_metadata_design.md)。
- **v0.13.23**（dev线，已交付2026-12-14，提交`81ef6c7`..`e22c9e04`，NCU v2.33→v2.34）：异常面改进，六项承载——1）用户`throw`首次抛出补拍`backtrace`（首拍一次、任何重抛不重拍）；2）`defer`语句（块粒度注册、LIFO、恰一次；动作抛出＝替换＋cause链）；3）`catch`过滤器`when (表达式)`（每个异常×每子句至多一次）与类型备选`A | B`（绑定取最近公共祖先；被在前项覆盖的臂编译错误，即javac实规则）；4）拆箱失败改可捕获`InvalidCastException`（null/错标×标量/`string`/枚举六臂，消息逐字钉死）；5）未捕获异常与宿主级执行期错误专用退出码101（加载/入口缺失类失败保持1，`nlang`无入口脚本按空脚本语义保持0）；6）调试器在展开期静默（已展开中再抛的throw不作暂停事件，`catch on`与nide断点开关同理）。`defer`/`when`升格硬保留字。P1-4（catch按实例化区分解禁）由v0.13.20（五）承载；P3-8（回溯按指令偏移查源码行）由v0.13.22承载（2026-12-18已交付，见该条目），本版D-1首拍按指令偏移取栈、骑其新位置表；P3-7（suppressed列表）继续递延——替换＋cause链已保全全部信息，列表形态等「多清理各带一异常」的真实消费者出现再立。实施期裁决：D-6按covered-by-earlier形态落地；D-9按「异常通道＋消息前缀」双判据分级。三轮全分支终审修复四处并以专病语料钉死——同帧catch再入携带陈旧defer-drain态、多边界drain被打断时外层块deferred调用静默丢失（两处均为`RetireInterruptedDrain`按暂停点重建边界链）、try/catch/finally裸形未入D-3块集（文法WrapBodyParagraph统一）、`nlang`工具D-9腿补通道判据；手册同步补齐退出码三对中英句、§8.1报告示例`Backtrace:`段、§10.9挂起拒绝措辞按宿主级`std::runtime_error`实态收敛。见[概要设计](dev/exception_improvements_v01323_design.md)（三轮独立评审收敛，2026-12-12冻结）。
- **v0.13.24**（dev线，已交付2026-12-19，NCU v2.36）：第五次双线合并成版——master线v0.13.20（方法级类型参数）与v0.13.21（用户定义泛型struct＋cell粒度布局收紧＋约束面打磨批四项）并入dev线成版。合并基`8ba8a9e6`以来master线62条提交并入，36文件67 hunk逐hunk三方归属裁决（`git merge-file --diff3`重建，不用表面文本猜归属）。语义融合四处：C3 catch实例化恒等×dev逐臂过滤器融合（`armDescRowIdxs`平行臂向量贯通wire/装载/分派，按臂序类行→身份比对→filterPc）；C2 master闭合实例化catch解禁迁入dev的`StatementResolverException.cpp`（master`StatementResolverTry.cpp`废弃），`Access(SnTryStmt)`族三处同名定义碰撞消解；函数记录字段序合流（行号表+deferredBlocks×method-own表+约束列表）；反汇编器保dev新架构底座、master三处own=0x打印与`case RTK_TypeParam`打印迁入。wire两线编号冲突（dev 2.34/2.35＝异常面/行号表，master 2.34/2.35＝泛型方法/合取列表）统一为v2.36单值定戳；宿主ABI保持13不变。见概要设计[dev_line_merge_v01324_design.md](dev/dev_line_merge_v01324_design.md)与实施计划[dev_line_merge_v01324_plan.md](dev/dev_line_merge_v01324_plan.md)。
### 未定版挂账

- **限定符是类名或枚举名时，成员缺失没有候选可点名**（2026-12-02登记，v0.13.14d收口的D-10第二处）：限定名成员解析失败时的反查候选只按**模块级**成员组织——源码面取自符号索引的文件级函数声明，制品面按`<模块>.<成员>`键查成员表；限定符是类名或枚举名时走的是另一条发射点（`src/compiler/builder/ExprResolverTypes.cpp:206-207`），没有候选可点名，只报裸miss。v0.13.14d盲区3（泛型类行键擦除）与盲区4（消费端接口占位镜像）经2026-12-08合并审计改判，同归本批。不并入v0.13.18的独立理由：那版改的是访问档位判定与两臂可见性过滤，候选的组织键仍是「模块→成员」；这条要新增「属主类／枚举→成员」的查询维度，是组织键本身的扩展，验收面各自独立。去处：随下一次动这两张候选索引的版本一并做；它只造成「少指路」而非错指路，不为其单独抬版本，但按「语言面缺口即任务目标」的既定裁定，不得以「只是提示缺口」为由长期搁置。

## 0.14.x：张量/设备后端线（tensor-simd分支，用户裁定2026-11-17按工作量拆分排期）

### 已交付（v0.14.0–v0.14.24）

- **v0.14.0：张量设备后端**（已交付）——可插拔设备后端（分支内宿主ABI v13：newArrayResident/setTensorDeviceHooks，VM永不链接厂商运行时）＋CUDA插件真跑（mnist 0.895）＋驻留模型＋后端选择。手册§18.7。
- **v0.14.1：设备端异步执行＋差异化同步**（已交付，提交`a04a1cca`）——不产生cell级异常的launcher异步化（去每op同步，单流stream ordering保证池块复用安全），四个错误能力家族（int二元/int二元标量/gather/oneHot）保留每op自我排空，异常在op当场抛且文案与宿主逐字同；scratch改池化；顺带修复rdiv三处崩溃/假阳性、oneHot设备崩溃、空数组恒等式、符号pin漂移。mnist设备腿10.7s→3.0s（3.6×），宿主腿零回归。手册§18.7「执行模型」。
- **v0.14.2：索引表面完成**（已交付）——数值数组逐元素比较算子产出int 0/1掩码（数值数组的`==`/`!=`从恒等比较改判逐元素，非数值种类保留恒等拼写）、`tensor.where`、`tensor.scatter`与花式索引赋值（`a[a > 0] = 0`免逐元素循环）；int标量操作数改精确int64承载，修复2^53以上静默损坏；CPU＋CUDA双腿parity。
- **v0.14.3：设备路径补齐**（已交付）——`tensor.gather`以take-per-position内核落地全部元素种类与全部轴（界校验收在宿主侧、跨步视图按普通操作数处理）、整型族`clamp`、逐轴reduce/argmax族（含中间轴）上设备并删除f32专用轴内核；手册§18.7设备已知限制收缩为concat轴限制与延迟故障归因两条。
- **v0.14.4：可失败hook契约＋完全异步错误模型**（已交付，分支内ABI 13→14）——`TensorDeviceStatus`厂商中立错误记录进入全部钩子契约（厂商错误码不进共享头，mirror后端同契约验证中立性）；粘性故障寄存器在每个观测点先行排水为数据，清偿「故障后仅打印」吞错窗口与设备OOM缺口。合并收口时ABI地板按本节末对账注记重排。
- **v0.14.5：流感知内存与计算/传输重叠**（已交付）——手写设备池退役为`cudaMallocAsync`/`cudaFreeAsync`流感知分配（释放阈值令内存跨同步驻留，零字节病理随池退役）；≥64 KiB大块传输走staging流与计算流已入队内核重叠，事件握手保序；元素级传输与观测点契约不变。
- **v0.14.6：稳定排序对**（已交付）——`tensor.sort`/`tensor.argsort`按轴行稳定升序（numpy语义：NaN排线尾、序号先到先得）；CPU逐行`std::stable_sort`、设备每行一线程插入排序、超4096单元的行回落宿主遍历；四种数值种类双腿齐备。
- **v0.14.7：索引与scatter完成面**（已交付）——`takeAlongAxis`（argsort的消费者一等化，任意秩整行排序）、`unique`/`uniqueCounts`、`scatterAdd`/`scatterAddInto`（重复索引累加求和、设备走atomics——梯度拼写）；越界一律具名异常不wrap。
- **v0.14.8：切片赋值**（已交付）——切片面的写半：`tensor.assignInto`/`assignIntoS`经视图把写入路由到owner记录；`m[0:2, 1:3] = v`降低为切片视图上的`assignInto`，读路径的形状/跨步/可写性为唯一真源；广播轴视图只读、赋值具名拒绝；设备核函数每视图单元一线程、标量支路携参免staging。
- **v0.14.9：流编排**（已交付）——`tensor.streamCreate`/`streamDestroy`/`streamPush`/`streamPop`/`streamJoin`作用域多流（嵌套如花括号、join序化交接使主流其后看见被join流的全部写入），push域内`uniform`取不相交的全局序列私有窗口、`tensor.seed`令全程序可重放；cpu/mirror后端全no-op保持中立；`examples/mc_streams`四流蒙特卡洛确定性构造；修复逐轴行走地落跨步指针悬垂已释放临时（静默错误类，地落记录禁拷贝升级为编译期拒绝）。
- **v0.14.10：Linux移植**（已交付，tag v0.14.10）——语言工具链（编译器、VM、调试器、ncc/nvm/ndb、标准库与tensor包cpu后端和CUDA插件）在Linux全量可用（GCC单配置CMake、flex/bison同Windows）；验收盒ctest 145/145＋e2e 2220/2220＋cuda 206/206（2×RTX 4090）；`SocketException`错误码常数按运行平台取值；HTTP取消各平台即时、ping/resolve共等待者唤醒修复、Linux断流写入经SIGPIPE忽略转为可捕获`SocketException`。
- **v0.14.11–13：多GPU表面**（已交付，M-G1..G4）——`tensor.deviceCount()`、`tensor.streamCreate(device)`设备索引形态（句柄持有设备、每设备流池/内存池/暂存/对等访问惰性初始化）、`tensor.toDevice(a, device)`跨设备传输（硬件允许对等访问走直拷、否则pinned中转）、跨设备操作数路由（内核随操作数所在设备执行，pushed流作用域内同律）、双卡训练样例`examples/mnist_mlp/mnist_ddp.n`（分片＋均值allreduce，验收盒双卡0.896、不足双卡具名跳过退90）；修复`tensor.concat`设备侧任意轴联结与64位种类错型、空数组设备启动no-op化、ndb设备驻留数组视图经staged宿主副本显示。多GPU自此起不再是硬件触发项。
- **v0.14.14：IDE Linux形态**（已交付）——nide在Linux构建与交付（Qt 5.15.2含WebEngine，便携归档`NLang-<version>-linux64.tar.gz`，offscreen QPA无头widget测试，内嵌终端libvterm over pty）。
- **v0.14.15：收编主线在途线**（已交付）——`web`包、`json`包、包产物的编译期消费（F1）、`fs.writeBytes`/`fs.modifiedTimeMs`、`math.randomBytes`随stdlib拆包族交付；NativeHost ABI 16→17（设备选择器钩子）。
- **v0.14.16：验收盒收口**（已交付）——设备/网络/POSIX语义全面修复批：`tensor.viewSumI`设备驻留段错（先staged再消费）、TCP优雅关闭重绑SO_REUSEADDR（UDP保严格双绑契约）、e2e退出码按OS可见宽度比较（POSIX八位截断）、cuda双跑清单从退役位置过滤器移回manifest通道（223条目，此前误跑全量2300巡检）、计时门探针环境修复、包原生成员POSIX解析、门禁工具链POSIX支持；`nlang_core`拆库清偿GNU ld链接义务；盒上cuda双跑219/0、cpu全量2303过。
- **v0.14.17：混合切片＋整数左值**（已交付）——`m[:, 1] = v`、`m[1, :] += v`一类整数标量条目折入视图的读写；视图上就地复合赋值四形态（base与下标恰一次求值、广播兼容值随运算符形状规则）；数组值下标条目具名拒绝（gather家族保持显式花式面）；修复切片赋值Debug/ASan构建断言崩溃（lowering再收养已解析下标条目，caller侧幂等闸）。
- **v0.14.18：pinned staging换环**（已交付）——CopyStaged改八枚pinned钉住槽轮租（每次租用零CUDA调用、grow-to-fit一枚替换、槽组随流尾释放），并发换向不再共享单槽、大传输不再付宿主重分配；租还路径构造期捕获安全，为CUDA Graphs铺垫；Graphs（L2）经两轮对抗评审递延，重启条件三重（真实消费者＋零mint硬规则＋四项协议手术）。
- **v0.14.19：赋值侧广播**（已交付）——切片赋值value从严格同形放宽为广播兼容（逐维相等或1、右对齐，秩仍精确且具名拒绝）；CPU行走按广播跨步读（[1,N]值无自有零跨步）、CUDA支路非密集宿主值先密集化；与op=家族（0.14.17起同律）对齐，关闭0.14.8遗留。
- **v0.14.20：CUDA插件编译修复**（已交付）——0.14.18重构误切`CopyPeer`签名留下孤儿namespace致插件自0.14.18不可编译（Windows Debug从不链接插件、bench树两代未重建＝盲区），验收盒复扫抓住；nvcc与盒上（CUDA 12.1）双侧编译验证；复扫机制自此带修订合同与构建fail-fast。
- **v0.14.21：fancy-read下标糖**（已交付，tag v0.14.21）——导入tensor后下标配单个`int[]`即按位置选择（新原语`tensor.gather1d`的读取孪生、拷贝形态；谓词选择走`where`/scatter拼写、`argsort`置换即位置表；越界抛gather家族具名异常，复合形式编译期错误点名展开写法；写侧拒绝阶梯与读侧一致）。修复批：设备分派表把8字节元素种类在共享例程安装前别名成未绑定槽致`double`/`long` gather访问违例（ncc常量折叠与nvm双侧，守卫＝表构建期`AliasSlot` abort）、CUDA插件Windows Debug不可链接（cudart_static只按Release CRT出厂，插件全配置钉`/MD`）、张量语法lower节点无子节点致lambda捕获分析漏分类内部错误、fancy store错过lowering路径静默按句柄值错写。
- **v0.14.22：负下标位置**（已交付）——全语言下标位置共享`-len`到`len-1`值域与从尾计数律（数组多维、ref绑定元素、string字节、List `get`/`set`、混合切片标量轴），回绕只在解释点经单一helper`WrapSubscriptIndex`（切片store与复合store经`tensor.assignInto`视图路由汇聚同一收敛点）；数据载荷索引不回绕并有专项语料（fancy索引格、`oneHot` label、`removeAt`、`charAt`/`substring`、归约与排序`axis`拒负端）；切片端点维持独立from-end法；零长数组任何下标都抛、空串字节访问报空引用。顺带闭环切片lowering再收养已解析坐标的入口断言崩溃。D14数组特性延后项的负标量下标随本版销账。
- **v0.14.23：批量matmul与极值族**（已交付）——matmul前导维批处理（秩3起矩阵轴前各维构成批网格、两网格按右对齐广播规则配对、批轴相等或其一为1、其余具名抛出携两形状、秩1指回`dot`）；`maxAxis`/`minAxis`与`argmax`/`argmin`四种元素种类收齐公开（native自v0.13.7即服务四种类，本版补`.n`声明）；报错前缀统一为各臂具名动词；种子优先折叠律成文并机械钉死（以该轴首元素为种子、严格更大/更小才替换——开头NaN毒化、后到NaN不挑战、并列留较早，系语言有序比较律而非numpy的NaN传播）；修复`sum`秩1轴臂地雷（标量分支经`Array`声明返回、标量落数组槽首次使用即坏，改与极值臂一致具名抛出指回全归约，手册§19.3与已知限制长期互斥由此对齐）。手册§19.3/§19.4/§19.5中英同步；D14的max/min沿轴归约与批量matmul两随本版销账，D14至此全部销账。
- **v0.14.24：VM数组类型行空间预注册**（已交付）——运行绑定时（单线程窗口）物化自有完整数组类型行空间：先按原序复制模块编译期行（行下标不变，`as`转换下标同一律由此保持），再叠加预注册尾段——13个能跨流的元素种类（12标量原语＋`string`）×秩1..64共832行；VM六个行查找面（铸造、视图、格式化、流读、`as`、GC标记）全改读该运行期不变成员。两类缺陷同修：秩通用张量输出（相等掩码随实参秩、广播视图随目标秩）在程序未拼写该秩时死于铸造、`io`流跨进程读取（读者未声明写入方形状）死于`no array type registered`。行空间同时是流接受白名单：未知元素种类保持原诊断逐字节原文，`struct`/`class`元素行维持严格；uint16行下标空间超限绑定期显式抛出。手册判定non-surface（五类用户可见面均无变化）。

### 分支现状与挂账

- **现状（2026-12-19）**：v0.14.25完成收口合并——dev线`95d3e0b9`（含v0.13.18–v0.13.24）并入tensor-simd，合并基`72fee011`；裁决见docs/dev/v01425_dev_merge_design.md。dev线带来的点分多模块stdlib、泛型完善（四）（五）（六）、异常面与调试位置线随版生效；本线0.14.0–0.14.24交付面全部保留。CUDA腿在2×RTX 4090验收盒复跑为收尾项（本机无GPU时记录待验收）。
- **完成定义**：CPU＋CUDA双腿全量验收。CPU侧以全量ctest＋e2e绿为完成；CUDA侧按验收盒窗口门复跑，CUDA能力不降级到0.13.x。
- **验收盒**：2×RTX 4090 Ubuntu验收机（多GPU/长时验证按docs/dev/gate_tiering_design.md收口层调度；盒上常驻LLM推理服务，显存重的cuda语料走窗口门复跑）。
- **不排期**：`fp16`/`bf16`、`bool`元素种类、NN层级组合、autograd、ROCm/Metal均为显式递延或非目标，有真实消费者时单独立项。`bool`掩码现由比较结果配`tensor.where`承载；NN层级优先在标准库层用现有原语组合，成热路径瓶颈再下沉native；多后端已由设备分派表＋插件DLL预留。
- **编号与ABI**：本线最早的工作版本0.14.0（张量SIMD首批）已折叠入v0.13.7；其后分支以0.14.x独立推进至0.14.24，收口版接续为0.14.25。宿主ABI取17（本线设备选择器钩子；dev线维持13不变）；NCU取2.36（dev线最新minor）；设备ABI取3。合并后三者均为唯一真源。

---

## 0.14.x：语言面一致性批次（2026-12-20登记）

用户列出的语言面条目已逐条核对，判定、主流参考与设计建议见[docs/dev/language_surface_backlog_20261220.md](dev/language_surface_backlog_20261220.md)。全部排期落在0.14.x：

- **v0.14.26**（已交付2026-12-20）：枚举不再参与算术、移位与位运算（`Color.Red + Color.Green`编译期拒绝），有序比较、字符串拼接与枚举方法内`this`算术保留；规格§4.6.1中英同步，e2e四负一正钉住。
- **v0.14.27**（已交付2026-12-20）：下标与声明符收口——标量/struct/class的下标读、写与复合写统一编译拒绝（原形态运行期按空数组访问崩溃），数组、`Array<T>`、List、Dict、字符串字节与切片正向面保持；补`int a[3], b;`（b为`int`）与`int a, b[3];`的回归钉。
- **v0.14.28：前端表达式批**——顶层直接初始化首实参按表达式解析；`${...}`接受成员访问、调用与算术表达式。评审确认需要保留原文的插值通道、非强制比较读法的片段解析与受门的顶层error产生式，单独成批。
- **v0.14.29：值语义与对象协议批**——struct默认`toString`并参与字符串强转；`is`类型测试；值类型与`&`引用统一按值比较（方案2），覆盖struct字典键。
- **v0.14.30：分派批**——虚拟槽按签名（名字＋参数类型）绑定，允许子类新增同名重载；同签名覆盖必须写`override`（C#/Kotlin/Swift模型），随批评估NCU/ABI。
- **不排期**：`///`包围的多行注释块（非主流；`/* */`已覆盖多行，`///`若作文档行注释另立工具链议题）。

已确认解决、不再列入缺口：null字符串句柄（值类型，null禁止，native null读空串）、导入struct实例字段、跨模块枚举导入、跨模块同参数数重载、闭合实例化catch、引用类型数组不变量、`class C : Box<int>`继承实例化。开放叶子catch按设计维持名义类匹配；数组不变量是已裁定设计。

## 远期特性

- enum方法引用；多播委托；Func协变/逆变
- 底层实现的内存管理全面RAII化：智能指针替换文法/构建器中的裸 `new` 与自定义 `UniquePtr` 容器（EnNew/EnDelete宏已于2026-08-23移除）
- 历史文件注释语言迁移：后端/构建器历史文件（`EmitExprCast.cpp`、`ExprResolverGenericInstantiation.cpp`等）的中文注释与文件头整文件转英（0.13.15收官评审递延的卫生任务；当版新增行已当场转英）
- 基于LLVM的本地字节码生成编译器
- 包管理器：模块依赖管理（阶段11延后项）
- 数组特性延后项（0.12.7裁定登记，见docs/dev/array_tensor_design.md D14）：已全部销账——slice表达式作赋值目标随v0.14.8、负标量下标随v0.14.22、max/min沿轴归约与批量matmul（前导维广播语义）随v0.14.23交付（tensor-simd线条目，随该线并入主线生效）
- WEB框架功能扩张项（2026-11-23登记）：路由级中间件与路由分组已随v0.13.13c清偿（见「0.13.x线」的v0.13.13c条目）；正文其余未做特性以docs/dev/web_framework_design.md第九章为准，不逐条展开（条目粒度与正文异构，双处登记会漂移）。
- 标准库大文件改多模块包（2026-11-19登记；首拆`http`已随v0.13.14d落地、七包拆分已随v0.13.18完成）：拆分一个既有大文件的四笔代价里，代价1（公开类限定拼写改`包.子模块.类`、语料import行重排）与代价2（兄弟模块循环import编译期硬拒，须先钉互引矩阵再裁无环分层）是每次都要付的用户面与语言面价格；代价3（预置包构建单层glob）已随v0.13.14d的逐单元通用arm清偿；代价4（同名叶子遮蔽点分拼写绑不上）已随v2.26导入碰撞政策清偿（2026-12-08第四次合并），布局判定式`(无环)∧(各模块≤500)∧(无同名遮蔽)`保留为可读性硬约束。每包拆分前先跑`tools/stdlib_module_graph.py`实测互引矩阵钉拆点再裁用户面。后续候选：`stdlib/regex.n`（八枚SCC矩阵留档`temp/t6_graph_regex.txt`，无环分层不构成障碍）、视需要的`stdlib/web.n`包级核、http核心接口化再切transport层（docs/dev/http_pkg_split_design.md的D-5，携自身API演进理由的独立候选，不为文件行数立项）。
- 顶层`protected`放宽到同包：已随v0.13.18交付（D5.2结案），见「0.13.x线」的v0.13.18条目。
- 字符串维持特化存储＋装箱进`Object`（2026-11-01设计结论，取代原「基于class的字符串实现」）：字符串存放在独立存储中，句柄与堆索引共用一个空间因而冲突，装箱是唯一不动物理布局的一致性方案（Go的`any`对字符串同样是装箱）；免装箱的替代路线（并入对象堆、带标签引用）成本远超收益，如要评估须单独立项
- LSP支持：VS Code / JetBrains协议（用户指示2026-08-21：最后实施）
- Linux/macOS打包发布：Windows zip + NSIS（CPack）已于2026-08-26落地；Linux移植与便携归档打包（`NLang-<version>-linux64.tar.gz`）已随tensor-simd线v0.14.10、v0.14.14交付（随该线并入主线生效），CI构建TGZ/DEB仍待排；macOS未启动
- 安装包组件化（tools-only / IDE-only）与捆绑VC++运行库（/MT或vc_redist）
- 文档子系统延后项：①片段审计扩展到specification/vm-architecture的**运行**审计（约68个bare围栏块的**标签分类**已由2026-08-30导航细化+语法高亮轮吸收；运行审计仍延后）；②站点语言政策决策（含用户2026-08-30指示的中英双站方向——机制选型mkdocs-static-i18n vs每locale独立build，后者对file:// 离线更稳）

---

## 实施优先级

| 优先级 | 阶段 | 说明 |
|--------|------|------|
| P4 | LSP支持 | 最后实施（用户指示2026-08-21） |

## 文档索引

| 文档 | 说明 |
|------|------|
| docs/user_manual/{zh,en}/specification/ | NLang语言规范（语言、标准库、二进制格式、参考页），带§ 条款编号，中英双树各70页 |
| docs/user_manual/{zh,en}/vm-architecture/ | VM架构设计（编译管线、堆布局、GC算法、指令集、库机制），一章一页16篇，中英双树 |
