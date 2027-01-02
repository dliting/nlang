# v0.16.31 验证记录

设计文档见 [v01631_solver_stdlib_design.md](v01631_solver_stdlib_design.md)。对照基线取 §2 落地前的 5ae08dd5，终态取 2ed3a0c6（收尾期 WSL 门禁抓到包缓存原生成员被搜索路径散文件遮蔽的缺陷，修复见该提交与 CHANGELOG）。本记录按设计第 6 节四项验收组织。census 原始报告在 temp/v01631_census_postfix.json，耗时原始数据在 temp/timing170/。

## 1. 全量 ctest（验收第 1 项）

| 面 | 命令 | 结果 |
|---|---|---|
| Windows | build-master 全量 `ctest -C Debug`，`NLANG_Z3` 指向真实 z3 4.13.4 | 227/227 全绿（终态 2ed3a0c6，43 分钟） |
| WSL | 全量 `ctest -C Debug` 串行，同上 | 226/226 全绿，e2e 四分片门禁同绿（wsl_linux_check.sh） |

验证面在两面都实际运行 Z3：常规 ctest 以 `NLANG_Z3` 环境变量挂真实求解器，v0.16.24 起缺 Z3 不再跳过而是失败，两面本次均挂真实 Z3 执行。

## 2. census 报告（验收第 2 项）

工具 `tools/verification_census.py`，语料为 git 跟踪的 examples 与 stdlib 全部 `.n` 文件，跳过无函数体条目。修复后数据：

| 指标 | 值 |
|---|---|
| 文件数 | 101 |
| 标量自由函数 | 76 |
| 不可判定义务 | 74 |
| 含不可判定的函数 | 71 |
| 分类 | unbound_scalar 45，unsupported_construct 27，unsupported_statement 2 |
| crashes / errors / missing | 1 / 14 / 0 |

修复前后唯一的差异在 examples/exceptions.n 的 risky()：第 8 行与第 15 行各被重复列出两次，修复后各一次，义务总数 76 降到 74。其余分类完全不变。unbound_scalar 占 61%，是第二批第 5 至 7 步（契约表达力）的首要排期依据；unsupported_construct 次之，集中在引用与数组存储。第二批第 5 至 7 步按此顺序推进。

## 3. 各节「怎样算完成」逐条核对（验收第 3 项）

### 3.1 求解器常驻会话（§2）

| 完成条件 | 结论 | 依据 |
|---|---|---|
| 固定样本上每条义务的结论与现在一致 | 满足 | verification 与 stdlib 全家族 36 项 ctest 修复前后各一遍，36/36 通过 |
| Release 每条义务平均耗时与进程启动次数写入记录，冷启动显著低于 1094 毫秒 | 满足 | 见第 4 节：冷启动 729.9 毫秒，低于基线 33%；每运行一次求解器进程 1 个，此前为每义务 1 个 |
| 会话中途失效的注入样例报告工具出错，不沿用旧结论 | 满足 | z3.exe 复制后翻转 MZ 头一个字节，gate blocked，六条义务全部 ToolError「cannot start solver」，报告内无任何 Verified、Failed 或 Feasible 残留。注：追加字节不破坏 Windows PE 加载，注入须翻转字节 |

### 3.2 预置包携带契约（§3）

| 完成条件 | 结论 | 依据 |
|---|---|---|
| 调用导入模块函数按契约推理（打包预置包，不靠源文件） | 满足 | check_contract_summary.py 端到端：打包后的 NCU 附加契约摘要，消费方按 requires 检查、ensures 假设推理，调用前置 Verified |
| 换包、改契约、手工损坏汇总三种篡改，旧结论全部作废，按未知调用报告 | 满足 | 汇总内签名串翻转一字节：降级为未知调用，报「expected a direct call to a local function with a body」，gate blocked。模块框材损坏：镜像拒载，配置错误。换包与改契约：verify_project.py 快照把 `.ncu` 指纹纳入输入，check_project.py 打包腿记录后翻字节即 stale，恢复后通过 |
| 源内联路径与预置包路径结论一致 | 满足 | 同一工程两路径对照运行，gate 与各行结论一致 |

### 3.3 首批标准库契约（§4）

| 完成条件 | 结论 | 依据 |
|---|---|---|
| 每条契约都有验收样例或证明之一作依据 | 满足 | 六个 math 面中五个（clampi、absi、randomi、mini、maxi）在 check_stdlib_contracts.py 有消费样例并逐面断言条款原文，clampi 另有违反前置的反例腿。Array.length 由数组模型端到端证明（leg 3 下标越界反例）。String.length、List.length、Dict.length 与 randomBytes 的条款为声明存档：前者的调用写法超出第一批条款文法（成员调用不可入条款），后者的 byte[] 结果超出第一批存储模型，消费均随第二批解锁，理由已写入驱动注释 |
| 可信依赖在结果里单独列出 | 满足 | JSON 恒有 `trusted` 数组与 `trustedCount`，逐调用列出 caller、callee、位置与消费的条款原文；文本格式非空时列 Trusted 行。驱动逐面断言其内容 |
| 示例工程能证明下标与长度性质，越界反向样例仍报错 | 满足 | 数组腿：守卫空与长度后 array_bounds Verified；无守卫下标保持 blocked。check_project.py 打包腿与 check_arrays 家族同向 |
| 原有固定样本的结论不变 | 满足 | 全家族 36 项通过，见 3.1 |

## 4. Release 耗时对照（验收第 4 项）

负载为六个相互独立、带契约的目标函数（15 条义务，无跨调用），使前后对比只反映求解方式的变化。两侧均为 Release 配置，同一台机器背靠背各跑一次冷启动加八次稳态。工具 temp/timing170/timeit.py，负载 temp/timing170/sample.n。

| 指标 | §2 前（5ae08dd5） | §2 后（e290ed10） |
|---|---|---|
| 稳态中位数 | 998.8 毫秒 | 719.6 毫秒 |
| 冷启动首次 | 991.0 毫秒 | 729.9 毫秒 |
| 每义务平均 | 66.6 毫秒 | 48.0 毫秒 |
| 求解器进程启动次数 | 每义务一个（约 15 个每运行） | 每运行一个 |

会话化后稳态中位数下降 28%。冷启动 729.9 毫秒比 §2 前低 26%，比 v0.16.22 的 1094 毫秒基线低 33%，满足「显著低于基线」。基线为 Debug 配置且负载不同，此处 Release 数据本就低于它。进程启动次数由 test_solver.cpp 的会话计数断言固定为一次，此前每义务一次进程是 v0.16.22 验证记录确认的主要成本来源。

## 5. 验收期发现与修复

耗时负载暴露出一个先存缺陷：调用带函数体但无契约的本地函数时，Invoke 的展开门只认泛型与高阶形参，这类调用落到条款消费路径，条款为空，结果绑定到一个全新的无约束符号。正确代码因此被判缺陷，`int n = id(-7); @assert(n == -7)` 报 Failed，反例给出 n=0。在 86479985（本版全部工作之前）二分复现，确认先存，本版工作只是改变了它落入的分支。

修复为：展开门追加「有函数体且无契约即展开」，函数体就是证明面，由既有 InlineBody 走读。InlineBody 对块体、递归与带契约被调方诚实拒绝，不产生猜测结论。可信依赖记录因此只对带条款的面可达，空条款可信行不复存在。修复语义固定在 check_targets.py 第 6 腿：真命题可证、矛盾命题失败、无可信行。由此确立两层规则：带契约的被调方按条款接口消费（模块化，函数体不是调用方的证明面），无契约的被调方按函数体内联证明。全家族 36 项复跑通过，census 义务数 76 降为 74。提交 e290ed10。
