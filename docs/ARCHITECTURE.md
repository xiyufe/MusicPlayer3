# 架构设计

MusicPlayer3 的分层、线程模型与各项取舍的理由。

## 1. 分层

两端共用一份 Core，UI 层各用各的原生技术栈。

```text
┌───────────────────────────┐   ┌───────────────────────────┐
│  Windows UI 层             │   │  Android UI 层             │
│  QML + Qt Quick Controls  │   │  Kotlin + Jetpack Compose │
│  D3D11 / D3D12 / Vulkan   │   │  GLES / Vulkan            │
└─────────────┬─────────────┘   └─────────────┬─────────────┘
              │ 属性绑定 / 信号               │ Compose 状态
┌─────────────┴─────────────┐   ┌─────────────┴─────────────┐
│  Windows App 层            │   │  Android App 层            │
│  Qt 壳：QML 引擎宿主、      │   │  Activity + Service、      │
│  C++ 模型暴露、文件对话框   │   │  Media3 会话、SAF、JNI 桥   │
└─────────────┬─────────────┘   └─────────────┬─────────────┘
              │ 普通 C++ 调用                 │ 普通 C++ 调用（经薄 C 包装）
┌─────────────┴───────────────────────────────┴─────────────┐
│  Core 层    纯 C++20 静态库，零 Qt 依赖、零平台假设          │
│  解码 · 混音 · 重采样 · DSP · 输出 · 元数据 · 媒体库 · 扫描  │
│  职责：全部实质性逻辑。两端同一份源码。                     │
└───────────────────────────────────────────────────────────┘
```

UI 层各自包含：像素、手势、动画、平台惯例。不含任何播放逻辑。

### 为什么 Core 层不能依赖 Qt

三个具体好处，不是教条：

1. **可以独立测试。** 播放引擎的问题（seek 精度、gapless 边界、EQ 相位）不需要启动图形界面就能复现。Core 的测试是普通可执行文件，在无 GPU、无声卡的机器上也能跑。
2. **编译快、依赖小。** 改一行 DSP 代码不必重新编译 Qt 的 moc 产物。
3. **未来可选路径。** 命令行工具、无头音乐服务器、其他 UI 框架的移植，都只需要 Core。

### 为什么 UI 层不做播放逻辑

QML 的 JavaScript 引擎在 GC 时可能停顿几十毫秒，而音频线程的预算是个位数毫秒。任何"在 QML 里 push 一段音频"的设计都会在负载下爆音。UI 只读状态、只发命令。

## 2. 线程模型：设备即时钟

这是全篇最重要的一个决定。

### 常见错误做法

大多数播放器这样组织：解码器以自己的速度产出 PCM，写入一个环形缓冲区；声卡以另一个速度拉取。两者频率不可能完全相等（晶振有 ppm 级偏差），于是缓冲区要么慢慢填满、要么慢慢排空。解决办法是"漂移校正"：检测缓冲水位，插入或丢弃采样，或微调重采样率。这套机制能工作，但调试极其痛苦——它把两个独立时钟的相位差，变成了一个需要持续调节的反馈回路。

### 本项目的做法

**声卡回调就是主时钟。** 设备每次需要 N 帧，就直接在回调里从环形缓冲区取 N 帧；取不到就写静音并记一次 underrun。没有第二个时钟，也就没有任何需要同步的东西。

```text
   ┌──────────────┐   解码    ┌──────────────┐   取帧    ┌──────────────┐
   │ 解码线程      │ ────────▶ │ 环形缓冲区    │ ────────▶ │ 声卡回调线程  │
   │ (预读 1–2 s) │  写入     │ (无锁 SPSC)  │  读取     │ (实时优先级)  │
   └──────────────┘           └──────────────┘           └──────────────┘
```

- 解码线程平时跑到缓冲区满，然后等待。
- 缓冲区水位低于阈值（约 0.5 s）时唤醒解码线程。
- 声卡回调只做：读环形缓冲区 → 过 DSP（EQ、音量）→ 写入设备缓冲。全部是定长、无分配、无锁的操作。
- 解码慢于实时（网络文件、慢速存储、极重的 DSP）时，症状是**一次可听见的 underrun**，而不是音调逐渐变调。前者可诊断，后者不可。

### 由此获得的性质

- **seek 不必停流。** 清空环形缓冲区，解码线程从新位置重新填充，声卡继续按自己的节奏拉取——中间插入的静音长度等于重新填充的时间。
- **gapless 很自然。** 环形缓冲区里先写入当前曲目的尾部，紧接着写入下一曲的开头，声卡根本不知道有换曲发生。
- **交叉淡化同理。** 混音发生在写入环形缓冲区的时候，两首歌的重叠段在解码线程侧就混合好。

## 3. 时间单位：帧

引擎内部所有位置、长度、时长都用 `FrameCount`（`int64_t` 帧数），不用 `double` 秒。原因：

- 帧数是精确的整数，累加不产生误差；`double` 秒在 48 kHz 下累加一小时会有可测量的偏差。
- 换算成秒是一次除法（`frames_to_seconds()`），换算成纳秒也是（`frames_to_ns()`），不丢信息。
- 比较"是否播到结尾"用整数相等即可，不需要 epsilon。

`double` 秒只在两个地方出现：文件里读到的时长（FFmpeg 给的就是 double），以及 UI 显示。转换集中在少数几个函数里。

## 4. 音频格式

`AudioFormat` 描述三件事：采样率、声道布局、采样格式。

- **采样格式**区分交错（`S16`/`S32`/`F32`）和平面（`S16P`/`S32P`/`F32P`）。FFmpeg 的 SIMD 路径大量使用平面格式，DSP 链路保持平面可以省掉很多解交错。
- **声道布局**是一个枚举而不是裸整数，这样"5.1 有 6 个声道"这个知识只存在于一处（`channel_count()`），不会散落在各处。
- **管线内部统一用 F32**。解码器输出 F32，DSP 全是 F32，只在最后写设备缓冲时按设备要求转换。整数域的中间运算会产生量化噪声累积，浮点不会。

## 5. 错误处理

实时音频线程里不能抛异常（栈展开的时机和耗时不符实时约束），所以 Core 全部用返回值表达错误：

```cpp
struct Status {
    ErrorCode code = ErrorCode::Ok;
    std::string message;   // 仅用于诊断，不是给用户看的文案
    explicit operator bool() const { return code == ErrorCode::Ok; }
};
```

- 返回值成功/失败用 `Status`，不用异常。
- `message` 是给开发者看的英文诊断文本；面向用户的本地化文案由 App 层根据 `ErrorCode` 生成。
- 实时线程内的失败路径必须无分配——因此那里用的 `Status` 消息要么是空串，要么来自静态字符串。详细规则见各接口头文件的注释。

## 6. 依赖与可选性

| 依赖 | 用途 | 缺失时 |
| --- | --- | --- |
| FFmpeg (libavformat/codec/util/swresample) | 解码与重采样 | 解码器报告 `NotSupported` |
| miniaudio（单头文件，vendor 进仓库） | 设备封装 | — |
| TagLib | 元数据与封面（两端同一个后端） | 元数据为空，仍可播放；封面回落音符字形 |
| SQLite | 媒体库 | 库功能不可用，仍可播放文件 |
| utf8proc（vendor 进仓库，C） | NFC/NFKC/casefold 归一化 | 派生键退化为原样字符串，不影响播放 |
| Qt 6 Quick | Windows 端 UI | App 层不构建 |

可选项的完整清单（含许可证与"为什么是它"）在 [DEPENDENCIES.md](DEPENDENCIES.md)。

元数据只有一个后端：**TagLib**，Windows 与 Android 同一版本（2.3.2）。Windows 从 pkg-config 取（MSYS2），Android 从 `third_party/taglib/` 源码 vendor 并交叉编译成静态库——NDK 没有 pkg-config，而仓库里也不该有两套标签解析规则：同一首曲子必须给出同一个标题与音轨号，否则「同一曲库两端排序不同」这种 bug 极难查，因为两端各自都「对」。TagLib 也是唯一能写标签的后端（T-B07）与唯一能读封面的后端（T-C09）。代价是 APK 体积（`libmp3jni.so` arm64 从约 20 MB 到 37 MB，未 strip），见 `docs/DEPENDENCIES.md` §3.1。

约束：**Core 层在缺少任何一个可选依赖时都必须能编译通过。** 这让仓库在任何一台装了编译器的机器上都能 `cmake -B build` 成功，也让 CI 不必先装 1.5 GB 的依赖。

同一条约束的第二种用法：**所有第三方库只能出现在 `core/src/` 的某个 `.cpp` 里**，`core/include/mp3/` 下面不许 `#include <libavcodec/...>`。这样换库时改动范围是可预期的。

## 7. 平台差异

| 事项 | Windows | Android |
| --- | --- | --- |
| 音频输出 | WASAPI（共享/独占/位精确） | AAudio（8.0+），OpenSL ES 兜底 |
| 位精确可达性 | 独占模式可做到（WASAPI exclusive） | 基本不可达：仅 Android 14+ 部分 USB DAC 支持 `MIXER_BEHAVIOR_BIT_PERFECT`，且为可选设备特性 |
| 缓冲大小 | 可低至 64 帧 | 通常 192–960 帧，由系统决定 |
| 采样率切换 | 重开流，断点至多几十毫秒 | 同；但 `Shared` 模式下 AAudio 走系统混音，通常固定 48 kHz |
| 后台播放 | 窗口关闭即退出（可配置） | `MediaSessionService` 前台服务 + 通知（T-B32） |
| 文件访问 | 任意路径 | 读：`READ_MEDIA_AUDIO` 下 `/storage/emulated/0` 可直接 `opendir`/`stat`；写：不可（`EPERM`）。单个文件播放仍走 SAF 的 per-document 授权（`content://` → fd） |
| 曲库扫描 | 直接 `stat()` 枚举目录 | **同样直接 `stat()` 枚举目录**，根是 `/storage/emulated/0/Music` 这类真实路径 |
| 元数据来源 | 文件本身 | 文件本身；MediaStore 可作补充 |

`AudioOutput` 接口将这些差异封装在两个实现后面；`Decoder` 在 Android 上需要通过文件描述符打开（`content://` URI 先由 App 层解析成 fd），这是它唯一需要平台适配的地方。

这个 fd 入口已经落地（T-B31）：`Decoder::open_fd(fd, display_name)` 的默认实现返回 `NotSupported`——只能按路径读的后端仍然是合法解码器，只是不能服务 SAF；`Player::open_fd` 与 `Player::open` 共用同一段设备格式协商、解码线程与位置上报，只在"怎么拿到字节"这一步分叉。FFmpeg 后端的做法是 `dup()` 一份描述符、包一个 32 KiB 的 `avio_alloc_context` 读/seek 回调、打上 `AVFMT_FLAG_CUSTOM_IO`，于是 `avformat_open_input()` 面对的就是一个普通的可 seek 字节流。两个必须记住的细节：`avio_alloc_context()` 不会替你设 `seekable`（要显式 `AVIO_SEEKABLE_NORMAL`，否则 demuxer 按不可 seek 的管道处理），读回调在 EOF 必须返回 `AVERROR_EOF` 而不是 0（返回 0 会让 `avformat_find_stream_info()` 无限重试）。**描述符的所有权归解码器**，调用方可以在 `open_fd` 返回后立刻关掉自己那份，两个生命周期不需要协商。

播放层同样有一条平台分叉，而且它决定了整个 App 的骨架：**播放器不能住在界面里**。Windows 上这件事不明显（窗口就是进程的可视部分，关窗即退出是预期行为），Android 上则是硬约束——`ViewModel` 随 Activity 销毁，播放器住在里面意味着换 App、熄屏、划掉最近任务都会停播。所以 Android 端的播放器实际持有者是 `PlaybackService : MediaSessionService`，界面通过 `MediaController` 与它对话，`CorePlayer : SimpleBasePlayer` 把 Media3 的 play/pause/seek/位置转发给 `NativePlayer`。这带来三条必须遵守的推论：**① `getState()` 在主线程同步调用**，而引擎每个方法都排在它自己的单线程 executor 上，所以 `CorePlayer` 必须自己缓存状态，不能在里面阻塞等引擎；位置用 `PositionSupplier` 从锚点外推，否则进度只在状态失效时跳。**② 那个 50 ms ticker 不是性能优化而是引擎要求**——core 只有被 `poll()` 时才察觉「播放结束」，熄屏时同样得有人 poll，这就是前台服务保活的实质内容。**③ `availableCommands` 只能声明有 handler 的命令**，多写一个 Media3 就会派给默认空实现，界面以为成功而状态不变。

扫描差异曾经被认为很大，实测之后很小——**两端跑同一份 `core/src/library_scanner.cpp`**。这条结论推翻过一版设计，值得把证据留下：

**① 应用进程内可以直接 `stat()` 和 `opendir()`。** 在 vivo V2157A（Android 14）上用应用内探针实测（`u:r:untrusted_app:s0` 上下文，已 `pm grant READ_MEDIA_AUDIO`）：

```text
--- chinese
dir=/storage/emulated/0/Music/Music/Chinese_etc
stat(dir).rc=0 isdir=1 mtime=1788173578000
opendir=OK
files=923 dirs=0 stat_failures=0
first_supported=/storage/emulated/0/Music/Music/Chinese_etc/BEYOND - 光辉岁月.mp3
first_size=12216541  first_mtime=1772207557000
--- music
dir=/storage/emulated/0/Music
stat(dir).rc=0 isdir=1 mtime=1796386942000
opendir=OK
files=1 dirs=7 stat_failures=0
```

`READ_MEDIA_AUDIO` 给的是**只读**（写探针报 `EPERM`），而这正好是扫描需要的全部。所以不需要 `DocumentFile`/SAF 树枚举，也不需要给 `register_file()` 加一条按 fd 注册的路径——`fs_util.cpp` 里的 `opendir`/`readdir`/`stat` 是纯 POSIX，NDK 下不用改一行。

**② `mtime` 是真实的，而且增量判据原样可用。** `stat()` 返回的 `st_mtime` 与 MediaStore 的 `date_modified` 实测完全一致（同一文件都是 `1772207557` 秒），内容改写后两者同步更新。所以 Android 侧只是"根目录从哪来"不同，`track_files` 的 `(file_size, file_mtime, fp_verified_at)` 判据（DATA_MODEL §2.5）一个字不用改。

**③ 曾经考虑过的 `GENERATION_MODIFIED` 方案被实测否决。** 原设想是用 `MediaStore.MediaColumns.GENERATION_MODIFIED` 配合 `MediaStore.getVersion()` 做增量判断，`DATE_MODIFIED` 作辅助。实测两条都不成立：

| 操作 | `generation_modified` | `date_modified` | `_size` |
| --- | --- | --- | --- |
| 基线 | 2795279 | 1796390308 | 65536 |
| 原地改写内容（长度不变） | 2795287（+8） | 1796390321 | 65536 |
| **`touch` 只改 mtime（内容不变）** | **2795289（+2）** | 1796390325 | 65536 |
| 追加内容 | 2795291 | 1796390329 | 73728 |
| 重命名（内容不变） | 2795293 | 1796390329 | 73728 |

第二行就是问题：**内容一个字节没变、只被 `touch` 过，`generation_modified` 也会变**——它跟踪的是 MediaStore 这一行的更新次数，不是文件内容。用它判"文件变了"会产生假阳性，代价是白算一次指纹。

更致命的是另一条：**直接改写文件内容、不发任何广播，等 14 秒后 `generation_modified` 与 `date_modified` 都不变。** MediaStore 不会自动感知外部写入，它只在被广播或自己 API 写入时才更新行。用 MediaStore 做增量判据会**静默漏掉所有由其它程序写入的改动**——假阴性比假阳性严重得多，它是丢歌，不是多算一次哈希。

对照之下 `stat()` 完全可靠：同一文件改写内容后 `mtime` 从 1796390458 → 1796390483，追加后 `size` 65536 → 73728，全部正确。

**所以最终定案：两端都用 `stat()` 做增量判据，MediaStore 只用来做权限与"哪些目录算音乐"这类枚举辅助（如果将来需要），不做变化检测。** 这条结论必须由 C 层验证才算数——Kotlin 的 `File` 能读不代表 `core/src/fs_util.cpp` 的 `opendir`/`stat` 能读，上面那段 `stat_failures=0` 的输出来自直接调 POSIX 的 native 探针。

**④ 枚举怎么进来是可替换的一层，不是重写一遍扫描。** `LibraryScanner` 拆成 `enumerate()`（只有步骤 1，产出 `std::vector<ScannedFile>`）与 `ingest()`（步骤 2–4，吃一份 `ScannedFile` 列表），`scan()` 是两者的串联；细节见 DATA_MODEL §2.8.2。两端默认都走 `scan()`，所以现在没有任何调用方受影响。这样拆的理由是 SAF：`library.scan_method = saf` 那条路（TODOLIST「未定」项）**只能在 Kotlin 里枚举**，SAF 树的唯一入口是 `ContentResolver.query()`，C++ 侧没有等价物。拆分之后那条路是"Kotlin 打包列表 + 一次 JNI 调用"，三态剪枝、改名识别、指纹登记都不用复制。

**⑤ 路径比较规则是 ASCII 大小写不敏感，两端一致，但只对曲库的扫描根成立。** `folder_path_key()` 无条件 ASCII 小写（`core/src/library_folders.cpp:78`，两份实现都没有平台条件编译）。这在 Android 上**不是近似而是事实**：`/storage/emulated` 是 `/dev/fuse`（`grep -c casefold /proc/mounts` = 0，折叠是 FUSE 层做的、不是文件系统特性），实测 `stat` 对 `/sdcard/CaseProbe`、`/sdcard/caseprobe`、`/sdcard/CASEPROBE` 返回同一个 inode 1858188，`mkdir` 仅大小写不同的兄弟目录报 `EEXIST`，而 `ProbeÄ` / `probeä` 是**两个不同的目录**（非 ASCII 不折叠）——正好是 `ascii_lower()` 的语义。同一台机器上 `/data`（ext4）确实大小写敏感，但曲库永远不扫 `/data`。
**边界（外置卷）：** 只有三种文件系统与 `folder_path_key()` 一致 —— NTFS、FUSE emulated、**exFAT/FAT32**（规范就是大小写不敏感）。**不一致的是 ext4 默认（无 `casefold`）与 F2FS 默认**：那张卡上若真有两个仅大小写不同的兄弟目录，折叠会把它们并成一个键，表现为"勾了两个目录只扫了一个"。这个近似是故意接受的——为它加平台/卷参数要沿 `LibraryFolderRules`、`LibraryFolderStore::set_checked`、`LibraryScanner` 三条路径传下去，还要从 `/proc/mounts` 推挂载点与 `casefold` 特性，只为修正一个病态情况；而典型曲库结构（`Artist/Album/Track`）几乎不会出现仅大小写不同的兄弟目录。完整的文件系统对照表、实测表、符号链接注意事项在 DATA_MODEL §2.8.1.1。

> 一个容易误判的现象：`adb shell run-as com.musicplayer3` 去读 `/sdcard` 会报 `Permission denied`，看起来像"应用读不到"。这是假象——`run-as` 的 SELinux 上下文是 `u:r:runas_app:s0`，而应用进程是 `u:r:untrusted_app:s0`，前者没有 media 读取权限。验证应用内的文件访问必须用应用内探针（写文件再用 `run-as ... cat` 读结果），不能用 `run-as` 直接跑二进制。

## 8. 尚未决定的事项

- 频谱可视化所需的 FFT 放在 Core 还是 App 层。
- 是否提供 Linux/macOS 构建（目前"尽力而为"；Web 端已明确不做）。
- Android 端 UI 动效与桌面端的一致性标准（见 §9 末尾）。

（DSD 的玩法已定：Windows 走 DoP，Android 只转 PCM。原先把这条列为"未定"是因为当时还没确认 Android 的位精确通路基本不可用，现在不再需要犹豫。）

（媒体库检索方案曾在 `LIKE` 与 FTS5 之间摇摆，现已定案：普通列 + `LIKE`，理由与实测见 DATA_MODEL §2.10。）

## 9. 两端各用各的 UI 框架

| | Windows | Android |
| --- | --- | --- |
| UI 技术栈 | Qt 6 Quick（QML + C++ 绑定） | Kotlin + Compose + Material 3 |
| 与 Core 的接口 | 直接 C++ 调用，QML 属性绑定 | JNI（App 层写桥，Core 侧只是一层薄 C 包装） |
| 媒体生态 | 自己管（窗口、任务栏缩略图、媒体键） | **Media3 接管**通知栏、锁屏、蓝牙按键 |
| 构建 | CMake + MinGW/MSVC + `windeployqt` | Gradle + AGP + NDK（交叉编译 Core） |

**真正的代价不是写两遍代码，而是维护两遍一致性。** 以后每加一个功能，用户会期待两端像同一个产品：配色、间距、动效曲线、文案、空状态。两套 UI 意味着两套设计系统，且必须在**同一份设计规格**上派生——否则半年后它们会变成两个长得不像的 App。这不是代码问题，纪律问题。

配套约束（写在这里是为了以后有据可依）：

- **设计规格先于实现**：配色、圆角、间距、字号、动效时长集中在一份文档里，两端只做"翻译"不做"发挥"。
- **功能边界两端一致**：不允许出现"这个功能只有 Android 有"。允许平台特有交互（如 Windows 的右键菜单），但不允许功能缺失。
- **Core 的能力只暴露一次**：JNI 桥和 QML 绑定都是对同一组 Core 接口的包装，不因为"Android 好写"就多开一个 Core 入口。


### 明确不变的

- Core 层一行代码都不用为这个改动改。
- 数据模型（DATA_MODEL）里所有表两端共用；曲库本就不同步（DATA_MODEL §0.1），不存在"手机库和电脑库打架"。
- 同步协议、播放统计口径、`work_key` 聚合规则，全部与平台无关。


### 视觉规格：统一设计语言，两端同一份（已定案）

三条设计决策已经定了，写在这里当作 UI 层的宪法，后面写任何界面前先回来对一次：

**① 统一设计语言（方案 A）：两端是同一个 App，不是两个各自像本地应用的软件。**

- Android 用 Material 3（`androidx.compose.material3`，官方参考实现），Windows 用 Qt Quick 的 Material 风格**向同一份规格对齐**，而不是改用 Fluent。
- **为什么不走"Windows 用 Fluent"这条路**（这是当时真正对比过的方案，记下来免得以后又想改）：Qt 6.8 起确实有官方的 FluentWinUI3 风格（`import QtQuick.Controls.FluentWinUI3`，跟 WinUI 3 与系统主题色走），但它**至今仍在开发中且明确列了未支持的控件**——`Dial`、`Drawer`、`HorizontalHeaderView`、`SplitView`、`StackView`、`SwipeDelegate`、`SwipeView`、`TreeViewDelegate`、`Tumbler`、`VerticalHeaderView`，遇到这些会回落到 Fusion 风格（见 [Qt 文档](https://doc.qt.io/qt-6/qtquickcontrols-fluentwinui3.html)）。而播放器**必然**要用 `StackView`（页面栈）和 `SplitView`（导航 + 内容分栏）——正好都在名单里。
- 允许的平台差异：**交互惯例**（Windows 右键菜单、Android 长按菜单）与**窗口形态**（桌面可多列/常驻侧栏，手机必须单列+底部导航）。视觉语言（配色、圆角、间距、字号、动效时长）必须一致。

**①-b 两条对 Windows 的明确让步**：

1. **Windows 用 Material 的 Dense 变体**（`QT_QUICK_CONTROLS_MATERIAL_VARIANT=Dense`）。Qt 官方明确建议桌面平台用 Dense，控件与字体都更小（见 [Material Style 文档](https://doc.qt.io/qt-6/qtquickcontrols-material.html)）。这不破坏统一性——**同一套设计语言，密度按输入设备调**：手机是手指（48dp 触摸目标），桌面是鼠标（32dp 级）。
2. **Windows 的标题栏与窗口边框走原生**（Windows 11 的 Mica / 自定义标题栏），**不纳入"视觉规格必须一致"的范围**。
3. **Windows 的字体引擎用 FreeType，不用 Qt 默认的 DirectWrite**。这是渲染后端而不是视觉规格：两套引擎在同一份界面上产出的截图无可辨差异，但 DirectWrite 在遇到缺字形时会扫描并注册整个字体目录，实测一个 `U+266F` 就 +18 MB 私有工作集。理由与切回开关见 [TODOLIST.md](TODOLIST.md) T-B26。Android 没有这个选择，走系统字体栈。


**② 导航：手机用底部导航栏，桌面用左侧常驻侧栏。**

- Android：Material 3 的 `NavigationBar`，四个入口——库 / 播放 / 搜索 / 设置。占 80dp 高度，对"边听歌边浏览"是划算的。
- Windows：同四个入口，改成左侧常驻侧栏（宽屏下底部导航是浪费横向空间）。
- **两端的信息架构相同**，只是容器不同。这样用户换设备不用重新学。

**③ 动态取色（Material You）：默认关闭，设置里可选。**

- Android 13+ 支持 `dynamicColor`，从壁纸取色自动生成配色方案。它确实好用，但对播放器有个具体问题：**主色会随用户壁纸变**，而我们想用品牌色，且专辑封面本身又是另一套配色源。
- 所以默认关、走我们自己的配色方案；设置里给开关（`ui.dynamic_color`，`device` 作用域——壁纸是设备相关的）。开启后动态取色覆盖主色，但**强调色与语义色仍由我们控制**，避免"danger 按钮变成绿色"这类事故。
- 深色模式不在这里讨论：它是默认跟随系统的，不属于"风格选项"。

**④ 不引入第三方 QML 组件库，只借鉴其 token 结构。**

2026-11-29 评估 HuskarUI（0.7.0.1，MIT）后否决：Qt 私有头强依赖、strip 后 10.6 MB 占 Windows 包预算 27%、常驻 private +18.7 MB、单人维护 65 star（本仓库 DEPENDENCIES §2 第 2 条判据）、Ant Design 与上面的 Material 3 定案冲突。实测数据与源码级限制见 [DEPENDENCIES.md](DEPENDENCIES.md) §3.4。

借鉴的是它的**组织方式**而不是代码：把设计规格收成一个 QML 单例（`apps/windows/qml/Theme.qml`），控件只引用 token 不写字面量。这条与上面「设计规格集中一份」是同一件事的两面——那份规格要有一个代码里的落点，否则它只是文档。

这个落点已经建成（T-H18，2026-11-29）：`apps/windows/qml/Theme.qml` 是 Windows 端唯一的设计规格来源，`apps/windows/qml/` 下的 QML 不再出现 `Material.color(...)`、`Material.Shade*`、字面 hex 或数字字号。迁移经像素级比对验证（内容区 `diff>3` 像素数为 0），即"翻译而非发挥"在实现层面成立。

一处平台缺陷需要记在这里，因为它影响"两端曲线一致"这条规格：**Qt 6.12.1 的 QML `easing.bezierCurve` 赋值无效**，Material 3 的 cubic-bezier 控制点无法直接用于 Windows 端动画。当前做法是取最接近各自 M3 目标的 Qt 命名曲线（`OutCubic`/`OutExpo`/`InCubic`，全区间最大误差 0.132/0.155/0.046），因此**Windows 端动效曲线与 Android 端不是数值相同，而是形状近似**。这是已知偏差，不是疏漏；Qt 修复后换回 bezier 数组即可，其余代码不动。数据与排查方法见 [KNOWN_ISSUES.md](KNOWN_ISSUES.md) 第 2 条。

### 由此产生的硬约束

- **Android 15 起对 targetSdk 35 的应用强制 edge-to-edge**（内容延伸到状态栏与手势条之下），SafeArea 不是可选项，必须从一开始按"沉浸式 + 安全区避让"设计。这是平台要求，不是风格选择。
- **设计规格集中一份**（配色表、间距刻度、字号阶梯、圆角阶、动效曲线与时长），两端只做"翻译"不做"发挥"。这是"两套 UI 不分叉"的唯一保障。
- 由于两端视觉要一致，**Windows 端不允许为了"更像原生"而偏离规格**——想偏离就得先改规格，而改规格意味着两端一起改。**唯一例外是上面三条让步**：密度用 Dense 变体、标题栏与窗口边框走原生、字体引擎用 FreeType。
