# v0.15.14+0.14.x双线并入master概要设计（第七次双线合并·范围修正版）

状态：已冻结（两轮评审收敛：轮1 8M/11L/4I全折入、轮2 8M全ADDRESSED零新M判可冻结、3项建议Low顺手闭合；替代已作废的v0156_master_tensor_merge_design.md——其范围漏dev线0.15.6–14）
日期：2026-12-24
事实底座：`temp/v156/facts_base.md`

## 一、任务范围（用户指令2026-12-24钉死）

「将0.15.14及之前的版本，以及tensor-simd的修改，都合并到master分支。」

- **0.15.14及之前的版本**＝dev线承载的验证线v0.15.1–v0.15.14（Codex并行会话交付，dev VERSION=0.15.14，dev已吸收master现值2dca2c13）。
- **tensor-simd的修改**＝tensor-simd分支278提交（0.14.x张量/设备后端线v0.14.1–24＋语言面一致性批次v0.14.25–32＋master吸收stamps 0.15.0/0.15.2/0.15.3＋0.15.0.f1–f3修复批）。
- 合并落点＝master分支（master正本worktree执行）。dev分支「还在修改」（Codex并行会话持），**不要求dev停摆**——合并基取快照时点现值，合并期间dev新推进留dev线自吸收。

## 二、合并拓扑与三方现值

- master=`2dca2c13`（VERSION 0.15.5，12-23），已含验证线0.15.1–0.15.5。
- dev=`e1cb4dba`（VERSION 0.15.14），=master现值＋37提交（验证线0.15.6–0.15.14＋docs收口）。
- tensor-simd=`182ba70e`（VERSION 0.15.0.f3），吸收master至e36abdd7＋dev至bf927fb8窗口。
- **两步合并**：master先并dev（小：37提交、master是dev的祖先——`git merge-base --is-ancestor master dev`实测通过，纯`git merge`必然快进，故**显式`--no-ff`**保留merge commit形态载台账；Step A零冲突由master∈ancestors(dev)结构性保证，非37提交面内协商），再并tensor-simd（大而广：278提交）。或以tensor-simd为第二父直接双并——**裁定：串行两步**（先dev后tensor），每步独立走门禁，失败可回退单步；一步合并的冲突解一次暴露面过大（22文件×双侧实改），违背「从总体上理解问题」。
  - 依据：master侧已含0.15.1–0.15.5验证线，dev侧37提交与之同线连续（06e12269后全是verification推进），冲突概率低；tensor侧对验证线**实现路径**（src/compiler/verification/、Solver/Verification头、语料）零触及（tensor..dev的51提交中验证线实现与语料全部落dev侧；tensor侧触及的tests/verification/README.md为B-1表内双改行）。
- 成版号＝**0.15.15**（用户裁定2026-12-24，spec推荐案甲）：v0.13.24先例模式——合并提交自身立[0.15.15]节（合并版定位一句＋两线并入面按束枚举：tensor 0.14.x设备/语言面线278提交＋dev验证线0.15.6–0.15.14），tensor面细节由其原[0.14.25–32]等节承载、dev验证面由[0.15.6–14]节承载；VERSION=0.15.15、手册index版本行0.15.15。**stamps注记**：tensor侧stamps的VERSION瞬态值曾为0.15.2（97d543fd）/0.15.3（8c197fe0），与master侧已发布的0.15.2/0.15.3数值重叠——stamps无CHANGELOG节无发布故不占发布号；tensor侧已入库文本（tests/verification/README.md「v0.15.3收口时」指称）并入后与master侧验证线0.15.3撞号指称，随批文本清扫（该README节改写为不依赖版本号的指称）。

## 三、Step A：master←dev（验证线0.15.6–0.15.14）

### A-1 冲突面预判（dev37提交 vs master现值）

master现值2dca2c13已被dev吸收（6209f1a8 merge），dev..master=0提交——**dev是master的严格超集**。`git merge dev`在master上无冲突（纯快进语义，但保留merge commit形态以载台账）。
- 裁定：在master上`git merge --no-ff dev -m <台账>`成一merge提交（载「verification 0.15.6–0.15.14」台账）。快进在git默认形态下不产生merge提交，`--no-ff`显式保留两线汇合记录（版本史可读性）。

### A-2 收口面

- VERSION：0.15.14（dev现值直取）。
- CHANGELOG：0.15.6–0.15.14节已在dev侧按序落好，merge无冲突自然携带。
- roadmap：dev侧e1cb4dba已含master同步注记（6209f1a8），直取。
- SYNC_BASELINE：dev现值直取（其锚0.15.14批）。
- 门禁：dev侧已自跑绿（Codex会话交付纪律），master侧吸收后跑**T0影响映射层**（验证线面：verification族＋e2e族）确认零回归——dev树产物可直接复用判决参考，但master树须重跑（行为A/B取证须钉二进制来源纪律）。

## 四、Step B：master(=dev现值)←tensor-simd（0.14.x线278提交）

### B-1 真冲突面（22文件双侧实改，逐文件裁决）

| 文件 | tensor侧改动 | dev/master侧改动 | 裁决 |
|---|---|---|---|
| SnMisc.h | CollectAbstractObligations加generics参数（0.14.32分派批）＋FindSignatureWinner（按签名最近方法）等 | SnClassDecl加Invariants成员（验证线类不变量）＋ContractList | 同文件双成员并集；CollectAbstractObligations签名取tensor侧（**实证**：tensor侧签名带默认参`generics=nullptr`，dev侧两调用点SnClassDecls.cpp:262与ExprResolverNew.cpp:52单参形态语义兼容——默认参走tensor body的非泛型比对臂，与dev侧原单参语义等同；Invariants成员与tensor侧FindSignatureWinner等正交成员并集落位） |
| SnStatements.h | SnAssignStmt张量复合lowering成员（TensorRead/OpFn/WriteFn） | SnAssertStmt::Mode加Invariant/Decreases枚举值 | 正交区段，git自动并后核对 |
| StatementResolver.h | 46行（下标/切片解析扩展） | 3行（合约语句挂接） | 核对dev侧3行落位不与tensor侧46行同hunk |
| StatementResolverTypes.cpp | 16行 | 3行 | 同上 |
| nlang.y | 273行（插值状态机、下标收口、直接初始化退场文法） | 57行（合约文法：invariant/decreases，走TT_Identifier路径非新token） | **高风险**：双侧同改文法区；逐hunk归属后手工重组。**基线已实测**（2026-12-24双侧）：dev树75 s/r＋51 r/r（欠账已清偿落台账，提交在本worktree）；tensor树78 s/r＋51 r/r（roadmap 12-23记录值复核一致，其台账头停12-19的74/51——合并批内补记）；合并树复测后逐state归因，判定口径＝75/51与78/51的冲突族并集、零无法归因新冲突态 |
| ExprResolverMemberFields.cpp | 形参const化@264 | 头注释英文化@1–7（master侧翻译批，e36abdd7后、tensor未含） | 正交自动并（翻译批8文件与tensor改动面零交叠已实测核实；逐文件核对保留为防线） |
| CodeEditor.h | 8行（4处`static const`→`static constexpr`量化@45–53） | 8行（验证报告API/信号8处@58+/205+/232+） | 正交区段（实测），git自动并后核对 |
| run_e2e_tests.py | 244行（设备后端选择/cuda清单通道/OS宽度掩码） | 63行（expected计数＋ASan分片run_shards） | **重叠hunk**（main()基行956–969、1011–1019直接重叠）：逐段手工融合——双侧语义正交（dev并发/计数×tensor设备/掩码）；dev侧「isolated ASan workers with serial HTTP checks」×tensor侧stdlib/http三文件改动存在残余交叉，合并树e2e分诊点名（R-5） |
| CMake两处＋nide CMake | TU/测试名单增项 | 增项 | 行并集（先例），合并后对目录实测 |
| CHANGELOG.md/zh-CN.md | tensor侧[0.15.0.f1–f3]/[0.15.0]/[0.14.25–32]/[0.14.x]各节 | dev侧[0.15.6–14]节已在dev树按序落好 | 按交付日倒序插入tensor侧各节（同日按stamp新者在上，v0.13.24先例）；各节正文原样并入；[0.15.0]系tensor线内过程stamp保留（无撞号） |
| docs/roadmap.md | 0.14.x条目24+/「分支现状与挂账」/0.16.3 GLR裁定（24+/5−） | 验证排期条目（12+/11−）＋0.16.1/0.16.2排期 | **条目级择新**（非日期插序）：0.14.x区双线条目合流为唯一真源；「分支现状与挂账」改写为已归一；0.16.x编号计划**归一**（dev侧0.16.1/0.16.2验证排期×tensor侧0.16.3 GLR裁定及其「GLR就位前新增歧义形状一律走扫描器前瞻」全局约束并存不撞号）；tensor开放挂账（多载体并发硬化、tests/verification全量门禁挂载评估）并入未定版挂账区；年表补第七次合并条目 |
| README.md/zh-CN.md | Linux安装/依赖段等散文新增 | 验证工具作者文档6段 | 节并集融合（无日期节序，散文段落双侧全保留、同主题段取较新） |
| VERSION | 0.15.0.f3 | 0.15.14 | 合并提交置**0.15.15**（§二成版号终裁，用户裁定2026-12-24） |
| docs/user_manual/en/zh specification/index.md | 版本行0.15.0 | 版本行0.15.14 | 同行撞值，取**0.15.15**（§二终裁） |
| SYNC_BASELINE | 锚9340f1fb（class-body批） | 锚6209f1a8（0.15.14批） | 扫描期临时锚合并基e36abdd7各扫两侧基线并集，缺口补齐后--update锚合并提交（见B-5） |
| 计时表 | tensor侧行 | dev侧44317cec/71ea890c重录行 | 键级并集；同键取dev侧值（重录=最新实测） |
| tests/verification/README.md | 双改 | 双改 | 逐hunk归属并集 |

### B-2 正交落位面（单侧改动，git自动）

- tensor-only 774文件（实测796−双侧22；预演以实测为准）：设备后端/CUDA插件/Linux验收/0.14.x语言面/stdlib拆包族——直取tensor侧。
- dev-only 51提交面：验证线实现（src/compiler/verification/、Solver.h、Verification.h）、nide验证报告、verification测试——已在master（Step A并入），tensor侧无同路径文件（验证线路径tensor侧零触及）→自动保留。
- master侧头注释英文化翻译批（ModuleLoaderRecords等8文件）：与tensor侧改动面**零交叠**（实测），正交自动并；逐文件核对保留为防线（头注释英文化不回退）。

### B-3 语义融合风险面

- **R-1 合约文法×张量文法**（nlang.y同区撞）：合并后bison冲突计数重测，逐state归因（v0.13.24先例），任何超并集的新冲突=真融合缺陷。
- **R-2 CollectAbstractObligations双签名**：tensor侧泛型registry参数与dev侧单参调用形态签名合流——dev侧调用点（SnClassDecls.cpp:262、ExprResolverNew.cpp:52）均在tensor侧改动文件内、合并后随tensor版本走；默认参`generics=nullptr`保证兼容（实证），合并后编译即分诊。
- **R-3 分派批×验证线类面**：0.14.32按签名分派＋override必需 vs 验证线类不变量/接口检查语料（tests/verification/）——预分诊已扫master侧语料零override语形、零直接初始化（C-1/C-2降级，见事实底座预分诊节）；合并树上跑验证线自测终诊。
- **R-4 dev线持续漂移**：合并期间Codex会话继续推进dev——Step B以Step A落成时点的dev现值为基，尾差留dev线下轮吸收（dev会话自吸收master现值时自然收敛）。
- **R-5 退出码语义**：tensor侧e2e改动含退出码按OS宽度比较（0.14.16），dev侧验证线e2e语料有101/退出码断言——合并后e2e全量跑分诊。
- **R-6 验证线直接调用解析×0.14.32重载分派**：验证线`InterfaceGoals.h`观察面按**名字**取`FindDispatchWinner`首胜者；tensor 0.14.32后同名重载合法（按签名分派），重载类上的直接调用验证可能对错重载验证（测试照绿、语义错）。合并树验证线自测终诊扩展：同名重载语形扫描＋直接调用解析健全性分诊（重载类上验证结论是否需改用`FindSignatureWinner`或显式拒绝对重载目标验证）；验证面手册句（VerifyCalls节）同批核对。现扫goals.n/solver.n零同名方法（残余为逻辑暴露级非语料级），风险可控但显式分诊。

### B-4 NCU/ABI对账

- NCU两侧=2.36一致（tensor与dev同承v0.13.24），合并无bump。
- NativeHost ABI：tensor线内13→14→16→17，dev/master侧native ABI改动零——**取tensor侧现值17**（master侧无对抗面）。设备ABI=3（tensor roadmap明文「设备ABI取3」），单侧无对抗面，对账面三轴闭合（NCU 2.36/NativeHost 17/设备ABI 3）。
- NCU/ABI地板：合并后`tests/check_*`族自跑确认。

### B-5 手册批

tensor侧已自带SYNC_BASELINE推进（182ba70e锚至class-body diagnostic批）与语言面规格章节；dev侧锚0.15.14验证面。双侧基线不同值不可同时作单锚——**扫描机制**：临时以合并基e36abdd7为扫描锚（或两侧基线并集各扫一遍），合并后跑`manual_sync_check.py --repo .`全量列条（两侧基线以来全部提交逐条判定），缺口补编辑后`--update`锚合并提交。spec index冲突解及缺口补编辑后**逐页跑style单测/snippets审计**（docs五腿的批级跑法归发布批，本批按页预跑——先例同构）。语言面章节以tensor侧交付的规格为准（0.14.26–32已各自同步），验证面以dev侧为准。

### B-6 门禁批

- 三构型**先重新configure**（TESTS=ON全套选项，configure期快照陷阱最高发：tensor新增2个stdlib文件〔stdlib/tensor/device.n、index.n〕npkg拷贝清单、两侧新增TU的CTestTestfile注册、TIMEOUT帽均为configure期快照）**再全量重建**（master树/master-ide/master-asan，Windows）＋T1批。T1切片、计时、families、tier定义**按合并树manifest重生成**（tools/gate_tiers.txt与test_families.txt被tensor单侧改动——T1-asan-subset选择器已含op_tensor_*族）；e2e切片显式含tensor设备CPU族（`E2E_TENSOR_BACKEND=cpu`可在Windows跑）。孤儿ctest扫描与ASan腿VS2022预核随批（先例§四）。tensor侧另有Linux验收盒——Windows门禁面照常，Linux盒不属本批（用户未令，留发布批）。
- 预期计划内红：验证线语料×tensor语言面正字（预分诊已降级、残余面门禁兜底）；计时表新行补录（tensor侧新增ctest条目）。
- gate_selftest全跑（tensor侧动过门禁工具POSIX面）。
- bison冲突台账重测落文法头。

## 五、执行落点

- Step A/B都在**master正本worktree**（E:/cases/nlang/master）执行。本dev worktree只作盘点/文档宿主，不落合并。
- **roadmap三线同步（用户裁定2026-12-24）**：合并定稿后的`docs/roadmap.md`以master合并树终值为唯一真源，三线同步协议钉死：
  - master侧随合并批自然携带。
  - **tensor-simd侧**：分支已归一（无并行会话持有），在其HEAD落镜像提交——以master终值整体替换docs/roadmap.md的普通提交。
  - **dev侧**：Codex并行会话持有，落点协议＝**先探测dev会话静默窗口**（ListAgents查其状态/其工作树git status），静默则以「master终值整体替换roadmap」落镜像提交于其当前HEAD之上；若dev侧roadmap自合并基后有新改动（合并后推进），先做内容合并（dev新条目择新并入master终值形态）并把合并结果**先回填master、tensor-simd镜像**（回填master侧为追加普通提交；tensor-simd镜像若已落且回填改其内容则重落一次，**时序＝tensor镜像以回填后的最新master终值为基**）**再落dev侧**——**验收为时点不变量**：三树镜像全部落地时点roadmap一致；dev后续推进会自然打破字节一致，由下轮吸收收敛，不视为验收破坏。dev会话忙碌无法介入时，镜像提交**交Codex会话代落**（向其发roadmap镜像任务），不阻塞本批其余收口。
  - 镜像形态统一`docs(roadmap): mirror the merged roadmap`（v0.13.18先例520ef9b1形态）。
- 合并提交本地落成；**推送、tag、部署另请授权**（纪律先例）。
- tensor-simd分支保留（远端不动）；dev分支不动（Codex会话持有继续工作，roadmap镜像提交除外——该提交属用户明令的三线同步面）。

## 六、实施任务概览

1. 执行日核实三方HEAD仍为钉锚值（master=2dca2c13、dev=e1cb4dba快照、tensor=182ba70e）＋fetch重演预演——漂移即按spec原则补裁决；泄漏扫描腿（docs/superpowers/CLAUDE泄漏，三树，先例§二）
2. Step A：master `merge --no-ff dev`（结构性零冲突）＋T0验证线面门禁
3. Step B预演：merge --no-commit盘点实际hunk清单与形态
4. B-1表逐文件解冲突（22文件）
5. 台账/版本收口（VERSION按§二终裁、CHANGELOG插序、roadmap条目级择新合流、SYNC_BASELINE锚机制）
6. bison冲突计数重测＋文法头台账（dev基线75/51已落账；tensor侧台账头在合并树补记78/51由来）
7. NCU/ABI对账确认（B-4三轴）
8. 静默丢失双向扫描——hunk归属只认`git merge-file --diff3`三方重建；git报干净≠无丢失，第二类扫描对「一侧零差异」文件同样过。点名清单（先例§二按本合并裁剪）：双侧新增TU符号碰撞（tensor 774新增×dev 103新增的链接面）、CMake TU清单与stdlib拷贝清单对目录实测、families/tiers行集、gate_python解析器站点、计时表行集、手册index交叉引用、roadmap节序；opcode/NCU wire面双侧零改动（注记豁免）。
9. Step B合并提交（本地）
10. 三树重配置＋全量重建＋T1门禁批（B-6）
11. 手册批（B-5）
12. 双维第三方审核
13. roadmap三线同步镜像（§五协议）＋收口报告（推送/tag待授权）

## 七、验收面

- Step A/B各自冲突标记清零；工作树构建绿
- T0（A后）/T1（B后）门禁全绿，计划内红按裁决收口
- bison冲突计数=两侧并集形状，零新冲突态（或逐state归因落台账）
- manual_sync_check no drift；计时表键级闭合；gate_selftest全绿
- 双向静默丢失扫描零未裁决
- 第三方双维审核零Medium+未处置
- CHANGELOG版本史完整：0.13.x系、0.14.0、0.15.1–0.15.14、0.14.1–0.14.32、0.15.0 stamps各节按交付日序在列
- **roadmap三树镜像落地时点字节对拍归零**（master/dev/tensor-simd的docs/roadmap.md内容一致；时点不变量——dev后续推进自然打破，下轮吸收收敛，非验收破坏）

## 八、风险（B-3外）

- **R-A dev漂移窗**：Step B执行期间dev再推进——吸收基线锁定e1cb4dba快照，尾差不阻塞；落账后告知dev会话master现值。
- **R-B tensor侧278提交未全知**：预演冲突面22文件是三方diff推演，实际merge可能多/少——以预演实测为准修订B-1表（实施计划首任务）。
- **R-C Linux验收盒不在Windows门禁面**：CUDA插件Windows Debug链接（0.14.20钉/MD）与盒验收留发布批，本批Windows面全绿即过。

## 九、待用户确认（集中列）

1. ~~成版号~~ **已裁定（用户2026-12-24）：0.15.15**（案甲，v0.13.24先例模式＋CHANGELOG[0.15.15]合并节）。
2. **Step A merge形态**：`--no-ff`留merge提交（spec裁定，如倾向快进可改）。
3. **dev侧roadmap镜像落点协议**（§五）：静默窗口直落／Codex会话代落／内容合并回填三选一（spec默认：静默直落，忙碌则交会话代落）。
4. **Linux验收盒**：不属本批（Windows面全绿即过），随发布批（R-C）。
