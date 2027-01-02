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

**设计**：删除分片器内的规则副本，改为 **import 运行器模块，调用其函数派生**。运行器模块 import 安全（已核：模块级仅路径计算、stdout 重配 UTF-8、scratch 标签校验——`NLANG_E2E_SCRATCH_TAG` 坏值会在 import 期 raise ValueError，见第 2 点的净消息包裹；无 I/O、无 argv 解析）。

1. 运行器暴露纯函数 `default_tour()`：返回 `[('manifest.txt', families 文件列表), ('examples_manifest.txt', [examples 清单路径])]`——每遍是 `(scope, 物理文件的运行序列表)`，缺 examples 清单时只返回第一遍。**text 不是契约的一部分**：拼接是消费方的机械动作——分片器拼 text 落盘，运行器主循环把文件交给运行机制、孤儿名单按同一批文件解析，三个消费方零重复。函数**不读环境**（评审裁定 C2：环境 override 若走它，前门即被静默收窄；override 分支留在 `_manifest_configs`，那是运行器主入口的合法通道，分片腿经 `_run_one` 注入子进程环境正是走它）。推导全部**调用时求值**：families 列表取 `gate_table.main_manifest_files(SCRIPT_DIR)`，examples 路径写 `os.path.join(SCRIPT_DIR, 'examples_manifest.txt')`——**不得引用 import 期常量 `EXAMPLES_MANIFEST`**（`:223` 在 import 时已定死，patch `SCRIPT_DIR` 不再跟手，这正是评审裁定 C3 指出的守卫空洞根源）。运行器自身两处 `isfile(EXAMPLES_MANIFEST)` 内联判断（`_manifest_configs:488` 与主循环孤儿名单 `:1184`）合一：非 override 态的 pass 组成与孤儿 sidecar 的 known_names 名单（`:1183-1189`）都从同一游程派生，override 态跳过孤儿检查的语义（`:1206`）原样保留——运行器内部不再有第三份「游程由什么组成」。
2. 分片器 `resolve_tour` 改为：经 importlib `spec_from_file_location` 载入运行器模块（房例 `run_e2e_tests.py:880-894` 的 `_load_gate_time_table`，不用 sys.path 注入——tests/e2e 不在包内的问题随之消失），调 `runner.default_tour()`，把每遍的 text 落工作目录（scope 命名），返回 `[(scope, path)]`；`cmd_run`/`cmd_ab` 遍历该列表。`--manifest` 显式给出时仍是单遍 override（语义不变）。`FAMILIES_DIR`/`EXAMPLES_MANIFEST` 常量与 `default_tour_text` 从分片器删除——工具不再拥有任何「默认游程由什么组成」的知识。
3. **前门裁定（C2，运行时守卫）**：分片器在 `--manifest` 缺省而环境已有 `NLANG_E2E_MANIFEST` 时**拒绝执行**——净消息退出（码 2），写明前门只有两种形状（全游程 / `--manifest` 子集）、环境变量不是第三扇门，给出 unset 与改用 `--manifest` 两条修法。静默忽略会把「用户以为生效的子集」变成一场意外的全量 30 分钟；拒绝把意图冲突摆上桌面。CI 两条调用链（linux_ci.yml、wsl_linux_check.sh）都不设此变量，零成本。
4. **判词键控不变**：（scope, name）记键的现役设计保留（`class_basic` 碰撞是真实契约）。收集前缀的**拼写逐字保持 `"examples:"`**——前缀从 Leg 取，不再散落字面量，但拼写不动（评审指出改拼写会改 DIFF 行形状；等式比较两腿同前缀即成立，形状稳定让既有账本证据可对照）。
5. **守卫**（防回归的回归测试，非运行时守卫；C3 后重写）：a) 临时目录伪造 `families/`（清单文件内放一行哨兵行）＋`examples_manifest.txt`（另一哨兵行）布局，monkeypatch 运行器模块的 `SCRIPT_DIR` 指向它，断言 `default_tour()` 返回两遍**且两遍 text 逐字节等于各自哨兵内容**——只断「返回两遍」挡不住「仍读真树」的空洞，正是 C3；b) 同一用例环境设 `NLANG_E2E_MANIFEST` 再断言返回值不变（C2 纯函数面）；c) 分片器主入口在 `--manifest` 缺省＋环境已设时净消息退出码 2（C2 守卫面）；d) 断言 `resolve_tour` 落盘文件名与 scope 一致、内容同样来自哨兵。E1 类缺陷从此有测试钉死，不再靠人眼。

**不做**：不改 `NLANG_E2E_MANIFEST` override 契约本身；不把 examples 拆进分片轮转（46 行拆进 K 片会让每片都背上 examples 的装载成本，收益为负）。

## 二、缺陷 B（代码分叉）：run/ab 共用一个聚合器

**根因**：`cmd_run` 与 `cmd_ab` 各自手写「跑腿→收集红腿→判 GATE」循环，`ab` 的红腿判定在函数尾集中过滤、`run` 的在循环内即时追加且漏了条件。同语义两处实现，一处带病。

**设计**：抽 `plan_legs(args, work_dir) -> list[Leg]`＋`run_legs(legs, args) -> (red_legs, rc_list)`：run 与 ab 都先经同一 `plan_legs`（决定要跑哪些腿：K 片＋examples 或 override 单遍）与同一 `run_legs`（跑腿、打 rc 行、收集红腿），随后各自只剩纯判等/纯判红：
- `cmd_run`：`red_legs` 非空 → FAIL。
- `cmd_ab`：串行腿也经 `run_legs` 跑，之后判等。**ab 的两腿各带一次 examples 调用（现状保留：串行腿一次、分片腿一次）**——Leg 列表按腿分别生成，examples Leg 在两腿各出现一次；评审指认这是必须保留的既有行为。

E2 类缺陷（分叉路径一绿一病）从此结构性不可能：两条模式共享同一「红腿收集」代码，只有判据不同。自测以 `cmd_run` 的最小桩（假 `_run_one`）钉「全绿腿集合 → GATE PASS」路径——449a4bd6 修的正是这条，现在把它变成共享路径上的钉子。

**边界**：`_run_one` 壳保持现状（子进程 + NLANG_E2E_MANIFEST env）。plan/run 分层不改其签名，Task 1 自测与既有 `resolve_tour` 用例全部保留。

## 三、缺陷 C（单面验证）：把宏实参检查还给编译器

**根因**：E3 是「宏实参数失配只在宽容面编译过」的实例——MSVC 对宏实参数失配只给 C4002/C4003 告警，GCC 硬错。被违反的契约不是「本库 CHECK 单参」（独立评审证伪：本库 60 个文件定义双参 `#define CHECK(cond, msg)`，19 个单参，且 `test_vm.cpp:224-225` 就是跨行双参的合法形状）——被违反的契约是**每个文件内宏调用与宏定义实参数一致**，而这正是预处理器自己的工作。

**设计（独立评审后改选：MSVC 面告警升级，零自写解析）**：`CMakeLists.txt:37-45` 的中央 MSVC 块（`/utf-8`、`/EHsc` 旁）加：

```cmake
    add_compile_options(/we4002 /we4003)
```

实参数失配（C4002 过多、C4003 过少）在 MSVC 面从告警升级为硬错——与 GCC 的原生行为对齐，两面同强。这覆盖**所有宏**而非仅 CHECK 家族，零 Python 解析、零正则、零误报面（60 个合法双参文件照常编译），不需要「每改测试必双面编译」的新流程：MSVC 面一编译即抓，GCC 面本来即抓。E3 类缺陷（单参文件里写双参调用）从此在**写它的那一面**就过不了构建。

**落旗验证**：当前树 MSVC 全量构建日志存量 C4002/C4003 为零（已核：fullbuild.log grep 计数 0；GCC 面 wsl-ctest 全绿亦证无失配），落旗预期零新增硬错；若出现，每一处都是同类真实潜伏缺陷，修源不降旗。改动后全树重建＋ctest 227 全量验证（这是编译选项改动，影响半径＝全树，全量正当——定点重测政策不适用于构建系统面改动）。

初稿被否方案存档：守卫自测加「无跨行双参 CHECK 调用」扫描——评审证伪其前提（把「本库 CHECK 单参」当成契约），且该形状在已提交代码中合法存在，首跑即误报。逐文件按 `#define` 参数表推导期望实参数虽可行，但等于在 Python 里复刻预处理器——编译器已做且做得更好的事不再做一遍。

## 四、缺陷 D（隐式验证通道）：退出码经文件显式化

**根因**：三层 shell 封装下，`$?` 与管道的交互使人纪律（if ! 链）成为唯一防线。系统性解法是**把纪律变成机制**：退出码不再穿过 shell 变量，直接写入文件。

**设计**：不动产品代码。在 `tools/` 增加一个小约定：长腿命令一律以 `... > log 2>&1; echo RC=$? > log.rc` 收尾（rc 文件与日志同目录），读取方 cat rc 文件而非看外层 echo。落两个点：
1. `tools/wsl_linux_check.sh` 各腿 `verdict` 函数已是该模式（rc 落 log），仅 Windows 侧调度此脚本时的外层包装补 `RC=$?` 文件化——本版验收照此执行并在账本记录证据形态。
2. 本版验收脚本（Task 7 的四条长腿）全部按此形态跑，账本记录「rc 经文件」。

**范围裁定**：不为此新建 runner 包装脚本（一层新机制换一层旧纪律，收益为负）；「rc 经文件」作为长腿执行约定写入账本与设计文档即可，后续若再发生一次同类吞码事件再评估自动化。

## 五、验收与边界

- 修复范围：`tools/e2e_shard.py`、`tools/e2e_shard_test.py`（用例重写：`test_default_tour_text` 随 `default_tour_text` 删除而删，代之以 §一.5 哨兵用例与 §二 plan_legs/run_legs 用例；`test_parse_runner_output_scope`/`test_resolve_tour`/`test_tool_argv` 保留适配）、`tests/e2e/run_e2e_tests.py`（暴露 `default_tour`、合一两处 isfile 判断）、`CMakeLists.txt:37-45`（§三 落 `/we4002 /we4003`）、`tools/wsl_linux_check.sh:7`（常备调用注释改 rc 经文件形态——§四 约定落进提交文本）。运行器回归面：六份直接 import 运行器的 pytest 语料（package_guard、timing_gate、failure_detail、env_gate、stale_tool_inputs、scratch_isolation——评审核准的完整清单，初稿只列了前三份）＋`e2e_shard_selftest`，定点重跑。
- Windows 重建：`/we4002 /we4003` 是编译选项改动，影响半径＝全树——全量重建＋ctest 227 全量；旗前跑的 227 全绿在旗后作废重跑（构建系统面改动，定点重测政策不适用，界定理由如上）。WSL dbg 树修复后重跑 `wsl_linux_check.sh` 整跑（版本验收面，非定点重测）；asan 面不涉 Python 工具与编译选项，无需重跑。
- 本设计不进 roadmap 新行：A/B/D 的修复随 v0.16.28 交付；C 的门由 `/we4002` 常态化后，无需「改测试必双面」的新流程立项。
- 风险：import 运行器模块的载入方式——初稿写 sys.path 注入，改用 importlib `spec_from_file_location`（房例 `:880-894`）后 tests/e2e 不在包内的问题消失；`NLANG_E2E_SCRATCH_TAG` 坏值的 import 期 ValueError 以净消息包裹（§一 第 2 点）。

## 六、自洽评审记录

- 占位符扫描：无 TBD/TODO；四个方案各含验收形态。
- 内部一致性：§一 的 scope 命名与 §二 的 Leg 列表对齐（Leg 携 scope）；§五 的定点重测边界与用户 2026-12-28 指示一致。
- 范围检查：四缺陷各一个结构级修法，无越界新流程；「不做」清单防蔓延。
- 歧义检查：§三 选定方案与被否方案的区别已写明（编译器告警升级 vs Python 自写解析扫描）。
- 一个已知残余（诚实登记，不隐藏）：缺陷 A 修法让分片器 import 运行器——若运行器未来加模块级重活（读大文件等），分片器被动承接。缓解：运行器已有的「import 即 reconfigure stdout」属可接受面；若未来恶化，default_tour 可拆到独立小模块。此残余登记于账本，不阻塞本版。
- 独立代理评审（2026-12-28，改前版）：**DESIGN CHANGES REQUIRED**。三项阻塞已全部吸收为本次修订——C1：§三 前提交伪（本库 CHECK 双参 60 文件对单参 19，`test_vm.cpp:224-225` 跨行双参是已提交合法形状）→ §三 整体改选 MSVC 告警升级；C2：环境 override 会静默收窄前门 → §一 第 1 点不读环境＋第 3 点拒绝裁定；C3：E1 守卫因 `EXAMPLES_MANIFEST` 是 import 期常量而空洞 → §一 第 1 点调用时求值＋第 5 点哨兵内容断言。同批采纳：importlib 房例载入、scratch-tag 净消息、ab 双腿各带 examples 调用、scope 前缀拼写稳定、语料清单补全（六份）、wsl 脚本注释 rc 形态、孤儿名单同源派生。评审确认项：运行器 import 安全面、（scope,name）键控设计、「不做」边界。
