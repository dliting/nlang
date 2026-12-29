# v0.16.20 验证检查登记为自动化测试

基准为dev的`637b80e6`（v0.16.19）。[总体设计](v01620_onward_design.md)第5.2节。本版只做登记和接线，不修改任何检查脚本的判定逻辑。实施者：deveco code代理；遇到本计划未覆盖的裁决，不要自行扩大改动面，将其记录在验证记录的遗留问题小节，由主会话裁决。

## 0. 执行者须知

- 开工前核验：`git rev-parse --show-toplevel`必须输出`E:\cases\nlang\dev`；当前基线见`git log -1`（应为v0.16.20计划的文档提交）。不符则停下，不要动仓库。
- 工作方式：按第4节的实施顺序推进；每完成一个可运行里程碑（可运行、有绿色状态）就提交一次，提交信息形式`feat(verification): v0.16.20 <步骤>`，不要攒到完工一次性提交。主会话通过git历史观察进度。
- 逐文件点名`git add`（指定路径），禁止`git add -A`。以下与本任务无关，绝不暂存：`tools/verification-start/`、`.homegraph/`、`docs/dev/v0156_master_tensor_merge_design.md`。
- 测试先行：每个登记先写或先改对应的验收断言，再接线。
- 收尾只运行受改动影响的Debug层测试，判定只认`tools/gate.sh`输出里以GATE开头的判定行和命令退出码；本版不运行AddressSanitizer、IDE树、Release级别的检查。
- 提交不需要另行确认（项目负责人已授权），但不要推送到远端——推送由主会话统一执行。
- 构建树`build-dev`已配置；ctest用`-C Debug`；Python用conda的`py313`环境。

## 1. 目标与边界

目标：

1. `tests/verification`下23个尚未登记的检查脚本全部登记为ctest条目，每个脚本一条。23是这样算的：目录下共25个脚本，`check_contracts.py`（`contracts_checker_offline`）和`check_solver.py`（`verification_solver_tests`）已登记。
2. 找不到Z3时，条目显式记为跳过；跳过数在`tools/gate.sh`的最终判定里单列，不算通过。
3. 新条目按Debug树实测耗时归入快、慢两类，更新计时表；慢条目按现行慢集规则只在提交前批次运行。
4. roadmap「还没有做完的事」一节中2026-12-23登记的「验证方面的检查全部登记为自动化测试」标记为已解决。

非目标：

- 不修改检查脚本的判定逻辑、输出和退出码；脚本文件本身零改动。
- 不改变已登记两条的形态。
- `check_reports.py`的Qt编辑器交互部分仍在IDE树运行，本版只登记命令行部分。
- 不构建Release，不跑AddressSanitizer；收尾按T0。

## 2. 方案

1. **Z3的定位**放在一个小运行器（`tests/verification/run_check.py`）里，按总体设计第8节第13条的顺序：环境变量`NLANG_Z3`；ctest所用Python解释器的同目录及其`Scripts`、`bin`子目录；`PATH`。不把本机路径写进CMake或脚本。
2. **ctest条目**：名字统一为`verification_<脚本名去check前缀>_tests`。每条的COMMAND为Python加运行器加脚本名，再加该脚本需要的工具产物路径（`$<TARGET_FILE:ncc>`、`nvm`、`ndisasm`、`nlang_io`与标准库目录，按脚本实际需要）。运行器内置一张小表，按各脚本`main()`现行的参数要求组出参数；找不到Z3时打印原因并以跳过码（如77）退出，条目设`SKIP_RETURN_CODE`属性；找到时原样执行并传回退出码。
3. **依赖**：条目依赖各自引用的构建目标（如`ncc`、`nvm`、`nlang_stdlib_package`），避免目标未构建先跑。
4. **计时**：全部新条目在本机Debug树跑一遍，用`tools/gate_time_check.py record`的现行机制把秒数写入计时表，超60秒的进慢集。
5. **影响映射**：验证器源码改动的T0影响映射要能选出这些新条目；登记方式按影响映射工具的现行结构处理，不另造机制。

## 3. 验收

1. 本机（Z3可用）：ctest列出23条新条目，全部通过。
2. 清掉`NLANG_Z3`并使`PATH`里没有z3：条目状态为跳过，`tools/gate.sh`的判定行单列跳过数，不记为绿。
3. 故意改坏`src/compiler/verification`的一处（例如让某项检查恒报失败）再构建：受影响的条目变红；恢复后变绿。
4. 计时表包含23条的Debug实测秒数，慢条目已归入慢集。
5. roadmap对应条目标记已解决；`tests/verification/README.md`与`docs/dev/verification/README.md`同步登记后的形态。

## 4. 实施顺序

1. 先写运行器和最简单的一条（`check.py`），本机分别验证通过和跳过两条路径。
2. 其余22条按同一模板登记，逐条跑通。
3. 计时入表、慢集归类。
4. 做一次第3节第3条的破坏性验收，然后恢复。
5. 更新roadmap与两份README，在本文件末尾写验证记录。

## 5. 复审要点

- 跳过不得被当成通过：gate.sh的判定行要能区分通过、失败、跳过三类。
- 登记不得改变脚本的判定面：逐个脚本`git diff`为空。
- 计时以Debug树实测为准，慢集判定读入仓表，不为分类单独重跑。
- 影响映射的选出与否用一次实际T0运行核对，不以条目存在为满足。

## 6. 风险

- 23条全部进Debug门禁会拉长例行收尾；预期多数条目超过60秒入慢集，慢条目只在提交前批次运行。
- 个别脚本需要特殊输入（`check_io_host.py`需要原生io库与标准库包，`check_pilot.py`、`check_acceptance.py`需要nvm），条目的目标依赖要在CMake里表达清楚。
- 脚本的参数形态若有与README记录不符的，以脚本`main()`为准并在实施记录里注明。

## 验证记录

2026-12-25，dev，VS2022 Debug，ncc/nvm 0.16.20，Z3 5.5.0，Python 3.13（py313）。开工前`git rev-parse --show-toplevel`输出`E:/cases/nlang/dev`，与计划要求的仓库一致。

### 登记与运行

23个检查脚本各一条ctest条目，名字为`verification_<脚本名去check前缀>_tests`。`check.py`去前缀为空，取`verification_check_tests`，避免双下划线；这是本计划的命名裁决。

Z3按`NLANG_Z3`、解释器同目录及其`Scripts`/`bin`、`PATH`查找。显式设置的`NLANG_Z3`无效时直接跳过，不静默回退；否则本机py313/bin自带z3时无法复现跳过路径。这是裁决，列在遗留问题。

本机Z3可用时，23条全部通过，总耗时673.58秒。统一重建0.16.20工具后，经`tools/gate.sh verification-tests`复跑23条，输出`GATE verification-tests: PASS`（651.78秒）。Debug实测秒数已写入`tests/gate_time_reference.txt`，形态为`ctest-junit-serial`：

- 快条目：arrays 19.55、audit 21.34、boundaries 54.88、callbacks 8.82、check 4.39、classes 36.63、cli 25.61、counterexample 17.41、differential 19.09、effects 9.36、exits 18.60、impact 26.70、interfaces 19.03、io_host 32.56、loops 18.86、mutex 23.24、pilot 22.51、project 16.95、reports 18.99、runtime 20.66、shared_arrays 48.70。
- 慢条目（超过60秒）：acceptance 121.59、preview 68.09。`tools/gate_time_check.py print-slow ctest-Debug`的排除集包含这两条。`check-constants`通过。

### 跳过

`NLANG_Z3=/no/such/z3 ctest --test-dir build-dev -C Debug -R '^verification_check_tests$' -V`得到`***Skipped`和`The following tests did not run`。经`tools/gate.sh`运行时：

- 正常路径输出`GATE verification-pass: PASS`。
- 跳过路径输出`GATE verification-skip: SKIP 1`；这是独立于PASS/FAIL的第三类判定，不记为通过。

`check-timeouts`在重新配置后有一项既有发现：`parser_corpus_tests`注册了180秒手写TIMEOUT，但没有计时表行。该项不属于本版改动，列入遗留问题；23条新条目的TIMEOUT与表推导值一致。

### 影响映射

`python tools/test_impact.py tools/test_families.txt src/compiler/verification/Encoding.cpp`输出`unit verification_.*_tests|contracts_checker_offline`，退出0。无关的`src/vm/VmExecutorOpsPrim.cpp`仍输出`UNMAPPED`并回落全量Debug，行为未改变。

### 破坏性验收

临时把`src/compiler/verification/Solver.cpp`的求解答案改成一律`Unknown`，重建ncc；`verification_arrays_tests`失败，报告状态为`Unknown`、门禁`blocked`。随后`git checkout --`恢复该文件并重建ncc，同一条目通过（17.63秒）。源码已恢复，未提交任何破坏性改动。

### 遗留问题

1. ~~`parser_corpus_tests`的手写180秒TIMEOUT与计时表不一致~~已解决（2026-12-29，`92c2ebdb`）：实测Debug 3.48秒补入计时行，删除手写TIMEOUT，三树口径的`check-timeouts`与`check-constants`均通过。
2. 计划验收第2条写的是“清掉NLANG_Z3并使PATH里没有z3”，但本机py313/bin自带z3，清PATH后设计规定的解释器bin查找仍会命中。跳过路径用显式无效的`NLANG_Z3`验证；运行器把显式设置视为权威，不静默回退。若期望回退到其他查找位置，需要重新裁决。
3. `check.py`的条目名`verification_check_tests`是本计划的命名裁决（去`check`前缀为空）。
