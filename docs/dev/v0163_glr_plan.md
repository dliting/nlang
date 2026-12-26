# v0.16.3 实施计划

1. 增加可重跑的解析语料检查，先在旧解析器记录每个文件成功与否、诊断和 AST 结构。准备覆盖声明与调用、尖括号、比较、类型转换、lambda、错误恢复的定向测试。
2. 将词法与语法堆栈使用的位置改为普通数据，保留独立词法取词。切换 GLR，构建时断言语义值和位置可平凡复制，直接检查 Bison 报告。
3. 比对分支的归约规则和旧版结果，对可重现的歧义逐类补最小用例与局部规则。检查错误恢复的销毁路径、延迟动作和嵌套输入。
4. 编译器、标准库及语法语料先行，通过后执行全量 Debug CTest 和 e2e，检查文档与复审结果。单独记录失败与未跑项，不推送、不打标签。

复审约束：单独声明 ParserSpan（四个坐标、一个 TU 指针），完全移除 ScriptLocation 在 YYLTYPE 中的使用。编译时断言 ParserSpan 为平凡标准布局。ScriptLocation 只作为动作参数临时值和持久克隆，字符串在克隆时快照。调用方持有 TranslationUnit 直到 ParseUnit 和 yyparse 返回，分支无权释放 TU，延迟动作在返回前全部解析或销毁。语料检查在销毁单元后再取日志，覆盖快照生命周期。

维持 Bison 默认 YYMAXDEPTH 分配上限，超限报告并终止该次解析，不能以回退结果冒充通过。语料门禁设置 180 秒，区分错误用例的正常语法错误与解析器资源失败。诊断比对包含数量、位置、文本与顺序；任何差异都须有逐项结论。动态优先级随规则注释、具体正反例和片段测试提交。本次不使用 merge。逐条审查 IncGenericDepth 等跨词法动作，分叉期不允许依赖延迟执行的计数。

## 复测入口

在仓库根目录使用匹配的 Debug 工具。首次采集快照时先把[语料检查器](../../tests/test_compiler/test_parser_corpus.cpp)和对应 CMake 目标放到原文法上。用相同文件列表再次运行迁移后的检查器。快照逐文件记录是否成功、节点类型、子树次序、行列范围和按顺序输出的诊断。它不比较语义值，表达式求值和代码生成由单测与端到端测试复核。

~~~powershell
cmake --build build-dev --config Debug --target test_parser_corpus
build-dev/tests/Debug/test_parser_corpus.exe --snapshot examples stdlib tests/e2e tests/fixtures tests/verification
ctest --test-dir build-dev -C Debug -R 'parser_corpus_tests|glr_matrix_tests|lambda_parse_tests' --output-on-failure
~~~

初次扫描包含 tests/temp 的 74 个临时副本。排除该目录后，正式对照集包含 3,071 个源码文件。首次直接切换时的 2,969 次歧义统计来自包含副本的 3,145 个文件。最终两种范围都未出现歧义，受控目录的快照逐行相同。另用 740 个表达式、lambda 和泛型组合比较了两种文法，未发现差异。[组合测试](../../tests/test_compiler/check_glr_matrix.py)在临时目录生成样本，检查每个文件的预期结果。语料检查器另有一个必须成功的泛型与右移混合正例。


## 实施复审

GLR 对相同输入区间内的候选归约按动态优先级选择。检查生成的 yyresolveValue 确认本版没有使用合并函数，败选的延迟动作不执行，只有获选分支构造节点、释放其消费的值或提交诊断。词法状态由扫描器维护，普通泛型开头不再依赖延迟执行的深度增加动作。

Debug 端到端测试按六个独立工作目录分片，另执行串行用例。总计 2,710 项，2,708 项通过。stdlib_net_ping_error_text 与 stdlib_net_resolve_text 由运行器按 DNS 环境跳过。未运行 ASan、IDE 和 Release 发布门禁。

Debug CTest 初次运行 187 项，186 项通过，文档测试发现两个缺失的非终结符。补齐中英文规范，恢复 Git Bash 路径后加入三项门禁自测和组合测试，定向复测 6 项全部通过。按用例名称比对当前 CTest 清单，累计覆盖 191 项。没有用重新编号后的序号替代名称比对。
