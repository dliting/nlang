# v0.16.3 GLR 解析器迁移设计

由 dev 补做，保留 v0.16.4 已有能力和版本文件。对照 master 166586d6 与 tensor-simd 182ba70e。基准 e2b65622。目标是让有效语料唯一归约，负例保持诊断与位置，保留现有 AST 和公开语言行为。冲突计数用于定位潜在分叉，运行时歧义才是验收失败。

## 语义与所有权

按 [GNU Bison 手册 §1.5](https://www.gnu.org/software/bison/manual/bison.pdf) 使用纯 GLR C 骨架。语义值限于平凡标量与指针。位置使用平凡可复制的源跨度，语义动作需要位置时转换到 ScriptLocation，由 AST 和诊断正常克隆。避免栈迁移时复制字符串、虚表或对未构造对象赋值。词法编辑器的独立取词路径单独回归。

分叉消亡前，延迟动作不得依赖扫描器当前 token、保存栈内引用、释放共享分支仍需的对象或提前提交诊断。优先消除结构性重复。对同一范围内确有两种合法读法的规则，以既有 AST 与诊断为依据局部指定动态优先级。不得全局按产生式次序裁决，不得在失败后回退旧解析器掩盖歧义。只有分支值可独立拥有且合并无副作用时才考虑 merge。

## 验收

逐文件比较 examples、stdlib 与 tests 下的源码，包含故意错误的测试；出现歧义、栈耗尽或异常终止都失败。另查动态生成的语法、片段解析和语义动作，执行 Debug 全量单测及 e2e。不同诊断单独追踪。先保留初始冲突数供复查，禁止构建静默屏蔽新增冲突。

## 分支裁决与兼容性

| 语法 | 选择依据 | 复查用例 |
| --- | --- | --- |
| 空形参与空实参 | 两个列表都允许为空，删除重复的空括号分支。后续函数体、分号或显式 func 标记决定语义 | top_level_const_zero_arg_ctor |
| 顶层声明 | 模块变量优先于脚本局部声明，构造语句优先于带 const 的函数诊断。首个实参占据形参类型位置却缺少名字时保留原分隔符诊断 | module_var_const、err_top_level_member_arg、err_top_level_rel_arg |
| 方法和字段修饰符 | 单个修饰符优先于通用列表，保留原节点起点。类型关键字约束保留专用诊断 | err_generic_constraint_type_keyword |
| 成员、调用、类型转换和 lambda | 直接调用优先于后缀包装，转换目标继续读取限定名和类型实参，箭头右侧优先结合运算符 | generic_as_comparison_qualified、lambda_parse_tests |
| 连写右尖括号 | 内建类型词法状态保留。普通小于号可能是比较，延迟动作不修改扫描器。编译模式在未决位置以 OT_GluedGt 标记相邻右尖括号的第一个字符，TypeClose 可单独取用，右移规则可与第二个字符合并。编辑器保留 OT_RSH | declared_generic_nested_shift_pin、nested_generic_triple、glr_smoke |
| 非法引用 | 识别不受支持的静态引用和引用数组，在原始标记位置发出错误，避免多分支恢复改变错误列号 | refbind_reject_static_ref_decl、refbind_reject_ref_array |

[实施和复测步骤](v0163_glr_plan.md)列出检查入口。此前的 LALR 冲突数用于解释历史行为。Bison 3.8.2 下当前 41 个移进/归约和 67 个归约/归约冲突是候选分支，不能据此判断源码是否有多种最终解析。构建检查预期计数，语料检查最终是否存在未决歧义。
