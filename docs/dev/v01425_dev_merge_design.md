# v0.14.25 收口合并概要设计（tensor-simd ← dev）

## 一、背景与目标

tensor-simd线与dev线自合并基`72fee011`（2026-11-30）分叉：dev线演进292个提交（v0.13.18–v0.13.24），tensor-simd线演进231个提交（v0.14.10–v0.14.24及验证工具批）。本轮把dev线并入tensor-simd，形成主线首个设备后端版v0.14.25（dev侧roadmap已排定该版本号）。

dev线带来的用户可见面：stdlib七包点分多模块拆分（含`tensor.kernel`）、泛型完善（四）（五）（六）（约束、方法级类型参数、用户定义泛型struct与cell粒度布局）、异常面改进（`defer`/`when`/回溯/退出码101）、调试位置与执行分离（行号表）。

tensor-simd线保留交付面：设备后端与CUDA插件、异步执行、索引/切片/广播赋值、排序与unique、流编排、多GPU、Linux移植、负下标、批量matmul、VM数组类型行空间预注册。

## 二、事实盘点

- 冲突面37文件：元数据（VERSION/CHANGELOG/SYNC_BASELINE/roadmap）、手册6页、C++ 8文件、stdlib 2文件（`http.n`/`tensor.n`）、测试与门禁工具12文件。
- dev把`tests/e2e/manifest.txt`改为按族文件物理拆分；本线在该清单上的新增行须迁入对应族文件。
- dev把`stdlib/tensor.n`拆为`tensor.n`（根，183行）＋`tensor/kernel.n`（312行）；本线`tensor.n`为838行，含本线新增的约330行声明，两线在同一文件族交叠。
- NCU：dev取2.36，本线未在合并基之后新增线格式字段，合并取2.36。
- 宿主ABI：dev保持13，本线17（设备选择器钩子）；合并取17。设备ABI取3。
- `src/vm/VmExecutorFormat.cpp`：本线为过源码规模守卫把数组/视图渲染族拆到`VmExecutorFormatArray.cpp`；dev在原子文件内新增`RTK_Func`元素臂与`FormatBoxedRecord`调用。

## 三、裁决

### D-1 版本与变更记录

`VERSION`取0.14.25。`CHANGELOG.md`与`CHANGELOG.zh-CN.md`按版本降序缝合：0.14.25合并节 → 本线0.14.24–0.14.1 → dev线0.13.24–0.13.14d → 两线共有的0.13.14及更早（取dev侧定版文本）。

### D-2 线格式与ABI

NCU取2.36（dev最新minor，已由自动合并落值）。宿主ABI维持17。设备ABI维持3。手册格式章与ABI章按合并后真源复核。

### D-3 stdlib布局：采用dev的点分多模块

七包均采用dev的拆分形态。tensor包因本线新增面扩张，拆为四个模块：

- `tensor.n`（根）：创建包装（`full`/`arange`/`uniform`）与激活复合（`relu`/`sigmoid`/`softmax`/`crossEntropyLoss`）；
- `tensor/kernel.n`：dev迁移的50个内核名＋本线新增的同类重载（`maxAxis`/`minAxis`的int/long、`argmin`/`argmax`的long、比较族与标量臂、`gather1d`以外的基础算子）；
- `tensor/index.n`：`gather1d`、`where`、`sort`/`argsort`、`takeAlongAxis`、`unique`/`uniqueCounts`、`scatter`族、`assignInto`；
- `tensor/device.n`：`streamCreate`族、`toDevice`/`toHost`、`backend`、`deviceCount`。

各模块≤500行、无环、无同名遮蔽。

### D-4 原生注册与诊断前缀

原生注册ns与声明所在模块路径同源：根留驻名`tensor`，内核名`tensor.kernel`，索引名`tensor.index`，设备名`tensor.device`。搬出包根的名字其诊断前缀随模块路径改写；家族级`tensor:`前缀（不含成员名的广播失败等）留驻。

### D-5 编译器下沉入口

数组运算符、花式读/写糖与切片赋值一律按**包级**解析：导入闸沿用`ImportGateAllowsPackage("tensor")`，候选由`ModuleFunctionsInPackage("tensor", 名)`跨全部tensor子模块收集，隐式下沉不再绑定某个物理子模块路径（模块再拆分不改变语言契约）。花式写/切片写用`ResolveLoweredInvoke`完成参数解析、候选匹配与共享成功尾，避免合成invoke绕过名字解析后的可见性拒绝。

### D-6 http与net

本线`HttpConn.abort()`取消关闭落入dev的`stdlib/http/conn.n`，池退役路径改调`abort()`。`net`的具名错误码常量随自动合并落位`net.n`，复核`net/tcp.n`/`net/udp.n`的引用面无遗漏。

### D-7 渲染族拆分文件

`VmExecutorFormat.cpp`保留dev的`FormatBoxedRecord`调用并删除已搬走的渲染族；`VmExecutorFormatArray.cpp`补入dev的`RTK_Interface`、`RTK_Func`元素臂。

### D-8 手册与同步基线

手册章节树取dev侧；`19-tensor`按四模块重写示例与限定拼写，`05-expressions/operators`补包级导入规则。合并提交后以`tools/manual_sync_check.py --update`重锚`SYNC_BASELINE`。

### D-9 门禁账与清单

计时账、自测族、tier清单取两侧并集。本线新增e2e行迁入dev族文件；dev新增族文件全部保留。

### D-10 单份发布包自适应有无GPU

Release安装规则把`nlang_tensor_cuda.dll`并入原生模块安装集（构建出该目标时）。运行时默认`auto`：插件与驱动可用则启用CUDA，插件缺失则静默落cpu；显式`NLANG_TENSOR_BACKEND=cuda`保持fail-fast（exit 3）。因此同一份发布包在有/无GPU的机器上均可直接运行，用户无需按机器重新构建或选择版本。已用安装前缀实测三态（auto→cuda、移走插件auto→cpu、显式cuda→exit 3）。

## 四、验证

本次收口实测（2026-12-19，Windows Debug树）：

1. Debug全量构建通过（`cmake --build build-gate-dbg --config Debug`）。
2. Debug全量ctest两轮187/187通过。
3. 全量e2e两轮：首轮2797 passed/2 failed，修复后2798 passed、0 failed、3 env-gated skip（无GPU机器按mirror/census门跳过，CUDA能力不降级）。
4. 文档测试118 passed、16 skipped；`manual_sync_check`漂移清零。
5. 符号索引钉重算为628（dev线443＋张量四模块383−200＋net具名错误码2）；包清单45项。
6. ASan树全量构建通过，单测187/187；ASan e2e子集（T1选择器派生1056行）1056/1056。
7. IDE树全量构建通过，ctest 224/224（`mnist_ddp_run`按`deviceCount()`门跳过）。
8. CUDA实跑留待2×RTX 4090验收盒窗口门复跑。

## 五、第三方审核与收口修复

独立子代理逐面审核合并结果，发现并已修复：

- **High**：`number_literal_domain_throws`清单行仍期待退出码1；v0.13.23 D-9后未捕获异常为101，改为101。
- **Medium**：合并静默丢弃dev的`TestLoadLibrarySourceDerivesPackage`单测（连同`test_scratch.h`/`<filesystem>`/`<fstream>`与main调用），已恢复并通过。
- **Low**：`tensor/kernel.n`与`tensor/device.n`重复注释块；`72-generic-constraints`重复清单行；18枚语料“exit 1 by design”过期注释；隐藏抛错探测器仍按`actual == 1`判定，改为101并补`_throw`/`_reject`/`_empty`/`_miss`后缀与`defer_`/`uncaught_`/`selectany_`前缀、两枚具名例外；`allowlist.json`重复数组项去重（72→65）。
- **Info**：`tensor.n`空壳分节头清理；CHANGELOG“500行预算”改为“500行目标（两枚拆分叶子按封顶豁免）”；`AGENTS.md`/`tests/README.md`的CMake下限同步为3.19；设计D-5改为包级`ModuleFunctionsInPackage`表述。
- 另修`alt_instance`：v0.13.20已解禁闭合实例化catch，清单行由`compile_error`改为`0`。

合并中修复的两处跨线静默缺口：

- `EmitStmtCompound`仍按旧五参调用`EmitFreeFunctionCall`，dev v0.13.20新增的`ownDescIdx`实参把`kNoRefDeref`(0xFF)读成描述符下标，张量复合赋值运行期报“descriptor index 255”；改为显式`kInstDescNone`。
- 张量内核module化后，隐式下沉改用`ModuleFunctionsInPackage`按包解析；花式写/切片写改走`ResolveLoweredInvoke`（参数解析＋候选匹配＋共享成功尾），不再依赖用户拼写子模块限定名。


