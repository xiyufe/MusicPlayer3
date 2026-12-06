# MusicPlayer3

一款开源音乐播放器，**以 Android 为主线**，Windows 为次要端（功能不残，只是排期在后）。

> **状态：v0.1「最小可听」已能跑（Windows），v0.2 已完成，v0.3 曲库已基本完成（只剩封面缩略图缓存）。** 播放、暂停、拖动进度条 seek、键盘快捷键、元数据读取（封面 + 标题 + 艺术家 · 专辑）、音量、上一首/下一首/随机/循环、**播放列表**（侧栏增删、拖拽排序、双击播放）、**播放队列**（侧栏分「播放列表 / 播放队列」两页，跨重启保留，缺失文件变灰不播，右键「下一首播放」或「添加到播放队列」）都已完成。**曲库**（v0.3）核心已落地：SQLite 建 `artists`/`albums`/`tracks`/`track_files`，内容指纹按容器定位音频区间后取头尾 256 KiB 的 SHA-256（改标签、加封面都不影响），`register_file()` 把一个文件变成一条曲目；播放列表与播放队列不再各存一份标签，条目只登记 `track_id`、显示时读曲库。
>
> **主界面现在是曲库浏览器**：左栏三段（八个分类 → 四个页面 → 设置），右栏是可排序的七列曲目表（标题 / 艺术家 / 专辑 / 年份 / 星级 / 格式 / 时长）。分类是文件夹层次结构、标题、艺术家、专辑、艺术家专辑、流派、年代、星级。艺术家 / 专辑 / 艺术家专辑点开后在右栏按层次展开（艺术家 → 专辑 → 曲目），不在 232 px 的左栏里铺一千多项；流派与年代仍在左栏列分组，点分组过滤曲目。搜索框在曲目表工具栏（`Ctrl+F`），叠加在当前分类上——选中某艺术家时只搜这个艺术家。排序按拼音而非码位序。星级可直接点星打分，存在 `track_ratings` 表、键是 `fingerprint`，文件移动或库重建都不丢。列宽可拖、可双击复位，表头右键能显示或隐藏列；窗口最小 720 px 时自动收起「格式」等次要列，保证时长列完整。曲目行右键可播放、加入播放队列、加入播放列表、进入多选或从曲库删除（默认只删记录，见下文「曲库维护」）。
>
> 设置页（工具栏「设置」或 `Ctrl+,`）的「曲库」页可以添加音乐文件夹、三态勾选子目录、立即扫描（带进度与终止）、设置启动时扫描；扫描会把文件登记进 SQLite 曲库。曲库已经能从界面播放了——双击曲目行就播放，整张当前视图成为队列。
>
> **播放统计**：「最近播放」页有列表与日历两个视图（日历按本地日分桶，跨夏令时也正确），「统计」页显示总收听时长、播放次数、曲目数，以及「听得最多的曲目」榜单（右键可隐藏）。播放次数按「听够一半」判定，阈值在写入时冻结，之后改设置不会改变以前的计数——被跳过的曲目计入时长但不算次数，所以「播放次数 0 而总时长不为 0」是正常状态。
>
> **曲库维护**：「设置 → 曲库」可以清空曲库（删记录、不删文件、保留文件夹选择/播放列表/队列/评分/历史，清完 `VACUUM`），也可以打开「可从磁盘中删除」让删除曲目时连源文件一起删——默认关着，因为这两件事的后果差一个不可撤销，删除确认框会按设置换文案。
>
> **v0.3 还没做的**：封面缩略图缓存（曲目表是纯文本行，暂时没有网格，所以只影响以后）；播放列表的分组列表右键菜单（加入播放列表 / 下一首播放）也还没做。

## 构建与运行（Windows）

前置：MSYS2 UCRT64 工具链 + Qt 6 + TagLib + SQLite（装法见 [docs/DEPENDENCIES.md](docs/DEPENDENCIES.md)），以及 CMake 3.24+ 和 Ninja。FFmpeg **不需要单独装**——音频专用版已经随仓库放在 `third_party/ffmpeg-audio/win64/`，配置时自动启用。

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/bin/mp3_windows_app.exe
```

只有这一个构建目录。`-DMP3_USE_SYSTEM_FFMPEG=ON` 才回退到 pkg-config 找系统 FFmpeg（自编译版出问题时的退路，两条路径见 [docs/DEPENDENCIES.md](docs/DEPENDENCIES.md) §6.1）。

程序**只允许一个实例**：再启动一次不会开第二个窗口，而是把已在运行的那个窗口调到前面然后退出。两个实例会同时打开同一个数据库和同一个音频端点，第二个还会显示空队列——没有一种是有用的状态。

音频入口只有曲库一个：先在设置里添加音乐文件夹并扫描，然后在曲目表里双击一首歌——整个当前视图（当前分类 + 搜索 + 排序的结果）成为队列。界面上没有「打开文件」按钮、不接受拖放、**也不接受命令行文件参数**——否则"单个文件变成它所在文件夹的队列"会成为第二个看不见的"我在听什么"，与曲库的队列语义打架。往播放列表里加歌也只从队列页或播放列表页多选后右键「添加到播放列表」，不放文件选择器——它一次只能挑一个文件，还会把已有的歌再加一遍；现在按路径判重，跳过几条会明确报数。

**上面这些都要求曲库里已经有曲目**，所以在空库上启动时，曲目表会提示先去设置里添加音乐文件夹并扫描（见顶部状态说明）。

`MP3_BUILD_WINDOWS_APP=OFF` 可以只构建 Core 与测试（没有 Qt 的机器上会自动跳过前端而不是报错）；`MP3_BUILD_TESTS=OFF` 跳过测试。

## 目标

- **真 gapless 播放**：预解码下一首，曲目交界处没有静音间隙（跨采样率的边界除外）。
- **可调交叉淡化**：0–12 秒，实时生效。
- **10 段图形均衡器**：采样级，非系统级音效。
- **响度归一化**：EBU R128 / ReplayGain，不再被不同专辑的音量差吓到。
- **位精确输出**：Windows 上可走 WASAPI 独占模式绕过系统混音器；Android 只能尽力而为（`BitPerfect` 档，多数设备不支持）。
- **广泛格式支持**：MP3 / FLAC / AAC / Opus / Vorbis / WAV / APE / WavPack / DSD / DTS 等，由 FFmpeg 提供。
- **短小精悍**：Android APK ≤ 20 MB，Windows 安装包 ≤ 40 MB。
- **两端各用原生 UI**：Windows = Qt 6 Quick / QML，Android = Kotlin + Jetpack Compose + Material 3。功能同等，各自贴合平台惯例。

## 架构

Core 一份共用，UI 两端各写（理由见 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) §9）：

```text
┌──────────────────────┐          ┌──────────────────────┐
│ Windows UI           │          │ Android UI           │
│ QML + Qt Quick       │          │ Kotlin + Compose     │
├──────────────────────┤          ├──────────────────────┤
│ Windows App          │          │ Android App          │
│ Qt 壳、平台适配       │          │ Activity + Service   │
│                      │          │ + Media3 会话        │
└──────────┬───────────┘          └──────────┬───────────┘
           └──────────────┬──────────────────┘
                ┌─────────┴──────────┐
                │ Core 纯 C++20      │  零 Qt、零平台假设
                │ 解码·混音·DSP·输出  │  Windows 与 Android
                │ ·元数据·媒体库·扫描 │  同一份源码
                └────────────────────┘
```

Core 层是唯一有实质性逻辑的地方：解码（FFmpeg）、混音与重采样、DSP、音频输出（WASAPI / AAudio）、元数据（TagLib）、媒体库（SQLite）。它不 include 任何 Qt 头文件，因此可以独立编译、独立测试，也可以被将来的命令行工具或服务端复用。

详细设计见 [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md)，版本规划见 [docs/ROADMAP.md](docs/ROADMAP.md)，依赖与第三方库的选择理由见 [docs/DEPENDENCIES.md](docs/DEPENDENCIES.md)，协作规则与已犯错误的清单见 [docs/COLLABORATION.md](docs/COLLABORATION.md)。

### 关键设计：设备即时钟

不做"解码器时钟 + 声卡时钟"的双时钟同步。声卡的回调就是主时钟，解码器按需供帧；解码跟不上时表现为一次 underrun，而不是长时间累积的漂移。这消除了音频软件里最难调的一整类 bug。

## 目录结构

```text
core/                 纯 C++20 核心库（零 Qt、零平台假设，两端共用）
  include/mp3/        公开头文件
  src/                实现
    backend/ffmpeg/   FFmpeg 解码后端
    backend/miniaudio/ miniaudio 输出后端（WASAPI / AAudio / OpenSL）
  tests/              测试
apps/
  windows/            Qt 6 Quick 前端
    qml/              QML 界面
  android/            Kotlin + Compose 前端（尚未创建）
docs/                 设计文档
third_party/miniaudio/ 单头文件，vendor 进仓库（MIT-0）
third_party/utf8proc/  归一化库源码，vendor 进仓库（MIT）
third_party/ffmpeg-audio/win64/  自编译的音频专用 FFmpeg 9.1（4 个 DLL + 头文件 + 导入库，LGPL-2.1+）
```

## 文档

| 文件 | 内容 |
| --- | --- |
| [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) | 分层、线程模型、平台差异、两端 UI 并行的理由 |
| [docs/DATA_MODEL.md](docs/DATA_MODEL.md) | 完整 SQLite schema 与每张表的论证 |
| [docs/DEPENDENCIES.md](docs/DEPENDENCIES.md) | 依赖取舍原则、许可证矩阵、体积预算 |
| [docs/ROADMAP.md](docs/ROADMAP.md) | 版本计划 |
| [docs/TODOLIST.md](docs/TODOLIST.md) | 全部功能清单与完成状态 |
| [docs/WindowsUI.md](docs/WindowsUI.md) | Windows 端界面：布局、列宽、右键菜单、分组浏览、空状态 |
| [docs/AndroidUI.md](docs/AndroidUI.md) | Android 端界面：主页与五入口、手势、曲库扫描、迷你播放器 |
| [docs/AndroidUI-1.md](docs/AndroidUI-1.md) | Android 端下一版界面规格（尚未实现）：逐像素量图，暖棕主题、底栏四入口 |
| [docs/KNOWN_ISSUES.md](docs/KNOWN_ISSUES.md) | 已复现但决定不绕过的平台/第三方问题 |
| [docs/COLLABORATION.md](docs/COLLABORATION.md) | 协作规则、已犯错误的清单与做法 |

## 协议

GPL-3.0-or-later，见 [LICENSE](LICENSE)。

选择 GPL-3.0 而非 MIT/Apache 的原因：播放器会链接 FFmpeg（可选启用 GPL 组件）与 Qt（LGPL 下动态链接即可，但 GPL 更省心），GPL-3.0 与两者都兼容，且能保证任何改进都回流到社区。第三方依赖的许可证矩阵见 [docs/DEPENDENCIES.md](docs/DEPENDENCIES.md) §5。
