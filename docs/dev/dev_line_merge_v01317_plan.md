# master并入dev（v0.13.17）实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 把master线tag`v0.13.16`（`906dec7c`，2026-12-07实测＝`master`分支位置）处的全部面并入dev，合并版本v0.13.17，正式批三树全绿收口，并把收口后的roadmap同步回master线。

**Architecture:** 按spec的冲突面清单执行：先当日重钉与重测（Task 1），`git merge --no-ff`后逐文件按裁处解10个标记文件（Task 2），第二类语义复核与两处必改文本（Task 3），版本与记录面（Task 4），合并提交＋手册判定清零＋基线刷新（Task 5），首轮批次（计划内红：仅计时守卫9行MISSING）→按表整块重录→重新configure→正式批（Task 6-7），架构师视角复审（Task 8），master线roadmap同步（Task 9）。

**Tech Stack:** git（merge-tree预演／merge-file --diff3三方重建）、CMake/VS2022三腿树、ctest/e2e串行、`tools/gate_tier.sh`门禁、Python（py313环境）取证脚本、手册docs五腿。

**Spec:** `docs/dev/dev_line_merge_v01317_design.md`（2026-12-07改版）。本计划只把它展开成可逐步执行并逐步验收的动作序列；数值口径以spec为权威，计划内引用的行号一律是定位线索，验收判据是「该处内容在位」。

## 计划期裁定（执行时原样沿用，变更须回spec补裁）

- **合并tip钉在tag`v0.13.16`＝`906dec7c`**。2026-12-07晚实测三者同一：`git rev-parse master`＝`906dec7c`、`git rev-list --count v0.13.16..906dec7c`＝0（tag所指提交即它）、`master`分支含该提交。这落实了2026-12-07用户裁定「合并master v0.13.16截至目前提交的所有工作」——v0.13.16已功能收口、tag已打，合并对象就是它；master线的推送/Release/部署由master线会话自做，本批**不等**它（用户明示）。合并当日若master分支已越过tag，按spec§二.5分支前进预案处置：不扩范围、不重预演、不重判本文数字，仅在执行报告记一笔；只有用户扩大范围（重锚新tag或明示并入新tip）才对该新对象重跑全部预演与计数。
- **v0.13.16仍从master发版**：tag`v0.13.16`留在master线的`906dec7c`上；dev的0.13.17完整包含同一工作面；CHANGELOG的`[0.13.16]`段随master原文进；roadmap写明两线关系（0.13.16的版本号与发布归master线，dev不重排、不占号、不宣称该号）。
- **裁决原则（用户2026-12-07指示）**：解冲突从系统角度考虑，语言特性和工具链功能不需要向下兼容，合理性优先——两侧谁描述合并后树的正确行为就取谁，不为任何一侧的旧拼写留桥。本计划所有逐文件裁处已按此原则复核（例：`tools/test_impact.py`取dev的剥前缀行为＋master的转义卫生，因为master自己的CMakeLists证明其「stem即条目名」断言为假）。
- **master线roadmap同步是本批的完成定义的一部分**（用户要求「完成后同时更新master的roadmap，保证和本分支一致」）：收口后落一条仅含该文件的本地提交，不推送；动手前核对master工作树状态，不覆盖另一会话的未提交面。
- **执行方式定为native（本会话逐任务执行）**：冲突解法与语义裁决全在主会话的合并状态里，逐任务派新鲜子代理会丢合并现场；第三方审查由计划审核循环与本批门禁承担。
- **计时表重录范围（评审后裁定）**：只整块重录`ctest-Debug/IDE/ASan`三块——**首轮批次**junit即表头官方输入（腿集合与表头写明的T1三个腿集一致；首轮红的是`T-guards-complete`守卫腿、不产junit，三份ctest junit读数不受守卫红污染），`record`对无default行的构型增补缺失行、已有行原位刷新（`apply_record`实测语义）；`ctest-Release`与e2e×3**沿用master块**——它们无缺失行、各自是master收口轮的整块，而`gate_tier.sh`从不传`--record-out`，e2e重录须批外全清单runner扫荡（ASan全量小时级），不为不缺行的构型支付这笔成本。正式批若见e2e超时/超预算红且取证指向合并代码变慢，按表头官方序列对肇事构型跑一场兜底扫荡重录该块（命令形态见Task 7 Step 1）。

## Global Constraints

- 只在worktree`E:/cases/nlang/dev`内工作，绝不`cd`到仓库正本；bash路径一律正斜杠；Task 9对master工作树的写入是唯一例外（仅`docs/roadmap.md`一个文件、仅提交不推送）。
- 合并tip＝tag`v0.13.16`＝`906dec7c`；分叉点＝`ab729541`＝tag`v0.13.13b`；当日dev HEAD执行时重读（本文按`7250e51a`实测）。
- 另一会话的未提交面绝不暂存：`docs/dev/README.md`的未暂存14行（按Task 1补丁舞步处理）、`docs/dev/memory_resource_design.md`、`public/`、`.playwright-mcp/`、`t36chk/`；`CLAUDE.md`与`docs/superpowers/`永不`git add`。
- `git add`逐文件点名pathspec，绝不整体add；提交全部只落本地（含Task 9的master侧提交），推送/tag/cpack/`d:/dev/nlang`部署留发布时点另行确认。
- 门禁判决只认`tools/gate_tier.sh`／`tools/gate.sh`的判决行与退出码，管道tail读门禁＝假绿；长跑后台任务挂看门狗盯日志判活。
- Python用`D:/dev/miniconda3/envs/py313/python.exe`；含转义脚本一律Write落文件再跑，不走heredoc；产物全部进`temp/`，命名前缀`t37_`。
- 手册面：中英成对、版本面只用「中文版/英文版」表述、无缩略语违规、中文与英文间不加空格；诊断措辞复用诊断不变片段；被引节先核对确实陈述该事实。
- `VERSION`写`0.13.17`；NCU线格式取master的**2.32**（`NCU_FORMAT_MAJOR = 2`/`NCU_FORMAT_MINOR = 32`，dev自分叉未动该头文件、仍为23）；宿主ABI无独立裁决。
- 注释与提交信息用英文，Conventional Commits风格，提交信息末尾加`Co-Authored-By: Claude Code <noreply@anthropic.com>`。

## Review Focus（每条都由指名任务的步骤钉住）

1. **计时表混机时**——逐行取侧会把不同机时的读数混进一张表，校准倍率中位数把错位读成机器差异。钉子：Task 2把整表取master侧（等价于逐块取侧的结论），Task 6首轮只容许9行MISSING，Task 7整块重录后`check-timeouts`绿。
2. **静默丢失判据读错方向**——「dev删过同文行就整条豁免」会把master新增的那一份一起豁免掉。钉子：Task 3按期望实例数口径跑方向特定脚本，改写前28枚全表0命中、改写styles.n后恰3命中（已裁决偏离）。
3. **改号扫描把叙述句当改号位**——把「已发生的事实」或排期叙述改号会改掉刚裁定的句子。钉子：Task 1重列命中并逐句分类，Task 4只改分类为「未来排期」的点位，收尾grep确认裁决句原样在位。
4. **中文CHANGELOG双份`[0.13.13b]`**——两臂各一份、自动保留区不在它身后，漏裁处会留下重复段。钉子：Task 2解冲突后按段首行版本号严格递减复核＋重复段首grep两份文件双绿。
5. **checkout重写mtime的陈旧树假红/假绿**——不重configure就重建，CTestTestfile还是configure期快照，master新增语料不出现（WILL_FAIL残钉rc=0假绿）。钉子：Task 6先重configure后全量重建，条目数对参考表逐构型核对；Task 7重录后再次全部重新configure。
6. **`tools/test_impact.py`的命名断言反转**——master版`re.escape(stem)`（含前缀）对`test_cast_chain.cpp`产出的正则选不中它自己的条目`cast_chain_tests`（全表`add_test(NAME test_*`实测0条）。钉子：Task 2按裁定落`re.escape(stem[len("test_"):])`且注释只写已证事实（全表无`test_`前缀条目）；Task 3以直接执行形态（非pytest——pytest下该文件收集0条或永不失败，两头皆坏）跑`test_impact_test.py`先红后绿钉定裁定行为，且直改场景映射出`cast_chain`。
7. **families移植漏行**——manifest.txt是modify/delete冲突，git不给并集提示；dev的4条新语料＋`stdlib_web_qualified_names`注释块新措辞必须落进`tests/e2e/families/69-web.txt`。钉子：Task 2移植后按名grep四条各1行、族文件合计非注释行数＝master侧计数＋4。

---

### Task 1: 合并当日重钉与重测

**Files:**
- Create: `temp/t37_readme_other.patch`、`temp/t37_anchors.txt`、`temp/t37_sync_count.txt`、`temp/t37_repin_log.txt`

**Interfaces:**
- Consumes: spec第三/四节的全部数字（按`906dec7c`×`7250e51a`口径实测，取证件`temp/t37_survey16.txt`等已在）。
- Produces: Task 2的冲突处置核对基准、Task 4的改号点位清单、Task 5的待判清单预期条数、README补丁文件。

- [ ] **Step 1: 核对现场与钉位**

```bash
git log --oneline -1 dev          # 期望: 含计划提交（执行时HEAD）
git rev-parse v0.13.16            # 期望: 906dec7c（合并对象锚＝tag，不随分支移动）
git rev-parse master              # 记录实值；≠906dec7c时按下方分支前进预案处置
git rev-list --count v0.13.16..906dec7c   # 期望: 0（tag所指即该提交）
git status --porcelain            # 期望: 恰6枚他线面，逐名核对见Expected
```
Expected: 六枚按名核对——`M docs/dev/README.md`＋untracked的`docs/dev/memory_resource_design.md`、`public/`、`.playwright-mcp/`、`t36chk/`、`grep.exe.stackdump`（临时崩溃产物，不处置、不入合并面），无其他。前提：spec与计划两文档已按评审定稿先落docs提交（执行起点）；执行时若仍在工作树，先补两文档提交再跑本任务。多出任何其他脏面先取证归属再动，不带病合并。**分支前进预案**：master分支若已越过tag（2026-12-08实测形态：tip`7139e62e`，恰2条docs-only提交——只触`docs/dev/generic_constraints_design.md`，不触11个冲突路径与手册页）——**不扩范围、不触发重预演**（合并对象是tag所指提交，分支移动不改它），仅在执行报告记一笔（当日tip短哈希、前进条数、按名核查其触面是否波及11个冲突路径与手册页）；只有用户扩大范围（重锚新tag或明示并入新tip）才按spec§二.5对该新对象重跑全部预演与计数。

- [ ] **Step 2: 存README补丁并恢复HEAD内容**

```bash
git diff -- docs/dev/README.md > temp/t37_readme_other.patch
git log --oneline ab729541..906dec7c -- docs/dev/README.md   # 期望: 空（master未碰过该文件）
git restore --worktree -- docs/dev/README.md
git diff -- docs/dev/README.md              # 期望: 空
```
Expected: 补丁落盘（约14行改动），master侧确未碰该文件，工作树README回到HEAD。补丁在Task 5合并提交之后apply回去；若此步前补丁为空（他线已自行处理），Task 4的README舞步相应简化为直接编辑。

- [ ] **Step 3: 重跑merge-tree预演与hunk重建普查**

```bash
git merge-tree ab729541 dev 906dec7c > temp/t37_preview.txt
D:/dev/miniconda3/envs/py313/python.exe temp/t37_census16.py
```
（普查脚本按当日HEAD动态取dev侧blob，tip常量`906dec7c`；dev侧HEAD只前进过docs提交，不碰10个标记文件。）Expected: 预演349段、带标记10文件、标记hunk12（两个口径本轮一致）；重建口径hunk总数12、roadmap恒2、逐文件分布与`temp/t37_census16.txt`逐条相同。任何一项不合，停下按当日实数重推spec第三节对应数字，不得带差执行。

- [ ] **Step 4: 重跑七枚搬移名的调用形态扫描**

```bash
D:/dev/miniconda3/envs/py313/python.exe temp/t37_scan16.py
```
Expected: master新增行19789（若master未动则不变）、调用形态命中恰3行，全在`tests/e2e/stdlib_web_middleware_styles.n`，文本与spec第三节所列逐字相同。

- [ ] **Step 5: 重列改号命中并逐句分类**

```bash
git grep -n -F v0.13.17 -- docs/ > temp/t37_anchors.txt
```
Expected（按`7250e51a`实测10处非文档自身命中）: roadmap 7行（`:175/:218/:223/:229/:238/:267/:270`，`:229`是v0.13.19＋条目排期叙述）、`docs/dev/README.md:122`、`docs/dev/stdlib_module_split_design.md:3`与`:286`；另加spec与计划两份文档的自身陈述句（全部属「已发生的事实」类，不改）。执行时按当日HEAD重列行号，逐句标注三类：**改号位**（陈述未来排期：roadmap的v0.13.17计划条目及其指向、README与module_split的引用）、**排期叙述**（v0.13.19＋条目正文里「dev线正排v0.13.17/18」与master带进来的`generic_kind_model_v2_design.md:66`——不改）、**已发生的事实**（spec/计划文档的裁决陈述句——不改）。分类清单写进`temp/t37_anchors.txt`头部，Task 4只动「改号位」。

- [ ] **Step 6: 现算待判清单条数**

按`tools/manual_sync_check.py`的跳过规则（只跳过除基线文件外什么都没动的提交，命令不带`--no-merges`）推算：master侧`ab729541..906dec7c`共100条、其中纯基线推进9条被跳过（实测触碰`docs/user_manual`且主题含"sync baseline"），实判约91条（工具按`git log`全量列条、不按路径过滤——`report()`实测）；dev侧自基线`f66cf244`以来非纯基线为3条：roadmap镜像提交`8ae10ef6`（判定形态not user-visible）＋本文spec提交＋计划提交（`ecd41f40`只动基线被跳过）；加合并提交1。Expected: 约**94±3**条（91＋3＋1＝95，容差内），写入`temp/t37_sync_count.txt`；Task 5按当日实数判定。判定成本仍低：master线自己的用户可见面已由它自己的基线推进判过并写进它带进来的手册页，判定形态是「确认已被合并树手册页体现」。

- [ ] **Step 7: 取证件归档**

把本任务各Expected的实测输出连同命令行写进`temp/t37_repin_log.txt`。Expected: 7步全过且无一处需要「重推spec数字」的偏差。

### Task 2: 执行合并并解10个标记文件

**Files:**
- Modify（解冲突）: `VERSION`、`CHANGELOG.md`、`CHANGELOG.zh-CN.md`、`docs/roadmap.md`、`docs/user_manual/SYNC_BASELINE`、`docs/user_manual/{en,zh}/specification/index.md`、`docs/user_manual/en/specification/library/27-web.md`、`tests/e2e/families/69-web.txt`（manifest.txt的modify/delete按移植处置）、`tests/gate_time_reference.txt`、`tools/test_impact.py`；`tools/test_impact_test.py`（合并后随auto-merge进树，Task 3钉裁定行为，同属本批编辑面）

**Interfaces:**
- Consumes: Task 1的预演与普查基准、改号分类清单。
- Produces: 无标记冲突的合并工作树（10文件已解、其余自动并入），供Task 3语义复核与Task 4记录面编辑；合并提交在Task 5才落，本任务全程处于merge进行中状态。

- [ ] **Step 1: 发起合并**

```bash
git merge --no-ff 906dec7c -m "WIP" || true
git status --porcelain | grep -E '^(UU|UD)'   # 期望恰11行：10行UU＋1行UD
```
Expected: 11个冲突路径——10行`UU`（VERSION、CHANGELOG×2、roadmap、SYNC_BASELINE、en/zh index、en 27-web、gate_time_reference、test_impact.py）＋1行`UD`（`manifest.txt`：modify/delete无标记hunk，只`grep ^UU`会数漏它）。名单与spec第一类逐文件相同，无多余冲突文件。`-m "WIP"`占位，最终信息在Task 5落（见Task 5 Step 1的信息模板）。

- [ ] **Step 2: `VERSION`**

写入单行`0.13.17`。Expected: `git diff -- VERSION`仅此一行。

- [ ] **Step 3: `CHANGELOG.md`（英文版）**

取两侧段落并集、按**版本号**倒序排列（不能按日期）：`[0.13.17]`（新开，内容见Task 4 Step 1）→`[0.13.16]`（随master原文进，不改写）→`[0.13.15]`→`[0.13.14d]`→`[0.13.14]`→`[0.13.13c]`→`[0.13.13b]`→……`[0.13.13b]`段在冲突hunk之外由git自动保留，不得动它。六段都得手工搬齐：`[0.13.14d]`与`[0.13.13c]`在`.our`块，`[0.13.16]`、`[0.13.15]`与`[0.13.14]`在`.their`块，漏搬`[0.13.13c]`等于丢一个已打tag的成版记录（`v0.13.13c`标签在位，打在`06885a74`）。完成后：

```bash
grep -n '^## \[0\.13\.' CHANGELOG.md | head -20
```
Expected: 段首行版本号严格递减，含上述全部段首；格式两侧统一为`## [版本] - 日期`。

- [ ] **Step 4: `CHANGELOG.zh-CN.md`（中文版）**

裁处：**`[0.13.13b]`只留dev侧那份**（dev那份用「修饰符」「限定名」「文件作用域」，与手册zh面主流写法一致；master那份用「修饰词」「限定拼写」「文件级作用域」），并把dev份里孤立一处「二义性」改为「歧义」（同一事实两种译法择一，不改记录内容）。其余段落搬法同Step 3。完成后同款grep复核两份文件：段首行严格递减＋`grep -c '^## \[0\.13\.13b\]'`每份恰1。

- [ ] **Step 5: `docs/roadmap.md`（两个hunk）**

hunk一（版本条目区前段）：dev侧v0.13.14d已交付条目（含D-10四处同源盲区挂账段）＋0.13.17的两条计划条目（同包访问档位、stdlib拆分）；master侧「2026-11-27重判……C）与G）两项为探词假象」子条目＋**v0.13.15整条**＋**v0.13.16整条**（含「已交付2026-12-06」状态与M-1批5/6/7三条补记）。两拨都留，按版本序组装：重判子条目挂v0.13.14条目区原位，v0.13.14d→v0.13.15→v0.13.16按版本号递增排列，dev两条计划条目暂保位（改号到v0.13.18在Task 4做）。
hunk二（打磨批区）：
1. 打磨批**取master的3项版**（dev第4项「泛型元素定长数组的创建形态」已随0.13.16交付——M-1 Task 3，条目已移出并注明，dev旧文案描述合并后不成立的限制，按裁决原则不留）；
2. 「维持『不做』三项」两侧逐字相同，任取；
3. 三条门禁挂账（「门禁参考计时的跨机补录」「门禁性能环境的系数长跑」「Release构型参考行的补齐」，在`.our`臂尾）**只删不搬**：随master的既定裁定删净、不留孤条，唯一登记面是`docs/dev/gate_timing_design.md`第13节；dev追在「跨机补录」行尾的录制来源登记不得随删丢失——Task 4 Step 3把它写进第13节，且必须在合并提交落成之前完成；
4. dev独有的「限定符是类名或枚举名时，成员缺失没有候选可点名」挂账条——**保留**。
若当日几何变动把v0.13.19＋条目（本轮在公共区、两侧逐字相同）卷进冲突臂，按旧案取`.our`并重跑改号扫描。顺带过目干净hunk的master单方面新增（远期清单行、设计文档引用），引用的文件名在合并树里仍存在。
Expected: master的v0.13.15/v0.13.16两条整条在位＋2026-11-27重判在位＋dev各条在位＋三条挂账删净；`git grep -c -F '跨机补录' docs/roadmap.md`为0。

- [ ] **Step 6: `docs/user_manual/SYNC_BASELINE`**

保留dev值`f66cf2440b00`（合并提交记不下自己的哈希，基线由之后的基线刷新提交承载）。Expected: 三方值中取dev那份，文件仅此一行。

- [ ] **Step 7: 规格`index.md`中英两处**

`docs/user_manual/{en,zh}/specification/index.md`的规格版本句都写`0.13.17`。Expected: 两处各1行改动，无`0.13.14d`/`0.13.16`残留（`grep -n -F '0.13.1' <两文件>`核，本次合并版本句除外）。

- [ ] **Step 8: `docs/user_manual/en/specification/library/27-web.md`**

**以master重排后的文本为骨架**（它是合并树里代码的真实行为——登记报错段重排、拆除期挂起流取消增写、`setCookie`值RFC 6265校验增写、两条诊断改`web.RequestContext.next:`/`web.form.Form:`前缀带句号），把dev的按路由登记报错引文（`web.App.use:`/`web.App.useSessions:`两条）按行宽织入原位；不拼接两段旧文本。Expected: 通读一遍两拨事实齐备，中英用词与既有术语表一致；master的新诊断句原样在位（dev侧编辑不得把它顶回旧句）。

- [ ] **Step 9: `tests/e2e/manifest.txt`→`tests/e2e/families/69-web.txt`移植**

manifest.txt是modify/delete冲突（master已把清单物理拆为families/下71个族文件，行格式`名称 期望退出码 [+stdout]`）。**不恢复旧文件**，把dev自分叉以来的manifest增量移植进web族：
1. 4条新语料（`stdlib_web_route_handle`、`stdlib_web_route_use`、`stdlib_web_group`、`stdlib_web_group_conflict`）——从dev侧旧manifest（`git show 7250e51a:tests/e2e/manifest.txt`）取各自的行与注释块，按族文件既有格式（注释块＋行＋空行分隔）插进`tests/e2e/families/69-web.txt`的对应区段；
2. `stdlib_web_qualified_names`的注释块**取dev的新措辞**（「library package together with its sub-modules…is pinned here only by…」，描述合并树形态；族文件里是master的旧措辞「flat library package…needs Task 8's multi-module layout」）；
3. master拆分时删掉的三条语料（`boxed_arg_struct_reject`、`err_generic_fn_type_args`、`func_object_box_reject`）不复活（master已换成`boxed_struct_entry`等新语料，随拆分自带）。

```bash
for n in stdlib_web_route_handle stdlib_web_route_use stdlib_web_group stdlib_web_group_conflict; do printf '%s ' "$n"; cat tests/e2e/families/*.txt | grep -cE "^$n "; done
git rm tests/e2e/manifest.txt   # 解除UD：不解除则Task 5合并提交被git当场拒绝（unmerged files）
```
Expected: 四名各恰1行（行首锚定，`stdlib_web_group`不被`stdlib_web_group_conflict`行顶高计数）；族文件合计非注释行数＝master侧合计＋4（两侧计数当日实数）；`git status --porcelain`里`manifest.txt`的`UD`行消失（其余UU按各步进度仍在）。

- [ ] **Step 10: `tests/gate_time_reference.txt`**

处置＝取master侧整份（`git show 906dec7c:tests/gate_time_reference.txt > tests/gate_time_reference.txt`）。这与spec的逐块结论等价：master对本轮又整块重录过三块ctest构型（如`nd_resolve_stress_tests`的`ctest-Debug` 112.78→78.28、`gate_time_check_selftest` 7.17→5.90），`ctest-Release`与e2e-Debug/ASan零改动沿用，`e2e-Release`取master侧（多一行`stdlib_regex_size`）；dev的三枚新条目×三构型＝9行不在master块里（实测3枚在master表0行），由Task 7整块重录补齐，本步不得手缝。

```bash
grep -cv -e '^\s*#' -e '^\s*$' tests/gate_time_reference.txt
```
Expected: 恰572（master整表实测行数；逐块`grep -c`核）。

- [ ] **Step 11: `tools/test_impact.py`**

冲突行按裁定落合并版：**dev的剥前缀行为＋master的转义卫生**——

```python
            if stem.startswith("test_"):
                # No ctest entry name carries the `test_` prefix (the
                # whole CMakeLists has no `add_test(NAME test_*` row;
                # e.g. test_cast_chain.cpp registers as
                # `cast_chain_tests`), so the bare stem would select
                # nothing. re.escape keeps regex metacharacters in
                # file names literal.
                unit_parts.add(re.escape(stem[len("test_"):]))
                continue
```
（替换master臂的`re.escape(stem)`与「The stem is the literal ctest entry name」假注释；片段含其后的`continue`——两tip同位都有该行，`tests/**`命中须短路、不落下方族匹配的unmapped回退。master工具其余结构——e2e-uses内容谓词、`corpus_loader`、输出正则预算、CR守卫——照单全收不动。）**替换范围不限于冲突臂**：真合并预演实测该文件另有两处dev侧旧注释随auto-merge幸存（合并树文件头:10「the stem with the `test_` prefix stripped is a core substring of the ctest entry name」与行内:231「the core substring of the ctest entry name」），同含被禁断言，同批改写为已证事实措辞（如「no ctest entry name carries the `test_` prefix」）；改完`grep -n 'core substring' tools/test_impact.py`须为空。Expected: 该函数分支与上述逐字一致；注释以已证事实为限（全表无`test_`前缀条目＋转义卫生），**不得**写「剥前缀stem即条目名核心子串」——两tip各17/122枚源（13枚`test_debugger_*`族等分组族）剥前缀stem在全表207枚条目0命中，系两侧既有缺口、非合并引入，随收口报告通报master线（spec第七节）。master侧缺陷（其版正则对`test_cast_chain.cpp`选不中`cast_chain_tests`）已记入同一清单。

### Task 3: 第二类语义复核与两处必改文本

**Files:**
- Modify: `tests/e2e/stdlib_web_middleware_styles.n`（3行）、`tests/e2e/stdlib_web_route_use.n`（1行）、`docs/roadmap.md`（名称解析审计结论写回挂账条）、`tools/test_impact_test.py`（两条断言钉裁定行为，Step 8先红后绿）
- Test: `tools/test_impact_test.py`、门禁工具自测、受影响族快速跑（web/http e2e族、`test_module_import`/`test_perunit`/`test_library_index`）

**Interfaces:**
- Consumes: Task 2的合并工作树（含master的`stdlib/web.n`新句、`stdlib/http.n`六处`HttpConn`改动、families清单、新名称解析分派文件）。
- Produces: 两处文本改写到位＋语义复核结论（写回roadmap挂账条），e2e族在Task 6之前先绿一轮。

- [ ] **Step 1: `stdlib/web.n`语义通读**

master在`class RequestContext`补挂起流拆除取消与cookie值拒绝、`class App`补拆除收尾；dev加路由组与按路由中间件链。逐类读：dev的中间件链是否覆盖master补的拆除路径、master的拆除是否释放dev新增的按路由资源。禁止取一边。Expected: 两拨语义并存且互不截断；发现真冲突升级回spec补裁，不当场发明并法。

- [ ] **Step 2: `stdlib/http.n`与`stdlib/http/client.n`核对**

master的改动全在`class HttpConn`（仍在`stdlib/http.n`，dev未搬该类）；确认修复无被子模块拆分截断、客户端侧连接复用路径在`http/client.n`照常。`stdlib/http.n`的自由函数在合并树应为空集（六枚全在`client.n`）。Expected: 逐处点名在位。

- [ ] **Step 3: 名称解析发射点族审计**

dev改过`ExprResolver.h`与`ExprResolverQualified/StdLib/Types.cpp`、`BuildEnvironment.h/.cpp`（双侧766/477个hunk）；master新增`ExprResolverGenericEdges/Miss/Rewrite.cpp`、`InheritanceCycleGuard.hpp`、`EmitExprCastBox.cpp`、`NcuLinkerRecords.*`、`ModuleBuilderScriptEntries.cpp`与四份`VmExecutorOps*`并拆函数。审两件事：dev挂在旧发射点上的同源判定与D-9/D-10注记是否仍与master的新分派点同源（roadmap「四处同源」说法合并后重核，必要时把判定搬到新分派点）；泛型装箱的新形状会不会让dev的档位判定与候选过滤漏臂。Expected: 结论写回roadmap挂账条（在合并提交前编辑该文件）；判定需要搬移的，按最小改动搬并配单测（TDD：先写失败用例再搬）。

- [ ] **Step 4: 改`stdlib_web_middleware_styles.n`那3行**

`http.get(`→`http.client.get(`，三行分别在`legStreamCancelledByErrorStage`（`base + "/"`）与`legSetCookieRejectsSmuggledValue`（`base + "/bad"`、`base + "/exotic"`）；`import http.client;`dev侧已带，不改。Expected: `grep -n 'http\.get(' tests/e2e/stdlib_web_middleware_styles.n`为空。

- [ ] **Step 5: 收窄`stdlib_web_route_use.n`的钉句**

把钉的短片段`"next() called more than once"`（约221行）改成`"called more than once"`——新旧诊断句都含它，此后随属主改名也不红；这正是该语料自己写明的取向（只钉稳定片段）。不采纳改成master新整句。Expected: `grep -n 'next() called' tests/e2e/stdlib_web_route_use.n`为空、`grep -c 'called more than once'`在位。

- [ ] **Step 6: 方向特定静默丢失判据**

把`temp/t36_r9_precise_rule.py`平移成`temp/t37_silent.py`（文件名单取自`temp/t37_survey16.txt`的28枚双侧干净文件）：对每枚文件取`git diff ab729541 906dec7c -- <路径>`的master新增行文本，逐文本算期望实例数＝dev保留份数＋master新增份数，合并结果低于期望即命中。跑两次：本次改写**前**（期望全表0命中——已知缺口都恰等于dev自删份数、master新增那份在世），改完Step 4后重跑（期望恰3命中，即已裁决的3行偏离）。Expected: 两次读数都与预期一致；`stdlib/http.n`自由函数属跨路径例外，在`client.n`里点名核，不走通则。

- [ ] **Step 7: 其余静默合并面通读**

- `tests/test_compiler/test_module_import.cpp`（双侧419个hunk）：按case名核两族用例互不覆盖也无同名；确认`qualifiedPrivateTypeMissWithSubmoduleImportedStaysSilent`拆分仍未做（排在v0.13.18）。
- `tests/CMakeLists.txt`（双侧56个hunk）与master新增的`tests/vm/test_cast_chain.cpp`：注册并集核对；`cast_chain_tests`条目名与Task 2 Step 11的裁定互证。
- `tests/e2e/run_e2e_tests.py`（双侧154个hunk）：master的families清单装配重写＋dev的陈旧包守卫（`stdlib/*/*.n`通用pattern）、`--timeout`旗标、`NLANG_E2E_SCRATCH_TAG`行为逐行为核对，dev行为必须存活。
- 门禁工具族：`tools/gate_freshness_test.py`、`tools/test_impact_test.py`（按Task 2 Step 11的新行为）、`gate_time_measure.py`/`gate_time_table.py`两侧改动合并后自测；`tools/test_families.txt`四行齐全（dev的`stdlib_http src stdlib/http/*.n`＋master的`stabilizer`两行＋既有`stdlib_http src stdlib/http.n`）且族名不串。
- `tests/e2e/stdlib_web_form_urlencoded.n`期望文本已是`web.form.Form: malformed percent escape in form body.`；`docs/dev/web_framework_design.md`的诊断文本与合并后代码逐字一致、dev状态行保留。
- 手册页（en/zh的`packages.md`、`class.md`、`23-http.md`与zh的`27-web.md`）按「用户能依赖什么」通读：master写泛型基类/装箱/种类模型v2，dev写点分包/访问档位，确认中英成对、无重复矛盾。
Expected: 逐枚过目记录在`temp/t37_silent_log.txt`。

- [ ] **Step 8: 受影响族快速跑与`test_impact_test.py`钉定（重建后）**

构建build-dev与build-ide两树的Debug配置（先裸configure再全量构建，见Task 6 Step 1的同款纪律——`module_import_tests`族只注册在`if(NLANG_BUILD_IDE)`块内，IDE树必须先行构建）后，先钉`test_impact_test.py`（TDD序）。build-dev的stdlib包由`nlang_stdlib_package`ALL目标随全量重建自动刷新（抽验`stdlib/*.npkg`新于stdlib源即可；单体`stdlib.npkg`已随包拆分淘汰、构建主动清除，勿再点名它）。该文件是自驱动模块（master版带`__test__ = False`，pytest收集0条rc=5；dev版check()失败只在main()上报、pytest下永不失败）——**唯一正确驱动形态是直接执行看判决行**，两tip均无对应ctest条目：

```bash
D:/dev/miniconda3/envs/py313/python.exe tools/test_impact_test.py
```
Expected: **先红恰1条**——a+b断言失败（master侧期望`re.escape("test_a+b")`对裁定产出`re.escape("a+b")`），判决行`GATE test_impact_selftest: FAIL (1)`；stabilize_copy断言在合并树已是dev值`"stabilize_copy"`（master改写所基于的base行被dev改过，auto-merge保留dev值），裁定行为下必绿——真合并预演实测恰此形态。把a+b断言的期望值改为`re.escape("a+b")`（stabilize_copy断言核一眼期望值已是`"stabilize_copy"`即可、无需改动），重跑：

```bash
D:/dev/miniconda3/envs/py313/python.exe tools/test_impact_test.py
```
Expected: `GATE test_impact_selftest: PASS`、退出码0。同批改写a+b断言上方折行注释（:354-355「…the literal ctest／entry name…」）为已证事实措辞——它陈述的恰是裁定证伪的普遍断言，与钉住的行为同处一测试函数、自相矛盾；`grep -c 'literal ctest' tools/test_impact_test.py`须为0（折行锚定，`literal ctest entry`会跨行漏配）。

随后受影响族快速跑。单测条目名不带`test_`前缀（用`module_import_tests`等去前缀名；e2e语料不是ctest条目——master tip无`tests/e2e/CMakeLists.txt`，走runner，`NLANG_E2E_MANIFEST`指族文件即子集腿的既定机制）：

```bash
ctest --test-dir E:/cases/nlang/dev/build-dev -C Debug -R "^(module_import_tests|perunit_tests|library_index_tests)$" --output-on-failure
ctest --test-dir F:/nlang-builds/dev/build-ide -C Debug -R "^module_import_tests$" --output-on-failure
NLANG_E2E_MANIFEST=E:/cases/nlang/dev/tests/e2e/families/69-web.txt \
D:/dev/miniconda3/envs/py313/python.exe tests/e2e/run_e2e_tests.py \
  E:/cases/nlang/dev/build-dev/src/tools/ncc/Debug/ncc.exe \
  E:/cases/nlang/dev/build-dev/src/tools/nvm/Debug/nvm.exe \
  E:/cases/nlang/dev/build-dev/src/tools/ndb/Debug/ndb.exe \
  --config=Debug --timeout=120
NLANG_E2E_MANIFEST=E:/cases/nlang/dev/tests/e2e/families/64-static-members.txt \
D:/dev/miniconda3/envs/py313/python.exe tests/e2e/run_e2e_tests.py \
  E:/cases/nlang/dev/build-dev/src/tools/ncc/Debug/ncc.exe \
  E:/cases/nlang/dev/build-dev/src/tools/nvm/Debug/nvm.exe \
  E:/cases/nlang/dev/build-dev/src/tools/ndb/Debug/ndb.exe \
  --config=Debug --timeout=120
NLANG_E2E_MANIFEST=E:/cases/nlang/dev/tests/e2e/families/65-net-io-shutdown.txt \
D:/dev/miniconda3/envs/py313/python.exe tests/e2e/run_e2e_tests.py \
  E:/cases/nlang/dev/build-dev/src/tools/ncc/Debug/ncc.exe \
  E:/cases/nlang/dev/build-dev/src/tools/nvm/Debug/nvm.exe \
  E:/cases/nlang/dev/build-dev/src/tools/ndb/Debug/ndb.exe \
  --config=Debug --timeout=120
```
Expected: build-dev**恰选中2条**（`Total Tests: 2`：perunit_tests、library_index_tests——`module_import_tests`整个族只注册在IDE树，build-dev无该条目与exe；部分命中不报`No tests were found`，靠条目数核对拦截）且全绿；build-ide**恰选中1条**（`Total Tests: 1`）且全绿——419-hunk的最高风险面由此得早预警（该树构建属Task 6 Step 1工作前移，此后批内为增量）；web族全绿（含3行改写后`stdlib_web_middleware_styles`与钉句收窄后`stdlib_web_route_use`）；**http半边两族全绿**——http语料按`tools/test_families.txt:90`的`stdlib_http` e2e族正则实测分布在`64-static-members.txt`12条＋`65-net-io-shutdown.txt`5条（`69-web.txt`0条），`stdlib/http.n`的68-hunk双侧改动（master的`HttpConn`修复×dev的client.n拆分）由此得早预警，不再等到Task 6全量e2e。任何红按systematic-debugging取证根因，不进全批。

### Task 4: 版本与记录面

**Files:**
- Modify: `CHANGELOG.md`、`CHANGELOG.zh-CN.md`（`[0.13.17]`段内容）、`docs/roadmap.md`（改号＋新条目＋两线关系说明）、`docs/dev/gate_timing_design.md`（第13节续登记）、`docs/dev/README.md`（索引行＋一处改号）

**Interfaces:**
- Consumes: Task 1的改号分类清单、Task 2 Step 3/4已就位的段序、Task 3 Step 3的审计结论。
- Produces: Task 5合并提交的全部文字面；手册判定（Task 5）依赖本任务完成。

- [ ] **Step 1: CHANGELOG中英新开`[0.13.17]`段**

内容写合并本身的用户可见面（仿既有段风格，中英成对）：dev线并入master线v0.13.14/0.13.15/0.13.16的全部面——泛型基类与继承周期守卫、描述符拼写与两阶段调用点推断、种类模型v2（接口/函数实参种类、implements遍历、装箱新形状）、嵌套描述符键空间归一与秩≥2切分修复、带类型实参头的sized分配准入、ncu线格式2.23→2.32、web拆除期挂起流取消与cookie值校验、e2e清单物理拆分为families族文件；并注明：本次成版为第四次双线合并，原v0.13.17排期条目改列v0.13.18，v0.13.16的版本号与发布归master线（dev的0.13.17完整包含其工作面）。Expected: 两文件段首行严格递减复核仍过（复用Task 2 Step 3/4的grep）。

- [ ] **Step 2: roadmap改号、新条目与两线关系**

按Task 1分类清单只动「改号位」：v0.13.17计划条目改列v0.13.18（含正文与v0.13.14d条目D-10段里「随下文v0.13.17的档位改造同批改」类指向）；新增v0.13.17已交付条目（写明第四次双线合并、并入0.13.14/0.13.15/0.13.16全部面；写明0.13.16的版本号与发布归master线、tag打在其自己的提交上，dev不重排不占号不宣称）；把Task 3 Step 3的审计结论并进相关挂账条。Expected: `git grep -n -F v0.13.17 -- docs/roadmap.md`仅剩已交付条目与已发生事实句；裁决句原样在位；master带进来的条目里「0.13.16」「0.13.15」字样一律未动。

- [ ] **Step 3: `gate_timing_design.md`第13节续登记**

给第13节「门禁参考计时的跨机补录」条目在原日期下续上dev那段录制来源登记（从dev侧roadmap「录制来源」行原文搬入：同一张表欠行内的录制来源元数据，并行度、机器独占与否与录制轮在表里不可分辨，因此跨线合并与手工落表造成的混轮无从校验，须与跨机补录一并补齐）。该文件既不带冲突标记也不在静默合并名单里，git不会提示，漏写即丢失。Expected: 第13节含该登记且日期沿用原条目；此步必须在合并提交之前完成。

- [ ] **Step 4: `docs/dev/README.md`**

补master带来的六份设计文档（`generic_signature_design.md`＋`generic_signature_plan.md`、`generic_inherit_object_boxing_design.md`、`struct_object_boxing_design.md`、`generic_base_cycle_guard_design.md`、`generic_kind_model_v2_design.md`）与本文（spec＋计划两份）的索引行；改一处编号（Task 1清单里README的改号位）。此刻README已是HEAD内容（Task 1 Step 2），直接编辑、随合并提交一并暂存，Task 5提交后把`temp/t37_readme_other.patch`apply回工作树。Expected: `git add docs/dev/README.md`后`git diff --cached -- docs/dev/README.md`不含他线14行的任何一行。

### Task 5: 合并提交、手册判定清零、基线刷新

**Files:**
- Commit: 合并提交（全部合并面）＋基线刷新提交（Step 2补写的手册页若有＋`docs/user_manual/SYNC_BASELINE`——基线由下一次手册提交承载；无补写时只动基线文件）
- Test: 手册docs五腿（pytest＋build/check×en/zh）

**Interfaces:**
- Consumes: Task 2-4的全部工作树编辑（必须全部完成后才落合并提交——录制来源登记、families移植、两处文本改写、`test_impact.py`裁定、改号都在提交之前）。
- Produces: 合并提交哈希（基线刷新的目标值）、判定清零记录、Task 6-7的批次基线、Task 9的roadmap同步源。

- [ ] **Step 1: 落合并提交**

```bash
git add VERSION CHANGELOG.md CHANGELOG.zh-CN.md docs/roadmap.md \
  docs/user_manual/SYNC_BASELINE docs/user_manual/en/specification/index.md \
  docs/user_manual/zh/specification/index.md docs/user_manual/en/specification/library/27-web.md \
  docs/user_manual/zh/specification/library/27-web.md \
  tests/e2e/families/69-web.txt tests/gate_time_reference.txt \
  tests/e2e/stdlib_web_middleware_styles.n tests/e2e/stdlib_web_route_use.n \
  tests/test_compiler/test_module_import.cpp tests/e2e/stdlib_web_form_urlencoded.n \
  tools/test_impact.py tools/test_impact_test.py tools/test_families.txt tools/gate_freshness.py \
  tests/e2e/run_e2e_tests.py tests/CMakeLists.txt \
  docs/dev/web_framework_design.md docs/dev/gate_timing_design.md docs/dev/README.md \
  stdlib/web.n stdlib/http.n stdlib/http/client.n
git commit -F temp/t37_merge_msg.txt
```
（add清单以`git status`实际双改面为准逐文件点名补齐——master带进来的新源文件与语料已在其自身提交里、随合并自动入，此处点名的是我们编辑过的解冲突与复核面，含Task 3判定需要搬移的名称解析文件。`temp/t37_merge_msg.txt`用Write落、无BOM，标题`merge: bring master v0.13.14-0.13.16 into dev as v0.13.17`，正文按当日事实写：并入对象`906dec7c`＝tag`v0.13.16`、四项裁定（范围/发版归属/不等发布/roadmap同步）、处置要点（families移植、`test_impact.py`命名裁定、计时表取master块、门禁挂账迁第13节）、尾行`Co-Authored-By: Claude Code <noreply@anthropic.com>`。）随后：

```bash
git apply temp/t37_readme_other.patch   # 他线14行回工作树（未暂存）
# 回退分支: 本批改过同文件索引区、上下文漂移致apply失败时改用
#   git apply --3way temp/t37_readme_other.patch
# 仍不服从则按补丁文件手工重放14行（内容完整在盘）。终态不变: 他线面原样回位且未暂存。
git status --porcelain   # 期望: 恰6枚他线面＋零合并残留
git log --oneline -1     # 期望: 合并提交（双亲）
```
Expected: 合并提交落成、无未解冲突残留、他线面原样回位且未入提交。

- [ ] **Step 2: 手册同步判定到清零**

`D:/dev/miniconda3/envs/py313/python.exe tools/manual_sync_check.py`按当日基线列待判清单（条数对Task 1 Step 6的实数，约94±3）。对每条提交按五类判定（语言面/标准库面/诊断文案/退出码/ABI为用户可见；master侧条目的判定形态是「确认已被合并树手册页体现」——例：tip的en 27-web页已是新诊断句，确认dev侧编辑没顶回旧句；合并提交自身的用户可见面就是本批手册与CHANGELOG编辑本身）。发现漏写的当场补写（补写页随Step 4的手册提交入库——`report()`按`git log`列条、对未提交改动不可见，基线宣称覆盖到的手册面必须在落基线的同一提交里落盘，否则矛盾被工作树遮蔽、复跑no drift也看不见）。Expected: 判定记录落`temp/t37_sync_judge.txt`，清单清零。

- [ ] **Step 3: build-dev补Release构建＋手册docs五腿**

docs五腿吃build-dev的**Release**二进制，而批内`T2-release-build`腿到Task 6才跑——本步先自建，命令与该腿同款（此后批内该腿为增量no-op）；陈旧Release二进制的典型症状是snippet审计红在master新诊断句上（陈旧ncc不发那些句），不得带旧二进制跑五腿：

```bash
cmake --build E:/cases/nlang/dev/build-dev --config Release
```
随后按既定配方串行跑五腿：pytest＋build/check×（en/zh），PYTHONPATH必带且不加`-I`，二进制取build-dev Release。Expected: 五腿全绿；缩略语自查与snippet审计对改动页逐页跑过。

- [ ] **Step 4: 刷新基线**

```bash
D:/dev/miniconda3/envs/py313/python.exe tools/manual_sync_check.py --update
git add docs/user_manual/SYNC_BASELINE
git status --porcelain -- docs/user_manual   # 期望: 仅Step 2补写页逐名列出＋基线；多出任何他线面先取证归属
git add docs/user_manual/en/<补写页> docs/user_manual/zh/<补写页>   # 按Step 2判定记录逐文件点名；无补写时整行跳过（Global Constraints逐文件点名纪律）
git commit -m "docs(manual): <补写主题> and advance the sync baseline to <合并提交短哈希>"
```
Expected: 新基线值＝合并提交哈希；该提交＝Step 2补写的手册页＋基线（无补写时只动基线文件，信息相应改`chore(manual): advance the sync baseline to …`）；随后复跑判定确认no drift。

### Task 6: 首轮批次（计划内红仅限时计守卫）

**Files:**
- Create: `temp/t37_batch1/`（junit、各腿日志与`.gate`文件、计时录制产物）

**Interfaces:**
- Consumes: Task 5的合并提交（工作树＝已提交状态，仅余他线6枚面，逐名同Task 1 Step 1清单——含暂态的`grep.exe.stackdump`，若已自行消失则以执行时点porcelain实数对该清单核）。
- Produces: ctest-Debug/IDE/ASan三块的整块重录junit；正式批的腿单基线（e2e×3与ctest-Release沿用master块，见计划期裁定）。

- [ ] **Step 1: 三腿树重configure＋全量重建（可并行）**

合并checkout重写过mtime；CTestTestfile是configure期快照。三树**全部构建Debug配置**——`gate_tier.sh`的ctest腿硬编码`-C Debug`（合并树＝master版行锚`:401/:564/:796`；dev自分叉未碰该文件）、ASan e2e腿吃各树`/Debug/`二进制、新鲜度前置腿按`IDE_TREE:Debug`/`ASAN_TREE:Debug`查；build-ide/build-asan只建Release会让前置腿第一腿即红中止整批。build-dev的Release由批内`T2-release-build`腿自建（Task 5 Step 3已预建则此处增量）。三树：`E:/cases/nlang/dev/build-dev`、`F:/nlang-builds/dev/build-ide`、`F:/nlang-builds/dev/build-asan`，各先裸configure再`cmake --build <树> --config Debug`全量构建（并发MSBuild用原生`--parallel`，不经`--`转斜杠开关）。构建后核对每树ctest条目数对参考表相应构型行数：ctest-Debug差＋3、ctest-IDE差＋3、ctest-ASan差＋3（dev三新条目无参考行；条目数核对只对这三个无default行的构型有意义）；ctest-Release与e2e各构型的表块是default＋例外行（实测9/8/8/9行，哨兵＋性能条目＋缺省参考），无逐条目完整性期望、守卫不对它们出MISSING。Expected: 条目数核对通过且恰好只差这9行；该树`stdlib/*.npkg`均新于其stdlib源（`nlang_stdlib_package`ALL目标随重建自动刷新；单体`stdlib.npkg`已淘汰、构建主动清除，勿点名它）。

- [ ] **Step 2: 受影响族先绿（Task 3 Step 8未跑则在此补跑）**

Expected: web/http族与import三族、`test_impact_test.py`全绿。

- [ ] **Step 3: 首轮批次**

发布级收口＝**`T2`层**（IDE树ctest、ASan单测、Debug e2e、perf与carrier腿齐全；`T2-lite`是2026-11-26为v0.13.13裁定的简化档——本次两侧各带整线门禁史、非单线收口，不做lite裁剪）。实际调用（判决行与退出码落盘，rc是调用侧echo须tee落盘）：

```bash
mkdir -p temp/t37_batch1
bash tools/gate_tier.sh T2 \
  --master-tree E:/cases/nlang/dev/build-dev \
  --asan-tree F:/nlang-builds/dev/build-asan \
  --ide-tree F:/nlang-builds/dev/build-ide \
  > temp/t37_batch1/batch1.log 2>&1; echo "BATCH1_RC=$?" | tee temp/t37_batch1/batch1_rc.txt
```
腿单（T2装配实测）：三树ctest（Debug）、Debug e2e全清单、asan-e2e-full、`T2-release-build`（build-dev Release）、perf类＋restore、Release e2e、docs五腿、carrier配对守卫、新鲜度前置与预算/排期守卫腿。「断言构建冒烟」无独立腿或ctest条目（两tip实测0枚assert条目）——三树Debug ctest腿就是断言构建的冒烟面（Debug配置断言启用，v0.12.5教训的既有落地形态）。**批次不会中途夭折**：腿装配「所有腿无论先前红绿都跑、批末聚合判决」（`tools/gate_tier.sh`判决循环实测），红腿只影响批末rc。Expected: **当且仅当**`T-guards-complete`报9行MISSING（dev三新条目×三ctest构型）而红，其余各腿全绿；三个ctest构型「条目数−参考行数」各差3；`BATCH1_RC`非0且判决行显示红腿恰为该守卫腿。任何超出此清单的红按真回归处置，修复后本批作废重扫。

### Task 7: 整块重录、重新configure、正式批

**Files:**
- Modify: `tests/gate_time_reference.txt`（整表重录）
- Create: `temp/t37_batch2/`

**Interfaces:**
- Consumes: Task 6**首轮批次**的三份ctest junit（Debug/IDE/ASan各一份）。
- Produces: 对外可报绿的正式批判决；重录后的参考表（581行）。

- [ ] **Step 1: 整块重录三个ctest构型块＋（如需）e2e/Release兜底扫荡**

ctest三块按表头官方序列用**首轮批**自己的junit重录（同一构型一轮之内不混轮；腿集合与表头写明的T1-debug-unit/T1-ide-ctest/T1-asan-unit一致；`record`对无default行的构型增补缺失行——9行由此落表）。junit实际写目录是`gate_tier.sh`的`LOGS`（`temp/tier/gates/<时间戳>-<pid>/`，`:53/:70`实测），`temp/t37_batch1/`只有重定向日志与rc文件——批次目录取法：`ls -t temp/tier/gates | head -1`（目录名＝启动时间戳-`$$`；gate_tier.sh不向stdout打印该路径，`leg_commands.tsv`写在目录内部、不能先于目录已知）：

```bash
D:/dev/miniconda3/envs/py313/python.exe tools/gate_time_check.py record --config ctest-Debug --from-junit temp/tier/gates/<批次目录>/T1-debug-unit.xml
D:/dev/miniconda3/envs/py313/python.exe tools/gate_time_check.py record --config ctest-IDE   --from-junit temp/tier/gates/<批次目录>/T1-ide-ctest.xml
D:/dev/miniconda3/envs/py313/python.exe tools/gate_time_check.py record --config ctest-ASan  --from-junit temp/tier/gates/<批次目录>/T1-asan-unit.xml
```
（录制源＝**首轮批**：本步时点正式批尚未跑；首轮红的是`T-guards-complete`守卫腿、不产junit，三份ctest junit读数不受守卫红污染。）

**e2e×3与ctest-Release沿用master块**（计划期裁定）：`apply_record`实测语义——e2e构型有default行、只为已有行刷新，不为新语料增行（四条新web语料由default行覆盖），故沿用master块不缺行。仅当正式批出现e2e超时/超预算红且取证指向合并代码变慢（非flaky）时，对肇事构型按表头官方序列跑一场批外全清单兜底扫荡再重录该块（命令形态，一轮一场）：

```bash
D:/dev/miniconda3/envs/py313/python.exe tests/e2e/run_e2e_tests.py \
  <树>/src/tools/ncc/<Cfg>/ncc.exe <树>/src/tools/nvm/<Cfg>/nvm.exe <树>/src/tools/ndb/<Cfg>/ndb.exe \
  --config=<Debug|ASan|Release> --record-out temp/t37_batch2/e2e_measure_<cfg>.txt
D:/dev/miniconda3/envs/py313/python.exe tools/gate_time_check.py record --config e2e-<Cfg> --from-measure temp/t37_batch2/e2e_measure_<cfg>.txt
```
（Debug与Release用build-dev相应配置二进制；ASan用build-asan树的`/Debug/`二进制配`--config=ASan`；ctest-Release兜底＝扫荡树`-DNLANG_PERF_TESTS=ON`跑perf＋哨兵，见表头序列。）Expected: 三条record判决行PASS，`RECORD ctest-* updated=<已有行数> added=3`合计恰新增9行；重录表581行（572＋9）；重录的三个ctest块逐块行数＝各自条目数。

- [ ] **Step 2: 全部腿树重新configure**

TIMEOUT帽是configure期快照，重录后必须三树裸configure（零编译）。Expected: 三树configure退码0。

- [ ] **Step 3: 正式批**

重跑Task 6 Step 3同一套腿单。Expected: 全绿；`check-complete`/`check-orphans`/`check-timeouts`三树全过。任一条腿红，整批作废重扫（超时/文档类经取证只单独重跑失败条目）。

### Task 8: 架构师复审

- [ ] **Step 1: 双维复审**

从架构与代码质量两维循环完善（第三方审查，dev会话限1并发子代理），对象＝合并提交与本批编辑面；重点核：roadmap收口成一份且无孤条、双登记未复活、门禁挂账唯一登记面在第13节、中英成对、families移植四行齐全＋注释块新措辞在位、`test_impact.py`裁定行在位、门禁工具四族行齐全、计时表整表同轮（逐块`form`列核录制轮标识）、合并树无泄漏文件。Medium及以上循环到零新发现；仅Low/Info修正后即可收口。

### Task 9: master线roadmap同步

**Files:**
- Modify（master工作树）: `E:/cases/nlang/master/docs/roadmap.md`（仅此一个文件）

**Interfaces:**
- Consumes: Task 5合并提交后的dev版`docs/roadmap.md`（收口后的单一roadmap真源）。
- Produces: master线上一条仅含roadmap的本地提交；收口报告里的通报面。

- [ ] **Step 1: 核对master工作树现状**

```bash
git -C E:/cases/nlang/master status --porcelain
git -C E:/cases/nlang/master log --oneline -2
```
Expected: `docs/roadmap.md`不在其未提交面里（在则停下来，先向用户协调，绝不覆盖另一会话的在途编辑）；master HEAD记录在案（若已前进到`906dec7c`之后，仅记录、不阻塞——roadmap同步以dev收口版为源，与master的其他前进无冲突）。

- [ ] **Step 2: 覆盖并提交**

```bash
cp docs/roadmap.md E:/cases/nlang/master/docs/roadmap.md
git -C E:/cases/nlang/master add docs/roadmap.md
git -C E:/cases/nlang/master commit -m "docs(roadmap): sync the merged roadmap from the dev line"
```
（提交信息正文简述来源「mirrors the dev-line roadmap as of the v0.13.17 merge」，注明dev版roadmap引用的`docs/dev/stdlib_module_split_design.md`与`docs/dev/http_pkg_split_design.md`在master分支尚不存在、悬空引用由master线自己的dev合并点消解＋尾行署名；只提交，绝不推送。）Expected: master侧提交落成且仅含该文件；`git -C E:/cases/nlang/master show --stat HEAD`核实；悬空引用列入收口报告。

---

## Self-Review记录（写作时自检，非第三方审查替代）

- **Spec覆盖**：第一节完成判据（含master roadmap同步）→Task 5-9；第二节前置与裁决原则→Task 1（README舞步）、计划期裁定；第三节第一类10文件→Task 2逐文件（manifest→families移植、test_impact裁定新增步骤）、第二类→Task 3（runner与门禁工具族审计新增）；第四节版本裁决→Task 2 Step 2/7＋Task 4（NCU 2.32、0.13.16发版归属）；第五节门禁两批→Task 6-7（腿不夭折事实入Step 3）；第六节执行顺序1-8→Task 1-5、6-7、8、9；第七节→收口报告转呈。
- **占位扫描**：无TBD/TODO；所有改写给出逐字目标文本或逐字判据；所有命令给出可执行形态。
- **一致性**：`906dec7c`/`ab729541`/`7250e51a`/行数572/581/9行MISSING/六段CHANGELOG在全文一致；README舞步的先后（Task 1存补丁→Task 4编辑→Task 5 apply回）三处表述一致；Task 2 Step 11与Task 3 Step 8对`test_impact.py`新行为的表述一致。
- **评审循环**：2026-12-07第三方评审第二轮13条发现（5H/4M/4L）全部核实并落修——三树Debug配置、e2e录制输入官方形态、受影响族真条目名与runner形态、`test_impact_test.py`直接执行驱动＋先红后绿、porcelain`UD`、docs五腿前置Release构建、裁定注释只写已证事实＋17源缺口入通报、`T2`层实参落纸＋断言冒烟归属Debug腿、六份文档、6枚他线面、roadmap悬空引用注明、补丁apply回退分支。重录范围另立计划期裁定（三ctest块重录、其余沿用master块＋兜底扫荡命令形态）。2026-12-08第三轮（含真合并预演树实测）：r2的13条判定10resolved/3partial/0unresolved，partial三条与新猎6M/5L全部落修——junit录制源统一首轮批（三处「正式批」措辞）、porcelain恰11行＝10UU＋1UD、`test_impact.py`两处幸存旧注释同批改写（`grep 'core substring'`清零）、`git rm tests/e2e/manifest.txt`解除UD、add清单补`test_impact_test.py`、module_import族IDE树早预警（build-dev恰2条＋build-ide恰1条）、先红恰1条（stabilize_copy已dev值）、junit真实写目录`temp/tier/gates/<批次目录>/`、「恰6枚」前提补两文档先提交、Step 9验收grep行首锚定；spec完成判据同步改「需补行的构型在合并树重录」。2026-12-08第四轮（2M/8L全部核实采纳）：http半边e2e快速跑补齐（64/65两族文件命令）、Task 5 Step 2补写页入Step 4手册提交（`report()`对未提交改动不可见）、批次目录取法改`ls -t temp/tier/gates`、stdlib.npkg幽灵文件两处改per-domain措辞、裁定片段补`continue`、test_impact_test.py第三处幸存注释同批改写（`grep 'literal ctest'`清零）、改号计数九处→十处、spec SYNC「实判11条」改与工具行为同宽（91条全量列条）、dev侧枚举补`8ae10ef6`、gate_tier行锚换合并树版:401/:564/:796；协调者独立发现spec§二.5把分支tip前进当合并对象锚移动的矛盾——合并对象锚＝tag不可变，Task 1 Step 1改钉tag＋分支前进预案（记一笔不重预演）。2026-12-08第五轮（1M/3L核实采纳，收敛轮）：§二.5改tag锚后的下游引用同步——spec§六.1重钉步骤、§六.2merge对象、§二.4泄漏扫描区间、计划期裁定「重判四张面」句全部改合并对象锚口径（＝tag所指提交），预填实测形态更新为tip`7139e62e`（恰2条docs-only、只触generic_constraints_design.md）；Task 6 Consumes他线面5枚→6枚对齐Task 1清单；Task 5 Step 4目录级add改porcelain核对＋逐文件点名（Global Constraints纪律）。
