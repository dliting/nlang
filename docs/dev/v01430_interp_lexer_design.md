# v0.14.30 插值词法状态机概要设计

## 一、目标

让 `${...}` 内可以出现双引号字符串、char 字面量、注释与嵌套插值。v0.14.28 的子解析方案受限于外层字符串词法：内层 `"` 会提前结束外层字符串；v0.14.29 已回退未完成的原文缓冲，本版用词法状态机一次性解决。

## 二、词法模型

string 状态机在 STRING_S 内维护：

- `interpDepth`：当前插值嵌套层数（0 = 普通字符串段）；
- `braceDepth`：当前表达式内的花括号深度；
- 普通段缓冲（反转义）与表达式 token 直通。

### 状态转换

1. STRING_S 普通段：现有转义规则不变；遇到 `${` 时：
   - 若普通段非空，返回 `TT_StringPiece`（反转义文本）；
   - 清空段缓冲，`interpDepth++`、`braceDepth=0`，切到 INITIAL，返回 `OT_InterpStart`。
2. INITIAL（表达式段）：所有既有 token 规则照常工作；额外维护：
   - `{` → `braceDepth++`；
   - `}` → 若 `braceDepth==0`：`interpDepth--`，切回 STRING_S，返回 `OT_InterpEnd`；否则 `braceDepth--`，按普通 `}` 返回。
   - 表达式内的 `"` 进入 STRING_S（嵌套字符串），其结束仍按现有规则；字符串内的 `${` 递归进入插值。
   - 表达式内的 `'` 走现有 char 规则；`//`、`/* */` 注释规则照常。
3. STRING_S 结束引号：
   - 若该字面量从未进入插值：保持现有 `TT_String` 快路径（零行为变化）。
   - 若进入过插值：返回 `OT_InterpStringEnd`，由语法组装。
4. `\${`：STRING_S 识别为字面 `${`，写入普通段，不进入表达式；`$$` 保持现有字面 `$`。
5. 嵌套深度上限 16；超限报具名错误并回到 INITIAL 错误恢复。

## 三、语法与 AST

新增字符串表达式非终结符，按段左折叠为现有 `OP_Add` 树：

```
StringExpr: TT_String
          | InterpBody OT_InterpStringEnd
InterpBody: TT_StringPiece
          | OT_InterpStart Expression OT_InterpEnd
          | InterpBody TT_StringPiece
          | InterpBody OT_InterpStart Expression OT_InterpEnd
```

- `Expression` 就是普通表达式，位置即源位置；不做子解析、不重映射。
- 首段非字符串字面量时前置空串（现有规则），保证字符串上下文。
- 空段省略；空 `${}`、未闭合、解析失败给具名诊断。
- 语法冲突：`OT_InterpStart`/`OT_InterpEnd` 只出现在字符串表达式专用状态；记录 bison 冲突计数并复核既有冲突不增量。

## 四、测试

- 正例：`${"a\n"}`、`${'x'}`、`${f("a}b")}`、`${"/* } */"}`、`${ "${inner}" }`、`${ {1,2} }`（若目标类型允许）、嵌套插值。
- 负例：未闭合 `${`、空 `${}`、嵌套超限、`${"unterminated}`。
- 回归：无 `$` 字符串、`$$`、`$${name}`、既有插值标识符/表达式语料全部保持。
- 词法状态单测：普通段/表达式段切换、注释内 `}`、char 内 `}`、嵌套字符串。

## 五、实现顺序

1. 词法状态与 token（先只回传普通段/标签，不接语法），单测状态。
2. 语法 `StringExpr` 组装与诊断。
3. `\${` 转义与嵌套深度。
4. 全量 ctest/e2e；规格 §5.4 与 string.md 更新。

## 六、风险

- Flex 状态与错误恢复：表达式段不完整时需回到 STRING_S 或 INITIAL 的确定状态，避免后续 token 洪泛。
- 现有 `YY_USER_ACTION`/位置计算在 token 交替下要保持行/列正确。
- 语法冲突可能新增；若无法收敛，退回“仅表达式 token 通道、不支持嵌套插值”的裁剪版并记录裁决。

## 七、验证实录

- Debug全量ctest 187/187；全量e2e 2824 passed / 0 failed / 3 env-gated skip；插值族22条通过。
