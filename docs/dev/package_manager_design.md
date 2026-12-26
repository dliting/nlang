# 包管理器（v0.16.25）概要设计

状态：初稿（2026-12-26）。按用户指示以自主开发流程推进：远期特性实施优先级P1（2026-12-26排定，见roadmap「实施优先级」），不交互，各阶段裁定由本文记录理由。版本原定0.17.x系列首版v0.17.0；交付时按用户指示改记0.16.x线首个空槽v0.16.25（0.16.21至0.16.24为验证线预约槽，版本槽位即成版号的既有裁定，编号倒挂系并行既态），0.17.x编号让出。

## 一、问题

包产物线（v0.13.12 F1）交付了分发容器：`.npkg`自描述、成员表真源、点分子模块编译期消费、传递闭包、native成员。缺的是容器之上的一层——**包从哪来、版本怎么选、依赖怎么声明**：

1. **无依赖声明**：`.nproj`只有`<Sources>`、`<ImportPaths>`、`<Natives>`。第三方库的引用靠手工`-I`指向，路径写死，换机器即断。
2. **无版本**：`.npkg`文件名不参与解析（F1裁定D1，成员表是真源）。没有版本寻址层，同名包无法在搜索路径上共存（跨包重复成员诊断直接拒绝），升级等于手工换文件，且消费者无从知道自己用的是哪一版。
3. **无传递解析**：A依赖B、B依赖C时，装A的人必须知道C。编译期闭包（DiscoverLibraryUnits与产物臂不动点）能找到**已加载**的传递单元，但「该加载哪个文件、哪个版本」仍是人工拼`-I`。
4. **无标准分发形态**：把一个`.npkg`交给使用者的动作没有约定（放哪个目录、叫什么名字、它的依赖信息随不随行）。

用户类比沿F1既定：`.npkg`↔jar、`.ncu`↔.class。本设计补的是maven仓↔jar之下那层：坐标（name@version）、依赖声明（manifest）、解析（resolver）、落盘（store）、定版（lock）。

## 二、术语与模型

- **清单（manifest）**：包的身份与依赖声明。有两个面：工程面是`.nproj`的`version`属性＋`<Dependencies>`块；容器面是内嵌的manifest成员（格式1.2，XML字节）。发布时由`ncc build -p`从工程面序列化内嵌，一个包一份权威副本（jar的MANIFEST.MF先例）。
- **版本**：三段式`MAJOR.MINOR.PATCH`，无预发布段。
- **约束（range）**：`1.2.3`（精确）、`^1.2.3`（兼容：`>=1.2.3 <2.0.0`；`^0.2.3`即`>=0.2.3 <0.3.0`；`^0.0.3`即`=0.0.3`，npm规则）、`*`（任意）。三形态之外报错。
- **注册表（registry）**：版本化包的目录布局，v1为本地目录（多注册表、先到先得）。网络注册表递延，接口形状见D4。
- **商店（store）**：工程内`<projectDir>/packages/<name>/<version>/`，安装的落点，每目录恰一个`.npkg`。
- **锁（lock）**：`<projectDir>/nlang.lock`，解析结果的确定性记录；ncc/nvm只消费锁，不做解析、不碰注册表。

## 三、设计裁决

**D1 版本与约束语法**：版本为三段非负整数（u32域，无前导零），约束三形态（精确、兼容、任意）。语法错误在两个入口尽早报出：`.nproj`装载时（与重复`<File>`同级的具名诊断）与npkg解析约束时。兼容段语义对齐npm（含0.x两段特例），用户心智模型现成。

**D2 清单位置与形态**：依赖声明进`.nproj`，不另立文件：

```xml
<Project name="mylib" version="1.2.0">
  <Sources>…</Sources>
  <ImportPaths>…</ImportPaths>
  <Natives>…</Natives>
  <Dependencies>
    <Dep name="json" range="^1.0.0"/>
  </Dependencies>
</Project>
```

理由：工程描述单文件（NIDE既有.nproj读者顺带兼容——新节是加法，实施时验证NIDE对未知子元素的容忍度）；依赖即工程事实，与`<ImportPaths>`（手工引用）同层表达恰成对照。`version`属性可选：声明了才会内嵌manifest、才可发布；**程序工程**（有入口、不发布）只写`<Dependencies>`不写`version`完全合法。约束语法与版本合法性在`ProjectFile::Load`校验，`<Dep>`重名（同工程两个同名依赖）按重复`<File>`同规则拒绝。

内嵌manifest成员为XML字节（tinyxml2两端共用），根元素`<Manifest name version>`，子节同`.nproj`的`<Dependencies>`。序列化确定化：依赖按名排序、固定行式、LF。成员键定`package.manifest`（与native成员键`nlang_net.dll`同类——理论上可与某单元路径撞名的形式代价已知，写入器重名拒绝兜底；manifest成员不参与导入名解析，与native成员同规则）。**内嵌条件＝工程声明了version**；无version不内嵌。

**D3 容器格式1.2**：格式minor 1.1→1.2，成员种类加`Manifest = 2`。行布局不变（kind字节自1.1已存在），minor提升是纪律动作：读取器拒绝`minor > 当前`、旧二进制遇1.2包按版本具名拒绝——「新包在旧工具上大声失败」优于静默丢manifest，与1.0→1.1同裁定。写入恒用当前格式（既有纪律），故交付后所有新产`.npkg`均为1.2、是否带manifest成员由D2条件决定。读取器接受{1.0, 1.1, 1.2}；kind字节的未知值拒绝是既有守卫（ParseMemberKind），扩枚举后自动覆盖。导入名解析面只答Unit种类成员（既有HasUnitMember契约），实施时核对运行期闭包walk的成员迭代同样按kind过滤（native成员既已如此，manifest成员蹭同一条规则）。

**D4 注册表模型**：本地目录布局：

```
<registry>/<name>/<version>/<name>-<version>.npkg
```

版本目录名必须解析为三段版本，否则跳过（杂散目录不阻断扫描，与搜索路径跳过非`.npkg`文件同哲学）。**内嵌manifest是身份权威**：安装时路径处的name@version与内嵌不一致＝注册表损坏，具名报错（防手工挪目录错位）。发布同名同版本再次进入＝拒绝（版本不可变，npm先例；覆盖需先删，不做`--force`）。无索引文件（按需扫描，目录即索引）。多注册表：`NLANG_REGISTRY`环境变量（平台分隔符路径表，复用SplitSearchPathEnv）＋可重复`--registry`旗标，**合成次序＝旗标在前、环境在后**；同名同版本多注册表并存时**先到先得**（镜像语义，与搜索路径首胜同哲学），版本候选集取并集。网络注册表递延：本设计把注册表消费收在两个操作里——「列name的全部可用版本」「取name@version的包文件」——实施为对目录的两个纯函数，URL后端日后按同一对操作接入。

**D5 解析算法**：npm形贪心、约束单调累积、遇收窄重展开：

- 状态：`constraints[name]`（约束集，只增不减）、`pin[name]`（已选版本）、`expanded`（已展开的name@version对集）。
- 事件两个：`AddConstraint(name, range, requirer)`与`Expand(name, version)`。根manifest的依赖按序入队AddConstraint；处理AddConstraint时把约束并入集，重算「满足约束集全部条件的最高版本」：无解→冲突具名报错（点名全部需求方与各自约束）；有解且不等于当前pin→收窄pin、入队Expand。处理Expand时，该name@version未展开过则读其内嵌manifest、把它的依赖按序入队AddConstraint（requirer记此包）。
- 终止性：约束集单调只增，每次增后重算的最高满足版本只降不升（可行域单调收缩），故每个name的pin构成严格下降链、展开次数有界，事件总量有限。
- **依赖环合法**：包级a→b→a不拒（NLang的环检测以单元为单位、编译期为权威——单元不环的包级环是真实合法形态，如a的x导入b的y、b的z不导回）。算法对环安全：同一name@version只展开一次，约束按name累积。
- 处理次序确定化（FIFO入队＋manifest内依赖按名排序），注册表扫描按版本降序枚举——解析是（根manifest, 注册表内容）的确定函数。
- **已知局限（诚实登记）**：pin由v1降至v2后，v1曾贡献的子约束不回收（npm同病），钻石收窄形态下可能报出一个更聪明算法能避开的冲突。修法＝PubGrub级解析器，出现真实案例再立项；用户侧以精确约束可完全绕开。递延锚登记于roadmap 0.17.x条目。

**D6 商店与锁**：安装落点`<projectDir>/packages/<name>/<version>/<name>-<version>.npkg`（锁旁即`.nproj`所在目录）。版本子目录每目录恰一包，天然无同目录重复成员问题，多版本共存而搜索路径只暴露锁选中的那个。锁格式（XML，tinyxml2）：

```xml
<Lock depsHash="...">
  <Pkg name="json" version="1.2.0" checksum="..." origin="..."/>
</Lock>
```

条目按名排序。`checksum`＝整个`.npkg`文件的FNV-1a 64（容器成员校验和同实现；防意外损坏与安装期漂移的观测面，非安全原语——沿phase6 §10既定立场）。`origin`＝来源注册表目录（溯源展示用）。`depsHash`＝`.nproj`依赖块规范形（名排序、每行`name@range`）的FNV-1a——工程名与version不入哈希（它们不影响依赖解析结果，改名/改版不该使锁过期）。

**install总是重新解析**（注册表在本地、解析廉价；确定性使重复安装幂等），然后fetch（注册表首胜者→商店拷贝；已存在且校验和同则跳过拷贝、异则覆盖）并重写锁。不做`--refresh`（无快路径可省）。**ncc/nvm只读锁不解析**：编译器纯度与构建确定性（编译期不做注册表IO）。

**D7 搜索路径新层**：`SearchPathInput`加`packageDirs`层，位于Project（`<ImportPaths>`）与Local（工程目录）之间，层标签`project packages`：

```
-I > project ImportPaths > project packages > local > NLANG_PATH > system
```

理由：显式`-I`可压制依赖（调试时以本地构建顶掉商店版）；工程自述的引用路径高于代理解析的依赖；依赖高于环境与系统层。**包名与stdlib领域包撞名时，Packages层在System之上→商店版压制stdlib同名包**——这是特性不是缺陷（对stdlib做版本化覆盖是合法用例），文档明示。ncc工程模式装载`.nproj`后：有`<Dependencies>`→读旁侧`nlang.lock`，校验depsHash（不符＝依赖已变）与每条目商店文件在位，然后把`packages/<name>/<version>`逐条目注入packageDirs层；锁缺失、过期、文件缺位均`EXIT_TOOL_FAILURE`具名报错，文案指向`npkg install`。无`<Dependencies>`时锁（若存在）被忽略（删节不应断构建）。**编译即运行自动获益**：`ncc -p`的装载搜索目录沿用m_ImportDirs，进程内执行不走额外配置。进程外执行：`nvm <pkg> --lock <nlang.lock>`（锁的父目录即商店根），`ncc run`同构；裸`nvm pkg.npkg`行为不变。`--verbose`清单带新层标签。

**D8 npkg工具面**：新C++工具`src/tools/npkg`（命名与ncc/nvm/ndb同族），链接nlang_pkg＋tinyxml2，随既有ASan sweep与打包闭包。三命令＋版本：

- `npkg install -p <project.nproj> [--registry <dir>...]`：解析→fetch→写锁→打印解析结果（按名排序，直接/传递标注）。
- `npkg publish <file.npkg> --registry <dir>`：读内嵌manifest定身份→拒绝重复版本→拷入注册表布局。无内嵌manifest（旧包或未声明version的工程产物）具名拒绝。
- `npkg list -p <project.nproj>`：按锁列出（锁不存在则报错；不做无锁解析的隐式路径）。
- `npkg --version`。

失败一律`EXIT_TOOL_FAILURE`（1），无诊断外的第二个退出码面。`-p`必填显式（不猜cwd里的`.nproj`）。

**D9 代码布局**：新库`src/pkg`（目标`nlang_pkg`），头文件`include/nlang/pkg/`：

| 文件 | 职责 |
|---|---|
| `VersionRange.{h,cpp}` | 版本三段解析、约束三形态解析与满足判定 |
| `Manifest.{h,cpp}` | 内嵌manifest序列化/解析、depsHash规范形 |
| `ProjectFile.{h,cpp}` | **自src/tools/ncc迁入**并扩展version＋`<Dependencies>`（一个.nproj读者，ncc与npkg共用；避免第二套解析器） |
| `LockFile.{h,cpp}` | 锁读写与校验 |
| `Registry.{h,cpp}` | 目录布局扫描（列版本/取包），D4的两操作 |
| `Resolver.{h,cpp}` | D5算法 |

ncc main改为链接nlang_pkg取ProjectFile；`BuildParams`加`m_manifestMember`（字节，空＝无）——**编译器对清单语义零知识**（ncc main用Manifest序列化填充，ModuleBuilderUnits在PackNativeMembers旁加PackManifestMember按字节入容器），层边界保持nlang_compiler不依赖nlang_pkg。nvm链接nlang_pkg实现`--lock`。npkg链接nlang_pkg。新文件遵守source size guard（≤500行/文件、≤50行/函数，npkg的main按命令拆分TU，解析器按事件处理拆分）。

**D10 版本槽位与文档面**：roadmap「版本一览」的包管理器一节v0.16.25一行（设计即本文）；交付时状态翻「已交付」、VERSION盖0.16.25、CHANGELOG双语记录（版本号按交付时用户指示改记0.16.x，见状态行）。文档面：用户手册新页`cli-tools/npkg.md`（中英成对）；`specification/formats/28-npkg.md`格式1.2节；packages.md/developing-libraries.md依赖声明节；ncc.md（搜索层与`--verbose`标签）、nvm.md（`--lock`）各补。NIDE集成递延（IDE面板后议，仅保证`.nproj`新节不破坏其装载）。

## 四、落地顺序（依赖序）

1. **nlang_pkg地基**：VersionRange＋Manifest＋LockFile＋ProjectFile迁入与扩展（含既有test_ncc工程文件测试的迁移核对）。可独立停靠（ncc此时仅换链接不动行为）。
2. **容器格式1.2**：kind枚举扩展、写入minor提升、ncc内嵌manifest成员。回归护栏：既有包全绿、旧格式1.0/1.1读取不回归。
3. **解析器与npkg**：Registry扫描＋Resolver＋npkg三命令。此时publish→install→手工`-I packages/...`已可用。
4. **ncc/nvm锁消费**：搜索路径新层＋`nvm --lock`＋诊断。闭环成立。
5. **测试全量与文档**：单测矩阵补齐、e2e语料、手册页、CHANGELOG、roadmap翻转。

## 五、验收面

- **单测（tests/test_npkg，链接nlang_pkg）**：版本/约束解析矩阵（合法三形态、前导零、四段、未知符号、`^0.0.x`特例、`^0.x.y`特例）；满足判定边界（`^1.2.3`对1.2.3/1.9.9/2.0.0）；Resolver场景（单依赖、传递链、钻石同版、钻石收窄重展开、冲突具名报错含双方需求方、依赖环合法收敛、注册表缺失具名报错含搜索清单、多注册表首胜、候选集并集、杂散目录跳过、路径与内嵌manifest不符报错）；锁往返（写读一致、depsHash敏感度——改一个range即变、改名/version不变）；manifest序列化确定化（同输入两写字节全同、依赖排序）；ProjectFile新节（合法装载、range坏诊断、version坏诊断、`<Dep>`重名拒绝、无Dependencies旧工程零回归）。
- **容器**：1.2往返（manifest成员读出与写入字节全同）；kind未知值拒绝；1.0/1.1包读取回归；导入名解析不答manifest成员（`import package.manifest;`不可达，负例钉）。
- **e2e（tests/e2e/pkg_manager/，run.py模型，ctest传ncc/nvm/npkg三路径，全scratch目录）**：发布两个包→工程`^`依赖安装→`ncc -p`编译运行出正确值；传递依赖（只声明顶层，间接单元自动闭包）；收窄重展开（两包对同一依赖不同约束→锁记共同满足版）；冲突诊断（约束无交集→exit 1、文案点名双方）；锁过期诊断（改`.nproj`后直接`ncc build -p`→exit 1、文案指向install）；install幂等（二连install字节不漂移）；publish重复拒绝；`nvm --lock`运行；多注册表首胜（同name@version两注册表不同内容→安装取前者且锁origin记之）；升级路径（注册表加新版→install→锁跳新）。
- **工程面**：ctest注册新目、e2e既有门禁全绿、source size guard绿、layering guard绿、文档strict绿、打包闭包含npkg、CHANGELOG双语、VERSION。

## 六、风险与边界

- **贪心解析的已知局限**见D5（收窄后旧约束残留），登记为递延，触发条件＝真实误报案例。
- **FNV-1a非安全原语**：锁校验和的威胁模型是意外损坏与安装漂移，非对抗性篡改——与容器成员校验和同一立场（phase6 §10），不引入SHA。
- **网络注册表递延**：本地目录先行；两操作接口（D4）是日后URL后端的接缝，不在本版做任何网络代码。
- **stdlib不迁移**：标准库走既有分发（安装包内嵌、FindStdLibDir定位）；包管理器是第三方生态层，stdlib领域包的版本化仅作为撞名覆盖特性存在（D7），不做stdlib的注册表化。
- **NIDE递延**：仅验证`.nproj`新节不破坏装载；包管理UI后议。
- **Windows大小写**：注册表扫描与商店布局的键比较按既有DedupKey哲学（NTFS大小写折叠）处理实施细节；包名规范式（`[A-Za-z0-9_][A-Za-z0-9._-]*`）排除路径分隔与空白，杜绝目录逃逸。
