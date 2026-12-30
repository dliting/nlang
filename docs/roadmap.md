# NLang Roadmap

## 项目背景

NLang是一门面向嵌入与自动化场景的类型安全语言，配有字节码编译器和虚拟机，并作为探索AI友好语言特性的试验台演进。

各阶段的任务在必要时可以改变语言、编译器和虚拟机，合理性优先，目前不需要向下兼容。改进语言、编译器和虚拟机，本身就是各阶段任务的目标之一。

## 怎么读这份路线图

- 每个版本一行，四栏：版本、状态、做什么、设计与记录。「做什么」用一两句话说明这一版交付了什么功能。
- 每一版的详细内容在「设计与记录」一栏指向的文档和`CHANGELOG.md`里。实施过程的记录（提交号、评审轮次、测试数据）在git历史里，这里不写。
- 开发分两条线：dev线做语言功能和验证功能，tensor-simd线做张量计算和设备后端。两条线定期合并进master，记录见「合并记录」一节。

## 版本一览

### 0.12.x：内建声明与用户定义泛型

| 版本 | 状态 | 做什么 | 设计与记录 |
| --- | --- | --- | --- |
| v0.12.0 | 已交付 | 数组和字符串的声明放进预置包；支持用户定义的泛型类`class Foo<T>` | — |
| v0.12.1 | 已交付 | 修复嵌套泛型`Box<Box<int>>`不能编译的问题 | — |
| v0.12.2 | 已交付 | 统一数组、字符串和预置类的声明方式，编译器按声明做校验 | — |
| v0.12.3 | 已交付 | 并发相关的类拆成`thread`和`concurrent`两个包；语言核心和基础容器不用导入就能用 | — |
| v0.12.4 | 已交付 | 加入`const class`和`const struct`；异常对象不可变，并带有原因链 | — |
| v0.12.5 | 已交付 | 预置包拆成语言核心`lang.n`和基础容器`containers.n` | — |
| v0.12.6 | 已交付 | 静态成员和静态局部变量；`static const`在编译期求值；循环导入在编译期报错 | [设计](dev/static_members_design.md) |
| v0.12.7 | 已交付 | 数组和张量统一为`Array<T>`：方括号标注维度、切片、广播；数组可以序列化，调试器里可以查看 | [设计](dev/array_tensor_design.md) |
| v0.12.8 | 已交付 | 新增网络库`net`包：TCP、UDP、ping和DNS解析 | [设计](dev/net_library_design.md) |
| v0.12.9 | 已交付 | 合并发布版：`net`包并入主线，并收入一批修复 | — |

### 0.13.x：泛型完善、标准库扩充与两条开发线的合并

| 版本 | 状态 | 做什么 | 设计与记录 |
| --- | --- | --- | --- |
| v0.13.0 | 已交付 | struct的`==`和`!=`改为逐字段比较；泛型可以用struct作类型实参 | — |
| v0.13.1 | 已交付 | 运行时可以取得泛型的实际类型参数；加入`typeName` | [设计](dev/generic_runtime_typeinfo_design.md) |
| v0.13.1a | 已交付 | 静态字段也可以用泛型；类外面的函数可以有自己的类型参数 | — |
| v0.13.2 | 已交付 | 明确泛型实例化写法的规则，写法冲突时给出明确的诊断 | — |
| v0.13.3 | 已交付 | 抽象函数和泛型接口；移除试验用的保留字`elseif`和`state` | — |
| v0.13.4 | 已交付 | 字符串新增三个方法和Base64编解码；新增`system`包和`url`包；`string`不再允许`null` | — |
| v0.13.5 | 已交付 | 新增用NLang实现的`http`包和`gzip`包 | [设计](dev/http_library_design.md) |
| v0.13.6 | 已交付 | 提高`net`和`http`的性能；补上`net`包在POSIX系统上的编译检查 | [设计](dev/net_http_perf_design.md) |
| v0.13.7 | 已交付 | 位运算；新增正则表达式引擎（保证线性时间）；张量计算的第一批改动并入 | [设计](dev/v0137_merge_design.md) |
| v0.13.8 | 已交付 | 统一泛型的术语；跨模块的访问控制（`private`、`protected`、`public`） | [术语参考](dev/generic_term_reference.md) |
| v0.13.9 | 已交付 | 值类型可以用引用`&`；`out`参数退役 | [设计](dev/value_type_reference_design.md) |
| v0.13.10 | 已交付 | Lambda表达式和闭包：显式捕获，循环变量每次迭代单独绑定 | [设计](dev/lambda_closure_design.md) |
| v0.13.11 | 已交付 | 新增用NLang实现的`json`包；两条开发线合并后的首个版本 | [设计](dev/json_library_design.md) |
| v0.13.12 | 已交付 | 新增`web`包；标准库按领域拆成十三个包；包产物可以在编译时使用 | [设计](dev/web_framework_design.md) · [设计](dev/package_artifact_design.md) |
| v0.13.12a | 已交付 | 拆出核心库`nlang_core`：编译器建立在它之上，虚拟机只负责执行 | [设计](dev/library_layering_design.md) |
| v0.13.13a | 已交付 | 补上函数值方面的五处语言缺口，例如`func`参数的默认值、`Dict.getOrDefault`、`Set<T>` | [设计](dev/web_framework_lang_gaps_design.md) |
| v0.13.13b | 已交付 | 模块级变量；类类型的实参可以传`null`；字段初始化时可以使用`static const`和枚举成员 | [设计](dev/http_lang_gaps_design.md) |
| v0.13.13c | 已交付 | web框架的路由级中间件和路由分组 | [设计](dev/web_route_middleware_design.md) |
| v0.13.14 | 已交付 | 泛型完善（一）：带限定名的泛型写法`lib.Pipe<int>`；同名类型从不同模块导入时的处理规则 | [设计](dev/generic_signature_design.md) |
| v0.13.14d | 已交付 | 把`stdlib/http.n`拆成多个模块；预置包的打包方式改为通用 | [设计](dev/http_pkg_split_design.md) |
| v0.13.15 | 已交付 | 泛型完善（二）：泛型类的继承实例化；struct可以作为`Object`使用 | — |
| v0.13.16 | 已交付 | 泛型完善（三）：类型参数可以接受接口类型和函数类型 | — |
| v0.13.17 | 已交付 | 第四次合并成版：master线的v0.13.14至v0.13.16并入dev | — |
| v0.13.18 | 已交付 | 标准库里超过500行的七个大文件各自拆成多模块包；`protected`放宽为同包可见 | [设计](dev/stdlib_module_split_design.md) |
| v0.13.19 | 已交付 | 泛型完善（四）：类型参数约束，可以用`number`和`ordered` | — |
| v0.13.20 | 已交付 | 泛型完善（五）：方法自己的类型参数；`default(T)`；Lambda参数的泛型注解 | — |
| v0.13.21 | 已交付 | 泛型完善（六）：用户定义的泛型struct，并改为紧凑布局；约束的四项改进 | [设计](dev/generic_struct_design.md) |
| v0.13.22 | 已交付 | 调试信息与指令分离：每个函数带一张行号表，断点和单步按它定位 | [设计](dev/debugger_position_metadata_design.md) |
| v0.13.23 | 已交付 | 异常处理改进：`defer`语句、`catch`的`when`过滤器和类型备选`A \| B`、抛出时记录调用栈、未捕获异常的退出码101 | [设计](dev/exception_improvements_v01323_design.md) |
| v0.13.24 | 已交付 | 第五次合并成版：v0.13.20和v0.13.21并入dev | [设计](dev/dev_line_merge_v01324_design.md) · [计划](dev/dev_line_merge_v01324_plan.md) |

### 0.14.x：张量与设备后端，语言一致性

张量和设备功能以两套运行都通过全部测试为完成标准：CPU一套，CUDA一套。CUDA在验收机上运行，那是一台装有两块RTX 4090的Ubuntu机器。

| 版本 | 状态 | 做什么 | 设计与记录 |
| --- | --- | --- | --- |
| v0.14.0 | 已交付 | 限定符是类名或枚举名而成员不存在时，诊断里给出候选成员；第六次合并成版 | [设计](dev/v01325_dev_merge_audit_and_type_member_candidates_design.md) |
| v0.14.1 | 已交付 | 张量的设备后端：可以换用不同的设备后端，CUDA插件让张量计算在GPU上运行 | — |
| v0.14.2 | 已交付 | 数组逐元素比较，结果为0和1；`tensor.where`；按条件赋值`a[a > 0] = 0` | — |
| v0.14.3 | 已交付 | `gather`、`clamp`和按轴归约可以在GPU上执行 | — |
| v0.14.4 | 已交付 | 设备后端的每个接口都能返回错误，设备上的错误不会丢失 | — |
| v0.14.5 | 已交付 | 设备内存按流分配；大数据传输与计算同时进行 | — |
| v0.14.6 | 已交付 | `tensor.sort`和`tensor.argsort`（稳定排序） | — |
| v0.14.7 | 已交付 | `takeAlongAxis`、`unique`、`scatterAdd` | — |
| v0.14.8 | 已交付 | 切片赋值：`m[0:2, 1:3] = v` | — |
| v0.14.9 | 已交付 | 多流编排（`tensor.streamCreate`等）；设置随机种子后结果可以重放 | — |
| v0.14.10 | 已交付 | Linux移植：编译器、虚拟机、调试器、标准库和CUDA插件都能在Linux上构建运行 | — |
| v0.14.11至v0.14.13 | 已交付 | 多GPU：取得设备数量、跨设备传输、按设备创建流 | — |
| v0.14.14 | 已交付 | IDE的Linux版本和便携归档 | — |
| v0.14.15 | 已交付 | 并入主线在途的功能：`web`包、`json`包、包产物的编译期使用 | — |
| v0.14.16 | 已交付 | 在验收机上全面修复设备、网络和POSIX方面的问题 | — |
| v0.14.17 | 已交付 | 混合切片赋值和整数位置的复合赋值：`m[:, 1] = v`、`m[1, :] += v` | — |
| v0.14.18 | 已交付 | 主机与设备之间的大块传输改用固定的缓冲区，可以并发进行 | — |
| v0.14.19 | 已交付 | 切片赋值的右侧可以是形状可广播的数组 | — |
| v0.14.20 | 已交付 | 修复CUDA插件不能编译的问题 | — |
| v0.14.21 | 已交付 | 用`int[]`作下标，可以按位置选取元素 | — |
| v0.14.22 | 已交付 | 下标可以是负数，表示从末尾倒数 | — |
| v0.14.23 | 已交付 | 批量矩阵乘法；`maxAxis`、`minAxis`、`argmax`、`argmin` | — |
| v0.14.24 | 已交付 | 程序在运行时可以使用各种数组类型，读写流里的数组时不必事先声明形状 | — |
| v0.14.25 | 已交付 | 收口合并：dev线的v0.13.18至v0.13.24并入tensor-simd线 | 设计文档`docs/dev/v01425_dev_merge_design.md`，目前只在master上 |
| v0.14.26 | 已交付 | 枚举不再参与算术、移位和位运算 | 见本节末 |
| v0.14.27 | 已交付 | 对非数组类型使用下标，在编译期报错 | 见本节末 |
| v0.14.28 | 已交付 | 字符串插值`${...}`里可以使用成员访问、函数调用和算术 | 见本节末 |
| v0.14.29 | 已交付 | 移除直接初始化写法`T name(args);`，统一用`=` | 见本节末 |
| v0.14.30 | 已交付 | 字符串插值第二阶段：`${...}`里可以有字符串字面量和嵌套插值 | 见本节末 |
| v0.14.31 | 已交付 | struct有默认的`toString`；`is`类型测试；值类型和引用统一按值比较 | 见本节末 |
| v0.14.32 | 已交付 | 虚函数按签名分派，子类可以新增同名重载；覆盖必须写`override` | 见本节末 |

v0.14.26至v0.14.32是「语言一致性」一批，逐条的判定和设计建议在`docs/dev/language_surface_backlog_20261220.md`，目前只在master上。

### 0.15.x与0.16.x：程序验证

验证功能让程序员在函数上写契约：`@requires`写调用前必须满足的条件，`@ensures`写返回时保证的结果。然后用`ncc --verify`调用求解器Z3，证明代码对所有可能的输入都满足契约。它与单元测试互为补充：单元测试只检查几组输入，验证一次证明全部输入，但验证器只认识它学过的写法。

总体设计见[NLang程序验证设计](dev/verification/NLang-Verification.md)。验收编号沿用总体设计第8.1节。

- **现状（2026-12-19）**：v0.14.25完成收口合并——dev线`95d3e0b9`（含v0.13.18–v0.13.24）并入tensor-simd，合并基`72fee011`；裁决见docs/dev/v01425_dev_merge_design.md。dev线带来的点分多模块stdlib、泛型完善（四）（五）（六）、异常面与调试位置线随版生效；本线0.14.1–0.14.24交付面全部保留。CUDA腿在2×RTX 4090验收盒复跑为收尾项（本机无GPU时记录待验收）。
- **完成定义**：CPU＋CUDA双腿全量验收。CPU侧以全量ctest＋e2e绿为完成；CUDA侧按验收盒窗口门复跑，CUDA能力不降级到0.13.x。
- **验收盒**：2×RTX 4090 Ubuntu验收机（多GPU/长时验证按docs/dev/gate_tiering_design.md收口层调度；盒上常驻LLM推理服务，显存重的cuda语料走窗口门复跑）。
- **不排期**：`fp16`/`bf16`、`bool`元素种类、NN层级组合、autograd、ROCm/Metal均为显式递延或非目标，有真实消费者时单独立项。`bool`掩码现由比较结果配`tensor.where`承载；NN层级优先在标准库层用现有原语组合，成热路径瓶颈再下沉native；多后端已由设备分派表＋插件DLL预留。
- **编号与ABI**：本线最早的工作版本0.14.0（张量SIMD首批）已折叠入v0.13.7（v0.13.7合并裁决当时的幻影号判定时效止于当时；2026-12-21用户裁定0.14.0由主线当前版本取用为发布号）；其后分支以0.14.1起独立推进至0.14.24，收口版接续为0.14.25。宿主ABI取17（本线设备选择器钩子；dev线维持13不变）；NCU取2.36（dev线最新minor）；设备ABI取3。合并后三者均为唯一真源。

**已完成的版本**

| 版本 | 状态 | 做什么 | 设计与记录 |
| --- | --- | --- | --- |
| v0.15.1 | 已交付 | 实测NVM的整数位宽、溢出和短路规则，建立离线回归基准 | [设计](dev/verification/v0151_baseline_design.md) |
| v0.15.2 | 已交付 | 加入三种写法：`@requires`、`@ensures`和`@assert` | [设计](dev/verification/v0152_contracts_design.md) |
| v0.15.3 | 已交付 | 能验证分支、语句块和提前返回，诊断带源码位置 | [设计](dev/verification/v0153_goals_design.md) |
| v0.15.4 | 已交付 | 接入求解器Z3，不成立时给出反例 | [设计](dev/verification/v0154_solver_design.md) |
| v0.15.5 | 已交付 | 调用别的函数时，检查实参满足对方的前置条件，并能使用对方后置条件的保证 | [设计](dev/verification/v0155_calls_design.md) |
| v0.15.6 | 已交付 | 加入验收样例和契约基线，能发现契约与实现被一起改错 | [设计](dev/verification/v0156_audit_design.md) |
| v0.15.7 | 已交付 | 加入`ncc --verify`命令、JSON输出和严格模式 | [设计](dev/verification/v0157_cli_design.md) |
| v0.15.8 | 已交付 | 在NIDE里可以折叠契约、定位反例；完成首版集成验收 | [设计](dev/verification/v0158_ide_design.md) · [验收](dev/verification/v0158_acceptance.md) |
| v0.15.9 | 已交付 | 检查数组的空引用和越界 | [设计](dev/verification/v0159_arrays_design.md) |
| v0.15.10 | 已交付 | 验证带`@invariant`和`@decreases`的`while`循环 | [设计](dev/verification/v01510_loops_design.md) |
| v0.15.11 | 已交付 | 接口上可以写契约，由实现类来证明 | [设计](dev/verification/v01511_interfaces_design.md) |
| v0.15.12 | 已交付 | 类可以写`@invariant`，检查构造函数和各方法是否保持它 | [设计](dev/verification/v01512_classes_design.md) |
| v0.15.13 | 已交付 | 验证`throw`、`try/catch`的出口和递归函数 | [设计](dev/verification/v01513_exits_design.md) |
| v0.15.14 | 已交付 | 支持泛型函数、表达式匿名函数，以及多个源文件一起验证 | [设计](dev/verification/v01514_dependencies_design.md) |
| v0.16.1 | 已交付 | 线程让出或休眠之后，其他线程可能改掉的共享数据不再当作没变 | [设计](dev/verification/v0161_runtime_boundaries_design.md) |
| v0.16.2 | 评估完成 | 评估是否需要更复杂的证明工具，结论是暂不需要 | [评估结论](dev/verification/v0162_proof_evaluation.md) |
| v0.16.3 | 已交付 | 解析器升级为GLR。这一版不属于验证功能 | [设计](dev/v0163_glr_design.md) |
| v0.16.4 | 已交付 | 带`@invariant`的`while`循环每一圈都可能发生线程切换，所以每一圈重新检查字段 | [设计](dev/verification/v0164_implicit_scheduling_design.md) |
| v0.16.5 | 已交付 | `io.hasInput()`调用前后的状态变化可以推理 | [设计](dev/verification/v0165_io_host_design.md) |
| v0.16.6 | 已交付 | 函数会不会阻塞、会写哪些共享状态，沿调用链向上传递 | [设计与记录](dev/verification/v0166_to_v0169_design.md) |
| v0.16.7 | 已交付 | 被一把互斥锁保护的字段，在让出期间保持不变 | [设计与记录](dev/verification/v0166_to_v0169_design.md) |
| v0.16.8 | 已交付 | 两个参数指向同一个数组时，以及循环里写数组元素时的推理 | [设计与记录](dev/verification/v0166_to_v0169_design.md) |
| v0.16.9 | 已交付 | 命令行、项目记录和NIDE显示的结论与位置一致 | [设计与记录](dev/verification/v0166_to_v0169_design.md) |
| v0.16.10 | 已交付 | 用一组固定样本检查验证器本身：该通过的通过，该拒绝的拒绝 | [计划与记录](dev/verification/v01610_reliability_plan.md) |
| v0.16.11 | 已交付 | 自动生成小程序，把验证器的结论与实际运行结果对比 | [计划与记录](dev/verification/v01611_differential_plan.md) |
| v0.16.12 | 已交付 | 改了一个函数之后，预测哪些函数的结论会变 | [计划与记录](dev/verification/v01612_impact_plan.md) |
| v0.16.13 | 已交付 | 反复验证同一个工程时，复用没有变化的函数的上一轮结果 | [计划与记录](dev/verification/v01613_preview_plan.md) |
| v0.16.14 | 已交付 | 把反例实际运行一遍，区分「只有求解器给出」和「已经复现」 | [计划与记录](dev/verification/v01614_counterexample_plan.md) |
| v0.16.15 | 已交付 | 写数组元素之后，推理其他下标的元素哪些变了、哪些没变 | [计划与记录](dev/verification/v01615_array_plan.md) |
| v0.16.16 | 已交付 | 检查类里所有会写字段的方法是否都遵守同一把锁 | [计划与记录](dev/verification/v01616_writer_plan.md) |
| v0.16.17 | 已交付 | 在NIDE里后台验证已保存的工程；源码一改，旧结论作废 | [计划与记录](dev/verification/v01617_nide_plan.md) |
| v0.16.18 | 已交付 | 在5个仓库示例上试用验证器，记录哪些能验证、哪些不能、各花多少时间 | [计划与记录](dev/verification/v01618_pilot_plan.md) |
| v0.16.19 | 已交付 | 测量复用上一轮结果能省多少时间，结论是暂不默认开启复用 | [计划与记录](dev/verification/v01619_acceptance_plan.md) |

有两件事留到并入master时处理。一是v0.16.10对验证器的检查只在dev分支上做过，并入之后要在合并后的代码上再做一次。二是发布前的完整检查（AddressSanitizer全套、IDE整套测试、全量端到端测试、慢测试、文档检查和Release构建）按裁定在v0.16.24收尾时运行，其余四个小版本只运行受改动影响的Debug配置测试。

**计划中的版本**

每一版的完成标准见[v0.16.20起总体设计](dev/verification/v01620_onward_design.md)。

| 版本 | 状态 | 做什么 | 设计与记录 |
| --- | --- | --- | --- |
| v0.16.20 | 已交付 | 把验证方面的检查脚本登记为自动化测试 | [总体设计](dev/verification/v01620_onward_design.md) · [计划与记录](dev/verification/v01620_gate_plan.md) |
| v0.16.21 | 已交付 | 修复编译器在语义错误后崩溃的缺陷 | [实施计划](dev/verification/v01621_guard_plan.md) |
| v0.16.22 | 计划中 | 编辑后继续复用上一轮验证结果；在Release配置下实测耗时 | [实施计划](dev/verification/v01622_reuse_plan.md) |
| v0.16.23 | 计划中 | 验证目标改用完整签名标识；定下验证结果的格式 | [实施计划](dev/verification/v01623_targets_plan.md) |
| v0.16.24 | 计划中 | 生成证明义务时不中途停止；提供全仓库统计工具 | [实施计划](dev/verification/v01624_generation_plan.md) |
| 第二批（并入master之后） | 计划中 | 让验证器能检查普通代码：异常的流向、与Z3的通信方式、默认验证全部函数、按工程文件验证、支持`for`等常见写法、写验证指南 | 同上 |
| 第三批 | 计划中 | 为AI修改代码建立评审工具：契约差异报告、修复任务与复验、AI代理指南、验收样例的来源、试点评估 | 同上 |
| 第四批 | 计划中 | 让标准库自带契约：预置包携带契约、首批标准库契约、字符串与容器按契约推理、工程配置与标准库自检 | 同上 |

### 0.16.x：包管理器与后续批次

远期特性实施优先级的P1（2026-12-26排定）。`.nproj`声明依赖与版本约束，npkg工具从注册表解析并安装到工程内商店，锁文件定版，ncc/nvm按锁把依赖注入搜索路径。发布时包身份与依赖内嵌`.npkg`（容器格式1.2）。版本原定0.17.x系列，交付时按用户指示改记0.16.x线首个空槽v0.16.25（0.16.21至0.16.24为验证线预约槽），0.17.x编号让出。

| 版本 | 状态 | 做什么 | 设计与记录 |
| --- | --- | --- | --- |
| v0.16.25 | 已交付 | 首版：本地注册表、依赖声明与内嵌manifest、npkg安装/发布/清单、锁文件与编译器消费 | [设计](dev/package_manager_design.md) |
| v0.16.26 | 已交付 | 顺延小项清账（npkg list缺锁指引、保留键限定、ParseManifest收紧、非ASCII包名钉、narrowing拼写）＋Linux持续集成（TGZ/DEB包、GitHub Actions工作流、WSL e2e修绿） | [设计](dev/linux_ci_design.md) |
| v0.16.27 | 已交付 | 编译器智能指针改造（持有面全部unique_ptr化，错误路径改RAII，ASan目标泄漏家族消失）＋标准库大文件拆分测量结案＋验证夹具修复、VM `<exception>`包含修复、e2e注册守卫瞬态探针豁免＋递延四项清账（SIMD尾越界、docs门禁四面在场、ASan整树开泄漏检测转绿、尺寸债务清零） | [设计](dev/smart_pointer_conversion_design.md)、[拆分结案](dev/stdlib_split_closure_design.md)、[递延清账](dev/deferred_settlement_v01627_design.md) |
| v0.16.28 | 已交付 | 端到端测试的确定性与分片：分片经双面A/B（Windows 8、WSL 4）转正为默认跑法（GitHub Actions与WSL检查脚本同形，前门缺省由运行器派生完整默认游程）、ping_stress断言改凭原生missed-wake计数（net.pingWakeOverruns）、宏实参失配双面同判硬错（/we4002 /we4003）、net e2e Linux行凭v0.16.26证据审计销账、check_source_size_test.py登记入ctest、终审修复与小项清账（出厂ab模式现场实证相等、运行器退出码改裁决、carrier的e2e腿游程改由腿上运行器派生） | [设计](dev/e2e_determinism_v01628_design.md)、[前门修复](dev/e2e_frontdoor_systemic_fix_design.md) |
| v0.16.29 | 已交付 | TheAST进程级单例去单例化：builder持有语法树、Current()当前树接口与CurrentTreeGuard（Debug逆序析构断言、Release退化形状逐点入设计§五）、四入口作用域守卫（BuildArtifacts同树双层）、交叠缺陷红→绿见证、compileCrossPair经密封.ncu产物交接；e2e运行器过期守卫扩至原生包DLL：定位器镜像加载器搜索顺序（首中即VM所载）、按界拆修法（vcxproj细界纯rebuild／ninja回退界forced-clean）、包根改由定位器派生、非工具源辖界在单choke point恢复（40cb8f6b遗失）；四面全绿（Windows ctest 228/228、e2e全语料8分片＋examples腿与串行逐条判等2885/0/1、WSL dbg 228/228、WSL asan 228/228零泄漏块）、守卫演练三段实跑、终审0 Critical/0 Important（6 Minor缓办入账）、master落地合并唯一冲突keep-both |
| v0.16.30 | 已交付 | 标准库补全与命名整备：io.print/eprint改printLine/eprintLine并配编译期具名退役表（先例out标记与强制三函数）、容器尺寸动词统一length()、thread.getFailure与tensor标量臂正名、fs补路径/属性/操作三族（join迁.n，新面能用nlang实现的以.n落实）、web三处私有路径助手收敛 | [设计](dev/stdlib_completion_v01630_design.md)、[计划](dev/stdlib_completion_v01630_plan.md) |
## 合并记录

| 次序 | 时间 | 成版 | 内容 |
| --- | --- | --- | --- |
| 第一次 | 2026-11-23 | v0.13.11 | dev的136条提交并入master |
| 第二次 | 2026-11-26 | 发布v0.13.13 | 两条线里`0.13.12`的内容合并成一个版本；dev的v0.13.12a保留 |
| 第三次 | 2026-11-30 | 随v0.13.14发布 | dev的50条提交并入master |
| 第四次 | 2026-12-08 | v0.13.17 | master线的v0.13.14至v0.13.16并入dev |
| 第五次 | 2026-12-19 | v0.13.24 | master线的v0.13.20、v0.13.21并入dev |
| 第六次 | 2026-12-22 | v0.14.0 | dev线的工作并入master |
| 第七次 | 2026-12-24 | v0.16.0 | 验证线（v0.15.6至v0.15.14）和张量线（0.14.1至0.14.32）先后并入master |
| 第八次 | 2026-12-26 | — | dev线v0.16.1至v0.16.25整树并入master（用户裁定不再逐项移植）；11处冲突按面融合：文法并入master的零参直接初始化臂与`is`类型测试臂、手册nvm面并集、CHANGELOG按版本序拼接、roadmap取dev结构并保留张量线验收定义 |

合并后的基线：文件格式NCU 2.36，宿主ABI 17，设备ABI 3。2026-12-26第八次合并后，dev线v0.16.1至v0.16.25已整树并入master；master独有的tensor与语言面改动dev线分支尚未接收，待下次master→dev合并同步。

## 还没有做完的事

下表是各版留下的递延事项。状态以登记时为准。

| 事项 | 登记于 | 什么条件下做 |
| --- | --- | --- |
| ping的等待方式需要重做 | v0.13.6 | 等平台的等待方式确定之后 |
| `net`相关的端到端测试在Linux上运行，并接入验证检查 | v0.13.6 | 已由 v0.16.26 解决（2026-12-28 凭证据审计销账，三段证据链见 e2e_determinism_v01628_design.md §四） |
| 标准库自身的DLL迁移 | v0.13.12 | 等Linux的部署方式确定 |
| 被替换异常的列表 | v0.13.23 | 等出现真实需要时再立项 |
| CUDA Graphs | v0.14.18 | 等有真实的使用场景，并满足评审定下的三项条件 |
| 多块设备并发执行张量操作时的错误状态和资源加锁 | 2026-12-23登记，由v0.15.0.f3顺延 | 单独立项。v0.15.0.f1至f3只修了单线程下就能看到的问题 |
| 验证方面的检查全部登记为自动化测试 | 2026-12-23登记 | 已由v0.16.20解决（2026-12-25） |
| ASan下张量原生SIMD归约越界读（`VecReduceSse2.cpp`的`SumF32Sse2`，`_mm_loadu_ps`尾部读过界16字节；三份普查均在，预存缺陷非v0.16.27引入） | 2026-12-27登记（v0.16.27普查发现） | 已由v0.16.27解决（2026-12-27）：触发形`count%4∈{0,1}`；同习语两处一并修复，尾形逐层回归覆盖 |
| TheAST进程级单例的去单例化 | 2026-12-27登记（v0.16.27项三普查发现） | 多构建器生命期交叠时先析构者清空后者的合并树（潜在缺陷非泄漏源）；去单例须为运行时反查（InstanceOf、SnLiteralExpr::EvalByRTTI）设计「当前树」接口，随v0.17量级工程另行立项。2026-12-28用户裁定改号v0.16.29立项，已由v0.16.29交付（2026-12-30盖章） |
| 运行器过期守卫不含原生包DLL | 2026-12-28登记（v0.16.28执行发现） | 原生源改动后需手建nlang_net与nlang_embed_deploy，失败响亮不静默；补守卫需跨平台定位原生包，等下个版本立项。已由v0.16.29接手（跨平台定位与过期判定入守卫），已交付 |
| 分片腿顺序执行 | 2026-12-28登记（v0.16.28执行发现） | 前门目标是判词守恒而非墙钟；等CI时长成为瓶颈时再立项并行化 |
| math缩写族（absi/absf/mini/maxi/minf/maxf/clampi/clampf） | 2026-12-30登记（v0.16.30普查） | 机制先例树内已证（tensor.n同名.n超载派生异名native、net下划线native＋.n包装），无立项前置；缓议纯因范围与churn（e2e实测46处/6文件），C系abs/fabs先例可辩护现状。等该面再被触碰时顺手做 |
| Object.equals/String.equals返回int、Dict.remove返回int而Set.remove返回bool | 2026-12-30登记（v0.16.30普查） | 前奏协议改动，触及所有override与全语料，量级自成一版 |
| fs缓议四项：split、递归walk、temp文件、权限/属主属性 | 2026-12-30登记（v0.16.30设计§五） | split无调用方（basename/dirname可组合）；walk的排序与过滤语义需独立设计；temp的清理生命期需独立设计；权限属POSIX位与Windows ACL的平台矩阵。各自等真实调用方或独立设计再立项 |

另有一项长期豁免：`e2e_runner_timing_gate`里的三项检查因为本机IPv4环回的ping性能问题而豁免，2026-11-26决定不解冻。

## 远期特性

实施顺序与处置理由见下方「实施优先级」（2026-12-26排定）。

- 枚举方法的引用；多播委托；`Func`的协变与逆变。等真实使用场景提需求，三者里多播委托与自动化场景的定位最契合。
- 编译器内部的内存管理全部改用智能指针，替换文法和构建器里的裸`new`（v0.16.27实施，[设计](dev/smart_pointer_conversion_design.md)）。穿插在验证线批次之间渐进实施，也是LLVM后端的前置准备。v0.16.27已交付：持有面全部unique_ptr化，构建器错误路径改RAII，ASan整树普查目标泄漏家族消失且无新增。
- 历史源文件里的中文注释和文件头改成英文。随触碰相应文件顺手做，不做独立批次。
- 基于LLVM的本地代码生成后端。等通用代码出现真实性能瓶颈再立项。
- 包管理器，管理模块之间的依赖。远期特性中最先实施，与验证线第三批的AI代理评审工具协同。
- web框架的其余功能，以[设计文档](dev/web_framework_design.md)第九章为准。等实际使用拉动。
- 标准库大文件继续拆分（v0.16.27测量结案，[设计](dev/stdlib_split_closure_design.md)）：`stdlib/regex.n`测得单一SCC`{Match, Regex}`，类级拆分被否证；`stdlib/web.n`包级核心测得`{RequestContext, Middleware}`强连通，其余三类是内核成员或框架内部适配器，且根低于五百线，不再拆；http的机械拆分已在v0.13.14/18交付，不再二拆，传输层条目维持「核心接口化之后再分」的前置条件不动。全库无未钉的超五百行stdlib文件。
- 字符串不装箱的替代方案（并入对象堆、带标签的引用）。成本很高，要评估须单独立项。等profiling证明装箱是真瓶颈。
- LSP支持（VS Code、JetBrains）。最后实施。
- Linux的持续集成构建（TGZ包和DEB包）；macOS支持。Linux CI先行，保住v0.14.10的移植成果，并销账「net端到端测试在Linux上运行」的递延；macOS随后复用同一套管线。v0.16.26销账Linux部分：TGZ/DEB包与GitHub Actions工作流落地，e2e语料在Linux真跑（2882通过0失败）；macOS部分仍递延。
- 安装包组件化（只装工具或只装IDE），并捆绑VC++运行库。随版本顺手做。
- 文档子系统：把示例审计扩展到规范和VM架构文档里需要运行的代码块；决定是否做中英双站。随版本顺手做。
- 明确不做、有需要再立项：`fp16`和`bf16`、`bool`元素类型、神经网络层的组合、自动求导、ROCm和Metal后端。
- 不排期：`///`包裹的多行注释。

## 实施优先级

验证线（v0.16.21至v0.16.24及其后三批）是既定主线。远期项按下面的顺序实施，以批次间隙穿插的节奏推进。

| 优先级 | 阶段 | 说明 |
|--------|------|------|
| P1 | 包管理器 | 远期特性中最先实施（用户指示2026-12-26）。模块系统的地基已成熟（NCU 2.36、包产物编译期使用、十三个标准库包），缺的是分发与依赖声明这一层；与验证线第三批的AI代理评审工具协同 |
| P2 | Linux的持续集成构建（TGZ包和DEB包） | 保住v0.14.10的移植成果，并销账「net端到端测试在Linux上运行」的递延；macOS支持随后复用同一套打包管线。v0.16.26已交付 |
| P3 | 编译器智能指针改造、标准库大文件拆分 | 穿插在批次之间的工程质量投资；智能指针改造也是LLVM后端的前置准备。v0.16.27已交付 |
| P4 | LSP支持 | 最后实施（用户指示2026-08-21） |

缓做项的启动条件：LLVM后端等通用代码出现真实性能瓶颈；字符串不装箱等profiling证明装箱是真瓶颈后单独立项评估；枚举方法引用、多播委托、`Func`协变逆变、web框架其余功能等真实使用场景提需求。

## 文档索引

| 文档 | 说明 |
|------|------|
| docs/user_manual/{zh,en}/specification/ | NLang语言规范（语言、标准库、二进制格式、参考页），带§ 条款编号，中英双树各70页 |
| docs/user_manual/{zh,en}/vm-architecture/ | VM架构设计（编译管线、堆布局、GC算法、指令集、库机制），一章一页16篇，中英双树 |
