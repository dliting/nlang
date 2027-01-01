# v0.17.6 master并入dev——实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 把master（`8c3d41b5`）并入dev（`ae094d13`），解决68个冲突文件，交付v0.17.6可运行、可验收的合并树。

**Architecture:** 真合并保留双方历史；冲突按概设D2的领域归属整取权威一方，少数双改文件按“master为底、重放dev钩子”；宿主ABI升18、NCU升2.38；最后统一改写版本与文档并跑门禁。

**Tech Stack:** C++17/CMake/VS2022、Python 3.13（`D:\dev\miniconda3\envs\py313\python.exe`）、Git、Z3（`temp\z3probe\z3copy.exe`）。

**Spec:** `docs/dev/master_merge_0176_design.md`

## Global Constraints

- 版本号：合并版`0.17.6`；其后0.17.7错误码/类别、0.17.8推断抛出摘要、0.17.9`Option`/`Result`、0.17.10`?`/`try`、0.17.11嵌入/FFI C错误ABI、0.17.12收口。
- `NLANG_HOST_ABI_VERSION` = `18u`；`NCU_FORMAT_MINOR` = `38`。
- 不向下兼容：旧`.ncu`与旧native模块在载入时拒绝；不为旧产物流兼容分支。
- 提交信息英文Conventional Commits；只在用户确认后提交/推送（本次为合并任务，合并提交与tag按概设执行）。
- 构建树：`build-dev`（Debug）、`build-asan`、`build-ide`，均`NLANG_BUILD_DOCS=OFF`；e2e工具参数为`build-dev\src\tools\{ncc,nvm,ndb}\Debug\*.exe`。
- 源文件守卫：单文件≤500行、函数≤50行。

## Review Focus

- **dev侧取消行为被master整取覆盖**：`VmExecutorBlockingNative.cpp`等文件整取master后，`parkForIo`取消投递（返回2）静默消失；由Task 4的重放与Task 8的并发e2e覆盖。
- **宿主异常面被覆盖**：`include/nlang/embed/NLang.h`整取master会删掉`Cancelled`/`ExceptionGroup`/`asyncTrace`；由Task 4补齐、Task 8的`embed_host_smoke`与异常e2e覆盖。
- **NCU/ABI双37含义冲突**：不升版会导致带契约摘要的模块被旧语义解析；由Task 5的常量检查与Task 9的全量ctest覆盖。
- **验证器里dev的`Select`残留**：留在合并树里会造成两套负下标建模；由Task 7删除并跑`verification_*`覆盖。
- **手册与路线图版本落款漂移**：由Task 9的`manual_sync_check`与文档片段检查覆盖。

---

### Task 1: 清理工作树与合并探测残留

**Files:** 无源码改动。

**Interfaces:**
- Produces: 干净的`dev`工作树，HEAD=`72f24fc9`。

- [ ] **Step 1: 丢弃dev未提交的验证文档重构**（概设D5：整批丢弃）

```powershell
git status --short
git checkout -- docs/dev/verification
Remove-Item -Recurse -Force tools\verification-start
Remove-Item -Force docs\dev\verification\verification_roadmap.md,docs\dev\verification\verification_status.md,docs\dev\verification\verifier_topics.md
Remove-Item -Force docs\dev\v0156_master_tensor_merge_design.md -ErrorAction SilentlyContinue
```

- [ ] **Step 2: 确认只剩`.homegraph/`未跟踪，且它不进提交**

```powershell
git status --short
git check-ignore -v .homegraph 2>$null
```
Expected: 若`.homegraph/`仍显示为未跟踪，执行`Add-Content .gitignore "`n.homegraph/"`并确认`git status`不再列出它。

- [ ] **Step 3: 移除合并探测工作树**

```powershell
git worktree list
git worktree remove --force temp/merge-probe
git worktree prune
```
Expected: `git worktree list`只剩主工作树。

- [ ] **Step 4: 提交清理**

```powershell
git add .gitignore
git commit -m "chore: ignore the local homegraph index" -- .gitignore
```
（若Step 2未改动`.gitignore`，跳过本步提交。）

### Task 2: 启动合并并整取验证器子系统

**Files:**
- Modify（整取master）：`src/compiler/verification/**`、`include/nlang/compiler/Solver.h`、`include/nlang/compiler/Verification.h`、`src/tools/ncc/Verification*`、`src/tools/ncc/VerifyCommand.cpp`、`src/tools/ncc/CMakeLists.txt`、`tests/verification/**`、`tools/verify_*.py`、`tools/verification_*.py`、`tests/test_compiler/test_library_index.cpp`、`tests/test_langservice/test_symbol_index.cpp`

**Interfaces:**
- Consumes: 干净工作树（Task 1）。
- Produces: 冲突已标记的合并状态；验证器面等于master。

- [ ] **Step 1: 开始合并**

```powershell
git merge master
```
Expected: `Automatic merge failed`，`git diff --name-only --diff-filter=U | Measure-Object -Line`为68。

- [ ] **Step 2: 验证器文件整取master**

```powershell
git checkout --theirs -- src/compiler/verification include/nlang/compiler/Solver.h include/nlang/compiler/Verification.h src/tools/ncc/VerificationIndex.inc src/tools/ncc/VerificationOutput.inc src/tools/ncc/VerifyCommand.cpp src/tools/ncc/CMakeLists.txt tests/verification tools/verification_audit.py tools/verification_census.py tools/verification_differential.py tools/verification_pilot.py tools/verification_report.py tools/verification_samples.py tools/verify_counterexample.py tools/verify_impact.py tools/verify_preview.py tools/verify_project.py tests/test_compiler/test_library_index.cpp tests/test_langservice/test_symbol_index.cpp
git add src/compiler/verification include/nlang/compiler src/tools/ncc tests/verification tools tests/test_compiler/test_library_index.cpp tests/test_langservice/test_symbol_index.cpp
```
Expected: `git status --short`里这些路径不再以`UU`出现；`tests/verification/test_goals.cpp`现在等于master版本（其中没有`Select`断言）。

- [ ] **Step 3: 记录剩余冲突数**

```powershell
git diff --name-only --diff-filter=U
```
Expected: 剩余约33个文件，全部属于负下标VM、NativeHost/embed/VM、版本与手册三类。

### Task 3: 负下标VM入口整取master

**Files:**
- Modify（整取master）：`src/compiler/builder/ExprResolverSubscript.cpp`、`src/vm/IntrinsicsContainer.cpp`、`src/vm/VmExecutorOpsArrayN.cpp`、`src/vm/VmExecutorOpsRef.cpp`、`src/vm/VmExecutorOpsSlice.cpp`、`src/vm/VmExecutorOpsStrings.cpp`、`tests/e2e/families/18-list-dict.txt`、`tests/e2e/families/52-dict-key-gate.txt`、`tests/e2e/families/61-struct-enum-stubs.txt`、`tests/e2e/families/68-references.txt`、`tests/e2e/slice_mixed_negative_axis.n`、`tests/e2e/string_empty_byte_throws.n`、`tests/e2e/tensor_compound_mixed_negative.n`

**Interfaces:**
- Produces: 换行语义唯一实现（master `WrapSubscriptIndex`）；family清单与master一致。

- [ ] **Step 1: 整取并暂存**

```powershell
git checkout --theirs -- src/compiler/builder/ExprResolverSubscript.cpp src/vm/IntrinsicsContainer.cpp src/vm/VmExecutorOpsArrayN.cpp src/vm/VmExecutorOpsRef.cpp src/vm/VmExecutorOpsSlice.cpp src/vm/VmExecutorOpsStrings.cpp tests/e2e/families tests/e2e/slice_mixed_negative_axis.n tests/e2e/string_empty_byte_throws.n tests/e2e/tensor_compound_mixed_negative.n
git add src/compiler/builder/ExprResolverSubscript.cpp src/vm/IntrinsicsContainer.cpp src/vm/VmExecutorOpsArrayN.cpp src/vm/VmExecutorOpsRef.cpp src/vm/VmExecutorOpsSlice.cpp src/vm/VmExecutorOpsStrings.cpp tests/e2e/families tests/e2e
```

- [ ] **Step 2: 删除dev移植遗留的重复用例与`Select`模型**

```powershell
git status --short tests/e2e | Select-String "negative"
```
对master已存在同名文件（`array_negative_index_throws.n`、`array_negative_underlow_throws.n`、`array_negative_wrap.n`、`compound_rhs_negative.n`、`list_get_set_negative.n`、`list_negative_index_throws.n`）保留master内容；dev侧多出的副本用`git rm`删除。

- [ ] **Step 3: 确认冲突只剩双改文件与文档**

```powershell
git diff --name-only --diff-filter=U
```
Expected: 只剩`include/nlang/vm/NativeHost.h`、`include/nlang/embed/NLang.h`、`src/embed/*`、`src/vm/VmExecutor*`、`src/vm/VmSchedulerDomain.cpp`、`stdlib/net.n`、`tests/test_vm/test_nculoader.cpp`、以及CHANGELOG/VERSION/roadmap/manual类。

### Task 4: 双改文件按“master为底、重放dev”整合

**Files:**
- Modify: `include/nlang/vm/NativeHost.h`、`include/nlang/embed/NLang.h`、`src/embed/InterpreterImpl.cpp`（及dev新增的`InterpreterTranslated.cpp`若master没有）、`src/embed/CMakeLists.txt`、`src/vm/VmExecutor.h`、`src/vm/VmExecutorBlockingNative.cpp`、`src/vm/VmExecutorNativeCallbacks.cpp`、`src/vm/VmSchedulerDomain.cpp`、`stdlib/net.n`、`tests/test_vm/test_nculoader.cpp`

**Interfaces:**
- Consumes: Task 2/3的权威面。
- Produces: 已解决冲突的源码树；`parkForIo`返回2、`Cancelled`/`ExceptionGroup`/`asyncTrace`宿主面、域收口回调、停泊取消全部保留。

- [ ] **Step 1: 每个文件以master为底**

```powershell
git checkout --theirs -- include/nlang/vm/NativeHost.h include/nlang/embed/NLang.h src/embed src/vm/VmExecutor.h src/vm/VmExecutorBlockingNative.cpp src/vm/VmExecutorNativeCallbacks.cpp src/vm/VmSchedulerDomain.cpp stdlib/net.n tests/test_vm/test_nculoader.cpp
```

- [ ] **Step 2: 重放dev的`parkForIo`返回2契约**

在`NativeHost.h`的`parkForIo`声明注释中加入dev原文：“returns 1 when the caller must re-check, 0 when no park was needed, or 2 when the waiter was cancelled”；并把`NLANG_HOST_ABI_VERSION`改为`18u`（Task 5统一改数值前先保持master的17）。

- [ ] **Step 3: 重放dev宿主异常面**

```powershell
git show ae094d13:include/nlang/embed/NLang.h > temp/nlang_head_dev.h
git diff ae094d13~54 ae094d13 -- include/nlang/embed/NLang.h
```
按diff把`Cancelled`、`ExceptionGroup`、`Exception::asyncTrace()`、`Cancelled::asyncTrace()`及其`friend`声明补回`NLang.h`；把`InterpreterImpl.cpp`里`TranslateNLangThrow`的async/group分支补回（dev已拆到`InterpreterTranslated.cpp`，若master的CMake未列该文件则补一行`InterpreterTranslated.cpp`）。

- [ ] **Step 4: 重放dev的停泊取消与域收口**

```powershell
git diff e1273ab7 ae094d13 -- src/vm/VmExecutorBlockingNative.cpp src/vm/VmExecutorNativeCallbacks.cpp src/vm/VmSchedulerDomain.cpp src/vm/VmExecutor.h > temp/dev_vm_hooks.diff
```
按该diff逐处把`DeliverBlockingNativeCancel`、`OnDomainAdopt`回调、`spawnSite/awaitSite`字段与`NoteDomainAsync`/`DecideFinishedDomain`调用补到master基底上；每处保留`//v0.17.x`注释。

- [ ] **Step 5: 解决`stdlib/net.n`与`test_nculoader.cpp`**

两文件按master内容为准；dev侧在`net.n`的parkForIo返回2处理若master没有，按Step 2的契约补回对应分支。

- [ ] **Step 6: 暂存并确认无冲突标记**

```powershell
git add include/nlang/vm/NativeHost.h include/nlang/embed src/embed src/vm stdlib/net.n tests/test_vm/test_nculoader.cpp
git grep -n "<<<<<<<\|>>>>>>>" -- src include stdlib tests build-dev 2>$null
```
Expected: 无输出。

### Task 5: 接口编号与格式常量

**Files:**
- Modify: `include/nlang/vm/NativeHost.h`、`include/nlang/core/CompiledModule.h`

**Interfaces:**
- Produces: `NLANG_HOST_ABI_VERSION == 18u`，`NCU_FORMAT_MINOR == 38`。

- [ ] **Step 1: 改ABI号并写明来源**

`NativeHost.h`：`#define NLANG_HOST_ABI_VERSION 18u`，注释记“14–17 device line; 18 adds parkForIo return 2 (cancelled)”。

- [ ] **Step 2: 改NCU minor并写明两项增量**

`CompiledModule.h`：`inline constexpr uint16_t NCU_FORMAT_MINOR = 38;`，注释记“37: Throwable/Cancelled class model (dev) + per-function contract summary block (master); 38 unifies both”。

- [ ] **Step 3: 静态确认**

```powershell
rg -n "NLANG_HOST_ABI_VERSION|NCU_FORMAT_MINOR" include/nlang/vm/NativeHost.h include/nlang/core/CompiledModule.h | Select-Object -First 4
```
Expected: 只有18与38两处定义。

### Task 6: 合并树编译与结构守卫

**Files:** 无新增；修复编译错误。

**Interfaces:**
- Consumes: Task 4/5。
- Produces: 三棵树可构建。

- [ ] **Step 1: 配置并构建Debug**

```powershell
cmake --build build-dev --config Debug -j 12 2>&1 | Tee-Object temp\merge_build.log | Select-String -Pattern "error C|error LNK" | Select-Object -First 20
```
Expected: 无`error C`/`error LNK`；有错则按报错逐个修复后重跑本步。

- [ ] **Step 2: 源文件守卫**

```powershell
ctest --test-dir build-dev -C Debug -R "source_size" --output-on-failure
```
Expected: PASS；超限则按既有拆分模式拆文件。

- [ ] **Step 3: 重建工具（force relink，避免stale检查）**

```powershell
Remove-Item build-dev\src\tools\ncc\Debug\ncc.exe,build-dev\src\tools\nvm\Debug\nvm.exe,build-dev\src\tools\ndb\Debug\ndb.exe -Force -ErrorAction SilentlyContinue
cmake --build build-dev --config Debug -j 12 2>&1 | Select-Object -Last 3
```

### Task 7: 重复用例与验证器断言去重

**Files:**
- Modify: `tests/verification/test_goals.cpp`（取master版，删`Select`相关断言）、`tests/e2e/families/*`、`tests/e2e/*negative*`

**Interfaces:**
- Produces: 每项行为只有一份用例。

- [ ] **Step 1: 全库搜残留**

```powershell
rg -n "Select" src/compiler/verification include/nlang/compiler tests/verification | Select-Object -First 20
rg -n "negativeIndex" tests/verification tests/e2e/families
```
Expected: 无`Select`命中；`negativeIndex`只在master的用例中出现一次。

- [ ] **Step 2: 跑验证器测试**

```powershell
ctest --test-dir build-dev -C Debug -R "verification" --output-on-failure
```
Expected: 全部PASS。

### Task 8: 版本、变更记录、路线图与手册收口

**Files:**
- Modify: `VERSION`、`CHANGELOG.md`、`CHANGELOG.zh-CN.md`、`docs/roadmap.md`、`docs/dev/exception_improvements_017x_roadmap.md`、`docs/user_manual/{zh,en}/specification/index.md`、`docs/user_manual/SYNC_BASELINE`、`docs/dev/verification/README.md`（补负下标链接）

**Interfaces:**
- Produces: 版本落款一致，路线图顺延。

- [ ] **Step 1: 解CHANGELOG冲突**

两边条目全保留：0.17.6 → 0.17.5…0.17.1 → 0.16.35…0.16.27。0.17.6条目写：“Merged the master line: verification batches v0.16.31–v0.16.35 (resident solver, contract summaries, default sweep, AI review, expressiveness), npkg and stdlib cleanup v0.16.25–v0.16.30, tensor device line (host ABI 14–17), net fixes and gate automation. Host ABI is 18 and NCU format 2.38; artifacts of older builds are refused.”中文同义。

- [ ] **Step 2: VERSION与索引落款**

```powershell
Set-Content VERSION "0.17.6"
```
把中英规范索引的“0.17.5/0.16.35”改为`0.17.6`。

- [ ] **Step 3: 路线图**

0.17.x表加“v0.17.6 已交付：master并入”；0.17.7起各行顺延一位；合并记录表加第八次行；“合并后的基线”改为NCU 2.37+契约摘要 → 合并树2.38、宿主ABI 18。`exception_improvements_017x_roadmap.md`版本表同样顺延。

- [ ] **Step 4: 手册**

手工合并`docs/user_manual/**`剩余冲突：负下标、验证、ncc取master文本；`asyncBacktrace`/`Async cause:`/停泊取消/任务域段落保留dev文本；`docs/dev/verification/README.md`补一行`negative_index_verification.md`链接。

- [ ] **Step 5: 文档片段检查**

```powershell
ctest --test-dir build-dev -C Debug -R "docs" --output-on-failure
```
Expected: PASS（114+页片段检查）。

### Task 9: 门禁与合并提交

**Files:** 无新增。

- [ ] **Step 1: 全量Debug ctest**

```powershell
ctest --test-dir build-dev -C Debug -j 8 --output-on-failure 2>&1 | Tee-Object temp\merge_ctest.log | Select-Object -Last 6
```
Expected: `100% tests passed`。

- [ ] **Step 2: 全量Debug e2e**

```powershell
& 'D:\dev\miniconda3\envs\py313\python.exe' tests/e2e/run_e2e_tests.py build-dev\src\tools\ncc\Debug\ncc.exe build-dev\src\tools\nvm\Debug\nvm.exe build-dev\src\tools\ndb\Debug\ndb.exe 2>&1 | Select-Object -Last 4
```
Expected: `0 failed`。

- [ ] **Step 3: ASan三族**

```powershell
cmake --build build-asan --config Debug -j 12
ctest --test-dir build-asan -C Debug -R "exception|concurrency|verification|threads" --output-on-failure 2>&1 | Select-Object -Last 5
```
Expected: 全PASS。

- [ ] **Step 4: IDE树**

```powershell
cmake --build build-ide --config Debug -j 12
ctest --test-dir build-ide -C Debug --output-on-failure 2>&1 | Select-Object -Last 5
```
Expected: 全PASS。

- [ ] **Step 5: 手册漂移**

```powershell
& 'D:\dev\miniconda3\envs\py313\python.exe' tools/manual_sync_check.py
```
Expected: 逐条判定后漂移清零；随后`--update`并提交baseline。

- [ ] **Step 6: 合并提交**

```powershell
git add -A
git status --short | Select-Object -First 20
git commit -m "merge: master line into dev for v0.17.6

Host ABI 18 (device line 14-17 plus parkForIo cancellation), NCU 2.38
(Throwable model plus contract summaries). Verification, tensor device,
npkg and gate automation come from master; the exception/concurrency line
and negative-subscript unification of dev are preserved."
```
Expected: 合并提交落成，`git log --oneline -1`显示该消息。

- [ ] **Step 7: 标注tag并推送（用户已确认版本号与流程）**

```powershell
git tag -a v0.17.6 -m "v0.17.6: merge the master line into dev"
git push origin dev
git push origin v0.17.6
```
