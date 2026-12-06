# 依赖与「不重复造轮子」

这份文档定两件事：**哪些活交给别人，哪些活必须自己干，以及判断的依据是什么。**

它存在的实际原因：每次选一个库都要重新吵一遍"用现成的还是自己写"，吵完还没留下记录，下次接着吵。把判断标准写死，后面每个选型都有依据可引。

## 1. 原则：分清"别人的责任"和"我们的责任"

正确的说法不是"能用现成的就用现成的"。那是懒，会把项目变成一堆库的胶水，最后出问题谁都不好查。

正确的说法是：

> **凡是"已经有人把它做成公共基础设施、且做对了"的部分，一律用现成的；凡是"决定这个产品为什么存在"的部分，自己写。**

对 MusicPlayer3 来说，分界线很清楚：

| 属于别人 | 属于我们 |
| --- | --- |
| 把 MP3/FLAC/DSD 变成 PCM | 让两首歌之间没有间隙、按你的耳朵调 EQ |
| 把 PCM 送进声卡、协商采样率 | 决定"采样率优先于 gapless"这个取舍 |
| 字符编码检测、Unicode 归一化 | 用什么规则判断"这两条记录是同一首歌" |
| 数据库引擎、B 树、事务 | 表怎么设计、同步怎么合并 |
| 媒体通知、锁屏、蓝牙按键 | 播放队列的顺序语义 |
| 客户端渲染、动画曲线 | 界面长什么样、信息怎么组织 |

右栏空着的话，这个项目就没有存在的理由。左栏自己写的话，就是在浪费生命。

## 2. 判定标准：引入一个库之前问四个问题

1. **它解决的是不是我的核心问题？** 是 → 自己写。不是 → 用现成的。
2. **它是不是被大量项目在同类场景下用过？** 一个人维护、star 三千、两年没提交 → 不用，即使它能用。
3. **许可证是否与 GPL-3.0 相容？** 见 §5。不相容 → 直接排除，不必再评估。
4. **它退出时我有多痛？** 会在接口里扩散到十处的（比如渲染框架）要谨慎；只在一个函数里用一次的（比如编码探测）随便换。

第 4 条决定我们**用什么方式隔离依赖**：所有第三方库都只能出现在 `core/src/` 的某几个 `.cpp` 里，头文件不外泄。`core/include/mp3/` 下面一行 `#include <libavcodec/...>` 都不许有。这样换库的时候，改动范围是可预期的。

## 3. 依赖清单

### 3.1 Core 层

| 依赖 | 许可证 | 用途 | 为什么是它 | 考虑过但没选 |
| --- | --- | --- | --- | --- |
| **FFmpeg**（libavformat/libavcodec/libavutil/libswresample） | LGPL-2.1+（`--disable-gpl`） | 解码全部格式 | 唯一能覆盖从 MP3 到 DSD、APE、WavPack、DTS 的完整解码栈；libmpv 能做的它都能做，反过来不成立 | libmpv（GPL 主体、无交叉淡化、是"整机"不是零件）；dr_libs（格式太少，无 APE/DSD）；miniaudio 自带解码器（只够 WAV/FLAC/MP3 子集） |
| **miniaudio** | 公有领域 或 MIT-0（二选一） | 音频设备封装 | 单头文件、零构建成本、后端覆盖 WASAPI（含独占）与 AAudio/OpenSL | PortAudio（老牌但构建麻烦、Android 支持弱）；自己写 WASAPI + AAudio（两套平台代码几百行，收益为零） |
| **TagLib**（2.3.2；Windows 走 pkg-config，Android 用源码 vendor 进 `third_party/taglib/`） | LGPL-2.1 或 MPL-2.0（双许可，取 LGPL 分支） | 读写元数据与封面，**两端同一个后端** | 标签格式支持最全（ID3v1/v2、APE、Vorbis Comment、MP4、ASF），**且能写**——我们要做编辑标签（T-B07），也要读封面（T-C09） | 只用 FFmpeg 的 metadata（读可以，写不行，它把标签当通用字典不是领域模型，而且和 TagLib 的解析规则一旦分叉，同一首曲子在两端的标题/音轨号会不一样） |
| **SQLite**（3.54.1；Windows 走 pkg-config，Android 用源码 vendor 进 `third_party/sqlite/`） | 公有领域 | 曲库 | 唯一合理选择：单文件、零运维、事务可靠、跨平台一致。**Android 必须 vendor**：NDK 28.2 的 sysroot 里没有 `sqlite3.h` 也没有 `libsqlite3`，而 `/system/lib64/libsqlite.so` 是平台私有库、不在 NDK 稳定 ABI 内，链接它等于赌下一个系统版本。vendor 的是官方 amalgamation（`sqlite3.c` + `sqlite3.h` 两个文件，9.6 MB 源码），编进 `libmp3jni.so` 后 arm64 只涨 **+0.75 MB**（20 MB 预算的 3.75%） | 自己写存储（自杀）；LMDB（无 SQL，统计查询要手写）；链系统 `/system/lib64/libsqlite.so`（私有 ABI，见左） |
| **utf8proc**（2.12.0，源码 vendor 进 `third_party/utf8proc/`，静态编进 core） | MIT | NFC/NFKC 归一化、大小写折叠 | `name_norm`（DATA_MODEL §3.1）需要 NFKC + 全量 Unicode 大小写折叠。**Unicode 大小写映射表有两千多个条目且随 Unicode 版本变**——自己维护是纯负债 | 自写映射表（版本跟进是大坑）；ICU（正确但约 30 MB，见 §4） |
| **uchardet** | MPL-1.1 / GPL-2.0+ / LGPL-2.1+（三选一，取 LGPL） | `.lrc` 编码探测 | `.lrc` 没有统一编码（DATA_MODEL §2.12），必须猜。它是 Mozilla 通用编码探测器的 C 移植，是这件事的既定答案 | 自己写 GB18030/Shift-JIS 判别（准确率会差很多）；ICU（体积）；iconv（只能转换，不能探测） |
| **nlohmann/json** | MIT | 智能播放列表 `smart_query`、设置、同步载荷 | 头部单文件、API 自然、错误信息可读。我们解析的是几百字节的小 JSON，性能不是问题 | rapidjson（快但 API 啰嗦）；simdjson（为 GB/s 设计，我们不需要）；自写 JSON 解析器（解析器是最不该自己写的东西之一） |
| **小体积 SHA-256** | 自写（FIPS 180-4，约 150 行） | 曲目指纹（DATA_MODEL §4） | 只需要一个函数，不需要整条密码学栈；写成 `core/src/sha256.cpp` 而不是引入库，是因为曲库必须能在**没有 FFmpeg**的构建里工作（`av_sha_*` 在 avutil 里，拉进来就是 25 MB） | OpenSSL（为一个哈希拖进 3 MB 与一堆历史包袱）；libsodium（同样太重）；用 avutil 的 `av_sha_*`（把曲库绑死在 FFmpeg 上） |

**TagLib 为什么两端都自己编。** Windows 用 MSYS2 的 2.3.2（pkg-config 能找到，`libtag-2.dll` 1.2 MB）。Android 不能：NDK 没有 pkg-config，仓库里也没有 TagLib，所以源码 vendor 进 `third_party/taglib/`（3.4 MB，含 `3rdparty/utfcpp/`，那是 TagLib 的硬依赖），在 `core/CMakeLists.txt` 里用 `add_subdirectory` 编成静态库 `libtag.a`（arm64 34.5 MB 未 strip），接进 `libmp3jni.so`。

为什么不用 APK 里已有的 FFmpeg 读标签（曾经这么做过）：读得出来，但**写不回去**（T-B07 编辑标签要用），而且两套解析规则一旦分叉，同一首曲子在两端的标题/音轨号会不一样——这种 bug 极难查，因为两端各自都「对」。用一个后端就没有这个问题。

代价写清楚：**APK 体积**。`libmp3jni.so` 从约 20 MB 涨到 37.4 MB（arm64 debug，未 strip），release 打包后按 `docs/DEPENDENCIES.md` §6 的 20 MB 预算重新核算。这是有意的交换：两端行为一致比省十几 MB 重要。

**指纹为什么是 SHA-256 而不是 xxHash / CityHash。** 这两个是更快，实测也确实快一个数量级——同一台 arm64 真机、8 MiB 热缓冲、`-O2`：

| 算法 | 纯哈希吞吐 | 512 KiB 窗口（指纹实际读的量） |
| --- | --- | --- |
| SHA-256（自写，纯标量，没用 CPU 的 `sha2` 指令） | 194.7 MB/s | 3.19 ms |
| xxHash64（自写） | 7875.4 MB/s | 0.09 ms |
| CRC32（表法） | 334.3 MB/s | 1.40 ms |

结论仍然是保留 SHA-256，四条理由按重要性排：

1. **它只在第一次见到文件时算。** 之后的扫描靠 `track_files` 的 `(file_size, file_mtime, fp_verified_at)` 判据（DATA_MODEL §2.5），根本不读文件。1647 首全量重算 5.3 秒，一次性成本，不随曲库使用增长。
2. **它是曲库主键。** 换算法 = 全库指纹作废、`tracks`/`track_ratings`/`play_history`/`play_stats` 全部按指纹关联的行失去锚点，`docs/DATA_MODEL.md` §4 的整套论证也要重写。省 5 秒不值得这个迁移。
3. **碰撞后果不对称。** 非加密哈希的碰撞概率当然也极低，但一旦碰上，两首不同的歌会被合并成一条曲目——这是数据损坏，不是显示错误。SHA-256 的 2^-128 让这件事不需要讨论，而曲库主键正需要"不需要讨论"的性质。
4. 自写 SHA-256 只有约 150 行、不引入任何依赖（见上表那一行），所以"加密哈希更重"在这里不成立。

> 这条决策有实测支撑，不是保守。如果将来曲库要扫十万首、且首扫时间变成用户可感知的问题，正确的优化是**并行**（8 核 × 195 MB/s）或换用 CPU 的 `sha2` 指令（ARMv8 有，`/proc/cpuinfo` 实测本机支持），而不是换成一个碰撞后无法解释的算法。

> **FFmpeg 为什么不选"现成封装"：** Android 上一度最流行的 FFmpeg-kit 已于 2025-01-06 正式退役、二进制于 2025 年 4 月从公共仓库下架。这恰好证明**解码层不能依赖第三方封装**——封装会死，FFmpeg 本身不会。所以直接用自己的构建，只加一层薄薄的 C++ 包装。

> **`--disable-gpl` 是必须的：** 我们只解码不编码，不需要 x264/x265 这类 GPL 组件。保持 LGPL 让许可证关系保持简单，同时也减小体积（见 §6）。因为整个应用本身是 GPL-3.0，静态链接 LGPL 库的"提供可重新链接的目标文件"义务可以被"提供完整源码"直接满足，不存在合规障碍。

### 3.2 平台层

| 依赖 | 许可证 | 用途 | 说明 |
| --- | --- | --- | --- |
| **WASAPI** | 系统 API | Windows 音频输出 | 不是第三方库，是操作系统接口。`OutputMode` 三档全靠它实现 |
| **AAudio** | 系统 API | Android 音频输出（8.0+） | 同上。OpenSL ES 作为兜底 |
| **Qt 6 Quick**（qtbase/qtdeclarative） | LGPL-3.0 / GPL-3.0 / 商业 | Windows 端 UI | 应用是 GPL-3.0，走 GPL 路径最省事。**动态链接**，不静态链接（原因见 §6） |
| **Media3**（`androidx.media3`） | Apache-2.0 | Android 媒体会话 | **这是"不重复造轮子"最值钱的一处**。用 `SimpleBasePlayer` 实现播放/暂停/seek/位置转发给 C++ 引擎，通知栏、锁屏、蓝牙按键、耳机拔出暂停、Android Auto 全套由它接管。自己用 `MediaSessionCompat` 写要几百行且要处理一堆系统版本分支 |
| **Jetpack Compose** + **Material 3** | Apache-2.0 | Android 端 UI | `androidx.compose.material3` 是 Material 3 的**参考实现**，不是模仿 |

### 3.3 明确不用（记下来省得以后再讨论）

| 不用 | 原因 |
| --- | --- |
| **Qt Multimedia** | 做不了精确 gapless、交叉淡化、采样级 EQ、ReplayGain。用它等于放弃产品定位 |
| **libmpv / mpv 库** | 全栈播放，我们要的是可控的零件；没有交叉淡化；GPL 主体 |
| **ICU** | Unicode 的正确但沉重答案（约 30 MB）。我们只需要归一化 + 编码探测两件事，utf8proc + uchardet 加起来不到 1 MB |
| **Qt for Android** | Android 走原生 Kotlin + Compose，详见 ARCHITECTURE §9 |
| **Electron / Flutter / .NET MAUI** | Core 是 C++，跨语言边界要穿 FFI，高频位置与频谱更新脆弱；启动体积也不符合"短小精悍" |
| **Boost** | 我们需要的部分（文件系统、格式化）C++20 标准库已有 |
| **HuskarUI** | QML 组件库（Ant Design 风格）。**强依赖 Qt 私有头** `QuickPrivate`/`QuickTemplates2Private`/`LabsQmlModelsPrivate`，Qt 上游声明会绑定到特定 Qt 构建版本、可能任意时刻崩溃；`HuskarUIBasic.dll` strip 后 10.6 MB，占 §6 Windows 包预算 27%；常驻 +14.8 MB workingSet / +18.7 MB private；单人维护、65 star（命中 §2 第 2 条）；Ant Design 的 token 体系与 ARCHITECTURE §9 定案的 Material 3 冲突。实测与源码级结论见 §3.4 |

### 3.4 评估过但未引入的组件库

**HuskarUI**（0.7.0.1，MIT，单人维护）。2026-11-29 评估后否决。引入动机不是"缺组件"，而是**降低描述 UI 要求的沟通成本**——用现成的组件名代替散文。

本机实测（Qt 6.12.0 / MinGW 16.2 / D3D11 / 1400×800 窗口）：

| 项 | 结果 |
| --- | --- |
| MinGW 构建 | 可编译，240/240 目标通过。作者 CI 以 MSVC 为主，但 `src/CMakeLists.txt` 里有 `if(MINGW) -Wa,-mbig-obj` 兜底，实测有效 |
| 体积 | `HuskarUIBasic.dll` 34,422,361 B → `strip -s` 后 10,651,648 B。**无 `.debug_*` 段**，差额是 MinGW 链接器写进 COFF 符号表的内容，发布时可剥掉 |
| 内存 | 对照纯 Qt Quick 基线（同窗口、同后端、仅 Button/Switch/CheckBox/ProgressBar/Text）：workingSet 89.4 → 104.2 MB，private 173.3 → 192.0 MB |
| 字体 | 只多 1 个字体族（`HuskarUI-Icons`）、+3 个句柄 —— **不会重演 T-B26** 的字体灾难 |
| 渲染后端 | D3D11 下正常（`QSGRendererInterface::graphicsApi() == 4`）。作者建议的 `setGraphicsApi(OpenGL)` 不必要，与 KNOWN_ISSUES「不改默认后端」无冲突 |

否决理由，按 §2 的四条判据：

1. **§2 第 2 条**：单人维护、65 star。这条判据本来就写着"不用，即使它能用"。
2. **Qt 私有头**：配置期原样警告 `This project is using headers of the QuickPrivate module and will therefore be tied to this specific Qt module build version. ... may crash at any arbitrary point.` §8 已把"锁定 Qt 次版本"列为应对，但私有头把风险抬高一级：次版本内的小更新也可能失效。
3. **体积与内存**：占 Windows 包 40 MB 预算的 27%、常驻 private +18.7 MB，换来的只是"组件现成"。
4. **设计语言冲突**：Ant Design 的 token 体系与 ARCHITECTURE §9 定案的两端 Material 3 冲突。引入它等于推翻已定案的统一设计语言，而 Android 端仍要另写一套——一致性维护成本不减反增。

三条实现层面的限制，源码级确认（**供以后判断是否再考虑同类库时参考**）：

- `HusTreeView.checkedKeys` 把"显式勾选"与"半选"混进同一个集合（`updateKeyCheckState()` 的注释原文「选中和部分选中都视为选中」），拿不到"用户显式勾了哪些节点"。T-C15 需要的正是这个。
- `HusTableView` 的 `columnWidthProvider` 直接返回 `columns[i].width`，没有"填满剩余宽度"的策略。
- `HusProgress.percent` 是 0–100（不是 0–1）；环形直径由 `implicitHeight` 决定，显式 `width/height` 不生效。

**结论：借鉴其 token 结构，不引入代码。** 落点为 `apps/windows/qml/Theme.qml`。

### 3.5 图标：不引入图标库

**规则：图标一律从 Material Symbols 取，用哪个 vendor 哪个，不引入图标库依赖。**

三组候选都评估过：Material Symbols（Google，与 Material 3 同一套几何，Variable Font 版含全部 weight/fill 轴）、Lucide（社区，描边风格）、Phosphor（社区，六种 weight）。选择 Material Symbols 不是因为它最好看，而是因为**它是本项目设计语言的组成部分**：Windows 端用 Qt Material Dense、Android 端用 Material 3，图标换一套描边风格会让两端同时看起来像"套了个 Material 主题的别的 App"。

不引入图标库依赖的理由：

1. **Compose 的 `material-icons-core` 只有 46 个图标**（`AccountBox` … `Warning`），里面没有 pause、没有 album、没有 library。`material-icons-extended` 为这三个字形多几 MB——它是一整个 dex 包，不是按需裁剪的。
2. **我们只需要个位数图标。** 现在手写了三个 `ImageVector`（播放/暂停/重播，`apps/android/app/src/main/java/com/musicplayer3/ui/Glyphs.kt`），每个就是一个 24dp 路径字符串。路径本身就是 Material Icons 的官方路径，不是自己画的。
3. **图标库是长期负债。** 一个图标库的更新节奏和 Material 规范不同步，几年后会出现"一半图标是新几何、一半是旧几何"的状态，而 vendored 路径不会变。

代价是加图标要手动做一次转换（SVG 路径 → `ImageVector.Builder` 或 Qt 的 `Image`/`IconImage`），这件事一个图标五分钟。**什么时候会重新评估：** 如果某天需要 20 个以上图标（比如做完整的文件类型图标集），手写就不划算了，那时按 §7 的流程重新评估，候选是 `material-symbols` 的 Android vector 包或 Compose 的 `material-icons-extended`。

## 4. 必须自己写的部分，以及为什么没有现成轮子

| 自己写 | 为什么不能买/借 |
| --- | --- |
| **播放引擎**（环形缓冲、设备即时钟、gapless、交叉淡化、采样率切换） | 没有库能同时满足：精确 gapless、可调交叉淡化、采样率优先、位精确可选。这是产品的核心差异 |
| **DSP 链**（10 段图形 EQ、淡入淡出、响度归一化） | EQ 与淡化的算法本身没有秘密，难的是**嵌进实时线程**且不爆音——这跟具体引擎绑定，买不到 |
| **数据模型与同步合并** | 表结构、墓碑、`order_key`、`work_key`、冲突语义全部是产品决策，不是技术选型 |
| **智能播放列表的白名单编译器** | 核心是"安全"，安全性来自编译方式本身（DATA_MODEL §6.1）。买一个查询 DSL 就等于买一个注入面 |
| **扫描器** | 要跟 `track_files` 增量判据、racy 保护、指纹剥标签、SAF 能力降级全部咬合。原型的全部价值就在这些细节上 |

**响度归一化是个例外**：EBU R128 的算法有标准（ITU-R BS.1770），社区已有成熟实现（如 libebur128，MIT）。**这个应该用现成的**——它不是我们的差异点，自己实现反而容易算错。等 v0.5 做音质时再引入。

## 5. 许可证相容性

应用是 **GPL-3.0**（见仓库根 `LICENSE`）。结论：

| 依赖许可证 | 与 GPL-3.0 组合 | 备注 |
| --- | --- | --- |
| 公有领域（SQLite、miniaudio 可选项、SHA-256 实现） | ✅ 无任何义务 | 最省心 |
| MIT / MIT-0 / BSD / zlib（utf8proc、nlohmann、miniaudio） | ✅ | 保留版权声明即可 |
| Apache-2.0（Media3、Compose、AndroidX） | ✅ 与 GPLv3 相容 | 注意它**与 GPLv2 不相容**，所以不能把项目的 GPL 版本降回 v2 |
| LGPL-2.1+（FFmpeg、TagLib） | ✅ | 静态链接时用"提供完整源码"满足重链接义务；动态链接更简单 |
| LGPL-3.0（Qt 6） | ✅ | 应用是 GPL-3.0，直接走 GPL 路径 |
| MPL-2.0（TagLib 可选） | ✅ 有二级许可条款 | 取 LGPL 分支更省事 |
| **MPL-1.1**（uchardet 的可选项之一） | ❌ **不相容** | uchardet 是三许可，**必须显式取 LGPL-2.1+ 分支，不能取 MPL-1.1** |
| GPL-2.0-only | ❌ 不相容 | 遇到这类库直接排除 |

**给未来的一条规则：引入任何依赖前先确认 `LICENSE` 文件里写的具体版本，不看 README 的徽章。** uchardet 这种三许可的库，选错分支就是合规问题。

## 6. 体积预算

"短小精悍"是明确要求。下面是由此推出来的硬约束：

| 目标 | 预算 | 现状 |
| --- | --- | --- |
| Android APK（发布签名） | ≤ 20 MB | **实测 17,901,777 B（17.1 MiB）**，arm64 单 ABI，含 FFmpeg 2.0 MB（§6.2）、SQLite 0.75 MB 与 TagLib 约 2.0 MB（2026-12-05 起两端统一用 TagLib，见 §3.1）。TagLib 前是 15,788,169 B；strip 后 `libmp3jni.so` 从约 1.2 MB 涨到 4.76 MB，压缩进 APK 后约 +2.0 MB。Compose 的 dex 占 25.4 MB 未压缩、压缩后约 11 MB。**曾经的 21.0 MB 是个配置 bug**：`packaging.jniLibs.keepDebugSymbols` 写在 `debug {}` 块里，但它是全局 packaging 选项，于是 release 也背了 6.64 MB 的 `.debug_*` 段（`libmp3jni.so` 7.85 MB vs strip 后 1.21 MB）。现在符号走 AGP 的 `ndk { debugSymbolLevel = "FULL" }`，单独产出 `native-debug-symbols.zip`（1.76 MB），不进 APK |
| Android 装完占用 | ≤ 40 MB | — |
| Windows 安装包 | ≤ 40 MB | Qt 动态链接 + 精简 FFmpeg 约 30 MB（FFmpeg 部分实测 2.07 MB） |
| Windows 装完占用 | ≤ 90 MB | — |

**FFmpeg 必须自编译成音频专用版。** 这是整份文档里对体积影响最大的一条：

| 构建方式 | 体积 |
| --- | --- |
| MSYS2 发行版完整 FFmpeg（9.1） | `avcodec` 21.4 MB + `avformat` 3.1 MB + `avutil` 1.3 MB + `swresample` 0.19 MB = **25.98 MB** |
| 完整构建（社区实测） | 134.4 MB |
| 基础构建 | 20.5 MB |
| **本项目的音频专用构建（实测）** | **2.07 MB**（4 个 DLL，见下表） |

实测的四个 DLL（`third_party/ffmpeg-audio/win64/bin/`）：

| 文件 | 音频专用版 | MSYS2 完整版 |
| --- | --- | --- |
| `avcodec-63.dll` | 827,392 B | 21,433,835 B |
| `avformat-63.dll` | 551,936 B | 3,098,076 B |
| `avutil-61.dll` | 539,648 B | 1,305,845 B |
| `swresample-7.dll` | 75,264 B | 189,010 B |
| 合计 | **2,067,548 B** | 26,026,766 B |

减少约 92%。运行期额外只依赖 `libwinpthread-1.dll`（73,308 B，随包携带）；`KERNEL32`、`bcrypt`、UCRT 的 `api-ms-win-crt-*` 是 Windows 10+ 自带。

实际使用的配置（FFmpeg 9.1，与 MSYS2 发行版同一 major 版本）：

```text
--target-os=mingw32 --arch=x86_64 --enable-shared --disable-static
--disable-everything --disable-autodetect --disable-programs --disable-doc
--disable-network --disable-avdevice --disable-avfilter --disable-swscale
--disable-debug --disable-x86asm --enable-small --enable-swresample
--enable-protocol=file
--enable-demuxer=mp3,flac,ogg,mov,aac,wav,aiff,ape,wv,asf,dsf,matroska,caf,w64,tta
--enable-decoder=mp3float,flac,vorbis,opus,aac,alac,ape,wavpack,wmav1,wmav2,wmapro,wmalossless,tta,dsd_lsbf,dsd_lsbf_planar,dsd_msbf,dsd_msbf_planar,pcm_*
--enable-parser=mpegaudio,flac,aac,vorbis,opus
```

`--disable-x86asm` 省掉对 nasm/yasm 的依赖，代价是有损格式的解码结果与完整版在 ULP 级不同（约 -120 dB 以下，不可闻）。无损与整数格式（FLAC、ALAC、WAV、AIFF、WavPack、TTA）与完整版**逐位一致**，已实测 12 种容器。

开哪些解码器由「支持的扩展名」反推（`core/src/decoder.cpp` 的 20 项）。**每加一个格式要重新算一次体积账**，这是有意的摩擦。

### 6.1 两条查找路径

CMake 支持两种方式找到 FFmpeg，**构建时二选一，不能同进程混用**（符号冲突、全局状态冲突）。两者都是链接同一组 4 个库，区别只在怎么定位它们，以及谁负责把 DLL 送到能跑的位置。

**默认：`-DMP3_FFMPEG_ROOT=<prefix>`（指向仓库里的音频专用版）**

根 `CMakeLists.txt` 在 `third_party/ffmpeg-audio/win64/lib` 存在时自动把它填进 `MP3_FFMPEG_ROOT`，所以**默认配置就是用自编译版，不用传任何参数**。想看它到底选了哪个，配置输出里有一行 `FFmpeg backend from MP3_FFMPEG_ROOT=...`。

`core/CMakeLists.txt` 直接从 `<prefix>/lib` 找 `avformat` / `avcodec` / `avutil` / `swresample` 四个 import lib，从 `<prefix>/include` 取头文件（标成 `SYSTEM`，否则第三方头里的 `-Wold-style-cast` 会污染我们保持干净的编译输出），并检查 `<prefix>/include/libavcodec/avcodec.h` 存在（否则报 `FATAL_ERROR`，不静默降级成"没有解码器"）。根 `CMakeLists.txt` 再加一个 `mp3_ffmpeg_runtime` 目标，把 `<prefix>/bin/*.dll` 拷进 `${CMAKE_BINARY_DIR}/bin`。

选它当默认的理由，就是 pkg-config 路缺的两件事：

1. **版本校验**。文件名 `avcodec-63.dll` 里的 `63` 是 major，`MP3_FFMPEG_ROOT` 分支把它写进链接路径，装错 major 会在配置阶段就失败。pkg-config 路拿不到这个信息（见下）。
2. **DLL 自动就位**。所有产物都落在 `${CMAKE_BINARY_DIR}/bin`，DLL 不在那里就只能靠 PATH 里的 MSYS2 版本 —— 而 PATH 里那个是另一套构建，混用正是要避免的。

**备选：`-DMP3_USE_SYSTEM_FFMPEG=ON`，走 pkg-config**

只在自编译版出问题时用。它会把 `MP3_FFMPEG_ROOT` 强制清空，改由 `find_package(PkgConfig QUIET)` + `pkg_check_modules(FFMPEG QUIET IMPORTED_TARGET libavformat libavcodec libavutil libswresample)` 找系统装的 FFmpeg。pkg-config 读 `.pc` 文件，从中拿 `-I` / `-L` / `-l` 与版本号。

**pkg-config 是什么**：一个"库的自述文件"查询工具。每个库安装时带一个 `<name>.pc` 文本文件，写明自己的版本、头文件目录、库目录、链接参数、依赖的其他库。构建系统不去猜库装在哪，而是问 pkg-config，由它按安装时的记录回答。`.pc` 里通常写成相对 `prefix` 变量的形式：

```text
prefix=/ucrt64
libdir=${prefix}/lib
includedir=${prefix}/include
Version: 63.16.100
Requires.private: libavcodec >= 63.24.100, libswresample >= 7.6.100, libavutil >= 61.19.100
Libs: -L${libdir} -lavformat
Cflags: -I${includedir}
```

**自带 `.pc` 也能用，但依赖 `--define-prefix`**：`third_party/ffmpeg-audio/win64/lib/pkgconfig/*.pc` 里的 `prefix` 写死为编译时的安装前缀（`D:/Existent/DSH_TOOL/ffmpeg-audio-9.1`），那个目录在仓库里不存在。Windows 版 pkg-config **默认开启 `--define-prefix`**，会按 `.pc` 文件自身所在位置反推 `prefix`，于是 `prefix` 被重算成 `third_party/ffmpeg-audio/win64`，路径正确。显式传 `--dont-define-prefix` 才会拿到失效路径。实测：

```bash
PKG_CONFIG_PATH="<repo>/third_party/ffmpeg-audio/win64/lib/pkgconfig" \
  cmake -S . -B build-pctest        # 配置、编译、ctest 9/9 全过
```

**pkg-config 路的两个缺口**，这是它只当备选的原因：

1. **拿不到 major 版本号**。`pkg_check_modules` 填的 `FFMPEG_VERSION` 在当前 MSYS2 的 `.pc` 上是空的，CMake 侧无法做 major 对齐检查。装错 major 会在链接或运行时才炸。
2. **不拷 DLL**。`build-pctest/bin` 里一个 FFmpeg DLL 都没有，跑测试与应用全靠 PATH 里那一套。

用 pkg-config 时，DLL 得自己保证在 PATH 上或手动拷过去。

**两条路都验证过**：`ctest` 均为 11/11，且都是从暂存区的干净导出里跑通的（不是只在开发目录里能编）。major 版本必须与开发期一致（当前 9.x）。

### 6.2 Android：同一套配置，NDK 交叉编译

Android 端用**同一份 `--enable-*` 列表**编译第二份 FFmpeg，理由不是省事，而是两端必须对"什么算支持"给出同一个答案：桌面能放的 APE，手机放不了，用户会认为是 bug 而不是平台差异。

源码树与产物目录（都在仓库外，因为 FFmpeg 的 makefile 把绝对路径烤进生成的 Makefile，两个平台不能共用一棵树）：

| 用途 | 路径 |
| --- | --- |
| 构建脚本 | `D:/Existent/DSH_TOOL/build-ffmpeg-android.sh` |
| 源码（独立于 Windows 的 `ffmpeg-9.1` 树） | `D:/Existent/DSH_TOOL/ffmpeg-android-src` |
| 暂存前缀 | `D:/Existent/DSH_TOOL/ffmpeg-android-arm64` |

与 Windows 版的差异只有交叉编译参数：

```text
--target-os=android --arch=aarch64 --cpu=armv8-a --enable-cross-compile
--sysroot=$NDK/toolchains/llvm/prebuilt/windows-x86_64/sysroot
--cross-prefix=.../llvm-  --cc=.../aarch64-linux-android26-clang
--ar=llvm-ar --ranlib=llvm-ranlib --strip=llvm-strip --nm=llvm-nm
--extra-cflags="-fPIC -O3"  --extra-ldflags="-Wl,-z,max-page-size=16384"
```

`--target-os=android` 而不是 `linux`：Android 的 bionic libc 没有 `pthread_cancel`、没有 System V IPC，FFmpeg 的 configure 为 android 目标专门关掉了这些探测。`max-page-size=16384` 是 Android 15 起的 16 KB 页要求，缺了它 APK 在那些设备上装不上（实测 `llvm-readelf -l` 的 LOAD 段对齐是 `0x4000`）。

**实测产物（`third_party/ffmpeg-audio/android-arm64/`，已 vendor 进仓库）：**

| 文件 | 大小 |
| --- | --- |
| `libavcodec.so` | 822,872 B |
| `libavformat.so` | 539,184 B |
| `libavutil.so` | 573,728 B |
| `libswresample.so` | 77,200 B |
| 合计 | **2,012,984 B** |

与 Windows 版 2,067,548 B 相差 2.6%，差异来自两个平台的编译器与优化器，不是配置不同。

目录形状与 Windows 版不同，是 Android 打包要求决定的：

```text
third_party/ffmpeg-audio/android-arm64/
  include/libavcodec|libavformat|libavutil|libswresample/*.h   (1.5 MB)
  lib/arm64-v8a/libav{codec,format,util}.so, libswresample.so  (2.0 MB)
```

`lib/<abi>/` 这一层不能省：AGP 的 `mergeDebugNativeLibs` 按 `jniLibs/<abi>/*.so` 认 ABI，平铺一层会报 `out extracted from path ...\libavcodec.so is not an ABI`。既然打包要这个形状，链接也直接用它，不另外维护一份副本。

**头文件只装公开的那一套。** `make install` 在这台机器上会失败（MSYS sh 处理 `ffbuild/library.mak` 的引号时报 `unexpected EOF while looking for matching '"'`），所以头文件是手工装的——但**不是**把源码树里的 `.h` 全拷（那会带进 746 个内部头、11 MB），而是只拷 Windows 版公开头文件集里的同名文件：`libavcodec` 25 个、`libavformat` 4 个、`libavutil` 103 个、`libswresample` 3 个，共 1.5 MB。两端公开 API 完全相同，这是"同一 major 版本"的直接好处。

**CMake 侧的 Android 分支**（`core/CMakeLists.txt`）：不能走 `find_library`。NDK toolchain 把 `CMAKE_FIND_ROOT_PATH_MODE_LIBRARY` 设成 `ONLY`，这会把**所有**搜索——包括用 `PATHS` 显式指定的——重新根到 sysroot 下，于是仓库里的前缀永远找不到。所以 Android 分支直接用绝对路径 `set(MP3_AVFORMAT_LIB "${MP3_FFMPEG_LIB_DIR}/${ANDROID_ABI}/libavformat.so")` 并逐个 `EXISTS` 检查。反正那个目录里每个库只有一份、也只对应一个 ABI，没有"选错"的可能。

**Gradle 侧**（`apps/android/app/build.gradle.kts`）：

```kotlin
ndk { abiFilters += listOf("arm64-v8a") }
sourceSets["main"].jniLibs.srcDir(
    rootProject.file("../../third_party/ffmpeg-audio/android-arm64/lib"),
)
// arguments 里加
"-DMP3_FFMPEG_ROOT=${rootProject.projectDir}/../../third_party/ffmpeg-audio/android-arm64",
```

`abiFilters` 只剩 arm64 是因为 vendored FFmpeg 是 arm64 交叉构建：x86_64 切片链不上它，要加就得再编一份 FFmpeg 给模拟器用，而这个项目不用模拟器做测试。

`.gitignore` 里原有的 `*.so` 规则会吃掉这四个文件，所以照 Windows 的 `.dll` 写法补了 `!third_party/ffmpeg-audio/android-arm64/lib/*/*.so`。

**pkg-config 在 Android 上被显式关掉。** 交叉编译时机器上的 pkg-config 描述的是**构建机**：它会老老实实返回 MSYS2 的 include 目录，然后 NDK 的 clang 去解析 MSVC 的 `corecrt.h`，死在 `'__declspec' attributes are not enabled`。`core/CMakeLists.txt` 因此在 `if(ANDROID)` 分支里直接 `set(PkgConfig_FOUND FALSE)`——Android 的后端只来自 NDK sysroot 或 vendored 源码，绝不来自编译器旁边装的东西。

**SQLite 在 Android 上 vendor 而不是链系统库。** NDK 28.2.13676358 的 sysroot 里既没有 `sqlite3.h` 也没有 `libsqlite3`（`find ... -iname "*sqlite*"` 只命中 NDK 自带 python3 的 `Lib/sqlite3` 目录），而设备上的 `/system/lib64/libsqlite.so` 是**平台私有库**——它不承诺跨系统版本稳定，链它等于赌下一次 Android 升级不会改符号。所以把官方 amalgamation 放进 `third_party/sqlite/`（`sqlite3.c` 9,582,521 B + `sqlite3.h` 695,729 B，版本 3.54.1，取自 `sqlite.org/download.html`）。

`core/CMakeLists.txt` 里它编成一个**独立的静态库 target** `mp3_sqlite`，不是直接塞进 `mp3_core`：

```cmake
if(ANDROID AND EXISTS ${MP3_SQLITE_DIR}/sqlite3.c)
    add_library(mp3_sqlite STATIC ${MP3_SQLITE_DIR}/sqlite3.c)
    target_include_directories(mp3_sqlite PUBLIC ${MP3_SQLITE_DIR})
    target_compile_definitions(mp3_sqlite PRIVATE
        SQLITE_OMIT_LOAD_EXTENSION=1
        SQLITE_THREADSAFE=1
        SQLITE_DEFAULT_FOREIGN_KEYS=1
        SQLITE_OMIT_EXPLAIN=1
        SQLITE_OMIT_DESERIALIZE=1
        SQLITE_OMIT_GET_TABLE=1)
    target_compile_options(mp3_sqlite PRIVATE -w)
    set(MP3_HAVE_VENDORED_SQLITE ON)
endif()
```

独立 target 的理由和 utf8proc 一样：它是 C，而 `mp3_core` 带 `-Wold-style-cast` 等 C++ 专用警告，GCC 在 C 翻译单元上会拒绝。`-w` 是因为 `sqlite3.c` 在自己的编译开关下报 16 条未使用变量类警告，改不了也不该改。

**`SQLITE_OMIT_VIRTUALTABLE` 不能用**，这是踩过的坑：`sqlite3.c:15514` 有 `SQLITE_OMIT_VIRTUALTABLE implies SQLITE_OMIT_ALTERTABLE`，砍掉 `sqlite3AlterRenameTable()` 等实现，但 amalgamation 里**预生成的 parser 动作表仍无条件调用它们**，链接期报一长串 `undefined symbol: sqlite3AlterRenameTable`。正确 omit 需要重新生成 parser，不值那 70 KB。另外 `SQLITE_OMIT_FTS3/4/5`、`SQLITE_OMIT_RTREE`、`SQLITE_OMIT_JSON` 等一串 `-D` 在 `sqlite3.c` 里 grep 计数全为 0——它们是 opt-in 功能（`SQLITE_ENABLE_*`），默认就不编译，写上去是空操作。

**探针先量再信**：共享库默认允许未定义符号，`clang -shared` 链接的探针"看起来正常"但真静态链接会炸。所以体积与可行性都要用会报未定义符号的方式量。最终 arm64 静态链入 `.so` 实测 831,008 B。

**Windows 端 Qt 用动态链接而不是静态链接：** 静态链接 Qt 需要自己构建整套 Qt（数小时），且会让 GPL 合规更绕（静态链入 GPL 的 Qt）。动态链接的代价是发布时是一棵 DLL 树而不是单个 exe，用安装包或 `windeployqt` + 压缩解决。

## 7. 引入新依赖的流程

以后想加一个库，按这个顺序走，缺一步就别加：

1. **说清它解决什么问题**，以及不解决会怎样。
2. **填一张表**：许可证、最后提交时间、同类场景的使用者、退出成本。
3. **看它会不会出现在 `core/include/mp3/` 里**。会 → 设计一个自己的抽象接口，把库关在 `.cpp` 里。
4. **算体积**，对 §6 的预算做加减。
5. **在本文档 §3 加一行**，写明为什么不选别的。**没写进这张表的依赖，不算被批准。**

## 8. 已知风险

| 风险 | 影响 | 应对 |
| --- | --- | --- |
| FFmpeg API 在 major 版本间变动 | 升级会编译失败，甚至行为变化 | 锁定 major 版本；升级前跑解码回归测试（各格式样本各一份） |
| uchardet 准确率有限（短文本尤其） | 极少数 `.lrc` 猜错编码、显示乱码 | 探测结果作为默认值，设置里允许用户手动指定编码覆盖 |
| Compose 与 AndroidX 版本强耦合 | Gradle 依赖对齐出问题 | 用 Gradle version catalog 集中管理，不散落各模块 |
| Qt 6 小版本间的 QML 行为差异 | Windows UI 升级后样式漂移 | 锁定 Qt 次版本；升级时人工过一遍界面 |
| 第三方库成为供应链风险（投毒、撤包） | 构建突然不可复现 | 关键依赖锁到 commit/tag，vendor 进 `third_party/` 的保留源码 |
| Android 上 `read_metadata()` 失败被当成致命错误 | 扫描「成功」但一首都没进库（T-B35 实测踩过） | `LibraryStore::register_file()` 只把 `NotSupported` 降级为空元数据，其余错误照旧返回；扫描摘要里 `failed_files` 单独计数 |

## 9. 一张总表

| 名称 | 层 | 许可证 | 引入方式 | 是否已在仓库 |
| --- | --- | --- | --- | --- |
| FFmpeg | Core | LGPL-2.1+ | vendored 音频专用构建：win64（Windows）、arm64-v8a（Android）；pkg-config 为备选 | **已引入**（`third_party/ffmpeg-audio/`） |
| miniaudio | Core | PD / MIT-0 | vendor 单头文件（`third_party/miniaudio/`） | **已引入** |
| TagLib | Core | LGPL-2.1 | Windows：pkg-config（MSYS2 2.3.2）；Android：vendor 源码（`third_party/taglib/`，2.3.2） | **已引入**（Windows 2026-11 起；Android 源码 vendor，2026-12-05） |
| SQLite | Core | PD | Windows：pkg-config / 系统；Android：vendor amalgamation（`third_party/sqlite/`，3.54.1） | **已引入**（Windows 3.54.1 走 pkg-config；Android 源码 vendor，2026-12-04） |
| utf8proc | Core | MIT | vendor 源码（`third_party/utf8proc/`） | **已引入** |
| uchardet | Core | LGPL-2.1+（**不取 MPL-1.1**） | vendor 源码 | 未引入 |
| nlohmann/json | Core | MIT | vendor 单头文件 | 未引入 |
| SHA-256 | Core | PD | 自己写（`core/src/sha256.cpp`，FIPS 180-4） | **已实现** |
| Qt 6 (qtbase, qtdeclarative) | App/UI（Windows） | GPL-3.0 | 动态链接 | 未引入 |
| Media3（`media3-session`） | App（Android） | Apache-2.0 | Gradle | **已引入**（1.11.1，2026-12-04；只取 `media3-session`，连带 `media3-common`/`media3-datasource`/`media3-database`） |
| Compose + Material3 | UI（Android） | Apache-2.0 | Gradle | 未引入 |
