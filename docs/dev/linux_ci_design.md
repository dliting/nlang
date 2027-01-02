/*---
    linux_ci_design.md — v0.16.26 概要设计：Linux 持续集成构建
    （TGZ 包和 DEB 包）＋包管理器评审顺延小项清账
    状态：已按自主开发流程评审自洽（2026-12-26；同日按用户合并裁定修订）
-----------------------------------------------------------------------------*/

# v0.16.26 Linux 持续集成构建＋顺延小项清账 概要设计

基准：master `2431ed27`（第八次合并 `1e2f9213`——dev 线 v0.16.1–v0.16.25
整树并入 master——加 Linux 探测修复首笔）。用户裁定 2026-12-26：「可以直接
把 dev pull 到最新版，然后合并到 master，不要一个一个功能移植，否则将来
合并麻烦。」工作分两半：前半清包管理器交付评审顺延的 5 条小项（用户裁定
「当前版本能解决的尽量不递延」），后半交付 roadmap P2 的 Linux 持续集成
构建。两半同槽成版 v0.16.26，全部落在合并后的 master 树上。

## 一、背景与问题

### 1.1 Linux 构建能力现状（2026-12-26 实测）

在 WSL Ubuntu-24.04（GCC 13.3.0，CMake 3.22.1）对 dev 与 master 两条
分支做了全量配置/构建/测试探测，结论：

| 分支 | 配置 | 构建 | ctest | 结论 |
| --- | --- | --- | --- | --- |
| master（0.16.0 合并态） | ✅ | ✅（补 1 个缺失头文件后） | 194 项运行中全绿 | Linux 能力基本完好 |
| dev（v0.16.25） | ✅ | ❌ 多处编译错误 | 未到 | 落后 master 289 提交，移植修复未回流 |

master 需要的修复仅 1 处：`include/nlang/langservice/SymbolIndex.h` 用了
`uint8_t` 作 enum 基类型却没有包含 `<cstdint>`（MSVC 传递可见，libstdc++
不保证；GCC 下报 `found ':' in nested-name-specifier`）。

dev 需要的修复（探测逐个现形，已知三类）：

1. 同一处 `<cstdint>` 缺失（与 master 同源）。
2. tensor 的 `std::fabsl`/`std::ceill`（dev `src/native/tensor/tensor_native.cpp:96,99`；master 已修为重载形式 `std::fabs(span / advance)` 并带注释——dev 按同形回移）。
3. runtime/langservice 的 GCC 严格性修复 10 文件（`typename` 纠偏、依赖基类成员 `this->`、纯虚析构外置定义、`<typeinfo>` 与 `std::` 限定、`nop()` 用错迭代器的真 bug）——master 已修，dev 未回流。探测还可能继续点名新错误（v0.16.25 的 pkg 库与 GLR 解析器代码从未见过 GCC），以实测为准。

第八次合并后，上表两行合一：合并树同时携带 master 的全部 GCC 修复与 dev
的全量代码。1.1 所列 dev 三类修复中的 tensor fabs 与 runtime/langservice
10 文件已随合并就位（master 侧原样保留）；cstdint 一处此前从未在树（只在
WSL 探测树本地打过补丁），已作为 `2431ed27` 落树；dev 独有代码面（pkg
库、GLR 解析器、v0.15.9–16.19 验证增量——此前从未见过 GCC）的新错误由
探测逐个现形、就地落树。

### 1.2 持续集成现状

- 仓库远端为 GitHub（`github.com/dliting/nlang`），**任何分支都没有
  GitHub Actions 工作流**；master 的 `.github/` 只有 issue 模板。
- master 有 `tools/wsl_linux_check.sh`：本地 WSL 腿（configure → build →
  ctest → e2e，T0 形态，四条 GATE 判定行），**没有 TGZ/DEB 打包与 CI 编排**。
- CPack 配置（根 CMakeLists）现在只写 WIN32 分支：`ZIP;NSIS` 双生成器、
  `NLang-<version>-win64` 文件名、NSIS 安装目录约定。Linux 分支为空——
  TGZ 与 DEB 是 P2 的直接交付物。

### 1.3 顺延小项（包管理器交付最终评审顺延的 5 条）

全部一两行级别，用户裁定一并进本版清账：

| # | 事项 | 落点 |
| --- | --- | --- |
| S1 | `npkg list` 缺锁报错缺手册承诺的 install 指引 | `src/tools/npkg/List.cpp` 缺锁分支补 `; run npkg install` |
| S2 | 29-npkg 页对未版本化构建过度声明保留键 | master 树 zh/en 两份 29-npkg.md 各加限定句（dev 树随下次 master→dev 合并继承） |
| S3 | ParseManifest 严格性弱于头文件「恰有」契约 | `src/pkg/Manifest.cpp`：多余属性拒绝＋第二个 `<Dependencies>` 拒绝＋死参数清理 |
| S4 | 非 ASCII 包名测试用例缺失 | `tests/test_npkg/test_manifest.cpp` 恢复 `IsValidPackageName("\xE5\x8C\x85")` 为假 |
| S5 | e2e narrowing docstring 的 `=1.3.0` 拼写 | `tests/e2e/pkg_manager/run.py` 一词修正 |

## 二、目标与非目标

### 目标

1. master 合并树在 Ubuntu 24.04＋GCC 13 上配置/构建/测试全绿（Linux 首绿）。
2. CPack 增加 Linux 打包：TGZ 与 DEB 双生成器，安装布局沿用 win64 版语义
   （bin/＋stdlib/＋examples/＋许可证与说明文件）。
3. GitHub Actions 工作流：ubuntu-latest runner，dev/master push/PR 触发，
   跑 configure → build → ctest → e2e，并产出 TGZ/DEB 制品上传为 workflow
   artifacts（P2 的「持续」形态；regular tag 时再挂 release 上传，挂法写进
   设计留待 tag 流程接手）。
4. 5 条顺延小项全部清账，各自带钉死测试。
5. 手册、roadmap、CHANGELOG 同步；版本盖章 v0.16.26。

### 非目标

- 不做 macOS（P2 后半句「macOS 随后复用同一管线」留待 macOS 立项）。
- 不在 CI 里跑 CUDA（腿脚本的可选 CUDA 腿语义：无工具链即 SKIP，CI v1
  不装 CUDA，保持 runner 轻量）。
- 不动 Windows 侧任何门禁形态与 wsl_linux_check.sh 的既有判定语义。
- 不在本版内再安排新的 dev↔master 合并（第八次合并 `1e2f9213` 是本版
  的基准，不是本版的工作面）。
- verification 线的 v0.16.21–24 由其他会话负责，本版不碰其计划文档与代码。

## 三、设计决策

### D1 合并树即受测树，探测迭代修绿

用户裁定（2026-12-26）：dev 线直接合并到 master，不再逐项移植。第八次
合并 `1e2f9213` 把 dev 线 v0.16.1–v0.16.25 整树并入 master，受测树随之
从「dev 分支」换成「合并后的 master 树」——它同时携带 master 的全部 GCC
修复（tensor fabs、runtime/langservice 10 文件原样在树）与 dev 的全量
代码（pkg 库、GLR 解析器、v0.15.9–16.19 验证增量）。

同源修复里唯一从未在任何分支入库的是 `<cstdint>` 缺失——master 线此前
只在 WSL 探测树打本地补丁，已作 `2431ed27` 落树。dev 独有代码面从未见
过 GCC，新错误由 WSL 探测逐个现形、在合并树上就地修复（首例：yyerror
的 pending-lex-error 诊断假定 YYLTYPE 是 ScriptLocation 本体，GLR 的
ParserSpan 只能按值转换，已改走 ScriptParser::Log，`353e59b0`），每处
按「MSVC 宽松而 GCC 严格」的已验模式对症。修复全部是「让既有代码在
GCC 下按标准编过」，不动行为语义；Windows 侧全量门禁跑一遍确认零回归。
**判定锚**：合并树在 WSL Ubuntu-24.04 的 configure→build→ctest 全绿即
达成；本探测已建立可复现的逐项记录。

### D2 CPack Linux 面：TGZ ＋ DEB，镜像 win64 语义

在根 CMakeLists 的 WIN32 分支旁加 `elseif(UNIX)`（非 CMAKE_HOST 分支，
配置目标即构建目标）：

```
set(CPACK_GENERATOR "TGZ;DEB")
set(CPACK_PACKAGE_FILE_NAME "NLang-${NLANG_VERSION}-linux-x64")
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "NLang Project <maintainer@nlang>")
```

- 安装布局自动沿用 `install()` 规则（bin/、stdlib/、examples/、LICENSE 等），
  不重复声明。DEB 的依赖声明为空（无运行时 so 依赖；libstdc++ 系统自带）。
- DEB 包名 `nlang`（小写，Debian 政策）；CPACK_PACKAGE_NAME 是 "NLang"
  会成为 DEB 名字，需要 `CPACK_DEBIAN_PACKAGE_NAME nlang` 显式覆盖。
  版本号从 VERSION 文件来（NLANG_VERSION），无 Debian 修订号需求（纯二进制
  分发，非仓库进档）。
- TGZ 文件名带 `linux-x64` 与 win64 对称；制品目录结构与 win64 ZIP 相同
  ——解压即用，验证方式同一（见 D4 验收）。
- NSIS/ZIP 分支不动；Qt/nide 的 install 规则在 Linux 上因
  NLANG_BUILD_IDE=OFF（Qt5 未配）自然缺席。

### D3 GHA 工作流：单 job 起步，e2e 用仓库自带 runner

`.github/workflows/linux_ci.yml`，触发 `push`（branches: dev, master）＋
`pull_request`（master 为 base 的 PR）。单 job `linux`（ubuntu-latest）：

1. checkout（触发分支的树就是受测树；本版起 CI 的绿基准是合并后的
   master 树）。
2. `apt-get install`：flex bison ninja-build z3（Z3 供验证检查真跑；
   缺席时该项 SKIP 不是红，但装上让面更宽）。
3. configure：`cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
   -DNLANG_BUILD_TESTS=ON -DNLANG_BUILD_DOCS=OFF`（docs 关闭理由：mkdocs
   管线需要 pin 的 Windows 侧 Python 环境，CI 环境不复刻；文档站发布是
   另一条流程）。
4. build → ctest --output-on-failure。
5. e2e：`python3 -I tests/e2e/run_e2e_tests.py <ncc> <nvm> <ndb>
   --config=Debug --timeout=120`（与 wsl_linux_check.sh 的 e2e 腿同形；
   net e2e 的 e2e_runner_timing_gate 三项检查按 2026-11-26 豁免裁定照旧
   豁免——CI 环境沿用同一豁免，不在本版翻案）。
6. 打包腿：`cmake --build build --target package` 或 `cpack --config`，
   TGZ/DEB 产出后 `actions/upload-artifact` 上传（名称带 run 号）。
7. 「销账」递延：`net e2e 在 Linux 运行` 的 roadmap 登记条件是「等
   NLang 整体支持 Linux」——本版销账：CI 的 e2e 腿在 Linux 上真跑了
   net 用例（stdlib_net_* 系列在 run_e2e_tests.py 的 stdlib 面里）。

**runner 镜像**：ubuntu-latest 的 GCC 版本可能高于本机 13.3（24.04 是
13.x，25.04+ 会是 14），设计上按「最低 GCC 13」为保底承诺，更高版本
顺其自然（探测结论注明：本机实测 GCC 13.3，runner 上若现 14 的新报告
按 D1 的对症模式修）。

**Z3 版本**：apt 的 z3 满足 run_check.py 的 PATH 发现即可；不 pin 版本
（验证器的求解器面已由它自己的基线测试覆盖版本差异）。

### D4 验收

1. 合并树在 WSL Ubuntu-24.04 全绿（配置/构建/ctest；探测记录为准）。
2. Windows 侧全量门禁零回归（219/220＋守卫；预存 4 笔 size-guard 债务
   照旧红、非本版引入）。
3. `cpack -G DEB` 与 `-G TGZ` 在 Linux 树上产出制品；解包 TGZ 后
   `bin/ncc --version` 可执行、`stdlib/` 与 `bin/` 平级可见；DEB 用
   `dpkg-deb -I` 检查控制字段（Package: nlang，Version 从 VERSION 文件）。
4. GHA 工作流在合并树 push 后真跑绿（推送由用户执行，工作流文件先就位）。
5. S1–S5 各有 RED→GREEN 记录。
6. CHANGELOG 双语、roadmap（P2 销账＋v0.16.26 行）、手册受影响面同步；
   SYNC_BASELINE 按流程重锚。

## 四、落地顺序

1. S1–S5 清账（合并树，Windows 侧 TDD；每条独立提交）。
2. Linux 修绿：探测迭代到 configure→build→ctest 全绿，修复在合并树
   落盘（已落：cstdint `2431ed27`、yyerror 绑定 `353e59b0`）。
   Windows 全量回归。
3. CPack Linux 面（CMakeLists 扩展；WSL 实测 TGZ/DEB 产出与解包验证）。
4. GHA 工作流文件（就位于合并树；等 push 后观察首跑）。
5. 文档收尾：CHANGELOG/roadmap/手册同步，版本盖章 v0.16.26，收尾门禁。

## 五、风险

- dev 独有代码的 GCC 错误面未知（探测只走到构建早期）；修复量可能比
  master 同源修复大。对策：逐文件最小修复，不扩大面。
- GHA 首跑可能暴露 runner 与本机的差异（GCC 版本、Python 组件）；按 D1
  对症模式修，工作流文件在 dev 上就地演进。
- e2e 的 net 用例在 CI 环境的环回网络行为（GitHub runner 允许环回
  TCP/UDP/ICMP；ICMP 在无特权 runner 里 raw socket 可能被拒）——
  stdlib_net_icmp_raw 已有降级路径（skip/not-fatal 形态），首跑实测为准。
