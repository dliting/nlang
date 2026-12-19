# master并入dev：双线合并设计（2026-12-02立档，2026-12-07按范围调整全面改版）

## 一、性质与完成判据

这不是一次新功能，是把两条各自已经停靠的开发线并回一条：

- **dev线**：v0.13.13c（2026-12-01成版）——web路由组、按路由登记的中间件链与登记返回的路由行；v0.13.14d（tag打在`ecd41f40`上、推送在2026-12-02）——点分多模块包的语言面与源布局、`stdlib/http.n`首拆为包模块`http`＋子模块`http.client`、标准库模块图拆分分析脚本、门禁帽的下限说明与失败样本输出、陈旧工具守卫改为按git自己的声明取输入集。此后dev进入0.13.17的排期与合并准备（本文与其实施计划）。
- **master线**：v0.13.14（泛型完善一）、v0.13.15（泛型完善二）与**v0.13.16（泛型完善三：描述符实参种类模型v2，2026-12-06交付、tag`v0.13.16`已打）**——泛型基类与继承周期守卫、描述符拼写与两阶段调用点推断、种类模型v2（RTK_Interface/RTK_Func实参种类、implements遍历、装箱新形状）、嵌套描述符键空间归一与秩≥2切分修复（M-1批）、sized分配对带类型实参头的准入、ncu线格式2.23→2.32、web拆除期挂起流取消与cookie值校验、e2e清单物理拆分为`tests/e2e/families/`71族文件、T0影响映射的e2e-uses内容谓词、门禁参考计时表按构型整块重录。

分叉点`ab729541`就是tag`v0.13.13b`（2026-11-30）。按2026-12-07晚实测：master领先**100条**（`ab729541..906dec7c`），dev领先50条（`ab729541..HEAD`，当日dev HEAD`7250e51a`）。master线的版本锚全部在位：tag`v0.13.15`打在`d5b774a9`，tag`v0.13.16`打在`906dec7c`，且`master`分支此刻就停在`906dec7c`——**合并对象就是v0.13.16标签所指的那份树**。

**合并版本按用户裁决定为v0.13.17**；roadmap上原排期的v0.13.17（标准库超限源逐包改多模块包＋顶层`protected`放宽到同包）改排**v0.13.18+**。

**完成判据**（缺一不算合完）：三树重新configure＋全量重建后ctest全绿（三树Debug ctest即断言构建的冒烟面——Debug配置断言启用）、e2e串行全绿、IDE树全量ctest通过（编译器、导入面与预置包都变了）、参考计时表按构型整块取舍、需补行的构型在合并树重录、`check-complete`/`check-orphans`/`check-timeouts`三树全过、手册五类漂移清零并刷新同步基线、双线roadmap收口成一份、**master线的`docs/roadmap.md`同步为与本分支一致**、`VERSION`与CHANGELOG中英成对自洽。合并只落本地提交，推送、tag、制品与本地部署仍留发布时点并另行确认。

## 二、合并前置与裁决原则

1. **裁决原则（用户2026-12-07指示）**：解冲突从系统角度考虑问题，语言特性和工具链功能不需要向下兼容，合理性优先。落到操作上：冲突两侧谁描述的是合并后树的正确行为就取谁，不用「另一侧还没跟上」当保留旧行为的理由；dev带进来的语言面（http子模块拼写、诊断钉片段取向）与master带进来的语言面（属主限定的新诊断文案、泛型修复）在合并树里只保留一套正确语义，不为兼容任何一侧的旧拼写留桥。本设计的每条逐文件裁决都按这条原则复核过。
2. 工作树里另一会话的未提交面不在合并面上：`docs/dev/README.md`未暂存14行（新起的「资源与非GC内存设计线」一节）、`docs/dev/memory_resource_design.md`、`public/`、`.playwright-mcp/`、`t36chk/`、`grep.exe.stackdump`（临时崩溃产物，不处置）全是本地独占。实测master自分叉以来没碰过`docs/dev/README.md`，git因此不会因它拒绝合并，本批也不得暂存它。改该文件的索引行（第四节改号的一处）时先把那份未暂存diff存成补丁、恢复HEAD内容、改完提交该路径、再把补丁apply回去。
3. v0.13.14d已按自己的流程收尾（tag已打已推），不得把合并与那批混提，否则门禁结果无法归因。
4. 泄漏扫描对旧tip已通过；并入范围扩大到`906dec7c`后要在合并当日对`ab729541..<合并对象锚>`（＝tag`v0.13.16`所指提交，见§二.5）**重跑一次**，确认带进版本库的文档仍只有`docs/dev/`下的设计文档（新增的含`generic_kind_model_v2_design.md`等六份）、没有`CLAUDE.md`与`docs/superpowers/`。新增的六份master设计文档要在`docs/dev/README.md`的索引里补行。
5. **合并对象（2026-12-07用户裁定）**：并入master线`v0.13.16`标签所指提交及其之前的全部已提交工作，当日实测即`906dec7c`＝`master`分支当前位置＝tag`v0.13.16`所指提交，三者同一。**本合并不等master线的发布检查点**（用户明示「当前合并工作不用等master发布0.13.16」）；master线的推送/Release/部署由master线自己的会话按其流程做，与本批互不阻塞。合并当日先`git rev-parse v0.13.16`钉合并对象锚（tag不可变、不随分支移动），再核`git rev-parse master`：仍是`906dec7c`时本文数字直接可用；master分支若已在tag之上前进，**不扩范围、不触发重预演**（合并对象是tag所指提交，分支移动不改它）——仅在执行报告记一笔：当日tip短哈希、前进条数、按名核查其触面是否波及11个冲突路径与手册页（2026-12-08实测形态：tip`7139e62e`，恰2条docs-only提交——泛型完善四的类型参数约束大纲设计及其评审勘误，只触`docs/dev/generic_constraints_design.md`，不触11个冲突路径与手册页；dev侧roadmap不含它们，由master线后续合并点自然消解）。只有用户扩大范围（重锚到新tag或明示并入新tip）才对该新对象重跑预演、七枚搬移名扫描、冲突hunk转储与计数，并重判SYNC待判清单与MISSING行数——不得把本文数字整体平移到未预演的对象上。dev侧行锚（hunk行号、改号表十处）按`7250e51a`实测，dev线每前进一步整体平移，验收判据是「该处内容在合并结果里在位」，不是行号相等。
6. 合并形态：`git merge --no-ff 906dec7c`，合并提交留在dev上；master分支本身不动，master线继续在master树上走。

## 三、冲突面（2026-12-07按dev HEAD`7250e51a`×tip`906dec7c`预演实测，不是估计）

预演（旧式`git merge-tree`）给出349个段落，**10个文件带冲突标记、12个hunk**；按`git merge-file --diff3`三方重建口径（本节hunk归属权威）同为12个hunk、逐文件分布相同——本配对两个口径首次一致，合并当日重跑后仍要分口径对数。两侧都改过而能干净合并的另有28个文件（第二类逐条处置）；master单方面新增约150个e2e语料文件（含families/01-71族清单）、12份新源文件、6份设计文档。判定按预演转储的段落边界机读（`temp/t37_survey16.py`／`t37_census16.py`／`t37_conflicts16.py`），不按`<<<<<<<`肉眼扫。合并当日重跑预演，本节数字只作方法记录。

### 第一类：带标记的10个文件＋modify/delete的`tests/e2e/manifest.txt`（共11个冲突路径）

- **`VERSION`**：`0.13.14d`对`0.13.16`，按第四节写`0.13.17`。
- **`CHANGELOG.md`与`CHANGELOG.zh-CN.md`**（各1个hunk）：dev在顶部有`[0.13.14d]`、`[0.13.13c]`等段，master在同位置有`[0.13.16]`（2026-12-06）、`[0.13.15]`、`[0.13.14]`段。两套记录互不覆盖，冲突只是因为都动在文件顶部。取两侧段落的并集并按**版本号**倒序排，不能按日期倒序：合并后顺序为`[0.13.17]`（本次新开，写合并本身的用户可见面）、`[0.13.16]`、`[0.13.15]`、`[0.13.14d]`、`[0.13.14]`、`[0.13.13c]`、`[0.13.13b]`……实测dev侧缺`[0.13.16]`/`[0.13.15]`/`[0.13.14]`三段、master侧缺`[0.13.14d]`/`[0.13.13c]`两段，并集后两套记录都不丢。段首格式两侧已统一为`## [版本] - 日期`。中文版`[0.13.13b]`段的双份问题与本轮范围无关（两线各自补译发生在分叉之后、两个tip之前），裁决不变：**中文版只留dev侧那份**——实测手册zh面「修饰符」14处对「修饰词」0处、「限定名」71处对「限定拼写」2处、「文件作用域」3处对「文件级作用域」0处；dev那份里孤立的一处「二义性」按手册主用的「歧义」改掉。两份文件最终都按段首行版本号严格递减复核。
- **`docs/roadmap.md`（两个hunk，都在版本条目区）**：以两侧并集为骨架、按版本序组装，逐hunk双侧都取，不靠自动合并。归属已按逐条`git grep`实测（`temp/t37_conflicts16.txt`）：
  - 第一个hunk：dev侧是v0.13.14d的已交付条目（含D-10盲区挂账段）与0.13.17的两条计划条目（同包访问档位、stdlib拆分）；master侧是「2026-11-27重判（实施计划期干净对照探针击穿M族判据）」子条目＋**v0.13.15整条**＋**v0.13.16整条**（含「已交付2026-12-06」状态、NCU v2.30→2.32、M-1批的5/6/7三条实施期补记）。两拨都留，按版本序组装：重判子条目挂在v0.13.14条目区（它纠正的就是那区的M族判据），v0.13.14d、v0.13.15、v0.13.16条目按版本号递增排列，dev的两条计划条目改号0.13.18后排在其后（第四节）。
  - 第二个hunk：打磨批两侧不同——dev侧4项（第4项「泛型元素定长数组的创建形态」仍挂为已知限制§24），master侧3项（第4项已随0.13.16交付——M-1 Task 3的`Head<Args>[dims]`任意秩含限定头准入，条目移出并注明）。**取master的3项版**：合并树里该项已交付，dev的旧文案描述的是合并后不再成立的限制，按裁决原则不留。「维持『不做』三项」两侧逐字相同，任取。dev臂里还装着四条master没有的条目：三条门禁挂账（「门禁参考计时的跨机补录」「门禁性能环境的系数长跑」「Release构型参考行的补齐」）与「限定符是类名或枚举名时，成员缺失没有候选可点名」。门禁三条**随master删净、不留孤条**——master按2026-11-25裁定已把挂账唯一登记面迁到`docs/dev/gate_timing_design.md`第13节；dev在「跨机补录」行尾追加的录制来源元数据登记（计时表行内不记并行度、机器独占与录制轮标识，混轮无从校验，须与跨机补录一并补齐）是master删除时未见的新事实，必须在合并提交落成之前续写到第13节「跨机补录」条目之下（第六节第4步）。限定符候选条是dev独有登记，**保留**。v0.13.19＋条目两侧逐字相同、已落在本hunk之外的公共区，无需去重动作；若合并当日几何变动把它卷进冲突臂，按旧案取`.our`并重跑改号扫描。
  - 改号面按第四节：dev的0.13.17计划条目改列v0.13.18；master带进来的条目里写「0.13.16」「0.13.15」的地方一律不动（它们已成版）；新增一条v0.13.17（合并发布）已交付条目。
  - 落在干净hunk里的单方面新增仍要逐条过目：master带进来的设计文档引用（如`generic_kind_model_v2_design.md`）与远期清单行，引用的文件名要在合并后的源码树里真实存在。
- **`docs/user_manual/SYNC_BASELINE`**：dev`f66cf2440b00`对master`98ef1e98430c`。合并提交记不下自己的哈希，基线由合并之后的下一次手册提交承载；合并提交里先保留dev值。检查工具按`git log <基线>..HEAD`列待判提交、只跳过纯基线推进（`tools/manual_sync_check.py:94`与`:99`），保留dev值就把master自分叉以来的手册相关提交全部重新列入清单。按本配对实测：master自分叉以来触碰`docs/user_manual`的提交20条，其中纯基线推进9条（被跳过）；工具将列约91条待判（`report()`按`git log`全量列条、不按路径过滤——100条非纯基线全部列出），其中触碰手册页的11条需细读，其余判定形态多为「确认已被合并树手册页体现」；dev侧自其基线`f66cf244`以来非纯基线为roadmap镜像提交与本文及实施计划的立档提交等少数几条；加合并提交自身。**合并当日按两个tip现算实数**，不沿用本文计数。判定成本低的原因不变：master线自己的用户可见面已由它自己判过并写进它带进来的手册页，这些条目的判定形态是「确认已被体现」而非新写手册。
- **`docs/user_manual/{en,zh}/specification/index.md`**：规格版本句一侧写`0.13.14d`一侧写`0.13.16`，中英两处都写`0.13.17`。
- **`docs/user_manual/en/specification/library/27-web.md`**（zh同页本轮干净合并、50个hunk）：master对该页的改动实测四拨——登记报错段落的行宽重排（含`use`/`useSessions`两条报错拼单行）、拆除期挂起流取消的增写（流式应答经body channel关闭唤醒`ChannelClosedException`、重建后的plain body随错误体下发）、`setCookie`值校验增写（RFC 6265可打印ASCII、拒`;`走私属性）、两条诊断文案改写（`web: next() called more than once`→`web.RequestContext.next: called more than once.`；form body一条改`web.form.Form:`前缀带句号）；dev侧同段落插的是按路由登记的报错引文（`web.App.use:`/`web.App.useSessions:`两条）。裁决：**以master重排后的文本为骨架**（它是合并树里代码的真实行为），把dev的报错引文按行宽织入原位；不拼两段旧文本。zh页核对它确实同时含两侧语义，缺则补，中英成对落地。
- **`tests/e2e/manifest.txt`（modify/delete冲突）**：master已把清单物理拆分为`tests/e2e/families/`下71个族文件（行格式`名称 期望退出码 [+stdout]`，注释块承载语义说明），dev对旧manifest自分叉以来的增量要**移植进族文件**而非恢复旧文件：实测增量是4条新语料（`stdlib_web_route_handle`、`stdlib_web_route_use`、`stdlib_web_group`、`stdlib_web_group_conflict`，各带注释块与空行分隔，落在web族）＋`stdlib_web_qualified_names`注释块的一处改写（dev把「flat library package…needs Task 8's multi-module layout」的旧说法更新为「library package together with its sub-modules…is pinned here only by」的新事实）。移植时69-web族里`stdlib_web_qualified_names`的注释块**取dev的新措辞**（它描述的是合并后树的形态），4条新语料按族文件既有格式补行；master拆分时删掉的三条语料（`boxed_arg_struct_reject`、`err_generic_fn_type_args`、`func_object_box_reject`）不复活。合并后按族文件合计「非注释非空行」实数核对清单规模。
- **`tests/gate_time_reference.txt`（两个hunk）**：按该表头自己写明的双线合并规则处置——只取一侧的整个构型块，或取侧之后立刻重录该构型，不得逐行取侧。按(构型,条目)行级实测：dev整表577行、master整表572行。master对本轮起点的三块ctest构型又做了一轮整块重录（如`nd_resolve_stress_tests`的`ctest-Debug`从112.78改78.28、`gate_time_check_selftest`从7.17改5.90），dev侧新增仍是三枚新条目（`e2e_runner_failure_detail`、`e2e_runner_stale_tool_inputs`、`stdlib_module_graph_selftest`）×三构型＝9行，master表对这3枚实测0行。因此**取master的三个ctest构型块为起点**（`ctest-Release`块两侧零改动、沿用），`e2e-Debug`/`e2e-ASan`零改动沿用，`e2e-Release`取master侧（多一行`stdlib_regex_size`）。合并批本就要跑三树ctest与e2e串行；重录按构型整块办：**三个ctest构型块（Debug/IDE/ASan）用首轮批自己的junit整块重录**——腿集合与表头写明的T1-debug-unit/T1-ide-ctest/T1-asan-unit一致，`record`对无default行的构型增补缺失行、已有行原位刷新（`apply_record`实测语义），9行MISSING由此落表、表行数恰581；**`ctest-Release`与三个e2e构型沿用master块**——它们无缺失行、各自是master收口轮的整块，而`gate_tier.sh`从不传`--record-out`，e2e构型的官方录制输入是批外全清单runner扫荡（ASan全量小时级），不为不缺行的构型付这笔成本；若正式批出现e2e超时/超预算红且取证指向合并代码变慢，对肇事构型按表头官方序列跑一场批外扫荡重录该块（命令形态进实施计划）。一轮之内不混轮按构型内计。重录之前的首轮批次里这9行MISSING是计划内中间态（第五节），不得为此手工缝进别的机时的读数。
- **`tools/test_impact.py`**（1个hunk，但属语义冲突，已按裁决原则实测裁定）：冲突落在`tests/**`测试源直选分支的同一行——dev把裸stem剥掉`test_`前缀再入集合（注释论证：ctest条目名带`_tests`后缀或裸名、从不带`test_`前缀，裸stem正则选不中任何条目）；master同位置改成`re.escape(stem)`整stem加转义，注释断言「stem就是ctest条目名本身」。**两侧对命名约定的断言一真一假，可机判**：master自己的`tests/CMakeLists.txt`对`test_cast_chain.cpp`注册的是`add_test(NAME cast_chain_tests COMMAND test_cast_chain)`，且全表`add_test(NAME test_*`条目实测为0——「条目名从不带`test_`前缀」成立、master的断言在其自己的树上即为假，其写法对`test_cast_chain.cpp`产出的正则选不中它自己的条目（影响映射对该文件的直改静默漏选自家单测，保守兜底只在无族行时触发，此处族表也无该行，属真实缺口）。**合并版取dev的剥前缀行为＋master的转义卫生**：`unit_parts.add(re.escape(stem[len("test_"):]))`，注释只写已证事实——全表无`add_test(NAME test_*`条目、转义防文件名里的正则元字符；**不得**写「剥前缀stem即条目名核心子串」的普遍断言：实测两tip各17/122枚`test_`前缀源的剥前缀stem在全表207枚条目里0命中（13枚`test_debugger_*`族源条目实为`debugger_tests`等分组名），直改这些文件时影响映射选零个测试——两侧既有缺口、非合并引入，与上条缺陷一并列入第七节通报。master工具的整体结构（e2e-uses内容谓词、`corpus_loader`、输出正则预算、CR守卫）是superset，照单全收；两侧对该文件的测试（`test_impact_test.py`，579个双侧hunk）合并后重跑，按新行为钉住。**master侧的这条缺陷要单独立档告知master线**（第七节），不替master线改它的树。合并树里dev侧幸存的两处旧注释（文件头与该分支的行内注释）同样载有上述被禁断言，随裁定同批改写为已证事实（命令与判据进实施计划）。

### 第二类：git不报冲突、合并后会静默丢内容或错位的内容（本轮28个双侧干净文件，逐类点名）

- **master删除、dev未改的三枚语料**：git按master删除处理。实测dev自分叉以来没碰过这三份，取删除成立。
- **`stdlib/web.n`**（双侧105个hunk）：master在`RequestContext`补拆除取消与cookie值拒绝、在`App`补拆除收尾；dev加路由组与按路由中间件链。文本能干净合并，但必须按语义读一遍：dev的中间件链是否覆盖master补的拆除路径、master的拆除是否会释放dev新增的按路由资源。禁止「取一边」。
- **`stdlib/http.n`**（双侧68个hunk）：master的六处改动全部落在`class HttpConn`内部，`HttpConn`仍在`stdlib/http.n`；dev把`HttpClient`与六枚自由函数下沉为`stdlib/http/client.n`。合并后核对master新加的`HttpConn`行为有没有被子模块拆分截断（客户端侧连接复用路径在`client.n`）。
- **编译器名称解析面**：dev改过`ExprResolver.h`与`ExprResolverQualified/StdLib/Types.cpp`、`BuildEnvironment.h/.cpp`（双侧766/477个hunk），master新增`ExprResolverGenericEdges/Miss/Rewrite.cpp`、`InheritanceCycleGuard.hpp`、`EmitExprCastBox.cpp`、`NcuLinkerRecords.*`、`ModuleBuilderScriptEntries.cpp`与四份`VmExecutorOps*`。合并后重审两件事：dev挂在旧发射点上的同源判定与D-9/D-10注记是否仍与master的新分派点同源；泛型装箱的新形状会不会让dev的档位判定与候选过滤漏臂。结论写回roadmap挂账条。
- **e2e runner与门禁工具族**：master为families拆分重写了`tests/e2e/run_e2e_tests.py`的清单装配（双侧154个hunk），dev对它的陈旧包守卫（`stdlib/*/*.n`通用pattern）、超时旗标与scratch标签行为是本轮必须存活的语义；合并后逐行为核对（runner读主清单的注释形态、族glob排序、`--timeout`、`NLANG_E2E_SCRATCH_TAG`）。`tools/gate_freshness.py`（43）/`gate_freshness_test.py`（1101）、`gate_time_measure.py`（38）/`gate_time_table.py`（103）、`test_families.txt`（95：dev的`stdlib_http src stdlib/http/*.n`行＋master的`stabilizer`两行，四行都要在且族名不串）、`impact_content_cases.py`——合并后把这些工具自带的单元测试亲手跑一遍取真结果。
- **两枚web语料**：`stdlib_web_middleware_styles.n`（双侧197个hunk）与`stdlib_web_form_urlencoded.n`（9个）。dev侧全是http包拆分的拼写改写；master侧改期望文本并新增两条腿（`legStreamCancelledByErrorStage`、`legSetCookieRejectsSmuggledValue`）。**本类会让合并批立刻变红的地方**：master新增行仍写旧拼写，实测合并后残留3行裸`http.get(...)`（恰为七名扫描的全部命中，master自分叉以来新增19789行里再无别处）。dev的顶层自由函数已全部下沉，这3行在合并树里绑不上，该语料编译失败、e2e族当场红一轮。改法就是把这3行改成`http.client.get(...)`；语料的`import http.client;`由dev侧带进、已在位。这两枚语料的manifest行只带期望退出码、无第三列，成败全靠语料内部断言，验收即「改完跑通到rc=0」。
- **master改名的诊断文案与被钉住的旧句**：master移走的引号文本（`web.RequestContext.next:`、`web.form.Form:`、泛型误用新句、cookie值拒绝纯新增）在tip整树的新写法已就位。dev侧唯一会被打断的钉是**`tests/e2e/stdlib_web_route_use.n:221`**钉着削掉前缀的短片段`"next() called more than once"`——master新句里既无`next()`也无括号对，短片段不再是新句子串，该语料C腿断言不符、红一轮。改法按该语料自己第144行写明的取向把钉收窄成`called more than once`（新旧两句都含它，随属主改名也不红）；不采纳「改成master新整句」，那等于把宽松钉法换成绑死属主文案的钉法。合并后按三个口径复核覆盖面：dev语料引号文本逐个核「分叉点发射过、tip不再发射」；整树扫dev的tests/docs/examples还钉着旧句的位置；片段级扫把编译器侧发射点一并计入。
- **`tests/test_compiler/test_module_import.cpp`**（双侧419个hunk）：dev的模块变量与包可达性用例族、master的泛型声明与装箱用例族写进同一套件的相邻位置，合并后按case名逐条核对既没互相覆盖也没有同名case；档位改造挂账的`qualifiedPrivateTypeMissWithSubmoduleImportedStaysSilent`拆分仍未做（排在v0.13.18）。
- **master新增的`tests/vm/test_cast_chain.cpp`与`tests/CMakeLists.txt`**（双侧56个hunk）：注册并集核对；该文件的条目名`cast_chain_tests`就是第一类`test_impact.py`裁定的命名证据，保持一致。
- **两侧都改过而干净合并的手册页**：en与zh的`packages.md`（双侧123/50个hunk）、`class.md`（620/346）、`23-http.md`（13/9）、zh的`27-web.md`（50）。master写泛型基类与装箱的可见性、种类模型v2的静态面，dev写点分包与访问档位，两拨事实落在相邻段落里，要按「用户能依赖什么」通读，确认中英成对、无重复、无矛盾。
- **`docs/dev/web_framework_design.md`**（双侧20个hunk）：dev给路由级中间件与分组等条目补「已交付」状态行，master把`next()`重入诊断文本改成带属主前缀的新写法。合并后该页写的诊断文本要与合并后的代码逐字一致，dev的状态行按事实保留。
- **master带来的六份设计文档与新源文件**：在`docs/dev/README.md`索引补行；新源文件（`NcuLinkerRecords.*`、`VmExecutorOps*`、`EmitExprCastBox.cpp`等）随git自动并入，靠门禁批验证。

## 四、版本号裁决

**用户裁决原文**。2026-12-02：「合并来自master的v0.13.15及之前的提交，合并版本定为v0.13.17。原v0.13.17改为v0.13.18+」。2026-12-07范围调整：「v0.13.17合并master v0.13.16截至目前提交的所有工作」；同日裁定v0.13.16**仍从master发版**（tag已打在`906dec7c`，发布检查点归master线会话），dev的0.13.17**完整包含同一工作面**；合并不等master发布；合并完成后把master线的`docs/roadmap.md`同步为与本分支一致。裁决原则见第二节第1条（合理性优先、不向下兼容）。

落地面，一次收齐：

1. `VERSION`写`0.13.17`；
2. `CHANGELOG.md`与`CHANGELOG.zh-CN.md`顶部新开`[0.13.17]`段（写合并本身的用户可见面，含master线0.13.14/0.13.15/0.13.16全部面的并入、http子模块拼写、families清单拆分、NCU 2.32、诊断文案改名），并按第三节`CHANGELOG`条目的排序清单保留其下的`[0.13.16]`、`[0.13.15]`、`[0.13.14d]`、`[0.13.14]`、`[0.13.13c]`五段；`[0.13.16]`段随master原样进（它在master线上已成版，文本不改写）；`[0.13.13b]`段在hunk之外由git自动保留（英文版）；中文版`[0.13.13b]`按第三节裁决留dev侧那份并归一「二义性」。两份都按段首行版本号严格递减复核；
3. 手册en/zh`specification/index.md`的规格版本句写`0.13.17`；
4. `docs/roadmap.md`新增v0.13.17已交付条目（写明这是第四次双线合并、并入master线的0.13.14/0.13.15/0.13.16全部面；写明**0.13.16的版本号与发布归master线**——tag`v0.13.16`打在其自己的提交上、与dev线无冲突，dev侧不重排、不占号、不宣称该号），原v0.13.17计划条目改号v0.13.18；
5. 原v0.13.17的引用逐处改号，实测dev侧共十处（按`7250e51a`）：`docs/dev/README.md:122`、`docs/dev/stdlib_module_split_design.md:3`与`:286`、roadmap七行（`:175`、`:218`、`:223`、`:229`、`:238`、`:267`、`:270`，其中`:229`是v0.13.19＋条目里的排期叙述）。执行时按当日HEAD重列（`git grep -n -F v0.13.17 -- docs/`），逐处判句子陈述的是未来排期（随改号走）还是已发生的事实（不动）：本文与实施计划对`v0.13.17`的自身陈述属后者，不随改号走。master带进来的`docs/dev/generic_kind_model_v2_design.md:66`写「dev线0.13.17/18范围」——它陈述的正是dev线的排期，合并后仍然为真，**不动**。十处句子里「编号可由用户改排」的开放措辞按本次裁决改写。

**线格式与宿主ABI**：分叉点NCU 2.23，dev自分叉以来没动`include/nlang/core/CompiledModule.h`（实测dev tip仍为`NCU_FORMAT_MINOR = 23`），master抬到**2.32**（实测master tip`NCU_FORMAT_MAJOR = 2`、`NCU_FORMAT_MINOR = 32`；0.13.14/0.13.15六抬到2.29、0.13.16两抬到2.32）。合并直接取master的2.32，无需裁决；dev零ABI增量。手册的ncu一章master已随0.13.15/0.13.16写全、dev未碰，不存在章号位移静默丢弃的情形（两侧手册文件清单合并当日复核）。

## 五、门禁工具与合并批

- 两套门禁工具在本线都已就位。合并后要把工具自带的单元测试亲手跑一遍取真结果：`tools/gate_freshness_test.py`、`tools/gate_time_check.py`自测族、`tools/test_impact_test.py`（按第一类裁定的新行为），以及表内守卫条目`gate_tier_smoke`、`nlang_gate_time_selftest`、`gate_time_check_selftest`。
- 合并批按发布级收齐，但**分两批跑，因为参考计时表取master块起步，首轮批次设计上必在`T-guards-complete`报9行MISSING（实测复核：三枚dev新条目×三ctest构型，master表0行），那是计划内中间态而不是回归**。`tools/gate_time_guards.py:89-101`对「枚举里有、表里无」逐条产出MISSING并计入红判决。**首轮批次不会中途夭折**：`tools/gate_tier.sh`的腿装配「所有腿无论先前红绿都跑、批末聚合判决」（`:882`注释与`:916-937`判决循环实测），`leg()`把gate.sh的退出码如实上抛（`:213-215`），红腿只影响批末rc、不截断后续腿——因此首轮批次跑完即得三个ctest构型整块重录所需的全部junit。首轮腿单（`T2`层装配）：三树（Debug/IDE/ASan）重新configure＋全量重建可并行（三树**都建Debug配置**——ctest腿硬编码`-C Debug`、ASan e2e腿吃各树`/Debug/`二进制、新鲜度前置腿按Debug查；build-dev的Release由批内`T2-release-build`腿自建）；三树ctest串行；e2e Debug串行一次；IDE树全量ctest（含Qt族）；手册docs五腿与同步判定；asan-e2e-full、release-build、release-e2e、perf与carrier腿；慢测试（单项>30s）。三树Debug ctest即断言构建的冒烟面（Debug配置断言启用，两tip无独立assert腿或条目）。这一批**预期且只容许**那9行MISSING、三个ctest构型的「条目数−参考行数」各差3，其余任何腿红都按真回归处置。随后整块重录三个ctest构型块→**重新configure全部腿树**（TIMEOUT帽与CTestTestfile都是configure期快照）→重跑同一套腿单成**正式批**：「任一条腿红，整批作废重扫」只对正式批生效，对外报绿的也是这一批。`gate_tier.sh`只接`--master-tree`、`--asan-tree`、`--ide-tree`三个目录参数；Release配置腿在master树上跑`ctest -C Release`与Release e2e。
- 合并之后checkout会重写mtime，陈旧守卫据此会误报竞态；`tests/CTestTestfile.cmake`是configure期快照，不重configure就不会出现master新增语料的条目。重建前必须重新configure全部腿树，重建后核对条目数与参考表相应构型的行数一致（首轮该差值对三个ctest构型各为3，即计划内缺口）。
- 慢测试与手册docs五腿只在批次内跑（两批各一次）；推送、tag、cpack制品与`d:/dev/nlang`本地部署不在本批，留发布时点另行确认。

## 六、执行顺序（详细设计留给实施计划）

1. 合并当日先`git rev-parse v0.13.16`钉合并对象锚（本文按`906dec7c`取），按§二.5分支前进预案核`git rev-parse master`实值（分支前进不扩范围、不触发重预演，记一笔即可），对该锚重跑预演与七枚搬移名扫描，按当日dev HEAD重列dev侧锚点与第四节第5条的改号表，重跑泄漏扫描，按本节逐类复核，数字以当日为准；
2. `git merge --no-ff <合并对象锚>`（＝tag`v0.13.16`所指提交），先解第三节的10个标记文件；roadmap当场办三件事——门禁三条挂账随master删净且dev的录制来源登记在合并提交落成之前续写进`gate_timing_design.md`第13节、打磨批取master3项版、限定符候选条保留；中文版`CHANGELOG`的`[0.13.13b]`按第三节裁决只留dev侧那份；`test_impact.py`按第一类裁定落`re.escape(stem[len("test_"):])`；manifest.txt的modify/delete按「移植进families/69-web.txt」处置（4条新语料＋`stdlib_web_qualified_names`注释块取dev新措辞）；
3. 第二类的语义复核（web.n/http.n、名称解析发射点族、runner与门禁工具族、四枚测试与文档、六页手册），其中两处文本要在进全批之前改掉，否则e2e族先红一轮：`stdlib_web_middleware_styles.n`那3行裸`http.get`改成`http.client.get`，`stdlib_web_route_use.n:221`钉的片段收窄成`called more than once`；随后按影响映射跑受影响单测族与e2e族，再进全批；
4. 版本与记录面：`VERSION`、CHANGELOG中英（含`[0.13.16]`段随master进）、手册index中英、roadmap收口与改号；同一步里写`gate_timing_design.md`第13节的续登与`docs/dev/README.md`的索引补行（该文件带着另一会话的未暂存14行，按第二节第2条的补丁存取做法处理）；合并提交信息按当日事实重写（并入对象、版本、范围裁决与本次四项裁定），不以本文早先草稿为准；
5. 手册五类同步判定到清零，刷`SYNC_BASELINE`；
6. 合并批按第五节的划分跑首轮批次→按表整块重录三个ctest构型块→重新configure全部腿树→正式批，正式批全绿之后按循环完善流程做架构师视角复审；
7. **master线roadmap同步（用户2026-12-07要求）**：把dev收口后的`docs/roadmap.md`同步到master工作树——动手前先看master树的`git status`（另一会话可能持有未提交面，roadmap若在其列须先协调不得覆盖），落成一条仅含该文件的提交（`docs(roadmap): sync the merged roadmap from the dev line`一类），**只提交不推送**；master线对其余面的取舍（是否提前并dev）不在本批范围；
8. 提交（本地）；推送、tag、制品与本地部署待用户确认后另做；master侧`test_impact.py`缺陷与计时表重录事实随本批报告一并通报master线会话。

## 七、待用户确认

1. ~~v0.13.16保持原编号~~**已裁定（2026-12-07）**：0.13.16仍从master发版（tag已打在`906dec7c`），dev的0.13.17完整包含同一工作面，roadmap写明两线关系，不再悬置。
2. 合并批全绿之后**是否随即打`v0.13.17`标签并推送源码**。上次tag与push是单独授权的一次，本批不沿用；master线roadmap同步提交同样只落本地。
3. 本批会在报告里**通报master线三件事**：`tools/test_impact.py`的命名断言缺陷（dev侧已修，master侧树未动）、两tip各17枚分组族测试源直改时影响映射选零个测试的既有缺口（与上条同根——剥前缀stem对`debugger_tests`等分组条目名0命中）、master roadmap同步提交的落点。master线是否反向处理由其会话决定。
