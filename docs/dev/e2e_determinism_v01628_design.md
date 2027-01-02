/*---
    e2e_determinism_v01628_design.md — v0.16.28 概要设计：
    端到端测试的确定性与分片（roadmap 版本一览 :183 登记条目；
    递延表 :207 :208 :209 :210 四行随本版销账；:206 的 ping
    等待方式行不在本版范围）
    状态：已按自主开发流程评审自洽（2026-12-28；依据用户裁定
    「按你的提议登记v0.16.28的roadmap。当前版本完成后，按自主
    开发流程开发」，先设计后实现，不交互）
-----------------------------------------------------------------------------*/

# v0.16.28 端到端测试的确定性与分片 概要设计

基准：master `98c73592`（v0.16.28 登记树，未推送）。四项登记见
roadmap「还没有做完的事」；本设计按用户批准的提议范围逐项定形。

## 一、背景与范围

四条递延行同属测试机制自身的债务，互相成全：

| # | 递延行 | 现状 | 本版处置 |
| --- | --- | --- | --- |
| A | :209 分片执行（v0.13.9） | `tools/e2e_shard.py` 已具备 run/ab 两模式；转正规则（一次 A/B 通过方可设默认）写在工具自述里，从未在固定提交上执行过 | A/B 落证据，通过后转正为默认跑法 |
| B | :208 `stdlib_net_ping_stress` 断言依赖时间（v0.13.6） | 断言是墙钟签名 `total>2000 && maxRtt<500`，前提「原生确定性观测手段」未造 | 原生增 missed-wake 观测，断言改写到事件计数上 |
| C | :207 net e2e 在 Linux 运行并接入验证检查（v0.13.6） | v0.16.26 已交付 CI 腿（全语料 Linux 真跑 2882/0），行未销账 | 凭证据审计销账，行文本改已解决 |
| D | :210 工具自测登记（v0.13.9） | 三份已登记（tests/CMakeLists.txt:4456-4466），仅剩 `check_source_size_test.py` | 补最后一份登记，同笔删行 |

非目标：ASan 面不引入分片（已有 `NLANG_ASAN_E2E_JOBS` 隔离
worker 协议，语义是隔离不是并行提速）；`--record-out` 采样保持
串行（运行器自述明文）；`e2e_runner_timing_gate` 的三项 ping
豁免（roadmap :219 长期豁免，2026-11-26 裁定不解冻）不受本版
影响；被替换异常列表、ping 平台等待方式等其余递延行不动。

## 二、项A：分片 A/B 与默认转正

### 2.1 机制现状与判据

`e2e_shard.py` 的 ab 模式在同提交上跑一次串行全量＋一次分片
全量，按逐条 verdict SET 判等（`ab_compare`）。判等的正当性
来自既定裁定：e2e 断言时间无关，所以 SET 等价即裁决等价。这
条转正规则（「shards become a T1 default only after one such
A/B passes on a fixed commit」）是工具自述里写好的，本版只是
第一次真正执行它。

### 2.2 证据与转正落点

A/B 各面一次，落在验收树（Windows `E:/cases/nlang/master/
build-master`、WSL `/opt/nlang/master/build-dbg`，同 commit
同工具）：

| 面 | K | 理由 |
| --- | --- | --- |
| Windows 验收 | 8 | 验收机资源充裕，取提速上限的保守值 |
| WSL dbg | 4 | CI runner（ubuntu-latest，4 vCPU）同形，等价预演 |

通过判据：ab 模式自身判定（verdict sets 完全一致）。任何不一致
按系统化调试定位（分片器、scratch 隔离或语料自身的顺序敏感缺陷
——三者都是真实缺陷，逐个修复后重跑 A/B，不得放宽判等）。

转正前置（工具自身，先于 A/B 落）：`e2e_shard.py` 的
`--manifest` 收缺省值。缺省＝运行器的完整默认游程（两遍：
families 名序拼接为主清单，examples 遍随行；只取 families 会
静默丢掉 examples 这一腿）。examples 副本以
`examples_manifest.txt` 命名落工作目录，运行器按该 basename 认
scope，源目录、隔离与计价都与在册遍同形。判词按（scope, name）
记键：`class_basic` 在两份语料同名且期望不同，裸名集合会塌缩
两个判词。增可选 `--config` 透传，前门成为一条命令；自测
补对应用例。

转正落点（A/B 通过后同笔改）：
1. `.github/workflows/linux_ci.yml` 的 E2E 步（:61-69）改走
   `e2e_shard.py run --shards 4`，日志聚合行仍可读；
2. `tools/wsl_linux_check.sh` 的 e2e 腿（:81-86）同形改走分片
   前门；
3. 本地验收跑法自此以分片为默认（serial 全量保留给
   `--record-out` 采样与 A/B 自身）。

首个在线 CI 实跑仍在推送后（如实注明，不预支）。

## 三、项B：ping_stress 的确定性观测

### 3.1 墙钟断言的两个毛病

现断言（`tests/e2e/stdlib_net_ping_stress.n:46`）：`total > 2000
&& maxRtt < 500` 报 lost wakeup。第一，判定被调度噪声污染——
ASan 放慢或系统负载都会移动 total，这正是递延行「断言依赖时间」
的指控本体。第二，它观测的是签名不是事件：lost wakeup 的事件
定义是「等待者的 park 到期，而它等的记录早已 done」（worker 在
echo 时刻戳了 rtt，等待者却睡满了 deadline）。

### 3.2 观测手段（原生新增）

事件本体在原生侧可直接计数：`NetPing` 的等待环
（`src/native/net/net_icmp.cpp:206-251`）每轮「park 返回后锁内
查记录」——若 park 是到期返回（而非被字节唤醒）且记录已 done，
即为一次 missed wake，与负载无关地精确刻画该事件。`NetExecState`
增一处进程内计数器；暴露面为 `stdlib/net.n` 诊断函数：

```text
native int _pingWakeOverruns();   // 诊断计数，健康运行恒 0
int pingWakeOverruns();           // net 模块公共访问器
```

契约已实核定形（NativeHost.h:381-401 与 VmSchedulerIo.cpp 的
HarvestIoEvents）：`parkForIo` 返回 0＝首次进入（VM 挂起本上下
文）、1＝唤醒后重入，重入不区分「到期」与「被字节唤醒」；就绪
收割按 fd 广播——被广播唤醒却在 drain 竞争中输掉字节的等待者
只晚微秒级，不是本事件。故判别子为：本轮 drain 未见字节 ∧ 锁
内 done ∧（无 deadline 或 now≥deadline——睡满 deadline 才是
事件）。判别子做进纯函数 `PingWakeWasMissed`，真值表单测钉死
（test_net_jobs.cpp 追加一节）。

### 3.3 断言改写

```
rtt < 0            → 失败（保留，ping 本身失败的判定）
maxRtt >= 500      → E2E_SKIP_EXIT=90 显式跳过（机器不健康，
                     事件计数无从解读——运行器既有哨兵语义）
健康前提下          → 断言 net.pingWakeOverruns() == 0
墙钟 total 判定      → 删除
```

灵敏度不降反升：事件集与墙钟签名等价（被偷走的 ack 代价同样是
睡满 deadline——`kIcmpEchoSliceMs=5000` 大于本测的 4000ms
deadline，M9 的 slice 保护在此形下封顶即 deadline，见
net_jobs.h:49-57 的自述），但判定面不再有墙钟阈值。测试期望
出口与清单行不变（仍为 0）。

### 3.4 表面连带

`net.n` 公共函数新增 → stdlib 符号 pin 随版更新；手册 net 参考页
补一行诊断函数说明（成对文档约定）。NCU/ABI 不动（计数器在
NetExecState 进程内，无跨边界形状）。

## 四、项C：net e2e Linux 行审计销账

证据链三段：v0.16.26 交付时 roadmap P2 条目已登记「e2e语料在
Linux真跑（2882通过0失败）」——families 清单就是 net 行的载体，
全语料通过即含全部 net 行；CI 腿自 Task 7 起 `ctest` 无过滤且装
z3（linux_ci.yml:38），verification_* 检查在 Linux 在场；本版
WSL dbg 的 A/B 串行腿在同一棵 Linux 树上复证全语料。三段合账，
行文本改「已由 v0.16.26 解决（2026-12-28 凭证据销账）」一句话
收口（篇幅裁定）。首个在线 CI 实跑待推送，如实注明。

## 五、项D：check_source_size_test.py 登记

模式照抄 :4456 块三份同类（`Python3_FOUND` 门、
`PROJECT_SOURCE_DIR` 绝对路径、`WORKING_DIRECTORY` 落工具目录），
ctest 名 `source_size_guard_selftest`（与自测的 GATE 判定行
`GATE source_size_guard_selftest: PASS` 一致）。自测本体零改动。
同笔删 roadmap :210 行（「三份已登记、仅剩一份」的事实修正已随
`98c73592` 落账，行随登记消失）。

## 六、整体验证与收尾

1. **Windows**：重配后全量 ctest（226＋项D 新登记 1＝227）；
   分片 A/B（K=8）一次通过；e2e 底线随 A/B 记录：串行腿分两遍
   （主清单＋examples 遍），合计仍 2885/0/1 格局不破。
2. **WSL dbg**：同形全量＋A/B（K=4，CI 等价预演）。
3. **WSL asan**：全量零失败（ping_stress 确定性断言在 asan 面
   同样成立，负载免疫正是本项收益的验收面）。
4. **CI yaml**：E2E 步改分片随版落树；在线实跑推送后。
5. **文档**：CHANGELOG 双语扩展 [0.16.28]；手册 net 页＋stdlib
   pin；roadmap 四行销账；每笔 docs 提交后按配方 SYNC_BASELINE
   刷新；v0.16.21-24 验证行不动。

## 七、提交边界与纪律

全部落 `E:/cases/nlang/master`（目录规范化后的新路径）；
CRLF/LF 与缩进先核对再编辑；WSL 树经 `git fetch origin && git
reset --hard origin/master` 对齐（其 origin 是 dev 树引用，改名
不影响）；术语 GitHub Actions；不推送（仅用户示意时）。
