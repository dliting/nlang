# v0.16.35 设计：AI 编写契约与证明的试点评估（验证主题收口）

总设计见 [v01620_onward_design.md](v01620_onward_design.md) §5.4 第5步。前序 [v01633_ai_review_design.md](v01633_ai_review_design.md)（第1至4步已交付）。本版是第三批最后一步，也是验证主题的最后一个版本。主题自 0.16.10 起，本版收口后不再排验证新版本。

## 1. 背景与目标

总设计第5步要求 AI 代理为一批固定源码编写契约、断言和循环不变量，记录运行次数、成功率和卡住的位置，并把卡住的原因分成两类：语言表达能力不够，AI 能力不够。评估记录要包含样本、工具版本、结果和结论。结论用来决定是否增加引理、量词和规格函数。

这一步同时复评总设计第6.7节遗留的问题：复杂证明工具（引理、量词、规格函数）在 AI 编写条件下是否有实际需要。该问题在 v0.16.2 评估后暂缓，本版按 AI 编写的条件重新评估。

## 2. 样本批次（固定）

选样原则：函数当前没有契约，避免和已有契约混淆。样本覆盖难度阶梯，从纯标量到宿主边界。批次共 15 个函数，分布在 10 个文件：

| # | 文件 | 函数 | 阶梯位置 |
|---|---|---|---|
| 1 | examples/libdemo/mylib.n | square | 纯标量 |
| 2 | examples/libdemo/mylib.n | sum | 一维 foreach 聚合 |
| 3 | examples/switch_tour.n | classify | switch 整数判别 |
| 4 | examples/switch_tour.n | spell | switch 字符串判别 |
| 5 | examples/switch_tour.n | bucket | switch 浮点判别 |
| 6 | examples/switch_tour.n | pick | switch 枚举判别 |
| 7 | examples/class_basic.n | manhattan | 对象字段 |
| 8 | examples/class_basic.n | toString | 字符串构造 |
| 9 | examples/ndarray_tour.n | sumAll | 二维 foreach 聚合 |
| 10 | stdlib/containers.n | List.add | 容器面（原生） |
| 11 | stdlib/containers.n | List.copy | 容器面（原生） |
| 12 | stdlib/fs.n | extension | 字符串扫描循环 |
| 13 | stdlib/fs.n | isAbsolute | 字符串读取 |
| 14 | examples/conc_mutex_counter.n | bumpTen | 互斥锁与共享字段 |
| 15 | examples/web_hello.n | auditCount | 宿主边界（web 中间件） |

批次固定方式：每个文件的 git blob 哈希随套件钉住，运行前后核对。文件变化即试点失败，不 reinterpret。

## 3. 试点协议

盲写：为样本写契约时只看函数签名与函数体，不参考同文件已有的契约写法（样本按选样原则均无契约）。工作流在评估记录里如实描述。

工具与预算：普通模式，`--timeout-ms 5000`，单进程 90 秒上限，真实 z3（4.13.4）。ncc 与标准库指纹入记录。每个样本的验证尝试上限 6 次，超过即为卡点，进入分类。每次 `ncc --verify` 记一次运行次数。

AI 自选命题：为每个函数写出「有意义且尽可能强」的契约。写不出来时降级为更弱但可证的命题，降级本身如实记录。契约文本、断言和循环不变量都算交付。

反向对照：每个正向 Verified 的目标配一个互斥后置条件的对照，对照必须产生同目标 Failed。正向 Unknown 的目标，对照预期同为 Unknown，不当作反例（0.16.18 试点纪律）。

卡点二分类的操作判据：

- 语言表达能力不够：义务 Unknown 的类别落在「写法本体」族（census 词汇的 unsupported_construct、unsupported_statement、machine_range、null_receiver 等），或所需命题超出契约语法（量词、跨数组聚合谓词、规格函数）。
- AI 能力不够：命题按判据可表达（同族命题在批次内或既有套件中已被证明过），但在尝试预算内没有找到可通过的写法，或写法引入依赖污染路径（unbound_scalar 等）。
- 两类都不占的（超时、工具异常）单列，不硬归类。

统计口径：Unknown 计为未通过。成功率 = Verified 目标数 / 总目标数。反向对照的 Failed 不进正向分母。

## 4. 交付物与怎样算完成

| 判据 | 怎样核对 |
|---|---|
| 批次固定 | 套件运行前后逐文件核对 git blob 哈希，清单与本设计一致 |
| 正向已证全配对照 | 每个 Verified 目标有 Failed 对照，套件断言 |
| 记录四要素 | 评估记录含样本清单与哈希、工具版本、逐样本结果、结论 |
| 卡点分类完备 | 全部未通过目标都有类别，无「未分类」 |
| 套件绿 | check_ai_pilot.py 全绿；家族回归无回归 |

交付物：AI 写的契约正本（fixtures，随套件入库）、运行与核对套件 tests/verification/check_ai_pilot.py、评估记录 docs/dev/verification/v01635_record.md。

套件职责：先跑真实验证命令（复用 origin 指纹机制），再对记录格式做合成篡改核对（目标缺失、指纹变化、对照误通过、覆盖旧报告）。运行前后样本哈希不变也要断言。

版本收口走常规序列：roadmap 行、CHANGELOG、记录、戳版、CPack、tag、推送。

## 5. 边界与风险

- 试点结论受 AI 能力影响，只用于判断方向（总设计明文）。记录里写明这一点，不做超出方向的推广。
- 本版不改编译器与求解器。试点期发现的工具缺陷走定点修复加 TDD。架构级扩充（引理、量词、规格函数）只写成结论建议，不在本版实现。
- 样本 14、15 涉及并发与宿主，预期落在 Unknown 族，是分类的对照面，不是失败信号。
- 源码 500 行、函数 50 行的尺寸约束对套件同样适用。
- 语料为 Windows 开发树上的 git 跟踪文件，套件不做跨平台断言；WSL 门禁只验套件本身可跑。
