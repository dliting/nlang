# v0.15.8 首版验收索引

基准为 v0.15.7 的 6ccf5851。以下路径相对仓库根目录。运行命令见 [验证测试说明](../../../tests/verification/README.md)。常规 CTest 不含全部真实求解器场景，需另跑 check_solver.py 和 check_cli.py。

| 验收 | 测试与核对点 |
|---|---|
| A1、A2、A7 | tests/verification/test_solver.cpp 的 canRead、strictRead 和 wrapRead。核对等号边界、机器回绕与 NVM 回放 |
| A3–A6 | tests/verification/test_audit.cpp 的同步变异、输入域收窄、矛盾前提和弱化保证。核对原样例及历史输入 |
| A8、A9、A18 | tests/verification/check_cli.py 的缺失目标、删除契约、依赖变异、native、超时和缺失工具。核对严格模式的退出码和分类 |
| A10 | tests/verification/check_runtime.py 的 hello_project 与 11 项探针。另用 check_contracts.py 核对反汇编。进程数沿用首版采集记录 |
| A11–A16 | tests/verification/test_solver.cpp 的 badPacket、overwrite、merge、early、contradiction 和 noHint。检查失败路径、不可达目标与去掉提示后的证明 |
| A17 | tests/verification/test_goals.cpp 的 checkPacket。在编码前检查类型、分支、目标和源码行 |
| 编辑器 | tests/test_nide/test_editor.cpp 的 foldVerificationContracts 和 verificationLocations。检查折叠、编辑展开、主行、关联行、分支和错误文件 |

报告查看器只在当前文件中定位。相对路径按报告目录解析。报告没有源码版本指纹，源码改动后需重新生成。尚未提供跨文件自动跳转。
