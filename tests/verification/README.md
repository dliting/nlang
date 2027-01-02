# 程序验证基准

在仓库根目录用py313运行。两组检查彼此独立，普通构建及NVM测试均无需安装Z3。

```powershell
foreach ($mode in 'Debug','Release') {
    cmake --build build-dev --config $mode --target ncc nvm ndisasm
    python tests/verification/check_runtime.py build-dev/src/tools/ncc/$mode/ncc.exe build-dev/src/tools/nvm/$mode/nvm.exe
    python tests/verification/check_contracts.py build-dev/src/tools/ncc/$mode/ncc.exe build-dev/src/tools/nvm/$mode/nvm.exe build-dev/src/tools/ndisasm/$mode/ndisasm.exe
}
python tests/verification/check.py --z3 D:/path/to/z3.exe
```

若Z3已在PATH中，可省略`--z3`。离线脚本逐项比对附录B中的20项读区间检查、22项作用域检查和3项算术检查。预期结果见[expected.json](expected.json)。结果不符退出1，工具失败退出2。求解通过只说明这些逻辑查询符合预期。

## 首次实测

基准为dev分支`e0fe092bcfe69c14a55aecb196c4a77d1a4b14ea`，Windows x64、VS2022、ncc和nvm均为0.13.24。Debug与Release结果一致。Z3 5.5.0离线查询通过45/45。

dev快进至`412df9bcb1e9d66475ba2ed82de16215afa442e0`后，在相同环境重新构建。两种构建均通过全部11个探针和A10，编译与运行的进程计数保持不变，离线查询仍通过45/45。

每个源文件先用`ncc build <源文件> -o <制品>`编译，成功后用`nvm <制品>`在独立进程执行，每步限时15秒。除表中特别标注的情况外，编译和运行均退出0。多行标准输出按顺序列出。

| 探针 | 结果 |
|---|---|
| 01 | 嵌套块与两处提前返回依次输出100、-1、-1 |
| 02、short | 常量和形参两种写法均只输出2。两个右操作数都未调用mark |
| 03、sub | 2147483647加1得到-2147483648，-2147483648减1得到2147483647 |
| 04 | 100、256显式转为byte后分别输出100、0 |
| 05 | result、requires、ensures均可作普通标识符，输出4 |
| 06 | 编译退出1，第1、7行第1列均报告syntax error和Invalid statement。未运行 |
| 07、neg | -7除以2得到-3。随后除零触发DivByZeroException，退出101。单独测试负数商输出-3 |
| div | -2147483648除以-1得到-2147483648 |

[类型表](../../include/nlang/runtime/PrimitiveTypes.h)定义int为有符号32位，byte为有符号8位。参数形式的探针经ndisasm核对，函数体中保留了`add<int>`、`sub<int>`、`div<int>`、`prim_cast int -> byte`和条件跳转。结果与语言规格第4、5、8章相符。附录B的64位实验不代表int的实际宽度。

[执行器](../../src/vm/VmExecutorOpsPrim.cpp)在分派前检查零除数。[整数运算实现](../../src/vm/PrimRowEntry.h)对除以-1使用无符号减法。加减直接使用C++有符号运算，发生溢出时C++标准不保证回绕。本次实测不能证明其他工具链也符合NLang规格。

[词法规则](../../src/compiler/grammar/nlang.l)将未专门匹配的单字符按字符值返回。表中06记录引入注解前的语法诊断。引入注解后，06的原始源码应编译并执行成功，退出0且无输出。05仍检查普通名称兼容性。check_contracts.py另测名称、类型、语句归属和反汇编。

## A10旧项目

使用未修改的[hello_project](../../examples/hello_project/hello_project.nproj)。通过`ncc build -p <项目> -o <制品.npkg>`构建，再用nvm运行。跨文件调用返回42，程序无输出，两个进程均退出0。初次采集时，另用Windows作业对象分别统计编译与运行的进程总数，两种构建的四次计数均为1，未启动求解器子进程。脚本复测编译、退出码与标准输出，进程计数为本次独立采集的证据。

## 单函数求解与反例回放

`verification_solver_tests`使用真实编译器检查编码、进程退出和响应解析，无需Z3。完整验证另需指定Z3、ncc和nvm。以下命令在仓库根目录执行，使用py313环境，并将`$z3`设置为Z3可执行文件路径。

```powershell
cmake --build build-dev --config Debug --target test_verification_solver ncc nvm nlang_stdlib_package
python tests/verification/check_solver.py build-dev/tests/Debug/test_verification_solver.exe build-dev/tests/Debug/test_solver_protocol.exe build-dev/stdlib --z3 "$z3" --ncc build-dev/src/tools/ncc/Debug/ncc.exe --nvm build-dev/src/tools/nvm/Debug/nvm.exe
```

完整验证将严格小于和回绕加法的模型输入写入临时源码，再用ncc编译、nvm执行。还会回放固定的整数边界和包长反例。缺少指定工具、执行超时或实际结果与预期不符时，脚本以非零状态退出。

## 契约面基线

契约面（ContractChecker）的最小编译器e2e族已挂载到`tests/e2e/families/56-contract-diagnostics.txt`：`@requires`/`@ensures`/`@assert`各含正负例，普通构建只做名称与类型检查、不依赖求解器。`tests/verification/`的其余检查脚本挂载由v0.16.20完成（23个脚本登记为ctest条目，见下文v0.16.20小节）。

## NVM 运行时边界

```sh
python tests/verification/check_boundaries.py path/to/ncc path/to/z3 path/to/nvm
python tests/verification/check_io_host.py path/to/ncc path/to/z3 path/to/nvm path/to/nlang_io.dll path/to/stdlib
```

check_io_host.py 在临时目录复制本次构建文件作为测试参考，覆盖真实输入、EOF、宿主变化和摘要失效。生产使用需要独立审查的参考副本。

调度专项覆盖循环头、回边、continue清理、递减、旧模型复核，比较调度前后字段、局部副本、别名、入口观察和分支，检查未授权调用与项目假设变化。原有 check_runtime.py 另运行双线程信号量探针、无显式让出的循环探针、空引用与数组越界负例，不依赖求解器。

v0.16.6 跨调用效果与递归摘要

`python tests/verification/check_effects.py path/to/ncc path/to/z3`

v0.16.7 单把互斥锁与字段验证

`python tests/verification/check_mutex.py path/to/ncc path/to/z3`

v0.16.8 一维数组别名与循环回边

`python tests/verification/check_shared_arrays.py path/to/ncc path/to/z3`

v0.16.9 严格验证和报告一致性

`python tests/verification/check_reports.py path/to/ncc path/to/z3 path/to/nvm [path/to/test_editor]`。最后一项启用真实Qt报告交互测试。离屏运行前设置`QT_QPA_PLATFORM=offscreen`和指向对应Qt版本的`QT_QPA_PLATFORM_PLUGIN_PATH`。

v0.16.10 验证器审计

`python tests/verification/check_audit.py path/to/ncc path/to/nvm path/to/z3`。覆盖正反例、目标丢失、假设改变、构建身份变化、图顺序及禁止覆盖已有基线。单独留存证据与跨构建对照见[实施记录](../../docs/dev/verification/v01610_reliability_plan.md)。

v0.16.11 差分测试

`python tests/verification/check_differential.py path/to/ncc path/to/nvm path/to/z3`。覆盖独立解释、生成重放、错误通过检测和运算错误缩减。批量命令见[实施记录](../../docs/dev/verification/v01611_differential_plan.md)。

v0.16.12 依赖失效预测

`python tests/verification/check_impact.py path/to/ncc path/to/z3`。覆盖跨模块调用、重载、递归组、函数体与契约变化、未知回调、工具指纹、损坏或篡改的基线及防覆盖行为。见[实施记录](../../docs/dev/verification/v01612_impact_plan.md)。

v0.16.13 交互验证

`python tests/verification/check_preview.py path/to/ncc path/to/z3`。将每轮预览与独立全量检查对照，覆盖命令隔离、依赖更改、失败恢复、清空、损坏、容量、取消及并发编辑。见[实施记录](../../docs/dev/verification/v01613_preview_plan.md)。

v0.16.14 反例证据

`python tests/verification/check_counterexample.py path/to/ncc path/to/nvm path/to/z3`。覆盖分支、负值、整数边界、路径不一致、无法重放、未决目标和防覆盖。见[实施记录](../../docs/dev/verification/v01614_counterexample_plan.md)。

v0.16.15 数组写入

`python tests/verification/check_shared_arrays.py path/to/ncc path/to/z3`。覆盖异址保持、同址覆盖、关系未知、别名、分支、交接与回边。见[实施记录](../../docs/dev/verification/v01615_array_plan.md)。

v0.16.16 写入者核对

`python tests/verification/check_mutex.py path/to/ncc path/to/z3`。覆盖私有写入、分字段报告、异常清理、错误锁和持锁退出。见[实施记录](../../docs/dev/verification/v01616_writer_plan.md)。

v0.16.18 工程验证试点

`python tests/verification/check_pilot.py path/to/ncc path/to/nvm path/to/z3`。覆盖五个仓库样本的正向目标与互斥对照、原件不变、目标缺失、输入与工具变化、超时、结果不一致、负对照误通过及禁止覆盖。见[实施记录](../../docs/dev/verification/v01618_pilot_plan.md)。

v0.16.19 集成验收

`python tests/verification/check_acceptance.py path/to/ncc path/to/nvm path/to/z3`。快速模式覆盖五种复用场景、严格验证独立可用、指标与决定一致性、过期成功拒绝及禁止覆盖。完整测量见[实施记录](../../docs/dev/verification/v01619_acceptance_plan.md)。

v0.16.20 自动化登记

23个检查脚本已登记为ctest条目`verification_<脚本名去check前缀>_tests`（`check.py`取`verification_check_tests`）。运行：

```sh
ctest --test-dir build-dev -C Debug -R '^verification_.*_tests$'
```

Z3按`NLANG_Z3`、ctest所用解释器的同目录及`Scripts`/`bin`、`PATH`顺序查找；找不到时条目跳过（退出77），`tools/gate.sh`的判定行显示`SKIP n`，不计为通过。Debug实测秒数与慢集见[gate_time_reference.txt](../gate_time_reference.txt)；`verification_acceptance_tests`与`verification_preview_tests`超过60秒，只在提交前批次运行。

v0.16.24 生成不中途停止与全仓库普查

`python tests/verification/check_generation.py path/to/ncc path/to/z3`。覆盖总体设计例4：断言与除数的失败保留，未支持语句单列，未支持之后的断言记`Unknown`；函数结论按`Failed`优先、其次未支持或未决为未能检查完。

全仓库统计：`python tools/verification_census.py --ncc path/to/ncc --z3 path/to/z3 --output new.json`。按2026-12-25同口径（标量返回的自由函数）输出函数结论、首处未支持类别与比例，只写新JSON；缺少同目录依赖的单文件分析失败单独计数。
