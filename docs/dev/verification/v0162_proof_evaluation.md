# v0.16.2 复杂证明需求评估

基准为 dev 的 bd8fdf7b，包含 v0.16.1。按[总体设计第 6.7 节](NLang-Verification.md)和[评估步骤](v016x_roadmap.md)，本轮结束评估，暂不试接外部证明助手。保留现有 Z3 路径、普通构建依赖和全部验证义务。

## 证据与范围

- [初筛](v016x_roadmap.md)覆盖 examples、stdlib 和 tests/e2e 的 3041 个受跟踪源码。该次文本检索未定位到反复失败的真实契约。它不覆盖动态生成的测试或外部用户项目。
- 另查 tests/verification 的 Python 用例。check_cli.py 以零毫秒预算主动触发 Unknown，同一 identity 正例在正常预算下预期可证。该用例检查超时诊断。缺失求解器、未支持语义和真实反例也不能计为复杂证明需求。
- 在 Windows Debug ncc 0.16.1、Z3 5.5.0 上重跑以下命令，两个脚本退出码均为 0。循环用例覆盖拆分不变量、入口与保持性、递减和退出。递归用例覆盖直接与相互递归。将步长改为 2 破坏保持性、递归参数不变破坏递减的负例均按预期失败。

~~~powershell
$cc = 'build-dev/src/tools/ncc/Debug/ncc.exe'
$z3 = 'D:/dev/miniconda3/envs/py313/bin/z3.exe'
python tests/verification/check_loops.py $cc $z3
python tests/verification/check_exits.py $cc $z3
~~~

未获得外部项目失败记录。上述样本不足以断言所有目标都可自动证明。本轮没有找到可供试接的重复未决目标，因此没有进行外部工具性能对比，也不新增注解、插件接口或后端。

## 重新评估条件

若真实项目反复出现同类有效目标，保存源码、契约、工具版本、资源预算、生成目标与求解记录。先排除建模缺口，再以可检查引理和归纳分解重试。仍有未决子目标时仅试接一个目标，按第 6.7 节核对语义、依赖和证明完整性，并保留原有负例。
