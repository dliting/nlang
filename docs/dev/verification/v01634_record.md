# v0.16.34 验证记录

设计文档见 [v01634_expressiveness_design.md](v01634_expressiveness_design.md)。本记录按设计第 4 节组织：判据逐条核对（第 1 节）、语料实测（第 2 节）、全量 ctest（第 3 节）、如实说明（第 4 节）。

落地提交：§1 四笔（07c26242 创建对象字段级推理、9d273656 引用形参抽象输入、e305e9c3 字符串整体值、8e0cb925 数组与引用差分形状），§2 一笔（eb4aaf44 子句表达力与纯契约调用），§3+§4 两笔（3caaa472 walker 槽位修复、bd645863 循环注记与字符串容器面），§5 一笔（未支持退场，提交号见仓库）。

## 1. 各节「怎样算完成」逐条核对（验收第 2 项）

**§1 引用值与数组**：

| 判据 | 结果 | 钉住处 |
|---|---|---|
| 创建局部对象读字段证明等式；写错字段的反向样例报错 | 通过 | check_refs.py（创建绑定与字段行用例，反向样例 Failed） |
| 枚举成员判等可证；string/List 形参能证整体性质 | 通过 | check_refs.py、check_strings_containers.py |
| 局部数组：字面量、逐元素写读、多维创建访问、求和性质；越界反向样例报错 | 通过 | check_arrays.py、check_shared_arrays.py、check_generation.py（反向样例 Failed） |
| 差分解释器扩到数组与引用形态，具体输入上与执行一致 | 通过 | check_differential.py（分歧 0，验收第 4 项） |
| 引用同一性只对有证据的创建点成立；跨调用别名不超出证据 | 通过 | check_refs.py（无证据读落 Unknown 的用例） |

**§2 契约表达力**：

| 判据 | 结果 | 钉住处 |
|---|---|---|
| 长度关系、乘除取模、纯函数调用各一条 RED，调用方能证此前证不了的义务 | 通过 | check_strings_containers.py、check_stdlib_contracts.py、check_contract_extras.py |
| 反向样例仍报错（长度关系写反、除零前提缺失） | 通过 | 同上（Failed 用例） |
| 非纯函数出现在契约里按配置错误拒绝 | 通过 | ContractPurity.h 单点判定；check_contracts.py 正向清单（纯调用编译运行皆通） |

**§3 语句与循环**：

| 判据 | 结果 | 钉住处 |
|---|---|---|
| 带不变量的求和与计数可证；缺不变量或写错报「无法判定」或有缺陷，不静默 | 通过 | check_loops.py、check_boundaries.py（loop_preservation/measure_decrease 反例） |
| `switch` 整数判别按分支推理；string/float/enum 判别按「无法判定」如实计数 | 通过 | check_loops.py；census unknown 族如实计入（第 2 节） |
| 嵌套两层与循环内调用本地函数可证 | 通过 | check_loops.py |
| 差分解释器覆盖循环形态；每项有故意写错的反向样例 | 通过 | check_differential.py（循环形态用例，分歧 0） |

**§4 字符串与容器按契约推理**：

| 判据 | 结果 | 钉住处 |
|---|---|---|
| 调用方能证下标范围与长度性质（substring 界内、add 后长度加一） | 通过 | check_strings_containers.py、check_stdlib_contracts.py |
| 越界反向样例仍然报错 | 通过 | check_strings_containers.py（Failed 用例） |
| 每条契约有验收样例或证明之一作依据 | 通过 | stdlib/lang.n +10 条契约逐条对应套件用例 |

**§5 未建模面收口**：

| 判据 | 结果 | 钉住处 |
|---|---|---|
| census unsupported_checks 75→0；原有固定样本结论不变（全量 check_* 绿） | 通过 | 第 2 节：75→0，crash 0，errors 14 与基线同形 |
| 验证记录如实列出按「无法判定」处理的写法族与条数 | 通过 | 第 2 节家族分布表 |
| 合并门语义不变：Unknown 阻断 claiming，退出码不变 | 通过 | check_default_range.py（rc 2）、check_exits.py、check_targets.py 全绿；check_cli/others 定点全绿 |
| Release 默认扫描墙钟 ≤ 97 秒 | 通过 | Release ncc 0.16.34 空载复测 19.49 秒（上限内，余量约 5 倍） |

## 2. 语料实测（验收第 3 项）

- **census 前后对比**：设计基线（0.16.33 戳版树 Release ncc）未支持义务 75 条、有未支持的函数 72/78。本版收口后（Debug ncc，Z3 4.13.4，`--timeout-ms 5000`，同语料 101 文件 78 函数）：`unsupported_checks` **0**（设计判据达成），`unknown_checks` 131，有 Unknown 的函数 71/78，crash 0，errors 14（语料固有形状，与基线同形）。原始报告 `temp/census_v01634_sec5_debug.json`。
- **写法族与条数**（按义务性质分类，`unsupported_construct`/`unsupported_statement` 是写法本体，其余是依赖污染路径的义务如实记 Unknown）：unsupported_construct 70、null_receiver 28、machine_range 16、unbound_scalar 6、entry 5、array_nonnull 3、array_bounds 2、unsupported_statement 1。
- **差分解释器**：check_differential.py 全绿，数组与引用形态、循环形态分歧 0（验收第 4 项：分歧 0、反向样例漏报 0、沿用过期通过结论 0）。
- **耗时复核**：Release ncc 0.16.34（Z3 4.13.4，`--timeout-ms 5000`）默认扫描全语料：101 文件，0 error，0 crash，空载墙钟 **19.49 秒 ≤ 97 秒上限**（余量约 5 倍），与 0.16.33 实测 18.11 秒同水平。原始数据 temp/timing_v01634_default_idle.json（首轮 35.05 秒与全量重编并行跑，读数受 CPU 争用污染，已弃用留档）。

## 3. 全量 ctest（验收第 1 项）

| 面 | 命令 | 结果 |
|---|---|---|
| Windows | build-master 全量 `ctest -C Debug`，`NLANG_Z3` 指向真实 z3 4.13.4 | 237/237 全绿（0 失败 0 跳过），3163 秒 |
| WSL | `tools/wsl_linux_check.sh` 门禁 | 四腿全绿（RC=0）：configure、build、ctest 237/237、e2e 46 通过 0 失败；cuda 腿无工具包按设计 SKIP |

（开发期门禁记录：家族回归 `ctest -E "verification_acceptance_tests|verification_preview_tests"` 在 §3+§4 提交前 236/236 全绿，§5 提交前复跑全绿。）

## 4. 如实说明

- **walker/发射器三消费者契约**：substring/indexOf/toInt 的暂存槽位数由三处共享同一判定（发射器按名暂存、ExprPeakDepth 按名尾留、MaxArgsInvokeExpr 按名尾留）。sec4 给 invoke 绑定 Field 后，第三处原有的 `!callee` 门把尾留静默关掉，一参 substring 的缺省尾槽越过认领区，覆写外层对象槽位（"struct field store out of bounds"）。修复是让第三处与孪生无条件下（同名多留是安全方向），不是回退绑定。
- **派生行不入 plan.inputs**：编码器本就声明全部 Symbol 项，inputs 只承载形参（数量契约）与反例提取。把 string 长度行、substring 结果推进 inputs 曾使 refs 契约走的参数计数错位——判据是 Contract() 的严格比较器，修复是删推送而非放宽比较器。
- **check_contracts.py 三个过期条目**：`x * 2 > 0`（sec2 乘除模）、`f(1) > 0`（sec2 子句调用）、`null == null`（§1 引用判等）先后显形。该清单首错即退，后面的条目从未被跑到；批量预筛证实其余 23 条仍被正确拒绝。契约子句是静态制品（反汇编零发射，套件自身的 disasm 等价断言为证），三个条目移入正向断言。
- **家族回归假绿一次**：ctest 在源码目录误跑报「No tests were found」且 rc=0；修正为从 build-master 跑。验收看「tests passed」行，不看 rc。
- 手册与验证指南同步：状态清单改为 Unknown 统摄（写法超界或污染路径两来源），已知限制更新为 §3/§4 后真实边界（局部数组写入开放、形参数组写入与跨干扰点依赖记无法判定、switch 按整数判别推理）。pilot 工具（0.16.33 交付面）自有词汇保持不变，`aggregate` 把 Unknown 映射进其 Unsupported 分类，fixtures 零改动。
