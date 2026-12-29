# v0.16.23 验证目标的标识与验证结果的格式

基准为dev的`637b80e6`（v0.16.19）。[总体设计](v01620_onward_design.md)第5.2节。本版由主会话实现（复杂度高：跨ncc、NIDE和全部Python工具）。

## 1. 目标与边界

目标：

1. 验证目标的标识统一为「所在模块、完整名称、完整签名」，默认验证、严格模式的策略文件、依赖索引、交互复用都用这一种标识。
2. 不再把「被调用但没有函数体，或同名重载分不清」的函数名当作验证目标；默认模式只列分析范围内本次编译定义的函数。
3. 验证结果的格式一次定全：按函数分组、固定的类别标识、源码位置、每个函数的结论（按总体设计「结论是怎样得出的」规则表计算）、整体统计。此后字段不再改动，后续版本只增加取值。
4. 全部使用方（NIDE、`tools/`下的Python脚本、`tests/verification`的检查脚本）在同一版本内改用新格式。

非目标：

- 不改变验证器对函数的推理能力（那是v0.16.24和第二批的事）。
- 默认验证哪些函数不变：仍然是有契约或`@assert`的函数。
- 不改退出码语义（整体结论与退出码在第二批第3步）。

## 2. 设计决定

1. **标识的拼写**：`模块.限定名(参数类型表)`。重载按参数类型表区分；策略文件`<target name="...">`接受同一拼写，同名重载不再要求包装函数（手册该限制随本版删除）。拼写由一个函数生成，ncc、策略文件解析、`--defer`、`--verification-index`输出、Python工具的键全部用它，不各自拼接。勘察补充：`VerificationIndex.inc`的`Json`已经输出每函数的`signature`（`fn->ToString()`），Python端`verification_graph.py`已消费它——标识拼写以`ToString()`的签名为准，不再另造签名格式；`Index`的键从裸名改为这一拼写后，`Json`的`match`查找与`target`判定同步改写。
2. **默认目标的枚举**：`src/tools/ncc/VerifyCommand.cpp`的`Index`改为按完整签名建表，不再以裸名碰撞置空；`Run`的默认枚举改为「本次编译定义（非导入成员）且有契约或`@assert`的函数」，被引用到的外部函数不进目标表——它们作为依赖在调用点检查。
3. **格式**（字段名以实现评审为准，此后冻结）：

```json
{"functions":[{"function":"mod.halve(int)","conclusion":"有缺陷","checks":[
  {"property":"normal_return","status":"Failed","line":1,
   "values":{"n":"-1"},"path":[{"line":2,"truth":true}]}]}],
 "totals":{"Verified":3,"Failed":1,"Unsupported":0,"Unknown":0}}
```

4. **类别标识**：每条诊断带`category`（稳定标识，如`unsupported_statement`、`unbound_scalar`）与`message`（现行文字）。标识在发射点逐条登记，v0.16.24的生成改造直接复用。
5. **每个函数的结论**：按总体设计规则表现在就计算（有任何`Failed`为有缺陷；其次有未支持或无法判定为未能检查完；否则通过）。

## 3. 使用方清单（同版本全部改完）

`src/tools/ncc/VerifyCommand.cpp`与`VerificationOutput.inc`（格式）；NIDE报告解析与结果窗（`src/tools/nide/`及`tests/test_nide/`）；`tools/`下`verify_project.py`、`verify_impact.py`、`verify_preview.py`、`verify_counterexample.py`、`verification_audit.py`、`verification_differential.py`、`verification_pilot.py`、`verification_acceptance.py`、`verification_graph.py`；`tests/verification/check_*.py`的断言；`docs/user_manual`中验证相关页与规范第6章的示例输出。

勘察补充（2026-12-25，主会话）：

- NIDE的入口是`CodeEditorVerification.cpp:29`的`verificationRows`（离线报告）与`SavedVerification.cpp:89、102`（已保存工程的验证）。它读`gate`、`mode`、`assumptions`＋`assumptionCount`（两处须一致）、`checks[]`的`status/property/location/related_lines/path`、`gate == "passed"`时的`summary`四个数组；**失败是按状态枚举自行推导的，不读结论字段**——迁移后它应改读函数的`conclusion`，推导逻辑退役。
- 同一入口还校验工程证据形态：`inputs.schema`取值2（普通）、3/4（条件）、5（严格）。格式的分组结构一变，`verify_project.py`的快照schema与NIDE的校验两侧必须同步升版本，不同步即互相拒绝（这正好是fail-closed的，迁移期两侧一起改）。
- `CodeEditorVerification.cpp:58`还有一条legacy兼容臂（`blocked`且无`mode`按旧失败报告处理）；不向下兼容的裁定下，这条臂随本版删除。
- Python工具的读取面（2026-12-25 grep核实）：`verification_audit`、`verification_differential`、`verification_pilot`、`verification_acceptance`、`verify_counterexample`、`verify_impact`、`verification_graph`、`verify_preview`全部读同一套信封字段（`gate`、`mode`、`assumptions`、`assumptionCount`、`checks`）加逐条字段（`target`、`function`、`property`、`status`、`location`、`related_lines`、`path`、`values`）。因此迁移是机械的：信封保持、`checks`改挂在按函数分组的结构下、目标拼写统一为完整签名。逐工具改动点：`verify_impact`与`verification_graph`的目标身份（`targets()`、`candidates_for`）、`verify_preview`的`--defer`与缓存键、`verify_counterexample`的`target==function`约定（新拼写下两者不同，需按签名取）、其余工具的`report["checks"]`遍历改为`functions[].checks`。

## 4. 验收

1. 只导入`tensor`的文件（如`examples/tensor_tour.n`）不再出现`missing or ambiguous function`诊断。
2. 策略文件用完整签名区分同名重载并分别验证；两个`identity(int)`与`identity(long)`样例各得各的结论。
3. 每个函数带`conclusion`字段，规则表逐行有正反例（`check_reports.py`扩用例）。
4. §3清单全部改用新格式，相关测试全绿；`git grep`确认没有旧字段名的残留读取。
5. NIDE离屏测试通过；文本输出与新JSON同源。
6. T0影响映射选出的Debug测试全绿。

## 5. 实施顺序

1. 标识函数与`Index`改造，ncc单测先行（先红后绿）。
2. 输出格式与类别标识；`check_reports.py`扩用例。
3. Python工具与检查脚本逐个迁移，逐个跑绿。
4. NIDE迁移与离屏测试。
5. 手册与规范示例同步。
6. 验证记录。

## 6. 复审要点

- 策略文件是安全面：目标名必须仍然只能选择本次分析范围内的函数，不得因拼写放宽而选中任意模块。
- `--defer`与交互复用的键随标识变化，v0.16.19测得的五个场景在本版要用新键复跑一遍核对。
- 文本输出与JSON同源，不得出现两处拼装。
- 冻结字段：本版之后新增内容只能作为新取值或新字段追加，不改既有字段名。

## 验证记录

2026-12-28，dev。保留已有完整签名提交，合入origin/dev的包管理提交e1273ab7，仓库VERSION保持0.16.25。策略、索引和延后列表均按TargetKey解析。自由函数沿用ToString拼写，类方法带类前缀，构造器只写一次类名。默认目标以实际父节点筛选，避免把构造器当作自由函数。不同模块出现无法区分的相同键时拒绝歧义。

JSON按被检查函数分组，保留发起目标。函数结论为passed、defective、incomplete。totals按状态计数。诊断以category和message分列，未专门分类的生成错误使用unsupported_construct。工程schema分别更新为6、7、8、9。NIDE核对分组、统计与结论，拒绝旧格式。Qwen独立复审未报告中高问题。

VS2022 Debug定向验收通过。两个重载分别按策略选择，tensor_tour仅报告无目标。CLI、工程复核、类、接口、循环、数组、条件边界、宿主、回调、异常、单锁、预览、失效、重放、差分、试点、固定审计及五个交互验收场景通过。Qt离屏编辑器48项通过，外部报告用例经check_reports.py单独通过。验证目标、求解器和手册测试通过。未运行发布级T2，合并与补签按第一批收尾安排。

主会话独立复验（2026-12-29）：tensor_tour实测仅剩1条正确的「no verification targets」scope行（此前40条歧义诊断全部消除）；`verification_(targets|reports)_tests`通过；`check_reports.py`含CLI臂通过；IDE树`editor_tests`48项离屏全绿（复跑时确认Qt平台插件路径用msvc2019_64/plugins/platforms——一次误传路径导致无头运行失败弹窗，属测试环境问题非代码问题）。28项验证族在v0.16.22批次一并全绿。
