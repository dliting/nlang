/*---
    ast_desingleton_v01629_design.md — v0.16.29 概要设计：
    TheAST 进程级单例的去单例化（含运行时反查「当前树」接口）＋
    e2e 运行器过期守卫补原生包 DLL 判定
    状态：草案 v2——2026-12-28 独立评审五项阻塞发现已全部吸收为
    本次修订，逐项处置见 §六（裁决记录房例：e2e_frontdoor 设计）。
    两项均为 roadmap 递延登记，依据用户「先设计后实现」的自主开发
    流程裁定；第二项的登记行落在 v0.16.28 执行线上，本分支
    roadmap 尚未收录，见 §四
-----------------------------------------------------------------------------*/

# v0.16.29 AST 去单例与原生包过期守卫 概要设计

基准：master `f9631a60`（v0.16.29 工作树分叉点，未推送）。本树上的
两条范围行：

1. 「TheAST进程级单例的去单例化」（roadmap :216，2026-12-27
   v0.16.27 项三普查登记）：多构建器生命期交叠时先析构者清空后者
   的合并树，潜在缺陷非泄漏源；去单例须为运行时反查
   （InstanceOf、SnLiteralExpr::EvalByRTTI）设计「当前树」接口。
   本版量级工程的头条。
2. 「运行器过期守卫不含原生包DLL」（2026-12-28 登记，
   v0.16.28 执行发现）：e2e 运行器的陈旧守卫判 ncc/nvm/ndb 三工具
   与 stdlib 包，不判原生包模块工件；VM 运行期 dlopen 加载，
   构建系统没有从原生源到工具可执行文件的边；陈旧 DLL 产生
   "native function not registered" 失败，读起来像语料缺陷；
   补守卫需跨平台定位原生包。本分支（f9631a60）roadmap 的递延表
   经查没有该行（登记落在 v0.16.28 执行线上），范围文本以登记
   内容为准，跨分支归账见 §四。

## 〇、现状普查

以下每一条都在本工作树（f9631a60）上逐一实读核实。

### 〇.1 TheAST 单例的定义与访问点

定义三件：`SyntaxTree::s_Instance` 静态对象（SyntaxTree.h:66 声明，
SyntaxTree.cpp:17 定义）、`TheAST()` 内联取用器（SyntaxTree.h:79-82）、
树本体（SyntaxTree.h:20-76：`CopyDisabled`，根 `std::unique_ptr<
SnNamespace> m_pRoot`（:74，v0.16.27 模式甲），非持有的
`RuntimeNode*→SyntaxNode*` 索引 `m_upNodeMap`（:23、:75），
`FindNode`/`FindNodeT`（:36-40、:43-49），`RegNode` 的每树唯一性
断言（:53），`Clear()`（SyntaxTree.cpp:47-51）与
`BuildFromRuntime`（SyntaxTree.cpp:41-78，`CreateNodesFromRuntime`
要求树为空：SyntaxTree.cpp:56 的断言））。除单例外没有任何第二处
构造 `SyntaxTree` 的代码。

`TheAST()` 的生产侧直连调用站点共 **15 处**，分布在 **8 个文件**
（另有单例定义三件：SyntaxTree.h:79 取用体、:66 静态声明、
SyntaxTree.cpp:17 静态定义）。其中 14 处在常编单元；第 15 处在
**LLVM 门内孤儿头** DataGenerator.hpp:143（`#ifdef NLANG_ENABLE_LLVM`
门 :1，选项默认 OFF——CMakeLists.txt:71，全树无 include 者——grep
唯一命中其自身；函数局部 static 缓存根指针，正是本缺陷类的微缩
形态）。初稿漏计此站（评审 B1 指正），本会话全树重 grep 实证：

| 类别 | 站点 |
| --- | --- |
| 生命期控制（3） | ModuleBuilder.cpp:48（~ModuleBuilder 收尾 Clear）；:140、:141（InitSyntaxTree 的 Clear＋BuildFromRuntime） |
| 运行时反查（2） | SnTypes.cpp:38（SnBuiltinDataType::InstanceOf → FindNode）；SnExpressions.cpp:163（SnLiteralExpr::EvalByRTTI → FindNode） |
| 编译期根/成员查询（8） | ModuleRegistry.cpp:343、:423；ExprResolverBuiltinClasses.cpp:72（FindPreludeClassDecl）；SnExpressions.cpp:51（OwnerType 的 using 臂）；ModuleBuilder.h:93-94、:100-101（TreeRootView/TreeRoot 两个访问器的体，4 行） |
| 树引用传递（1） | ModuleBuilderExternalImports.cpp:372（CompiledModuleNodeBuilder 以 TheAST() 为第一参） |
| 死代码单元（1） | DataGenerator.hpp:143（LLVM 门内孤儿头，无消费者；不删 TheAST() 它无编译错） |

`FindNode` 的生产调用面就是上表的两个运行时反查加树自用一处
（SyntaxTree.cpp:74，ResolveNamesFromRuntime 解析镜像名字）。生产
侧没有第四处。

访问器扇出（不经 TheAST 直连，随本设计零改动）：`TreeRoot()` 在
编译器内部 13 处/4 文件（ModuleBuilder.cpp 8、ModuleBuilderChecks.cpp
2、ModuleBuilderMethodContracts.cpp 1、ModuleBuilderUnits.cpp 2）；
`TreeRootView()` **测试面 54 处/18 文件＋工具面 6 处/3 文件＝
60 处/21 文件**（本会话全树重计；初稿的 54/18 实为纯测试面计数，
工具站点列举漏了 .inc——评审指正）。工具面：ncc VerifyCommand.cpp:323、
:368、:378，ncc **ObjectChecks.inc:4、:44**（.inc 随 VerifyCommand
编入），nide CodeEditorParameters.cpp:115。访问器签名不动，只换体。

测试直连 37 处/6 文件：test_module_import.cpp 25 处（:4920-4926、
:4981-4987、:5015、:5045-5051、:5148-5154、:5241-5247、:5344-5350），
test_generic_descriptor.cpp 3 处（:112、:113、:497），test_lambda_parse.cpp
3 处（:478、:479、:494），test_exception_grammar.cpp 3 处（:287、:288、
:308），test_parser_corpus.cpp 2 处（:82、:83），test_prelude_faces.cpp
1 处（:183）。另有每类镜像取用三处（test_array_token.cpp:119-121，
SnInt32/SnFloat/SnString）——归入 〇.2 的测试侧反查消费面。

### 〇.2 两个运行时反查

**InstanceOf**（SnTypes.cpp:33-39）：入参是编译期 NodeKind，先取
RnBuiltinDataType::InstanceOf（src/runtime/RnTypes.cpp:39）拿到
进程生命期的 RTTI 单例（RnTypes.h:133-239 的一族 `s_Instance`），
再用 `TheAST().FindNode(*pRTTI)` 反查出**本构建的语法镜像节点**。
镜像不是 RTTI：它挂在本构建的树根下、被树持有，`Clear()` 删它
（SnTypes.cpp:15-26 的注释与 NF_DontDelete 剥离理由自证）。
全产调用面共 **30 处/19 文件**，全部在 src\compiler 下（文本命中
33 处＝定义 1（SnTypes.cpp:33）＋注释 2（ImportedNodeBuilder.hpp:113、
:123）＋调用 30——本会话逐行分拣；VM 侧命中是
RnBuiltinDataType::InstanceOf，RTTI 端，本设计不动）。代表位：
SnIdentifierExpr 构造（SnExpressions.cpp:174-182，:179）、
SnTypeDecls.cpp:38、:77、codegen EmitExprMemberArray.cpp:82、:108、
EmitStmtForeach.cpp:95。30 处调用方无一改签名——接口变化全部收敛
在 InstanceOf 体内（方案乙的又一实证；初稿只列 6 位代表，评审指正
补全量口径）。

**EvalByRTTI**（SnExpressions.cpp:161-167）：在 `SnLiteralExpr`
构造函数里被调（:145-149）。字面量在**出生瞬间**就要把自己的类型
镜像找出来并打上 NF_Resolved。出生点远不止文法：builder 合成热区
（ClassFieldInitializerInjection.cpp 8 处、CompiledModuleDefaultSupport.hpp
约 17 处）全部以 `new SnLiteralExpr(*RnX::Instance(), v, loc)` 形态
出生。文法里同样（`nlang.y` 的字面量动作）。这正是 InitSyntaxTree
注释自陈的次序约束：内建类型镜像必须在解析器启动前就位
（ModuleBuilder.cpp:134-137）。

两张表之间唯一的桥就是树的 `RuntimeNode*→SyntaxNode*` 索引：RTTI
侧按进程生命期恒定（地址可作键），语法侧按构建生灭。运行时反查的
本质是**从进程生命期的 RTTI 对象回到本构建的镜像**。

**每类镜像守卫**（SnBuiltinDataTypeT，SnTypes.h:45-65）：每类一个
`static FIELD_T *s_pInstance`，构造断言单实例（:57-58），析构清零
（:45-48），并充当 `FIELD_T::Instance()` 取用器（:50-53）。调用方：
SnTypes.cpp:58、SnMisc.cpp:174、SnExpressions.cpp:180、
ExprResolverStdLib.cpp:46，测试 test_array_token.cpp:119-121（三处）。
它的直接推论：**进程内同时至多一棵持镜像的树**。这守卫是单例时代的
影子——树清掉、守卫随析构清零，下一棵树才能再建镜像。

**测试侧反查消费面**（评审 B3 新增普查——不经 TheAST 直连、经
环境槽解析的反查站点，含无活构建器者）：

- **无活构建器**：test_ref_binding.cpp:808、:810（槽起点树恒空，
  今天空跑——1.3 补丁位）；test_generic_descriptor.cpp 9 站点
  （:183×2、:210、:219、:239×2、:318-319、:384——文件无构建器，
  initTestCase 手工预激，成员形）。
- **活构建器但读环境槽（次序依赖，本设计消除）**：
  test_primitivetypes.cpp:293、:360（静态宿主在场）；
  test_array_token.cpp:119-121（FIELD_T::Instance()，函数静态宿主
  在场——返回值随最后一场构建漂移，见 〇.3）。
- **活构建器作用域内（随守卫自然正确，无需改动）**：
  test_prelude_faces.cpp:185（withBuild 的活构建器引用在手）。
- 测试对 RTTI 侧 RnX::Instance() 的调用不是消费面（进程生命期，
  无槽参与）。

### 〇.3 构建器生命期与交叠缺陷场景

ModuleBuilder 构造（ModuleBuilder.cpp:35-40）不碰树。每次构建起点
`InitSyntaxTree`（:138-142，PrepareUnits 于 :72 调用）先
`TheAST().Clear()` 再 `BuildFromRuntime(*m_upEnv)`：全局树在**每一
次构建开始时被重置**（:134-137 注释：上一构建在同一单例上留下的
状态必须先丢）。构建中途 `MergeTransUnits`（:304-329）把各 TU 根
并进 `TreeRoot()`（:306 取的全局根），成员打上 owner 标签（:315），
输方根壳随 ClearRoot 一并销毁（:326，v0.16.27 缺陷 A 把 release
改成 reset 的修复形态）。
`~ModuleBuilder`（:42-49）在 :48 再 `TheAST().Clear()`，注释自陈为
静态析构次序。注册表条目与 owner 标签全部指入这棵树
（ModuleBuilder.cpp:146-148 注释"owner tags point into its
destroyed AST"）。

缺陷场景两条，同根于「一棵全局树承载 N 个构建器的所有权」：

1. **交叠起建**：构建器 A 在建（树里已有 A 的合并产物）或建成未
   析构，构建器 B 起建，B 的 InitSyntaxTree 先 Clear——A 的合并树
   整棵消失。A 的后续解析、合成、查根全部落在 B 刚起步的镜像树或
   空树上。
2. **先析构清空**：A 先析构，:48 的 Clear 清掉 B（在建）的合并树。
   roadmap :216 的原文「先析构者清空后者的合并树」即此。

**生产**消费者是顺序形态（ncc 每进程一场构建；nide 逐次
AnalyzeSource），但**测试面今天就跑着交叠生命期，其中一处已经读
错树**（评审 B2 指正，逐处实读核实）：

1. **test_descriptor_spelling.cpp:267-268**：builderA/builderB 并存，
   findPipe 经 `builder.TreeRootView()`（＝TheAST().Root()，
   ModuleBuilder.h:91-95）走全局树——B 起建时 InitSyntaxTree 已清掉
   重建（ModuleBuilder.cpp:138-142），:304 的 pPipeA 实为 **B 的
   节点**，配 :308 **A 的注册表**：缺陷场景一现行在树、绿灯通过
   （LinkKeyOf 的抹除模型恰使键不依树身份，:277-279 注释自陈）。
2. **test_array_token.cpp**：primitiveHost（:106-116，函数静态宿主）
   与 decl/call 两场构建（:342-351）并存；IntField() 等三个取用器
   （:119-121）返回最后构建的镜像，仅因 main 的使用序（:384-385）
   先于替换构建（:389）才有效——次序依赖是它通过的前提。
   :101-105 注释声称「镜像随宿主构建器死」，实情是镜像死于
   **下一场构建的 Clear**。
3. **test_primitivetypes.cpp**：静态 s_builder（:260，:281-282 建，
   永不析构）横跨 compileWarnings 的作用域构建器（:382、:405-408）；
   :251-255 注释同形误述；:460-461 的次序依赖与上一条同形。

这三处即项一的**验收见证**（§三 验收项 4），两处注释的所有权误述
在本设计落地后转为真（每构建器持自己的树）。生产面交叠仍是登记
在案的潜在缺陷而非现行触发器。v0.16.27 清账的 G 行已为它付过一次
学费：两个测试 main 被迫按「镜像树先死、环境后死」的次序手工收尾
（test_lambda_parse.cpp:466-474、:492-494 注释自证；
test_module_import.cpp:4910-4916 更直白：桩构建本想用局部树，
「compile() 的 ModuleBuilder 析构会清全局树」加上标量预绑定走
TheAST()，局部树会得到未绑定的标量字段——两重单例耦合都被这条
注释钉在案上）。

去单例后两棵树并存、各自持镜像是合法形态，每类镜像守卫（〇.2 末）
会先在 Debug 断言。它是单例的影子，须随本设计一并迁移（§一）。

### 〇.4 原生包 DLL 与过期守卫的缺口

**构建面**。NLANG_NATIVE_MODULES 七模块（src/native/CMakeLists.txt:12：
math io fs tensor net system gzip），各为 SHARED 库，只依赖 C ABI 头
不链 nlang_vm（文件头 :1-10）。net 编入模块目录之外的
src/runtime/StackDump.cpp（:122-131），平台单元按 WIN32 分臂
（:132-141）；gzip 编入 vendored zlib（:146-158）。输出目录：
MSVC `${CMAKE_BINARY_DIR}/native/$<CONFIG>`，单配置生成器
`${CMAKE_BINARY_DIR}/native`（:182-189）。

**加载面**。VM 按命名空间按需加载（VmExecutorNativeLoader.cpp:59
EnsureNativeAvailable）。文件名三平台（NativeLibraryLoader.cpp:51-59：
`nlang_<ns>.dll` / `libnlang_<ns>.so` / `.dylib`）。搜索序：显式
AddSearchDir（默认装可执行目录，**VmExecutorNativeLoader.cpp:46-53**；
nvm 另加库目录与包原生缓存目录——nvm/main.cpp:282-289）→ 回走兜底
（**NativeLibraryLoader.cpp:132-153**：自 exe 目录最多 8 层，每层探
`<dir>/native/<exe目录叶名>` 与 `<dir>/native`）→ LocateModuleFile
按序取第一命中（:169-185）。
加载前 ABI 探针硬校验（:87-106），不匹配即拒绝并报重建修法。

**失败形状**。ABI 漂移有探针拦（响亮、自描述）。同 ABI 的源编辑
没有探针响应：陈旧 DLL 只注册旧函数，语料调用新函数时以 VM 侧
"NLang VM: native function not registered: <名>"（VmExecutorNativeHost.cpp:196
的 throw）失败，读起来像语料缺陷——正是守卫要消灭的误诊门。

**现有守卫**（tests/e2e/run_e2e_tests.py，_fail_on_stale_tools
:367-457，咽喉调用 :1089）判三类：

| 检查 | 内容 | 位置 |
| --- | --- | --- |
| 工具三元组 | ncc/nvm/ndb 对全量 src/+include/ 人写源的 mtime | :294-297、:393-405 |
| .npkg 影子 | tests/e2e 下任何 .npkg 遮蔽系统包即拒 | :410-413 |
| stdlib 包 | <build>/stdlib/*.nproj 对应 .npkg 对 ncc 与最新 stdlib 源双界 | :414-457 |

原生包模块工件**零判定**。docstring :386-391 自陈把原生模块「排除」，
但本会话实读代码确认：排除的语义只是「不作为被判定工件」（守卫不
判 .so/.dll），其**输入集反而包含 src/native**——TOOL_SOURCE_DIRS=
('src','include')（:296）没有减法，:341-346 的 git 声明面只剔
src/compiler/generated（40cb8f6b 的修复面，
test_runner_stale_tool_inputs.py 只钉生成物剔除）。后果链即
2026-12-28 登记的发现：编辑 net_icmp.cpp → 工具检查先报不可执行
告警（工具没有该输入，ninja 判 up to date，印出的 delete-first
补救可以清警）→ 清警后 DLL 依旧陈旧、无人判它 → 套队照跑 →
陈旧 DLL 缺陷以误诊形状漏网。

**跨平台缺口**。包检查的 build_root 由 ncc 路径取 5 层 dirname
（:427-428）。这个推导只对 MSVC 布局
（<build>/src/tools/ncc/<cfg>/ncc.exe）成立；WSL ninja 布局是
<build>/src/tools/ncc/ncc，5 层 dirname 落到 <build> 的父目录，
glob 不到 stdlib/*.nproj → **包检查在 WSL 面静默跳过**（守卫自陈
的 skip 语义是给安装树的 :423-425，但 WSL 构建树落进同一跳过）。
登记行「补守卫需跨平台定位原生包」指的就是这一族。

**批预检已有可复用件**。tools/gate_freshness.py（批次级新鲜度
预检，e2e 运行器从不调用）已实现 per-module DLL 界：模块名剥离
module_of_native_dll（:208-213）、模块目录源＋#include 闭包
native_module_inputs（:216-225、include_closure :169-197）、
src/native 直下共享源 native_shared_inputs（:228-234——批规则把它
**并入已知模块界**：调用处 :373-374 的 files＋shared_native）。Windows 精化件
gate_freshness_project.project_compiled_sources（:36-72）：读生成
vcxproj 的 ClCompile 闭包，兄弟平台单元出界、模块外编入单元
（StackDump.cpp、zlib）入界；不可读时回退模块目录 glob。VERSION
不界 DLL（gate_freshness.py:309-321 的既有裁定原文：原生单元不含
版本头，其版本通道是 NativeHost.h 的 ABI 握手，头已在闭包内）。
缺口两点：module_of_native_dll 不认 `libnlang_` 前缀（批预检只 glob
*.dll，POSIX 形从未到过它面前）；批预检是分层门批次自己的门，e2e
运行器一根线都不碰它。

## 一、去单例的接口设计（「当前树」）

### 1.1 缺陷类与目标

缺陷类一句话：**进程级共享可变状态 × 生命期错配**。全局单例把 N
个构建器的树并成一条所有权线，先起者毁后建者、先析构者毁在建者。
目标是把所有权还给构建器，全局只留一条**非持有**的「当前树」槽，
两个运行时反查经它解析，交叠构建器在结构上不可能互毁（树归构建
器所有，谁也毁不了谁的树；槽自身的簿记前提见 1.3、残余见 §五）。

### 1.2 方案对比与裁定

| 方案 | 形状 | 裁定 |
| --- | --- | --- |
| 甲：全显式穿参 | `SyntaxTree&` 进节点构造签名（SnLiteralExpr 加参等） | 否。字面量在出生瞬间自我解析（SnExpressions.cpp:145-149），出生点普查＝文法字面量动作＋builder 合成热区约 25 处＋测试若干，每处改名加参；文法面 %union 按值复制语义值（v0.16.27 设计撞过的同一堵墙），GLR 分裂栈上引用不可安全穿越。改动面最宽，正确性收益与乙相同 |
| 甲'：延迟绑定 | 字面量构造时不解析，ResolveDataValues 期补绑 | 否。改变节点不变量（NF_Resolved 时序），全部字面量消费者面重审。为避一条环境指针引入一次语义重设计，风险倒置 |
| 乙：环境指针「当前树」 | 树由构建器持有；进程级非持有指针 `s_pCurrent`＋RAII 守卫；反查读 `Current()` | **裁定采纳**。理由：(a) 出生点普查证明解析天然发生在「节点尚无任何归属」的一瞬，环境指针是这一瞬唯一可及的上下文；(b) 保住甲的全部所有权收益，只留一条非持有全局槽，误用半径由断言钉死（Current() 空槽即 NLANG_ASSERT 净消息）；(c) 单线程编译器今天没有并发消费者，全指针与线程局部指针行为等价 |
| 丙：thread_local | 同乙改存储说明符 | 不取。无并发消费者时引入线程语义耦合（测试预激与线程绑定）；并行编译真立项时是一字升级（§五 残余 1） |

### 1.3 接口与迁移定形

接口四件：

1. `SyntaxTree::Current()`（static，返回 `SyntaxTree&`）：空槽
   Debug NLANG_ASSERT，报文写明镜像反查需要活构建或预激作用域；
   **Release 空槽返回进程级空树兜底**（只读空对象：FindNode
   空→空指针、Root()==nullptr，与今天被清空单例的「未命中→空
   指针」逐点相同——空槽点的行为零变化；评审 B3 指定——
   NLANG_ASSERT 在 Release 编译为空，StackDump.h:23-46，不兜底
   即空引用解引用）。空树兜底是内部空对象，非兼容别名。
2. `CurrentTreeGuard`（RAII，房例命名同 SynthTreeGuard 一族）：
   构造装槽存旧值；析构 Debug 断言「槽仍持有本守卫的树」再还原
   ——两条前提（见下）被破坏时的探测器。
3. `ModuleBuilder` 持树：`std::unique_ptr<SyntaxTree> m_upTree`
   （默认成员初始化子 `std::make_unique<SyntaxTree>()`）。成员序
   写死（现有成员 m_upEnv 自 ModuleBuilder.h:344 起、
   m_upDetachedImportHolders 于 :391 收尾）：m_upTree 接在
   m_upDetachedImportHolders 之后，**守卫为最后一个成员、以
   `*m_upTree` 初始化**——成员初始化按声明序，守卫构造时树已在。
   构造即装（槽值＝本构建器树），析构逆序先还原槽再毁树——
   **析构栈序前提下**槽里不再有指向已亡树的指针；树先于 env
   析构，v0.16.27 G 行「镜像树先死、环境后死」的次序契约原样保持。
4. **四入口自装作用域守卫**（评审 B4）：BuildArtifacts
   （ModuleBuilder.h:54）/AnalyzeSource（:57）/AnalyzeFiles（:58）/
   BuildUnitImages（:78）四者皆经 PrepareUnits→InitSyntaxTree
   （ModuleBuilder.cpp:68-72；ModuleBuilderUnits.cpp:128-131、
   :175-177——BuildArtifacts 经 BuildUnitImages）——入口起手对
   m_upTree 再装一层 scoped CurrentTreeGuard：**工作的构建器即
   当前树**。年长构建器在年轻构建器在场时被调用，其解析落回自己
   的树，不跨树串味；构造期常驻守卫继续覆盖入口之外的活构建器
   读面（测试在构建间隙读镜像的形态）。

**槽保证的两条前提**（评审 B4 指正；在树用例今天无一破坏——
生产五个构造点皆函数作用域：embed/SourceCompiler.cpp:125、
tools/nlang/ScriptRunner.h:328、nide/CodeEditorParameters.cpp:103、
ncc/VerifyCommand.cpp:362、ncc/main.cpp:380，故为前提声明＋
探测器，非现行缺陷）：

(1) **析构栈序**：守卫按装槽逆序析构。乱序形状（年长者先亡）下
    年长者的还原越过年轻者的当前值；年轻者再亡时把槽还原成已亡
    树的指针。Debug 的守卫析构断言在还原前拦截。
(2) **工作归属**：镜像解析发生在工作构建器自己的守卫作用域内。
    入口外对环境槽出生节点（另一构建器持槽时）会把别树的镜像
    指针写进本树——RegNode 的每树断言只断本树键唯一，**看不见
    跨树解析**。四入口作用域守卫让全部生产形态结构性满足。
    两条前提各留残余一行（§五 残余 2、3）。

`TheAST()` 与 `SyntaxTree::s_Instance` 删除，不留别名兼容（用户
裁定：不需要兼容，合理性优先）。~SyntaxTree 里「可能已被
ModuleBuilder 清过」的注释（SyntaxTree.cpp:24-32）随 RAII 化改写。

迁移表（生产 15 站点全列——14 常编站点迁移或随载体删除，1 孤儿头
整体删除）：

| 站点 | 新形态 |
| --- | --- |
| ModuleBuilder.cpp:48（~ModuleBuilder Clear） | 删除。树随构建器 RAII 亡，静态析构次序问题随 s_Instance 一起消失 |
| ModuleBuilder.cpp:140-141（InitSyntaxTree） | `m_upTree->Clear(); m_upTree->BuildFromRuntime(*m_upEnv)`。同构建器复跑先清的语义原样保留 |
| SnTypes.cpp:38（InstanceOf） | `SyntaxTree::Current().FindNodeT<SnBuiltinDataType>(*pRTTI)` |
| SnExpressions.cpp:163（EvalByRTTI） | `SyntaxTree::Current().FindNode(rtti)` |
| SnExpressions.cpp:51（OwnerType using 臂） | **随载体删除**：SnExpression::OwnerType()（SnExpressions.cpp:43-56 定义，声明 SnExpressions.h:135）全树无调用方——grep 实证，其余文本命中是同缀异名符号（core 侧 NcuLinkerSlots 的 FindOwnerType、vm 侧 VmExecutor 的 ResolveViewOwnerType、builder 侧成员名 pOwnerType），皆非本取用器的调用；死取用器不迁移（评审指正） |
| ModuleBuilder.h:93-94、:100-101（两访问器体） | `m_upTree->Root()`。签名不动，扇出面（编译器 13 站点＋测试 54＋工具 6 站点）零改动 |
| ModuleBuilderExternalImports.cpp:372 | `CompiledModuleNodeBuilder builder(*m_upTree, ...)` |
| ModuleRegistry.cpp:343、:423 | 注册表持树柄：ModuleBuilder 构造体里 `Registry().AttachTree(*m_upTree)`（注册表本就活在 BuildEnvironment 里、条目本就指入本构建器的树，:146-148 的次序契约不破）；两处读自有柄。柄的三形状（评审指正）：**空容忍**——:343-345、:423-425 今天就是空根短路，柄空返回空，语义逐点相同；**Reset() 不清柄**（:161-173 换表——柄指树对象本身，条目键才指入树内节点）；**独立注册表**（无人 AttachTree）恒空柄——test_generic_decl.cpp:1217-1246 的独立注册表用例不破 |
| ExprResolverBuiltinClasses.cpp:72 | `reg.TreeRoot()`（该函数已收 ModuleRegistry&，经注册表读根，不再直连全局） |
| DataGenerator.hpp:143（孤儿头） | **整文件删除**（B1 裁定）：选项默认 OFF、无 include 者、§四 本就不做 LLVM 后端——留着改写也永无编译单元可查证 |

**每类镜像守卫随行迁移**：SnBuiltinDataTypeT 的 `s_pInstance` 静态
与 `FIELD_T::Instance()` 取用器删除。构造唯一性由树内索引的既有
断言承担（SyntaxTree.h:53：RegNode 的 find==end 断言，每树每 RTTI
一镜）。`FIELD_T::Instance()` 的四个生产调用方（SnTypes.cpp:58、
SnMisc.cpp:174、SnExpressions.cpp:180、ExprResolverStdLib.cpp:46）
改走 `SyntaxTree::Current().FindNodeT<FIELD_T>(*RTTI_T::Instance())`；
RTTI 侧 `Instance()` 不动（它是镜像的源端，不是被去单例的对象）。

**测试迁移两形态**（评审 B3 指正，按预激与使用的所在域分形）：

**栈形**（预激与使用同一函数）：test_module_import、test_lambda_parse、
test_exception_grammar、test_parser_corpus——

```
nlang::SyntaxTree tree;
nlang::CurrentTreeGuard guard(tree);
tree.BuildFromRuntime(env);
```

新树为空，天然满足 BuildFromRuntime 的空树断言（SyntaxTree.cpp:56），
原 Clear() 的唯一作用（给共享单例腾位）随之消失。37 站点里
test_module_import 的六组「Clear＋BuildFromRuntime＋桩构建」直接改
局部树：其 :4910-4916 注释自陈的障碍（标量预绑定走 TheAST()）正是
本设计消除的障碍——**局部树从不可能变为首选**。

**成员形**（树为测试对象**值成员**、守卫成员随后，皆位于 m_upEnv
之后——声明见 test_generic_descriptor.cpp:687）：test_generic_descriptor
——initTestCase 预激入成员 m_upEnv（:107-114），槽函数后用
（InstanceOf 于 :183、:210、:219、:239、:318-319、:384；直连
TheAST() 于 :112-113、:497）。栈树活不到第一个槽，栈形不可用；
成员值树先于守卫构造、守卫先于 m_upEnv 析构，同一守卫形态照搬。

**补丁位**：test_ref_binding 的 refNoOpClassification（:807-811）加
作用域树＋守卫（槽内栈形）。该文件三个构建器皆函数局部（:113、
:150、:183）、initTestCase 只跑 StaticInits（:216-218）、单源可执行
（tests/CMakeLists.txt:2343-2345）——槽起点树恒空：今天两条
InstanceOf 断言**空跑**（空树 FindNode 返回 0——SyntaxTree.h:36-40；
IsRefNoOpType(空指针)==false 恒真——builder/ExprResolverValues.cpp:30-37；
buildVisitRoot 到 :813 才起建）。加树＋守卫后返回真镜像，两条断言
从空跑变真。test_prelude_faces 的直连站点（:183）在 withBuild 的
活构建器作用域内，改 `builder.TreeRootView()`。每类 Instance() 的
测试面（test_array_token.cpp:119-121）改同款反查——宿主构建器
常驻守卫持槽，构建间隙的读面自然正确（〇.3 的次序依赖随之消失）。

**留隐面（诚实声明）**：环境槽仍是进程级状态。单线程语义下正确；
并行多线程编译共享一槽是残余而非缺陷（§五 残余 1）。构建器析构后
宿主仍想反查的需求与今天同形地不存在（树已亡，结果引用本就随构建
器亡）；真需求出现时经构建器句柄，不经槽。

## 二、原生包 DLL 过期守卫

### 2.1 设计原则

三条：与工具/包检查**同喉**（扩展 _fail_on_stale_tools 本体，
:1089 调用不变，失败同形：ERROR: 前缀＋修法＋exit 2）；per-module
界**单一事实源**（不在 runner 里复述，经 importlib
`spec_from_file_location` 载入 tools/gate_freshness.py 的现有件，
e2e_frontdoor 设计定形的房例载入法）；**判运行器会加载的那份**
（**逐模块**镜像 VM 加载器自己的搜索序——显式目录（exe 目录，
VmExecutorNativeLoader.cpp:46-53）→回走（NativeLibraryLoader.cpp:132-153）
→按序第一命中（:169-185），不再造 dirname^5 推导——后者在 WSL
ninja 布局越界，〇.4 已实测；nvm 运行期另加的库目录与包原生缓存
目录（nvm/main.cpp:282-289）不在运行器可见面内，见 2.2）。

### 2.2 定位与判定

- **定位（逐模块镜像加载器序；评审指正「首个含工件目录」的
  漏判）**：沿加载器序枚举全部候选目录——自 nvm 可执行文件目录起
  最多 8 层，每层依加载器序探 `<dir>/native/<exe目录叶名>` 与
  `<dir>/native`——收集其中全部 `nlang_*.dll`（win）／
  `libnlang_*.so`（POSIX）工件，**按模块名分组，各取搜索序上的
  第一命中为该模块的判定文件**。MSVC 布局命中
  `<build>/native/Debug`，WSL ninja 布局命中 `<build>/native`，两面
  同形。全程无命中 → 静默跳过（安装树形态，与包检查的 skip 语义
  一致）。模块名来自发现的工件（文件名剥离），**不持模块清单**。
  nvm 运行期另加的搜索目录（库目录与包原生缓存目录，
  nvm/main.cpp:282-289）不镜像：**包内捆绑的原生副本在本守卫判定
  集之外**（评审指正要求显式声明）——运行器不可知其路径，包缓存
  的属主是包系统。
- **判定集**：上述逐模块判定文件的全体（不持模块清单——CMake 的
  NLANG_NATIVE_MODULES 不复刻（知识重复 A 类），判「搜索序供给
  什么」）。一个真陈旧而恰好没人用的模块判红，补救本身合法，同
  工具检查「误报成本一次构建」的哲学。
- **每工件界**（照 gate_freshness 既有件）：文件名剥
  `nlang_`/`libnlang_` 前缀得模块名（POSIX 臂是本设计给
  module_of_native_dll 补的，批预检只见 .dll）；界＝
  `src/native/<module>/**` 源＋其 #include 闭包
  （native_module_inputs）**＋src/native 直下共享源
  （native_shared_inputs）——批规则把共享源并入已知模块界**
  （gate_freshness.py:373-374：files＋shared_native；评审指正初稿
  「只入类界」的误述）；Windows 树有可读 vcxproj 时精化为
  project_compiled_sources 的 ClCompile 闭包（兄弟平台单元出界、
  StackDump/zlib 入界）；剥不出模块名的工件落保守类界——全量
  src/native 源＋各自 include 闭包（gate_freshness 的 native_inputs
  形），共享源同属该界。不界 VERSION
  （gate_freshness.py:309-321 既有裁定原文；NativeHost.h 在闭包内，
  ABI 通道已覆盖）。
- **失败形状**（修法按界分形，评审 B5 指正）：
  `ERROR: <工件路径> is older than <最新输入> - rebuild the
  nlang_<module> target before running the suite (stale
  native-module results are meaningless)`，exit 2；判定侧落在回退界
  时修法追加强制清链：`... if the build system considers it up to
  date, force a clean of the target first (ninja -t clean
  nlang_<module>)`。与工具检查的对照：**vcxproj 精化界**上 DLL 的
  补救总是可执行的——界内源就是该配置的编译输入，构建系统必然
  重链；**回退界**不然——它含本平台不编的兄弟臂源（WSL 面含
  WIN32 臂的 net_platform_windows.cpp、net_platform_icmp_windows.cpp
  ——src/native/CMakeLists.txt:132-136 的 WIN32 臂；WSL 编 :137-141
  的 else 臂），Windows 专属编辑在增量 WSL 树上让普通重建修法
  无事可做，强制清链才可清。初稿「补救总是可执行」的整句主张
  收窄到精化界（残余 5）。
- **缺件不另设检查**：缺失 DLL 在加载期有自带净错（"cannot find
  native module ... searched:"，NativeLibraryLoader.cpp:193-198），
  自描述不误诊；守卫只补「陈旧」这条静默通道。这一不对称是有意
  裁定，不是遗漏。

### 2.3 同笔收口的 WSL 包检查缺口

〇.4 实测的包检查 WSL 静默跳过随定位机制一并收口：包检查的
build_root 改用同一回走定位——**build_root＝逐模块定位命中的
`native` 判定目录的父目录**（MSVC 面＝`<build>`；`stdlib/*.nproj`
在其下，评审指正要求写明父子关系）。WSL 面的包检查由静默跳过变为
在场；首跑若报真陈旧，即系统在工作的证据，依报文重建即可（包的
界——ncc 与 stdlib 源——都是包的构建输入，补救必可执行）。单独
留跳过等于把已知的 WSL 盲面原样留给下一次误诊，违背系统性修复
优先于打补丁的裁定。

### 2.4 自测钉

test_runner_stale_tool_inputs.py 补原生半用例（同文件；工具半与
包半既有用例不动）：

1. 模块源新于 DLL → 拒，exit 2，报文含工件名、源名与 rebuild
   修法；
2. 兄弟平台源（net_platform_posix.cpp）新于 Windows DLL：有 vcxproj
   时不拒（精化件出界证据），无 vcxproj 回退时拒且修法含强制清链
   形态（回退的已知保守性与其补救形状一并钉死）；
3. 闭包内头文件（include/ 下）新于 DLL → 拒；
4. 定位：伪造 `<root>/native/<叶>` 两层与 `<root>/native` 单层两种
   布局，断言判定目录与加载器序一致；
5. POSIX 文件名臂：`libnlang_net.so` 剥名得 net；
6. 无 native 目录 → 跳过不拒（安装树形态）。

POSIX 臂的测试责任随消费方走：gate_freshness_native_test.py 钉批
预检面（只见 .dll），POSIX 臂由本组用例钉。六份直连运行器的 pytest
语料（package_guard、timing_gate、failure_detail、env_gate、
stale_tool_inputs、scratch_isolation，frontdoor 设计评审核准清单）
与 e2e_shard_selftest 定点重跑。

## 三、验收

影响半径分开裁定，两项分开收口。

**项一（去单例）半径＝编译器全树＋全部进程内编译测试＋工具**
（ncc/nide/embed 都吃同一棵树的生命期）。构建系统级半径，全量面
验收正当（/we4002 先例的界定理由同款，定点重测政策不适用于此）：

1. Windows build-master：全量 ctest 227 绿（v0.16.28 交付基线，
   e2e_determinism 设计 §六.1）；e2e 全语料不劣于基线（串行两遍
   2885/0/1 口径；分片转正后以转正跑法判等通过为准）。
2. WSL build-dbg：wsl_linux_check.sh 整跑绿（版本验收面）。
3. WSL build-asan：全量零失败、跳过仅 z3 类。树生命期改动正是
   LSan 的观测面：~ModuleBuilder 的 Clear 删除后「谁释放树」由
   RAII 回答，asan 复测即答案；v0.16.27 全绿基线不得回退，不得
   出新泄漏族。
4. **交叠缺陷的活体见证**（评审 B2 指正——初稿项一没有一条能在
   master 上跑红的测试）：test_descriptor_spelling 补断言
   `pPipeA != pPipeB`——master 现状两者同址（都读到 B 的树，〇.3
   第 1 条），必红；本设计落地后分属两树转绿。〇.3 的三处交叠
   测试（test_descriptor_spelling、test_array_token、
   test_primitivetypes）为验收见证：次序依赖随设计消失，两处
   注释的所有权误述转为真。
5. 行为零变化：所有权与生命期重构，任何诊断文本、字节码或语义
   差异都是缺陷（TheAST() 符号消失是接口删除，不属行为变化；三处
   交叠测试中节点与镜像**指针身份**的变化——如 pPipeA 从 B 的节点
   变 A 的节点——正是修复生效的证据，不属行为变化，评审 B2 指正
   要求写明）。bison 冲突针 %expect 44 / %expect-rr 64 不动，文法面
   零触碰（案乙不动 %union）。
6. source_size_guard 零新增违规。

**项二（守卫）半径＝tests/e2e/run_e2e_tests.py＋
tools/gate_freshness*.py（POSIX 臂）＋自测语料**，定点重测：

1. 上述六语料＋e2e_shard_selftest＋gate_freshness_native_test.py
   定点重跑全绿。
2. 「真陈旧」端到端演练，两面**各记明所编辑源**（评审 B5 指正）：
   Windows 面编辑精化界内真输入（如 net_tcp.cpp），守卫拒并报
   rebuild 修法，重建即清；WSL 面编辑 POSIX 真输入
   （net_platform_posix.cpp），同形；另记 Windows 专属源形态
   （net_platform_windows.cpp 在 WSL 增量树触发回退界红，修法须含
   强制清链、清后可绿）。证据记实施账本。两面实跑是定位跨平台的
   正面证据；没有它，2.2 的定位表只是纸面推理。
3. WSL 面包检查由跳过变在场：首跑结果如实记录（报陈旧即依修法
   重建，不放宽检查）。

## 四、「不做」清单与边界

1. 不做 LLVM 后端（远期特性行不动）；孤儿头 DataGenerator.hpp 的
   删除不属后端工作——它不在任何编译单元，是死代码清理。不动
   %union 与文法面。
2. 不做 Rn 侧运行时单例的去单例：RnBuiltinDataType 一族进程级
   单例是镜像的源端、键的稳定锚，进程生命期是设计属性不是缺陷。
   去单例只到编译侧镜像层。
3. 不做 thread_local 当前树与并行编译使能（§五 残余 1 的让路）。
4. 不做 nide 增量构建并发重构：nide 顺序构建继续成立，它只是不再
   被交叠误毁。
5. 不做 nlang_embed_deploy 面守卫：e2e 语料不经它加载（embed 测试
   走 ctest 门，拷贝目标有完整 DEPENDS 边，陈旧通道与源 DLL 同源
   同灭）。登记行按构建目标列举 nlang_net 与 nlang_embed_deploy，
   运行器的消费面是前者；§2.2 判的就是加载器会拿到的文件。
6. 不做 IDE 二进制守卫（IDE 树自有门，既有注释裁定不动）。
7. 设计阶段不编辑 roadmap.md、CHANGELOG、VERSION 与 specification
   锚点（纪律）。特别注明：2026-12-28 原生包守卫登记行不在本分支
   roadmap（f9631a60 经查无该行，登记落在 v0.16.28 执行线上），
   跨分支 roadmap 归账随下一次合并做，本设计不预写、不代笔。
   两项均不动 NCU/ABI 形状（项一纯编译内部，项二纯测试工具），
   规格锚点随版本正常收尾即可。
8. 不推送；全部提交落 v0.16.29 分支。

## 五、风险与残余

1. **环境槽仍进程级**（残余，显式接受）：并行多线程编译共享一槽。
   缓解：当前无并发消费者；并行编译立项时改 thread_local 一字并补
   每线程预激语义测试。
2. **析构栈序前提**（评审 B4；前提 (1) 的残余面）：守卫按装槽逆序
   析构才成立。乱序形状（年长者先亡）下 Debug 守卫析构断言在还原
   前拦截；Release 侧年长者的还原越过年轻者的当前值、年轻者再亡
   时把槽还原成已亡树指针——后续反查 UB。在树用例为零（生产五个
   构造点皆函数作用域顺序形态；测试三处交叠也皆栈序——函数局部
   与函数静态宿主皆后装先亡、后者在场不析构）。缓解：Debug 断言
   即探测器；残余不可接受时的既定升级路径＝活守卫侵入式链表
   （约 15 行，守卫自链、任意析构序安全，槽随链首走）。
3. **镜像解析工作归属前提**（评审 B4；前提 (2) 的残余面）：四入口
   自装作用域守卫后，生产与工具的全部工作形态结构性满足；残余＝
   入口外对环境槽的手工合成（另一构建器持槽时出生节点或反查镜像，
   把别树指针写进本树）——RegNode 的每树断言只断本树键唯一，
   看不到跨树解析，此残余无编译期或运行期探测器。在树用例为零；
   测试迁移形态（栈形——含 test_ref_binding 槽内补丁位、成员形）
   覆盖全部需改用例，活构建器作用域的读面无需改动。
4. **include 闭包回退界的盲区**（WSL 面）：模块目录外编入单元
   （net 的 StackDump.cpp、gzip 的 vendored zlib）不在闭包内，其
   编辑不报。与批预检回退件同盲区（gate_freshness 文档自陈）；
   Windows 面走 vcxproj 精化无此盲。显式接受：两文件改动频率低
   （zlib 是 vendored 不动；StackDump 是自包含 TU），且 Windows
   面无盲。
5. **mtime 判定的过近似与 WSL 回退界的不可清红**（评审 B5 重写）：
   与既有守卫同哲学（误报成本一次构建）；合并 checkout 重戳时间戳
   会让守卫拒一次。**要显式接受的方向与初稿所写相反**：WSL 回退界
   含 WIN32 臂的 Windows 专属源（net_platform_windows.cpp、
   net_platform_icmp_windows.cpp——WSL 构建永不编它们），Windows
   专属编辑在增量 WSL 树上让普通 rebuild 修法不可执行（ninja 判
   up to date 无事可做），须走 2.2 的强制清链修法，代价一次无谓
   重链；精化界无此形态。初稿只看了 _posix.cpp 在 Windows 界的
   方向——那个方向 WSL 真编、可清，不产生此残余。
6. **镜像守卫删除的行为面**：s_pInstance 在 Release 下本是静默
   覆盖，删除后该形态消失，属行为净化；验收 3 的 asan 面是守门。
7. **迁移完备性**：TheAST() 删除后漏改站点＝编译错（响亮）——
   **仅覆盖被编译单元**（评审 B1 指正）：LLVM 门内孤儿头不在任何
   编译单元，删 TheAST() 对它不产生编译错，静默遗漏通道正是它——
   故 1.3 迁移表对它直接裁定整文件删除。37 个测试站点分布在 6 个
   文件，机械改写。
8. **运行器 import gate_freshness 的载入面**：gate_freshness.py
   模块级有 sys.path.insert（:77），副作用温和（tools 目录入 path），
   与 e2e_shard 载入运行器同性质；若未来恶化，抽小件（frontdoor
   设计 §六 同型残余的处置先例）。
9. **「当前树」接口的未来消费者**：构建器析构后仍想反查的宿主
   （embed）与今天同形地拿不到（树已亡）；真需求经构建器句柄，
   不经槽。
10. **测试预激的线程耦合**（若未来并发化）：栈树＋守卫的预激形态
    只在装守卫的线程有效，与残余 1 同根源、同让路。

## 六、自洽评审记录

- 占位符扫描：无 TBD/TODO/占位段；两个方案各含验收与失败形状。
- 内部一致性：〇.1 的 15 站点与 1.3 迁移表逐行对账（14 常编站点
  全部有新形态行或随载体删除，1 孤儿头整文件删除）；〇.2 的
  InstanceOf 全产面 30 站点与 1.2 乙行「接口变化收敛在体内」互证；
  〇.2 的测试侧反查消费面与 1.3 测试迁移两形态逐项对上；〇.3 的
  三处交叠测试与 §三 验收项 4 见证互证；〇.4 的缺口清单与
  2.2/2.3 的修法一一对应；三 的两项半径与四 的边界互证（全量
  半径的界定理由引 /we4002 先例）。
- 范围检查：两条登记行各一个结构级修法，无越界新流程；「不做」
  八条防蔓延（LLVM 孤儿头删除已注明为死代码清理，非后端工作）；
  roadmap 跨分支缺口显式登记不预写。
- 歧义检查：乙与甲/甲'/丙 的取舍理由各自写明；embed_deploy 不入
  守卫、缺件不另设检查、模块清单不复刻、槽两条前提与四入口守卫、
  修法按界分形六处易误读裁定均给出理由。
- 诚实残余：十条，每条带缓解、探测器或显式接受；评审新增的前提
  残余（2、3）、WSL 不可清红（5）、迁移完备性的编译单元边界（7）
  均按指正改写。
- 数字复核（本会话全树重 grep）：生产直连 15 站点/8 文件
  （3+2+8+1+1 归类合计）；测试直连 37 站点/6 文件（25+3+3+3+2+1）；
  TreeRoot 13/4；TreeRootView 测试 54/18＋工具 6/3＝60/21；
  InstanceOf 全产面 30 调用/19 文件（33 文本命中＝定义 1＋注释 2
  ＋调用 30）；测试侧反查消费面：无活构建器＝test_ref_binding 2
  ＋test_generic_descriptor 9，活构建器读槽＝test_primitivetypes 2
  ＋test_array_token 3，活构建器作用域＝test_prelude_faces 1。
- 独立代理评审（2026-12-28，改前版）：**DESIGN CHANGES REQUIRED**。
  五项阻塞已全部吸收为本次修订——B1：普查漏第 15 站点、「无静默
  遗漏通道」不实（DataGenerator.hpp:143 的 LLVM 门内孤儿头）→
  〇.1 补站点与死代码类别行、1.3 迁移表裁定整文件删除、残余 7 补
  「编译错仅覆盖被编译单元」；B2：「交叠非现行触发器」不实（三处
  测试在跑交叠，test_descriptor_spelling 的 pPipeA 今天读的就是
  B 的树、配 A 的注册表）→ 〇.3 改写为现行在案（三处逐行核实）、
  §三 验收补 pPipeA != pPipeB 活体断言与三处见证、行为零变化条补
  指针身份说明；B3：无活构建器的反查消费者存在（test_ref_binding
  两断言今天空跑、test_generic_descriptor 用不了栈形）、Release
  空槽行为未定 → 〇.2 补测试侧反查消费面、1.3 测试迁移分栈形/
  成员形并给 test_ref_binding 槽内补丁位（断言从空跑变真）、
  Current() 定形为 Debug 断言＋Release 空树兜底（空槽点保住行为
  零变化）；B4：槽的两条保证缺前提声明、RegNode 断言看不见跨树
  解析 → 1.3 写明成员序（含默认成员初始化子）与两条前提、四入口
  自装作用域守卫、守卫析构 Debug 断言、§五 补残余 2/3（侵入式
  链表为既定升级路径）；B5：WSL 回退界含 Windows 专属源、「补救
  总是可执行」整句不实 → 2.2 修法按界分形（回退界加强制清链）、
  残余 5 按真实方向重写、§三 演练两面各记所编辑源、2.4 自测钉 2
  补修法形态。同批采纳（非阻塞）：定位改逐模块镜像加载器序并显式
  声明包内捆绑原生副本在判定集外；2.3 写明 build_root＝native
  判定目录之父；注册表树柄空容忍/Reset 不清柄/独立注册表三形状
  入迁移表；共享源并入已知模块界（gate_freshness.py:373-374）；
  OwnerType 死取用器随载体删除；〇.1 扇出面补 ObjectChecks.inc:4、
  :44（54/18 实为纯测试面，工具面另列 6/3）；〇.4 加载序引用改正
  （exe 目录默认装在 VmExecutorNativeLoader.cpp:46-53）。评审确认项
  （不改）：VM 路径不达编译侧反查（nlang_vm 只链 nlang_core 一件
  工程库，其余链接臂是系统库 ${CMAKE_DL_LIBS} 与 WIN32 的 ws2_32，
  src/vm/CMakeLists.txt:108-122；30 站点全在 src\compiler）、构造期即解析主张、每类守卫形态、生产
  构建从不嵌套/并发、同构建器复跑安全、运行器引用行、WSL 包检查
  今日静默跳过、载入面、加载器事实、不做清单与基线引用、不做 7。
  全部指正在本工作树逐条实读复核后落笔，无一凭评审文照抄。
