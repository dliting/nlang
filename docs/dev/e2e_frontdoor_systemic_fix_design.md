# e2e 前门系统性修复设计（v0.16.28 项内，用户指示「系统性解决方案，不要只解决表面错误」）

日期：2026-12-28。执行期四类失败的跨事件归因与结构性修复方案。
先设计后编码；本文档自洽评审后再落树。

## 〇、四个失败事件与三个结构缺陷

| # | 事件 | 直接原因 | 归入缺陷类 |
|---|------|---------|-----------|
| E1 | 前门缺省只取 families，漏 examples 46 行（A/B 串行腿 2839 vs 底线 2885） | 设计/计划把「运行器默认」建模为 families 拼接；分片器用自家 glob 复述了运行器 `_manifest_configs` 的规则 | A：知识重复 |
| E2 | `cmd_run` 的 examples 腿 `bad.append(("examples", rc))` 无条件追加，四片全绿仍 FAIL（WSL 首次实跑才暴露） | run 与 ab 是两条各自手写的聚合路径；ab 末尾过滤红腿，run 半途无条件 append——同一语义（「有红腿即 FAIL」）两处实现，一处漏了条件 | B：代码路径分叉 |
| E3 | `TestPingWakeWasMissed` 双参 CHECK 在 MSVC 下 C4002 告警放行（条件仍判，消息丢弃），GCC 硬错 | 该测试只在 Windows 面编译并跑过；WSL 面从未编译过它——单面验证的产物进树时没人强制第二面在任务完成门前到场 | C：单面验证 |
| E4 | 三层 shell（git-bash → wsl → bash -lc）下 `tail` 管道与 `$?` 交互吞掉构建真实退出码，红构建进了 A/B | 三层封装下退出码不是可靠通道；此前只靠人记纪律（PIPESTATUS、if ! 链） | D：验证通道隐式 |

结构缺陷 A/B 同根：**分片器对运行器契约的复述**。E1 是数据面复述（清单怎么组成），E2 是控制面复述（游程怎么聚合）。打补丁（141ef718、449a4bd6）消灭的是实例；不消灭复述结构，第三类复述缺陷还会来。

## 一、缺陷 A（知识重复）：缺省从单一事实源派生

**根因**：`e2e_shard.py` 的 `default_tour_text`/`resolve_tour` 内部各自持有「运行器默认游程＝families ＋ examples」的副本；运行器改规则（例如增第三遍、改 scope 名）时，分片器静默漂移。

**设计**：删除分片器内的规则副本，改为 **import 运行器模块，调用其函数派生**。运行器模块 import 安全（已核：模块级仅路径计算、stdout 重配 UTF-8、scratch 标签校验，无 I/O、无 argv 解析）。

1. 运行器暴露纯函数 `default_tour()`：返回 `[(scope, manifest_text)]`——直接由现役 `_manifest_configs`/`gate_table.main_manifest_files` 派生：override 通道下返回 override 单遍（尊重现状）；无 override 时返回 `[('manifest.txt', families 拼接), ('examples_manifest.txt', examples 内容或 None)]`。运行器主循环消费同一函数消除自身循环内对 `isfile(EXAMPLES_MANIFEST)` 的第二次内联判断（主循环已有，`_manifest_configs` 内也有——两处判断合一）。
2. 分片器 `resolve_tour` 改为：调 `runner.default_tour()`，把每遍的 text 落工作目录（scope 命名），返回 `[(scope, path)]`；`cmd_run`/`cmd_ab` 遍历该列表。`--manifest` 显式给出时仍是单遍 override（语义不变）。`FAMILIES_DIR`/`EXAMPLES_MANIFEST` 常量与 `default_tour_text` 从分片器删除——工具不再拥有任何「默认游程由什么组成」的知识。
3. **判词键控不变**：（scope, name）记键的现役设计保留（`class_basic` 碰撞是真实契约）。`parse_runner_output(text, scope)` 的 scope 前缀由调用方从 `default_tour()` 的 scope 字段取，不再手写 `"examples:"` 字面量。
4. **守卫**（防回归的回归测试，非运行时守卫）：自测新增用例——在临时目录中伪造 `families/`＋`examples_manifest.txt` 布局，monkeypatch 运行器模块的 `SCRIPT_DIR` 指向它，断言 `default_tour()` 返回两遍；再断言分片器 `resolve_tour` 的落盘文件名与 scope 一致。E1 类缺陷从此有测试钉死，不再靠人眼。

**不做**：不改 `NLANG_E2E_MANIFEST` override 契约本身；不把 examples 拆进分片轮转（46 行拆进 K 片会让每片都背上 examples 的装载成本，收益为负）。

## 二、缺陷 B（代码分叉）：run/ab 共用一个聚合器

**根因**：`cmd_run` 与 `cmd_ab` 各自手写「跑腿→收集红腿→判 GATE」循环，`ab` 的红腿判定在函数尾集中过滤、`run` 的在循环内即时追加且漏了条件。同语义两处实现，一处带病。

**设计**：抽 `plan_legs(args, work_dir) -> list[Leg]`＋`run_legs(legs, args) -> (red_legs, rc_list)`：run 与 ab 都先经同一 `plan_legs`（决定要跑哪些腿：K 片＋examples 或 override 单遍）与同一 `run_legs`（跑腿、打 rc 行、收集红腿），随后各自只剩纯判等/纯判红：
- `cmd_run`：`red_legs` 非空 → FAIL。
- `cmd_ab`：串行腿也经 `run_legs` 跑，之后判等。

E2 类缺陷（分叉路径一绿一病）从此结构性不可能：两条模式共享同一「红腿收集」代码，只有判据不同。自测以 `cmd_run` 的最小桩（假 `_run_one`）钉「全绿腿集合 → GATE PASS」路径——449a4bd6 修的正是这条，现在把它变成共享路径上的钉子。

**边界**：`_run_one` 壳保持现状（子进程 + NLANG_E2E_MANIFEST env）。plan/run 分层不改其签名，Task 1 自测与既有 `resolve_tour` 用例全部保留。

## 三、缺陷 C（单面验证）：把第二面纳入既有的门

**根因**：E3 是「编译断言只在 Windows 面跑过」的实例。系统解法不是给这一处加注释，而是把「新改的测试代码必须双面编译」挂到**既有的门**上，不新增流程。

**设计（选定：守卫自测纳入双面断言源集）**：既有 `source_size_guard` 的**自测**（`check_source_size_test.py`，已登记 ctest，Windows 与 WSL ctest 都跑）扩展一个用例：扫描 `tests/` 下所有含 `#define CHECK` 的测试源文件，对每个文件断言「文件内不存在跨行的双参 CHECK 调用」（正则：`CHECK\(` 后同一逻辑行内出现 `,` 且下一行以引号消息续行——精确形按 E3 的病形钉死）。它不判语义，只把「本库 CHECK 是单参」这一隐式契约变成断言。GCC 硬错路径不需要复制——契约被钉死后，WSL 面的编译失败即回归信号。

评估过的替代方案：a) 每次改动后双面编译全部测试目标——成本 30 分钟级，且与定点重测指示冲突，否；b) CI 加 GCC 编译腿——本仓库 CI 无 Linux 编译腿的先例与授权，属新能力，否。选定方案把断言源集放进已有双面自测，零新流程。

## 四、缺陷 D（隐式验证通道）：退出码经文件显式化

**根因**：三层 shell 封装下，`$?` 与管道的交互使人纪律（if ! 链）成为唯一防线。系统性解法是**把纪律变成机制**：退出码不再穿过 shell 变量，直接写入文件。

**设计**：不动产品代码。在 `tools/` 增加一个小约定：长腿命令一律以 `... > log 2>&1; echo RC=$? > log.rc` 收尾（rc 文件与日志同目录），读取方 cat rc 文件而非看外层 echo。落两个点：
1. `tools/wsl_linux_check.sh` 各腿 `verdict` 函数已是该模式（rc 落 log），仅 Windows 侧调度此脚本时的外层包装补 `RC=$?` 文件化——本版验收照此执行并在账本记录证据形态。
2. 本版验收脚本（Task 7 的四条长腿）全部按此形态跑，账本记录「rc 经文件」。

**范围裁定**：不为此新建 runner 包装脚本（一层新机制换一层旧纪律，收益为负）；「rc 经文件」作为长腿执行约定写入账本与设计文档即可，后续若再发生一次同类吞码事件再评估自动化。

## 五、验收与边界

- 修复范围：`tools/e2e_shard.py`、`tools/e2e_shard_test.py`、`tests/e2e/run_e2e_tests.py`（暴露 `default_tour`）、`tools/source_size_guard/check_source_size_test.py`（新用例）。运行器三份 pytest 语料（package_guard/timing_gate/failure_detail）回归；`e2e_shard_selftest` 回归；Windows ctest 227 全量照跑（已在后台跑，其中 226 项不受此改动影响，改动影响到的自测项定点重跑）。
- 双面证据：WSL dbg 树在修复后重跑 `wsl_linux_check.sh` 整跑（此为版本验收面，非定点重测）；asan 面不涉 python 工具，无需重跑。
- 本设计不进 roadmap 新行：A/B/D 的修复随 v0.16.28 交付；C 的双面编译约束若后续需要「改测试必双面」的强门，另立项。
- 风险：import 运行器模块给分片器带来 sys.path 处理（tests/e2e 不在包内）——分片器已用 `RUNNER` 路径定位运行器，import 经同目录 sys.path 注入，自测覆盖。

## 六、自洽评审记录

- 占位符扫描：无 TBD/TODO；四个方案各含验收形态。
- 内部一致性：§一 的 scope 命名与 §二 的 Leg 列表对齐（Leg 携 scope）；§五 的定点重测边界与用户 2026-12-28 指示一致。
- 范围检查：四缺陷各一个结构级修法，无越界新流程；「不做」清单防蔓延。
- 歧义检查：§三 选定方案与被否方案的区别已写明（断言源集进既有双面自测 vs 新增编译腿）。
- 一个已知残余（诚实登记，不隐藏）：缺陷 A 修法让分片器 import 运行器——若运行器未来加模块级重活（读大文件等），分片器被动承接。缓解：运行器已有的「import 即 reconfigure stdout」属可接受面；若未来恶化，default_tour 可拆到独立小模块。此残余登记于账本，不阻塞本版。
