/*---
    e2e_determinism_v01628_plan.md — v0.16.28 端到端测试的确定性与分片
    实施计划（依据 docs/dev/e2e_determinism_v01628_design.md）
    执行方式：superpowers:executing-plans 内联执行（自主模式）
    账本：F:\temp\sdd_e2e_determinism_v01628\progress.md
-----------------------------------------------------------------------------*/

# v0.16.28 端到端测试的确定性与分片 实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans
> to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax.

**Goal:** 把 e2e 的裁决从墙钟与机器负载上解耦并转正分片默认跑法：
e2e_shard.py 前门收口后双面 A/B 落证据，GitHub Actions 与 WSL 检查
脚本改走分片；ping_stress 断言改凭原生 missed-wake 计数
（net.pingWakeOverruns）；最后一分工具自测登记入 ctest；net e2e
Linux 行凭 v0.16.26 证据审计销账。

**Architecture:** 项B 是观测面改造（判别子纯函数＋NetExecState 计数器
＋原生暴露），判别子的 deadline 臂把广播输 drain 竞争者排除在外
（设计 §3.2 已实核 parkForIo 0/1 与 HarvestIoEvents 广播契约）；项A
是证据驱动的转正（A/B 先行、落点后置）；项C/D 是登记与销账。全部
以三面全量门禁加 e2e 底线验收。

**Tech Stack:** C++17/MSVC+Ninja+GCC13、CMake、pytest、NLang e2e
运行器与分片器、GitHub Actions（ubuntu-latest）。

**Spec:** docs/dev/e2e_determinism_v01628_design.md

## Global Constraints

- 全部落 `E:\cases\nlang\master`（分支 master，目录规范化后的新路径）；
  不推送；不并 dev；不加 macOS 腿；手册验证行槽位 v0.16.21–24 不动。
- Windows ctest 必须 `-C Debug`；项D 登记后计数 226→227。
- e2e 底线：2885 过 / 0 挂 / 1 豁免（Windows，`--config=Debug`，随
  A/B 串行腿记录）。
- WSL 面：Ubuntu-24.04，源树 /opt/nlang/master，经
  `git fetch origin && git reset --hard origin/master` 对齐（origin 指
  dev 树引用，目录改名不影响）；build-dbg 与 build-asan 两棵构建树；
  Windows 路径传入 wsl 命令加 `MSYS_NO_PATHCONV=1`；多行 wsl bash -c
  会被吃掉变量——一律走 `wsl python3 -I` 桥脚本。
- Python 调用纪律：`python` 是 WindowsApps 存根（exit 49）；`conda
  run -n py313` 控制台模式在 GBK 控制台上崩 ECHO——统一用
  `C:/Users/dliting/.conda/envs/py313/python.exe -I` 前台直跑加
  `PYTHONIOENCODING=utf-8`；WSL 侧 `python3 -I`。
- 编辑纪律：仓库文件 CRLF、缩进先核对字节（Read 分不清 Tab 与 4
  空格），锚定编辑用 python 脚本带 assert，不用 sed -i。LF-native
  文件：`.github/workflows/linux_ci.yml`、`tools/wsl_linux_check.sh`、
  `docs/dev/e2e_determinism_v01628_*.md`。
- source_size_guard：文件 500 行／函数 50 行上限，零豁免；改完文件
  自查行数。
- 账本先行：`F:\temp\sdd_e2e_determinism_v01628\progress.md` 首行
  `# SDD ledger — plan: docs/dev/e2e_determinism_v01628_plan.md`，每
  任务完成即记（提交同消息），压缩后凭账本与 git log 续作。
- 超过 10 分钟的跑批（全量 ctest、e2e、A/B）一律后台任务执行，等
  完成通知，不轮询。
- 标准术语：GitHub Actions（不写 GHA）。
- e2e_runner_timing_gate 的三项 ping 豁免（roadmap :219 长期豁免）
  不动；ASan 面不引入分片；`--record-out` 采样保持串行。

## Review Focus

1. **广播输 drain 竞争者**：就绪收割按 fd 广播，被广播唤醒却输掉
   字节竞争的等待者只晚微秒级、此刻 now < deadline——不得计数。判别
   子真值表钉死（Task 2 步骤 1）；接线必须用本轮 drain 的返回值，
   不得缓存上一轮标志。
2. **重入领养路径**：parkForIo 挂起后原生从首行重入、FindOwn 领回
   在飞 job——missed-wake 的典型发现点正是重入首轮的 done 分支。无单
   测试驱动 NetPing 本体；评审须确认 drain→lock→classify 顺序与
   「重入首轮同样分类」成立（Task 2 步骤 4）。
3. **哨兵 90 臂**：maxRtt≥500 的出口必须字面 `return 90`，清单行
   期望值仍 0（run_e2e_tests.py `_skip_sentinel` 把
   actual=90∧expected≠90 判 SKIP）。测试无法确定性强制 90——评审
   确认字面量与清单行未动（Task 3 步骤 3）。
4. **无 deadline 形态**：`ping(host, 0)` 的滚动 slice park 无绝对
   锚，判别子在该臂粗计（drain 空即计）；无测试覆盖该臂——计数器
   注释必须带「诊断专用、勿在其上设断言」告示（Task 2 步骤 3）。
5. **Pin 算术**：net 包新增两个自由函数（公共 `pingWakeOverruns` ＋
   原生 `_pingWakeOverruns`）：kStdlibSymbolPin 628→**630**（不是
   629），两份索引测试同改，包注释 net 18→20（Task 3 步骤 1-2）。

---

### Task 1: e2e_shard.py 前门收口

**Files:**
- Modify: `tools/e2e_shard.py`（CRLF）——新增 `default_manifest_text`/
  `tool_argv`/`resolve_manifest`，argparse 收 `--manifest` 缺省与
  `--config`，cmd_run/cmd_ab 改用；头部 Usage 块同步。
- Test: `tools/e2e_shard_test.py`（CRLF）——追加两用例。

**Interfaces:**
- Produces: `default_manifest_text(families_dir=None) -> str`（名序
  拼接 families/*.txt）；`tool_argv(args) -> list[str]`；CLI：
  `--manifest`（可缺省）、`--config`（可选透传）。Task 5/6/7 的
  命令依赖此形状。

- [ ] **步骤 1：先写失败用例**

`tools/e2e_shard_test.py` 的 import 行改为：

```python
from e2e_shard import (parse_manifest, shard_rows, write_shards,
                       parse_runner_output, ab_compare,
                       default_manifest_text, tool_argv)
```

在 `test_ab_compare` 之后追加（沿用 check/GATE 协议）：

```python
def test_default_manifest_text():
    import tempfile
    with tempfile.TemporaryDirectory() as tmp:
        (Path(tmp) / "02-b.txt").write_text("b1\nb2\n", encoding="utf-8")
        (Path(tmp) / "01-a.txt").write_text("# comment\na1\n", encoding="utf-8")
        (Path(tmp) / "skip.n").write_text("nope\n", encoding="utf-8")
        rows = parse_manifest(default_manifest_text(tmp))
        check(rows == ["a1", "b1", "b2"],
              "default manifest: name-sorted concat only, got %r" % rows)


class _Args:
    def __init__(self, ncc, nvm, ndb=None, config=None):
        self.ncc, self.nvm, self.ndb, self.config = ncc, nvm, ndb, config


def test_tool_argv():
    check(tool_argv(_Args("n", "v")) == ["n", "v"],
          "argv: bare shape is tools only, got %r"
          % tool_argv(_Args("n", "v")))
    check(tool_argv(_Args("n", "v", ndb="d")) == ["n", "v", "d"],
          "argv: ndb appends, got %r" % tool_argv(_Args("n", "v", ndb="d")))
    check(tool_argv(_Args("n", "v", ndb="d", config="Debug")) ==
          ["n", "v", "d", "--config=Debug"],
          "argv: config rides last, got %r"
          % tool_argv(_Args("n", "v", ndb="d", config="Debug")))
```

`main()` 调用表追加 `test_default_manifest_text()` 与
`test_tool_argv()`（放在 `test_ab_compare()` 之后）。

- [ ] **步骤 2：跑自测见红**

```
PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I tools/e2e_shard_test.py
```
Expected: FAIL——`ImportError: cannot import name 'default_manifest_text'`，
GATE 行 FAIL，退出码 1。

- [ ] **步骤 3：实现**

`tools/e2e_shard.py`：`RUNNER` 定义之后加：

```python
FAMILIES_DIR = RUNNER.parent / "families"


def default_manifest_text(families_dir=None):
    """The runner's main manifest is its physical files — the families
    directory's name-sorted bundle (run_e2e_tests.py's
    _manifest_configs) — read as the concatenation. The default
    materializes that same shape so the front door is one command."""
    d = Path(families_dir) if families_dir else FAMILIES_DIR
    return "".join(p.read_text(encoding="utf-8")
                   for p in sorted(d.glob("*.txt")))


def tool_argv(args):
    """The runner prefix: tools first, optional --config last."""
    out = [args.ncc, args.nvm]
    if args.ndb:
        out.append(args.ndb)
    if args.config:
        out.append("--config=" + args.config)
    return out


def resolve_manifest(args, work_dir):
    """--manifest wins; absent it defaults to the families bundle,
    materialized into the work dir (both modes need a file path: the
    serial leg and the shard writes)."""
    if args.manifest:
        return Path(args.manifest)
    work_dir.mkdir(parents=True, exist_ok=True)
    path = work_dir / "manifest.txt"
    path.write_text(default_manifest_text(), encoding="utf-8")
    return path
```

`cmd_run` 开头改为：

```python
def cmd_run(args):
    work_dir = Path(args.work_dir)
    manifest = resolve_manifest(args, work_dir)
    rows = parse_manifest(manifest.read_text(encoding="utf-8"))
    paths = write_shards(rows, args.shards, work_dir)
    tool_args = tool_argv(args)
    results = []
    for path in paths:
```

`cmd_ab` 开头同形：

```python
def cmd_ab(args):
    """Serial full-suite run vs sharded run on the same commit and
    tools: verdict SETS must be equal (deterministic assertions)."""
    work_dir = Path(args.work_dir)
    manifest = resolve_manifest(args, work_dir)
    rows = parse_manifest(manifest.read_text(encoding="utf-8"))
    tool_args = tool_argv(args)
    serial_log = work_dir / "ab_serial.log"
    serial_rc = _run_one(tool_args, manifest, serial_log, args.timeout)
```

argparse 块（两处共享）改：

```python
        p.add_argument("--manifest", default=None,
                       help="e2e manifest to shard "
                            "(default: the families bundle)")
        p.add_argument("--ncc", required=True)
        p.add_argument("--nvm", required=True)
        p.add_argument("--ndb")
        p.add_argument("--config", default=None,
                       help="passed through to the runner (e.g. Debug)")
        p.add_argument("--shards", type=int, required=True)
        p.add_argument("--work-dir", required=True)
        p.add_argument("--timeout", type=int, default=None)
```

头部 Usage 块同步为：

```
#   python e2e_shard.py run --ncc NCC --nvm NVM [--ndb NDB] --shards K
#         --work-dir DIR [--manifest FILE] [--config CFG] [--timeout SEC]
```

- [ ] **步骤 4：跑自测见绿**

同步骤 2 命令。Expected: `GATE e2e_shard_selftest: PASS`，退出码 0。

- [ ] **步骤 5：提交**

```
git add tools/e2e_shard.py tools/e2e_shard_test.py
git commit -m "feat(tools): give e2e_shard a manifest default and a --config pass-through"
```

### Task 2: 项B 原生观测核心

**Files:**
- Modify: `src/native/net/net_jobs.h`（CRLF）——NetDrainPipe 改返
  字节数、新增 PingWakeWasMissed 声明。
- Modify: `src/native/net/net_jobs.cpp`（CRLF）——两定义。
- Modify: `src/native/net/net_state.h`（CRLF）——计数器成员。
- Modify: `src/native/net/net_icmp.cpp`（CRLF）——NetPing 接线、
  NetPingWakeOverruns 原生、注册行。
- Test: `tests/test_vm/test_net_jobs.cpp`（CRLF）——真值表用例。

**Interfaces:**
- Consumes: `NetExecState.m_mutex`（计数与读取都在锁内）、
  `ReturnInt`（net_icmp.cpp 既用）。
- Produces: `int NetDrainPipe(int)`（字节数）；`bool
  PingWakeWasMissed(bool wokeByBytes, long long deadline, long long
  nowMs)`；`NetExecState.m_pingWakeOverruns`（int，锁内）；原生
  `NetPingWakeOverruns` 注册为 `net._pingWakeOverruns`（Task 3 的
  stdlib 声明背靠它）。

- [ ] **步骤 1：先写真值表用例见红**

`tests/test_vm/test_net_jobs.cpp` 在 `TestReleasedFreesOnDone` 之后
追加：

```cpp
//v0.16.28 item B: the missed-wake classifier's truth table.
static void TestPingWakeWasMissed() {
    CHECK(!PingWakeWasMissed(true, 4000, 100),
          "classify: a byte-woken waiter is never a missed wake");
    CHECK(PingWakeWasMissed(false, 4000, 4000),
          "classify: drain-empty + done + at deadline counts");
    CHECK(PingWakeWasMissed(false, 4000, 5000),
          "classify: drain-empty + done past the deadline counts");
    CHECK(!PingWakeWasMissed(false, 4000, 3999),
          "classify: broadcast race loser (before deadline) is not counted");
    CHECK(PingWakeWasMissed(false, 0, 1234),
          "classify: deadline-free parks count coarsely (diagnostic arm)");
    CHECK(!PingWakeWasMissed(true, 0, 1234),
          "classify: byte-woken stays false with no deadline");
}
```

`main()` 在 `TestReleasedFreesOnDone();` 后追加
`TestPingWakeWasMissed();`。构建并运行：

```
cmake --build E:/cases/nlang/master/build-master --target test_net_jobs --config Debug
E:/cases/nlang/master/build-master/tests/Debug/test_net_jobs.exe
```
Expected: 编译失败——`'PingWakeWasMissed': identifier not found`（RED）。

- [ ] **步骤 2：实现判别子**

`src/native/net/net_jobs.h` 的 NetDrainPipe 声明块改为：

```cpp
//Drains the self-pipe read end until would-block (ack bytes are hints;
//the record under the mutex decides). Shared by the resolve wait
//(net_jobs.cpp) and the ping wait (net_icmp.cpp). Returns the number of
//bytes drained this round: the ping wait's missed-wake classifier reads
//it — zero says no ack byte reached this waiter.
int NetDrainPipe(int readFd);

//The missed-wake classifier for the ping wait (v0.16.28 item B): true
//when a waiter reached a done record with no ack byte this round and
//its park ran to the deadline (deadline<=0 parks roll on slices — no
//absolute anchor, so that arm counts coarsely; diagnostic only, no
//assertion rides on it).
bool PingWakeWasMissed(bool wokeByBytes, long long deadline, long long nowMs);
```

`src/native/net/net_jobs.cpp` 的 NetDrainPipe 定义改为：

```cpp
//Declared in net_jobs.h: shared by the resolve wait and the ping wait.
int NetDrainPipe(int readFd) {
    if (readFd < 0)
        return 0;
    uint8_t scratch[64];
    int total = 0;
    for (;;) {
        const int n = NetRecv(readFd, scratch, static_cast<int>(sizeof(scratch)));
        if (n <= 0)
            return total;   //would-block (or EOF: the pair is gone)
        total += n;
    }
}

//Declared in net_jobs.h: the missed-wake classifier for the ping wait.
//wokeByBytes is this round's drain result; a waiter that reaches a
//done record with no ack byte after its park ran to the deadline
//slept past the fill — the lost-wakeup event. The deadline arm keeps
//broadcast race losers out: the ready harvest wakes every context
//parked on the fd, and one that lost the byte race re-enters long
//before its deadline (VmSchedulerIo.cpp HarvestIoEvents).
bool PingWakeWasMissed(bool wokeByBytes, long long deadline, long long nowMs) {
    if (wokeByBytes)
        return false;
    return deadline <= 0 || nowMs >= deadline;
}
```

注意：`net_jobs.cpp:242` 的 resolve wait 调用 `NetDrainPipe(readFd);`
忽略返回值——形状不变，无需改。

- [ ] **步骤 3：计数器＋接线＋原生**

`src/native/net/net_state.h` 的 `m_connectInFlight` 成员之后、右花括号
之前加：

```cpp
    //Ping wait-loop missed wakes (v0.16.28 item B): incremented under
    //m_mutex when a waiter reached a done record whose ack byte never
    //reached it and its park ran to the deadline (PingWakeWasMissed).
    //Healthy runs hold 0; _pingWakeOverruns exposes the count.
    int m_pingWakeOverruns = 0;
```

`src/native/net/net_icmp.cpp` 的 NetPing 环（:214-222 区域）改两处：

```cpp
    for (;;) {
        if (submit) {
            submit = false;
            PingSubmitWork(h, st, jobId, host, deadline);
        }
        const bool wokeByBytes = NetDrainPipe(readFd) > 0;
        std::lock_guard<std::mutex> g(st->m_mutex);
        const NetJobRecord* rec = st->m_jobs.Lookup(jobId);
        if (rec && rec->done) {
            //v0.16.28 item B: no ack byte reached this waiter and the
            //park ran to the deadline — a lost wake (the classifier's
            //deadline arm keeps broadcast race losers out).
            if (PingWakeWasMissed(wokeByBytes, deadline, h->nowMs(h)))
                ++st->m_pingWakeOverruns;
            if (IcmpShouldResubmit(rec->err, deadline, h->nowMs(h))) {
```

NetPing 函数体结束之后、`//--- raw IcmpSocket ---` 之前加原生：

```cpp
//_pingWakeOverruns(): the ping wait-loop's missed-wake count
//(v0.16.28 item B) — 0 on a healthy run; >0 when some waiter slept to
//its deadline past a record the worker had already filled. The stress
//corpus asserts it stays 0.
int NetPingWakeOverruns(NativeHost* h, uint8_t* ret, const uint8_t*, int) {
    NetExecState* st = NetState(h);
    std::lock_guard<std::mutex> g(st->m_mutex);
    ReturnInt(ret, st->m_pingWakeOverruns);
}
```

注册块 `regBlocking(registry, "net", "_ping", &NetPing);` 之后加：

```cpp
    regBlocking(registry, "net", "_pingWakeOverruns", &NetPingWakeOverruns);
```

- [ ] **步骤 4：构建＋单测回归**

```
cmake --build E:/cases/nlang/master/build-master --target test_net_jobs test_net_adopt --config Debug
ctest --test-dir E:/cases/nlang/master/build-master -C Debug -R "net_jobs|net_adopt" --output-on-failure
```
Expected: 两测试 `ok` 退出 0（真值表六断言全过；ctest 代管 DLL
环境，不直跑 exe）。

- [ ] **步骤 5：提交**

```
git add src/native/net/net_jobs.h src/native/net/net_jobs.cpp src/native/net/net_state.h src/native/net/net_icmp.cpp tests/test_vm/test_net_jobs.cpp
git commit -m "feat(net): count missed park wakes in the ping wait loop"
```

### Task 3: 项B 表面（stdlib、pin、断言改写、手册）

**Files:**
- Modify: `stdlib/net.n`（CRLF）——原生声明＋公共访问器。
- Modify: `tests/test_compiler/test_library_index.cpp`（CRLF）——:38
  pin 与 net 包注释。
- Modify: `tests/test_langservice/test_symbol_index.cpp`（CRLF）——:32
  pin 与注释。
- Modify: `tests/e2e/stdlib_net_ping_stress.n`（CRLF）——断言改写。
- Modify: `docs/user_manual/en/specification/library/21-network/icmp.md`
  与 zh 对应页（均 CRLF）——新增小节。
- Modify: `docs/user_manual/SYNC_BASELINE`——随基线刷新（独立提交）。

**Interfaces:**
- Consumes: Task 2 的 `net._pingWakeOverruns` 原生注册。
- Produces: 公共函数 `net.pingWakeOverruns() -> int`（Task 5 的 A/B
  语料与 Task 8 的 CHANGELOG 依赖它）；两个 pin 测试改 628→630。

- [ ] **步骤 1：pin 先行见红**

`tests/test_compiler/test_library_index.cpp:38`：
`constexpr std::size_t kStdlibSymbolPin = 628;` → `= 630;`
`tests/test_langservice/test_symbol_index.cpp:32` 同改。
构建两个测试并运行：

```
cmake --build E:/cases/nlang/master/build-master --target test_builtin_surface_coverage test_library_index test_langservice --config Debug
```
（test_symbol_index.cpp 与 test_symbol_type_members.cpp 一同编入
`test_langservice` 目标。）
Expected: 两 pin 测试 FAIL——实际 628 ≠ 630（RED）。运行方式：
`ctest -C Debug -R "library_index|langservice"`。

- [ ] **步骤 2：e2e 断言改写先行见红**

`tests/e2e/stdlib_net_ping_stress.n` 全文替换为：

```n
import io;
import thread;
import net;

// v0.16.28 item B: the lost-wakeup event is now observed natively.
// The wait loop counts every waiter that reached a done record with
// no ack byte reaching it after its park ran to the deadline
// (net.pingWakeOverruns; the classifier's deadline arm keeps
// broadcast race losers out — a waiter that lost the byte race is
// only microseconds late and re-enters before its deadline). The old
// wall-clock signature (small rtts with a large total) was
// load-sensitive: ASan slowdown or system load moved it without any
// lost wake, and a real lost wake could hide behind inflated rtts.

class Pinger {
    public int rtt = -1;
    public void run() { rtt = net.ping("127.0.0.1", 4000); }
}

int main() {
    Pinger[] ps = Pinger[16];
    Thread[] ts = Thread[16];
    for (int i = 0; i < 16; i = i + 1) {
        ps[i] = Pinger();
        ts[i] = thread.spawn(ps[i].run);
    }
    for (int i = 0; i < 16; i = i + 1) { thread.join(ts[i]); }
    int maxRtt = 0;
    for (int i = 0; i < 16; i = i + 1) {
        if (ps[i].rtt < 0) {                     //ping failed outright
            io.eprint("ping failed: rtt=" + ps[i].rtt.toString());
            return 1;
        }
        if (ps[i].rtt > maxRtt) { maxRtt = ps[i].rtt; }
    }
    // The counter is only readable on a machine where the loopback
    // echoes answer inside their budget: inflated rtts say the box is
    // unhealthy, and the runner's SKIP sentinel (exit 90) reports that
    // without failing the corpus.
    if (maxRtt >= 500) {
        io.eprint("machine not healthy: maxrtt=" + maxRtt.toString());
        return 90;
    }
    int overruns = net.pingWakeOverruns();
    if (overruns != 0) {
        io.eprint("lost wakeup: overruns=" + overruns.toString());
        return 2;
    }
    io.print("ok");
    return 0;
}
```

清单行不动（期望出口仍 0；90 走 `_skip_sentinel` 的 SKIP）。
构建标准库包并单跑该语料（临时单行清单，行取自
families/64-static-members.txt:113）：

```
cmake --build E:/cases/nlang/master/build-master --target nlang_stdlib_package --config Debug
printf 'stdlib_net_ping_stress 0 ok\n' > F:/temp/ping_row.txt
NLANG_E2E_MANIFEST=F:/temp/ping_row.txt PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I tests/e2e/run_e2e_tests.py E:/cases/nlang/master/build-master/src/tools/ncc/Debug/ncc.exe E:/cases/nlang/master/build-master/src/tools/nvm/Debug/nvm.exe E:/cases/nlang/master/build-master/src/tools/ndb/Debug/ndb.exe --config=Debug --timeout=120
```
Expected: RED——`net.pingWakeOverruns` 不存在，ncc 编译错误，
该行 FAIL，运行器退出非零。

- [ ] **步骤 3：stdlib 表面落树**

`stdlib/net.n` 的 `_icmp` 声明区，`native int _ping(string host, long
deadlineMs);` 之后加一行：

```n
native int _pingWakeOverruns();
```

`int ping(...)` 函数结束之后、`// Raw ICMP socket:` 注释之前加：

```n
// The ping wait-loop's missed-wake count: 0 when every waiter's ack
// byte reached it — a healthy run; >0 when some waiter slept to its
// deadline past a record the worker had already filled.
int pingWakeOverruns() {
    return _pingWakeOverruns();
}
```

重跑步骤 1 的两个 pin 测试。Expected: 两测试 PASS（630）。

同笔改两份索引测试的包注释块：`net 18 (the script ping` 处 18→20、
script ping 后加 `and pingWakeOverruns`；内部原生清单 `_ping` 之后加
`_pingWakeOverruns`（两文件折行不同，按既有折点重排，锚
`net 18 (` 定位）。

重跑步骤 2 的语料。Expected: `ok`，退出 0（GREEN；计数为 0）。

- [ ] **步骤 4：手册双页**

en `icmp.md` 在 ping 代码块之后、`## IcmpSocket` 之前加：

```markdown
## net.pingWakeOverruns

| Member | Shape | Semantics |
|---|---|---|
| `net.pingWakeOverruns()` | → `int` | The ping wait-loop's missed-wake count — `0` when every waiter's ack byte reached it, `>0` when some waiter slept to its deadline past a record the worker had already filled |

A diagnostic reading of the wait machinery behind `net.ping`: a
healthy run holds the count at `0`, so a program watching the ping
surface can tell a genuinely slow network from a wait that overslept.
```

zh `icmp.md` 同位置（代码块后、`## IcmpSocket` 前）加：

```markdown
## net.pingWakeOverruns

| 成员 | 形态 | 语义 |
|---|---|---|
| `net.pingWakeOverruns()` | →`int` | ping等待环的丢唤醒计数——每个等待者的应答字节都到达时为`0`，某个等待者在记录已被工人填好之后仍睡满截止时刻则大于`0` |

`net.ping`背后等待机制的诊断读数：健康运行恒为`0`，观察ping面的程序
由此能分辨真正的慢网络和睡过头的等待。
```

- [ ] **步骤 5：docs 门禁＋基线刷新**

```
ctest --test-dir E:/cases/nlang/master/build-master -C Debug -R nlang_docs_pytest --output-on-failure
```
Expected: 全过（双页入册透明；门禁用配置好的 NLANG_DOCS_PYTHON）。
提交本任务代码与文档（一条）：

```
git add stdlib/net.n tests/test_compiler/test_library_index.cpp tests/test_langservice/test_symbol_index.cpp tests/e2e/stdlib_net_ping_stress.n docs/user_manual/en/specification/library/21-network/icmp.md docs/user_manual/zh/specification/library/21-network/icmp.md
git commit -m "feat(net): expose pingWakeOverruns; rewrite the stress assertion on the native counter"
```

随后基线刷新（独立提交，基线命名上面的 docs 提交）：

```
PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I tools/manual_sync_check.py --update
git add docs/user_manual/SYNC_BASELINE
git commit -m "docs: set the manual sync baseline past the pingWakeOverruns page"
```

### Task 4: 项D 登记＋行删

**Files:**
- Modify: `tests/CMakeLists.txt`（CRLF）——:4456 块后追加登记。
- Modify: `docs/roadmap.md`（CRLF）——:210 行同笔删除。

- [ ] **步骤 1：登记**

`tests/CMakeLists.txt` 的 `test_impact_selftest` 登记块之后、孤儿语料
守卫注释之前加：

```cmake
    add_test(NAME source_size_guard_selftest
        COMMAND ${PYTHON3_EXECUTABLE}
            ${PROJECT_SOURCE_DIR}/tools/source_size_guard/check_source_size_test.py
        WORKING_DIRECTORY ${PROJECT_SOURCE_DIR}/tools/source_size_guard)
```

- [ ] **步骤 2：cmake 重配＋验证**

```
cmake -S E:/cases/nlang/master -B E:/cases/nlang/master/build-master
ctest -N -C Debug
```
Expected: 计数 227。运行：

```
ctest -C Debug -R source_size_guard_selftest
```
Expected: 日志 `GATE source_size_guard_selftest: PASS`，退出 0。

- [ ] **步骤 3：roadmap 行同笔删**

`docs/roadmap.md:210`（`| 工具自测登记进ctest | ...` 整行）删除。

- [ ] **步骤 4：提交**

```
git add tests/CMakeLists.txt docs/roadmap.md
git commit -m "build(tests): register the source-size-guard self-test as a ctest entry"
```

### Task 5: A/B 证据双面（无提交——证据入账本）

**Interfaces:**
- Consumes: Task 1 的 CLI 形状；Task 3 之后的树（项B/D 已落）。
- Produces: 双面 `GATE e2e_shard_ab: PASS` 证据与串行腿底线数字
  （Task 6 转正与 Task 7 验收引用）。

- [ ] **步骤 1：Windows A/B（K=8）**

```
cmake --build E:/cases/nlang/master/build-master --config Debug
PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I tools/e2e_shard.py ab --ncc E:/cases/nlang/master/build-master/src/tools/ncc/Debug/ncc.exe --nvm E:/cases/nlang/master/build-master/src/tools/nvm/Debug/nvm.exe --ndb E:/cases/nlang/master/build-master/src/tools/ndb/Debug/ndb.exe --shards 8 --config=Debug --timeout=120 --work-dir F:/temp/e2e_ab_win
```
Expected: `GATE e2e_shard_ab: PASS (N entries, 8 shards)`，退出 0；
串行腿（`F:/temp/e2e_ab_win/ab_serial.log`）底线 2885/0/1 格局不破。
任何 DIFF：按系统性调试定位（分片器、scratch 隔离或语料顺序敏感缺陷
——三者都是真缺陷，修复后重跑，不得放宽判等）。

- [ ] **步骤 2：WSL dbg A/B（K=4）**

WSL 树对齐（`git fetch origin && git reset --hard origin/master`，经
`MSYS_NO_PATHCONV=1` 或桥脚本）后：

```
cmake --build /opt/nlang/master/build-dbg -j
python3 -I tools/e2e_shard.py ab --ncc /opt/nlang/master/build-dbg/src/tools/ncc/ncc --nvm /opt/nlang/master/build-dbg/src/tools/nvm/nvm --ndb /opt/nlang/master/build-dbg/src/tools/ndb/ndb --shards 4 --config=Debug --timeout=120 --work-dir /tmp/e2e_ab_wsl
```
Expected: `GATE e2e_shard_ab: PASS (N entries, 4 shards)`，退出 0。

- [ ] **步骤 3：账本记证据**

`F:\temp\sdd_e2e_determinism_v01628\progress.md` 追加：两面 GATE 行、
串行腿 verdict 数、各自墙钟时长、A/B 所在 commit 哈希。

### Task 6: 分片转正落点

**Files:**
- Modify: `.github/workflows/linux_ci.yml`（LF）——E2E 步改分片。
- Modify: `tools/wsl_linux_check.sh`（LF）——e2e 腿改分片。

**Interfaces:**
- Consumes: Task 5 的双面 PASS 证据（转正前置）。
- Produces: CI 与 WSL 检查脚本的分片前门（首个在线实跑随推送后，
  如实注明）。

- [ ] **步骤 1：linux_ci.yml**

E2E 步改为（保留其上方的绝对路径注释块）：

```yaml
      - name: E2E
        run: >
          NLANG_E2E_TENSOR_BACKEND=cpu
          python3 -I tools/e2e_shard.py run
          --ncc $PWD/build/src/tools/ncc/ncc
          --nvm $PWD/build/src/tools/nvm/nvm
          --ndb $PWD/build/src/tools/ndb/ndb
          --shards 4 --config=Debug --timeout=120
          --work-dir $PWD/build/e2e_shards
```

- [ ] **步骤 2：wsl_linux_check.sh**

e2e 腿改为：

```bash
(cd "$root" && NLANG_E2E_TENSOR_BACKEND="$e2e_backend" "$python_bin" -I \
    tools/e2e_shard.py run \
    --ncc "$build_dir/src/tools/ncc/ncc" \
    --nvm "$build_dir/src/tools/nvm/nvm" \
    --ndb "$build_dir/src/tools/ndb/ndb" \
    --shards 4 --config=Debug --timeout=120 \
    --work-dir "$build_dir/e2e_shards") >"$log_dir/wsl_e2e.log" 2>&1
verdict e2e $?
tail -2 "$log_dir/wsl_e2e.log"
```

同笔修头部陈旧注释：`wsl.exe -d Ubuntu-22.04` →
`wsl.exe -d Ubuntu-24.04`（本机 distro 实名，`wsl -l -v` 核对）。

- [ ] **步骤 3：语法验证＋提交**

```
bash -n tools/wsl_linux_check.sh
PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I -c "import yaml; yaml.safe_load(open('E:/cases/nlang/master/.github/workflows/linux_ci.yml', encoding='utf-8')); print('yaml ok')"
git add .github/workflows/linux_ci.yml tools/wsl_linux_check.sh
git commit -m "build(ci): run the e2e corpus through the shard front door (4 shards)"
```
Expected: bash -n 无输出零退出；`yaml ok`（py313 无 yaml 时退化为
人工逐行核对并记账本）。

### Task 7: 三面全量验收（无提交——证据入账本）

- [ ] **步骤 1：Windows 全量**

```
ctest --test-dir E:/cases/nlang/master/build-master -C Debug --output-on-failure
```
Expected: 227/227（项D 新登记在内；source_size_guard 与
nlang_docs_pytest 均绿）。长跑（约 30 分钟）用后台任务执行。

- [ ] **步骤 2：Windows 分片默认跑法**

```
PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I tools/e2e_shard.py run --ncc .../ncc.exe --nvm .../nvm.exe --ndb .../ndb.exe --shards 8 --config=Debug --timeout=120 --work-dir F:/temp/e2e_run_win
```
Expected: `GATE e2e_shard_run: PASS (8 shards)`。

- [ ] **步骤 3：WSL dbg——检查脚本整跑**

WSL 树对齐到最终提交后整跑（既有 build-dbg 保留缓存，configure 腿
SKIP；ctest 腿含 docs 门禁）：

```
MSYS_NO_PATHCONV=1 WSL_UTF8=1 wsl -d Ubuntu-24.04 -- bash -lc 'bash /opt/nlang/master/tools/wsl_linux_check.sh'
```
Expected: `GATE wsl-configure: SKIP (existing build tree)`、
`GATE wsl-build: PASS`、`GATE wsl-ctest: PASS`（227）、
`GATE wsl-e2e: PASS`（腿内 `GATE e2e_shard_run: PASS`，日志在
`/opt/nlang/master/temp/wsl_e2e.log`）。CUDA 腿按机器缺席 SKIP。

- [ ] **步骤 4：WSL asan 全量**

```
ctest --test-dir /opt/nlang/master/build-asan --output-on-failure
```
（测试侧 ASAN_OPTIONS=detect_leaks=1，沿用 v0.16.27 census 协议。）
Expected: 0 失败（ping_stress 的确定性断言在 asan 面同样成立——负
载免疫正是本项收益的验收面）。

- [ ] **步骤 5：账本**

progress.md 记四面证据（Windows 227/227＋分片 GATE、WSL dbg 脚本全
绿、WSL asan 0 失败、e2e 底线随 Task 5 串行腿）。

### Task 8: 收尾（stamp、CHANGELOG、roadmap、基线）

**Files:**
- Modify: `VERSION`（ASCII，0.16.27→0.16.28）。
- Modify: `CHANGELOG.md` / `CHANGELOG.zh-CN.md`（CRLF）——[0.16.28]。
- Modify: `docs/roadmap.md`（CRLF）——:183 版本行已交付；:207 行注
  记；:208/:209 行删除。

- [ ] **步骤 1：stamp**

`VERSION` 内容 `0.16.27` → `0.16.28`：

```
git add VERSION
git commit -m "chore: stamp the e2e determinism delivery as v0.16.28"
```
（stamp 仅触 VERSION 一个文件。）

- [ ] **步骤 2：CHANGELOG 双语**

`CHANGELOG.md` 头部加：

```markdown
## [0.16.28] - 2026-12-28

Made the end-to-end suite's verdict independent of wall-clock and machine load, and promoted sharded execution to the default run. The sharding tool gained the manifest default — the families bundle read as the concatenation, matching the runner's own resolution — plus a --config pass-through, ran its promotion A/B on both acceptance faces with verdict sets equal at eight shards on Windows and four on the CI-shaped WSL face, and the GitHub Actions workflow's e2e step and the WSL check script now run through it. The ping stress corpus asserts on a native missed-wake counter instead of the load-sensitive wall-clock signature: the ping wait loop counts a waiter that reached a done record with no ack byte reaching it after its park ran to the deadline — a broadcast-woken waiter that merely loses the drain race stays microseconds late and is not counted — exposed as net.pingWakeOverruns with the machine-unhealthy arm leaving through the runner's skip sentinel. The last tool self-test registers under ctest, closing the registration ledger, and the net e2e Linux roadmap row settles on the recorded evidence of the v0.16.26 leg.
```

`CHANGELOG.zh-CN.md` 头部加：

```markdown
## [0.16.28] - 2026-12-28

端到端套件的裁决从此不依赖墙钟与机器负载，分片执行转正为默认跑法。分片器收下清单缺省值（families目录名序拼接，与运行器自身的解析同形）和--config透传，在两面验收机上跑过转正A/B——串行全量与分片全量的裁决集合相等（Windows 八片、WSL 四片即CI同形预演）——GitHub Actions工作流的e2e步与WSL检查脚本自此走分片前门。ping压力语料改凭原生丢唤醒计数断言，弃用对负载敏感的墙钟签名：ping等待环在每个等待者锁内到达已完成记录、本轮却无应答字节到达、且park睡满截止时刻时计数——被广播唤醒却输掉字节竞争的等待者只晚微秒不计——以net.pingWakeOverruns暴露，机器不健康的出口走运行器的跳过哨兵。最后一份工具自测登记入ctest，登记账清零；net e2e在Linux运行的递延行凭v0.16.26交付腿的记录证据审计销账。
```

- [ ] **步骤 3：roadmap**

`:183` 版本行改：

```markdown
| v0.16.28 | 已交付 | 端到端测试的确定性与分片：分片经双面A/B（Windows 8、WSL 4）转正为默认跑法（GitHub Actions与WSL检查脚本同形）、ping_stress断言改凭原生missed-wake计数（net.pingWakeOverruns）、net e2e Linux行凭v0.16.26证据审计销账、check_source_size_test.py登记入ctest | [设计](dev/e2e_determinism_v01628_design.md) |
```

:207 行的条件列改为（一句话收口，证据链归设计 §四）：

```markdown
| `net`相关的端到端测试在Linux上运行，并接入验证检查 | v0.13.6 | 已由 v0.16.26 解决（2026-12-28 凭证据审计销账，三段证据链见 e2e_determinism_v01628_design.md §四） |
```

:208（`stdlib_net_ping_stress`的断言依赖时间）与 :209（端到端测试
分片执行）两行删除（随本版交付，记录归 :183 版本行；:210 已随
Task 4 消失）。

- [ ] **步骤 4：提交＋终检**

```
git add CHANGELOG.md CHANGELOG.zh-CN.md docs/roadmap.md
git commit -m "docs: close out the v0.16.28 e2e determinism delivery (changelog, roadmap settlements)"
PYTHONIOENCODING=utf-8 C:/Users/dliting/.conda/envs/py313/python.exe -I tools/manual_sync_check.py
```
Expected: sync check 无漂移、退出 0（手册未再动，基线仍指 Task 3
的刷新提交）。账本写收口段：四面证据、提交链、未推送。

## Self-Review 记录

（写毕自查：spec 覆盖＝设计 §二→T1/T5/T6、§三→T2/T3、§四→T8、
§五→T4、§六→T5/T7/T8；无占位符；接口一致＝_pingWakeOverruns 与
pingWakeOverruns 跨 T2/T3、resolve_manifest/tool_argv 跨 T1/T5/T6/
T7、pin 630 与 net 20 跨 T3；Review Focus 五线各有着落——写计划时
逐线核过。）
