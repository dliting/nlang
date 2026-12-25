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

（实施完成后填写）
