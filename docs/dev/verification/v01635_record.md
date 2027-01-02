# v0.16.35 评估记录：AI 编写契约与证明的试点

设计文档见 [v01635_ai_contract_pilot_design.md](v01635_ai_contract_pilot_design.md)。这是总设计 §5.4 第5步的评估记录，也是验证主题的收口记录。总设计的验收要求：记录包含样本、工具版本、结果和结论，卡住的原因分成「语言表达能力不够」与「AI 能力不够」两类，据此决定是否增加引理、量词和规格函数。

## 1. 试点设置

- **批次**：15 个函数、8 个文件，全部为当前无契约的函数。文件 SHA256（前 16 位）：mylib.n 5baec4bc4afbad87、switch_tour.n e5a324c439b03694、class_basic.n 0b1766a7f27fac8f、ndarray_tour.n c292b25805db3f01、containers.n 37e902dd2a8451e5、fs.n 27d3c26c18834916、conc_mutex_counter.n bd669f23d468fb62、web_hello.n 5ce9c165b178fd20。套件（tests/verification/check_ai_pilot.py）运行前后逐文件核对，批次漂移即失败。
- **工具**：Windows Debug ncc（0.16.34 收尾树自建，戳版后由套件在 0.16.35 复验），z3 4.13.4，`--timeout-ms 5000`，单进程 90 秒上限。普通模式，无边界假设。
- **盲写声明**：契约只依据函数签名与函数体书写。样本按设计均为无契约函数，同文件无既有契约可参考。书写前查过手册的契约语法章节，未读样本文件以外的契约实例。执行试点的代理与实现 0.16.34 第二至四节的代理是同一个，对容器面契约的写法有先验熟悉，这会让面类样本偏向有利，第 5 节如实计入。
- **尝试预算**：每样本最多 6 次 `ncc --verify`。一次「尝试」指一份不同写法的契约被真实验证。同一份契约因执行器修正而重跑的，不重复计数。全部样本都在预算内收敛，无一触顶。

## 2. 逐样本结果

| # | 函数 | 尝试 | 终态契约要点 | 义务终态 | 卡点类别 |
|---|---|---|---|---|---|
| 1 | square | 2 | `@requires(0 ≤ x ≤ 46340)` + `@ensures(result == x * x)` | normal_return Verified、machine_range Verified | 通过 |
| 2 | sum | 3 | 空数组特化 `@requires(非空 && 长度 0)` + `@ensures(result == 0)` | array_nonnull Verified；normal_return Unknown | 语言表达力 |
| 3 | classify | 1 | `@requires(0 ≤ n ≤ 3)` + `@ensures(result == 100 ‖ result == 200)` | normal_return 两义务 Verified | 通过 |
| 4 | spell | 1 | `@ensures(0 ≤ result ≤ 2)` | Unknown | 语言表达力 |
| 5 | bucket | 1 | `@ensures(-1 ≤ result ≤ 9)` | Unknown | 语言表达力 |
| 6 | pick | 1 | `@ensures(result == 10 ‖ result == 20)` | Unknown | 语言表达力 |
| 7 | manhattan | 2 | `@ensures(result == x + y)` 与 `this.x` 形态均被语法拒绝 | 配置错误（字段不在契约作用域） | 语言表达力 |
| 8 | toString | 1 | `@ensures(result.length() >= 11)` | 契约被静默忽略（实例方法不是验证目标） | 语言表达力 |
| 9 | sumAll | 1 | `@ensures(result >= 0)` | Unknown（rank-2 迭代未建模） | 语言表达力 |
| 10 | List.add | 1 | `@ensures(length() >= 0)` | MissingTarget（可信面不设目标；length+1 无旧值语法不可表达） | 语言表达力 |
| 11 | List.copy | 1 | `@ensures(result.length() == length())` | 配置错误（契约内不接受接收者方法调用） | 语言表达力 |
| 12 | extension | 2 | 长度上界弱式 + 循环注解 | loop_entry Verified；主体 Unknown | 语言表达力 |
| 13 | isAbsolute | 2 | 零长度特化 `@requires(长度 0)` + `@ensures(result == false)` | normal_return Verified | 通过（强式被下标禁令拒绝，如实记录） |
| 14 | bumpTen | 1 | 字段形态被语法拒绝 | 配置错误（字段不在契约作用域） | 语言表达力 |
| 15 | auditCount | 2 | `ctx != null` 类型不匹配；调用形态被解析拒绝 | 配置错误 | 语言表达力 |

主目标口径：每个样本的最终 `@ensures` 为一条主目标。**成功率 3/15（20%）**。义务口径的额外亮点：sum 的非空前提、extension 的 loop_entry 也拿到 Verified。尝试总数 22 次正向契约加 6 次对照。首次尝试直接通过 4 例（classify、spell、bucket、pick——其中三例是 Unknown，即弱命题也证不动）；square 第二次补溢出上界后通过，是「AI 找到语言可表达的证明路径」的代表样本。

## 3. 反向对照

三个 Verified 主目标各配互斥后置对照，全部按预期 **Failed**：square_bad（`x*x+1`）、classify_bad（`99‖201`）、isabs_bad（`result == true`）。三个 Unknown 族样本各配改错对照，全部保持 **Unknown** 而非 Failed：spell_bad、sum_bad、extension_bad。这验证了既有纪律：被表达力墙挡住的目标连错误契约也检不出来，未支持不能冒充反例。

## 4. 卡点二分类与语法缺口清单

12 例卡点全部落在「语言表达能力不够」，「AI 能力不够」0 例。样本按设计向表达力边界倾斜（上半阶梯按 census 未知族选样），这个倾斜是 0 的主要原因之一，第 5 节有方向性限定。语言侧缺口的完整清单，按试点命中顺序：

1. **量词与聚合谓词**：sum/sumAll 的求和公式、元素非负命题都不可表达（census 的 unsupported_construct 族同源）。
2. **旧值引用**：List.add 的「长度加一」是文献里最基础的容器承诺，契约语法没有旧值形态。
3. **契约作用域**：接收者字段（manhattan 的 x、bumpTen 的 value）与接收者方法（copy 的裸 length()）不在契约表达式里；实例方法整体不是文件级验证目标（toString 静默无义务，建议至少给诊断）。
4. **字符串与数组元素读**：path[0]、path[i] 触发「expected a stable array parameter」；契约表达式禁止一切下标。
5. **switch 判别族**：string/float/enum 判别均不在建模族，枚举判等（0.16.34 §1 可证）与枚举 switch 判别是两回事。
6. **迭代写法**：foreach 需要字面量长度（一维）且仅支持 rank-1（二维报 rank-1 迭代）。

「AI 能力不够」0 例的另一个构成：语言可表达的命题（square 的溢出界、classify 的分支映射）代理都在预算内完成，未出现「同族命题在批次内已证、本样本却写不出」的情形。

## 5. 结论

对总设计预留的问题（是否增加引理、量词和规格函数）：

- **量词（或等价的规格函数聚合）**：建议列为后续表达力版本的第一优先。没有它，数组求和与元素性质这两类最常见的命题完全不可表达，试点 15 例中 2 例直接因此卡死，census 的未知族也以此为大头。
- **旧值引用**：建议第二优先，工作量小（语法加一个 `\old` 形态加编码器一行捕获），容器面契约从「不可写」变「可写」。
- **引理**：暂缓。试点没有出现「表达力够但证明路径绕不过去」的案例，引理要解决的中间命题问题在本批次未显形。
- **规格函数**：与量词合并考虑；若引入，契约作用域（缺口 3）一并解决，接收者字段与方法调用进作用域。

方向性限定（总设计明文）：结论受 AI 能力影响，只用于判断方向。0 例「AI 能力不够」不应读作「AI 写契约没有失败模式」——样本上半阶梯按已知表达力墙选样，把 AI 失败的空间压小了；且执行者熟悉验证器内部。可复用的判断是：在当前语法内，AI 能写到的东西与验证器能证的东西高度重合，瓶颈在语言侧。验证主题到此收口，后续表达力扩充走 0.17 之后的新主题排期，不在验证主题内开新版本。

## 6. 如实说明

- 执行器缺陷两处，均已修正且不消耗尝试预算：同文件样本共享临时副本导致配置错误互相污染（改为逐样本隔离）；报告键按完整签名而非裸函数名过滤（按签名末段匹配）。
- 试点期的真实工具运行共 48 次 ncc 调用（正向 22 写法加复跑、对照 6、套件复跑）。配置错误类的样本（manhattan、copy、bump、audit）终态就是语法拒绝本身，没有「可用契约」可交付，套件按预期错误文本钉住。
- sum_bad 的对照说明表达力墙的代价：错误契约（`result == 1`）与正确契约一样 Unknown。在这类目标上，契约审查（0.16.33 第1步）是唯一防线。
- 首次尝试通过 4 例中有 3 例是 Unknown——弱命题在写法本体被挡时同样证不动，契约强弱不影响这类卡点。
- 文件验证语义的一个发现：stdlib 树内文件必须按仓库相对路径编译才有预置上下文，套件因此保留相对路径（执行器曾拍平文件名导致 containers.n 语境丢失，已修正）。

## 7. 全量门禁（戳版后回填）

| 面 | 命令 | 结果 |
|---|---|---|
| Windows | build-master 全量 `ctest -C Debug`（含新 verification_ai_pilot_tests），`NLANG_Z3` 指向真实 z3 | 238/238 全绿（0 失败 0 跳过），3134 秒；试点套件在 0.16.35 戳版树复验通过 |
| WSL | `tools/wsl_linux_check.sh` 门禁 | RC=0：build、ctest 238/238、e2e 46 通过 0 失败三腿绿；configure 腿复用既有构建树按设计 SKIP；cuda 腿无工具包按设计 SKIP |
| Release 计时 | Release ncc 默认扫描全语料（上限 97 秒） | 空载 19.53 秒（余量约 5 倍），与 0.16.34 空载 19.49 秒同水平（本版无编译器改动）；首轮 25.25 秒含 WSL e2e 残余负载，静置复测落定。原始数据 temp/timing_v01635_default_rerun.json |
