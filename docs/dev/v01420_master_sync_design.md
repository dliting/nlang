# v0.14.20后 master同步合并概要设计

## 一、背景与目标

master线在tensor-simd基座（8af0af44，即v0147合并收口后的双线交点）之后演进79个提交（374文件，+15148/−2119行）：**v0.13.13a**补齐web缺口偿还与跨单元lambda默认实参，**v0.13.13b**落地模块级变量、折叠字段初始化器、null实参与Set/Dict.getOrDefault，**v0.13.14**落地泛型第一部分与线格式v2.24–2.26，外加委托修复与门禁工具链增量。

tensor-simd线同期交付0.14.10–0.14.20（170提交，314文件，+23386/−1716行）：Linux移植M1–M5收官、混合切片左值、张量设备路径与多GPU验收、0.14.20张量CUDA插件根修。

双线都改动了resolver的字段解析面、opcode表、门禁工具与CHANGELOG/版本阶梯。fancy-read下标糖（下一特性）要落在索引降低面上，而master的模块变量解析（FindCrossUnitModuleVarField）与泛型实例化已完成在同面动刀——先合并，单线承载后续特性，例行门禁全绿。

## 二、事实盘点

- 总面：master改374文件，tensor-simd改314文件，交集31文件（compiler/vm/core/include、门禁工具、CHANGELOG/VERSION/SYNC_BASELINE/手册索引）。
- 版本阶梯：master 0.13.13a/13b/14，分支0.14.10–0.14.20；roadmap既有编号说明（分支交付线0.14.x为准）裁决VERSION取0.14.20。
- 线格式：master NCU v2.24→2.26（泛型第一部分）；分支停在v2.23一侧的高位由master吸收，无分支独立版本增量。
- resolver字段面：ExprResolverMemberFields.cpp双线双改——master新增FindCrossUnitModuleVarField（跨单元模块变量裸名解析），分支把FindFieldInUsings的sName改const引用；两侧语义均须存活。
- stdlib：master的Set源形态类与Dict.getOrDefault声明面为新增；分支的tensor.n/web/json/formats包为分支独有。
- 手册：master仅动specification索引锚一行（0.13.14），分支动json/web/formats章节链接（0.14.20）；en/zh成对。
- 工具：master带来门禁计时账增量；分支带来gate_freshness/gate_time账增量——两侧账表并集。

## 三、方向与时机

- **方向**：tensor-simd工作树执行`git fetch origin master && git merge 72fee011`。循v0137/v0147"交付线并入master线"先例；origin经Clash恢复可达（2026-11-27起实证），本轮直接fetch origin而非本地路径。
- **时机**：分支0.14.20已收口推送（69b4d8e2链），合并前工作树干净。
- **执行者**：本会话（用户命令"先按自主开发流程合并master分支最新版本的提交"）。

## 四、冲突面分类与裁决

1. **CHANGELOG对**：最长公共后缀缝合，两侧版本阶梯全保留（0.14.20头部+master的0.13.14/13b/13a节原样）。
2. **VERSION**：取0.14.20（分支交付线，roadmap编号说明裁决）。
3. **SYNC_BASELINE**：取master尖72fee011——合并提交本身即两线各自认证过的手册面的并集；分支侧漂移由收口提交`manual_sync_check.py --update`重锚。
4. **手册索引对**：章节树双侧存活（分支的json 26/web 27与formats 28/29/30重链接；master唯一改动是0.13.14锚行，被0.14.20重锚覆盖）。
5. **gate_time_reference.txt**：两侧计时账并集。
6. **test_builtin_surface_coverage.cpp**：保留分支的Q_MOC_RUN守卫，master的`<algorithm>`纳入守卫内。
7. **ExprResolverMemberFields.cpp**：master的FindCrossUnitModuleVarField整体保留，签名改写为分支的const sName形态；头文件（自动合并）已同时声明两者，ExprResolverTypes/Delegate的调用点自动合并核验。
8. **roadmap**：master的HTTP/WEB缺口块已被偿还版本记录合法替换；分支0.14.x交付账完整保留（见d9f1cc55核验记录）。

自动合并的19个双线共有文件逐hunk审计（子代理第三方审核）：两侧新增全部存活、无张量侧行丢失、无双重应用。

## 五、验证与收尾

- 合并后Debug/ASan两树全量重建绿（IDE树按中间里程碑轻门禁裁决不重建，全套T2时补）。
- T2-lite首轮十五腿：12腿绿、3条ctest失败+2守卫腿红。三类根因（均与合并检出直接相关）：
  1. **树缓存解释器漂移**：`build-gate-dbg`/`build-gate-asan`的CMake缓存停在base python 3.9.18，而IDE树与门禁脚本自身早已跑py313（AGENTS钉住的conda环境）；仓库脚本合法使用3.10+形态（`Path.write_text(newline=)`），两处在3.9下`TypeError`即`e2e_shard_selftest`与`pkg_artifact_imports`。此前该兼容性只以注释`workaround`形式存在（`gate_time_measure.py:164`、`gate_tier_sandbox.py:267`自述"注册python较旧"），缺陷类已复发第二次。**裁决R-M1**：三树统一reconfigure到py313（消除环境漂移本身，而非再迁就旧解释器）；**裁决R-M2**：缺陷类上自动化守卫——预检新增"树缓存ctest解释器版本下限"规则（`gate_freshness_interpreter.py`，下限3.13=AGENTS钉住的py313，读取方式为执行该解释器问版本，不可运行/低于下限即红），TDD先行4条自检，自检族扩至49条（含缓存regex形态加固）；**裁决R-M3**：两个`newline=`调用点按约定环境合法，保留原形。
  2. **source_size_guard超限**：上一提交把`gate_freshness.py`（528行）与`gate_freshness_test.py`（502行）推过500行线。**裁决R-M4**：不用allowlist递延（先例条目都挂roadmap还债），按既有伴随模块模式拆分——MSBuild工程读取器拆入`gate_freshness_project.py`，stdlib包规则用例拆入`gate_freshness_package_test.py`（与`gate_freshness_native_test.py`同型，入口TESTS清单不变）。
  3. **计时账/注册漂移**：`nlang_docs_pytest`在三门禁树均不再注册（`NLANG_BUILD_DOCS=OFF`，ctest枚举证实）而账上留三行孤儿（裁决：删行——文档测试的正典面是gate_tier.sh的T-docs-pytest腿，ctest条目留作DOCS=ON树的选配）；IDE树陈旧未反映合并注册（4条master新条目EXTRA、7条tensor-simd条目缺ctest-IDE行），重建IDE树+按真实junit补录（ASan 5行与IDE 7行全部录入）。
  4. **计时账缺行（check-complete唯一残留）**：`ctest-IDE mnist_ddp_run`无可收读数——条目在本机构成确定性跳过（`deviceCount()=0<2`，`SKIP_RETURN_CODE 90`），录制器按R-7只收`status="run"`。**裁决R-M5**：依账表自身对未录条目的规则保0.00占位行并写理由，`mnist_ddp`两行同挂`samples`排期标记（2026-11-26用户裁定mnist演示验收类别的同族，每轮判定腿按排除集跳过、收口批排除关闭时承接）；双GPU实测读数归盒子双4090构型。
- 第三方审核（8项清单，全部独立验证）判定clean，发现全数闭环：Medium×2——计时账缺行即R-M5所处置；缓存regex的真实缓存三形态（`_Python3_EXECUTABLE:INTERNAL`、`Python3_EXECUTABLE:UNINITIALIZED`与大写`PYTHON3_EXECUTABLE:FILEPATH`并存，三树缓存实证）此前无自检钉住：噪声形态不判以`test_tree_without_a_cached_interpreter_spells_no_finding`内补断言钉住，finding只点名FILEPATH条目以新增用例`test_cache_noise_entries_leave_the_filepath_entry_alone`钉住（用例净增1条），下限常量在自检中直接钉住，自检族扩至49条。Low×3——`gate_freshness_testutil.py`头部消费者清单补全、`gate_time_measure.py`与`gate_tier_sandbox.py`两处"registered python older"过期rationale注释删除（环境统一后理由已死，只留LF钉住意图）、`gate_tiering_design.md`前置节随批同步（新增解释器规则与伴生模块表述）。Info裁决——reconfigure提示保持`-DPython3_EXECUTABLE`（FindPython3文档化输入形态，本轮三树重配实证使用；大写`PYTHON3_EXECUTABLE`是根部CMakeLists自设的别名、作find_package输入不生效），反向修正根部CMakeLists过期注释；`NLANG_DOCS_PYTHON`不在规则射程写入规则docstring（三门禁树DOCS=OFF）。
- 第二轮增量审核：Medium×1——`mnist_ddp_run`的手写`TIMEOUT 300`与0.00行派生帽120（下限`MIN_WATCHDOG_S`）冲突：`add_test`全局包装已按表安装派生帽，后置字面属性覆盖之，守卫五（fresh形制逐条点名、"删属性即全修"）在IDE树确定性红；按`mnist_mlp_run`先例（"the table carries that margin now"）删除手写帽并改写注释。Low×2——台账"扩至40条"实核为44条（52d5f365处TESTS=44）；reconfigure提示欠具体：无`FORCE`的`set(CACHE)`不重写既有条目，仅`-DPython3_EXECUTABLE`刷不动已缓存的大写FILEPATH条目（scratch实证），提示改为`-UPYTHON3_EXECUTABLE -DPython3_EXECUTABLE=<py313>`。Info——"FindPython2时代形态"措辞失实改为"根部自设别名"；`gate_freshness.py`注释断行改整词行；缓存regex类型通配维持（真实缓存大写仅`FILEPATH`形态已三树实证，通配比`FILEPATH`精确锚更保守：其他类型大写形态出现也不漏判）。
- 第三轮收敛审核（收账文档12项逐条取证，High/Medium均0）：Low×1——roadmap“三次合并（上面第三条）后master线再演进79个提交”的锚语与79的拓扑基点不符——数字按双线交点`8af0af44`起算（`git rev-list`核实无误），该点早于三次合并提交`f80d51e6`，窗口内含并入的dev侧内容；锚语已改为“master线自双线交点（`8af0af44`，即tensor-simd基座）起演进79个提交”。Info×2——“TDD先行4条＋补2条用例”的分解叙述按条目粒度多算一条（44→49实核净增5：4条解释器下限TDD＋1条噪声用例，另一行为既有用例内补断言，本轮已改写为逐条如实表述）；第三轮收敛此前缺文件级判决记录（本条即其补记）。
- T2-lite整批重跑（红批全废重扫铁律）：十五腿全绿——`T-preflight-fresh`、`T2-lite-debug-unit`/`budget`/`timeouts`、`T2-asan-e2e-full`、`T2-release-build`/`e2e`、`T-guards-complete`/`orphans`、`T-schedule`、`T-docs-pytest`、docs构建与检查en/zh共15条`GATE ...: PASS`（2026-12-01，判决记录`temp/t2lite_rerun_full.log`）。首轮的3条ctest失败（`source_size_guard`、`pkg_artifact_imports`、`e2e_shard_selftest`）与2条守卫腿红全部转绿，IDE树计时账以207=207闭合。
- 合并中暴露的gate_freshness两类缺陷（合并检出重刷时间戳：未构建模块的头龄化全类DLL；本平台不编译的孪生平台源龄化DLL）按根因修复：按模块定界＋以生成的MSBuild工程判定"本配置编译哪些源"，自检族扩至44条（提交52d5f365）。
- 收尾：合并提交d9f1cc55、manifest双行清理a01eb83e、守卫修复提交、本轮根修提交、SYNC_BASELINE重锚提交、roadmap三线合并记录、记忆更新。
