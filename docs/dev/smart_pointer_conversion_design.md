# 编译器智能指针改造概要设计

状态：已裁定，随 v0.16.27 实施。目标版本：v0.16.27（2026-12-27 用户单版本裁定：剩余 GitHub Actions 工作流问题、本项、标准库拆分结案三件事同版完成）。日期：2026-12-27。

关联材料：
- `docs/roadmap.md` 第 223 行与第 245 行：本项原始条目（编译器内部的内存管理全部改用智能指针，替换文法和构建器里的裸 `new`；也是 LLVM 后端的前置准备）。
- `src/compiler/grammar/nlang.y`：文法侧所有权机制的现状载体（`%union` 与 `%destructor`）。
- `include/nlang/runtime/AutoPointers.h`：自研 `UniquePtr` 家族，子列表 RAII 的现状载体。
- 2026-12-27 指针普查：全库 1145 行裸 `new`/`delete` 命中（排除 3rdparty），本设计第二节数字出自它。

## 一、目标与范围

roadmap 原文要求「编译器内部的内存管理全部改用智能指针，替换文法和构建器里的裸 new」。本设计把这句话落到可实施的范围上。

入范围：
- `src/compiler`、`include/nlang/compiler`、`include/nlang/runtime` 的全部手写 C++ 所有权位点（约 517 行命中，见第二节）。
- 树的所有权成员、构建器合成与克隆的热区、错误路径的半成品删除。

出范围（三条边界裁定）：
1. **生成物不碰**：`src/compiler/generated/nlang.tab.cpp` 占普查的 694 行，是 bison 生成物，改了会被下次生成覆盖。
2. **文法语义值平面保持裸指针**：`%union` 是 C 风格联合，GLR 分裂栈按值复制语义值，智能指针无法安全穿越该机制。丢弃值的清理已经由 `%destructor { delete $$; } <*>`（`nlang.y:983`）集中承担，这正是文法侧所有权问题的机制化解。45 处 `delete $N` 已逐处核对，全部是「诊断后吞掉」的恢复臂，是有意的消费而非泄漏面。因此文法侧不再引入智能指针动作，`$$ = new` 的 328 处按现状保留。roadmap 所说的「文法里的裸 new」按「文法的所有权已由 destructor 集中化」结案，改造重心落在构建器。
3. **自研 `UniquePtr` 家族不重写**：`AutoPointers.h` 提供的旧式移动拷贝形态已为 `UsingList`、`FieldList` 等子列表提供 RAII，重写它是与安全无关的纯重构。新增的所有权表达统一用 `std::unique_ptr`（编译器内已有 27 处先例），与既有家族共存。

另一条不变式：**公共签名不动**。节点进出的 API 继续以裸指针作借用面，持有者内部换成智能指针。全库签名涟漪换不来安全收益，安全收益只住在所有权一侧。

## 二、测量基线

| 面 | 数字 |
|---|---|
| 全库裸 `new`/`delete` 行命中（排除 3rdparty） | 1145 |
| 其中生成物 `nlang.tab.cpp` | 694（出范围） |
| 文法 `nlang.y` 内 `$$ = new` / `delete $N` | 328 / 45（语义值平面，出范围） |
| 编译器手写面行命中（`src/compiler` + `include/nlang/compiler` + `include/nlang/runtime`，排除生成物） | 517 |
| 其中 `src/compiler/builder` / `codegen` / `verification` | 337 / 34 / 6 |
| 三个合成热区（下表） | 57 |
| 现有 `std::unique_ptr` 采用（compiler 目录） | 27 处 |

三个合成热区：

| 文件 | 行命中 | 形态 |
|---|---|---|
| `builder/ExprResolverGenericDefaults.cpp` | 22 | 常量默认值逐类深克隆，错误路径 `delete` 半成品 |
| `builder/ClassFieldInitializerInjection.cpp` | 20 | 字段初始化注入合成，节点即建即转交成员列表 |
| `builder/StaticInitSynthesis.cpp` | 15 | 静态初始化函数合成，同样即建即转交 |

## 三、所有权现状

侦察确认的既有事实，改造在其上叠加而不推翻：

- 基类链析构已虚：`Node` 的 `virtual ~Node() = 0`（`include/nlang/runtime/Node.h:44`），`SyntaxNode` 与全部 `Sn*` 析构均为 `override`。多态删除已经安全，本项不动它。
- 子节点列表已 RAII：`SyntaxNode` 以 `std::unique_ptr<ImmutableNodeList>` 持有子列表，`Sn*` 析构函数几乎全空（注释明言「m_upChildren is now unique_ptr - auto-deleted」）。
- 所有权的协议缝单一：`SyntaxNode::ReplaceChildNode` 内部 `delete pOld`（`SyntaxNode.cpp:99`），注释明言协议独占销毁、调用方不得再删。此缝保持原签名。
- 尚存的裸所有权缺口有四类：
  1. 树的所有权成员：`SyntaxTree::m_pRoot`（`SnNamespace*`，单例 `SyntaxTree::s_Instance` 持有）、`TranslationUnit::m_pRoot` 与 `m_pScriptParagraph`（析构手动 `delete`，`TranslationUnit.cpp:22-25`）。
  2. `SnParagraph::m_Locals`：`map<string, SnLocalVar*>` 裸值表，`~SnParagraph`（`SnStatements.cpp:40`）手动循环删除留在表内的描述符。侦察修正：这张表不是干净的所有者。`RestoreLocal` 擦除时不删除，循环头描述符正是靠这个泄漏活着的，`m_loopHeadLocals` 借用向量和 `VarLocal()` 锚点都要在擦除之后继续读它。实际缺口是「离开表的描述符无人释放」，不是「表不是智能指针」。
  3. 构建器错误路径 10 处半成品删除：`ExprResolverGenericDefaults.cpp:81,199`；`ExprResolverGenerics.cpp:38`；`StatementResolverDeclArray.cpp:119`；`StatementResolverDeclCtor.cpp:169`；`ExprResolverArrayOps.cpp:373,420`；`StatementResolverTensorAssign.cpp:216,319,372`。实施普查修正：其中 6 处是真实错误路径 RAII 窗口（GenericDefaults 两处、ArrayOps 两处、TensorAssign 216/372），按模式丙转换；3 处核对后裁定不动——TensorAssign:319 是紧邻的纪律性回滚（RemoveChild 与 delete 相邻，零窗口，引入 unique_ptr 反而制造子列表与持有者的双所有权窗口）、DeclArray:119 与 DeclCtor:169 是成功路径的空容器消费删除（零窗口）；Generics:38 不是错误路径而是所有权容器（`SyntheticBuiltinRegistry::m_created`），归模式甲处置。
  4. 合成与克隆的裸持有窗口：`new` 出来的节点在转交给父列表之前有一段裸持有，中途抛异常即泄漏。

## 四、转换模式

统一原则一句话：**持有者用智能指针，借用者看裸指针。**

**模式甲（所有权成员）**：`SyntaxTree::m_pRoot`、`TranslationUnit::m_pRoot`、`m_pScriptParagraph` 改为 `std::unique_ptr` 成员，析构与 `Clear()` 交给 RAII，查询面继续返回裸指针。

**模式乙（局部持有直到转交）**：合成与克隆处先 `std::make_unique<SnX>(...)` 持有，转交给成员列表或父节点时 `release()`。转交前的异常路径由 RAII 自然回收，转交后所有权与现状一致。三个热区的 57 处与 builder 其余位点按此模式处置。

**模式丙（错误路径 RAII 化）**：「失败时 delete 半成品」改为局部 `unique_ptr` 持有，失败分支直接返回，析构回收，`delete` 语句消失。成功分支 `release()` 转交。实施数字见第三节缺口 3 的普查修正：6 处转换，3 处零窗口裁定不动。

**模式丁（锚点所有权）**：实施时修正为描述符所有权放声明点，表退纯借用。`SnLocalDeclStmt::LocalDecl::pNode`、`SnForeachStmt::m_pVarLocal`、`SnCatchClause::m_pVarLocal` 改为 `std::unique_ptr` 锚点（三个 `new SnLocalVar` 站点各自只有一个发布者），`m_Locals` 保持 `map<string, SnLocalVar*>` 借用表不动，`~SnParagraph` 的手动循环删除消失。若按原案把表值改成 `unique_ptr`，`RestoreLocal` 的擦除会当场删除循环头描述符，悬垂 `m_loopHeadLocals` 与 `VarLocal()` 的全部读者，还会与锚点形成双重删除。锚点方案达成同一目标（循环删除消失、离开表的描述符得到释放），描述符生命周期与读者完全对齐。查询接口（`FindLocal`、`VarLocal` 等）返回裸指针，调用方语义不变。

## 五、实施切片

- **S1**：模式甲 + 模式丁（树所有权成员与描述符锚点所有权）。文件面最小，先落「所有者 RAII」的地基。
- **S2**：模式丙（6 处错误路径 RAII 化）＋ `SyntheticBuiltinRegistry::m_created` 所有权容器（模式甲）。每处转换都是真实泄漏窗口，3 处零窗口站点按第三节裁定不动。
- **S3**：三个合成热区（模式乙）。实施裁定：普查标旗的 9 个真窗口（多语句裸持有：GenericDefaults 5 处随模式丙并入、ClassFieldInitializerInjection 2 处、StaticInitSynthesis 2 处）全部转换；其余零窗口位点（单语句 ctor 链、即建即返）保持文法面习语——构造成功即被父节点收养，中途失败只可能是 bad_alloc，本就整树拆除，逐表达式 RAII 化换不来安全收益。
- **S4**：构建器与 codegen 全扫（builder 其余约 280 处、codegen 34 处、verification 6 处、头文件面约 45 处），按模式逐一处置；注释命中与既有 RAII 命中不动。实施普查结论：全量扫描后真窗口共 8 项全部转换——GenericInstanceRegistry 四张属主表与 SyntheticBuiltinRegistry::m_created（模式甲，`[key].reset()` 同时消除双 adopt 覆盖泄漏）、`SnForStmt::m_initExtras`（侧存预解析语句，三读者零体改）、`CompileLogItem::m_pLocation` 与 ListCompileLogger 列表元素（36 个消费者全是 `(*it)->` 形）、ModuleBuilder 的 TU 列表元素（两填充站与手删循环消失）、BuildEnvironment 的 LLVM 元模块成员（顺带修复重复 `CurrModule()` 覆盖泄漏；该面被 `NLANG_ENABLE_LLVM` 门控，当前无编译腿覆盖）、GenericInstantiation 与 GenericRewrite 两个乙形窗口。codegen 70 文件与 verification 6 文件零真命中（命中全为注释行文）；builder 其余位点为即建即用/置位即返习语，按 S3 同一裁定不动。
- **S5**：全量门禁，见第六节。

## 六、验收

全部满足才算交付：

1. Windows `ctest` 除既有四笔预裁定债务（`source_size_guard` 的 4 条）外全绿。
2. WSL `ctest` + e2e 全语料（2882 场景）结果不劣于 v0.16.26 基线。
3. ASan 树构建并跑测试面（`CMakeLists.txt` 已有 EnableASAN 机制）。基线修正：WSL 的 ASan 树从未全绿，LSan 在基线上就有大面既有报告，全绿不是可判定的终点。判据改为：第三节缺口 2 与缺口 3 对应的目标泄漏族在报告中消失，且不出现新泄漏族。
4. GitHub Actions `linux_ci` 绿。
5. bison 冲突针 `%expect 44`、`%expect-rr 64` 不动（语义值平面未改，冲突面不应变化）。
6. `check_source_size.py` 不新增违规（模式乙的 `make_unique` 行不把任何函数推过 50 线）。
7. 行为零变化：这是所有权卫生改造，任何输出、诊断或字节码差异都是缺陷。
