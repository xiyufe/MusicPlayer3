# TODO

**这份文档是什么：** 功能待办清单。**要做什么、做了什么、为什么这样做**都在这里。已经做好的打勾，没做的空着，一眼能看出进度。

路线图（[ROADMAP.md](ROADMAP.md)）讲"哪个版本做什么"，这份清单讲"每一件事具体是什么、有哪些坑"。

---

## 使用说明

**勾选规则：**

| 写法 | 含义 |
| --- | --- |
| `- [x]` | **已完成**（代码能跑、验证过） |
| `- [ ] 📐` | **设计已定**：方案确定到可以直接写代码，但代码还没写 |
| `- [ ]` | 未开始（还没设计，或设计还没定） |
| 🧑 | 你提出的想法 |
| 🤖 | 我提出的建议 |

**编号：** 每项有 `T-xx` 编号。你讨论时直接说编号，不用重新描述一遍。

**开工前先读 [COLLABORATION.md](COLLABORATION.md)：** 里面是用户定的长效规则、判定"这是错误"的三条判据、已犯错误的清单（十二条）、由此定下的五条做法。

**为什么把「设计已定」单独标出来：** 「想清楚了」和「能跑了」是两件事，混在一起会让人误以为进度比实际快。📐 表示方案定了、不动工；`- [x]` 表示真的跑起来了。

---

## 总览

| 区域 | 已完成 | 设计已定 | 未开始 | 合计 |
| --- | --- | --- | --- | --- |
| A 仓库骨架 | 6 | 0 | 0 | 6 |
| B 播放内核 | 29 | 2 | 5 | 36 |
| C 曲库 | 5 | 8 | 4 | 17 |
| D 播放历史与统计 | 0 | 9 | 2 | 11 |
| E 同步与备份 | 0 | 10 | 4 | 14 |
| F 智能播放列表（推后到 v0.5+） | 0 | 5 | 3 | 8 |
| G 歌词 | 0 | 5 | 1 | 6 |
| H UI 与体验 | 20 | 3 | 9 | 32 |
| **合计** | **60** | **42** | **28** | **131** |

> **v0.1「最小可听」已经能跑了**（2026-11-26）：打开一个音频文件，Windows 上能听到声音，能暂停、能拖进度条 seek，全程零 underrun。技术栈是 g++ 16.2 + MSYS2 Qt 6.12 + FFmpeg 9.1 + miniaudio 0.11.26，`ctest` 九个测试套件全绿。
>
> **v0.2 进行中**：元数据（T-B07）、音量（T-B20）、播放队列与上一首/下一首/随机/循环（T-B21）、记忆上次状态（T-B11）都已完成。界面现在是封面 + 标题 + 艺术家 · 专辑，底栏有完整的走带控件和音量滑块，窗口大小与位置下次启动会恢复。播放列表（T-B23，SQLite 存储 + 侧栏面板，增删/拖拽排序/双击播放）也已完成。播放队列现在会跨重启保留（T-B25）：侧栏改成「播放列表 / 播放队列」两页签，队列条目缺失文件时变灰不播，右键可以「下一首播放」与「添加到播放队列」。加歌现在从队列页或播放列表页多选右键「添加到播放列表」，按路径判重、跳过几条会明确报数（T-B23）。还剩曲库封面缩略图缓存。FFmpeg 已换成自编译的音频专用版（T-H15，2.07 MB），`ctest` 9/9。
>
> **2026-11-27 修掉一个"音频被吃掉"的严重缺陷**（见 T-B22）：环形缓冲的部分写入把没塞进去的帧直接丢掉，10 秒的文件 6.2 秒就播完、并伴随 30 ms 周期的破音。现已补上一个回归测试 `core.playback`，专门量"墙钟时间 vs 内容长度"。
>
> **2026-11-27 拔耳机不再卡死**（见 T-B24）：改监听 WASAPI 端点广播（`IMMNotificationClient`），默认设备一变就重建输出流并回到原位置。原来的心跳方案已删除——它只能发现"帧数不动"，发现不了"设备换了但流还活着"。
>
> **2026-11-28 修掉两个内存问题**（见 T-B26）：①字体引擎换成 FreeType。DirectWrite 下某个控件遇到它字体里没有的字形（♯、∀、罗马数字、emoji）会扫描并注册整个字体目录，**一个字符 +18 MB、+400 句柄**，与队列行数无关；FreeType 下该开销消失，对照截图无差异。留了 `ui/font_engine` 设置键作为切回 DirectWrite 的逃生口（设置界面见 T-B27）。②队列 20000 行时加载失败：`ORDER BY position` 无索引会建 SQLite 临时排序文件，临时目录不可用时整条查询失败并报误导性的 `unable to open database file`，已加索引。
>
> 但**别把打勾理解成产品完成**：打勾的是 A 区骨架、B 区的播放管线与最小界面。曲库、播放历史、同步、歌词、智能列表这五块（C–G）**一行代码都没有**，只有数据模型。C–G 的 📐 仍然只表示"方案确定到可以动手"。H 区那 4 条打勾的是**技术选型与规格定案**（选定了技术栈和视觉规格，不是写完了界面）。

---

## A. 仓库骨架

- [x] **T-A01 GPL-3.0 协议文件**
  许可证全文已放入仓库根。选 GPL-3.0 而非 MIT/Apache 的原因：要链 FFmpeg（可能启用 GPL 组件）和 Qt，GPL-3.0 与两者都兼容，并且能保证任何改进都回流。第三方库的许可证矩阵见 [DEPENDENCIES.md](DEPENDENCIES.md) §5。

- [x] **T-A02 `.gitignore` / `.gitattributes`**
  `.gitattributes` 统一 `eol=lf`，避免 Windows 上改一行显示整文件变更。

- [x] **T-A03 Core 层公开头文件**
  `core.h`（`Status` / `ErrorCode`）、`audio_format.h`、`decoder.h`、`audio_output.h`。全部返回 `Status` 而不是抛异常——实时音频线程里不能有异常。

- [x] **T-A04 Null 输出后端可跑**
  按墙钟速度在独立线程渲染，不依赖声卡。**这不是占位桩**，它的用途是：WASAPI/AAudio 和 FFmpeg 都还没到位时，整条管线仍能跑通、能在没有声卡的 CI 上测。

- [x] **T-A05 冒烟测试 38 项断言**
  手写断言，无第三方框架。它抓到一个真实缺陷：`close()` 后 `format()` 返回默认构造值，没法判定关闭状态 → 补了 `is_open()`。

- [x] **T-A06 CMake 脚本**
  顶层 + core + tests + `apps/windows`。2026-11-26 首次真实 configure 通过，探测到 miniaudio / FFmpeg / TagLib（2.3.2）/ SQLite（3.54.1），`cmake --build` 全绿、零警告。前端用 `MP3_BUILD_WINDOWS_APP` 开关包起来，找不到 Qt6 时只跳过前端、core 与测试照常构建。

---

## B. 播放与解码

项目主线的核心。**全部功能都建立在"能正常听歌"之上。**

- [x] **T-B01 解码器接口**
  `Decoder::open/read/seek`，单线程契约、无内部锁。三种后端共用同一份头文件，FFmpeg 类型一个都没漏进 `<mp3/decoder.h>`。

- [x] **T-B02 音频输出接口**
  `RenderCallback` 契约写死在注释里：实时线程、禁分配/锁/阻塞/日志/异常、必须恰好填满 `frame_count`。违反契约表现为爆音或死锁，事后极难查，所以契约必须写在头文件里而不是 wiki 里。

- [x] **T-B03 时基方案：设备即时钟**
  在设备回调里拉帧，解码慢表现为 underrun 而不是双时钟漂移。交叉淡化和 gapless 都依赖这一点。

- [x] **T-B04 FFmpeg 解码后端**
  `core/src/backend/ffmpeg/ffmpeg_decoder.cpp`。**六个真实格式的解码结果与 ffmpeg 自己的解码器逐位一致**（mp3/aac/vorbis/flac，含 22.05k→48k 与 96k→48k 重采样、单声道上混，`max_abs_diff=0.00000000`）。
  三个踩过并修掉的坑：①MP3 首帧 pts=1105（编码器延迟），用 pts 推位置会让进度条一开始就跳，改为按解码帧数累加；②`AV_CHANNEL_ORDER_UNSPEC` 曾把普通立体声判成不支持，只能排除 ambisonic；③重采样器尾部不冲洗会每首少几毫秒（2.000 s 只出 95983/96000 帧），补 `drain_resampler()` 后精确 96000。

- [x] **T-B05 音频输出后端（miniaudio）**
  `core/src/backend/miniaudio/`，miniaudio v0.11.26 单头文件 vendor 进 `third_party/`。共享、独占、位精确三档都已实现，Windows 上 WASAPI 真实出声验证通过（`rendered=159840 frames, underruns=0`）。
  **选它而不是手写 WASAPI**：一套 API 同时覆盖 WASAPI（共享+独占）与 Android 的 AAudio/OpenSL，手写 WASAPI 要 600–700 行且只解决 Windows。
  适配层补的三处语义差距：①miniaudio 会静默重采样，所以 `Shared`/`BitPerfect` 在 `ma_device_init` 之后必须比对 `internalSampleRate/internalChannels/internalFormat`，不等就拆掉并报错；②`BitPerfect` 用「采样率/格式/声道全传 0 让 miniaudio 挑设备原生几何」实现，这是唯一能做到零转换的方式（WASAPI 独占永远用设备原生采样率，请求的 44.1k 会被静默忽略）；③`flush()` 在 miniaudio 没有对应物，用 `stop(); start()` 近似——WASAPI 的 `IAudioClient::Reset()` 本来就会丢弃端点里未播的帧。

- [x] **T-B06 音频文件格式支持**
  已列出 20 种扩展名：mp3/flac/ogg/oga/opus/m4a/mp4/aac/wav/aiff/aif/ape/wv/wma/dsf/mka/m4b/caf/w64/tta。实际能播几种取决于 FFmpeg 编译配置。
  **2026-11-28 用音频专用构建实测**（走 `mp3::create_decoder()`，非直接调 libav*）：flac / mp3 / vorbis(.ogg, .oga) / opus(.opus, .mka) / aac(.m4a, .aac ADTS) / alac(.m4a) / pcm_s16le(.wav) / pcm_s16be(.aiff) / wavpack(.wv) / tta(.tta) / wmav2(.wma) 全部解码成功，帧数与完整版 FFmpeg 逐一相同。
  **`.dff` 已从扩展名列表移除**（2026-11-29）：FFmpeg 9.1 没有 DSDIFF 解复用器（只有 `.dsf`），`libavformat/allformats.c` 里只有 `ff_dsf_demuxer`；`iff` 是 Amiga IFF 不是 DSDIFF。留着这条扩展名等于承诺一个打不开的格式，所以去掉，格式适配记在下面「未定」。`smoke_test` 加了断言钉住「`dff` 不在列表、`dsf` 仍在」。
  **2026-11-30 新增 `is_file_supported(path)`，按文件头判定**：`is_extension_supported()` 只比字符串、不碰磁盘，一张 JPEG 改名成 `.mp3` 也会通过。新函数读前 16 字节按容器签名分派——`fLaC`/`OggS`/`MAC `/`wvpk`/`TTA1`/`ID3`/`caff`/`RIFF`+`WAVE|W64 `/`FORM`+`AIFF|AIFC`/偏移 4 的 `ftyp` 判为音频；PNG/JPEG/GIF/BMP/TIFF/ZIP/RAR/7z/PDF/RTF/gzip 以及 RIFF 下的 AVI/WEBP、FORM 下的 ILBM 判为拒绝；签名不可判的（裸 ADTS、APE、WavPack、TTA、无标签 MP3）才回退扩展名。实测开销 **0.042 ms/文件**（3000 个合成文件三测 0.045/0.042/0.043），10 万文件约多 4 秒。扫描器 Pass 1 改用它，并且把未勾选子树的判断挪到判文件之前（跳过的目录不该为每个文件付 open 成本）。`smoke_test` 新增 `test_file_signatures()` 16 个夹具，`library_scanner_test` 新增 `test_scan_ignores_misnamed_audio()`（JPEG 扮 `.mp3`、PNG 扮 `.flac` 不计入 `files_seen`）。

- [x] **T-B07 元数据读取（TagLib）**
  已实现（`core/include/mp3/metadata.h` + `core/src/backend/taglib/`）。读标题、艺术家、专辑艺术家、专辑、流派、年份、音轨号、碟号，以及采样率/声道/码率/时长，封面单独按需取（`read_cover()`）。三个实现要点：①**封面不是 `TrackMetadata` 的成员** —— 实测封面 18–42 KB，一万首会白占几百 MB，而几乎没人会看全部行的封面；②Windows 上 `TagLib::FileName` 是 class（内部 `const std::wstring`），`char*` 那支走 ANSI 码页，**UTF-8 路径必失败**（实测 `isNull()==1` + stderr `TagLib: Could not open file`），所以自己写了 `utf8_to_wide()` 转 UTF-16；③`FileName` 既不可默认构造也不可赋值，只能返回临时对象。UI 侧：`PlayerController` 在 GUI 线程同步读（实测 0.06–0.07 ms，换线程只换来生命周期问题），无标签时回落文件名且不报错。

- [ ] **T-B08 封面缓存**
  缩略图按需生成，不每次读原图（一张 3000×3000 的封面解码要几十毫秒，列表滚动会卡）。
  v0.2 已做的是**单曲封面显示**（`apps/windows/cover_provider.cpp`：`QQuickImageProvider`，解码时用 `QImageReader::setScaledSize` 让 JPEG 按 DCT 因子直接缩到 512 px，避免全解 36 MB）。**这个缓存只针对"当前播放的那一首"**；曲库网格/列表的缩略图缓存仍未做，那是这条待办的本体。
  踩到的坑：`QImageReader` 没有 `QByteArray` 重载，而 `QByteArray` 能隐式转 `QString`，所以 `QImageReader reader(bytes)` 会静默选中**文件名**构造函数，去打开一个由二进制垃圾组成的路径（报 `File not found`）。必须用 `QBuffer` 包一层才是 `QIODevice` 重载。

  **这条待办值不值得做——2026-11-27 实测数据**（同一台机器，Release 构建，各 30 次取中位数）：

  | 步骤 | 耗时 |
  | --- | --- |
  | 从 FLAC 容器里取出 PICTURE（42 KB） | 128 µs |
  | 把这张 500×500 JPEG 缩到 128×128 | 590 µs |
  | 合计（冷路径，没有缓存） | **734 µs** |
  | 改成读 5 KB 的现成缩略图 + 解码 | **168 µs** |

  对 500×500 这一档，冷热只差 4 倍，一百张是 73 ms vs 17 ms，**都还够用**。真正拉开差距的是大封面：

  | 封面 | 缩到 128×128 的单张耗时 |
  | --- | --- |
  | 3000×3000 JPEG | **4.3 ms** |
  | 2000×2000 PNG | **34 ms** |

  JPEG 的 `setScaledSize` 走 DCT 缩放，能省的只有 1/8 那一档，再往下就是要全解；PNG 没有 DCT 缩放，`setScaledSize` 帮不上任何忙，必须全解再缩。一百张网格滚动一遍：3000 的 JPEG 要 430 ms、PNG 要 3.4 秒，**这就是卡顿的来源，也是这条待办存在的理由**。
  结论：**值得做，但不属于 v0.2**——v0.2 没有曲库网格，只有"当前播放这一首"，冷路径 734 µs 完全察觉不到。等 v0.3 曲库网格落地时一起做，届时缓存键用 `tracks.fingerprint`（跨设备、跨搬文件都稳定），缩略图存到应用数据目录下一个固定大小的目录里。

- [x] **T-B09 拖拽进度条：松手才 seek**
  已实现（`apps/windows/qml/SeekSlider.qml`）。三个必须一起解决的问题：①把 `value` 绑到播放位置又要允许拖动会形成回路——20 Hz 轮询会在拖动中不断抢回滑块，所以绑定带 `when: !pressed`；②每移一像素 seek 一次会打爆解码器，只在松手时发一次；③`Slider` 不是 `AbstractButton`，没有 `released` 信号，结束拖拽只能观察 `pressed` 的下降沿。

- [x] **T-B10 键盘快捷键**
  空格播放/暂停、左右方向键各跳 5 秒（`Shortcut` 三条）。

- [x] **T-B11 记忆上次状态**
  已实现：音量、播放模式（循环档位 + 随机开关）、窗口几何（`width`/`height`/`x`/`y`/`maximized`）。音量与播放模式走 `PlayerController::saveSettings()`／`loadSettings()`（`QSettings` 默认构造，靠 `main.cpp` 里的组织名/应用名定位到同一个 ini），窗口几何走 QML 的 `Settings { category: "window" }`，两者落在同一个配置文件里，不是两份。
  三个实现要点：①**只在关闭窗口时写几何**，拖动过程中写会把配置文件刷成几十次每秒；②**最大化时不保存几何**，否则取消最大化会得到一个全屏大小的矩形；③恢复位置前先检查那块屏幕还在（`positionIsOnSomeScreen()`，要求至少 80×40 px 落在某个 `availableGeometry` 内），否则拔掉显示器后窗口会开在屏幕外、拖不回来。
  读取时对音量做 `isFinite` + `clamp(0,1)`、对循环档位做 `clamp(0,2)`：配置文件是用户可以手改的文本，坏值不应该让程序起不来。写失败（只读配置文件、受管机器）时静默继续，`saveSettings()` 不去检查 `status()` —— 丢一个偏好不该变成播放错误。
  **沙箱限制（记录备查）**：DSH 沙箱对本进程拦截 `%APPDATA%\Roaming` 的写入（`CreateDirectoryW` 返回 `ERROR_ACCESS_DENIED`、`CreateFileW` 返回 3、注册表同样被挡），而 `%LOCALAPPDATA%Low` 与工作目录可写。因此持久化用 `QSettings::setPath()` 指向工作区内目录的探针程序验证（3 项全过），没有改生产代码去迁就测试环境。

- [ ] **T-B12 gapless 播放（预解码下一首）**
  v0.5。

- [ ] **T-B13 交叉淡化 0–12 秒可调**
  v0.5。

- [ ] **T-B14 10 段图形均衡器 + 预设**
  v0.5。

- [ ] 📐 **T-B15 输出模式三档：`Shared` / `Exclusive` / `BitPerfect`**
  `OutputMode` 枚举已扩成三个值（`core/include/mp3/audio_output.h`）。三档的分界线不是"谁更强"，而是**承诺什么**：

  | 档 | 拿到什么 | 没承诺什么 |
  | --- | --- | --- |
  | `Shared` | 一定成功，能和其他 App 同时出声 | OS 可任意重采样、加效果、过音量 |
  | `Exclusive` | 独占设备（别人抢不走，也抢不走别人） | **不保证位精确**——驱动内部仍可能转换，系统音量仍可能挂在路径上 |
  | `BitPerfect` | 独占 + 承诺样本不被改动：不加软件音量、不重采样、流格式必须等于设备原生格式 | 不承诺一定成功 |

  **`BitPerfect` 协商失败必须报错，不能静默降级。** 静默降级比不支持更糟：用户以为在听直通，实际 OS 在偷偷重采样，而且他永远不会知道。这条是 `open()` 契约，写进了头文件注释。

  **设置项**：`audio.output_mode`（枚举，默认 `Shared`，scope `device`）。必须是 `device` 作用域——PC 上的独占设置推到手机上毫无意义（设备名都不一样），而且会导致手机端打不开设备直接哑掉。

- [ ] 📐 **T-B16 不同采样率连播：每次采样率变化就重开流（方案 A）**
  曲目 44.1k → 96k 连播时，两种做法：①重开设备流到新采样率；②把所有曲目重采样到固定率。**定案①**，理由是采样率直接决定听到什么，而重开的代价只是一次短促的断点。

  **这条只在 `Exclusive` / `BitPerfect` 下有意义。** `Shared` 模式下流格式就是 OS 混音格式（Windows 通常是 48k 固定），重开只是把同一件事再做一遍，所以共享模式始终一条流、由 OS 重采样。

  **必须写明的两个后果**：
  1. **采样率变化的边界处不可能 gapless，也不可能交叉淡化。** 同一采样率的相邻曲目两者都照常工作（T-B12/T-B13 不受影响）；跨采样率的边界就是一段几百毫秒的静默。这是有意接受的代价，不是 bug。
  2. 重开流期间必须保证不出现爆音：先 `stop()`，`close()`，`open()` 新格式，`start()`，全程由解码线程预填缓冲区，不能让声卡回调拿到半截数据。

- [ ] **T-B17 Android USB DAC 位精确直通（「遥遥无期」档）**
  不是 v0.x 的事，只是记在案。Android 14+ 有 `setPreferredMixerAttributes()` + `MIXER_BEHAVIOR_BIT_PERFECT`，但：

  - 它是**可选设备特性**，厂商要在 `usb_audio_policy_configuration.xml` 的动态 mix port 上挂 `AUDIO_OUTPUT_FLAG_BIT_PERFECT`，绝大多数手机没有。
  - 该模式下**框架不提供软件音量**，音量必须由硬件控制，UI 得跟着改。
  - 实测连锁：Pixel 9 Pro XL（Android 17）上 YouTube Music 恒走 48k 混音器、Apple Music 到 192k 但 `BitPerfect=false`、Tidal 直接是 16 位 AudioTrack。Google issue tracker 上报告者的原话是 "It's purely an adoption problem."

  **结论**：Android 只承诺"尽力提升"——默认走 AAudio 原生采样率，能试 bit-perfect 就试，失败静默回落到 `Shared`（这一处允许回落，因为它本来就是尽力而为，与我们自己的 `BitPerfect` 档契约不矛盾）。DSD 在 Android 上只能走 DoP，原生 DSD 不做。

- [x] **T-B18 Core 层播放器 `mp3::Player`**
  `core/include/mp3/player.h` + `core/src/player.cpp`。解码线程 + 设备实时回调 + 应用线程三层，中间隔一个 SPSC 帧环形缓冲（0.5 秒容量）；回调里只读环形缓冲与原子量，绝不做分配、加锁或阻塞。

  **修掉一个自己写出来的竞态崩溃**：第一版在 `open()` 里先启动解码线程、再用同一个线程去预填充 → 两个线程同时读写同一个 `Decoder`（契约要求单线程）→ 直接段错误。修法是把预填充拆成 `prefill()`（worker 不存在时由调用线程跑）与 `fill_at_least()`（worker 内部用），共用 `read_once_into_ring()`。

  seek 精确到帧（实测 1.800 s 请求落 1.800 s），暂停时位置完全冻结（1.130 → 1.130，delta 0.0000），全程 `underruns=0`。

- [x] **T-B19 Qt Windows 前端（v0.1 最小可听）**
  `apps/windows/`：`main.cpp` + `PlayerController`（八个 `Q_PROPERTY` + 四个 `Q_INVOKABLE`，20 Hz 轮询核心并只在变化超过 1 ms 时发信号）+ `Main.qml` / `NowPlayingBar.qml` / `SeekSlider.qml`。

  刻意没有的东西：曲库浏览、封面、音量条、标签读取（标题暂时用文件名）、多文件队列。v0.1 的验收标准只有一条——**打开一个文件，听到声音**。

  已知限制：`QFileDialog` 走 QML `FileDialog`，Windows 上是 Qt 自绘的对话框而不是原生；`--help` 之类一概没有。（原先还有「命令行只接受一个文件参数」这一条，那个入口在 T-C13 收敛加歌入口时已删除，见该条规则 9。）

- [x] **T-B20 音量：Core 层带渐变，UI 层一条滑块**
  `core/include/mp3/gain.h` + `core/src/gain.cpp`（自由函数）+ `Player::volume()`／`set_volume()`。
  **增益本身平凡，"不产生咔哒"才是难点**：跳变一个采样在安静段落和耳机上都听得见，所以变化跨一个设备块（约 10 ms）线性渐变——短到感觉即时，长到听不见。做成自由函数而不是 `Player` 的方法，因为算术才是有风险的部分（四种采样格式、两端饱和），也是唯一能脱离声卡做单元测试的部分（`core/tests/gain_test.cpp`，9 组 31 项断言）。
  三个必须记住的细节：①**U8 的静音是 128 不是 0**，搞错不会削波而是加直流偏置（听起来是低频嗡嗡声，比明显缺陷更难查）；②`s32` 必须用 double 算 `llround`，`int32 × float` 在两端附近的舍入正好落在削波判定的地方；③增益等于 1.0 时**直接返回不乘**，保持采样逐位一致——解码测试就是靠这个比对。
  QML 侧音量滑块与进度条同一套做法：`Binding { when: !pressed }` 单向绑，`onMoved` 才写回，否则 20 Hz 轮询会一直抢滑块。
  顺带一条实测结论：`U+1F507`–`U+1F50A`（喇叭图标）**不在 `Segoe UI Symbol` 里**，会回退到 `Segoe UI Emoji`——所以音量标签用的是「音量」两个字而不是喇叭字形，字体回退的 48 MB 代价见 T-B19 的注释。

- [x] **T-B21 播放队列 + 上一首/下一首 + 随机 + 循环**
  `core/include/mp3/play_queue.h` + `core/src/play_queue.cpp`（`RepeatMode{Off,All,One}`，`next(bool manual)`／`previous()`／`reshuffle()`），App 层接在 `PlayerController` 上：打开文件即把**所在文件夹**设为队列（`QCollator::setNumericMode(true)` 自然排序，让 "Track 2" 排在 "Track 10" 之前）。
  **洗牌是"生成一次顺序并保存"，不是"每次随机取一首"**（T-H03 的同一条规则）：两首歌时看不出区别，一百首时立刻暴露——会重复刚播过的，而且"上一首"回不到真正的上一首。重洗时机只有两个：播完一轮（避开刚播完那首）、手动按钮。
  **"播完"与"用户暂停"必须能区分**：`poll()` 里先记 `was_playing`，核心 `poll()` 回收 EOS 后如果从 playing 变 not playing 且位置已在总时长 0.25 s 以内才算播完；用户按暂停时把 `awaiting_advance_` 置 false。少这一条，暂停在结尾附近就会被当成播完而自动跳到下一首。
  队首按"上一首"回到当前曲开头（`seekTo(0)`），这是所有播放器的共识行为。`PlayQueue` 明确 `= delete` 拷贝构造与赋值，避免队列被意外复制成两份各自推进的游标。

- [x] **T-B22 环形缓冲的部分写入必须保留余量（严重缺陷，2026-11-27）**
  `core/src/player.cpp` 的 `FrameRing::write()` 是**部分写**语义（返回实际写入帧数，塞不下就不塞）——这是对的，生产者不能阻塞音频回调。错的是两处调用都忽略了返回值，把没塞进去的帧**直接丢弃**。修法是加一个 carry 缓冲：没进环的尾巴留在那里，下次写之前先补完。
  **为什么这是"常见路径"而不是边界情况**：解码器按 MP3 帧粒度交付（实测 ~1254 帧/次），设备按 480 帧消费，两者不整除，环几乎总是接近满——所以每次接近满环都会截断一部分。
  **症状**：一段 10.000 s 的文件 6.214 s 就播完（丢 3.76 s 音频），进度条却是对的（`playhead_` 按送进设备的帧数走）。听感是「明显加速 + 破音」：`phase.exe` 逐块拟合出 30 ms 周期的相位不连续（干净块 `resid 0.02%` → 过渡块 `51%` → 过渡块 `20%` → …），`an.exe` 报 440 Hz 被拟合成 438.23 Hz、相关系数只有 0.877、FFT 出现 431.4 / 467.65 Hz 两根边带。修后同一个采集是 **440.01 Hz、相关系数 0.999、边带完全消失**。
  **为什么单测全绿也没发现**：没有任何一个测试量"墙钟时间 vs 内容长度"，解码与设备的单元测试各自都是对的。新增 `core.playback`（`core/tests/playback_test.cpp`）专门堵这个洞：播一个 1 秒的文件，要求墙钟比在 0.90–1.10 之间，并把音量设成 0.001（不能设 0——增益为 0 会走 `render()` 的静音分支，playhead 不推进，永远到不了 EOS）。
  顺带修掉 `poll()` 的结束判据：还要求 `carry` 为空，否则最后那一小段会被判成"播完了"而丢掉。

- [x] **T-B23 播放列表：SQLite 存储 + 侧栏面板（2026-11-27）**
  `core/include/mp3/playlist.h` + `core/src/playlist.cpp`（`PlaylistStore`）+ `core/tests/playlist_test.cpp`（8 组）、`apps/windows/playlist_controller.h/.cpp`（两个 `QAbstractListModel`）、`apps/windows/qml/PlaylistPanel.qml`。表结构照 [DATA_MODEL.md](DATA_MODEL.md) §2.7 建，所以 v0.3 曲库落地时不用改表。
  **本地路径不放进参与合并的行里**：`playlist_items` 是跨设备同步的实体，同一首歌在两台机器上的路径必然不同，路径塞进去会让对端的路径覆盖本机。所以路径放设备私有侧表 `playlist_item_sources(item_uid, path)`，`playlist_items` 只保留 `ref_fingerprint` / `ref_*` 这些与位置无关的引用。`playlist_items.track_id` 也保持 NULL——曲库是 v0.3 的事。
  **顺序用稀疏 `order_key`**（间隔 1024），移动一条是单次 UPDATE；只有中点插到没有间隙时才整表重编号。省掉这个，每拖一次就要重写全部行。
  **每次改动后整体重查 SQLite**，不做增量维护模型：一个列表几十行，全量重载是微秒级，换来的是"模型与数据库不可能不一致"。
  **拖拽是两步手势**：按下记起点、移动只更新落点指示线、松手才提交 `moveItem()`。每次跨行就提交会因为控制器整体重查 SQLite 而重置模型，把按下一起取消掉。
  **播放列表点一行 ≠ 打开一个文件**：`openFile()` 会把所在文件夹设成队列（文件管理器双击需要这个），但从列表里点一行时 next/previous 必须跟着用户正在看的列表走。所以新增 `PlayerController::playWithQueue(paths, index)`，队列显式给。
  **丢失文件的条目仍显示、但不进队列**：用户需要看到它才能重新指向，而把它塞进队列会变成播放中的静默停顿。目标行会重新映射到新队列索引上。
  **窄窗口的侧栏改浮层**：底栏硬下限约 470 px，250 + 470 = 720，所以 `width < 760` 时侧栏不再占布局、改为浮在播放器上（抽屉式），且首次变窄时自动收起。硬挤会把进度条与总时长推出右边界——点不到的控件比被盖住的封面更糟。
  **软删除留到同步时再做**：现在 `delete_playlist()` / `remove_item()` 都是硬删除。墓碑的价值是"防止合并时已删除的条目被对端复活"，没有对端时它只是一行没人读的数据。
  **加歌只有一条路：从队列行或另一个列表行右键「添加到播放列表」**（2026-11-28 改）。原来有个「添加」按钮开文件选择器，一次只能挑一个文件，而且会把已经在列表里的歌再添一遍——`addUrls()` 只按后缀过滤，从不判重。现在文件选择器整条路径删掉（含 `FileDialog addDialog` 与 `describe_file()`），加歌入口只剩队列页与播放列表页的多选右键菜单。
  **判重按路径，不按内容指纹**：`PlaylistStore::add_items()` 先一次 SELECT 出该列表全部现有路径装进 `unordered_set`，逐条 `seen.insert(path).second` 判重，整批在一个事务里。结果用 `AddItemsResult{added, duplicate, no_path}` 回报，界面上拼成「已添加 %1 条，跳过：已存在 %2 条，%3 条没有文件路径」——**静默跳过是最坏的做法**，用户会以为加进去了。不用指纹是因为读指纹要读文件（1 万首就是几十秒），而"同一首歌"在这里只意味着同一个文件。
  **路径必须在控制器里归一化**：`appendItems()` 把每条 `QFileInfo(...).absoluteFilePath()` 之后再交给 store。判重比的是字符串，相对路径与绝对路径会被当成两首不同的歌（实测数据库里出现过 `.probe/music/x.flac` 与 `D:/.../.probe/music/x.flac` 两条）。core 层故意只比原始字符串，归一化是拥有文件系统上下文的控制器该做的事。
  **多选**：`ListView` 里 `selectedRows` + `lastClickedRow`，Ctrl 点切换、Shift 点范围、普通点单选（列表页还会顺带播放）。模型重建（`onModelReset`/`onCurrentChanged`）时清空选区——行号含义变了，留着会作用到错的行。右键菜单用 uid 而不是行号寻址目标列表：菜单比一次 reload 活得久，重命名或删除列表后行号会指错。

- [x] **T-B24 设备变更用系统广播监听，不用心跳（2026-11-27）**
  `core/src/backend/miniaudio/ma_output.cpp` 里的 `EndpointWatcher`（`IMMNotificationClient`）：直接向 WASAPI 端点枚举器订阅 `OnDefaultDeviceChanged` / `OnDeviceStateChanged` / `OnDeviceRemoved`。Core 层新增 `AudioOutput::can_detect_device_changes()` 与 `Player::can_detect_device_changes()`，`Player::Impl::handle_device_change()` 在 `poll()` 最前面检查标志并重建流（`close()` → `open(path)` → `seek(position)` → `set_volume()` → `start()`）。
  **为什么必须自己监听**：miniaudio 的 `ma_device_stop__wasapi_nolock()` 结尾直接 `return MA_SUCCESS`，**不调 `ma_device__on_notification_stopped()`**；`ma_device_reroute__wasapi()` 在重路由失败时只打一行日志 `[WASAPI] Reinitializing device after route change failed.`，**不发 `rerouted` 通知**。所以"拔耳机"这条路对上层完全静默，只靠回调永远发现不了。
  **为什么不用心跳**（第一版实现，已删除）：心跳只能发现"帧数不动"，发现不了"设备换了但流还活着"——实测报告的症状正是后者：「我拔掉耳机后重新插入耳机，系统已经自动默认输出到耳机了，但软件仍然在用扬声器出声」。而且心跳有误报风险：调用方 1 ms 轮询时会在两个 10 ms 设备周期之间攒够"无进展"次数，把好设备拆掉（当时靠改成墙钟阈值才压住，但那只是在补心跳自身的洞）。
  **只监听 `eRender` + `eConsole`**：`eConsole` 不是猜的——miniaudio 打开流时 role 恒为 `ma_eConsole`（`miniaudio.h:23077`）。并且所有事件都先与"当前实际绑定的端点 id"比对，插一个 USB 麦克风（采集端点）或加一个第二输出都不会拆掉正常播放的流。
  **回调里只允许置标志**：它跑在 COM 工作线程上，miniaudio 的契约禁止在通知回调里 restart/uninit 设备，阻塞该线程还会拖住全系统的设备通知。重建在 `poll()` 里做（控制线程）。
  **未播放时不重建**：暂停状态拔耳机，`handle_device_change()` 直接返回——没东西可救，而且重建会丢掉当前文件与位置。`play()` 失败时另有恢复路径（`DeviceError` / `DeviceDisconnected` / `NotFound` 三个错误码触发）。
  **两处竞态是这一轮真实修掉的**：①`device_changed_` 是 `std::function`，会被 COM 线程、音频线程与 GUI 线程同时读写——`set_device_changed_callback()` 与两处调用点现在都经 `callback_mutex_` 复制后释放锁再调用（不能持锁调用，否则回调重入就死锁）；②`EndpointWatcher::stop()` 里 `UnregisterEndpointNotificationCallback()` 不会等待已在执行的回调，而该回调解引用 `this`，所以加了 `callbacks_in_flight_` 计数并最多等 500 ms（卡死的 COM 线程不能挂住程序退出）。
  **`can_detect_device_changes()` 为什么要暴露**："回调没触发"有两种截然不同的原因——什么都没发生，或这个后端根本没在监听。Null 后端恒为 `false`，Android 将来接 `AudioDeviceCallback` 后才为 `true`，此时唯一发现手段就是失败的 `start()`。
  新增测试 `core/tests/output_test.cpp` 的 `test_device_change_wiring()`：Null 后端不得谎称能检测；真设备上装回调后静置 300 ms 必须**零次**触发（误报会导致每首歌都重建设备）；清空回调必须安全。
  新增探针实测：`can_detect_device_changes (fresh output): 1` / `(after open): 1` / `recoveries: 0`，端点列表为「扬声器」「耳机」，默认是耳机。
  **仍未验证的部分**：物理拔插耳机需要真机操作，我做不了；通过 `IPolicyConfig::SetDefaultEndpoint` 模拟切换的探针在 COM 调用内部崩溃（手写 vtable 槽位与当前 Windows 版本不符），已放弃该路径——它是系统级副作用，本来也不该由测试去改用户的默认设备。

- [x] **T-B25 播放队列持久化 + 侧栏队列页 + 下一首播放（2026-11-27）**
  `core/include/mp3/play_queue_store.h` + `core/src/play_queue_store.cpp`（`PlayQueueStore`）+ `core/tests/play_queue_store_test.cpp`（5 组 47 项断言）、`apps/windows/queue_model.h/.cpp`、`apps/windows/qml/QueuePanel.qml`。队列存进**同一个 `playlists.db`**：一个库要开、要备份，多一个库文件只会多一处会丢的东西。
  **表结构比 [DATA_MODEL.md](DATA_MODEL.md) §2.9 多一列 `uid`**：数据模型假设原地插改、rowid 就够；这里每次保存是整体重写，rowid 不稳定，侧表无从 join，`uid` 才是跨重写稳定的身份。文件路径与显示缓存（title/artist/duration_ms）放设备私有侧表 `play_queue_sources`，`play_queue.track_id` 保留但恒 NULL，v0.3 接曲库时再填。
  **保存是单事务整体重写，不做增量 insert/move/墓碑**：增量是给同步合并用的，队列不同步、没有合并；几千行整体重写约 1 ms，换来的是不必记 revision 与墓碑。当前曲按 **uid** 存而不是索引——索引在队列被编辑过之后就没有意义了。
  **加载时不校验文件是否存在**：一堆已经搬走的文件必须仍能加载，用户要看到自己排过什么。缺失是界面问题（`QueueListModel` 重建时 stat 一次，变灰 + 副行「文件不存在」），不是丢队列的理由。恢复时也**不自动开始播放**——开机就出声不是好意。
  **"add to queue" 与 "play next" 是两个不同的调用**（`PlayQueue::append()` 与 `insert_after_current()`），前者追加到末尾、后者插在当前曲紧后面。`play_next` 条目在播它期间仍在队列里，离开时才 erase；`previous()` 不消耗它（用户覆盖了前进方向，被跳过的条目不算用掉）。
  **界面只给 `play_next` 上色**（标题用强调色），其余三种不上色——四种都上色要用户记四套规则，日常看不出区别。数据层仍记四种（`origin_name()` / `parse_origin()` 的四个字符串被测试钉住拼写）。
  **三个真缺陷是这一轮修掉的**：①重启后队列有内容但中间写着「尚未打开文件」——`loadQueueFromStore()` 只恢复了队列没恢复标签，补 `loadMetadata()`；②重启后封面是空方块——构造函数里队列恢复跑在 `setCoverProvider()` **之前**，新增 `metadata_path_` 让 provider 晚到时重读；③空队列时提示文案被 `ListView` 挤到面板底部，`ListView` 加 `visible: queueSize > 0`、提示 `Layout.fillHeight` + 双居中。
  **时长不能靠 `has_tags()` 做门**：`make_queue_entry()` 原来写成 `read_metadata(...).ok() && meta.has_tags()` 才取 `duration_ms`，于是裸 WAV 在队列里没有时间。音频属性来自容器头，与有没有标签无关，改成只判断 `.ok()` 与该字段是否大于 0。
  **数据库目录可写性不能用 `QDir::mkpath()` 判断**：它对「已经存在但不可写」的目录仍返回成功，而 SQLite 要在库旁边建 `-wal`/`-shm`。`apps/windows/app_storage.cpp` 的 `directory_is_writable()` 改成真建一个临时文件再删；失败回落到 `applicationDirPath()/data/`。
  实测：`.probe/pq/build/pq_probe.exe` 21 项断言全过（含一次性条目消耗时机、跨重启按 uid 恢复、缺失条目仍加载但不播、时长被缓存）；`ctest` 从 8 套变 9 套（新增 `core.queue_store`）。

- [x] **T-B26 字体引擎改用 FreeType，压掉缺字形时的字体库扫描（2026-11-28）**
  Qt 的 Windows 平台插件默认用 DirectWrite。某个控件要渲染它当前字体没有的字形时，DirectWrite 会让 Qt 扫描并注册整个字体目录。实测一个 `U+266F`（♯）出现在一行列表标题里：私有工作集 **+18 MB**、句柄 **+400**、多注册 **217 个字体族**（Adobe Devanagari、Bahnschrift 全家、Calibri、Consolas、雅黑各字重……）。与行数无关：1 行和 1000 行代价相同。
  触发码位已逐个隔离测过：`♯ U+266F`、`∀ U+2200`、罗马数字 `Ⅰ/Ⅱ/Ⅲ U+2160-2162`、emoji 触发；`☆ U+2606`、`△ U+25B3`、`π U+03C0`、`é U+00E9` 不触发。
  改为 FreeType 后该开销消失，且对照截图（🎵 ♯ ∀ Ⅱ Ⅲ △ ☆ π é 与中文）无可辨差异。实测 1000 行真实标题 68.7 → 48.0 MB、5000 行 69.2 → 52.0 MB、20000 行 80.1 → 63.7 MB。
  落地在 `apps/windows/main.cpp` 的 `configure_font_engine()`，在 `QGuiApplication` 构造**之前**调 `qputenv("QT_QPA_PLATFORM", "windows:fontengine=freetype")`——平台插件只读一次，晚设无效。
  **留了切回 DirectWrite 的口子**，因为这是替换 Qt 的一个后端。优先级从高到低：环境变量 `MP3_FONT_ENGINE=freetype|directwrite`（诊断与测试用）→ 已显式指定平台或引擎的 `QT_QPA_PLATFORM`（offscreen 测试、将来非 Windows 端口）→ 设置键 `ui/font_engine`（默认 `freetype`）→ 内置默认 `freetype`。
  试过但更差的方案（都已回滚）：只给某一个 `Label` 指定 `font.family`（其他控件仍触发扫描）；全局 `QGuiApplication::setFont()` + `setFamilies()`（Material 主题各控件自己设 `font`，覆盖不到，实测反而从 62.9 涨到 66.9 MB）；改用 `Noto Sans SC`（有效，但不是所有 Windows 都装了）。
  实测开关有效：设置键设成 `directwrite` 后 1000 行标题回到 72.8 MB / 1757 句柄，删掉键回到 55.4 MB / 1333 句柄。
  布局回归：1240/1530/1810/2000 四个宽度逐个截图核对，最小窗口 620×420 逻辑下标题不再被压成省略号，底栏控件与退让优先级不变。

- [ ] 🧑 **T-B27 设置界面里暴露字体引擎开关**
  T-B26 的开关目前只能通过注册表/配置文件（`ui/font_engine`）或环境变量切换，用户无从下手。等设置界面做出来时加一项：默认 FreeType，可切 DirectWrite，切换后提示"重启生效"（平台插件只在启动时读）。
  文案要说明它是**单个字符就 +18 MB** 的那类问题的逃生口，不要写成"渲染质量选项"——两者在截图上看不出差别，写成质量选项会让人以为有更好的那个。


- [x] 🧑 **T-B28 解码器容错：单个坏帧不应中断整首播放**
  2026-11-28 实测发现：`test_music/Bandari - Snowdreams.flac`（22,742,470 B）解到**最后一个包**（第 3160 包之后那个 33 字节的残包）时报 `Invalid data found when processing input`。此时已经正确解出 **12,940,146 帧 / 293.43 秒**，只差结尾约 0.1 秒。
  对照：`ffmpeg -i <file> -f null -` 对同一文件打 4 行错误（`invalid sync code` / `invalid frame header` / `decode_frame() failed` / `Decoding error: Invalid data found`），但**退出码 0、输出完整的 51,760,584 字节**（12,940,146 帧 × 4 字节）——CLI 把它当警告跳过，我们把它当致命错误。
  **已按方案 A 修复（2026-11-29）**：跳过坏包、**不调 `avcodec_flush_buffers()`**、连续 32 次失败才判错。改在 `core/src/backend/ffmpeg/ffmpeg_decoder.cpp` 的 `decode_some()` 两处错误分支（send 与 receive），新增常量 `kMaxConsecutiveDecodeErrors = 32` 与成员 `consecutive_errors_`（拿到一帧就清零，所以是"连续"而不是"总数"）；`close()` 与 `seek()` 里一并复位。`core/src/player.cpp` 未改动。
  **为什么不用 flush**（原本候选方案 b 的核心动作）：实测同一坏文件「跳过不 flush」vs「跳过并 flush」逐字节比 PCM —— FLAC / ALAC / TTA / WavPack 完全相同，但 **AAC 从错误点起 2048 样本（0.058%）不同，最大差 0.129（约 -18 dBFS）**。AAC 有跨帧重叠相加状态，flush 清掉它，接缝就成了一声可听的咔嗒。ffmpeg CLI 自己也不 flush（`fftools/ffmpeg_dec.c` 解码出错只 `decode_errors++` 然后 `continue`）。另一条佐证：不 flush 的跳过输出与 CLI 逐字节相同（FLAC 51,744,200 B 与 51,760,584 B 两个样本都 `cmp` 无差异）。
  **为什么需要上限**：把 FLAC 每 4 KB 清零 2 KB（半坏）会产生几百次连续失败，没有上限就空转几千次并播出一小段噪音。实测半坏的 22 MB FLAC 在 18 个块后返回 `DecodeError: cannot submit packet: Invalid data found`。
  **实测恢复量**（跳过坏包丢掉多少）：真实 FLAC 尾包坏丢 4096 帧 = 92.9 ms；FLAC 中段坏丢 92.9 ms 且之后与干净解码逐字节相同；ALAC 丢 46.4 ms（接缝跳变 0.0000）；TTA 丢 1045 ms（TTA 一帧约 1 s）；MP3 丢约 522 ms；AAC 丢约 209 ms。改前同批文件全部停在错误点（FLAC 只解 1433/3159 帧、WavPack 224/431、TTA 20/38）。
  **回归测试**：`core/tests/decoder_test.cpp` 新增 `test_damaged_packet_does_not_end_track()`，fixture 以字节数组内嵌在 `core/tests/test_flac.h`（1310 s、100 Hz 单声道 FLAC 剥掉 PADDING 后仅 1758 B，128 帧；100 Hz 是为了让文件小，解码器不关心采样率）。测试把它写到临时文件、在 offset 400 处清零 150 字节，断言读到 `EndOfStream`、恢复的样本数 > 100000（131000 的 76%）且 < 131000（坏帧本身被丢掉而非伪造）。改前该用例会在第 24 帧停住。
  **验证**：真实文件现在解出全部 12,940,146 帧并正常结束（改前报错中断）；干净 FLAC/MP3 无回归；`ctest` 9/9 通过。
  仍未做：`Player` 层没有暴露"跳过了几个包"的计数（用户与测试目前无法感知发生过容错）。

- [x] 🧑 **T-B29 只允许一个实例**
  **问题**：主进程能重复打开多个。两个实例会同时打开同一个 SQLite 文件和同一个 WASAPI 端点，第二个还会以空队列启动——没有一种是有用的状态。
  **做法（2026-11-29，当天按四点意见重写过一版）**：`apps/windows/single_instance.h` / `.cpp`，`mp3::claim_single_instance()` 在 `main()` 第一行、`QGuiApplication` 构造之前调用（第二个进程不必把 Qt 加载起来再退出）。命名互斥量 `Local\MusicPlayer3.SingleInstance`——`Local\` 限定在登录会话内，同机两个用户各有一个实例，这才是"每用户一个播放器"；用 `Global\` 会让第二个用户的启动静默无效。
  **主窗口位置用共享内存传，不靠窗口标题猜**：`Local\MusicPlayer3.MainWindow` 里放 `{ pid, window }`，`window` 是 `std::atomic<std::uint64_t>` 存的 HWND（`static_assert(is_always_lock_free)` 兜住平台）。第一个实例创建映射并发布 pid，窗口建好后调 `register_main_window()` 写入句柄。第二个实例只读这两项就能定位窗口——窗口标题是可翻译、可被用户改的东西，不该当身份用。
  **前台权靠让渡，不靠硬抢**：第二个实例（此时是前台进程）先 `AllowSetForegroundWindow(第一实例 pid)`，再 `SetEvent(Local\MusicPlayer3.Activate)`；第一个实例有一个专用线程等这个事件，收到后 `ShowWindow(SW_RESTORE/SW_SHOW)` + `BringWindowToTop` + `SetForegroundWindow`。这样不依赖 `AttachThreadInput` 那套 hack，也不忽略 `SetForegroundWindow` 的失败——权是该给的时候给的。
  等待方两个细节：`ResetEvent` 放在等窗口**之前**（等待期间来的新请求会重新置位）；窗口还没建好时最多等 100 × 20 ms（2 s），因为 pid 比窗口先发布，刚启动就再点一次是真实会发生的。
  **句柄正常关闭**：静态 `GuardLifetime` 析构里置停止标志、`SetEvent` 唤醒等待线程、`join`、`UnmapViewOfFile`、`CloseHandle` 三个句柄、`ReleaseMutex` + `CloseHandle(mutex)`。原先"故意不关"没有必要——互斥量是内核对象，进程被强杀时内核自动关闭该进程的所有句柄，**不会残留导致重启时收到 `ERROR_ALREADY_EXISTS`**（这一点已实测）。
  创建互斥量本身失败（句柄耗尽、被拒）时**放行**：能启动播放器比拒绝启动有用。
  **验证**（PowerShell + `user32` 探针）：①正常第二启动 → 退出码 0、前台窗口 pid 等于第一实例、标题 `MusicPlayer3`、实例数 1；②第一实例最小化时启动第二实例 → 被恢复（`IsIconic` 从 True 变 False）；③第一实例刚启动 120 ms 就启动第二实例 → 退出码 0、实例数 1、窗口正常出现；④强杀后立刻重启 → 实例数 1，无 `ERROR_ALREADY_EXISTS`；⑤连发两个第二实例 → 退出码 `0,0`、实例数 1；⑥正常关窗后重启 → 正常。
  非 Windows 平台返回 `true`（目前只有 Windows 前端调用；可移植实现留给第一个需要它的前端）。

- [x] **T-B30 Android 交叉编译：音频专用 FFmpeg + core 的可移植性修复**
  **为什么要单独做一次**：Windows 上能编，不代表 core 能过 NDK 的 clang。这一步在写任何 Android UI 之前做，是因为"core 能不能在手机上编出来"是个会推翻架构的问题，发现得越晚越贵。
  **FFmpeg**：与 Windows 用**同一份** `--enable-*` 列表（15 个解复用器、11 类音频解码器、仅 `file` 协议）交叉编译 arm64，产物 **2,012,984 B**（Windows 版 2,067,548 B，差 2.6%，来自编译器而非配置）。脚本 `D:/Existent/DSH_TOOL/build-ffmpeg-android.sh`，源码树独立于 Windows 那份（FFmpeg 的 makefile 把绝对路径烤进生成的 Makefile，两平台不能共用一棵树）。`--target-os=android` 而不是 `linux`（bionic 没有 `pthread_cancel`/System V IPC，configure 为 android 目标专门关掉这些探测）；`-Wl,-z,max-page-size=16384` 是 Android 15 起的 16 KB 页要求，缺了 APK 在那些设备上装不上（`llvm-readelf -l` 实测 LOAD 段对齐 `0x4000`）。**`make install` 在这台机器上会失败**（MSYS sh 处理 `ffbuild/library.mak` 的引号时报 `unexpected EOF while looking for matching '"'`），头文件因此手工装——但不是全拷源码树（那会带进 746 个内部头、11 MB），而是只拷 Windows 版公开头文件集里的同名文件（libavcodec 25 / libavformat 4 / libavutil 103 / libswresample 3，共 1.5 MB）。两端公开 API 相同，这是"同一 major 版本"的直接好处。
  **产物形状**：`third_party/ffmpeg-audio/android-arm64/{include,lib/arm64-v8a}`。`lib/<abi>/` 这一层不能省——AGP 的 `mergeDebugNativeLibs` 按 `jniLibs/<abi>/*.so` 认 ABI，平铺会报 `out extracted from path ...\libavcodec.so is not an ABI`；既然打包要这个形状，链接也直接用，不另存一份。`.gitignore` 原有的 `*.so` 规则会吃掉这四个文件，照 Windows 的 `.dll` 写法补了 `!third_party/ffmpeg-audio/android-arm64/lib/*/*.so`。
  **CMake 的 Android 分支不能用 `find_library`**：NDK toolchain 把 `CMAKE_FIND_ROOT_PATH_MODE_LIBRARY` 设成 `ONLY`，会把**所有**搜索——包括 `PATHS` 显式指定的——重新根到 sysroot 下，仓库里的前缀永远找不到（报 `Could not find MP3_AVFORMAT_LIB using the following names: avformat`）。改为直接 `set(MP3_AVFORMAT_LIB "${MP3_FFMPEG_LIB_DIR}/${ANDROID_ABI}/libavformat.so")` + 逐个 `EXISTS` 检查。
  **pkg-config 在 Android 上必须显式关掉**：交叉编译时机器上的 pkg-config 描述的是**构建机**，它返回 MSYS2 的 include 目录，NDK 的 clang 去解析 MSVC 的 `corecrt.h`，死在 `'__declspec' attributes are not enabled`。`core/CMakeLists.txt` 的 `if(ANDROID)` 分支里直接 `set(PkgConfig_FOUND FALSE)`——Android 的后端只来自 NDK sysroot 或 vendored 源码。
  **顺带修掉的两个 core 可移植性 bug**：①`core/src/fs_util.cpp:85` 的 `std::fseeko` 在 libc++ on Android 上不在 `std` 里（`no member named 'fseeko' in namespace 'std'`），改裸 `fseeko(file, static_cast<off_t>(offset), SEEK_SET)`；②`core/src/library.cpp` 的 `#else // !MP3_HAVE_SQLITE3` 分支缺 `struct LibraryStore::Impl {};`（`unique_ptr` 的析构需要完整类型），只有无 SQLite 的构建才暴露——就是 Android 交叉构建。
  **验证**：`gradle :app:assembleDebug` 通过；APK 里 `lib/arm64-v8a/` 含 `libmp3jni.so`（7,846,960 B）+ 四个 FFmpeg `.so`；`llvm-nm -D` 确认 `libmp3jni.so` 的 NEEDED 里四个 FFmpeg 库齐全、且引用 `avformat_open_input@LIBAVFORMAT_63` / `avcodec_send_packet@LIBAVCODEC_63` / `swr_init@LIBSWRESAMPLE_7` 等真实解码符号；16 个 `Java_com_musicplayer3_audio_NativeBridge_*` 符号齐全。Release 未签名 APK **19,139,082 B（18.3 MiB）**，在 §6 的 20 MB 预算内。桌面侧 13 个测试全绿，`cmake --build build` 无 error/warning——两个平台共用同一份 core 源码这件事得到验证。
- [x] **T-B31 按文件描述符解码：`Decoder::open_fd` 与自定义 `AVIOContext`**
  **为什么**：Android 的 SAF 给的是 `content://` URI，没有文件系统路径。没有 fd 入口，App 只能把每个文件先拷进自己的 `cacheDir` 再按路径打开——选一首 40 MB 的 FLAC 就多占 40 MB，且这份拷贝没有任何人负责清理。`docs/ARCHITECTURE.md` §7 早就写着「`Decoder` 在 Android 上需要通过文件描述符打开，这是它唯一需要平台适配的地方」。
  **接口**：`Decoder` 加 `virtual Status open_fd(int fd, const std::string& display_name)`，**默认实现返回 `NotSupported`**——只能按路径读的后端仍是合法解码器，只是不能服务 SAF。工厂 `create_decoder_fd(fd, display_name, options, status)`；`Player::open_fd(fd, display_name)` 与 `Player::open(path)` 走同一个私有 `open_with_source(path, fd, display_name)`，设备格式协商、解码线程、位置/时长上报完全共用。**解码器取一份 `dup()` 的所有权**，调用方可以在返回后立刻关掉自己那份，两个生命周期不需要协商。`display_name` 只出现在错误消息和 `Player::path()` 里（描述符没有名字，`cannot open ''` 帮不了任何人）。
  **后端**：`avio_alloc_context` 包一个 32 KiB 缓冲 + 读/seek 回调（`read`/`lseek` 的跨平台包装：Windows `_read`/`_lseeki64`，POSIX `read`/`lseek`），`format_->pb = avio; format_->flags |= AVFMT_FLAG_CUSTOM_IO;`，然后 `avformat_open_input(&format_, nullptr, nullptr, nullptr)`。`AVFMT_FLAG_CUSTOM_IO` 下 libavformat 把 `pb` 留给调用方，所以 `release()` 必须自己 `av_freep(&avio_->buffer)` + `avio_context_free`，**并且要在 `avformat_close_input` 之后做**。
  **两个会静默卡死的坑**：①`avio_alloc_context()` **不会**替你设 `seekable`，只给 seek 回调不够，必须显式 `avio_->seekable = AVIO_SEEKABLE_NORMAL`，否则 demuxer 把输入当不可 seek 的管道；②读回调在 EOF **必须返回 `AVERROR_EOF`，不能返回 0**——`avio.h` 原文「For stream protocols, must never return 0 but rather a proper AVERROR code」，`aviobuf.c` 的 `fill_buffer()` 只在 `len == AVERROR_EOF` 或 `len < 0` 时置 `eof_reached`，返回 0 则缓冲区一直空、`eof_reached` 一直假，`avformat_find_stream_info()` 无限重试。实测症状是探测日志停在 `probing stream 0 pp:32` 且 `read got=0` 重复二十多万次。
  **App 侧**：JNI `nativeOpenFd(handle, fd, displayName)`、`NativeBridge.nativeOpenFd`、`NativePlayer.openFd(fd, name)`，`PlaybackViewModel.openUri()` 改为 `contentResolver.openFileDescriptor(uri, "r")` 后 `descriptor.use { player.openFd(it.fd, name) }`，删掉整个 `copyToCache()` 临时脚手架。注意 Kotlin 里 `descriptor == null` 是失败、`openFd` 返回 null 是成功（`""` 在 `NativePlayer` 里被转成 null），两者不能合并成一个 `?:`。
  **验证**：`core/tests/decoder_test.cpp` 新增 `test_open_from_descriptor()`（15 条断言，含「调用方的描述符在解码器关闭后仍可用」与「`AVSEEK_SIZE` 生效所以时长算得出来」）与 `test_descriptor_errors()`；`mp3_decoder_test` 47 条断言 `PASSED (0 failures)`；13 个测试全绿；`gradle :app:assembleDebug` 成功，APK 里 `libmp3jni.so` 8.0 MB，17 个 `Java_com_musicplayer3_audio_NativeBridge_*` 符号含 `nativeOpenFd`。**尚未在真机上验证 SAF 打开与出声。**

- [x] **T-B32 后台播放与 Media3 会话：`PlaybackService` + `CorePlayer`**
  **为什么**：播放器唯一绝不能做的事是「切到后台就停」。原来的播放器住在 `PlaybackViewModel` 里，ViewModel 随界面销毁，所以换 App、熄屏、划掉最近任务都会停——这不是 bug 而是放错了地方。播放器必须活在没有界面的组件里，那就是 `Service`。同时「后台播放」在 Android 上不是一个 feature 而是一组平台契约：前台服务 + 通知 + `MediaSession`，三者缺一个系统就会在熄屏几分钟后杀掉进程。这组契约自己写要几百行 `MediaSessionCompat` 加一堆版本分支，Media3 已经写好了，所以只实现它的 `SimpleBasePlayer` 抽象（一个 `getState()` + 若干 `handle*`），把 play/pause/seek/位置转发给 C++ 引擎（`docs/DEPENDENCIES.md` §3.2 就是为这一刻记的）。
  **分层**：`PlaybackService : MediaSessionService` 拥有 `CorePlayer : SimpleBasePlayer`，`CorePlayer` 拥有 `NativePlayer`；界面不再碰播放器，改为 `PlaybackConnection` 拿 `MediaController` 连服务。**C++ core 无内部锁、单线程**（`docs/ARCHITECTURE.md` §7），这条契约没有变：`NativePlayer` 仍在自己的单线程 executor 上跑，只是这个实例从 ViewModel 挪到了服务里。
  **`getState()` 必须同步且廉价**：它在主线程被调用，而引擎的每个方法都是 `suspend` 且排在那条单线程上，所以 `getState()` 读的是 `CorePlayer` 自己缓存的一份状态，不是去问引擎。位置给的是 **`PositionSupplier` 外推**而不是定值——否则进度条和通知里的时间只会在 `invalidateState()` 时跳，而要 20 Hz 失效就等于 20 Hz 重建通知。外推每 tick 重锚，不会漂远。
  **ticker 不是优化而是引擎要求**：core 只有在被 `poll()` 时才察觉「播放结束」，所以熄屏时也得有人 50 ms 调一次，这正是服务保活的实际内容。换轨判定沿用桌面端规则（`position >= duration - 250 ms` 视为播完），**不能**只看 `is_playing()` 变假——用户暂停和自然结束在这方面长得一样。
  **只声明有 handler 的命令**：`availableCommands` 里多写一个命令，Media3 就会把它派给默认的空实现，界面以为成功而状态不变，这类错误极难查。
  **音量交给系统流**：`handleSetVolume` 不转发给引擎的 `setVolume`，否则手机音量键会动 App 内音量而非媒体音量，熄屏后还失效。
  **一个把功能全废掉的 bug**：`openFileDescriptor(...)?.use { player.openFd(...) } ?: "这个文件打不开"`——`openFd` 成功时返回 null（失败才返回错误字符串），于是每次成功打开都被 `?:` 当成失败，表现是「所有文件都打不开」。`docs/DEPENDENCIES.md` 里已经记过这条区别，但代码里还是合并了。修法是把两层 null 分开：`openFileDescriptor` 的 null 是系统拒绝（真失败），`openFd` 的 null 是成功。
  **验证（真机 vivo V2157A / Android 14）**：选 FLAC 出声；按 HOME 后 `dumpsys media_session` 仍是 `PLAYING` 且 position 继续增长；`dumpsys activity services` 显示 `isForeground=true foregroundId=1001 types=00000002`（`mediaPlayback`），通知存在且 `category=transport`；熄屏 8 秒后 `mWakefulness=Asleep` 而 position 继续增长；`KEYCODE_MEDIA_PAUSE`/`KEYCODE_MEDIA_PLAY` 与通知按钮双向可控；锁屏显示标题与进度；重开 App 从服务恢复状态。附带修 Android 13+ 的 `POST_NOTIFICATIONS` 运行时请求（首次启动即问，拒绝只损失通知栏，服务与锁屏不受影响）。
  **Manifest**：`FOREGROUND_SERVICE` + `FOREGROUND_SERVICE_MEDIA_PLAYBACK` + `POST_NOTIFICATIONS`，`<service android:foregroundServiceType="mediaPlayback">` 带 `androidx.media3.session.MediaSessionService` intent-filter。**当时没有存储权限**（SAF 播放单个文件不需要）——2026-12-04 曲库扫描落地时补了 `READ_MEDIA_AUDIO`（API 33+）/ `READ_EXTERNAL_STORAGE`（`maxSdkVersion="32"`），见 T-B34。

- [x] **T-B33 手机版 UI 骨架：四个入口、迷你播放器、播放页两套布局**
  **为什么**：`AppShell` 之前手机端只有一页「选文件 + 播」。四个入口的容器与信息架构已由 T-H16 ② 定死（库/播放/搜索/设置），这里只是把容器搭出来，让后面三项功能各就各位。
  **四个入口**：`Destination` 枚举 + M3 `NavigationBar`。**只有「播放」是真的**，库/搜索/设置是带说明文字的占位页——曲库扫描是下一个里程碑，四个页面同时做成空壳会看起来像坏了，占位文案必须写清「曲库扫描在下一个里程碑接入」。
  **迷你播放器**：`NavigationBar` 正上方一条，标题 + 时间 + 播放键 + 2 px 进度条，点击进「播放」页。**在「播放」页里不显示**（`destination != Player`），那一页本身就是同信息的大号版本。
  **播放页两套布局**：判据是**纵横比**而非宽度阈值（`maxWidth > maxHeight`）——耗尽的是垂直空间，600 dp 平板竖屏放得下堆叠、480 dp 手机横屏没有那个高度。横屏封面在左、控件在右；竖屏封面在上（`weight(1f)`，排在控件之前，短屏先缩封面而不是把播放键挤出屏幕）。
  **第一版为什么重叠**：按「一堆固定高度 + `weight(1f)` 封面」写，横屏时固定部分加起来超过可用高度，`weight` 只能分配剩余空间、剩余为负时不会救你，于是内容互相压。真机横屏截图确认后重写为 `BoxWithConstraints` 双布局。
  **封面圆角用 `MaterialTheme.shapes.extraLarge`，不用 `Theme.radiusArtwork` 的 18 px**：18 是桌面 96 px 缩略图的测量值，同数字放在 300 dp 正方形上几乎看不出圆角，那是照抄不同尺度的数字而不是保持一致。
  **播完按钮变「重播」**：`isPlaying == false` 同时涵盖暂停与播完，两件事按下去结果不同，所以 `PlaybackUiState` 单列 `ended`（由 `playbackState == STATE_ENDED` 填）。
  **三个传输字形手写**：`material-icons-core` 只有 46 个图标、没有 pause/album/library，`material-icons-extended` 为三个字形多几 MB 不划算（`docs/DEPENDENCIES.md` §2 第 3 问）。
  **验证（真机 vivo V2157A / Android 14）**：竖屏四页切换正常、迷你条在三个非播放页出现且播放页不出现、选文件后迷你条与播放页同步、进度递增；横屏 `user_rotation=1` 封面在左控件在右、无重叠；`dumpsys media_session` 仍 `PLAYING`。
  **仍待做**：库/搜索/设置三项的真实内容；曲库扫描上线后把「选文件」按钮从播放页移进「库」。
- [x] **T-B34 Android 构建前提：APK 体积修复 + vendored SQLite + 时区分支**（2026-12-04 完成）
  **为什么**：曲库要在 Android 上跑，前提是"有地方存"。这一条不含任何曲库功能，只是把三个会挡住它的东西先解决掉。
  **① APK 体积是个配置 bug，不是功能问题。** `build.gradle.kts` 的 `debug {}` 块里写了 `packaging { jniLibs { keepDebugSymbols += "**/*.so" } }`，但那是**全局 packaging 选项**，写在 debug 块里不等于只对 debug 生效——于是 release 也背了 6.64 MB 的 `.debug_*` 段（`libmp3jni.so` 7,846,960 B，strip 后 1,205,936 B）。实测三组对照：原状 release APK **21,047,433 B（已超 20 MB 预算）**、删掉该块后 **14,313,609 B**、恢复原状复核又回到 21,047,433 B。修法是改用 AGP 自己的机制：`ndk { debugSymbolLevel = "FULL" }` 写在 `debug` 与 `release` 两个块里，符号单独产出 `native-debug-symbols.zip`（1,760,276 B，内含 `arm64-v8a/libmp3jni.so.dbg` 6,750,184 B），不进 APK。debug APK 顺带从 31,056,414 B 降到 23,089,294 B。
  **② SQLite 必须 vendor。** NDK 28.2.13676358 的 sysroot 里既没有 `sqlite3.h` 也没有 `libsqlite3`（`find ... -iname "*sqlite*"` 只命中 NDK 自带 python3 的 `Lib/sqlite3` 目录），设备上的 `/system/lib64/libsqlite.so`（1,335,120 B）是**平台私有库**、不在 NDK 稳定 ABI 内，链它等于赌下一次 Android 升级不改符号。vendor 官方 amalgamation 3.54.1 进 `third_party/sqlite/`（`sqlite3.c` 9,582,521 B + `sqlite3.h` 695,729 B），`core/CMakeLists.txt` 里编成独立 target `mp3_sqlite`（独立 target 的理由同 utf8proc：它是 C，而 `mp3_core` 带 `-Wold-style-cast` 等 C++ 专用警告），`MP3_HAVE_VENDORED_SQLITE` 时链进 `mp3_core` 并定义 `MP3_HAVE_SQLITE3=1`。arm64 静态链入后 `.so` 实测 831,008 B，release APK 15,788,169 B。
  **③ 一个不能用的 omit 开关。** 第一版加了 `-DSQLITE_OMIT_VIRTUALTABLE=1`，链接期报一长串 `undefined symbol: sqlite3AlterRenameTable` / `sqlite3VtabArgExtend` / `sqlite3AlterAddConstraint`。根因：`sqlite3.c:15514` 有 `SQLITE_OMIT_VIRTUALTABLE implies SQLITE_OMIT_ALTERTABLE`，砍掉了那些实现，但 amalgamation 里**预生成的 parser 动作表仍无条件调用它们**（`sqlite3.c:185843` 的 `case 292` 周围没有 `#ifndef SQLITE_OMIT_ALTERTABLE` 守卫）。正确 omit 需要重新生成 parser，不值那 70 KB。另外 `SQLITE_OMIT_FTS3/4/5`、`SQLITE_OMIT_RTREE`、`SQLITE_OMIT_JSON` 等一串 `-D` 在 `sqlite3.c` 里 grep 计数全为 0——它们是 opt-in 功能（`SQLITE_ENABLE_*`），默认不编译，写上去是空操作。最终只留 6 个有意义的开关。
  **④ Android 的 libc++ 没有 C++20 时区数据库。** `core/src/play_stats.cpp` 的 `local_day_of()` 用 `current_zone()` 编译失败（`use of undeclared identifier 'current_zone'`）——Android 上 tzdata 在 APEX 里、没有 `/usr/share/zoneinfo`。加 `#if defined(__ANDROID__)` 分支用 bionic 的 `localtime_r`（读设备自身 tzdata，夏令时语义与系统一致）+ Howard Hinnant 的 `days_from_civil()` 把 `struct tm` 转日序数；非 Android 仍走 `current_zone()`。
  **验证**：真机静态探针（NDK clang 静态链 vendored `sqlite3.c` + `kLibrarySchema`）11 项全过——建库、整份 schema、外键级联、`play_history` 部分索引、`v_stats` 视图、`v_stats` 保留 `play_count=0` 的行。**探针本身两个坑**：`sqlite3.c` 必须用 C 编译器（`aarch64-linux-android26-clang`）单独编成 `.o` 再用 clang++ 链，直接把 `.c` 塞给 clang++ 会报 `redefinition of 'sqlite3WhereTrace'`；`/data/local/tmp/probe.db` 在 `run-as` 下不可写，探针必须用相对路径在 `files/` 里跑（这也说明 app 的库要落在 `getFilesDir()`/`getDatabasePath()` 内）。Windows 端 `-- MusicPlayer3: SQLite enabled (3.54.1)` 仍走 pkg-config，13 个测试全绿。
  **体积预算对比**：release 14.3 MB（无 SQLite）→ 15.8 MB（含 SQLite），预算 20 MB 内还剩 4.2 MB。

- [x] **T-B35 Android 曲库扫描：JNI 入口 + 库路径 + 扫描线程**（2026-12-04 完成，🧑 你定的顺序 ④）
  **为什么单独一条**：T-B34 只解决了"有地方存"，扫描本身一行代码都还没写。`core/src/library_scanner.cpp` 在 Android 上原样可用（[ARCHITECTURE.md](ARCHITECTURE.md) §7 的实测结论），所以这一条几乎全是**接线**，不是算法。
  **已经确定的部分**：
  - `apps/android/app/src/main/cpp/jni_bridge.cpp` 现在 17 个导出符号全是 `Java_com_musicplayer3_audio_NativeBridge_native*`，没有任何曲库入口，扫描要新增一组 `nativeLibrary*`。
  - 库文件必须落在 `getDatabasePath()` / `getFilesDir()` 内（T-B34 的探针坑：`/data/local/tmp/*.db` 在 `run-as` 下不可写）。
  - **扫描不能复用 `NativePlayer` 的单线程 executor**——扫描是秒级到分钟级的阻塞操作，排在同一条线程上会把播放卡住，必须单独一条线程。
  - 进度不能直接用 `ScanProgressFn` 回调 Kotlin：它**从调用线程触发**（`core/include/mp3/library_scanner.h` 的注释明说），JNI 回调还要 `AttachCurrentThread`。改成 native 侧存一份 `std::atomic` 快照，Kotlin 每 200 ms 轮询。
  **拍板结论（2026-12-04，用户 m14241 提出方向后讨论定案）**：
  ①**枚举留在 C++，默认路径不走 Kotlin。** 三条理由：`core/src/fs_util.cpp` 的 POSIX 分支就是 `opendir`/`readdir`/`stat`，Android 上原样可用（ARCHITECTURE §7 实测）；三态剪枝（`rules.is_checked(dir) || has_explicit_descendant(dir)`）已经在 `library_scanner_test.cpp` 有断言钉着，搬到 Kotlin 就是两份实现会漂移；**MediaStore 枚举会重演 T-B36 的假阴性**——它只在被广播时更新行，别的程序写进来的文件不在表里 = 静默漏歌。
  但用户提的形状对 SAF 是对的：`ContentResolver.query()` + projection 只能在 Kotlin 做。于是把 `LibraryScanner` 拆成 `enumerate()`（只有枚举，产出 `std::vector<ScannedFile>`）+ `ingest()`（核对 + 登记，吃一份 `ScannedFile` 列表），`scan()` 是两者串联、行为不变。`ScannedFile` 只有 `path`/`folder`/`name`/`size`/`mtime_ms` 五个字段。**这一步已完成**（`core/include/mp3/library_scanner.h`、`core/src/library_scanner.cpp`），`library_scanner_test` 新增 4 组共 21 个断言，全部 13 个测试可执行文件全绿。将来 `scan_method = saf` 就是"Kotlin 打包列表 + 一次 JNI 调用"。
  ②**`folder_path_key()` 已经无条件 ASCII 小写，JNI 入口不需要再转。** `core/src/library_folders.cpp:78`（桩分支在 `:365`）两份实现都没有 `_WIN32`/`__ANDROID__` 条件编译。**而且放在 JNI 层转是错的层次**：`LibraryFolderRules`、`LibraryFolderStore::set_checked`、`LibraryScanner` 都直接调它，JNI 转一次只会让"从 JNI 来的路径"和"扫描出来的路径"走两套规则。`docs/DATA_MODEL.md` 的「Android 大小写敏感」那句已按真机实测改成"两端一致、ASCII 大小写不敏感"，实测表与文件系统边界（NTFS / FUSE emulated / **exFAT/FAT32** 一致，**ext4 默认 / F2FS 默认不一致**）写在 DATA_MODEL §2.8.1.1 与 ARCHITECTURE §7 ④⑤。
  **批量传输的结论**：扫描这条路上每文件零次 JNI 交叉（`nativeLibraryScan()` 进去，整个循环在 native 里跑，进度靠 `std::atomic` 快照给 Kotlin 每 200 ms 读一次），所以 `String[]`/`DirectByteBuffer` 在这里解决的是不存在的问题（1647 条路径约 100 KB）。真正按文件计的成本是 `compute_fingerprint` 3.19 ms/首 + TagLib 读标签 + **每个新文件一个 `BEGIN IMMEDIATE`/`COMMIT`**——可优化项是合并事务，不是合并传输。**批量数组的真正用武之地是给 UI 拉曲目**（`nativeLibraryTracks(h, offset, limit)` 一次一页 200 行），那里用扁平 `String[]` + `LongArray`/`IntArray` 就够，`ByteArray` 打包等实测不够快再上。
  **同时要做的接线**：`READ_MEDIA_AUDIO` 运行时请求接到 `MainActivity.kt`（照 `requestNotifications` 的 `registerForActivityResult` 模式），拒绝时「库」页给可操作提示；`ui/AppShell.kt` 的 `LibraryScreen()` 从 `EmptyDestination` 换成真实曲目列表（复用 `query_tracks`），并把「选文件」按钮从播放页移进来；`CorePlayer.openCurrentItem()` 现在只走 `contentResolver.openFileDescriptor(uri)`，曲库接上后要能打开真实绝对路径（`file://` 分支）；`AndroidManifest.xml` 顶部「Still no storage permission…」那段注释要改写（文件里其实已经声明了 `READ_MEDIA_AUDIO`）。**记录路径必须是 `/storage/emulated/0/...` 形式，不能是 `/sdcard/...`**（`/sdcard` 是符号链接链，而 `normalize_folder_path()` 不解析符号链接，同目录两种写法会产生两个键）。
  **实施结果（2026-12-04 完成）**：
  - `apps/android/app/src/main/cpp/jni_bridge.cpp` 从 392 行增到约 900 行，导出符号 17 → 29。新增 12 个：`nativeLibraryOpen(dbPath)->long`、`nativeLibraryClose`、`nativeLibrarySetFolder`、`nativeLibraryFolders`、`nativeListDirectories`、`nativeLibraryScan`、`nativeLibraryCancelScan`、`nativeLibraryScanProgress`（8 个 long）、`nativeLibraryScanResult`（8 个 long）、`nativeLibraryScanError`、`nativeLibraryTracks(offset,limit)`（stride 16）、`nativeLibraryTrackCount`。内部 `struct LibraryHandle` 持有**三个独立连接**（`LibraryScanner` 扫描线程专用、`LibraryFolderStore`、`LibraryStore`），理由同桌面端：扫描持写锁数秒，浏览不能堵在后面，WAL 让读者并行。目录浏览器自己写 `opendir`/`readdir`/`stat`，**不用** `core/src/fs_util.h`——那是私有头、没有安装规则，跨目录 include 是脆的。
  - 新增 `audio/LibraryRepository.kt`（独立单线程 `mp3-library`，优先级 `NORM_PRIORITY` 低于播放器的 `NORM_PRIORITY+1`：扫描抢 CPU 可以，抢解码器不行；库落 `getDatabasePath("playlists.db")`，`getDatabasePath` 只算路径不建目录所以要自己 `mkdirs()`）、`ui/LibraryViewModel.kt`（200 ms 轮询进度、分页 200 行、触底预取 8 行）、`ui/LibraryScreen.kt`（标题行 + 扫描条 + 曲目列表 + 文件夹对话框 + 目录浏览器 + 溢出菜单）。
  - `MainActivity.kt` 加 `READ_MEDIA_AUDIO` 运行时请求（`SDK_INT >= TIRAMISU` 用 `READ_MEDIA_AUDIO`，否则 `READ_EXTERNAL_STORAGE`）；`CorePlayer.openCurrentItem()` 加 `uri.scheme == "file"` → `player.open(uri.path)` 分支；「选文件」从播放页移进曲库溢出菜单。
  - **实测踩到的两个坑**：①**Android 构建没有 `MP3_HAVE_TAGLIB`**（NDK 下没有 pkg-config，TagLib 不可用），`read_metadata()` 返回 `NotSupported`，而 `LibraryStore::register_file()` 把它当致命错误 → 1647 个文件全部计入 `failed_files`、`new_files` = 0、扫描「成功」但一首没进库。这同时是一处**契约违反**（ARCHITECTURE §6 承诺「元数据为空，仍可播放」）→ 修 `register_file()`：`NotSupported` 降级为空元数据，其余错误照旧返回。②**重扫不会补元数据**：`ingest()` 只在文件 size/mtime 变了才重新 `register_file()`，所以修完后必须先清 `tracks`/`track_files`（保留 `library_folders`）再扫。验证时必须连 `playlists.db-wal` 一起拉（`adb exec-out` 不是 `adb shell`，否则 CRLF 破坏 WAL），否则读到的是空壳。
  - **当时的临时修法是加一个 FFmpeg 元数据后端，2026-12-05 已撤销。** 那版用 `AVFormatContext` 的 `AVDictionary` 读标签（「打开、读字典、关闭」，不解码任何包），`metadata.cpp` 改成 TagLib 优先、FFmpeg 兜底。它读得出来但**写不回去**（T-B07 编辑标签要用），而且两套解析规则一旦分叉，同一首曲子在两端的标题/音轨号会不一样——这种 bug 极难查，因为两端各自都「对」。所以撤掉，改成两端都用 TagLib（见下一条）。
  - **真机验证（vivo V2157A / Android 14）**：扫描 1647 个文件 → 1643 首进库（差 4 是 4 首曲目各有 2 个文件、指纹相同被正确去重合并，`track_files` 仍是 1647 行）。列表按标题拼音序正确渲染，标题/艺术家/专辑/时长全部真实；点行播放正常（迷你条 `0:03 / 3:30`）；`track_ratings` 空、`duration_ms = 0` 的行 0 条。
  - `AndroidManifest.xml` 顶部那段注释经核实**已经不存在**（上一轮 m14351 的 diff 改过），此项作废。
  总览 53/41/29 → 53/41/30（新增 T-B35，共 124 条）。

- [x] **T-B36 Android 增量判据：`stat()`，不是 MediaStore 的 `GENERATION_MODIFIED`**（2026-12-04 定案，🧑 你提的方向）
  你的设想是 `MediaStore.MediaColumns.GENERATION_MODIFIED` 配 `MediaStore.getVersion()`、`DATE_MODIFIED` 作辅助。**实测两条都不成立**，所以没有采用。完整证据表在 [ARCHITECTURE.md](ARCHITECTURE.md) §7，这里记结论和为什么。
  **假阳性**：`generation_modified` 跟踪的是 MediaStore 这一行的更新次数，不是文件内容——**`touch` 只改 mtime、内容一个字节没变，它也 +2**（基线 2795279 → 2795289）。用它判"文件变了"只会白算一次指纹。
  **假阴性（致命）**：直接改写文件内容、不发任何广播，等 14 秒后 `generation_modified` 与 `date_modified` 都不变——MediaStore 不感知外部写入，它只在被广播或自己的 API 写入时才更新行。用它做增量会**静默漏掉所有由其它程序写进来的改动**，那是丢歌，比多算一次哈希严重得多。
  **定案：两端都用 `stat()` 做增量判据**，MediaStore 只用于权限与"哪些目录算音乐"这类枚举辅助，不做变化检测。前提是应用进程内 `opendir` / `readdir` / `stat` 对 `/storage/emulated/0` 确实可用——用应用内 native 探针验过（`u:r:untrusted_app:s0` + `READ_MEDIA_AUDIO`：`files=923 dirs=0 stat_failures=0`，`st_mtime` 与 `date_modified` 逐位一致）。因此 T-C05 的 `(file_size, file_mtime, fp_verified_at)` 判据一个字不用改，`register_file()` 也不需要按 fd 注册的重载。
  总览 53/41/30 → 54/41/30（新增 T-B36，共 125 条）。

- [x] **T-B37 两端统一用 TagLib：Android 源码 vendor + NDK 交叉编译**（2026-12-05 完成，🧑 你拍的方案 1）
  **为什么改**：T-B35 期间为了让 Android 的曲库能读到标签，临时加了一个 FFmpeg 元数据后端（`AVDictionary`）。它读得出来，但**写不回去**（T-B07 编辑标签要用），更要紧的是同一份文件在两端由两套解析规则给出标题/音轨号，一旦分叉，「同一曲库两端排序不同」这种 bug 极难查——两端各自都「对」。你选了「两端都用 TagLib」。
  **接入方式**：TagLib 2.3.2 源码 vendor 进 `third_party/taglib/`（3.4 MB，含它硬依赖的 `3rdparty/utfcpp/` 4.0.6），`core/CMakeLists.txt` 里 `add_subdirectory` 编成静态库。Windows 侧**不动**：仍走 `pkg_check_modules(taglib)` 用 MSYS2 的 2.3.2，`libtag-2.dll` 已在。
  **五个接入细节**：
  1. **`BUILD_TESTING` 必须用 `CACHE ... FORCE` 关掉**：TagLib 顶层 `CMakeLists.txt:8` 有 `include(CTest)`，它会把 `BUILD_TESTING` 重新置 ON，普通 `set()` 会被覆盖。`BUILD_BINDINGS`（C API，没人调）与 `BUILD_EXAMPLES` 一并关。
  2. **`tag` 目标只有 `INSTALL_INTERFACE` 的 include**（`taglib/CMakeLists.txt:537-540`），没有 `BUILD_INTERFACE`；而它的公开头分散在 30 个子目录（`toolkit/`、`mpeg/id3v2/`、`ogg/flac/`…），源码里却按**安装后的平铺形式** `#include <taglib/fileref.h>`。所以在构建树里把 163 个头（160 个 `.h` + `tlist.tcc`/`tmap.tcc` + 生成的 `taglib_config.h`）**平铺复制**到一个目录，只加一条 `-I`。这样 `taglib_metadata.cpp` 的 include 一行都不用改，两端写法一致。
  3. **`taglib_config.h` 由 TagLib 的 configure 步骤生成**到 `<build>/taglib/`，必须在 `add_subdirectory()` **之后**复制，否则文件还不存在。
  4. **`TAGLIB_STATIC` 是 PUBLIC**（`taglib/CMakeLists.txt:556-558`），链接方自动获得，不用自己定义。
  5. **PIC 不需要额外处理**：TagLib 没设 `POSITION_INDEPENDENT_CODE`，但 NDK toolchain 默认给 `ON`，静态库链进 `libmp3jni.so` 无重定位报错（探针实测）。
  **删掉的东西**：`core/src/backend/ffmpeg/ffmpeg_metadata.{h,cpp}`、`core/CMakeLists.txt` 的源文件行、`metadata.cpp` 的 `#elif FFMPEG` 分支与 `metadata_supported()` 里的 `|| FFMPEG`。**保留** `library.cpp` 的 `NotSupported` 降级补丁——它不是 Android 专用补丁，而是 ARCHITECTURE §6「元数据为空，仍可播放」这条契约的正确实现。
  **验证**：Windows `cmake --build build` 全绿、12 个测试全过（`mp3_play_stats_test` 首跑因临时目录残留报 1 failures，连跑三次全过，是既有的夹具清理问题）。Android `gradle :app:assembleDebug` 成功，`libmp3jni.so` 里 `MP3_HAVE_TAGLIB=1`、`_ZN6TagLib*` 符号 2210 个、JNI 符号 29 个；`libtag.a` 34,498,212 B（未 strip）。**代价写明白**：`libmp3jni.so` arm64 从约 20 MB 涨到 37.4 MB（debug，未 strip）；strip 后 4,761,480 B（原约 1.2 MB），release APK **15,788,169 → 17,901,777 B（17.1 MiB）**，仍在 20 MB 预算内。
  总览 58/41/29 → 59/41/28（新增 T-B37，共 129 条）。

---

## C. 曲库

- [ ] 📐 **T-C01 数据模型定案**
  `tracks` / `artists` / `albums` 规范表 + 保留原始标签字符串。`album_artist` 与 `track_artist` 必须分开，否则合辑要么全标 Various Artists、要么碎成 N 张单曲。完整建表语句见 [DATA_MODEL.md](DATA_MODEL.md)。

  **曲库不同步（见 T-E14）。** 所以 `artists` / `albums` / `tracks` / `track_files` 都是本机私有的扫描缓存：没有 `uid`、没有 `updated_at`、没有 `deleted_at`，怎么删怎么重建都不影响对端。跨设备能对齐的只有两个**函数**——`fingerprint`（文件身份）和 `work_key`（统计聚合），两端各算各的，算出来一定一样。

- [ ] 📐 **T-C02 文件夹层级浏览：不建 `folders` 表**
  用 `track_files.folder_path` + `file_name` 两列索引，UI 按路径公共前缀分组。
  **不建表的理由：目录没有身份。** 重命名文件夹是"改名"还是"删除+新建"？没有 `uid` 无法回答；一旦给了 `uid` 就要处理同步和墓碑，成本翻倍。用路径反推，重命名就是路径变了，扫描器自然处理。
  代价：无法显示空文件夹。对音乐播放器没有影响。

- [ ] 📐 **T-C03 一首曲目对应多个文件（`track_files` 表）**
  同一个音频文件可能同时存在于 `D:\音乐\` 和 `D:\下载\`。路径不能放在 `tracks` 上，否则删掉一份歌就没了。
  拆表后：一条曲目 → N 个文件行；删掉一份另外一份照常播。`present` 布尔量标记"上次扫描没见到"，配合 `(size, mtime)` 识别重命名——实测改名后行数仍是 1，不会变成"删一个加一个"。
  **文件丢失不等于用户删除。** 文件丢失是 `tracks.has_local_file = 0`（记录保留，等你插回移动硬盘），用户主动删除是 `DELETE tracks` 行。曲库不同步之后这里反而简单了——不需要墓碑，因为删歌不用传播。混用会导致真实故障：拔掉移动硬盘 → 扫描把全部歌标记删除 → 插回去墓碑挡住恢复。

- [ ] 📐 **T-C04 扫描策略：剥标签取指纹 + 增量扫描**
  指纹从「文件大小 ‖ 前 256KiB ‖ 后 256KiB」改为**先定位音频区间再对区间头尾取哈希**。实测同一首音频在 5 种 ID3 标签组合下指纹完全一致；原先的写法给文件写 217 字节 ID3v2 标签后指纹就变了，同一首歌变成两首。
  **音频区间要按容器解析，不能只剥 ID3**：MP3/APE/WV 剥头尾标签即可；FLAC 要遍历 metadata block 链（`PICTURE` 可以大到几百 KB）；MP4 要遍历顶层 box 取 `mdat` 载荷；OGG 要跳过头部 packet。实测 FLAC 加 650KB 封面后，文件前 256KiB 全是封面数据，按"文件头尾"算出的指纹会跟着封面变。
  其余 17 种扩展名退化为整文件头尾，代价是改标签会改指纹（写进 DEPENDENCIES 的能力边界）。
  代价：文件中间音频数据的改动检测不到（头尾法本来就检测不到），对音乐播放器无影响。
  扫描时机：设置页提供手动扫描按钮，另加「启动时扫描变更」开关（默认开）。不做文件系统监听——Windows 监听 8 万目录会出问题；Android 侧即使不用 SAF（现在确实不用，见 ARCHITECTURE §7），`FileObserver` 在 `/storage/emulated` 上也是 FUSE 层转发的、递归监听要自己铺满整棵树且对"别的进程改写文件"不可靠，收益不如每次启动跑一遍 `stat`（10 万文件 3.0 秒）。
  性能实测：纯 `stat` 枚举 10 万文件 3.0 秒；头尾各 256KB 指纹 0.5 ms/首；全量写库 10 万行 506 ms。**增量必须做到"文件没变就不算指纹"**，否则每次启动要读几十 GB。

- [ ] 📐 **T-C05 扫描增量判断：低精度文件系统用 racy 保护**
  NTFS 的 mtime 粒度实测约 100 ns（设定间隔 10 ns 区分不出、100 ns 能区分）；但 **FAT32 是 2 秒、exFAT 是 10 毫秒**。音乐库放在移动硬盘上时，2 秒内连续改两次会漏检——扫描时记下 mtime=10000，等到 10800 再改，mtime 仍落在 10000 这一格，下次扫描认为"没变"。

  **定案：不探测文件系统类型，一律按最坏的 2 秒。** 每个文件多存一列 `fp_verified_at`：

  ```text
  可疑 ⇔ (已存 mtime + 2000ms > fp_verified_at) 且 (已存 mtime <= 本次扫描时刻)
  fp_verified_at = max(本次扫描开始时刻, 该文件当时的 mtime)
  ```

  第二个条件不能省——**未来 mtime 的文件会让第一个条件恒真**，于是每次扫描都重算，永远停不下来。加上它之后第 1 次算完就稳定。

  实测代价：20000 首真实感曲库误判重算 **0 首**；批量导入 300 首后一小时内多算 300 个，约 **0.15 秒**（0.5ms/首）。而配置里 `library.scan_delay_seconds = 30`（扫描在启动 30 秒后才开始），这点代价基本归零。

  另一个必须打的补丁：**算指纹前后各 `stat` 一次，两次结果不一致就放弃这一轮**，不写库——否则会把"读的过程中被改了一半"的文件指纹当成稳定值存下来。

- [ ] **T-C06 搜索：先用 `LIKE`，别急着上 FTS5**
  原计划 FTS5 + `trigram` 分词器。**我实测后推翻了。** FTS5 的 trigram 按三字符滑窗建索引，**查询串短于 3 字符完全匹配不到**：

  | 查询 | trigram 结果 | LIKE 结果 |
  | --- | --- | --- |
  | `夜`（1 字） | 空 | 命中 |
  | `夜曲`（2 字） | **空** | 命中 |
  | `晴天`（2 字） | **空** | 命中 |
  | `稻香`（2 字） | **空** | 命中 |
  | `七里香`（3 字） | 命中 | 命中 |

  中文歌名两字极多，搜「晴天」返回空白不可接受。而 `LIKE '%…%'` 在 20000 行曲库上全表扫描仅 **1.2 毫秒**（10 万首约 6–10ms）。
  → 改为普通表 + `LIKE` + 150ms 防抖 + 结果上限 200。
  将来若上 FTS5，应用 `unicode61` + 自己实现中文二元组分词，**不用 trigram**。

- [ ] 📐 **T-C07 跨设备曲目身份：`fingerprint`**
  **先定位音频区间，再对区间头尾取** `SHA-256(音频长度 ‖ 前 256KiB ‖ 后 256KiB)`。与路径、修改时间、设备、标签全都无关；40MB 的 FLAC 只读 512KB。
  **四种容器精确解析**（MP3/FLAC/MP4/OGG），其余 17 种扩展名退化为整文件头尾。详见 T-C04。
  **为什么要剥标签：** 实测给文件写 217 字节 ID3v2 标签，头尾哈希立刻变，同一首歌变成两首，播放次数和评分全丢。而改标签、补封面、回写 ReplayGain 每天都在发生。剥标签后同一段音频在 5 种标签组合下指纹完全一致（裸音频 / ID3v2 200B / ID3v2 3000B / +APEv2 / +APEv2+ID3v1）。代价不是零：MP3 是零，FLAC/MP4/OGG 要一次容器头解析（常数级，与文件大小无关）。
  **容器解析的实测依据**：FLAC 加 650KB 封面后 metadata 区 658,701 字节，文件前 256KiB 全是封面；MP4 的封面在 `moov.udta.meta.ilst`，`mdat` 载荷区间两版不变。不解析容器，"改标签不改指纹"这个承诺在 FLAC/MP4 上不成立。
  局限一：同曲不同编码版本（FLAC vs MP3）指纹不同，视为两个文件。**这是有意的**——音质不同确实是不同的东西。
  局限二：文件中间音频数据的改动检测不到。头尾法本来就有这个盲区，对音乐播放器无影响。

  **⚠️ 别用「文件名（不含扩展名）」做标识。** 实测 17 个真实感文件只产生 8 个不同 basename，**5 个冲突**：`01` 被 4 个专辑的第一首共享、`晴天` 被 mp3/flac/Live/伴奏四份共享、`安静` 是周杰伦原版 + 翻唱、`童话` 是光良 + 儿歌、`月光` 是贝多芬 + 古典合集。而且它想救的"换版本"场景只救得了 1/6（`晴天.mp3`→`晴天.flac` 可以，`晴天 (FLAC 无损).flac` / `01. 晴天.flac` / `周杰伦 - 晴天.flac` / `Track01.mp3`→`01 - 晴天.flac` 全不行）。

- [ ] **T-C08 名称归一化与排序**
  匹配键：NFC → 小写 → 去变音符号 → 折空白 → 去开头 `The`。用于判断"是不是同一个人"，**原始标签串必须保留在 `name` 列**，否则用户看到的歌名和你库里的不一样。

  各步边际收益（30 个真实艺术家）：原样 81 个 → 加 NFC+小写+折空白 **49**（单独消灭 32 个重复）→ 再加去变音 46（+3）→ 再删 The **39**（+7）。去变音收益最小但零成本，保留。

  **删除 `sort_name` 列**：纯 ASCII 下它与 `name_norm` 排序结果完全相同；带变音符号时**反而更差**——`sort_name` 保留 `ö`(U+00F6)，SQLite 按码位排到 `z` 之后，`Björk` 掉到 B 区末尾。删掉后英文排序直接 `ORDER BY name_norm`。

  有意不合并的（需要别名表/繁简表，另开设计）：`Simon & Garfunkel` vs `Simon and Garfunkel`、`AC/DC` vs `ACDC`、`简体周杰伦` vs `繁体周傑倫`、`五月天` vs `MAYDAY`。

- [ ] **T-C09 时长存毫秒**
  不存秒。理由：`duration_ms` 是 seek 的乘数，截断到秒会让每次 seek 固定偏最多 1 秒；也是曲库总时长的被加数，1000 首累计偏差约 9 秒。存储成本：SQLite INTEGER 是变长编码，`221400` 占 4 字节 vs `221` 占 3 字节，十万首差 100KB。

- [ ] 📐 **T-C10 统计聚合键：`work_key`**
  `work_key = norm(artist) + "\x1f" + norm(title)`，`norm` 做 NFKC 全角转半角 → `casefold()` → 去空白 → 去标点 `[\s\-_·・.,，。、!！?？'"“”‘’()（）\[\]【】]`。

  它和 `fingerprint` 是**两件事，不能合并**：`fingerprint` 管"这个文件是谁"，`work_key` 管"这段音乐是哪首作品"。换版本（MP3→FLAC）指纹变了、作品键不变，于是曲库里是两条，统计里是一条。

  | 场景 | 合并？ |
  | --- | --- |
  | `晴天/周杰伦` → `晴天/周杰伦 `（尾部空格） | ✅ |
  | 全角括号 → 半角括号 | ✅ |
  | `Qing Tian/Jay Chou` → `qing tian/jay chou` | ✅ |
  | 繁体 `周杰倫` → 简体 `周杰伦` | ❌ 分开 |
  | `晴天` → `晴天 (Live)` | ❌ 分开（有意） |

  **不带专辑。** 带上专辑碰撞能降到 0，但「精选集换成原版专辑」这个最常见的换版本场景会断开——这恰好是它要解决的问题。
  **不剥括号。** 剥了会把 `(Live)`、`(Acoustic)`、`(Remastered 2011)` 一起剥掉。现场版是不同时间地点真实听到的另一段演出，分开更诚实。
  **无标题标签 → 归为「未识别」，`stats_key` 退回 `fingerprint`、`identified = 0`。** 实测硬用文件名兜底：500 个 `01.mp3`/`Track01.mp3` 类命名只产生 80 个键，**平均每键 6.2 个文件被错合并**，所以文件名不能当键。但"这首没名没姓的歌我听了 12 次"是真实发生的，不该蒸发——所以计入总量、不进排行榜（见 T-D11）。
  **碰撞不处理。** 5000 首真实感模型里 4500 个作品键中 4372 个只含 1 首（98.7%），最大的键也只有 3 个文件，都在"爆款歌被多张合辑收录"的合理范围内。

- [ ] 📐 🧑 **T-C11 编辑曲目标签**（🧑 你要求的功能）
  设置里提供入口：读出文件内的标签显示，改完写回文件，然后重新读取该曲目信息。

  **改的是文件，不是数据库。** 库是本机缓存，文件才是真源——写的顺序必须是"写文件 → 更新库"。反过来先改库，下次扫描会被文件覆盖回去，用户看到"改了又变回来"。

  **不需要重算指纹。** 指纹算的是**音频区间**（剥掉标签后），写标签不动音频，指纹值不变。要跟着更新的只是 `tracks.file_size`/`file_mtime` 和 `track_files.fp_size`/`fp_mtime`/`fp_verified_at`——它们是"下次扫描要不要再读盘"的判据，不是指纹本身。实测改完标签连做三次增量扫描：三项都不更新 → 第一次重算、后两次不重算；三项都更新 → 一次都不重算。

  **一次编辑只改一个文件。** 同一首歌可能有多个 `track_files` 行（多份拷贝，见 T-C03），但标签是落实在文件本身上的，所以只改用户点开的那个文件，不替他"顺便全改"。

  **指纹不会因为改标签而变**——这是整个功能的安全基石。实测同一段音频在 6 种标签形态下指纹完全一致：ID3v2 标签体 200 → 3000 → 40000 字节，音频区间从 `0..600000` 挪到 `40010..640010`，指纹始终是 `9b0a4c3745406782`；尾部加 APEv2、再加 ID3v1 也一样。由此推出三件用户能直接感到的好处：

  | 因为指纹不变… | 结果 |
  | --- | --- |
  | 重扫不新建曲目行 | 编辑后不会在列表里多出一条"重复的" |
  | `tracks.id` 不变 | `track_files` / `track_artists` / `playlist_items.track_id` 三处外键全部继续有效 |
  | 内容身份不变 | `track_ratings`（键 `fingerprint`）和 `playlist_items.ref_fingerprint` 全部继续有效 |

  **唯一会变的是 `work_key`**（「艺术家 + 标题」的归一化结果）。改了标题之后，`play_stats` 里挂在旧键上的次数就搜不到了。**这个残留不处理**（不迁移汇总行、不加别名表）：迁移在两端各自执行时容易搬两遍（迁移本身没有幂等键），别名表要为低频操作引入一张永久同步表；而残留是"可见但不误导"的——统计页会显示「晴天 42 次」和「晴天修正版 3 次」两行，而不是错误的合并数字。

  写回的两个约束：写之前重新读一次原文件标签（不能拿库里可能过期的缓存去覆盖）；写失败（只读 / 被占用 / 磁盘满）必须报错并保持原文件不动——宁可不改，也不能写坏文件。

- [ ] **T-C12 中文拼音排序键 `pinyin_key`**
  中文按 `name_norm` 排是**码位序**不是拼音序：实测得到 `五月天 周杰伦 张学友 李荣浩 林俊杰 王菲 薛之谦 邓紫棋 陈奕迅`，用户期望 `陈奕迅 邓紫棋 林俊杰 李荣浩 王菲 五月天 薛之谦 张学友 周杰伦`。

  方案：自带 6763 字拼音表（紧凑 **16 KiB**：2 字节音节编号 + 音节字符串池），扫描时算出 `pinyin_key = "zhou\x00jie\x00lun"`，`ORDER BY pinyin_key` 走覆盖索引 **0.01 ms**（2 万行取前 50）。

  **为什么不注册自定义 collation**：实测同样查询用 `COLLATE PINYIN` 是 **3.61 ms**（临时 B 树全量排序，慢 361 倍）；给 collation 建索引虽能到 0.01 ms，但**该索引在未注册 collation 的连接上查询会直接报错**（备份换设备打开就崩）；且 Windows 用 `CompareStringEx`、Android 用 ICU `Collator`，两端可能排出不同顺序。

  **必须逐字比较，不能整串拼接**：`李荣浩`(`lironghao`) vs `林俊杰`(`linjunjie`) 整串拼接得出 `lin < lir` → 排反了；逐字比较 `li` 是 `lin` 的前缀 → 正确。用 `\x00` 分隔拼接等价于逐字比较。

  **多音字按第一读音固定**（不猜「重庆」/「重复」），超出字典按码位兜底。列现在就在表里（可 NULL），**v0.3 扫描时才填值**。

- [x] 📐 **T-C13 曲库成为唯一的标签来源；加歌入口收敛到曲库**
  现在标签存了两份：`playlist_items.ref_title/ref_artist/ref_album/ref_duration_ms` 一份、`play_queue_sources.title/artist/album/duration_ms` 一份，曲库还没有。同一首歌在两处显示不一致（实测：从队列拷进列表，专辑名丢失——队列当时压根没有 album 字段），改一次标签要改两处。定案改为**只存一份**。

  **规则：**
  1. **唯一的标签来源是 `tracks`。** 播放列表与播放队列都不存标签，只存引用。
  2. **只能从曲库添加到播放列表/播放队列。** 添加时在目标条目里登记"这条的标签取自曲库的哪一项"，即写 `track_id`。
  3. **播放列表 → 播放列表用复制，不用引用。** 被引用的列表若没有同步到本机，引用就是悬空的；复制产生新 `uid`、新 `order_key`、同一个 `track_id`。
  4. **播放队列 ↔ 播放列表互拷，走同一条路**：先按 `track_id` 回曲库取到曲目，再按规则 3 复制。
  5. **登记找不到就失败，不猜。** 目标条目在曲库里的那条没了、或同步到 B 设备而 B 设备没有对应登记，拷贝必须失败并提示「曲库无相应条目！」——半途显示成空行比报错更难查。
  6. **显示规则**：本机 `track_id` 有效时一律读 `tracks`；`track_id` 为空或指向已删除的行时，才退回 `ref_*` 兜底显示（见规则 8）。
  7. **指纹是跨设备重新登记的手段。** B 设备收到条目后按 `ref_fingerprint` 查自己的曲库，命中就拿到 B 本地的 `track_id`，标签自然来自 B 的曲库。**指纹算法属于 v0.3 扫描器，现在 `ref_fingerprint` 全是 NULL，所以这条路要等指纹落地才能跑通。**
  8. **`ref_*` 不是缓存，是同步兜底。** 它只在"本机没有这条曲目"时被读——例如 Windows 上 300 首的列表同步到只有 250 首文件的 Android，剩下 50 条靠它显示歌名而不是空白。曲库不同步（T-E14），所以这部分不能删。
  9. **命令行添加歌曲的功能一并删除。** 现在 `mp3_windows_app.exe <文件>` 会打开并播放该文件，是"音频只从侧栏进来"这条规则的唯一例外；入口收敛到曲库之后这个例外没有存在理由。删除与本节同批做（原先记在「未定」）。

  **建表按 [DATA_MODEL.md](DATA_MODEL.md) §2.2–2.5 建全**（`artists` + `albums` + `tracks` + `track_files`），不建临时简化版。理由：`tracks` 的 `album_id`/`primary_artist_id` 是外键，先用纯文本列再拆表等于 schema 改两次、迁移两遍。`artists.pinyin_key` / `albums.pinyin_key` 可留 NULL 等扫描器填；`tracks.fingerprint` 不能留 NULL（`NOT NULL UNIQUE`），建行时必须算出来。

  **登记动作（`register_file`）**：按绝对路径查 `track_files`，命中就直接返回 `track_id` 且**不读标签、不碰文件**；没命中则走扫描器同一条单文件入库流程（算指纹、`INSERT tracks`、按需建 `artists`/`albums`、`INSERT track_files`、算 `work_key`/`title_norm`），**共用一份代码**。不能"只读标签就插行"——指纹只能由音频算出。只在"加入播放队列/播放列表"时发生，不是任何文件进入应用都登记——入口收敛之后，能进来的文件必然来自曲库，正常情况下永远走命中分支。

  **现有数据迁移：不做**（你的决定）。库里已有的旧条目没有 `track_id`，不写迁移方案；届时它们按规则 6 退回 `ref_*` 显示，能看不能拷。

  **队列侧表要缩**：`play_queue_sources` 的 `title` / `artist` / `album` / `duration_ms` 四列删除，只留 `path`。注意 `play_queue_sources` 是 v0.2 建的，已有数据的库需要迁移（`CREATE TABLE IF NOT EXISTS` 不会删列，得走建新表 + 搬数据 + 改名）。

  **涉及面**：`core` 新增 `LibraryStore`（`register_file` / 按 `track_id` 批量取标签 / 按指纹查）、`playlist.cpp` 改读取与 `add_items`、`play_queue_store.cpp` 改结构、`queue_model.cpp` 改数据来源、`player_controller.cpp` 与 `playlist_controller.cpp` 改登记与拷贝、`main.cpp` 删命令行入口。QML 不用动。

  **落地情况（2026-11-29，本轮做曲库核心 + 单文件登记 + 连接列表/队列；目录扫描器下一轮）：**
  - 新增 `core/include/mp3/library.h` + `core/src/library.cpp`（`LibraryStore`）：建 `artists` / `albums` / `tracks` / `track_files` / `track_artists` / `tracks_search` 六张表；`register_file()` 两步（命中 `track_files.file_path` 直接返回、不读盘；否则算指纹 → `read_metadata` → 按需建 artists/albums → INSERT tracks + `track_artists` + `tracks_search` → INSERT/UPDATE `track_files`），整段在 `BEGIN IMMEDIATE` 内。`file_mtime` 用毫秒（racy 保护要拿它和 `fp_verified_at` 比 2000 ms 窗口）。
  - schema 抽到 `core/src/library_schema.h`（`detail::kLibrarySchema`）：三个 store 共用一个库文件，列表条目要 JOIN `tracks`、队列外键要引用 `tracks`，所以谁先打开都跑这段 SQL，没有打开顺序依赖。
  - `playlist_items.track_id` 加 `REFERENCES tracks(id) ON DELETE SET NULL`；`list_items()` 改 `LEFT JOIN tracks/artists/albums` 读标签，**`COALESCE(t.title, i.ref_title, '')`**：本机曲库没有这首时退回 `ref_*` 显示，LEFT 而非 INNER 保证条目不消失。`add_item` 无路径直接失败；`add_items` 先做廉价过滤（`no_path`/`duplicate`）再逐个登记，登记失败计入 `AddItemsResult::unregistered` 并跳过（一个坏文件不毁整批）。
  - **登记必须在调用方 `BEGIN IMMEDIATE` 之前**：`LibraryStore` 是同一库文件的第二个连接，在事务里登记会阻塞在自己的锁上直到 busy timeout。
  - `play_queue.track_id` 改为**可空** `REFERENCES tracks(id) ON DELETE SET NULL`（与列表一致；早期写的 `NOT NULL` + `CASCADE` 会让"文件被移走的旧条目"从队列里消失）；`play_queue_sources` 只留 `(entry_uid, path)`，旧库走 `migrate()`（`PRAGMA foreign_keys` 不能在事务内改，所以绕在事务外：关外键 → 建新表搬数据 → DROP + RENAME → 提交 → 恢复外键）。`load()` 读到 `track_id` 为空的条目时调 `register_file()` 重新登记并写回；`PlayQueueStore::describe()` 供调用方建条目用（标签只从曲库来）。
  - `player_controller.cpp` 的 `make_queue_entry()` 不再 `read_metadata`，改调 `queue_store_.describe()`；store 没开时降级为无标签条目。`queue_model.cpp` 的 `missing` 改为 `track_id == 0` 或 `!exists(path)`。
  - `playlist_controller.cpp` 的 `addQueueRows()` 只传路径，不再复制队列里的标签；跳过原因加「曲库无相应条目 %1 条」。
  - `apps/windows/main.cpp` 删掉命令行打开文件的整段解析与 `openInitialFile()`（规则 9）。
  - 测试：新增 `core/tests/library_test.cpp`（9 组）与 `core/tests/text_test.cpp`；`playlist_test.cpp` / `play_queue_store_test.cpp` 改为用真实 WAV fixture（曲库要读文件才能登记）。`ctest` **11/11 通过**。
  - 未做：目录扫描器（T-C14）、`pinyin_key` 填充（T-C12）、`ref_fingerprint` 填充（依赖扫描器）、界面（本轮明确不写 UI）。

- [x] **T-C14 目录扫描器：文件夹树 → 曲库**（2026-11-29 完成）
  用户在「音乐文件夹」里添加目录、在树上勾选要扫的部分，点扫描后从勾选的目录递归枚举。`(size, mtime)` 判增量、racy 保护、重命名识别、后台补标签。算法见 §2.8.2 与 T-C03/T-C04/T-C05。

  **文件夹树（§2.8.1.1）**
  1. **数据**：新表 `library_folders(path PRIMARY KEY, checked, added_at)`，**只存显式设置过的节点**。生效状态按最长前缀匹配算：从目录自身向上找第一个有行的祖先，`checked = 1` 就扫、`0` 就跳过、都没有就不扫。
  2. **勾选一个节点时清空它子树内的显式设置**，再写入该节点本身。这样"勾选父节点 → 更深层全部跟着勾选"在数据上字面成立。
  3. **父取消 + 子勾选 = 只扫那个子目录**（用户定案：允许子节点覆盖父节点）。
  4. **半选框**：节点生效状态是勾选但子树里有显式取消（或反之）→ 半选。两端都有现成三态组件：Qt `CheckBox { tristate: true }`（已实测，配合 `TreeView` + `TreeViewDelegate` 正常渲染三种状态）、Compose `TriStateCheckbox`。
  5. **树节点不入库**：展开时现读磁盘子目录（**包括隐藏目录**，用户定案），只列目录不列文件；磁盘新增子目录不需要任何同步动作。
  6. **路径归一化两端完全相同**：`normalize_folder_path()` 统一分隔符 `/`、折叠重复分隔符、去尾部分隔符（`/` 根与 `D:` 除外）并**保留原始大小写**；比较用 `folder_path_key()` = 归一化后**把所有 ASCII 字母转小写**。两份实现（SQLite 分支 `core/src/library_folders.cpp:78` 与桩分支 `:365`）都没有平台条件编译。
     **（2026-12-04 修正并真机核实）** 原先写的「Android 比的是解码后的 SAF document id」错了两处：一是曲库扫描根本不用 SAF（应用进程 `READ_MEDIA_AUDIO` 下直接 `opendir`/`stat` 真实路径，证据见 ARCHITECTURE §7）；二是「Android 大小写敏感」也是错的——`/storage/emulated` 是 `/dev/fuse`，实测 `stat` 对 `/sdcard/CaseProbe`、`/sdcard/caseprobe`、`/sdcard/CASEPROBE` 返回**同一个 inode**，`mkdir` 仅大小写不同的兄弟目录报 `EEXIST`，而 `ProbeÄ`/`probeä` 是**两个目录**（非 ASCII 不折叠）——正好是 `ascii_lower()` 的语义。实测表在 DATA_MODEL §2.8.1.1。
     **边界（exFAT/ext4）**：这条规则只对曲库的扫描根成立（Windows 的 NTFS 卷、Android 的 `/storage/emulated/0/...`）。**外置卷由卡自己的文件系统决定**，`folder_path_key()` 不知道也不问：

     | 文件系统 | 折叠？ | 与 `folder_path_key()` 一致？ |
     | --- | --- | --- |
     | NTFS（Windows 系统卷） | 折叠 | ✅ |
     | FUSE emulated（`/storage/emulated`） | 折叠（仅 ASCII） | ✅ |
     | **exFAT / FAT32**（多数 U 盘、大容量 SD 卡） | 折叠（规范如此） | ✅ |
     | **ext4 默认**（无 `casefold`） | **不折叠** | ❌ |
     | ext4 + `casefold` + `chattr +F` | 折叠（仅 ASCII） | ✅ |
     | **F2FS 默认**（多数 Android `/data`） | 默认**不折叠** | ❌ |

     不一致的后果是"两个键并成一个"（不是"一个键裂成两个"）：ext4 卡上的 `Drums` 与 `drums` 两个真目录会撞 `library_folders` 主键，勾一个等于勾两个。这是**故意接受**的近似：修正它要给 `LibraryFolderRules`、`LibraryFolderStore::set_checked`、`LibraryScanner` 三条路径加参数，还要从 `/proc/mounts` 推挂载点与 `casefold` 特性，只为修正一个病态情况；而 `Artist/Album/Track` 这类典型结构几乎不会出现仅大小写不同的兄弟目录，真出现了用户改名即可绕开。完整对照与理由在 DATA_MODEL §2.8.1.1。
     **记录路径必须是 `/storage/emulated/0/...` 形式，不能是 `/sdcard/...`**：`/sdcard` → `/storage/self/primary` → `/storage/emulated/0` 是符号链接链，而 `normalize_folder_path()` **不解析符号链接**，同目录两种写法会得到两个键。
  7. **重复添加合并**：定位到树里已有节点并展开，不改勾选状态。有树之后不存在"两条并列路径互为父子"。
  8. **入口只有手动扫描**（`library.scan_on_start` 默认关）；添加目录后默认勾选。

  **扫描**
  9. **枚举与写库分两步**：先纯 `stat` 走完整个目录树（10 万文件约 3.0 秒），再开一个事务写库。边走边写会让一次 10 万文件的扫描变成 10 万次小事务。
  10. **枚举时遇到 `checked = 0` 的显式取消节点就跳过整棵子树**——这是"排除子目录"唯一的实现点。
  11. **重命名识别必须排在插入之前**：先把所有 `track_files.present` 置 0，再逐文件判断——路径已在库则更新 size/mtime；否则找 `present = 0` 且 `(size, mtime)` 相同的行认作改名；最后才按指纹查/建 `tracks`。顺序错了会撞 `UNIQUE constraint failed: track_files.file_path`。
  12. **增量判据**：`(size, mtime)` 都没变就不算指纹。racy 保护按 T-C05 的两个条件（`mtime + 2000ms > fp_verified_at` **且** `mtime <= 本次扫描时刻`）。算指纹前后各 `stat` 一次，不一致就跳过该文件。
  13. **取消勾选 = 不在场**：枚举不到的文件 `present` 保持 0，`has_local_file` 变 0，界面灰条，`tracks` 行不删。与"文件被移走"同一套处理，不需要额外分支。
  14. **扫描必须可中断**：用户切走或关窗口时不再继续写库，下次接着扫（按 `added_at` 或 `fp_verified_at` 为空的文件继续）。
  15. 扫描完刷新 `tracks.has_local_file`（有 `present = 1` 的文件才是 1）。

  **不做**：文件系统实时监听（Windows 8 万目录会出问题；Android 上 `FileObserver` 在外部存储因 inotify 配额极容易 `ENOSPC` 静默失效，`MediaStore` 的变化通知又依赖媒体扫描器主动更新——实测外部写入内容后 14 秒都不更新）。

  **落地情况（2026-11-29）：**
  - core 新增三个模块。`core/include/mp3/library_folders.h` + `.cpp`：`LibraryFolderRules`（纯内存三态规则，可脱离数据库测试：`is_checked` 按最近显式祖先判定、`state_of` 由子树是否有人不一致算出半选）+ `LibraryFolderStore`（`load` / `set_checked` / `clear`）。`set_checked` 在 `BEGIN IMMEDIATE` 内**先收集再删除**严格后代（游标开着时删行会乱），然后做大小写不敏感的 upsert。`core/include/mp3/settings.h` + `.cpp`：`SettingsStore`，`open()` 时在事务里读或生成 `meta.device_id`（32 位 hex）并写 `schema_version=1`；读缺失行返回默认值而非错误，写走 `INSERT ... ON CONFLICT(key) DO UPDATE` 并带 `updated_at` / `updated_by`。`core/include/mp3/library_scanner.h` + `.cpp`：`LibraryScanner::scan(cancel, progress, result)`。
  - 扫描分四趟：**Pass 0** 读 `library_folders` 建规则，roots 取"没有显式祖先的显式节点"（不是"已勾选节点"——未勾选父目录下的已勾选子目录只能经父目录到达）；**Pass 1** 迭代枚举，`list_directory` 失败只计 `failed_files` 并跳过该目录（权限问题不能当成"文件全没了"去删半个曲库）；**Pass 2** 单个 `BEGIN IMMEDIATE`：`present` 全置 0 → 路径命中则更新 size/mtime → 否则找 `present=0` 且 `(size,mtime)` 相同的行认改名 → 最后才进 `to_register`；**Pass 3** 新开一个 `LibraryStore` 连接逐个 `register_file()`（不能复用扫描器连接：`register_file()` 自带事务，与外层写锁会撞 busy timeout）；**Pass 4** 刷新 `has_local_file`。
  - `fs_util` 加 `list_directory`：Windows `FindFirstFileW`，POSIX `opendir`，隐藏项包含在内；返回值区分"列完了"与"中途出错"，调用方不能把部分结果当完整目录。
  - 进度回调节流：64 次或 100 ms 一次；枚举阶段 `scanPercent` 返回 **-1**（总量未知，界面据此切不确定进度条而不是编一个数）。
  - 测试 `core/tests/library_scanner_test.cpp` 11 组：路径归一化、三态规则、store 持久化与大小写合并、settings 往返与 device_id 稳定、扫描幂等、改名识别、失效标记、跳过未勾选子树（含"未勾选父目录下勾选深层子目录"）、取消后库不变、无文件夹报错、非音频忽略。
  - **两个真实缺陷**：①`is_extension_supported()` 比较的是**扩展名**不是文件名，直接传 `entry.name` 会让扫描器一个文件都找不到（2026-11-30 已被 `is_file_supported(path)` 取代，见 T-B06）；②测试辅助函数用 `std::filesystem::current_path()` 得到反斜杠路径，而库的约定是调用方先 `normalize_folder_path()`。

- [x] **T-C15 音乐文件夹设置页：目录树 + 三态勾选 + 手动扫描**（2026-11-29 完成，随设置页）
  用户定案的交互（Windows 与 Android 同一套）：添加音乐文件夹（可多个）→ 新加的默认勾选 → 在树上勾选/取消 → 点扫描。**本轮不写 UI**，本条只记规格。
  1. **树只列目录不列文件**；展开时现读磁盘子目录，**包括隐藏目录**（用户定案）。不做全盘预扫，展开即枚举。
  2. **三态**：勾选（含子树）/ 半选（子树里有例外）/ 未选。点父节点 → 整棵子树跟着变（数据上表现为清空子树内的显式设置后写入父节点）；点子节点 → 只改它自己，父节点自动变成半选或全选。
  3. **组件**：Windows 用 `TreeView` + `TreeViewDelegate` + `CheckBox { tristate: true }`（已实测可用）；Android 用 `LazyColumn` + 缩进 + `TriStateCheckbox`。**两端都不引入第三方树库**——树的核心只有懒加载与状态传播两件事。
  4. **添加目录**：调系统目录选择器。**Windows 用 Qt `FolderDialog`**（给出的就是真实绝对路径）；**Android 不能用 `ACTION_OPEN_DOCUMENT_TREE`**——SAF 返回的是 `content://` 树 URI，而扫描走的是真实绝对路径（ARCHITECTURE §7），两者对不上；Android 侧改用**应用内的目录浏览器**（从 `/storage/emulated/0` 起逐层 `opendir`，只列目录，勾选后写真实路径），与树本身的懒加载是同一段代码。重复添加时定位到已有节点并展开，不改勾选状态。
  5. **扫描按钮**在页面上，与树同页；扫描中显示进度与「终止」按钮（T-C14 第 14 条）。
  6. 路径归一化按 T-C14 第 6 条（两端同一套：分隔符统一 + ASCII 大小写不敏感；真实绝对路径，不用 SAF document id）。
  7. 页面归属：设置页的「曲库」分项。与 T-B27（设置界面）一起做。

  **落地情况（2026-11-29）：** Windows 端已随设置页做完，见 T-H19。`apps/windows/library_controller.h/.cpp` 提供 `LibraryFolderTreeModel`（懒加载 `QAbstractItemModel`，只列目录、展开时现读磁盘、`CheckStateRole` 显式翻译成 Qt 的三态——`FolderCheckState` 的 partial=2 与 Qt 的 partial=1 数值相反，不能强转）与 `LibraryController`（扫描在 `std::thread` 里跑、进度经 `QMetaObject::invokeMethod` 回主线程、`addFolder`/`removeFolder`/`setFolderChecked`/`startScan`/`cancelScan`/`setScanOnStart`）。Android 端仍待做。

- [x] **T-C16 设置项：清空曲库**
  用户定案：在「设置」增加一个「清空曲库」，小字描述「删除已登记到曲库的所有条目，不删除源文件」。
  1. **删除范围**：`tracks` / `track_files` / `artists` / `albums` / `track_artists` / `tracks_search` 六张表全部行。`ON DELETE CASCADE` 会带走 `track_artists` 与 `tracks_search`；`artists`/`albums` 没有子表引用它们（`tracks` 上是 `SET NULL`），要单独 `DELETE`。
  2. **保留**：`library_folders`（目录与勾选状态）、播放列表与队列（条目的 `track_id` 被 `ON DELETE SET NULL` 置空，退回 `ref_*` 兜底显示，能看不能播）、播放历史与统计（它们是独立表，按 `fingerprint`/`stats_key` 存，不依赖曲库）。
  3. **必须二次确认**，说明「下次扫描会重新登记，指纹要重算」——10 万首约 50 秒。
  4. 清空后 `VACUUM` 一次，把文件缩小（曲库 10 万首的行体积不小）。
  5. 执行完回到设置页，不需要重启。

  **落地情况（2026-11-30）：** Windows 端已完成。`LibraryStore::clear_library(int& removed)` 在 `BEGIN IMMEDIATE` 里依次 `DELETE FROM tracks` / `albums` / `artists`，提交后**事务外**跑 `VACUUM`（VACUUM 不能在事务内；失败不上报——库已经空了，只是文件还胖）。`LibraryController::clearLibrary()` 成功后 `reload()` 并重查曲目表。设置页「清空曲库」行去掉 TODO 标记，按钮走手写遮罩二次确认（正文写明「会删除 N 首、不删源文件、文件夹/播放列表/队列/评分/播放历史都保留、下次扫描会重新登记、十万首约一分钟」）。
  **实测踩到一个真 bug**：`DELETE FROM tracks` 有外键级联，SQLite 需要语句日志，而语句日志默认写到 `%TEMP%`；本机 `%TEMP%` 在沙箱里不可写 → `DELETE FROM albums` 这一步报 `IoError: unable to open database file`，而前面已经删掉 `tracks`，**留下半个空库**。修法是在 `kLibrarySchema` 开头加 `PRAGMA temp_store = MEMORY;`（语句日志进内存，这个规模的库只占几页）。这条对正式安装环境同样有价值：受限用户配置、只读 TEMP、磁盘满都会命中同一个失败。诊断方式：在每条 `exec_sql` 后打 `ok()`/`message()`，立刻定位到是第几条语句失败。

- [x] **T-C17 指纹算法：保留 SHA-256，不换 xxHash / CityHash**（2026-12-04 定案，🧑 你提的问题）
  实测（同一台 arm64 真机、8 MiB 热缓冲、`-O2`）：SHA-256 自写纯标量 **194.7 MB/s**（指纹实际读的 512 KiB 窗口 3.19 ms）、xxHash64 自写 **7875.4 MB/s**（0.09 ms）、CRC32 表法 334.3 MB/s（1.40 ms）。**快了 40 倍，仍然不换**，四条理由按重要性排：
  1. **只在第一次见到文件时算。** 之后靠 T-C05 的 `(size, mtime, fp_verified_at)` 判据，根本不读文件。1647 首全量重算 5.3 秒，一次性成本，不随曲库使用增长。
  2. **它是曲库主键。** 换算法 = 全库指纹作废，`tracks` / `track_ratings` / `play_history` / `play_stats` 全部按指纹关联的行失去锚点，`docs/DATA_MODEL.md` §4 的整套论证也要重写。省 5 秒不值得这个迁移。
  3. **碰撞后果不对称。** 非加密哈希碰一次就把两首不同的歌合并成一条曲目——那是数据损坏，不是显示错误。曲库主键正需要"不需要讨论"的性质。
  4. 自写 SHA-256 只有约 150 行、零依赖（`core/src/sha256.cpp`），所以"加密哈希更重"在这里不成立：不能为它拉 OpenSSL，而 `av_sha_*` 在 avutil 里，为它拖进 25 MB 不值。
  **将来真需要更快**：并行（8 核 × 195 MB/s）或换 CPU 的 `sha2` 指令（ARMv8 有，`/proc/cpuinfo` 实测本机支持），**不换算法**。完整论证与实测表在 [DEPENDENCIES.md](DEPENDENCIES.md) §3.1。
  总览 54/41/30 → 55/41/30（新增 T-C17，共 126 条）。

---

## D. 播放历史与听歌统计

🧑 **你的要求**：记录"你听过最多次的歌"、"你的总听歌时长"这类整合信息。

- [ ] 📐 **T-D01 播放记录参与同步**（🧑 你定的）
  原来是"设备本地、不同步"，改掉了。

- [ ] 📐 **T-D02 计数绝不冗余存在 `tracks` 表里**
  这是最容易犯的错。给 `tracks` 加一列 `play_count`，播一次加一，单机没问题，**一同步就彻底错了**：PC 听 10 次、手机听 5 次，同步按"取最新"合并，结果是 10 或 5，**都不是正确的 15**。

  我写了模拟验证：

  | 方案 | 结果 | 对吗 |
  | --- | --- | --- |
  | 计数器列 + last-write-wins | **5** | ❌ 丢掉另一台的收听 |
  | `play_history` + 聚合 | **15**（两端一致） | ✅ |

  所以 `play_count` 永远是**从播放记录聚合算出来的**。这也是播放记录必须同步的真正原因。

- [ ] 📐 🧑 **T-D03 播放次数阈值设置，默认 50%，判定写入时冻结**（🧑 你的想法①；"只做增量、不随阈值变化"是你后来改的方向）
  设置项：听多长时间（按歌曲百分比）才算听了一次。**默认 50%。**

  **判定在写入记录的那一刻做完，结果存进 `play_history.counted` 列，之后永不重算。**

  ```text
  写入时：counted = (played_ms * 100 >= duration_ms * 当时的阈值) ? 1 : 0
  统计时：count(*) WHERE counted = 1
  ```

  **为什么你否掉"追溯生效"是对的——三条我自己验证出来的理由：**

  1. **重算会让历史数字变来变去。** 用户看到「晴天」听了 42 次，把阈值从 50% 调到 90%，第二天变成 31 次。同一个软件、同一份历史，两次看两个数，这是 bug 的表现而不是功能的表现。
  2. **重算和增量同步天然冲突。** 记录是跨设备合并的。如果每台设备按自己的设置重算，PC 和手机会对同一条记录得出不同的 `counted`——同步时这条到底算不算？没有正确答案。而把决定写进行里，它就是一条**普通数据**，同步规则不需要为它开特例。实测：PC 用 50%、手机用 90%，合并 6 条记录后 PC 数出 3 次，每条带着自己的判定一起过来，再同步一遍数字不变。
  3. **重算需要永远保留全部原始记录。** 不重算就没有这个约束，清理策略可以独立决定（见 T-D05）。

  **代价（写清楚）：** 阈值从 50% 调到 90% 之后，90% 只对**新听**的歌生效。这是有意取舍——统计口径应当稳定，不随设置漂移。

  **设置项描述必须写「更改阈值不会改变以前的计数」**（🧑 你定的）。用户改了阈值发现旧数字没变小，第一反应会是"设置没生效"或"软件坏了"；这一句话提前把预期摆正。

  **但统计页面不加任何解释文字**（🧑 你定的）：统计页是看数字的地方，加脚注会把它变成说明书。想知道的人去设置里看，不想知道的人不该被打断。

  所以 `play_history` 有两列：`counted`（0/1，判定结果）和 `count_threshold`（当时用的阈值，仅供排查"为什么只听了 40% 却算了一次"）。

  **⚠️ 判据仍然是比例，不能是 `end_reason='completed'`。** 一首 4 分钟的歌听到 90% 跳过，`end_reason` 记的是 `'skipped'`，但在 50% 阈值下它**应该**算一次播放。

  **这顺带解决了 T-D05 原来那个直方图的坑：** 因为不再从 `played_ms/duration_ms` 反推判定，清理原始记录时只要把 `counted` 已经算进汇总，就永远不会有"阈值改了但历史失去信息"的问题。需要重新设计的汇总表见 T-D05。

- [ ] 📐 🧑 **T-D04 保留实际播放时长，不只记"是否听完"**（🧑 隐含要求）
  两个数都要能算出来，它们不是一回事：
  - 「播放次数」= `count(*) WHERE counted = 1`（T-D03 写入时已判定）
  - 「总听歌时长」= `sum(played_ms)`，**包括跳过的**

  听 20 秒就切歌，贡献 20 秒给总时长，但不算一次播放。这个区分**必须体现在字段上，事后补不回来**。

- [ ] 📐 🧑 **T-D05 播放历史保留时长，默认永久**（🧑 你的想法③；默认「永久保留」）
  设置项：播放历史保存多久。选项：**永久（默认）** / 5 年 / 2 年 / 1 年。

  **原来这里有个陷阱，已经被 T-D03 的"冻结判定"消掉了。** 之前的方案是清理原始记录后靠"10% 分档直方图"保住阈值可追溯性（11 个计数器，实测 3 年汇总 41,617 个单元格，库从 20.37 MiB 降到 4.70 MiB）。**现在不需要直方图了**——`counted` 在删记录之前就已经算好并写进 `play_stats`（T-D11），清理后统计一条不少。

  实测验证：清理前 `plays=2 / 432 秒`，清理掉 7 条原始记录后 `plays=2 / 432 秒`，完全一致。

  **默认永久保留**的理由：曲库不同步之后，播放历史成了唯一会长大的数据项，但一年也只有 1.12 MiB（gzip）。这个设置是给"我不想留这么多历史"的用户准备的，不是为了省空间。

- [ ] **T-D06 统计口径：不做「只统计本机」开关**
  播放记录参与同步，统计的永远两端合并后的数字。加这个开关会让两台设备显示不同数字，用户会怀疑哪个对。`play_stats` 里本来就有 `device_id`，将来真要加，一个筛选条件就够，不需要现在预留。

- [ ] 📐 🧑 **T-D07 星级评分：独立表 `track_ratings`，同步用新覆盖旧**（🧑 你的想法⑤）
  你说需要评分，所以保留，将来加编辑入口。

  **⚠️ 评分不能挂在 `tracks` 上。** 曲库不同步，两端的 `tracks` 行毫无关系，PC 评 5 星、手机评 3 星永远合并不了。必须单独建表，键是 `fingerprint`（内容算出来的，两端一致）：

  ```sql
  CREATE TABLE track_ratings (
      fingerprint  TEXT NOT NULL UNIQUE,
      rating       INTEGER NOT NULL,      -- 0–5，0 = 未评分
      ...
  );
  ```

  **同步语义：新评分覆盖旧评分**（last-write-wins）。我验证过三种情况都对，包括**清除评分**：

  | 操作 | 结果 |
  | --- | --- |
  | PC 评 3 星（t=200） | 手机同步到 3 星 |
  | 手机改 4 星（t=300） | PC 同步到 4 星 |
  | PC 清除评分（t=400，写 `rating = 0`） | 手机也变成未评分 |

  最后一条是关键：清除评分仍然是一次**带时间戳的写操作**，所以它会正常传播。**不要**实现成"值为空就不参与同步"——那样取消评分永远传不到另一台设备，用户会看到"我明明取消了，手机还是 5 星"。

  **为什么用 0 而不是 `NULL`：** `NULL` 在 `NOT NULL` 下写不进去；改成可空后 `NULL` 和"行不存在"又区分不开——行不存在＝这台设备从没评过，`rating = 0` ＝用户明确取消了，两者必须能分辨。

  **换版本会丢评分。** 评分挂在 `fingerprint` 上，换编码版本就是另一个指纹。这是有意的：`work_key` 适合做听歌次数（版本无关），但评分是"我对这个文件/这个音质的判断"，跨版本继承反而错。

- [ ] 📐 🧑 **T-D08 统计界面与播放历史视图**（🧑 你要求列表 + 日历两种）
  统计页：常听的艺术家/专辑、本周/本月/今年/全部、首次听某首歌的时间、完整听完率。

  **「听的次数最多」做成一项列表**，按次数从高到低排序，**0 次的不参与列表**（`HAVING n > 0`），**未识别文件（`identified = 0`）也不参与**。用户明确删掉了「听的时间最长」这一项，不做。

  总时长、总曲数这两项**包含**未识别文件——它们是真实发生的时间，不是排行榜。

  **播放历史页有两个视图，页面顶部切换：**

  | 视图 | 内容 | 实测耗时 |
  | --- | --- | --- |
  | **列表** | 按 `played_at` 倒序分页，每行显示歌名、艺术家、播放时长、结束方式、来源设备 | 一页 50 条 **0.11 ms** |
  | **日历** | 像日历一样按月铺格子，每格显示当天播放次数（可切换总时长），点某天展开当天记录 | 一个月 **0.55 ms**、一年 **9.4 ms** |

  日历直接查 `play_history` 明细，**不预先分桶存表**：实测按月单独建汇总表（3 年 41456 行）多占 1544 KiB（gzip 441 KiB），而且只有月度粒度，"本周"还得回明细查。

  时间维度能看多远取决于**历史保留策略**：设成 1 年就只看得到一年内，设成永久就都能看。这本来就是"我不想留这么久"的含义，不需要降采样表假装还记得。

  **「听的次数最多」排行里的每一项可以手动删除**（🧑 你要求）。删的是"这条汇总别再出现在我的统计里"，要跨设备生效，所以不能物理删行——本机只有自己那行，对端那 42 次下次同步照样推回来，实测删除等于没做。做法是独立的隐藏标记表 `stats_hidden`（键 `stats_key`），读取走视图 `v_stats`：

  **入口是长按 / 右键 + 二次确认**（🧑 你补充）。行上不挂常驻删除按钮：统计页是给人看的，每行一个垃圾桶会变成批量操作台，也容易误触。长按（Android）/ 右键（Windows）弹上下文菜单 →「从统计中移除」→ 确认框写明「会把这件作品从所有设备的排行里移除，播放历史不受影响」。必须二次确认，因为这个操作**跨设备生效**，本机点了手机上也消失，误触无法靠撤销挽回。

  ```sql
  CREATE TABLE stats_hidden (
      stats_key    TEXT    PRIMARY KEY,
      hidden_at    INTEGER NOT NULL,   -- 用户点删除的时刻
      restored_at  INTEGER,            -- 之后又重新统计的时刻；NULL = 一直隐藏
      updated_at   INTEGER NOT NULL,
      updated_by   TEXT    NOT NULL
  );
  ```

  两条约束缺一条功能就是坏的：

  1. **`stats_hidden` 必须先于 `play_stats` 合并。** 否则对端那行先到、视图先算了一次，界面会闪一下 50 再跳回 0。合并顺序是协议的一部分。
  2. **必须有 `restored_at` 边界。** 用户删掉 50 次后过两天又听 1 次：只删隐藏行会让旧计数复活成 51，有了边界只算恢复之后的，显示 **1** 次。

  实测四步对账：初始 晴天 50 + 江南 5 = 55 → 删除后只剩江南 5 → 对端行推来仍是 5 → 又听 3 次后 晴天 3 + 江南 5 = 8。清理 `restored_at` 已过的隐藏行与 `updated_at < restored_at` 的旧行是确定性动作，两端各自清理结果一致。

  注意删的是**作品**不是**某一次收听**：同一 `stats_key` 下所有设备的行一起隐藏（用户的意思是"这首歌别再上我的榜"）。要删某一次具体收听，那是播放历史明细页的事，删 `play_history` 里那一行即可，汇总不受影响。

- [ ] **T-D09 性能：先不预计算**
  每天听 3 小时、每首 4 分钟 ≈ 45 条/天，一年 1.6 万条，`GROUP BY` 是毫秒级。**不要过早加物化统计表**——它会引入"缓存和事实不一致"这类最难查的 bug。（`play_stats` 不是物化统计表，它是按设备分行的累加事实，见 T-D11。）

- [ ] 📐 **T-D10 时区：按设备当前本地时区，用 `local_day()` 函数**
  `played_at` 存 UTC 毫秒，查询时才切日/月/年。用户说"本月"想的就是他现在所在地的日历。

  **⚠️ 不能用 `played_at + 固定偏移` 分桶。** 实测（America/New_York）：夏令时切换后偏移从 −5 变 −4，任何写死的常量都会把切换日之后所有凌晨的记录算到前一天——2024-03-11 00:30 与 03-12 00:30 各错位一天。中国没有夏令时，但用户的设备会在别的时区，历史记录也会跟着账号跨时区存在。

  做法：往 SQLite 注册 `local_day(ms)` 标量函数（`deterministic=True`），用系统时区库做真实转换。实测代价：查一个月 **0.55 ms**、一整年 **9.4 ms**、三年全表 4.9 万行 **24 ms**。

- [ ] 📐 **T-D11 听歌汇总表 `play_stats`：主键带 `device_id`**
  **汇总绝不能做成"一首歌一行存总计数 + last-write-wins"。** 实测：PC 听 5 次、手机听 3 次，LWW 覆盖后得到 **3**，正确答案是 8。这和 T-D02 里"计数器列会丢掉另一台的收听"是同一个坑，只不过换了个位置再犯一次。

  正确做法——**主键里带设备 ID，每台设备只写自己那行**：

  ```sql
  CREATE TABLE play_stats (
      stats_key        TEXT    NOT NULL,   -- 已识别 = work_key；未识别 = fingerprint
      identified       INTEGER NOT NULL DEFAULT 1,  -- 0 = 未识别（没标题标签）
      device_id        TEXT    NOT NULL,
      play_count       INTEGER NOT NULL,
      total_played_ms  INTEGER NOT NULL,
      ...
      PRIMARY KEY (stats_key, device_id)
  );
  ```

  这样两台设备**永远不会写到同一行**，同步就是"把对端的行搬过来"，**根本不需要冲突处理**。统计页读的时候 `SUM(play_count)` 就是 8 次。这是本项目里唯一一张不需要合并规则的表。

  附带好处：写入时就累加，所以删掉播放历史明细后汇总不缩水（实测清掉 7 条明细，汇总仍是 10 次 / 2200 秒）。

  **未识别文件的处理（`identified = 0`）：** `stats_key` 退回用曲目 `fingerprint`，**计入总时长和总曲数、不进「听的次数最多」排行榜**。理由：一首没名没姓的歌被听了 12 次是真实发生的时间，不该蒸发；但榜单上出现 `01`、`Track 01` 三次毫无意义。

  **不在标签补上之后回溯合并**，否则就破坏了全项目的「写入时冻结」规则（和 T-D03 的 `counted` 同一条）。补标签后新产生的收听进正常作品键，旧的留在未识别类——数字不倒退、不莫名跳变。

---

## E. 同步与备份

- [ ] 📐 **T-E01 同步字段**
  `updated_at` / `updated_by` / `deleted_at`。`updated_by` 是时钟打平时的确定性裁决者，避免"每次同步结果都不一样"。
  **没有 `revision`。** 早期设计里有它（"单行被修改的次数，供冲突检测"），但合并全程只用 `(updated_at, updated_by)` 的 last-write-wins，它从未参与任何决策；留着就得每次写都 +1，否则这一列在说谎。已从 7 张表全部删掉。
  **`deleted_at` 只有 `playlists` / `playlist_items` / `settings` 三张表有**：播放历史与星级评分都不做跨设备删除（见 DATA_MODEL §2.10、§2.14），删除是本机物理删除，不需要传播。

- [ ] 📐 **T-E02 同步单位是实体，不是行**
  参与同步的实体（播放列表、**列表条目**、播放记录、星级评分、听歌汇总）逐条合并。曲库不同步（T-E14），所以 `tracks`/`albums`/`artists`/`track_artists` 不在这个讨论范围内。

  **`playlist_items` 原本按"随列表整体替换"设计，已改成逐条同步。** 整体替换做不到两件事：按条目删除无法传播（会复活）、用户无法只拒绝同步进来的某一首歌。代价是多一列 `uid` 和一个墓碑字段。

  **排序键必须用稀疏 `order_key`（间隔 1024），不能用连续 `position`。** 实测在 300 首的列表中间插入一首：连续 `position` 要改动 **298 行**，稀疏 `order_key` 只改 **1 行**。逐条同步下这就是"拖一次歌上传 298 条变更"和"上传 1 条变更"的差别。间隔耗尽时本地重排（500 条 0.45 ms），**重排不得更新 `updated_at`**。

- [ ] 📐 **T-E03 墓碑 `deleted_at`**
  不加则删除永远无法传播：你在 PC 删了列表，同步时手机判定"我这有、你那没有 = 我更新"，推回 PC，**删除被撤销**。

  **需要墓碑的是 `playlists` / `playlist_items` / `settings` 三张表。** 曲库不同步（T-E14），所以 `tracks` 上没有这一列，用户删歌就是物理删除。播放历史与星级评分也不做跨设备删除（DATA_MODEL §2.10、§2.14）：历史删本机那行、对端不受影响；评分清除写 `rating = 0`。

- [ ] 🧑 **T-E04 导出导入备份**（🧑 你定的方向）
  v0.3。整库快照存成一个文件，导入时整份覆盖。**先做这个是有意的**：它验证同一套表结构，但不需要解决冲突合并。

- [ ] 🧑 **T-E05 增量备份：每项数据带时间戳**（🧑 你的想法②）
  你的方案：播放统计和播放历史保存每项数据的时间戳，恢复时按时间戳做增量。**每张同步表本来就有 `updated_at`，所以表结构不用改。**

  **你问"数据量会不会太大"——我实测了，不会。** 曲库不同步之后这个数字比原先还小（原来估算里那个 748 KiB 的曲库快照已经不存在了）：

  | 场景 | 大小 |
  | --- | --- |
  | 播放列表 + 设置（几百条），gzip | 几十 KiB |
  | + 1 天播放记录（45 条） | 7.0 KiB 原始 / **约 1.8 KiB 压缩后** |
  | 播放历史 1 年（16000 条），gzip | **1.12 MiB** |
  | 播放历史 10 年 | 十 MB 量级 |
  | 每日增量传输 | **不到 2 KiB** |

  **播放历史是唯一会长大的那一项**，稳态每年约 1 MiB（gzip）。日常增量备份一天只有几 KB，**完全可以每天自动跑**。

  有一个可以省但**不建议现在省**的地方：`uid` 用 36 字符文本，换成 16 字节 BLOB 能省一些（占全库 6%）。省得不多、代码要多写编码转换，**先不做**，记在这里备查。

  ⚠️ **增量恢复的隐藏前提：需要传播删除的表必须有墓碑。** 只拉"比我新的行"是看不到删除的——被删的行不会再被推送。所以 `deleted_at` 本身是一个时间戳，删除也是一次带时间戳的更新，这样增量拉取才能看到它。本项目属于这一类的有 `playlists`、`playlist_items`、`settings`。

- [ ] 📐 🧑 **T-E06 播放列表自动合并，不弹三选一**（🧑 你的想法②；三选项方案已被你自己的墓碑想法取代）
  你最初说冲突时给覆盖 / 不覆盖 / 增量融合三个选项。**加了条目墓碑之后，这个方案被推翻了**——合并变成确定性的，不需要用户裁决用哪一份。

  **合并规则（按 `uid`）：**

  ```
  对端有、本机没有  → 插入
  两边都有          → 按 (updated_at, updated_by) 取大的，整行替换
  ```

  就这两条，**`deleted_at` 只是行里的普通一列，不参与特殊判断**。

  ⚠️ **我最初写错过：把墓碑写成"本机有墓碑、对端没有就保留墓碑"是错的。** 实测场景：t=60 PC 删了 `B`，t=70 手机把 `B` 重新加回列表 → 带那条特殊规则合并结果是 `[]`，**B 丢了**，用户明明加回来的歌另一台永远收不到。原因是那条规则没看对端是否**更晚**，把删除实现成了只能删不能恢复的单向棘轮。

  改成纯 LWW 后，墓碑要支撑的五件事全部仍成立（都实测过）：对端删除传到本机 ✅、本机删除传到对端 ✅、对端新增插入 ✅、拒绝的新增不再出现 ✅、重新勾选能传播 ✅；合并**仍顺序无关且幂等**。

  **普适经验：任何"某列非空就永远保留"的规则都是单向棘轮，先问自己"用户要怎么撤销它"。**

  **实测结果与同步顺序无关**（PC `[A,B,C]` / 手机 `[A,C,D]`，手机上有 `B` 的墓碑）：

  | 同步顺序 | PC 结果 | 手机结果 |
  | --- | --- | --- |
  | PC 先拉 | `[A,B,C,D]` | `[A,C,D]` |
  | 手机先拉 | `[A,B,C,D]` | `[A,C,D]` |

  **顺序无关是取消三选一的前提。** 如果结果取决于谁先同步，就必须让用户裁决；既然结果确定，用户只需要在浮窗里事后微调。

  **条目墓碑解决了原来的"融合会复活删掉的歌"。** 实测：PC `[A,B,C]`、手机删了 `B`，同步后双向都是 `[A,C]`。

  **同名不同 uid 不构成冲突。** 两台设备各建一个「我的最爱」，uid 不同 → 合并后是两个同名列表，这就是"各留一份"，改个名即可。不需要"重名检测"逻辑。

  **设置仍然只有覆盖 / 不覆盖两个选项。** 设置的标识是 `key`，不存在两个同名设置，合并没有意义。判据与播放列表相同：`本地.updated_at > 对端.last_sync_at 且 远端.updated_at > 本地.last_sync_at`，只在真冲突时问，只有一边改过就静默取那一边。

- [ ] 📐 🧑 **T-E07 条目墓碑 + 同步结果浮窗**（🧑 你提的，两件事绑在一起）
  **条目加 `deleted_at`**，让"删掉某首歌"能传播到另一端，也让用户能只拒绝某一条。

  **浮窗：只在确实有变化时弹，只列新增的曲目和被移除的曲目**（不列整个列表——300 首全列出来等于没列表）。每项带勾选框：

  | 类别 | 默认 | 取消勾选的含义 |
  | --- | --- | --- |
  | 新增曲目 | ✅ 加入 | 本机不要这首 → **写墓碑** |
  | 被移除曲目 | ✅ 移除 | 本机保留这首 → **清墓碑** |

  **这两个勾选框必须落成带时间戳的写，不能只"这次跳过"。** 实测对比：

  | 实现方式 | 取消勾选新增的 `D` | 下次同步 |
  | --- | --- | --- |
  | 只是不插入 | PC `[A,B,C]` | ❌ `D` 又出现，每次同步都问一遍 |
  | 写一条墓碑 | PC `[A,B,C]` | ✅ 不再出现 |

  对端那条 `D` 还活着，本机没留下任何记录说"我不要它"——所以**取消勾选就等于删除这一条**，必须和正常删除完全一样。

  反向亦然：重新勾选有墓碑的歌**必须清墓碑**，清墓碑也是一次带时间戳的写。实测 PC 重新勾上 `B` → 同步后手机上 `B` 回来并留住。**这跟评分清除是同一条规则：“没有”也必须是一次显式的、带时间戳的写。**

  **不做「这次都这样」，也不做列表级同步开关**（🧑 你定的）：保持逐条勾选 + 写墓碑这一个机制。理由是它已经能一劳永逸——取消勾选一次，那首歌就不再弹；真要彻底分开，用户该做的是把列表拆开，而不是再加一个容易误触、误触后不知道去哪关的开关。

- [ ] 📐 🧑 **T-E08 同步提示分三级：有变化弹浮窗、无变化弹 Toast、失败弹持久横幅**（🧑 你补的"没变化也要有提示"）
  只做浮窗是不够的——**没变化时也得让用户知道同步跑过了**，否则他点了按钮、界面毫无反应，会以为按钮坏了。但不同结果要用不同强度的提示：

  | 结果 | 形式 | 消失方式 | 理由 |
  | --- | --- | --- | --- |
  | 成功·有变化 | 浮窗（T-E07） | 用户手动关 | 需要决策 |
  | 成功·无变化 | Toast「同步完成，无变化」 | 3 秒自动 | 只是确认收到指令 |
  | 失败 | 顶部持久横幅 + 「重试」 | 重试成功或手动关 | 见下 |

  **失败绝不能用 Toast。** Toast 三秒消失；用户正好低头、切窗口、锁屏，回来看到界面一切正常，实际已经失败——**他会以为数据同步了，但它没有**。

  **Toast 只给手动同步用。** 后台自动同步在无变化时**静默**，只更新 `sync_state.last_sync_at`。一天几十条「同步成功」会让用户迅速学会无视所有提示，连真正的失败也一起忽略掉。自动同步有变化时照常弹浮窗。

  **文案用「同步完成，无变化」而不是「播放列表同步成功」**：①同步的不止播放列表，还有设置、评分、播放历史；②光说"成功"用户会去翻找"到底更新了什么"，翻完发现没变化——"无变化"三个字直接回答了这个问题。

  **不做常驻状态条**（🧑 你定的）：同步是辅助功能，不该占据播放界面的显著位置。要查的时候去设置页。

- [ ] 📐 🧑 **T-E09 同步日志：设置页显示上一次同步的分项报告**（🧑 你要的"显示上一次的日志，失败时给出具体失败项目"）
  Toast 和浮窗都会消失，用户需要一个随时能查的地方。**放在设置里的同步页面，不是主页常驻**。

  页面顶部一行摘要，下面可展开分项：

  ```text
  上次同步：2026-11-23 15:42（手动）· 成功

  设置        ✅ 成功     接收 3 项，发送 1 项
  播放列表    ✅ 成功     接收 2 项，发送 4 项
  评分        ✅ 无变化
  播放历史    ✅ 成功     接收 40 项，发送 12 项
  ```

  失败时对应那行变成「❌ 失败 · HTTP 507 Insufficient Storage」，并保留「重试」按钮。

  **为什么必须精确到分类：** "同步失败"这四个字没法排查。是服务器满了（507）、密码错了（401）、还是某类数据格式不对？分类后用户至少知道去改哪件事。

  **数据结构**（`sync_runs` + `sync_run_items` 两表，不参与同步，只存本机）。`category` 存**人能读的分类**而不是表名——用户不关心 `playlists` 和 `playlist_items` 是两张表，只关心"播放列表同步了吗"。已实测：外键 `ON DELETE CASCADE` 生效、按 `id DESC LIMIT 20` 清理后行数稳定、三个 `CHECK` 约束都真实拦住非法值。一次约 5 行明细、不到 300 字节。

- [ ] 📐 🧑 **T-E10 「清除所有播放列表的墓碑」设置 + 二次确认**（🧑 你要的"抛弃前嫌、重头再来"）
  设置项保留，用途是让用户放掉历史删除记录。**但必须有二次确认窗口**，说明后果。

  **它的破坏性是真实的，实测过：**

  ```
  PC 删了 B → 有 B 的墓碑
  PC 点"清除墓碑" → 墓碑行物理删除，本机不再记得 B 被删过
  与手机同步 → 手机说"我有 B" → B 回来了
  ```

  **数据量上这个设置其实没必要。** 一条墓碑约 90 字节：

  | 场景 | 原始 | gzip |
  | --- | --- | --- |
  | 1 个列表 300 首，无删除 | 27 KiB | 2.6 KiB |
  | + 300 条删除（一年） | 52 KiB | 4.0 KiB |
  | + 3000 条删除（重度折腾） | 279 KiB | 18.5 KiB |
  | 10 个列表各 300 首 + 3000 删除 | 523 KiB | 40.7 KiB |

  带 3000 条墓碑时查"活着的条目" **0.057 ms**，无性能影响。所以这个设置的定位应是**心理上的清理**，UI 描述不该暗示"不清会变慢"。

  **安全水位：加，但单设备时不设限。** 有对端设备时只清 `deleted_at < min(所有设备 last_sync_at)` 的墓碑（实测这样清完再同步，被删的 B 不会回来）；没有任何对端设备时直接全清——本来就不存在"对端有 B"的情况，全清是安全的，而且用户点按钮看到"清了 0 条"只会以为功能坏了。二次确认和逻辑正确是两件事，两个都要。

- [ ] 📐 **T-E11 墓碑自动回收**
  `deleted_at` 早于 90 天、且所有已知设备都已同步过该时间点的墓碑，物理删除（`playlists` / `playlist_items` / `settings` 三张表）。不需要用户干预，和 T-E10 的手动按钮是两回事。读 `devices.last_sync_at`。

- [ ] **T-E12 WebDAV 双向同步**
  v0.6。复杂度最高，等两端都稳定后再做。

- [ ] **T-E13 同步冲突的其他已知局限**
  - 靠系统时钟。手机时钟被调快 5 分钟，它在冲突里就永远赢。更严谨的方案是 HLC（混合逻辑时钟），现在不做，但 `updated_at` 单独列出来就是为了将来原地替换。
  - 顺序无关只在合并逻辑正确时成立。实测已验证播放列表的合并与同步顺序无关，但**这个性质要靠测试守住**——一旦有人在合并里加入"本地优先"之类的例外，顺序无关就没了，而故障表现只是"偶尔多一首或少一首"，很难排查。
  - `play_stats` 是唯一的例外：它根本不需要合并规则，因为两台的 `device_id` 不同，永远写不到同一行。

- [ ] 📐 🧑 **T-E14 曲库不同步**（🧑 你的决定："我们不同步曲库信息，只同步设置、听歌汇总、播放列表、播放历史"）
  `artists` / `albums` / `tracks` / `track_files` / `track_artists` 全部退化为**本机私有的扫描缓存**：去掉 `uid`、去掉 `updated_at`/`updated_by`/`revision`/`deleted_at`。用户删歌就是 `DELETE` 行，不需要墓碑。

  **⚠️ 这不是为了省流量，那个理由是错的。** 实测曲库 10000 首全量 JSON 2.36 MiB、gzip 后 **0.79 MiB**；而播放历史一年的量（16000 条）gzip 后是 **1.12 MiB**，比整个曲库还大。真要省流量该省的是播放历史。

  真正的三条理由，都是"同步了反而更糟"：

  1. **文件物理位置无法同步。** PC 的 `D:/Music/x.mp3` 在手机上不存在，同步来的 8000 条记录在手机上全是"有记录、无文件"的灰条，纯噪音。
  2. **两端扫描结果互相覆盖。** 手机扫出 3000 首、PC 扫出 8000 首，合并后手机要显示 5000 首"缺失"，每次同步都要面对这个数字。
  3. **"用户主动删除"的语义崩坏。** PC 删歌同步过去手机也标删除，但手机端本来就没这个文件；反过来手机扫不到某文件，同步到 PC 会让 PC 以为歌丢了。

  **那两端靠什么对齐？靠两个函数，不是靠数据。** `fingerprint`（内容算出的文件身份）和 `work_key`（标签算出的作品身份）都是纯函数，两端各算各的，结果一定一致。所以曲库表怎么删怎么重建都不影响对端——它是缓存，不是真源。

  连带改动：`play_history.track_uid` → `track_fingerprint`（两端 uid 毫无关系）；`rating` 从 `tracks` 挪到独立表 `track_ratings`（T-D07）；`playlist_items.ref_uid` 删掉（跨设备无用），只留 `ref_fingerprint`。

---

## F. 智能播放列表（**实现推后到 v0.5+**）

> **整个 F 区的设计保留，但实现排在最后。** 产品上不追求这个功能，先按"能听 → 好听"走完 v0.1–v0.3。保留设计的两个理由：①表结构已经为它准备好了（`playlists.kind` + `smart_query` 两列），现在删掉将来加回来还要改表；②它是数据模型的测压点——`play_stats` 的跨设备聚合、`track_ratings` 的 JOIN、`work_key` 的统计口径、`is_missing` 的反向映射，全都是因为要让智能列表查得对才被逼着设计对的。

- [ ] 📐 **T-F01 条件存 JSON 语法树，不存 SQL，不发明 DSL**
  三种逻辑节点 `{"all":[…]}` / `{"any":[…]}` / `{"not":{…}}` 可嵌套，叶子是 `{field, op, value}`。

  **不用 SQL 片段**：最坏情况是**你从论坛下载一个别人分享的播放列表，等于在那台机器上执行远程代码**，它能读整个数据库。

  **不发明文本 DSL**（`artist:"周杰伦" AND year:>2000`）：要写词法分析器 + 语法分析器 + 错误提示，而用户实际是从下拉菜单选「艺术家 等于 周杰伦」，**没人手打那行查询**。

- [ ] 📐 **T-F02 白名单编译器**
  安全性来自**编译方式**，不来自输入校验：

  ```
  field → 查白名单，得到固定 SQL 列名    用户字符串不进 SQL
  op    → 查该字段允许的算子表，得到硬编码片段
  value → 永远作为 ? 绑定参数            从不拼接
  ```

  原型验证四种注入全部被挡：

  | 攻击 | 结果 |
  | --- | --- |
  | 值填 `Rock'; DROP TABLE tracks; --` | 安全编译，0 结果，表完好 |
  | 字段名填 `genre; DROP TABLE tracks` | 拒绝：未知字段 |
  | 算子名填 `is; DROP TABLE tracks` | 拒绝：不允许的算子 |
  | 搜 `50%` | 转义后只命中真正含百分号的，不乱匹配 |

  限制：嵌套 ≤ 8 层、叶子 ≤ 64 个。

  **这个编译器本身不难：原型 130 行就写完了。** 真正的成本在编辑条件的那套 UI（下拉联动、算子随字段类型变、条件行增删、嵌套分组拖拽），那是界面工作不是算法难度。

- [ ] **T-F03 `LIKE` 通配符转义**
  `%` 和 `_` 是通配符。搜「50%」不转义会匹配所有含 50 的歌。必须 `LIKE ? ESCAPE '\'`。

- [ ] **T-F04 编辑 UI**
  条件行的增删、拖拽排序、嵌套分组。因为存的是 JSON 数组，增删就是数组 push/remove，**不需要解析和重新格式化文本**——这是不存 SQL 字符串的另一个好处。

- [ ] **T-F05 版本兼容**
  JSON 带 `"version": 1`。遇到不认识的字段，把整个智能列表标为「需要更新版本」并置为不可用，**不能静默忽略那一条条件**——否则列表内容和名字不符（"90 天没听过"的列表里出现昨天刚听的歌），比不可用更糟。

- [ ] 📐 **T-F06 结果不设上限，全部显示**
  查询不加 `LIMIT`，命中多少显示多少；列表按需游标分页（一次 100 行），只取 id / 标题 / 艺术家 / 时长，其余字段点开再查。

  实测 20 万首全命中：取全字段 176 ms / 18.3 MiB，只取 id 45 ms / 3.1 MiB；5 万首 2.4 MiB / 16 ms。跳过 2 万行再取 100 行 4.7 ms。

  排序必须追加 `, t.id ASC` 兜底 —— 否则「按添加时间」「按标题」遇到重复值时分页会漏行或重行。

- [ ] 📐 **T-F07 时间算子必须是 `within_days` 和 `before_days` 两个**
  **不能用 `NOT before_days` 代替 `within_days`**，`NULL` 三值逻辑会让「从没听过」混进「最近听过」。实测（A 在 1000 听过、B 在 5000 听过、C 从没听过即 `last_played IS NULL`；现在 6000，问「最近 2 天内听过」）：

  | 编译形式 | 结果 |
  | --- | --- |
  | `before_days` → `col IS NOT NULL AND col < 4000` | `['A']` ✓（2 天**之前**听过＝很久没听） |
  | `NOT (上面那条)` | `['B', 'C']` ✗ **从没听过的 C 混进了"最近听过"** |
  | `within_days` → `col IS NOT NULL AND col >= 4000` | `['B']` ✓ |

  两类需求都是最常用的：「最近 7 天我听的新歌」（`within_days`）和「90 天没听了，帮我重新发现」（`before_days`）。原白名单里的 `after_days` / `before` / `after` 已删除——前者方向重复，后两者要求用户填绝对时间戳、界面上没法输入。`added_at` 配 `within_days` / `before_days` 之后，「最近 30 天加入的歌」才能表达。

- [ ] 📐 **T-F08 `is_missing` 的反向映射必须集中在一处并有单测**
  `is_missing` 编译成 `(t.has_local_file = 0)`，所以 `value = true` 要绑 `1`。原型第一次写成了 `0 if val else 1`，跑出来「缺失=true」返回 4 首、「缺失=false」返回 1 首，**正好颠倒**。知道设计意图的人第一次都会写反，必须有单测覆盖两个方向。

---

## G. 歌词

- [ ] 📐 **T-G01 解析顺序定案**（🧑 你定的）
  ```
  1. 内嵌歌词        总是优先，无论开关如何
          ↓ 没有
  2. 同目录同名 .lrc  仅当设置开关打开
          ↓ 没有
  3. 显示"暂无歌词"
  ```

- [ ] 📐 **T-G02 设置项文案**（🧑 你给的原文）
  | 键 | 默认 | 作用域 |
  | --- | --- | --- |
  | `lyrics.external_lrc` | `false` | `shared` |

  标题：**从 .lrc 中获取歌词**
  描述：**总是优先获取内嵌歌词**

  描述不是装饰，它是这个开关的**行为说明**：打开它不会让 .lrc 抢走内嵌歌词，只在内嵌缺失时多一条回退。用户看到这句就不会担心自己的内嵌歌词被覆盖。

- [ ] 📐 **T-G03 不建表**
  每次从文件读。十万首歌词存库是几百 MB 纯冗余，还要处理"文件换了这个库没换"的失效问题。歌词跟着文件走。

- [ ] 📐 🧑 **T-G04 `.lrc` 编码探测：五级回退**（🧑 你圈出来的坑；顺序已确认）
  `.lrc` **没有统一编码**。日文歌常见 Shift-JIS，中文老歌常见 GBK/GB18030，现代多为 UTF-8（可能带 BOM）。直接按 UTF-8 硬读，**一半的中文老歌词会变乱码**。

  按顺序探测，**第一个严格通过的就采用**：

  ```
  1. BOM        有 BOM 就直接采信（UTF-8 / UTF-16LE / UTF-16BE）
  2. UTF-8      严格校验，遇到非法字节序列立刻失败
  3. GB18030    中文老歌词的主场；它是 GBK 的超集，能覆盖两者
  4. Shift-JIS  日文歌词
  5. Latin-1    兜底，永不失败（任何字节都是合法 Latin-1）
  ```

  **为什么 GB18030 排在 Shift-JIS 前面：** 两者都是多字节编码，会互相误判。但 GB18030 的字节结构约束更严，误判率低；而且中文老歌词的数量远多于日文。排错了的后果是"中文歌显示成日文乱码"，比反过来更容易被用户察觉并反馈。

  **Latin-1 放最后的意义是"必须有个确定结果"。** 探测链不能有"无法识别"这个分支——那意味着歌词空白。宁可显示乱码也让用户看到内容，因为乱码至少能判断"这个文件编码不对"，空白什么信息都没有。

- [ ] **T-G05 内嵌歌词的多种标签**
  ID3v2 的 `USLT` / `SYLT`，FLAC 的 `LYRICS`，MP4 的 `©lyr`，以及 `TXXX:LYRICS` 这类非标准标签。TagLib 不统一处理，得逐个试。

- [ ] 📐 **T-G06 歌词展示形态：全屏页 + 桌面悬浮窗**
  **全屏歌词页**：点封面进入，大字居中，当前行高亮。Windows 和 Android 共用一套。
  **桌面悬浮窗**（Windows 可选开关）：置顶、半透明、鼠标穿透可切换。桌面播放器的刚需，手机没有。
  **不做侧栏**：窄屏挤，宽屏又不如全屏，少一个要维护的布局。

---

## H. UI 与体验

- [x] **T-H01 UI 技术选型：两端各用各的原生栈**（🧑 你定的方案 B）
  **Windows = Qt 6 Quick / QML；Android = Kotlin + Jetpack Compose + Material 3。Core 层一份共用。**
  为什么不是"一套 QML 跑两端"：Qt for Android 的体积是决定性因素——Qt Quick 最小 hello world 的 APK 约 27 MB、常规 App 装完约 92 MB，而 Kotlin + Compose 约 12–18 MB，**差 5–8 倍**。另外 Android 的媒体生态（通知栏、锁屏、蓝牙按键、耳机拔出、Android Auto）用 Qt 要自己写 Java 层，用 Media3 几乎白送。
  代价写在明处：**要维护两套 UI 的一致性**（配色、间距、动效、文案、空状态）。缓解靠一份集中的设计规格 + "功能边界两端一致，不允许某功能只有一个端有"，详见 [ARCHITECTURE.md](ARCHITECTURE.md) §9。
  完整依赖清单与许可证矩阵见 [DEPENDENCIES.md](DEPENDENCIES.md)。

- [ ] 📐 **T-H02 双队列 + 插播颜色区分**（🧑 你补充的）
  `play_queue.origin` 记录来源，UI 直接读这个值决定颜色，**不需要猜**某条是不是插播：

  | 值 | 谁写进去的 | 具体场景 | 播完之后 |
  | --- | --- | --- | --- |
  | `user` | 用户显式操作 | 点「添加到队列」、拖专辑进队列、拖动排序后的行 | 留着 |
  | `play_next` | 用户点「下一首播放」 | 正听 A，想让 B 紧跟着播，又不打乱后面 | **用完即弃** |
  | `context` | 系统自动续 | 双击专辑第 3 首，系统按原序补整个专辑 | 换上下文时整批撤掉 |
  | `shuffle` | 系统生成 | 同一上下文开了随机，顺序由洗牌算法生成 | 播完一轮触发重洗 |

  **`user` 与 `context` 的区别是"谁决定的顺序"**：双击专辑第 3 首时后面是系统按原序补的（`context`）；用户把第 7 首拖到第 4 位，那行变成 `user`。
  **`play_next` 必须单独记**：它要"插入当前播放行紧后面"而不是追加到末尾，且播完就删。
  **`shuffle` 记的是"这行顺序来自洗牌结果"**：关掉随机后重新变回 `context`（或被手动调过则 `user`）；洗牌顺序就存在队列行的 `position` 里，不需要额外的表。

  **数据层记四种，视觉层只高亮一种。** 成本只是一列文本；但**界面上只给 `play_next` 上色**。四种都上色用户要记四套规则，日常又看不出区别。只记一条：高亮的那条是插播，播完就没了。数据层的四种留给将来用（"清空队列"时用户排的需确认、系统补的可直接丢）。

- [ ] 📐 **T-H03 持久化洗牌顺序**
  洗牌是**生成一次随机顺序并保存**，不是"每次随机取一首"。后者会导致同一首歌短时间内重复出现，而且"上一首"回不到真正的上一首。
  **重新洗牌的时机，三层：**

  | 时机 | 行为 |
  | --- | --- |
  | 首次对某列表开启随机 | 生成一次顺序并保存 |
  | 播完一轮 | 自动重洗，但**避开刚播完那首**（否则下一轮第一首又是它） |
  | 手动「重新洗牌」按钮 | 立即重来 |

  **不做"切换列表时重洗"**：切出去再切回来顺序全变了，用户会懵——"我刚听到第 5 首，怎么变成第 12 首了"。

- [ ] **T-H04 UI 信息架构**
  🧑 你说"后面再仔细讨论，可以先简单写一个凑合着用"。还没写。
  **现在可以先落地了**：四个入口的容器（手机底部导航 / 桌面左侧侧栏）与"两端同一信息架构"已由 T-H16 ② 定死，视觉规格由 T-H16 ① 定死，剩下的就是每个页面装什么内容。

- [ ] **T-H05 Material Design 3 完整主题**
  配色阶、明暗切换、tonal surface 色阶、shape scale 4/8/12/16/28、字号阶梯、间距刻度、动效曲线与时长，**写成一份集中规格**（两端都从这里取，见 T-H16）。
  **两端各一套实现**：Android 直接用 `androidx.compose.material3`；Windows 用 Qt Quick Controls 的 Material **Dense 变体**调参对齐同一份规格（见 T-H16 ①-b）。动态取色默认关闭（T-H16 ③）。

- [ ] **T-H06 手机版 UI 布局（Android 主线，Compose）**
  按手机屏幕先设计，不是把桌面布局塞进小屏：底部导航（库/播放/搜索/设置，Material 3 `NavigationBar`，见 T-H16 ②）、大按钮、单手可达、SafeArea 避让状态栏与手势条（Android 15 起 edge-to-edge 是强制的）、横屏与折叠屏的降级方案、列表滚动性能（Compose `LazyColumn` + `key`）。
  **桌面版是同构变体**：同样四个入口改成左侧常驻侧栏，视觉规格与手机端一致（T-H16 ①）。

  平台集成本身（AAudio、SAF、前台服务、媒体通知、蓝牙按键）不在这里，在 v0.4 的 Android 里程碑与 T-B17，理由是它们属于 App 层平台适配、跟 UI 布局是两件事，混在一条里会既看不出进度也排不出优先级。

- [ ] **T-H07 频谱可视化**

- [ ] **T-H08 睡眠定时器**

- [ ] **T-H09 多语言（中/英）**

- [ ] **T-H10 无障碍**
  屏幕阅读器、键盘导航全覆盖。**Toast 和浮窗也要能读屏念出来**，否则视障用户完全感知不到同步结果。

- [ ] 🧑 **T-H11 设置页：同步页面**（🧑 你要的日志展示）
  放同步开关、WebDAV 账号、手动同步按钮，以及**上一次同步的分项报告**（内容见 T-E09）。不做主页常驻状态条。

- [ ] **T-H12 Toast / Snackbar 组件（两端各一个）**
  **Android**：`Snackbar`（Compose Material3）自带，套 Material 主题即可，不要自己画。
  **Windows**：Qt Quick Controls 没有原生 Toast，需要自己实现或引入组件库（**用现成的还是自建，写 UI 时再定**）。要点：圆角矩形叠在 `Overlay` 上、Material 3 的 `inverse-surface` 配色、**必须避让底部迷你播放条**（否则被盖住）、3 秒自动消失也可上滑关闭、多条排队不重叠、不抢焦点不挡点击。
  两端行为规格要一致（时长、可关方式、多条排队策略），实现各写各的。
  **建议与同步结果浮窗共用一套实现**（无变化＝compact 一行字，有变化＝expanded 带勾选列表），样式统一、代码只写一次。


- [x] **T-H13 Android UI 技术栈：Jetpack Compose + Material 3**
  2026-11-25 定案。选 Compose 而不是传统 XML View 的理由：状态驱动、和"数据层 → UI 状态"的模型天然契合、Material 3 是官方参考实现（深色模式、字体缩放几乎免费）。代价是 APK 多 1–2 MB、首次编译稍慢。
  **硬性约束**：Android 15 起对 targetSdk 35 的应用强制 edge-to-edge（内容延伸到状态栏与手势条之下），SafeArea 不是可选项，必须从一开始按"沉浸式 + 安全区避让"设计。

- [x] **T-H14 第三方依赖的取舍原则**
  定案：**"用成熟方案做我不用重造的部分，把精力放在没人替我做的部分"**，而不是"什么都要找现成的"。判断标准、依赖清单（含许可证与"为什么不选别的"）、体积预算、引入新依赖的流程，全部在 [DEPENDENCIES.md](DEPENDENCIES.md)。
  两条最容易踩的：①**uchardet 是三许可，必须显式取 LGPL-2.1+ 分支，不能取 MPL-1.1**（后者与 GPL-3.0 不相容）；②**FFmpeg 必须自编译成音频专用版**（2–3 MB vs 完整构建 134 MB），MSYS2 大包只能用于开发期。

- [x] **T-H15 FFmpeg 构建策略：开发期用大包，发布前换成自编译**
  两次构建二选一，**不能同进程混用**（符号冲突、全局状态冲突）：CMake 用 `MP3_FFMPEG_ROOT` 切换，major 版本必须对齐。开发阶段先装 MSYS2 的 `mingw-w64-ucrt-x86_64-ffmpeg`，等 v0.1 出声后再自编译音频专用版做 A/B 比对。Android 侧交叉编译留到 v0.4。
  **2026-11-28 完成 Windows 侧自编译**（FFmpeg 9.1，与 MSYS2 发行版同一 major 版本）：4 个 DLL 合计 **2,067,548 B（2.07 MB）**，对比 MSYS2 完整版 26,026,766 B，减少 92%。配置与逐 DLL 体积见 [DEPENDENCIES.md](DEPENDENCIES.md) §6。落地三件事：①`core/CMakeLists.txt` 实现 `MP3_FFMPEG_ROOT`（不设时走 pkg-config 系统版）；②根 `CMakeLists.txt` 在设了该变量时把 `bin/*.dll` 拷到构建产物目录，否则只能靠 MSYS2 的 PATH 才跑得起来；③产物放 `third_party/ffmpeg-audio/win64/`（`bin`/`lib`/`include`，5.0 MB）。
  **验证**：`ctest` 9/9 通过；用 `mp3::create_decoder()` 跑 16 个文件（11 种编码：flac / mp3 / vorbis / opus / aac / alac / pcm_s16le / pcm_s16be / wavpack / tta / wmav2）15 个成功，帧数与完整版逐一相同；无损/整数格式（FLAC、ALAC、WAV、AIFF、WavPack、TTA）与完整版**逐位一致**，有损/浮点格式差异在 ULP 级（最大约 2.5e-07 相对峰值，-120 dB 以下）。剩下 1 个失败的是仓库里那首真实 FLAC（见下方"解码器健壮性"）。
  **踩到的坑**：①`--disable-postproc` 在 9.1 已不存在，会直接报未知选项；②out-of-tree 构建必失败——`mingw32-make` 是原生 Windows 程序，读不懂生成的 Makefile 里的 MSYS 路径，必须 in-tree；③MSYS2 没装 diffutils，configure 的 `cp_if_changed()` 反复报 `cmp: 未找到命令`，把 Git 的 `usr/bin` 加进 PATH 即可；④MSYS 登录 shell 的 `TMP` 是 `/tmp`，gcc 会当成 `C:\Windows\`，要 `export TMPDIR=<Windows 风格路径>`；⑤`mingw32-make install | tail` 会因 SIGPIPE 杀掉 make，导致头文件一个都没装——多步构建操作不能接管道。
  **`.dff` 的缺口**：FFmpeg 9.1 没有 DSDIFF（`.dff`）解复用器（只有 `.dsf`），所以 `dff` 已从 `core/src/decoder.cpp` 的扩展名列表移除（现 20 项），格式适配见「未定」。

- [x] **T-H16 视觉规格：统一设计语言、底部导航、动态取色默认关**（🧑 你定的三条）
  2026-11-25 定案，是 UI 层的宪法，写界面前先回来对一次。完整论证见 [ARCHITECTURE.md](ARCHITECTURE.md) §9。
  **① 统一设计语言（方案 A）**：两端是同一个 App，不是"各自像本地应用"。Android 用 Material 3、Windows 用 Qt Quick 的 Material 风格向**同一份规格**对齐，不用 Fluent。理由：同产品同用户同数据 + 一个人维护，两套规格迟早分叉，后续返工比一开始就统一贵。代价是有意接受的——Windows 用户会觉得"不太像 Windows 程序"。唯一允许的平台差异是**交互惯例**（右键 vs 长按）与**窗口形态**（桌面多列/侧栏，手机单列），视觉语言必须一致。
  **为什么不走"Windows 用 Fluent"**：Qt 6.8 起的 FluentWinUI3 风格仍在开发中，`StackView`/`SplitView`/`Drawer`/`SwipeView`/`TreeViewDelegate` 等**明确未支持、会回落 Fusion**（[Qt 文档](https://doc.qt.io/qt-6/qtquickcontrols-fluentwinui3.html)），而播放器必然要用前两个。那不是"WinUI3 风格的应用"，是"一半 WinUI3 一半 Fusion"的拼接界面。
  **①-b 两条对 Windows 的让步**：a) 用 Material **Dense 变体**（`QT_QUICK_CONTROLS_MATERIAL_VARIANT=Dense`，Qt 官方建议桌面用 Dense）——同一套语言，密度按输入设备调（手机 48dp / 桌面 32dp 级）；b) **标题栏与窗口边框走原生**（Mica / 自定义标题栏），不纳入"视觉规格必须一致"的范围，因为它属于操作系统容器而非应用内视觉。
  **② 导航**：手机用 Material 3 `NavigationBar`（四个入口：库/播放/搜索/设置，80dp），桌面改成左侧常驻侧栏，**信息架构相同、容器不同**，换设备不用重学。
  **③ 动态取色（Material You）默认关闭**：主色随壁纸变不可接受（品牌色 + 专辑封面本身又是配色源）。设置项 `ui.dynamic_color`，`device` 作用域（壁纸是设备相关的）。开启后动态取色覆盖主色，但**强调色与语义色仍由我们控制**，避免"危险按钮变成绿色"。

- [x] **T-H17 不引入第三方 QML 组件库，只借鉴 token 结构**（🧑 你提的方向，2026-11-29 定案）
  你提出「UI 要求难描述」，希望借现成组件库的词汇降低沟通成本，并点名 [HuskarUI](https://github.com/mengps/HuskarUI)。评估后**否决引入、采纳其组织方式**：设计规格收成一个 QML 单例 `apps/windows/qml/Theme.qml`，控件只引用 token 不写字面量，继续用 Material Dense。
  否决依据（按 [DEPENDENCIES.md](DEPENDENCIES.md) §2 的四条判据）：①**单人维护、65 star**——该判据原文就是"不用，即使它能用"；②**强依赖 Qt 私有头** `QuickPrivate`/`QuickTemplates2Private`/`LabsQmlModelsPrivate`，Qt 上游原文警告"绑定到特定 Qt 构建版本、可能任意时刻崩溃"，§8 的"锁定 Qt 次版本"应对不了这个；③**体积与内存**：`HuskarUIBasic.dll` strip 后 10.6 MB（占 Windows 包 40 MB 预算 27%）、常驻 private +18.7 MB；④**设计语言冲突**：Ant Design token 体系与 T-H16 ① 定案的两端 Material 3 冲突，引入等于推翻定案，而 Android 端仍要另写，一致性成本不减反增。
  **本机实测**（Qt 6.12.0 / MinGW 16.2 / D3D11）：MinGW 能编译（`-Wa,-mbig-obj` 兜底）；D3D11 渲染正常（作者建议的 `setGraphicsApi(OpenGL)` 不必要，与 KNOWN_ISSUES 无冲突）；字体只多 1 族 3 句柄，**不会重演 T-B26**。完整数字见 [DEPENDENCIES.md](DEPENDENCIES.md) §3.4。
  **三条源码级限制**（供以后判断同类库时参考）：`HusTreeView.checkedKeys` 把"显式勾选"与"半选"混进同一集合（`updateKeyCheckState()` 注释原文「选中和部分选中都视为选中」），拿不到"用户显式勾了哪些节点"——而 T-C15 需要的正是这个；`HusTableView.columnWidthProvider` 直接返回固定 `width`，没有填满剩余宽度的策略；`HusProgress.percent` 是 0–100，且环形直径由 `implicitHeight` 决定，显式 `width/height` 不生效。

- [x] **T-H18 设计 token 单例落地**（2026-11-29）
  `apps/windows/qml/Theme.qml`，`pragma Singleton`，237 行。现有 5 个 QML 文件（`Main.qml`、`NowPlayingBar.qml`、`PlaylistPanel.qml`、`QueuePanel.qml`、`SeekSlider.qml`）全部改为引用 token，文件里不再出现 `Material.color(...)`、`Material.Shade*`、`font.pixelSize: <数字>`、字面 hex 或 `Qt.rgba(accent, α)`。
  **分组**：accent（可写 `seed` + 派生）、surfaces、borders、文字六级、语义四色（error/success/warning/info）、focus ring、scrim、radius 两级、spacing 五级、字号十一级、字体族三支、动效三时长三曲线、elevation 五级、`isDark` 镜像。
  **两条不变式**：①颜色要么是 Material 色板步，要么是 Material 3 role 色——role 色按定义是固定值，是文件里唯一允许的字面 hex；②只收"已有人用"或"下一屏规格明确要用"的 token，避免变成第二份无约束的规格。
  **像素级回归**：迁移前后同尺寸截图（1826×1191，DPI 2×）逐像素比对，内容区 `diff>3` 的像素数为 0（全图差异 392 像素、最大通道差 2，全在抗锯齿级）。证明"翻译而非发挥"。
  **Qt 缺陷绕行**：`easing.bezierCurve` 在 Qt 6.12.1 的 QML 里赋值无效，三个曲线 token 改用最接近 M3 目标的命名曲线（`OutCubic`/`OutExpo`/`InCubic`，全区间最大误差 0.132/0.155/0.046）。详见 [KNOWN_ISSUES.md](KNOWN_ISSUES.md) 第 2 条。
  **踩坑**：`qt_add_qml_module()` 之前必须 `set_source_files_properties(... PROPERTIES QT_QML_SINGLETON_TYPE TRUE)`；放在之后不报错，但生成的 `qmldir` 不会写 `singleton`，QML 侧报 "Theme is not a type"。

- [x] **T-H19 设置页（Windows 单页 + 顶部标签分第一层级）**（2026-11-29）
  按你给的完整布局做成一个整窗页面：`apps/windows/qml/SettingsPage.qml`（约 640 行）+ `apps/windows/qml/SettingsRow.qml`（行组件）。工具栏「设置」按钮或 `Ctrl+,` 打开，`Esc` 或返回箭头关闭；`Main.qml` 用 `Loader` 懒加载（树要读磁盘，不打开就不建）。
  **结构**：顶部 `TabBar` 七个第一层级——外观 / 播放模式 / 曲库 / 输出 / 备份 / 其他 / 关于；标签下一行小字是该层级当前状态（「当前的主题：暗色」「已添加 2 个文件夹」「当前的输出模式：共享」「上次备份成功的时间：从未备份」），播放模式与关于按你的要求留空占位。**只有这一层，不再往下套**。
  **曲库节是唯一接通后端的**：三态目录树（`TreeView` + 自定义 `TreeViewDelegate`，`contentItem` 里放 `CheckBox{tristate:true}` + 标签，点击走 `MouseArea` 调 `library.setFolderChecked()`——状态由模型拥有，不由控件拥有）、「添加文件夹」走 `FolderDialog`、立即扫描/终止、进度条（`scanPercent < 0` 时 `indeterminate: true`）、「启动时扫描曲库变更」开关（写 `settings` 表 `library.scan_on_start`，device 作用域）。其余各节按你给的条目全部列出，未实现的标 `TODO` 角标并把控件置灰。
  **两个渲染缺陷**（都靠截图逐像素定位）：
  1. `TreeViewDelegate` 的行背景由 Material 的 `shade(Material.background, ...)` 算出，那是按亮色主题设计的调色板，在深色底上算成近黑 `(2,2,2)`，与容器 `(66,66,66)` 差一大截；且只铺到文字右侧。改为自己给 `background`：选中 `Theme.colorRowSelected`、其余 `transparent`，行高 34。
  2. 第一层级提示语原本数的是 `library_folders` 的**行数**，而取消一个子目录也会写一行显式记录，于是「添加 2 个文件夹、取消 1 个子目录」会显示「已添加 3 个文件夹」。改成数树的**顶层行数**（`LibraryFolderTreeModel::rootCount()`）。
  **`LibraryController` 的 QML 接口**：原来只有普通 getter，QML 侧建不了绑定，补了 10 个 `Q_PROPERTY`（`available`/`folders`/`scanning`/`scanPercent`/`scanStatus`/`scanOnStart`/`hasFolders`/`folderCount`/`lastError`/`storagePath`）；多个 getter 共用一个 notify 信号是有意的——扫描区块整体重绘。
  **验证**（截图 + 直接查库）：`test_music` 两首 → 扫描报「新增 2 首」、`tracks=2`、`track_files=2`；建 `tree_test/{A,B}` 后取消 B → 父节点变半选减号、扫描只进 A（`track_files` 里出现 `tree_test/A/...`、没有 `tree_test/B/...`）；`library.scan_on_start` 写库为 `device` 作用域、重启后开关仍为开；`FolderDialog` 能弹出（是原生目录选择器，非 Qt 自绘）。应用运行无 QML 报错。
  **未做**：外观/播放模式/输出/备份/其他/关于六节的真实功能（已列 TODO）；Android 端设置多页面层级；「清空曲库」（T-C16）。

- [x] **T-H20 主界面重排：左栏分类导航 + 曲目表 + 星级列**（2026-11-30）
  按你给的草图（见 [WindowsUI.md](WindowsUI.md)）把主界面从「大幅封面 + 底部播放条」改成「左栏导航 + 右栏曲目表」。七列：标题 / 艺术家 / 专辑 / 年份 / 评分 / 格式 / 时长。
  **新增 QML**：`LibraryNav.qml`（左栏，三段：九个分类 → 四个页面 → 设置；宽度 2026-11-30 改为默认 200 px、可拖 160–340、随窗口几何持久化）、`TrackTable.qml`（手写表格，不用 `TableView`）。`Main.qml` 整体重写，删掉旧的 `sidebarVisible`/`sidebarPage`/`artworkArea`/`ToolBar` 整套。
  **不用 `TableView` 的理由**：它要带整套 QtQuick.Controls 模型 API 且每格一个 delegate，而本表每行一个 `Row` 就够；行高 26 px 让 420 px 高的窗口仍能显示十几行。顺带天然避开 `TreeViewDelegate` 行背景在深色底上算成近黑的那个坑（T-H19 缺陷 1）。
  **列宽只有一处来源**：`TrackTable.qml` 的 `columns` 数组 + `columnWidth(index)`，表头与每行都调它。此前行 delegate 自己写死了一套合计 1.07 的系数而表头用 1.00，两者差 7%，表头与行永远错位、最后一列被挤出窗口——这是本轮靠截图发现的真实缺陷。
  **窄窗口降列**：窗口最小 720 px，左栏占 200（可拖到 340）后只剩约 400–490。先给四个必备列（标题/艺术家/专辑/时长）各留 `min`，剩余空间按比例分；不够时按 `drop` 顺序放弃 格式 → 年份 → 评分。理由：宁可少一列，也不要一列只剩「2..」，更不能把所有列一起挤薄把时长推出右边界。已在 724×500 验证：格式列消失、时长完整。
  **评分**：五颗心，实心 `❤`（U+2764）=已得分、空心 `♡`（U+2661）=未得（不用五颗实心灰心，那会被读成「满分」）。点第 N 颗给 N 分，点当前值清零。0–5 存 `track_ratings`，键是 `fingerprint` 而非 `track_id`，文件移动或库重建后评分不丢。
  **两个 QML 踩坑**：①内层 `Repeater { model: 5 }` 的 `model` 会遮蔽轨道模型，行 delegate 需加 `readonly property int rowRating: model.trackRating` 供内层引用；②`z` 只在同一父级内排序，星级格若与覆盖整行的 `MouseArea` 不同父级，`z` 再大也拿不到点击——必须把命中的 `MouseArea` 声明成整行 `MouseArea` 的**同级兄弟且放在它之后**。
  **`PlaylistPanel.qml` 的 8 条 TypeError**：启动时 `playlists.*` 在控制器就绪前被求值。根节点加 5 个空安全镜像属性（`listModel`/`itemModel`/`listAvailable`/`listError`/`listName`），8 处绑定改用它；方法调用不改（只在交互处理器里跑，那时控制器一定已就绪）。
  总览 36/41/31 → **37/41/31**（新增 T-H20，共 109 条）。

- [x] **T-H21 曲目表与左栏的十项交互改造**（2026-11-30）
  逐条对应你给的十条。**①滚轮分页**：一页 200 首，原本只在 `!moving && atYEnd` 加载——滚轮滚动时 `moving` 为真所以不加载，停下后 `contentY` 不再变、回调也不再触发，于是「滚轮滚不动、拖滚动条还能再滚一段」；改为「接近末尾即加载」（提前 3 行，行数不足一屏时立即要下一页）+ 五个触发入口，并用 `Qt.callLater` 延后一拍（同步 append 会从模型自己的插入通知里重入，QML 报 `model` 绑定循环）。**②列宽拖动/显隐列**：列头右边缘 7 px 热区拖动改宽、双击复位，宽度按列名 key 存 `widthOverrides`；拖动用 `mapToItem(null,...)` 的窗口坐标算差值，用 `mouse.x` 会因热区自身 x 依赖宽度而形成反馈回路。列头右键菜单勾选显隐列，不允许关掉最后一列。**③文件夹树去复选框**：勾选是配置问题，只在「设置→曲库」回答一次；浏览栏再放一个控件就有两个写 `library_folders` 的地方，且「看这个文件夹」的单击会悄悄把目录移出曲库。改为未勾选灰显 + 单击浏览。**④艺术家/专辑/艺术家专辑改右栏层次展开**：新增 `GroupTree.qml`（`kind` 0/1/2 三种形态），左栏这三项只切右栏、不再下钻；靠 `GroupKind::ArtistAlbum`（一行一个「专辑,演奏艺术家」对，`detail` 是艺术家名）做两层结构而不必二次查询。**⑤播放列表项在左栏自下而上展开**：`ListView.verticalLayoutDirection: BottomToTop`，挂在「播放列表」行上方，高度上限左栏 35%，无列表时高度为 0。**⑥左栏全部单击**。**⑦删掉曲目表工具栏的「随机/顺序」与「列表循环」**（`NowPlayingBar` 已有两个按钮，S/R 快捷键仍在）。**⑧曲目表右键菜单 + 多选 + 删除、队列右键菜单改造**。**⑨设置页在「启动时扫描」与「清空曲库」之间加「可从磁盘中删除」TODO 行**。**⑩删左栏「搜索」**（搜索框仍在曲目表工具栏，Ctrl+F 可聚焦；搜索是叠加在当前分类上的谓词，不需要单独入口）。
  **⑧ 的细节**：曲目表右键菜单为 播放 / 添加到播放队列 / 添加到播放列表▸ / 多选 / 从曲库删除；「多选」是模式而非永久状态（进入后出现复选框列与三态全选框，单击只切换选中不播放，否则挑三首的途中会放三次歌）；删除弹手写遮罩确认框，正文写明音频文件不会被删除。队列右键菜单为 添加到播放列表▸ / 多选 / 从队列移除——**删掉「播放」**，因为单击一行就是播放。
  **「两个添加到播放列表」的真因**：Material 把带 `title` 的子 `Menu` 渲染成一个菜单项，`QueuePanel.qml` 外面又套了一个同名 `MenuItem`，于是出现两行同样的字。删掉外层 `MenuItem` 即可。
  **删除的 core 地基**：`LibraryStore::delete_tracks()` 就是对 `tracks` 的一次普通 `DELETE`——**没有墓碑**（`docs/DATA_MODEL.md` §2.4：曲库不参与同步，没有另一端需要被通知）。级联删掉 `track_files` / `track_artists` / `tracks_search`；播放列表条目因为 `track_id` 是 `ON DELETE SET NULL` 而保留、退回 `ref_*` 显示。**由此带来的后果是诚实的**：音频文件还在磁盘上，下次扫描会把它重新登记，所以「从曲库删除」是一个视图级动作，除非调用方连文件一起删。
  **Material `Dialog` 的 `implicitHeight` 绑定循环**：它的高度来自内容，而换行 `Text` 的宽度又由那个高度决定，两者互喂永不收敛（给 `contentItem` 设 `width` 无效）。改手写遮罩，面板高度来自 column 的 `implicitHeight`、column 宽度来自面板的固定宽度，没有自引用。
  **另一个真实 bug（截图发现）**：列显隐菜单点已勾选的列没反应——`MenuItem` 是 `checkable: true`，Material 会在 `onTriggered` **之前**翻转自己的 `checked`，所以 `!checked` 读到的是翻转后的值。改为向表格问真相：`!table.columnVisible(model.index)`。
  新增验收脚本 `rclick.ps1`（右键）、`drag.ps1`（拖动，必须发移动事件流不是瞬移）、`crop.ps1`、`findband.ps1`、`wheel.ps1`（滚轮）。量分隔条坐标的办法：临时把 7 px 热区涂成 `#FF0000` 截图扫像素，验证完改回。
  总览 37/41/31 → **38/41/31**（新增 T-H21，共 110 条）。

- [x] **T-H22 播放统计落地：写入、最近播放、统计页**（2026-11-30）
  把 §D 的播放统计设计（T-D03 冻结阈值 / T-D04 实际时长 / T-D08 两视图与手动删除 / T-D10 `local_day()` / T-D11 `play_stats`）从文档变成代码。
  **core**：`core/src/library_schema.h` 新增 `play_history`（15 列 + 四个索引）、`play_stats`（主键 `(stats_key, device_id)`）、`stats_hidden`、视图 `v_stats`；新建 `core/include/mp3/play_stats.h` + `core/src/play_stats.cpp`（`PlayStatsStore`：`record_play` / `load_history` / `load_calendar` / `totals` / `top_played` / `hide_from_stats` / `delete_history_entry`），并在连接上注册 `local_day(ms)` 自定义函数（`current_zone()` 真实换算，`SQLITE_DETERMINISTIC`）。11 个测试函数（`core/tests/play_stats_test.cpp`）。
  **App**：`PlayerController` 持有 `SettingsStore` + `PlayStatsStore`（同一个 `playlists.db`；settings 必须先开，因为 `device_id` 由它铸），在 `playQueueIndex` / `poll` 播完 / `togglePlayPause` 暂停 / `clearQueue` / `removeQueueEntry(s)` / 析构六处维护播放会话；`played_ms` 用**墙钟**累计而不是播放头（拖过副歌不等于听过，往回拖也不该扣掉已经花掉的时间）；暂停时只停表不结束会话（接个电话回来还是同一次收听）；`< 1 秒`不记（翻文件夹找歌会留下一串亚秒级噪音）。`QueueEntry` 增加 `fingerprint` / `work_key` 由 `describe()`/`load()` 从库行填充——播放器手上已有这个 entry，为问「我刚放了什么」再开第二个库连接买不到东西。
  **UI**：新增 `apps/windows/qml/RecentPlays.qml`（列表 / 日历两个视图，列表分页 50、右键删除单条，日历按月铺格、按次数四档着色、可翻月）与 `StatsPage.qml`（三项总量 + 「听得最多的曲目」榜单，右键隐藏），替换 `Main.qml` 里 `currentPage` 3/4 的「尚未实现（v0.4）」占位。
  **两个 QML 硬限制（踩过）**：①`Q_INVOKABLE` **不能有 `int&` 出参**——编译通过，运行时 `Unknown method parameter type: int&`；改成返回 `QVariantMap{rows,total}`。②`property var top` 报 `Cannot override FINAL property`——`Item` 已有 final 的 `top` 锚点属性，改名 `topEntries`。
  **`v_stats` 里不加 `HAVING SUM(play_count) > 0`**：那会把「只被跳过、从没听满」的作品从总量里也删掉，而它们确实贡献了收听时长。0 次不进榜单是**榜单查询**的规则（`AND v.play_count > 0`），不是视图的规则。另外 `v_stats` 前加 `DROP VIEW IF EXISTS`，否则已建过视图的库里 `CREATE VIEW IF NOT EXISTS` 会一直沿用旧定义。
  **验证**：`play_history` 实测写入 1 行（`played_ms=33251`，与 33 秒实际播放吻合；`counted=0` 正确，因为 33 秒 < 50% × 4:37）；最近播放列表与日历两视图、统计页三项总量均已截图确认。
  总览 38/41/31 → **39/41/31**（新增 T-H22，共 111 条）。

- [x] **T-H23 左栏可拖宽 + 统计页去掉标题栏与「播放次数」**（2026-11-30，🧑 你提的三条里的两条）
  **左栏宽度**：默认 232 → **200 px**，右边缘 7 px 热区可拖，双击回到 200，范围 140–340（140 是分组行缩进还读得清的下限，340 之后它就不再是边栏而是一列了），宽度以键 `navWidth` 存进 `windowSettings`（与窗口几何同一个 `Settings{category:"window"}`，`onClosing` 保存、`Component.onCompleted` 恢复）。
  拖动用 **`DragHandler.activeTranslation`**，不是 `MouseArea` 的 `mouse.x`。热区自己的 x 就是 `nav.width` 派生的，所以指针的局部坐标会被「它正在改变的那个值」重新基准化：带日志实测指针走了 3.4 px、`mouse.x` 只进 0.5 px，越拖越窄（`MouseArea` 版本试了三种写法全败——局部增量、`mapToItem(null, ...)` 窗口坐标、按下时冻住热区的 x）。冻住热区确实能去掉反馈，但 `scenePosition` 在 Qt 6 的 `MouseArea` 事件里不存在（那是 `QQuickMouseEvent` 的属性，读出来是 `Cannot read property 'x' of undefined`），`mapToItem` 又滞后一个事件。`activeTranslation` 是 handler 自己按窗口单位累积的「相对按下点的位移」，不经过热区的任何属性，没有回路。双击复位用 `TapHandler.onDoubleTapped`，悬停光标用 `HoverHandler`。
  落地位置：`Main.qml` 新增 `property int navWidth: 200` + `readonly property int navMinWidth: 140` / `navMaxWidth: 340`（140 是你实测后自己调的，原为 160），`LibraryNav` 的 `width` 由 `window.navWidth` 绑定，`LibraryNav.qml` 里的 `width: 200` 只作独立使用时的兜底（注释写明）。
  **统计页**：删掉顶部「统计」标题行（含其下 1px 分隔线）与「播放次数」那一列，只留「总收听时长」「曲目数」。`page.totals.playCount` 的数据仍在（`player.playTotals()` 照返回），只是不再显示——删的是版面，不是能力。
  总览 40/41/30 → **41/41/30**（新增 T-H23，共 112 条）。

- [x] **T-H24 左栏播放列表改下钻 + 标题栏统一 + 内存四步测试与三处修复**（2026-12-01，🧑 你提的四条）
  **② 标题栏统一（做了一半，T-H25 才修对）**：`PlaylistPanel.qml` 与 `QueuePanel.qml` 的标题 `RowLayout` 加 `Layout.preferredHeight: 38`、`Label` 的 `font.weight` 从 `Font.DemiBold` 改为 `Theme.fontWeightHeading`。**这不够**：行高本来就已经接近对的了，真正多出来的 10 px 来自整个 `ColumnLayout` 的 `anchors.margins: 10`，标题被整体推下去。用户看过之后指出仍然一致不了，见 T-H25。
  **③ 播放列表改成与「年代」同一套下钻**：新增哨兵值 `readonly property int playlistCategory: 8`（`categories` 只占 0–7）+ `function categoryTitle()`（停在播放列表层时返回「播放列表」，否则取 `categories[nav.category].name`）；返回头标题改用 `categoryTitle()`；顶部 `Item` 里 `groupList` 之后新增 `ListView{ id: playlistList; visible: nav.category === playlistCategory }`，空态提示「还没有播放列表 / 点右栏的「+」新建一个」；**删掉整条 `playlistRail`**（那个 `verticalLayoutDirection: BottomToTop` 的挂靠列表）。新增 `function pagePicked(page)`：`page === 1` 时先进 `nav.category = playlistCategory` 再 `pageSelected(1)`；`Main.qml` 的 `onPageSelected` 里对 `page === 1` **不能**做 `nav.category = -1` 的重置，否则刚打开的下钻立刻被关掉。理由是「播放列表」原有两个含义（页面入口 + 展开器），且那块列表和分类列表不是同一个形状，等于要用户学两遍。
  **④ 内存四步测试**（详见 `docs/KNOWN_ISSUES.md` 第 5 条）：
  - `cacheBuffer: 0` + `reuseItems: true` → 点开 1482 行曲目表 167.5/425.4 MB → **144.2/320.1 MB**，省 23 MB WS / 105 MB private，**锁定 QML 视图层**。已应用到 `TrackTable`/`GroupTree`/`RecentPlays`/`StatsPage`/`QueuePanel`/`PlaylistPanel`×2/`LibraryNav`。两个 `TreeView`（`LibraryNav` 文件夹树、`SettingsPage:355`）只加 `reuseItems: true`——**`TreeView` 是 `TableView` 子类，有 `reuseItems` 没有 `cacheBuffer`**（查 `QtQuick/plugins.qmltypes` 确认：`QQuickItemView` 两个都有、`QQuickTableView` 只有 `reuseItems`）。
  - `Image` 加 `sourceSize`：全项目只有一处 `Image`（`NowPlayingBar.qml:91` 底栏 44×44 封面），已加 2× 的 `sourceSize`；**降幅无法单独归因**（同轮还改了 `cacheBuffer`，且封面只在换歌时解码）。
  - C++ 侧模型估算：`LibraryTrackModel::estimated_bytes()` + `report_size()`（`MP3_MEM_REPORT` 环境变量控制）。实测每 200 行约 117 KiB，1482 行约 **0.85 MB ≪ 40 MB**，**不需要惰性加载**。
  - 对象数：`main.cpp` 的 `dump_object_counts()` 在启动 3 秒与 20 秒各打一次。整轮切换七个页面后两次都是 **855 objects** → **无对象泄漏**。
  - **但测试 4 顺带抓到真凶**：`Main.qml` 里三个 `GroupTree` 实例同时存在（`kind: 0/1/2`），各持一份完整数据（艺术家列表、约 1400 个专辑/艺术家对、展开 map），三个视图都点过之后常驻不回落，实测 145 → 225 MB。改为单个 `GroupTree { kind: Math.max(0, window.libraryView - 1) }`、内层 `StackLayout` 的 `currentIndex` 改成 `window.libraryView === 0 ? 0 : 1`（`GroupTree` 本来就有 `onKindChanged: reload()`）。
  - **修复后**：启动 `WS=136.4 / private=263.6`；切过全部页面静置后 `136.5 / 332.8`；连续三轮循环后静置 30 秒仍 `136.6 / 335`。WS 比修复前降约 23 MB，且**不再越用越大**。
  - **结论**：WS 159→136 MB 对 Qt Quick 属正常量级（纯 Qt 基线就 85.4 MB），用户说的「太大」对应 private 与启动峰值；再压只有三条路（GroupTree 分页、不活跃页面销毁、换原生控件），都属动结构，本轮没做。
  **验证**：13 个测试全绿（`mp3_smoke_test`/`mp3_text_test`/`mp3_library_test`/`mp3_library_scanner_test`/`mp3_playlist_test`/`mp3_play_queue_test`/`mp3_play_queue_store_test`/`mp3_gain_test`/`mp3_metadata_test`/`mp3_decoder_test`/`mp3_output_test`/`mp3_play_stats_test` 均 `PASSED (0 failures)`，`mp3_playback_test` = `4 checks, 0 failures`）；启动日志 0 行；截图 `nav_drill3.png` 确认下钻生效。
  总览 41/41/30 → **42/41/30**（新增 T-H24，共 113 条）。

- [x] **T-H25 播放列表页去掉标题栏、新建按钮搬到左栏；播放队列标题栏对齐（修正 T-H24 的 ②）**（2026-12-02，🧑 你提的两条）
  **① 标题栏还是不一致——根因不是高度**：T-H24 只加了 `Layout.preferredHeight: 38`，但 `PlaylistPanel`/`QueuePanel` 的 `ColumnLayout` 带 `anchors.margins: 10` 与 `spacing: 8`，标题距窗口顶部比 `RecentPlays`（`spacing: 0`、无 margin、靠 `Layout.leftMargin/rightMargin: 12` 提供横向内边距）多 10 px。**行高早就对了，错的是偏移**。修法：两个面板的 `ColumnLayout` 改 `spacing: 0`、去掉 `anchors.margins`，标题行改成与 `RecentPlays` 完全相同的 `Layout.preferredHeight: 38` + `Layout.leftMargin/rightMargin: 12` + `spacing: Theme.spacingMd`；列表改用 `Layout.leftMargin: 4` / `rightMargin: 4` 让行比标题略微外扩；分隔线颜色从 `Theme.colorBgElevated` 统一成 `Theme.colorBorder`（与 `RecentPlays` 一致）。
  **② 播放列表页删标题栏，「+」搬到左栏**：删掉 `PlaylistPanel.qml` 顶部整个标题 `RowLayout`（`Label{text:"播放列表"}` + `ToolButton{"+"}` + `ToolButton{"×"}`）。顶部的词和左栏那一行是同一个词，同一窗口出现两次；而且它正是那个低 10 px 的行。随之 `signal closeRequested()` 从 `PlaylistPanel` 移除（页面是全页，没有可收起的列；`QueuePanel` 的「×」仍保留并接回 `currentPage = 0`，因为队列确实有「关掉回曲库」的含义）。
  「+」迁移到左栏：`LibraryNav.qml` 新增 `signal createPlaylistRequested()`，`Repeater` 的 delegate 从 `NavRow` 改成 `RowLayout { NavRow; ToolButton{ visible: model.page === 1; text: "+"; implicitWidth: visible ? 28 : 0; implicitHeight: nav.rowHeight } }`——只有播放列表那一行有按钮，因为只有它有东西可新建。点击时**先 `pagePicked(1)` 下钻**再发信号：新建后控制器会自动选中新列表，看得见它出现才算创建成功。
  对话框不搬家：`PlaylistPanel.qml` 新增 `function openCreateDialog()`（内部仍 `nameDialog.openFor("create", -1, "")`），因为重命名复用同一个 prompt 和同一套命名规则；`Main.qml` 里 `onCreatePlaylistRequested: playlistPanel.openCreateDialog()` 转发，`PlaylistPanel` 加 `id: playlistPanel`。
  **验证**：`cmake --build build` 无 error/warning；13 个测试全绿；启动日志 0 行；截图确认播放列表页顶部无标题栏（列表直接从页面顶端开始）、播放队列页标题与「最近播放」齐平、左栏「播放列表」行右侧出现「+」。
  总览 42/41/30 → **43/41/30**（新增 T-H25，共 114 条）。

- [x] **T-H26 播放队列标题行高真正对齐；播放列表页删掉重复的播放列表选择列表**（2026-12-03，🧑 你提的两条）
  **① 标题行高仍差 6 px，这次找到真正原因**：T-H25 把 `Layout.preferredHeight` 设成 38 之后，播放队列页的分隔线实测仍在顶部下 44 px 处（`D:/Existent/DSH_TOOL/col.ps1` 扫同一列亮像素：队列页 `y=146`、最近播放页 `y=134`，DPI 2× 即差 6 逻辑 px）。`RowLayout` 从 `Layout.preferredHeight` 拿到 38，但它**不能比最高的子项更矮**，而 Material `ToolButton` 的隐式高度约 44。`RecentPlays` 能保持 38 是因为那里的列表/日历按钮都显式 `implicitHeight: 26`。修法：`QueuePanel.qml` 的「完成」「清空」「×」三个 `ToolButton` 各加 `implicitHeight: 26` + `leftPadding: 6` + `rightPadding: 6`。重建后实测分隔线 `y=134–135`，与 `RecentPlays` 逐像素一致。**教训：`Layout.preferredHeight` 只是"首选"，任何更高的子项都会把它顶上去；要让一行真的固定高度，得把子项的高度也钉住。**
  **② 删掉播放列表页顶部的选择列表**：`PlaylistPanel.qml` 里那块 `ListView{ id: playlistList }`（`Layout.preferredHeight: Math.max(90, Math.min(180, panel.height * 0.32))`，最高 180 px）重复左栏已经列出的播放列表，为说一句已经说过的话花掉四分之一页。删除后页面只剩「当前列表名标题 + 分隔线 + 条目」。
  **连带影响与处理**：那块列表的行上挂着「重命名」「删除」右键菜单，删列表等于删掉这两个操作的唯一入口，所以菜单**跟着搬到左栏**——`LibraryNav.qml` 的播放列表行 `MouseArea` 改 `acceptedButtons: Qt.LeftButton | Qt.RightButton`，右键 `playlistRowMenu.popup()`，菜单两项发 `nav.renamePlaylistRequested(index, name)` / `nav.deletePlaylistRequested(index, name)`；`Main.qml` 转发到 `PlaylistPanel.openRenameDialog(index, name)` / `openDeleteDialog(index, name)`（对话框仍在本文件，`nameDialog` 与 `confirmDialog` 复用）。菜单必须贴着它作用的行，而不是贴在右边的页面上。
  原来的「列表名」`Label`（`font.weight: Font.DemiBold`）改造成与 `RecentPlays`/`StatsPage` 工具条同几何的标题栏：`RowLayout{ Layout.fillWidth: true; Layout.preferredHeight: 38; Layout.leftMargin/rightMargin: 12; spacing: Theme.spacingMd }` + `Text{ color: Theme.colorTextHeading; font.pixelSize: Theme.fontSubtitle; font.weight: Theme.fontWeightHeading; elide: Text.ElideRight }` + 弹性 `Item`（留着以后加按钮）。
  同时删掉因此变成未使用的 `readonly property var listModel`（`playlists.playlists` 只有左栏还读）。
  **验证**：`cmake --build build` 无 error/warning；13 个测试全绿（`mp3_playback_test` = `4 checks, 0 failures`）；启动日志 0 行；`col.ps1` 扫 `pl_new.png` 得分隔线 `y=134–135`，与 `vr1.png`（最近播放）一致；截图 `pl_new.png` 确认播放列表页顶部只有「0」（未命名列表）一行标题、下方直接是条目。
  总览 43/41/30 → **44/41/30**（新增 T-H26，共 115 条）。

- [x] **T-H27 分组浏览改造：艺术家去掉专辑层、艺术家专辑改平铺、右键菜单、搜索、展开后保持滚动位置**（2026-12-04，🧑 你提的三条）
  **① 艺术家视图去掉专辑层。** 原来是「艺术家 → 专辑 → 曲目」三级，但中间那层几乎总只有一行，代价却是多一次点击才够得着一首歌。现在展开艺术家直接列出其全部曲目，**专辑名改成曲目行右侧的一列**——信息还在屏幕上，只是不再收一次费。数据来自新加的 `LibraryController::artistTracks(artistId)`（`TrackFilter::Artist`，`limit: 5000`，按专辑 → `disc_no` → `track_no` → 标题排）。
  **②「艺术家专辑」改成平铺。** 它原来的顶层行是一行一个（专辑，演奏艺术家）对，但显示上只写专辑名，和「专辑」视图看不出区别。现在显示成 `艺术家 · 专辑`，中间那个点就是重点：这是某位艺术家手里的某张专辑。顶层行不展开成子行，展开直接是曲目。
  **③ 三个视图共有的三个问题**：
  - **展开后跳回顶部**：`rebuild()` 整表替换 `tree.entries`，`ListView` 的 model 换了新数组，视口归零。修法：赋值前存 `treeList.contentY`，赋值后 `Qt.callLater` 恢复。
  - **右键曲目没有菜单**：树行原来只有 `acceptedButtons: Qt.LeftButton`。现在改成 `Qt.LeftButton | Qt.RightButton`，右键弹与曲目表同样的四项（播放 / 添加到播放队列 / 添加到播放列表 / 从曲库删除）。菜单**只有一份、挂在根节点**上，不给每个 delegate 都建 `Menu`——delegate 会被回收复用，`Menu` 是这个文件里最贵的子树。树的曲目不在 `trackModel` 里，所以删除走新加的 `LibraryController::deleteTrackIds(QVariantList)`（按 id，不按行下标），`deleteTracks()` 与它共用一个 `removeTracksById()` 尾巴。
  - **没有搜索**：工具条右侧加 `TextField`，**只过滤顶层行**（艺术家名、专辑名、`艺术家 · 专辑` 两半都匹配），不搜歌名。理由：树里的曲目是「因为你要这个艺术家才出现的」，按歌名筛的话，一个都不匹配的艺术家底下会冒出一首孤零零的歌，比搜不到更让人困惑。过滤在内存里做，不打数据库，所以不需要防抖。
  **core 侧配套**：`LibraryGroup` 加 `detail_id`（`ArtistAlbum` 分支取 `COALESCE(t.primary_artist_id, 0)`，其余四个分支取常量 0），`load_groups()` 的 SQL 从 4 列变 5 列；新增 `enum class TrackFilter::AlbumArtist = 7`（`AND t.album_id = ? AND COALESCE(t.primary_artist_id, 0) = ?`）——**只用专辑 id 会把合辑里每个合作者的曲目都算到一个人头上**；`albumTracks()` 签名改为 `(albumId, artistId)`，`artistId > 0` 时走 `AlbumArtist`；`browseGroups()` 输出多一个 `detailId`。
  **QML 侧重写**：`GroupTree.qml` 从 364 行重写为约 480 行，`entries` 只剩 `type: 0`（顶层行）与 `type: 2`（曲目）两种，`depth` 只有 0/1，`expandedArtists`/`expandedAlbums` 合成一个 `expandedRows`，键是 `rowKey()`（艺术家 `a<id>`、专辑 `b<id>`、组合 `p<albumId>:<artistId>`），`albumCache` 改名 `trackCache`。
  **验证**：编译无 error/warning；13 个测试全绿；启动日志 0 行；截图确认艺术家视图两层（`阿南亮子` 展开后直接是 `Utakata`/`Refrain`，右侧显示 `Eternal Light`）、艺术家专辑视图平铺成 `221小伙伴 · 遥远的你`、展开后是该组合的曲目。
  总览 44/41/30 → **45/41/30**（新增 T-H27，共 116 条）。

- [x] **T-H28 分组树改用 ListModel 增量插入，消除展开时的闪烁**（2026-12-04，🧑 你验证后反馈）
  你确认「展开后不再跳回顶部、右键菜单与搜索都正常」，但补充**展开时仍会闪一下**。根因：T-H27 的做法是整表替换 `tree.entries` 数组并恢复 `contentY`——位置还原了，但数组一换 `ListView` 就把所有 delegate 销毁重建，还原位置之前已经画出去一帧空白。
  修法：行改存 `ListModel`（`rowModel`），`toggleRow()` 展开时 `rowModel.insert()` 那几行、收起时 `rowModel.remove()` 那几行，屏幕上已有的 delegate 一个都不动；整表变化的场合（换分类、扫描完、搜索改变行集合）才走 `rebuildAll()`。
  **两个必须记住的约束**：①`ListModel` 的 role 集合由第一次 `append` 定死，之后每行必须带齐同一组 role，否则报错而不是取默认值——所以行对象统一由 `rowObject()` 构造；②role 不能叫 `id`，与 QML 的 id 属性冲突，曲目 id 的 role 改叫 `trackId`，delegate 里 `required property` 逐个声明 role 而不是读 `modelData`（`ListModel` 的 delegate 没有 `modelData`，且 required 属性也更快）。
  **验证**：编译无 error/warning；13 个测试全绿；启动日志 0 行；临时程序化展开验证 insert 路径渲染正确后已移除插桩。**闪烁是否消失需要你点一下确认。**
  总览 45/41/30 → **46/41/30**（新增 T-H28，共 117 条）。

- [x] **T-H29 图标：一律从 Material Symbols 取，不引入图标库**（2026-12-04 定案，🧑 你问的方向）
  **规则**：需要哪个图标就 vendor 哪个字形，不引入任何图标库依赖。三条理由：①`material-icons-core` 只有 46 个图标，**没有 pause / album / library**，播放页第一屏就撞墙；②`material-icons-extended` 为三个字形多几 MB（同 [DEPENDENCIES.md](DEPENDENCIES.md) §2 第 3 问）；③图标库的更新节奏和设计规范不同步，是长期负债。现在手写的 3 个 `ImageVector` 在 `apps/android/app/src/main/java/com/musicplayer3/ui/Glyphs.kt`，路径就是 Material Icons 官方路径。
  **为什么是 Material Symbols 而不是 Lucide / Phosphor**：它们与 M3 不是同一套几何——前者是描边风格、独立设计语言，混进 M3 界面里像贴上去的。图标要"看起来是系统的一部分"，几何必须同源。
  **重新评估阈值**：需要 20 个以上图标时再看引入一个库是否划算（那时省下的是手工路径，不是体积）。
  总览 55/41/30 → 56/41/30（新增 T-H29，共 127 条）。

- [x] **T-H30 UI 文档拆成 WindowsUI.md 与 AndroidUI.md**（2026-12-04，🧑 你指出「和 Android 端完全不能兼容」）
  你指出原 `docs/UI.md` 是照着 Windows 端写的，Android 端没法照它做。**这不是措辞问题而是结构问题**：两端信息架构相同（[ARCHITECTURE.md](ARCHITECTURE.md) §9 ②）、容器不同（左侧常驻侧栏 vs 底部四入口），把两套布局塞进一份文档，每一段都得先声明"这是哪一端"，读的人还要自己筛。
  现在 `docs/WindowsUI.md` 只管桌面（草图、左栏三段分工、曲目表列宽与右键菜单、分组浏览、空状态），`docs/AndroidUI.md` 只管手机（文件划分、四入口、迷你播放器、播放页按纵横比两套布局、封面圆角用 `MaterialTheme.shapes.extraLarge` 而不是 `Theme.radiusArtwork` 的 18 px——18 是桌面 96 px 缩略图的测量值，同数字放在 300 dp 正方形上几乎看不出圆角）。两份文档互相链接，**共同的上位规则（设计语言、导航、动态取色）仍只在 ARCHITECTURE §9 一处**，不复制——复制出来的第二份迟早和第一份不一致。
  同步改过的引用：`README.md` 文档表、本文件原来的 `docs/UI.md` 链接、以及 `core/include/mp3/library.h:110,119`、`core/src/library.cpp:227`、`apps/windows/library_controller.h:326,333` 五处 C++ 注释。
  总览 56/41/30 → 57/41/30（新增 T-H30，共 128 条）。

- [x] **T-H31 评分改成 ❤、Android 主界面按手写草图重写**（2026-12-05，🧑 你给的草图与两条决策）
  **Windows**：评分字形 `★/☆` → `❤/♡`，分类与列头「星级」→「评分」。**选 `❤`(U+2764) 而不是 `♥`(U+2665) 是实测**：11 px 下 `❤` 宽 11.0 px、`♡` 宽 7.3 px，五颗共 61 px 正好放进 62 px 的最小列宽；`♥` 只有 6.5 px，五颗挤成一条线。两者都单色（可被 `color` 染色）、都来自 Microsoft YaHei UI，字体族数不变（217 → 217），不触发 `U+266F` 那次字体扫描灾难。顺带修了悬停命中没算单元格 `leftMargin` 导致第 5 颗热区偏移。
  **Android 主界面**：`ui/HomeScreen.kt`（约 560 行）取代旧 `PlaybackScreen.kt`（后者只留 `formatClock()`，改名 `ui/Format.kt`）。封面 `weight(1f)`、曲名、❤ 评分行、四个次按钮（各带下拉菜单）、走带、进度条、时间行（已播放 / `当前 / 总数` / 时长）。**❤ 未评分只显示一颗空心，向右拖拽按手指落点算分**（拖过第 5 颗仍算 5，拖到最左算 1 而不是 0，再点同值清零）；用单手势覆盖整行而不是五个可点区域——五个 20 dp 目标在 4.7 寸屏上互相抢点击，而拖拽本身是连续动作。**❤ 真的写库**（`nativeLibrarySetRating` → `LibraryStore::set_track_rating`），实测拖出 4 颗后 `track_ratings` 里 `rating=4`，主界面与曲库页共用同一份数据。
  **导航重构**：`destination` 类型改为 `Destination?`，**`null` 就是主页**——主页是「你在的地方」不是「你去的地方」，列进底栏会让底栏一启动就有亮着的选中项、返回键的含义也会变成「回第一个 tab」。`BackHandler(enabled = destination != null) { destination = null }`；底栏五项（曲库/播放列表/均衡器/播放历史/设置）**永远没有选中态**。删掉「搜索」入口，搜索框进 `LibraryScreen` 的标题行（与桌面一致：搜索只作用于曲目表，不是并列入口）。五个新图标（上一首/下一首/随机/列表/均衡器/历史/定时/心形）手写进 `Glyphs.kt`——实测解包 `material-icons-core-release-api.jar`，它只有 49 个图标，没有 QueueMusic/Equalizer/History/SkipNext。
  **能力补齐**：①`CorePlayer` 加 `handleSetRepeatMode`/`handleSetShuffleModeEnabled` + `getState()` 的 `setRepeatMode`/`setShuffleModeEnabled` + `AVAILABLE_COMMANDS` 四项，并在 `tick()` 判到 `STATE_ENDED` 时按 repeat/shuffle 自动推进下一首（**此前队列形同虚设**：播完就停，不会自动下一首）；**shuffle 自己在 `handleSeek` 里改索引，不交给 Media3 的 `ShuffleOrder`**——实测 `SimpleBasePlayer$PlaylistTimeline.getNextWindowIndex` 全部委托给 `Timeline` 默认实现，这个时间线不感知 shuffle，next/previous 永远顺序。②`PlaybackViewModel`/`PlaybackConnection` 队列化：`playQueue(tracks, startIndex)` + `playNext()`/`playPrevious()`/`cycleRepeatMode()`/`toggleShuffle()`，点曲目行 = 从这首开始并继续（此前 `openUri` 只播单曲）。③`LibraryViewModel` 加搜索词 + 150 ms 防抖 + `setRatingById`（主页只知道 session 带来的 trackId，不持有 `LibraryTrack` 值）。
  **一个必须记下的 bug**：`PlaybackViewModel` 的状态采集器原来整体 `_state.value = latest.copy(...)`，每次 20 Hz 位置 tick 都会把刚按的 ❤ 冲回旧值；改为 `_state.update { current -> latest.copy(rating = if (latest.trackId == current.trackId) current.rating else latest.rating, ...) }`。
  **手势**挂在封面上而不是全屏：屏上还有进度条，横向拖必须能区分「拖进度」与「切歌」。下滑队列/上滑歌词阈值 64 dp，左滑下一首/右滑上一首阈值 96 dp（横向有竞争者所以更大）。队列页与歌词页还没建，两个手势暂时跳「曲库」。
  **睡眠定时归 ViewModel 不归 service**：它是「这次聆听」的承诺，显示倒计时的屏就是做承诺的屏；到点只 `pause()` 不 `stop()`，好让通知栏播放键仍可用。用协程 `delay(1000)` 递减而不是墙钟 deadline——doze 后墙钟比较会在手机唤醒的瞬间触发，把用户正在听的音乐暂停。
  **验证**：`gradle :app:assembleDebug` 成功、装机后主页/曲库页/队列播放/❤ 拖拽全部截图确认；logcat 无 FATAL。真机 1080×2400 坐标：底栏「曲库」≈(100,2280)、曲目第 3 行 ≈(300,540)、迷你条 ≈(300,2090)、❤ 行 y≈1460。
  文档同步：`docs/AndroidUI.md` 重写（主页与五入口、主界面、手势三节，文件划分表更新）、`docs/WindowsUI.md`（评分列与 ❤ 理由）、本文件 T-H20 的「星级」措辞。
  总览 59/41/28 → **60/41/28**（新增 T-H31，共 130 条）。

- [ ] 📐 **T-H32 Android 下一版界面：照参考图逐像素复刻**（2026-12-06，🧑 你调试时量出的规格）
  你在调试期间把五张参考截图逐像素量了一遍，写成 `docs/AndroidUI-1.md`（453 行），并明确「需要跟踪，我们之后要参考这份文件写UI」。**这份文档是施工图，代码还没写**——现在手机上跑的还是 T-H31 那套 M3 紫色 + 五入口 + 主页即播放页。
  **与现有实现的三处根本差异**（不是换配色，是换结构）：①**底栏四个入口**（媒体库/均衡器/搜索/更多）而不是五个，正在播放页**由迷你条点开**、`BackHandler` 关掉，不是启动即主页；②**暖棕桃色**（`BrownBackground #6A3B03` / `Peach #FDB875` / `BrownStrip #4B2800`），`MusicPlayerTheme` 只有一个 `darkColorScheme`、无浅色镜像、无种子色、动态取色关闭；③**心形点击循环** `rating = (rating + 1) % 6`（0→1→…→5→0），不是 T-H31 的拖拽打分。
  **量出来的关键数字**：参考分辨率 1080×2400、density 454 dpi → **2.8375 px/dp**，屏幕逻辑尺寸 380.6×845.8 dp；`sp ≈ 字墨高度(px) / 2.8375 / 0.72`；底栏高 58 dp、图标 26 dp、四等分每格 95.2 dp；走带上一首/下一首 54 dp 圆、播放键 **90 dp 圆角方形（半径 27 dp ≈ 边长 30%）**；封面全宽减 24 两侧、`aspectRatio(1f)`、圆角 14 dp。
  **两条硬约束**：①**系统字号缩放钉死为 1.0**（`CompositionLocalProvider(LocalDensity provides Density(density, fontScale = 1f))`）——每个位置都是固定像素，跟随系统字号会把 28 sp 标题撑到行外，代价是辅助功能字号对本 App 无效；②**波形条不做**（参考图底部那排竖条），按你要求留空。
  **还没接引擎的部分**（文档 §11 列全）：均衡器十个频段、增益/音调/压限、平衡/扩展立体声、变速/单声道、混响六参数、低音/高音——`core/` 里根本没有 DSP 实现，不是没接线。另有两条数据层缺口：`nativeLibraryTracks` 把 `TrackQuery.filter` 写死 `All`、`sort` 写死 `Title`，所以「最高评分/最近添加」这类排序 Kotlin 侧不可达；`LibraryStore::load_groups` 有 C++ 实现但没 JNI 绑定，所以「艺术家专辑」打不开。
  **参考图不入库**：`.gitignore` 的 `参考图*/` 挡着（别人的 App 截图，不入 GPL 仓库），`AndroidUI-1.md` 开头已写明「这五张不在仓库里，本文记的是量出来的数字，没有图也能照着写代码」。
  总览 60/41/28 → **60/41/29**（新增 T-H32，共 131 条）。

---

## I. 明确不做

完整的"不做清单"在 [ROADMAP.md](ROADMAP.md) 的「明确不做」一节，**以那里为准**，避免两处各写一份以后打架。这里只记一条与本文件直接相关的：

| 不做 | 为什么 |
| --- | --- |
| 歌曲文件本体同步 | 用户的音乐库动辄几十 GB，同步文件是网盘的事，不是播放器的职责。同步的是"哪个列表里有哪首歌"，不是歌本身 |

---

## 未定

**已经有结论的先写进上面的条目，这里只放确实还没定的。**

- **`.dff`（DSDIFF）格式适配。** 2026-11-29 从 `core/src/decoder.cpp` 的扩展名列表里去掉（FFmpeg 9.1 没有 DSDIFF 解复用器，只有 `.dsf`，`libavformat/allformats.c` 里只有 `ff_dsf_demuxer`）。要支持需要自己写解复用器（DSDIFF 结构简单：`FRM8` 容器 + `DSD ` 块 + `PROP`/`SND ` 块，音频是 1-bit DSD 字节流）或找一个第三方实现，再把 `dsd_*` 解码器接上。`.dsf` 目前可用，所以缺的只是 DSDIFF 这一个容器。
- **Android 端「扫描方式」的第二个实现：SAF 树枚举。** 当前唯一实现是目录遍历（`opendir`/`stat`），实测在 `READ_MEDIA_AUDIO` 下对 `/storage/emulated/0` 完全可用（ARCHITECTURE §7）。但有两类场景它覆盖不到：①用户把音乐放在 `Android/data/` 之外的**其它 App 私有目录**、或放在 SD 卡上而系统按存储卷隔离；②用户明确不想授予「所有音频文件」权限，只想给一个目录。这两类都需要 `ACTION_OPEN_DOCUMENT_TREE` + `DocumentFile` 树枚举，代价是拿不到 `stat` 时间戳（只有 `lastModified`，且可能为 0）→ 增量判据要退化成「每次读头尾算指纹」。**决定：现在不做，但设置项「扫描方式」预留**（`library.scan_method`，`device` 作用域，取值 `direct` / `saf`，默认 `direct`，UI 里先只显示当前值不可切换）。触发条件：有用户报告「我的音乐在 SAF 能选到、但曲库扫不到」。

- **休眠后内存从 130 MB 降到 90 MB 是怎么回事。** 2026-11-27 实测报告：电脑休眠再唤醒后，进程内存先是约 130 MB，随后降到 90 MB。没查。休眠会触发 Windows 的内存压缩与工作集修剪，也可能只是场景图/纹理重建后没再收缩回去，两种情况对用户的影响完全不同（前者正常，后者是浪费），目前没有数据能区分。原计划的测法：让用户真机休眠一次，我在前后各采样私有工作集。

---

## 优先级建议

按"用户能感知到的价值 ÷ 实现成本"排：

| 优先级 | 项 | 理由 |
| --- | --- | --- |
| 高 | T-D03 播放次数阈值 | 数据已经都在，只是加一个设置项和一条查询 |
| 高 | T-E04 导出导入备份 | 是 WebDAV 同步的前置验证，也防止用户数据丢失 |
| 高 | T-D05 历史保留时长 | 实现成本低，和阈值一起做 |
| 中 | T-F 智能播放列表 | 依赖曲库成熟，曲库太小时感受不到价值 |
| 中 | T-G 歌词 | 依赖解码器和 UI 都稳定 |
| 低 | T-E12 WebDAV 同步 | 复杂度最高，要两端都稳定后才有意义 |

前提：**先有能用的播放功能和像样的曲库管理**。上面全部建立在"能正常听歌、曲库信息准确"之上。

---

## 变更记录

| 日期 | 变更 |
| --- | --- |
| 2026-11-22 | 初版（原「功能备忘录」改写为待办清单）。收录 5 条你的想法：播放次数阈值、增量备份按时间戳、历史保留时长、`.lrc` 编码探测、星级评分同步 |
| 2026-11-22 | 实测补充三项结论：阈值可追溯生效；清理历史后阈值需直方图汇总才不失效；同步数据量每年约 5 MiB、每日增量不到 2 KiB |
| 2026-11-22 | **按你的决定改掉三处**：①播放次数阈值改为**写入时冻结**、默认 50%，不再追溯重算（T-D03），顺带消掉了 T-D05 的直方图需求；②冲突按 `uid` 判、给覆盖/不覆盖/增量融合三选项（该方案次日被条目墓碑取代，见下一条）；③`.lrc` 五级编码探测顺序确认（T-G04）。播放历史默认永久保留 |
| 2026-11-23 | **条目墓碑取代三选一**：`playlist_items` 改为逐条同步的实体（T-E02），加条目墓碑与同步结果浮窗（T-E07）。`deleted_at` 让合并变成确定性操作，三选项方案作废（T-E06 已重写）。新增「清除所有播放列表的墓碑」设置＋二次确认（T-E10）、墓碑自动回收（T-E11） |
| 2026-11-23 | **修掉一个我自己写出来的同步 bug**：把墓碑写成"本机有墓碑就保留"会让删除变成单向棘轮，用户重新加回的歌传不到另一台（实测 `B` 丢失）。改为纯 last-write-wins，`deleted_at` 只当普通列。排序键从连续 `position` 改为稀疏 `order_key`：300 首列表中间插入一首，改动行数 298 → 1 |
| 2026-11-23 | **同步提示分级 + 同步日志**：无变化时也给 Toast「同步完成，无变化」（T-E08）；失败改持久横幅而非 Toast；后台自动同步无变化时静默。设置页新增上次同步的分项报告（T-E09，`sync_runs` + `sync_run_items` 两表）。不做常驻状态条 |
| 2026-11-23 | **曲库扫描策略定案**。①同一个音频文件可能存在于多个目录，路径从 `tracks` 移到新表 `track_files`，一条曲目对应 N 个文件（T-C03）；文件丢失用 `tracks.has_local_file = 0` 表达。②指纹改为**先剥 ID3v2/APEv2/ID3v1 标签再取哈希**，原先的写法写个标签就让同一首歌变成两首（T-C07）。③扫描时机为设置页手动按钮 + 「启动时扫描变更」开关（默认开、延迟 30 秒），不做文件系统监听（T-C04）。④实测：10 万文件纯 `stat` 3.0 秒、全量写库 506 ms、40MB 文件头尾哈希比全量快 49 倍 |
| 2026-11-23 | **曲库移出同步范围**（T-E14）。只同步设置、播放列表、播放历史、星级评分、听歌汇总。四条连带改动：①`artists`/`albums`/`tracks`/`track_files` 去掉 `uid` 与全部同步字段，退化为本机扫描缓存，`deleted_at` 一并删除（用户删歌＝物理删除）；②`play_history.track_uid` → `track_fingerprint`，新增 `work_key` 列；③`rating` 从 `tracks` 搬到独立表 `track_ratings`（键 `fingerprint`，0 表示未评分）；④`playlist_items.ref_uid` 删除，只留 `ref_fingerprint`。**"省流量"不是理由**——实测曲库 10000 首 gzip 0.79 MiB，而播放历史一年 gzip 1.12 MiB 更大；真正理由是文件位置无法同步、两端扫描互相覆盖、删除语义崩坏 |
| 2026-11-23 | **新增 `work_key` 统计聚合键**（T-C10）：`归一化(艺术家) + 归一化(标题)`，不带专辑、不剥括号，跨编码版本合并。实测「文件名（不含扩展名）」做标识会大面积碰撞（17 个文件 8 个 basename、5 个冲突，`01` 被 4 个共享），且只能救 1/6 的换版本场景。无标题标签 → **归为「未识别」**（`stats_key` 退回 `fingerprint`、`identified = 0`，计入总量不进排行榜）；碰撞不处理 |
| 2026-11-23 | **听歌汇总改用 `play_stats`**（T-D11）：主键 `(stats_key, device_id)`，每台设备只写自己那行，两台永不撞行、无需冲突处理。原先"一首歌一行存总计数 + LWW"实测会算错（PC 5 次 + 手机 3 次得 3，应为 8）。同时按你的要求删掉「听的时间最长」条目，「听的次数最多」做成列表、0 次不参与 |
| 2026-11-23 | **低精度文件系统定案**（T-C05）：不探测文件系统类型，一律按最坏 2 秒；每文件存 `fp_verified_at` 做 racy 保护，条件带 `mtime <= 本次扫描时刻` 守卫（少了它未来 mtime 的文件会无限重算）。实测 20000 首误判 0 首、批量导入 300 首多算 0.15 秒 |
| 2026-11-23 | **清掉 6 处「待定」**：不做「只统计本机」开关（T-D06）；时区按设备当前本地时区、用 `local_day()` 自定义函数而非固定偏移（T-D10，实测固定偏移在夏令时切换日会把凌晨记录算到前一天）；清除墓碑加安全水位、单设备时不设限（T-E10）；歌词做全屏页 + 桌面悬浮窗、不做侧栏（T-G06）；队列来源数据层记四种、视觉层只高亮 `play_next`（T-H02）；洗牌三层时机、切换列表不重洗（T-H03）。另：播放历史增加**日历视图**（T-D08），实测一个月 0.55 ms、一年 9.4 ms，不建预聚合表 |
| 2026-11-23 | **清掉最后 4 处「待定」**：①智能列表**不设结果上限**、全部显示，改为游标分页控制内存（T-F06，实测 20 万首全命中 18.3 MiB / 176 ms，只取 id 3.1 MiB / 45 ms）；②`counted` 冻结只在**设置项描述**里说明「更改阈值不会改变以前的计数」，统计页面不加文字（T-D03）；③同步日志定为保留最近 20 次（T-E09）；④**不做**浮窗的「这次都这样」，也不做列表级同步开关，保持逐条勾选 + 写墓碑（T-E07） |
| 2026-11-24 | **曲目表的三个键定案**（T-C01）：`id`（行身份）保留，`fingerprint`（内容身份）与 `work_key`（统计口径）都不能替代它——实测拿 `fingerprint` 当主键速度无差但库体积 +26.7%（10 万首约 +12 MiB），拿 `work_key` 当主键会在 5 万首里丢掉 4880 首。新增 `primary_artist_id` 冗余列（省两跳 JOIN，每页 2.4–3.0 ms；同时是 `work_key` 艺术家部分的稳定来源）。去掉 `raw_title`/`raw_artist`/`raw_album`（可重建缓存，5 万首 +1.74 MiB 不值） |
| 2026-11-24 | **新增「编辑曲目标签」**（T-C11）：写回文件本身、一次只改一个文件；指纹不变所以 `id`、评分、播放列表引用全都不受影响；`work_key` 会变但**不处理**（不迁移汇总行、不加别名表）。另新增**汇总条目手动删除**（T-D08）：独立表 `stats_hidden` + 视图 `v_stats`，必须带 `restored_at` 边界且**先于 `play_stats` 合并**，否则删除无效或计数从 0 跳到 51 |
| 2026-11-24 | **纠正写标签的步骤**（T-C11）：原文写"写文件 → **重算指纹** → 更新库"是错的——指纹算的是音频区间，写标签不动音频，指纹不变。改为"写文件 → 更新库"，只更新 `file_size`/`file_mtime` 与 `fp_size`/`fp_mtime`/`fp_verified_at`（它们是扫描判据，不是指纹）。实测连做三次增量扫描：不更新 → 白读一次盘；更新 → 一次都不白读 |
| 2026-11-24 | **汇总删除的入口定为长按/右键 + 二次确认**（T-D08）：排行榜行上不挂常驻删除按钮；操作跨设备生效，误触无法靠撤销挽回，因此必须确认。同时**把 `origin` 四值写清楚**（T-H02）：`user`/`play_next`/`context`/`shuffle` 分别对应"用户显式排、下一首播放、系统按原序补、洗牌生成"，并补上 `user` 与 `context` 的界线（顺序是谁决定的）、`play_next` 为何要插进中间、`shuffle` 关掉随机后怎么回退 |
| 2026-11-24 | **排序键定案**（T-C08/T-C12）：删除 `artists.sort_name`（它在带变音符号时反而更差，`Björk` 被排到 B 区末尾），英文排序直接用 `name_norm`；中文排序改用自带 6763 字拼音表算出 `pinyin_key` 列，走覆盖索引 0.01 ms（自定义 collation 要 3.61 ms 且索引在未注册连接上会报错）。**必须逐字比较**——整串拼接会把 `李荣浩`/`林俊杰` 排反。多音字按第一读音固定。列现在进表结构，v0.3 才填值 |
| 2026-11-24 | **不用 HLC，也不用单调钳制**：HLC 只能治单机回跳和因果链次序，治不了离线并发与增量水位漏行，却要付 16 字节时间戳、失去可读性、合并逻辑改造三项代价。改用「`last_cursor` = 从对端见过的最大的 `updated_at`」——实测手机慢 1 天离线写 3 条：用本机同步时刻当水位漏 0/3，用对端见过的最大 `updated_at` 拉到 3/3。唯一漏洞（同机时钟回跳）靠设置页「强制全量同步」按钮补救，不需要代码 |
| 2026-11-24 | **智能列表推后到 v0.5+**（F 区整体）。设计保留：表结构里已有 `playlists.kind` + `smart_query`，且它是数据模型的测压点。同时定案两个原型里抓到的真问题：①时间算子必须 `within_days` 与 `before_days` 并存（`NOT before_days` 会因 `NULL` 三值逻辑把「从没听过」算进「最近听过」）；②`is_missing` 的反向映射必须集中一处并有单测（第一版写反，两个方向全颠倒） |
| 2026-11-25 | **输出模式扩成三档**（T-B15）：`Shared`/`Exclusive`/`BitPerfect`，分界线是"承诺什么"而非"谁更强"。`Exclusive` 不保证位精确；`BitPerfect` 协商失败必须报错、不许静默降级（否则用户以为在听直通而 OS 在重采样）。设置项 `audio.output_mode` 是 `device` 作用域 |
| 2026-11-25 | **采样率优先于 gapless**（T-B16）：不同采样率连播时每次重开流（方案 A）。跨采样率边界无法 gapless、无法交叉淡化，这是有意接受的代价。另新增 Android USB DAC 位精确直通档（T-B17），标记「遥遥无期」——`MIXER_BEHAVIOR_BIT_PERFECT` 是可选设备特性，绝大多数手机没有，实测连 YouTube Music/Apple Music/Tidal 都没在用 |
| 2026-11-25 | **Android 定为项目主线**。架构三层不分叉（Core 零平台假设、接口契约两端一致），App 层平台适配前移到 v0.4，构建与发布两套流水线。ROADMAP 里 Android 从 v0.5 提前到 v0.4，音质顺延为 v0.5，F 区智能列表顺延到 v0.5+。理由：Android 的坑全在平台集成层（SAF、前台服务、MediaSession），发现得越晚返工越贵 |
| 2026-11-25 | **UI 技术栈改为两端各用原生栈**（T-H01，方案 B）：Windows = Qt 6 Quick/QML，Android = Kotlin + Jetpack Compose + Material 3，Core 一份共用。改主意的原因是体积——Qt for Android 最小包 27 MB、常规 App 装完约 92 MB，Kotlin + Compose 只有 12–18 MB，**差 5–8 倍**；且 Android 媒体生态用 Media3 几乎白送、用 Qt 要自己写 Java 层。代价明确：维护两套 UI 的一致性，靠一份集中设计规格 + "功能边界两端一致"约束。ARCHITECTURE §9 重写，ROADMAP 相应调整 |
| 2026-11-25 | **Android UI 定为 Jetpack Compose + Material 3**（T-H13）。选 Compose 不选 XML View：状态驱动、与"数据层→UI 状态"契合、Material 3 是官方参考实现。硬约束：Android 15 起 targetSdk 35 强制 edge-to-edge，SafeArea 不可选。当时留的"两端设计语言"问题由 T-H16 当日定案 |
| 2026-11-25 | **新增 `docs/DEPENDENCIES.md`**（T-H14/T-H15）：定"不重复造轮子"的判断标准（用成熟方案做我不用重造的部分、自己写决定产品为什么存在的部分）、依赖清单与许可证矩阵、体积预算、引入新依赖的五步流程。两条易踩的坑：uchardet 是三许可**必须取 LGPL 分支而非 MPL-1.1**（后者与 GPL-3.0 不相容）；FFmpeg 必须自编译成音频专用版（2–3 MB vs 完整构建 134 MB），MSYS2 大包只能开发期用 |
| 2026-11-25 | **FFmpeg 构建策略**（T-H15）：大包与自编译是**两次构建二选一**，不能同进程混用（符号冲突），用 `MP3_FFMPEG_ROOT` 切换、major 版本必须对齐。开发期先装 MSYS2 大包，v0.1 出声后自编译做 A/B 比对；Android 交叉编译留到 v0.4 |
| 2026-11-25 | **视觉规格三条定案**（T-H16）：①统一设计语言——两端是同一个 App，Windows 用 Qt 的 Material 风格向同一份规格对齐而不用 Fluent，代价是有意接受"不太像 Windows 程序"；②导航手机用底部 `NavigationBar`、桌面用左侧常驻侧栏，信息架构相同容器不同；③动态取色（Material You）**默认关闭**、设置里可开（`ui.dynamic_color`，`device` 作用域），开启后只覆盖主色、强调色与语义色仍由我们控制。Android 15 起 edge-to-edge 强制，SafeArea 不可选 |
| 2026-11-25 | **为何不走"Windows 用 Fluent"**（T-H16 ① 补证）：查 Qt 6.12 文档确认 FluentWinUI3 风格（Qt 6.8 起）仍在开发中，`StackView`/`SplitView`/`Drawer`/`SwipeView`/`SwipeDelegate`/`TreeViewDelegate`/`Tumbler` 等明确未支持、会回落 Fusion；播放器必然用 `StackView` 与 `SplitView`，所以选 Fluent 等于做出一半 WinUI3 一半 Fusion 的拼接界面。同时补**两条对 Windows 的让步**：a) Windows 用 Material **Dense 变体**（密度按输入设备调，手机 48dp / 桌面 32dp 级）；b) **标题栏与窗口边框走原生**，不纳入视觉规格一致范围（属操作系统容器而非应用内视觉） |
| 2026-11-25 | **DSD 方案定案**：Windows 走 DoP、Android 只转 PCM，原生 DSD 不做（[DEPENDENCIES.md](DEPENDENCIES.md) 与本条同源）。DSD 用户群极小、文件极大，不值得为它开一个大坑 |
| 2026-11-26 | **v0.1「最小可听」实现完成**：工具链装上（MSYS2 的 FFmpeg 9.1 / Qt 6.12 / TagLib 2.3.2 / SQLite 3.54.1 / Ninja），CMake 首次真实 configure 通过（T-A06），FFmpeg 解码后端（T-B04）、miniaudio 输出后端（T-B05，共享/独占/位精确三档）、Core 层 `Player`（T-B18）、Qt Quick 最小界面（T-B19）全部落地。`ctest` 三套测试全绿，Windows 上真实出声，`underruns=0` |
| 2026-11-26 | **miniaudio 适配层补掉三处语义差距**：①它会在后端静默重采样，所以 `Shared`/`BitPerfect` 必须在 `ma_device_init` 之后比对 `internalSampleRate`/`internalChannels`/`internalFormat`，不一致就拆掉设备并报错；②`BitPerfect` 靠"采样率/格式/声道全传 0，让 miniaudio 挑设备原生几何"实现——这是唯一能做到零转换的方式（WASAPI 独占永远用设备原生采样率，请求的 44.1k 会被静默忽略，实测六种请求只有设备原生几何能做到 EXACT）；③`flush()` 无对应 API，用 `stop(); start()` 近似（WASAPI 的 `IAudioClient::Reset()` 本就会丢弃未播帧） |
| 2026-11-26 | **修掉两个自己写出来的真 bug**：①`Player::open()` 先起解码线程再预填充，导致两个线程同时读写同一个 `Decoder` → 段错误，拆成 `prefill()`/`fill_at_least()` 后修复；②FFmpeg 解码器用 `file->pts` 推播放位置，MP3 首帧 pts=1105（编码器延迟）让进度条一开始就跳，改为按解码帧数累加。另补 `drain_resampler()` —— 不冲洗重采样器时每个文件结尾少几毫秒（2.000 s 只出 95983/96000 帧） |
| 2026-11-26 | **走带控件与新测试**：音量（T-B20，`gain.h`/`gain.cpp` + `Player::volume/set_volume`，跨一个设备块线性渐变防咔哒；U8 静音是 128、s32 用 double 舍入、增益 1.0 时直接返回保持逐位一致）、播放队列（T-B21，`play_queue.h`/`play_queue.cpp`，洗牌一次生成顺序并保存）、上一首/下一首/随机/循环接入 `PlayerController`、记忆上次状态（T-B11）。新增测试 `core.gain`（31 项断言）、`core.queue`（52 项断言），`ctest` 从 4 套变 6 套全绿 |
| 2026-11-26 | **"播完"与"暂停"必须分开判**（T-B21 的实现细节）：`poll()` 先记 `was_playing`，核心回收 EOS 后只有"从 playing 变 not playing 且位置已到总时长 0.25 s 以内"才算播完；用户暂停时把 `awaiting_advance_` 置 false。少了这条，在结尾附近暂停就会被当成播完而自动跳下一首。探针第一版正是因为这个假象判成失败（当时循环设成了单曲） |
| 2026-11-26 | **底栏在 620 px 宽度下重排**：新增五个控件后最小窗口放不下，按固定优先级退让——先隐藏音量滑块（<900 px），再隐藏队列位置（<760 px），再隐藏采样率那行（<760 px），然后间距从 14 收到 10/6，最后才让进度条从 140 收到 90 px；标题列始终保底 130 px，因为"看不到在放哪首歌"比"少一个音量条"更糟。另两处：循环单曲的角标从居中改到右下角（居中会压在循环箭头上像一块污渍）、音量标签用「音量」两个字而不是喇叭字形（喇叭码位 U+1F507..U+1F50A 不在 `Segoe UI Symbol` 里，实测会回退到 `Segoe UI Emoji`，正是要靠显式字体族避免的 48 MB 回退） |
| 2026-11-26 | **解码结果与 ffmpeg 逐位一致**：把 `Player` 解出的裸 f32 与 `ffmpeg -f f32le` 输出比对，mp3 / AAC / Vorbis / FLAC 四种格式、含 22.05k→48k 与 96k→48k 重采样、含单声道上混，六组 `max_abs_diff=0.00000000`、`rms_diff=0.00000000`。这条比"能出声"更有价值：它说明重采样与声道映射实现是对的，不是恰好听起来对 |
| 2026-11-26 | **v0.2 起步：元数据读取完成**（T-B07）。读标题、艺术家、专辑艺术家、专辑、流派、年份、音轨号、碟号 + 采样率/声道/码率/时长，封面单独按需取（`read_cover()`）。四个实现要点：①**封面不做 `TrackMetadata` 的成员** —— 一张封面 18–42 KB，一万首会白占几百 MB，而几乎没人会看全部行的封面；②Windows 上 `TagLib::FileName` 是 class（内部 `const std::wstring`），`char*` 那支走 ANSI 码页，**UTF-8 路径必失败**（实测 `isNull()==1` + stderr `TagLib: Could not open file`），必须自己转 UTF-16；③`FileName` 既不可默认构造也不可赋值，只能让函数返回临时对象；④读标签实测 0.06–0.07 ms，所以在 GUI 线程同步读，不另开线程（开线程只换来生命周期问题） |
| 2026-11-26 | **单曲封面显示**（T-B08 的一部分，不打勾）：`CoverProvider` 是 `QQuickImageProvider`，解码时用 `QImageReader::setScaledSize` 让 JPEG 按 DCT 因子直接缩到 512 px，避免全解 36 MB。坑：`QImageReader` 没有 `QByteArray` 重载，而 `QByteArray` 能隐式转 `QString`，于是 `QImageReader reader(bytes)` 会静默选中**文件名**构造函数去打开一串二进制垃圾路径（报 `File not found`），必须用 `QBuffer` 包一层。T-B08 的本体（曲库网格缩略图缓存）仍未做 |
| 2026-11-26 | **界面显示真实标签与封面，并修掉一处布局裁剪**：主界面从"显示文件名"变成"封面 + 标题 + 艺术家 · 专辑"。原来的 220 px 固定封面方块 + 两行文字在**最小窗口（620×420）下会把专辑行挤出可视区、被底部播放条裁掉**，改为封面尺寸随可用高度在 120–220 之间收缩。另：`hasCover` 属性让 QML 在无封面时**不请求** image provider，否则每帧刷新都会打一条 `QML QQuickImage: Failed to get image from provider` 噪音 |
| 2026-11-27 | **修掉"音频被吃掉"的严重缺陷**（T-B22）：`FrameRing::write()` 是部分写语义，两处调用都忽略了返回值，环满时把没写进去的帧直接丢弃。MP3 解码粒度 1254 帧 vs 设备块 480 帧，不整除 → 环几乎总是接近满 → 这是常见路径而非边界。症状：10 s 文件 6.2 s 播完（丢 3.76 s），且 30 ms 周期相位断裂，听感是加速 + 破音。修法是加 carry 缓冲保留余量，并让 `poll()` 在 carry 未清空时不报 EOS。**单测全绿也没发现，因为没有测试量墙钟 vs 内容长度** —— 新增 `core.playback` 补上这个洞（1 秒文件播放时间比必须在 0.90–1.10，音量取 0.001 而非 0，否则走静音分支永远到不了 EOS） |
| 2026-11-27 | **修掉每次启动都报的 QML 错误**：`Main.qml` 的 `positionIsOnSomeScreen()` 读 `screen.availableGeometry`，但 QML 的 Screen 对象**根本没有这个属性**（实测 `availableGeometry: undefined`，`Object.keys` 里只有 `virtualX`/`virtualY`/`desktopAvailableWidth`/`desktopAvailableHeight`），于是每次启动打一条 `TypeError: Cannot read property 'x' of undefined`。改用 `virtualX + desktopAvailableWidth` 并在属性缺失时跳过该屏 |
| 2026-11-27 | **播放列表落地**（T-B23）：Core `PlaylistStore`（SQLite，表结构照 DATA_MODEL §2.7 建，v0.3 不用改表）+ App `PlaylistController`（两个 `QAbstractListModel`）+ `PlaylistPanel.qml` 侧栏。五个要点：①**路径放设备私有侧表** `playlist_item_sources`，不进参与同步的条目行（两机路径必然不同，进了同步行会被对端覆盖）；②稀疏 `order_key`（间隔 1024），移动是单次 UPDATE；③每次改动整体重查 SQLite，不做增量维护；④拖拽两步手势，松手才提交；⑤列表点一行用 `playWithQueue(paths, index)`，不把整个目录设成队列。另：窄窗（<760 px）侧栏改浮层并首次自动收起，因为底栏硬下限约 470 px，硬挤会把进度条推出右边界。`ctest` 8/8 |
| 2026-11-27 | **量了封面缩略图缓存的真实代价**（T-B08，仍不打勾）：500×500 封面的冷路径（取 PICTURE 128 µs + 缩到 128 589 µs）共 734 µs，读现成缩略图 168 µs，只差 4 倍、一百张 73 vs 17 ms 都够用；**但 3000×3000 JPEG 单张 4.3 ms、2000×2000 PNG 单张 34 ms**（PNG 没有 DCT 缩放，`setScaledSize` 完全帮不上忙，必须全解再缩），一百张就是 430 ms / 3.4 秒——这才是这条待办的理由。结论：v0.3 曲库网格落地时再做，缓存键用 `tracks.fingerprint` |
| 2026-11-27 | **设备变更改用系统广播**（T-B24，删掉心跳）：`core/src/backend/miniaudio/ma_output.cpp` 新增 `EndpointWatcher`（`IMMNotificationClient`），订阅 `OnDefaultDeviceChanged`/`OnDeviceStateChanged`/`OnDeviceRemoved`，只监听 `eRender`+`eConsole`（miniaudio 打开流的 role 恒为 `ma_eConsole`），并先与"当前实际绑定的端点 id"比对。Core 新增 `AudioOutput::can_detect_device_changes()` 与 `Player::can_detect_device_changes()`。**为什么必须自己监听**：miniaudio 的 `ma_device_stop__wasapi_nolock()` 直接 `return MA_SUCCESS` 不发 `stopped`，`ma_device_reroute__wasapi()` 失败时只打日志不发 `rerouted`，所以拔耳机对上层完全静默。**为什么删心跳**：心跳只能发现"帧数不动"，发现不了"设备换了但流还活着"（用户报的正是重插耳机后仍走扬声器），且调用方 1 ms 轮询时会误报把好设备拆掉 |
| 2026-11-27 | **修掉设备监听的并发缺陷**（T-B24 的一部分）：①`device_changed_` 是 `std::function`，会被 COM 工作线程、音频线程与 GUI 线程同时读写 —— `set_device_changed_callback()` 与两处调用点现在都经 `callback_mutex_` 复制后**释放锁再调用**（持锁调用会在回调重入时死锁）；②`EndpointWatcher::stop()` 里 `UnregisterEndpointNotificationCallback()` **不会等待已在执行的回调**，而该回调解引用 `this` —— 加 `callbacks_in_flight_` 计数并最多等 500 ms（卡死的 COM 线程不能挂住程序退出）。新增测试 `test_device_change_wiring()`：Null 后端不得谎称能检测、真设备装回调后静置 300 ms 必须零次触发、清空回调必须安全 |
| 2026-11-27 | **播放队列跨重启保留 + 侧栏队列页**（T-B25）：Core 新增 `PlayQueueStore`（存进同一个 `playlists.db`，单事务整体重写、当前曲按 uid 记），`PlayQueue` 条目带上 `QueueOrigin` 与显示缓存；App 新增 `QueueListModel` + `QueuePanel.qml`，侧栏改成「播放列表 / 播放队列」两页签，队列条目缺失文件时变灰不播，右键提供「下一首播放」与「添加到播放队列」。**四处真缺陷是这一轮修掉的**：①重启后队列有内容但中间写着「尚未打开文件」（`loadQueueFromStore()` 只恢复了队列没恢复标签）；②重启后封面是空方块（队列恢复跑在 `setCoverProvider()` 之前，新增 `metadata_path_` 让 provider 晚到时重读）；③空队列时提示文案被 `ListView` 挤到面板底部；④`make_queue_entry()` 用 `has_tags()` 做门，导致无标签的裸 WAV 时长永远是 0（音频属性来自容器头，与有没有标签无关）。另：**数据库目录可写性不能用 `QDir::mkpath()` 判断**——它对「已存在但不可写」的目录仍返回成功，而 SQLite 要在库旁边建 `-wal`/`-shm`，`app_storage.cpp` 改为真建临时文件再删。`ctest` 从 8 套变 9 套（新增 `core.queue_store`），另用无窗口探针跑 21 项断言验证 |
| 2026-11-27 | **移除「打开文件」按钮与拖放**：音频入口只剩侧栏一处。原来 `openFile()` 会把单个文件变成它所在文件夹的队列，界面上又有一个「打开文件」按钮和一个 `DropArea`，等于第二个看不见的「我在听什么」——用户从侧栏看队列、从按钮开文件，两边的队列语义会打架。命令行参数**保留**（开发与验证的最快入口，探针和截图脚本都依赖它），并在「未定」一节记下何时收窄或删除。播放列表自带的 `FileDialog` 不受影响，那是往列表里加歌，不是开文件 |
| 2026-11-28 | **字体引擎换成 FreeType**（T-B26）：队列到 1000 行时内存涨到 68 MB，逐项排除后定位到字体引擎而不是队列。DirectWrite 下控件遇到自己字体没有的字形时会扫描并注册整个字体目录——**一个 `U+266F` 就 +18 MB、+400 句柄、多注册 217 个字体族**，1 行和 1000 行代价一样。触发码位实测为 ♯/∀/罗马数字/emoji，`☆ △ π é` 不触发。改 FreeType 后 1000 行 68.7 → 48.0 MB、5000 行 69.2 → 52.0 MB、20000 行 80.1 → 63.7 MB，对照截图（含 emoji 与中文）无差异。落地在 `main.cpp` 的 `configure_font_engine()`，必须在 `QGuiApplication` 之前 `qputenv`。**留了切回 DirectWrite 的逃生口**：`MP3_FONT_ENGINE` 环境变量 > 已显式指定的 `QT_QPA_PLATFORM` > 设置键 `ui/font_engine` > 默认 freetype；设置界面暴露它记为 T-B27。试过更差的方案已回滚：单个 Label 指定族（其他控件仍扫描）、全局 `setFont().setFamilies()`（Material 各控件自己设 font，实测反而涨到 66.9 MB）、`Noto Sans SC`（有效但非所有 Windows 都有）。1240/1530/1810/2000 四宽度截图核对布局未变 |
| 2026-11-28 | **修掉队列 20000 行加载失败**：`PlayQueueStore::load()` 的 `ORDER BY q.position` 没有索引，SQLite 会建临时排序文件；临时目录不可用时整条查询失败，报的是误导性的 `unable to open database file`，队列直接变空且无任何提示。在 schema 里加 `CREATE INDEX IF NOT EXISTS idx_play_queue_position ON play_queue(position)`，修后 20000 行正常加载、工具栏计数显示「队列 20000」。教训：`ORDER BY` 无索引的临时文件依赖会伪装成"数据库打不开" |
| 2026-11-28 | **加歌改成从队列/列表多选添加，并按路径判重**（T-B23 补）：删掉「添加」按钮与 `FileDialog addDialog`，`addUrls()`/`expandUrl()`/`describe_file()` 一并删除，入口只剩队列页与播放列表页的右键「添加到播放列表」（`addQueueRows`/`addItemRows`，目标用 uid 寻址）。Core 新增 `PlaylistStore::add_items()` + `AddItemsResult{added, duplicate, no_path}`：先一次 SELECT 出全部现有路径进 `unordered_set`，逐条判重，整批单事务；结果拼成「已添加 N 条，跳过：已存在 N 条，N 条没有文件路径」，不静默跳过。**判重按路径不按指纹**（读指纹要读文件，而「同一首歌」在这里只意味着同一个文件）。**路径在控制器里归一化**：`appendItems()` 先 `QFileInfo::absoluteFilePath()`，否则相对路径与绝对路径会让同一文件进两次（实测出现过）。多选用 `selectedRows` + `lastClickedRow`，Ctrl 切换/Shift 范围，`onModelReset` 与 `onCurrentChanged` 时清空选区。`core/tests/playlist_test.cpp` 新增 `test_add_items_dedup()`（批内重复与已存在同一集合判定，故第二次全量重加报 duplicate=3）；无窗口探针 31 项断言全过，`ctest` 9/9 |
| 2026-11-28 | **曲库成为唯一的标签来源，加歌入口收敛到曲库**（新增 T-C13，设计已定、随 v0.3 曲库一起实现）：现在标签存两份——`playlist_items.ref_title/ref_artist/ref_album/ref_duration_ms` 与 `play_queue_sources.title/artist/album/duration_ms`，同一首歌在两处显示不一致（实测从队列拷进列表时专辑名丢失），改一次标签要改两处。改为列表与队列都不存标签，只登记 `track_id`，显示时读 `tracks`。配套九条规则：列表→列表用**复制**不用引用（被引用的列表没同步到本机时引用悬空）；队列↔列表互拷先回曲库取曲目再复制；登记找不到时**失败并提示「曲库无相应条目！」**；`ref_*` 保留作**同步兜底**（对端没有这条文件时显示歌名而非空白，曲库不同步见 T-E14）；指纹是跨设备重新登记的手段，但 `ref_fingerprint` 现在全是 NULL，要等 v0.3 扫描器。**`register_file()` 不再对"任何进入应用的文件"执行**，只在加入播放队列/播放列表时登记；建表按 DATA_MODEL §2.2–2.5 一次建全不建简化版；`play_queue_sources` 的四个标签列删除，v0.2 已建表需迁移。**命令行添加歌曲功能并入本条一并删除**（原先记在「未定」，入口收敛后这个例外没有存在理由）。总览 100 → 101 条 |
| 2026-11-28 | **DATA_MODEL 落实标签单一来源**：新增 §2.5.1（登记：一个文件如何变成一条曲目）、§2.7.1（标签只有一个来源：曲库）；`playlist_items.track_id` 与 `ref_*` 的定位写清（登记 vs 同步兜底）；`play_queue` 补 `uid` 列与 `play_queue_meta` 表（实现时补的、文档原先漏了），`play_queue_sources` 改为按条目 `uid` 外键关联；§9 已定表补六行、修掉与「删命令行打开」冲突的「曲库真源」行；§8 表清单补两张侧表与 `play_queue_meta`。校验：19/19 SQL 块在真实 SQLite 通过（22 表 20 索引）。 |
| 2026-11-28 | **按外部锐评改六处，四项定案**：①指纹公式改为"对已定位的音频区间取头尾 256 KiB"，加四种容器（MP3/FLAC/MP4/OGG）的区间定位表与其余 17 种退化说明，附封面改变指纹的实测（FLAC 加 650 KB 封面：按文件头尾 `2e09e0f106868177`，按音频区间 `56b23897fc56b5cb` 不变；M4A 同理）；②`revision` 从 7 张表全部删除（LWW 从不用它）；③`play_history.deleted_at` 删除，播放历史不支持跨设备删除，本机物理删；④`track_ratings.deleted_at` 删除，清除评分用 `rating = 0`；⑤`devices` 改为不同步（`last_sync_at`/`last_error` 是本机观测值，同步会互相覆盖），§7 墓碑水位补语义；⑥`playlist_item_sources` 的 CASCADE 措辞改准（软删期间保留，墓碑物理清理时才级联）。连带 §9 补五行、`deleted_at` 表述统一为"三张表有墓碑"（`playlists`/`playlist_items`/`settings`），TODOLIST 的 T-C04/T-C07/T-E01/T-E03/T-E05/T-E11 同步。19/19 SQL 通过。 |
| 2026-11-28 | **FFmpeg 自编译音频专用版落地**（T-H15 完成，新增 T-B28）：FFmpeg 9.1 自编译，4 个 DLL 合计 **2,067,548 B（2.07 MB）**，对比 MSYS2 完整版 26,026,766 B 减少 92%。配置见 [DEPENDENCIES.md](DEPENDENCIES.md) §6（`--disable-everything` + 15 个解复用器 + 11 类音频解码器 + 仅 `file` 协议 + `--disable-x86asm` 免装 nasm）。产物放 `third_party/ffmpeg-audio/win64/`（5.0 MB）。CMake 实现 `MP3_FFMPEG_ROOT` 切换（不设时走 pkg-config），设了就由根 CMakeLists 把 `bin/*.dll` 拷到构建产物目录。验证：`ctest` 9/9；用 `mp3::create_decoder()` 跑 11 种编码 15 个文件全部成功且帧数与完整版逐一相同；无损/整数格式逐位一致，有损格式差异在 ULP 级（约 -120 dB）。踩坑五条记进 T-H15（`--disable-postproc` 已不存在、必须 in-tree 构建、缺 diffutils、`TMPDIR` 要 Windows 路径、`make install` 接 `tail` 会 SIGPIPE 杀掉 make 导致头文件一个没装）。同时发现两个真问题：**①`.dff` 打不开**——FFmpeg 9.1 没有 DSDIFF 解复用器，T-B06 的 21 项扩展名里这一项是空头承诺；**②单个坏帧会中断整首播放**——`test_music/Bandari - Snowdreams.flac` 解完 12,940,146 帧后遇到尾部 33 字节残包报 `Invalid data found`，而 `ffmpeg -i ... -f null -` 对同一文件只当警告跳过（退出码 0、输出完整），我们的 `decode_some()` 把它当致命错误、`read_once_into_ring()` 直接置 `eof_`，结果是听到最后 0.1 秒突然中断。修复方案待讨论，记为 T-B28。总览 101 → 102 条 |
| 2026-11-29 | **T-B28 解码器容错落地**（方案 A：跳过坏包、不 flush、连续 32 次才判错）：改 `core/src/backend/ffmpeg/ffmpeg_decoder.cpp` 的 `decode_some()` 两处错误分支，新增 `kMaxConsecutiveDecodeErrors = 32` 与 `consecutive_errors_`（拿到帧即清零），`close()`/`seek()` 复位。**不调 `avcodec_flush_buffers()` 的理由是实测**：AAC 这类有跨帧重叠相加状态的编码，flush 后在接缝产生 2048 样本、最大差 0.129（约 -18 dBFS）的突变，是可听的咔嗒；FLAC/ALAC/TTA/WavPack 不受影响；ffmpeg CLI 自己也不 flush。**上限的理由**：半坏文件会产生几百次连续失败，无上限就空转并播出噪音，实测半坏 22 MB FLAC 在 18 块后报错。新增回归测试 `test_damaged_packet_does_not_end_track()`，fixture 内嵌在 `core/tests/test_flac.h`（1310 s / 100 Hz FLAC 剥 PADDING 后 1758 B、128 帧），改前会在第 24 帧停住。验证：真实坏文件现在解出全部 12,940,146 帧并正常结束，干净 FLAC/MP3 无回归，`ctest` 9/9。总览 30/42/30 → 31/41/30（102 条不变） |
| 2026-11-29 | **曲库核心落地，播放列表与播放队列接入曲库**（T-C13 完成前半，新增 T-C14）：新增 `core/include/mp3/library.h` + `core/src/library.cpp`（`LibraryStore`，建 `artists`/`albums`/`tracks`/`track_files`/`track_artists`/`tracks_search` 六张表），`register_file()` 两步——命中 `track_files.file_path` 直接返回、不读盘；否则算指纹 → 读标签 → 按需建 artists/albums → 插 tracks + `track_artists` + `tracks_search` → 插/更新 `track_files`，整段一个事务。schema 抽到 `core/src/library_schema.h`，三个 store 共用一个库文件、谁先开都跑同一段 SQL。播放列表：`playlist_items.track_id` 加 `REFERENCES tracks(id) ON DELETE SET NULL`，`list_items()` 改 `LEFT JOIN tracks/artists/albums` 读标签并以 `COALESCE(t.title, i.ref_title, '')` 退回 `ref_*` 兜底（LEFT 而非 INNER，保证本机没有这首时条目不消失）；`add_item` 无路径直接失败，`add_items` 先廉价过滤再逐个登记、失败计入新增的 `AddItemsResult::unregistered` 并跳过。**登记必须在调用方 `BEGIN IMMEDIATE` 之前**——library 是同一库文件的第二个连接，事务内登记会阻塞在自己的锁上直到 busy timeout。播放队列：`play_queue.track_id` 改为**可空** `ON DELETE SET NULL`（早期写的 `NOT NULL` + `CASCADE` 会让文件被移走的旧条目从队列里消失），`play_queue_sources` 只留 `(entry_uid, path)`，旧库走 `migrate()`（`PRAGMA foreign_keys` 不能在事务内改，所以关外键 → 建新表搬数据 → DROP + RENAME → 提交 → 恢复外键）；`load()` 对 `track_id` 为空的旧条目调 `register_file()` 重新登记并写回，新增 `describe()` 供调用方建条目（标签只从曲库来）。应用层：`make_queue_entry()` 不再自己 `read_metadata`，改走 `describe()`（store 没开时降级为无标签条目）；`queue_model.cpp` 的 `missing` 改为 `track_id == 0` 或 `!exists(path)`；`addQueueRows()` 只传路径；`main.cpp` 删掉命令行打开文件的整段解析与 `openInitialFile()`（T-C13 规则 9）。配套底层：`fs_util` 加 `file_stat()`（不打开文件拿 `(size, mtime_ms)`）、`text_normalize`（utf8proc NFC/NFKC/casefold + 20902 字拼音表 411 音节）、`sha256`（自带实现，让曲库能无 FFmpeg 编译）、`fingerprint`（容器感知音频区间 + 头尾 256 KiB；OGG 改为按 page 拼接 payload 的逻辑流取窗口，修掉了 page header 混进哈希的缺陷）。测试：新增 `core/tests/library_test.cpp`（9 组）、`text_test.cpp`（10 组，含 OGG 同音频不同 serial 同指纹），`playlist_test.cpp`/`play_queue_store_test.cpp` 改用真实 WAV fixture。`ctest` **11/11 通过**。总览 31/42/29 → 32/41/30（新增 T-C14，共 103 条） |
| 2026-11-29 | **音乐文件夹改成"树 + 三态勾选"，新增 T-C15/T-C16**：曲库的目录配置从 `settings` 里的字符串数组 `library.folders` 改成独立表 `library_folders(path PK, checked, added_at)`，**只存显式设置过的节点**，生效状态按最长前缀匹配算；勾选/取消一个节点时清空子树内的显式设置，所以"勾选父节点 → 深层全部跟着勾选"在数据上字面成立；允许父节点取消后子节点再单独勾选。`library.scan_subfolders` 设置项随之删除（被勾选取代），`library.scan_on_start` 保留但默认关。树节点不入库、展开时现读磁盘（**包括隐藏目录**），两端组件分别是 Qt `TreeView`+`CheckBox{tristate:true}` 与 Compose `LazyColumn`+`TriStateCheckbox`，都不引第三方树库。取消勾选一个目录 = 它下面的文件标成不在场（`present=0`、`has_local_file=0`、界面灰条），`tracks` 行不删。扫描算法第 1 步改为"按勾选树枚举、遇显式取消跳过整棵子树"。新增 **T-C15**（音乐文件夹设置页：目录树 + 三态勾选 + 手动扫描，本轮不写 UI 只记规格）与 **T-C16**（设置项「清空曲库」：删曲库六张表、保留 `library_folders` 与播放列表/队列条目、二次确认、`VACUUM`）。T-C14 从 6 条重写为 15 条。DATA_MODEL 新增 §2.8.1.1，§2.8.1/§2.8.2/§8/§9 同步。总览 103 → **105** 条 |
| 2026-11-29 | **只允许一个实例（T-B29）+ FFmpeg 默认用仓库内的自编译版**：新增 `apps/windows/single_instance.h/.cpp`，`mp3::claim_single_instance()` 在 `main()` 第一行、`QGuiApplication` 之前调用；命名互斥量 `Local\MusicPlayer3.SingleInstance`（`Local\` 限定登录会话，同机两个用户各一个实例）。**同天按四点意见重写**：主窗口位置改用共享内存 `Local\MusicPlayer3.MainWindow` 传（`{ pid, std::atomic<std::uint64_t> window }`，不再用 `EnumWindows` 按标题前缀猜窗口）；前台权改成让渡——第二实例先 `AllowSetForegroundWindow(pid)` 再 `SetEvent` 通知，第一实例专用线程收到后恢复并前置（不再靠 `AttachThreadInput`，也不忽略 `SetForegroundWindow` 返回值）；句柄改成正常关闭（静态 `GuardLifetime` 析构里 `join` 线程、`UnmapViewOfFile`、`CloseHandle`）——互斥量是内核对象，进程被强杀时内核自动关所有句柄，不会残留导致重启时 `ERROR_ALREADY_EXISTS`（已实测）；创建互斥量失败时放行（能启动比拒绝启动有用）。验证六项：正常第二启动、第一实例最小化时被恢复、第一实例启动 120 ms 内再启动、强杀后立即重启、连发两个第二实例、正常关窗后重启。构建侧：根 `CMakeLists.txt` 新增 `MP3_USE_SYSTEM_FFMPEG` 选项（默认 OFF），`third_party/ffmpeg-audio/win64/lib` 存在时**自动**把 `MP3_FFMPEG_ROOT` 指向它，所以默认配置就用自编译版、不用传参数；`MP3_USE_SYSTEM_FFMPEG=ON` 强制清空该变量回退 pkg-config。`core/CMakeLists.txt` 把 vendored 头目录标成 `SYSTEM`，否则第三方头里的 `-Wold-style-cast` 会污染编译输出。删除多余的 `build-audio/` 构建目录（29 MB），现在只有 `build/`。README 与 DEPENDENCIES §6.1 同步：FFmpeg 不需要单独安装、只有一条构建路径、程序只允许一个实例。总览 32/41/32 → 33/41/32（新增 T-B29，共 106 条） |
| 2026-11-29 | **不引入 HuskarUI，只借鉴其 token 结构**（新增 T-H17）：你先提出「UI 要求难描述」，希望借现成组件库的词汇降低沟通成本，并点名 HuskarUI。做了完整可行性验证——`git clone --recursive` 到 `D:\Existent\DSH_TOOL\HuskarUI`、MinGW 编译 240/240 通过、安装到独立前缀、搭 demo 工程抓截图、与纯 Qt Quick 基线做内存/句柄/字体族对照。**结论是不引入，改为把这套 token 组织方式落成 `apps/windows/qml/Theme.qml`**。四条否决依据：①单人维护 + 65 star，命中 DEPENDENCIES §2 第 2 条原文"不用，即使它能用"；②强依赖 Qt 私有头 `QuickPrivate`/`QuickTemplates2Private`/`LabsQmlModelsPrivate`，配置期原样打印 "tied to this specific Qt module build version ... may crash at any arbitrary point"，§8 的"锁定 Qt 次版本"兜不住；③`HuskarUIBasic.dll` strip 后 10.6 MB 占 Windows 包 40 MB 预算 27%、常驻 private +18.7 MB（基线 workingSet 89.4→104.2 MB、private 173.3→192.0 MB）；④Ant Design token 体系与 T-H16 ① 定案的两端 Material 3 冲突，引入等于推翻定案且 Android 端仍要另写。**顺带确认了两件原本担心的事**：D3D11 后端下渲染正常（作者建议的 OpenGL 不必要，与 KNOWN_ISSUES「不改默认后端」无冲突）；字体只多 1 族 3 句柄，不会重演 T-B26。**三条源码级限制记进文档备查**：`HusTreeView.checkedKeys` 混同"显式勾选"与"半选"（拿不到用户显式勾了哪些节点，正是 T-C15 需要的）、`HusTableView` 列宽无伸缩策略、`HusProgress.percent` 是 0–100 且环形直径由 `implicitHeight` 决定。总览 33/41/32 → 34/41/32（新增 T-H17，共 107 条） |
| 2026-11-29 | **设计 token 单例落地**（新增 T-H18）：新建 `apps/windows/qml/Theme.qml`（`pragma Singleton`，237 行），把 T-H17 采纳的 token 组织方式写成 Windows 端的唯一设计规格来源。现有 5 个 QML 全部改为引用 token，`Material.color(...)`/`Material.Shade*`/`font.pixelSize: <数字>`/字面 hex/`Qt.rgba(accent, α)` 在 qml 目录下清零。按你提的九点补齐：①字号阶梯外增 `lineHeightFor(px)`（公式 `(px+8)/px`，取自 HuskarUI `generateFontLineHeight`）与三档字重；②动效三时长 + 三曲线；③正文字体族 `fontFamilyBody: "Segoe UI"`；④`seed` 改可写，accent 派生 token 全是绑定；⑤语义四色 + focus ring + scrim；⑥elevation 五级（阴影几何不可 token 化，只命名层级）；⑦`isDark` 镜像（按你的决定只加 token 不接 UI）；⑧修掉头部"全部派生自色板"与实际存在 role 色 hex 的矛盾；⑨`0.24`/`0.22` 合并为 `colorRowSelected`（三个调用点：播放列表选中行、播放列表内曲目选中行、队列行选中）。**像素级回归**：迁移前后 1826×1191 截图逐像素比对，内容区 `diff>3` 像素数 0、最大通道差 2。**Qt 6.12.1 缺陷**：QML `easing.bezierCurve` 赋值无效（读回空数组、动画等同 Linear；同曲线 C++ `addCubicBezierSegment` 正常，故缺陷在 `QQmlEasingValueType`），三个曲线 token 改用最接近 M3 目标的命名曲线 `OutCubic`/`OutExpo`/`InCubic`（最大误差 0.132/0.155/0.046），已记入 KNOWN_ISSUES 第 2 条。**踩坑**：`set_source_files_properties(... QT_QML_SINGLETON_TYPE TRUE)` 必须在 `qt_add_qml_module()` 之前，否则 qmldir 不写 `singleton`。总览 34/41/32 → 35/41/32（新增 T-H18，共 108 条） |
| 2026-11-29 | **设置页 + 曲库扫描器落地**（T-C14/T-C15 完成，新增 T-H19）：core 侧新增 `library_folders`（三态规则 + 显式节点存储）、`settings`（`SettingsStore`，`meta.device_id` 首次生成后稳定）、`library_scanner`（四趟：枚举 → 单事务核对 → 逐文件登记 → 刷新 `has_local_file`；重命名识别排在插入之前、枚举阶段进度返回 -1 表示不确定、取消不是错误）与 `fs_util::list_directory`；测试 `library_scanner_test` 11 组全过。Windows 侧新增 `LibraryController`（懒加载目录树模型 + 后台扫描线程 + 10 个 `Q_PROPERTY`）与设置页 `SettingsPage.qml`（七个第一层级标签 + 状态小字 + 未实现项 TODO 角标），曲库节接通三态树、`FolderDialog`、立即扫描/终止、启动时扫描开关。**截图定位到两个真实缺陷**：`TreeViewDelegate` 的行背景由 Material 的 `shade()` 按亮色调色板算出、在深色底上变成近黑 `(2,2,2)`（改为自绘 background）；第一层级提示语数的是 `library_folders` 行数，取消子目录也会加一行，于是显示「已添加 3 个文件夹」（改为数树顶层行数）。端到端验证：扫描两首入库、取消子目录后父节点半选且扫描跳过该子树、`scan_on_start` 重启后仍为开。总览 35/41/32 → 36/41/31（T-C14/T-C15 转已完成，新增 T-H19，共 108 条） |
| 2026-11-30 | **设置页内存/字体与文件头判定三件事**（无新条目）：①**字体**：主窗口 QML 从不设 `font.family`，实际用 Qt 默认族 `Microsoft YaHei UI`；设置页却显式引 `Theme.fontFamilyBody`（= `Segoe UI`）13 处，两页字体不同。删掉这 13 处显式声明，截图 `font_main.png`/`font_settings.png` 确认一致。**教训**：`Theme.qml` 里定义 `fontFamilyBody: "Segoe UI"` 时我曾说它与默认一致、零视觉变化，实际默认族是 `Microsoft YaHei UI`。②**内存**：打开设置页常驻 +18~19 MB（working set 94.6→116.1，句柄 805→808），反复开关不再增长，不是泄漏。逐项排除了 Dialogs/TreeView 模块、字形图集、新增 DLL、elevation 层、字体回退，以及"切 OpenGL"（基线反高 86 MB）。主因是外壳固定 5.2 MB（含 `FolderDialog` 2.9 MB）+ 标签内容约 13 MB（第一个 `ComboBox` 一次性 +12 MB / +96 handles）。已把 7 个标签页改成 `Loader` 惰性建页，常驻从 +60 MB 压到 +18~19 MB，到此为止，记入 KNOWN_ISSUES 第 3 条。③**文件头判定**：新增 `is_file_supported(path)`，读前 16 字节按容器签名分派、签名不可判才回退扩展名；扫描器 Pass 1 改用它，并把未勾选子树判断挪到判文件之前。实测 0.042 ms/文件（3000 文件三测），10 万文件约多 4 秒。`smoke_test` 新增 16 个夹具、`library_scanner_test` 新增 1 组。**踩坑**：测试夹具不能用带 `\x00` 的 C 字面量拼字节——`\x00A` 会被贪婪解析成 0x0A，且 `const char* + std::string` 在首个 NUL 处截断，改用 `std::string(4, '\x00')` 与 `bytes({...})` lambda。总览不变（仍 36/41/31，共 108 条） |
| 2026-11-30 | **主界面重排：左栏分类导航 + 曲目表 + 星级列**（新增 T-H20）：按你给的草图把主界面从「大幅封面 + 底部播放条」改成「左栏导航 + 右栏曲目表」。新增 `apps/windows/qml/LibraryNav.qml`（232 px，三段：九个分类 → 四个页面 → 设置，中部按分类换成对应分组列表）与 `TrackTable.qml`（手写表格，七列：标题/艺术家/专辑/年份/星级/格式/时长；不用 `TableView`，因为它要带整套模型 API 且每格一个 delegate，而行高 26 px 的本表每行一个 `Row` 就够，420 px 高的窗口仍能显示十几行）。`Main.qml` 整体重写，删掉旧的 `sidebarVisible`/`sidebarPage`/`artworkArea`/`ToolBar`；窗口改 1080×640、最小 720×420。**列宽改成单一来源**：`columns` 数组 + `columnWidth(index)`，表头与每行都调它——此前行 delegate 自己写死合计 1.07 的系数而表头用 1.00，差 7% 导致表头与行永远错位、最后一列被挤出窗口（靠截图发现）。**窄窗口降列**：先给四个必备列留 `min`，剩余空间按比例分，不够时按 `drop` 顺序放弃 格式 → 年份 → 星级，724×500 实测格式列消失而时长完整。**评星级**：实心=已得分、空心=未得（五颗实心灰星会被读成「五星」），点第 N 颗给 N 星、点当前值清零；0–5 存 `track_ratings`，键是 `fingerprint` 故文件移动或库重建后评分不丢，已实测落库 rating=5 → 再点归 0。**QML 两个坑**：内层 `Repeater { model: 5 }` 会遮蔽轨道模型的 `model`（行 delegate 需 `readonly property int rowRating: model.trackRating`）；`z` 只在同一父级内排序，星级命中的 `MouseArea` 必须是整行 `MouseArea` 的同级兄弟且声明在其之后，否则永远收不到点击。同一轮修掉 `PlaylistPanel.qml` 启动时 8 条 `Cannot read property ... of null`（根节点加 5 个空安全镜像属性，方法调用不守卫）。`docs/WindowsUI.md` 从只有草图重写为「草图 + 实现说明」。12 个测试全绿。总览 36/41/31 → 37/41/31（新增 T-H20，共 109 条） |
| 2026-11-30 | **曲目表与左栏十项交互改造**（新增 T-H21）：①滚轮分页改为「接近末尾即加载」+ 五个触发入口，并用 `Qt.callLater` 躲开模型插入通知内的重入（原 `!moving && atYEnd` 在滚轮下永不成立，于是只有拖滚动条能加载）；②列头 7 px 热区拖动改宽、双击复位、右键勾选显隐列，宽度按列名 key 存 `widthOverrides`，拖动用窗口坐标避免热区自身 x 的自反馈；③文件夹树去掉复选框改为未勾选灰显 + 单击浏览（勾选只在「设置→曲库」回答一次，否则会出现两个写 `library_folders` 的地方，且浏览会被误改配置）；④新增 `GroupTree.qml`（`kind` 0/1/2）把艺术家/专辑/艺术家专辑改到右栏层次展开，靠 `GroupKind::ArtistAlbum` 的「专辑,演奏艺术家」对免掉二次查询；⑤左栏播放列表项用 `verticalLayoutDirection: BottomToTop` 挂在「播放列表」行上方、无列表时高度为 0；⑥左栏全部单击；⑦删掉曲目表工具栏的随机/顺序与循环（`NowPlayingBar` 已有）；⑨设置页加「可从磁盘中删除」TODO 行；⑩删左栏「搜索」（搜索框留在工具栏，Ctrl+F 可聚焦，搜索是叠加在当前分类上的谓词）。⑧曲目表右键菜单五项 + 多选模式 + 手写遮罩删除确认框，队列右键菜单删「播放」、去重「添加到播放列表」、加「多选」。**「两个添加到播放列表」的真因**是 Material 把带 `title` 的子 `Menu` 渲染成菜单项而外面又套了同名 `MenuItem`。**core 地基**：`LibraryStore::delete_tracks()` 就是对 `tracks` 的一次普通 `DELETE`，**没有墓碑**（曲库不同步，没有另一端需要被通知）；级联删 `track_files`/`track_artists`/`tracks_search`，播放列表条目靠 `ON DELETE SET NULL` 保留并退回 `ref_*`。后果是诚实的：文件还在磁盘，下次扫描会重新登记，所以从曲库删除是视图级动作。**两个踩坑**：Material `Dialog` 的 `implicitHeight` 与换行 `Text` 的宽度互喂成绑定循环（改手写遮罩）；`checkable` 的 `MenuItem` 会在 `onTriggered` 之前翻转 `checked`，列显隐菜单因此点不动已勾选列（改为向表格问真相）。新增验收脚本 `rclick.ps1`/`drag.ps1`/`wheel.ps1`/`crop.ps1`/`findband.ps1`。总览 37/41/31 → 38/41/31（新增 T-H21，共 110 条） |
| 2026-11-30 | **清空曲库与「可从磁盘中删除」落地**（T-C16 完成）：`LibraryStore::clear_library(int& removed)` 在一个事务里删 `tracks`/`albums`/`artists`，提交后事务外 `VACUUM`；`LibraryController::clearLibrary()` 成功后 `reload()` + 重查曲目表；设置页「清空曲库」去掉 TODO 标记并加手写遮罩二次确认（不用 Material `Dialog`，理由与曲目表删除框相同：`implicitHeight` 与换行 `Text` 宽度互喂成绑定循环）。**同时实现「可从磁盘中删除」**：新增 `library.delete_files_on_removal` 设置（`SettingScope::Shared`，默认关）、`Q_PROPERTY bool deleteFilesOnRemoval` 与 setter，`deleteTracks()` 在**数据库行删除成功之后**才删文件（反过来的顺序会把音频删掉却留下记录，是唯一无法恢复的顺序），删不掉的文件汇总报错但不回滚；曲目表删除确认框按该设置分叉文案与按钮文字（「音频文件会一并删除，无法撤销」/「音频文件不会被删除。下次扫描时，它还会被重新加回曲库」）。**实测踩到一个真 bug**：`DELETE FROM tracks` 触发外键级联需要语句日志，SQLite 默认把语句日志写 `%TEMP%`，本机沙箱里 `%TEMP%` 不可写 → 第二条 `DELETE` 报 `IoError: unable to open database file`，而 `tracks` 已经删掉，**留下半个空库**。修法是在 `kLibrarySchema` 开头加 `PRAGMA temp_store = MEMORY;`，语句日志进内存。诊断靠逐条 `exec_sql` 后打 `ok()`/`message()`。验证：清空后 `tracks`/`artists`/`albums` 全为 0，再「立即扫描」恢复 1482 首。总览 39/41/31 → 40/41/30（T-C16 从未开始移到已完成，共 111 条） |
| 2026-11-30 | **左栏可拖宽 + 统计页去掉标题栏与「播放次数」**（新增 T-H23）：左栏默认宽度 232 → **200 px**，右边缘 7 px 热区可拖（鼠标变左右箭头），双击回到 200，范围 160–340（160 是分组行缩进还读得清的下限，340 之后它就不再是边栏而是一列了）；宽度以键 `navWidth` 存进与窗口几何同一个 `Settings{category:"window"}`，`onClosing` 保存、`Component.onCompleted` 恢复，并做 160–340 的范围校验（越界值当作没存）。**拖动最终用 `DragHandler.activeTranslation`**：热区自己的 x 是 `nav.width` 派生的，`MouseArea.mouse.x` 会被它正在改变的那个值重新基准化——带日志实测指针走 3.4 px 而 `mouse.x` 只进 0.5 px，越拖越窄；`MouseArea` 三种写法（局部增量、`mapToItem` 窗口坐标、按下时冻住热区 x）全部失败，`scenePosition` 在 Qt 6 的 `MouseArea` 事件里根本不存在，`mapToItem` 又滞后一个事件。`activeTranslation` 是 handler 自己累积的窗口单位位移，不经过热区属性，因此无回路；双击复位走 `TapHandler`，光标走 `HoverHandler`。实现落在 `Main.qml`：新增 `property int navWidth: 200` + `readonly property int navMinWidth/navMaxWidth`，`LibraryNav` 的 `width` 由它绑定，`LibraryNav.qml` 内的 `width: 200` 只作独立使用时的兜底。**统计页**按你的要求删掉顶部「统计」标题行（含其下 1px 分隔线）与「播放次数」列，只留「总收听时长」「曲目数」；`page.totals.playCount` 的数据照旧返回，删的是版面不是能力。截图确认：顶部没有标题栏、两栏数字与右侧榜单正常。`docs/WindowsUI.md` 的左栏一节同步改写（200 px + 可拖 + 持久化 + 与列宽拖动同源的坐标教训），窄窗口降列那句从「左栏 232 后剩约 460」改为「左栏 200（可拖到 340）后剩约 400–490」。总览 40/41/30 → 41/41/30（新增 T-H23，共 112 条） |
| 2026-12-01 | **左栏播放列表改下钻 + 标题栏统一 + 内存四步测试与三处修复**（新增 T-H24，🧑 你提的四条）：②`PlaylistPanel.qml`/`QueuePanel.qml` 的标题 `RowLayout` 加 `Layout.preferredHeight: 38`、`Label` 改 `Theme.fontWeightHeading`，与 `RecentPlays`/`StatsPage` 对齐（原来没有显式高度，靠最高的 `ToolButton` 撑开，比旁边页面高两像素，切页时标题会跳）。③左栏「播放列表」从「一块挂在行上方的 `BottomToTop` 列表」改成和「年代」同一套下钻：哨兵值 `playlistCategory: 8`（`categories` 只占 0–7）、`categoryTitle()` 负责返回头标题、顶部 `Item` 里新增与 `groupList` 同级的 `playlistList`、删除整条 `playlistRail`、`pagePicked(1)` 先进下钻再切页，且 `Main.qml` 的 `onPageSelected` 对 `page === 1` 不做 `nav.category = -1` 重置。理由是「播放列表」原来既当页面入口又当展开器，且那块列表与分类列表不是同一个形状，等于要用户学两遍。④内存按你给的四步逐个做完：`cacheBuffer: 0`+`reuseItems: true` 把打开 1482 行曲目表从 167.5/425.4 MB 压到 **144.2/320.1 MB**（省 23 MB WS / 105 MB private，**锁定 QML 视图层**），已铺到全部列表，两个 `TreeView` 只加 `reuseItems`（`TableView` 子类没有 `cacheBuffer`，查 `plugins.qmltypes` 确认）；`Image` 全局只有一处、加了 2× `sourceSize` 但降幅无法单独归因；C++ 模型估算 1482 行仅约 **0.85 MB ≪ 40 MB**，**不需要惰性加载**；`MP3_MEM_REPORT` 下启动 3 秒/20 秒两次对象采样都是 **855 objects**，**无对象泄漏**。四项里最有价值的是测试 4 顺带抓到的真凶：`Main.qml` 三个 `GroupTree` 实例各持一份完整数据，三个视图都点过之后常驻不回落（145→225 MB），改成单实例 + `kind: Math.max(0, libraryView - 1)` 后连续三轮页面循环静置 30 秒仍回到 **136.6 MB**，不再累积。结论：WS 136 MB 对 Qt Quick 属正常量级（纯 Qt 基线 85.4 MB），再压只能动结构（GroupTree 分页 / 不活跃页销毁 / 换原生控件），本轮不做。13 个测试全绿。总览 41/41/30 → 42/41/30（新增 T-H24，共 113 条） |
| 2026-12-02 | **播放列表页去掉标题栏、新建按钮搬到左栏；播放队列标题栏对齐（修正 T-H24 的 ②）**（新增 T-H25，🧑 你提的两条）：**①标题栏仍不一致，根因不是高度**——T-H24 只把行高设成 38，但 `PlaylistPanel`/`QueuePanel` 的 `ColumnLayout` 带着 `anchors.margins: 10` 与 `spacing: 8`，标题被整体推下去 10 px；`RecentPlays` 是 `spacing: 0`、无 margin、横向内边距由 `Layout.leftMargin/rightMargin: 12` 提供。修法：两个面板改 `spacing: 0`、去 margin，标题行改成与 `RecentPlays` 完全相同的一组属性，列表用 `Layout.leftMargin: 4` 比标题略微外扩，分隔线颜色统一成 `Theme.colorBorder`。**②播放列表页删掉整个标题 `RowLayout`**（「播放列表」+「+」+「×」）：那个词和左栏那一行重复，而且它正是低 10 px 的行；`PlaylistPanel` 的 `closeRequested` 随之删除（页面是全页，没有可收起的列），`QueuePanel` 的「×」保留并接回 `currentPage = 0`。「+」搬到左栏「播放列表」行右侧：`LibraryNav` 新增 `signal createPlaylistRequested()`，`Repeater` 的 delegate 改成 `RowLayout{ NavRow; ToolButton{ visible: model.page === 1 } }`，点击先 `pagePicked(1)` 下钻再发信号（新建后控制器自动选中新列表，看得见它出现才算成功）。命名对话框不搬家，`PlaylistPanel` 新增 `openCreateDialog()`（重命名复用同一个 prompt），`Main.qml` 用 `onCreatePlaylistRequested: playlistPanel.openCreateDialog()` 转发。验证：编译无 error/warning、13 个测试全绿、启动日志 0 行、三张截图确认。总览 42/41/30 → 43/41/30（新增 T-H25，共 114 条） |
| 2026-12-03 | **播放队列标题行高真正对齐；播放列表页删掉重复的选择列表**（新增 T-H26，🧑 你提的两条）：**①标题行高还差 6 px**——T-H25 把 `Layout.preferredHeight` 设成 38 之后队列页分隔线实测仍在顶部下 44 px 处（`col.ps1` 扫亮像素：队列页 `y=146`、最近播放页 `y=134`，2× DPI 即 6 逻辑 px）。`RowLayout` 不能比最高的子项更矮，而 Material `ToolButton` 隐式高度约 44；`RecentPlays` 能保持 38 是因为那里的按钮都显式 `implicitHeight: 26`。修法：`QueuePanel.qml` 三个按钮各加 `implicitHeight: 26` + 左右 `padding: 6`，重建后分隔线 `y=134–135`，逐像素一致。**教训：`Layout.preferredHeight` 只是「首选」，更高的子项会把它顶上去。** **②** `PlaylistPanel.qml` 那块最高 180 px 的播放列表选择列表删掉——它在重复左栏已经列过的东西，花掉四分之一页说一句说过的话。页面只剩「当前列表名标题 + 分隔线 + 条目」。连带影响：那块列表的行上挂着「重命名」「删除」的唯一入口，菜单因此搬到左栏播放列表行（`MouseArea` 支持右键 + `playlistRowMenu`），经 `nav.renamePlaylistRequested` / `deletePlaylistRequested` → `Main.qml` → `PlaylistPanel.openRenameDialog` / `openDeleteDialog` 转发，对话框仍在本文件复用。原来的「列表名」`Label` 改造成与 `RecentPlays` 同几何的 38 px 标题栏（`fontSubtitle` + `fontWeightHeading` + 左右 12 px + 弹性 `Item`）；删掉因此未使用的 `listModel`。验证：编译无 error/warning、13 个测试全绿、启动日志 0 行、`col.ps1` 实测分隔线 `y=134–135` 与最近播放一致。总览 43/41/30 → 44/41/30（新增 T-H26，共 115 条） |
| 2026-12-04 | **分组浏览改造：艺术家去掉专辑层、艺术家专辑改平铺、右键菜单、搜索、展开后保持滚动位置**（新增 T-H27，🧑 你提的三条）：①艺术家视图从「艺术家 → 专辑 → 曲目」三级改成两级——中间那层几乎总只有一行，代价是多一次点击才够得着一首歌；专辑名改成曲目行右侧一列，信息还在，只是不再收一次费。数据来自新加的 `artistTracks(artistId)`。②「艺术家专辑」原来显示得和「专辑」一样（只写专辑名），现在平铺成 `艺术家 · 专辑`，中间那个点就是重点：这是某位艺术家手里的某张专辑。③三个视图共有的三个问题：**展开后跳回顶部**（`rebuild()` 整表替换 `entries` 导致视口归零，改为存 `treeList.contentY` + `Qt.callLater` 恢复）；**右键曲目没菜单**（树行加 `Qt.RightButton`，菜单只有一份挂在根节点上，因为 delegate 会被回收而 `Menu` 是最贵的子树；树的曲目不在 `trackModel` 里，删除走新加的 `deleteTrackIds()` 按 id 而非行下标，与 `deleteTracks()` 共用一个 `removeTracksById()` 尾巴）；**没有搜索**（工具条加 `TextField`，只过滤顶层行，不搜歌名——树里的曲目是「因为你要这个艺术家才出现的」，按歌名筛会让不匹配的艺术家底下冒出孤零零一首歌）。**core 配套**：`LibraryGroup.detail_id`、`TrackFilter::AlbumArtist = 7`（只用专辑 id 会把合辑里每个合作者的曲目都算到一个人头上）、`load_groups()` SQL 4 列变 5 列、`albumTracks(albumId, artistId)`、`browseGroups()` 多输出 `detailId`。`GroupTree.qml` 从 364 行重写为约 480 行，`entries` 只剩顶层行与曲目两种，`expandedArtists`/`expandedAlbums` 合成一个 `expandedRows`（键 `a<id>`/`b<id>`/`p<albumId>:<artistId>`）。验证：编译无 error/warning、13 个测试全绿、启动日志 0 行、截图确认三种视图的两层结构与平铺显示。总览 44/41/30 → 45/41/30（新增 T-H27，共 116 条） |
| 2026-12-04 | **分组树改用 ListModel 增量插入，消除展开闪烁**（新增 T-H28，🧑 你验证后反馈）：你确认展开不再跳回顶部、右键菜单与搜索都正常，但补充**展开时会闪一下**。根因是 T-H27 的「整表替换 `entries` 数组 + 恢复 `contentY`」——位置能还原，但数组一换 `ListView` 就把所有 delegate 销毁重建，还原之前已经画出去一帧空白。修法：行改存 `ListModel`，`toggleRow()` 展开时 `insert` 那几行、收起时 `remove` 那几行，屏幕上已有的 delegate 一个都不动；整表变化的场合（换分类、扫描完、搜索改变行集合）才走 `rebuildAll()`。**两个约束**：`ListModel` 的 role 集合由第一次 `append` 定死，之后每行必须带齐同一组 role（否则报错而非取默认值），所以行对象统一由 `rowObject()` 构造；role 不能叫 `id`（与 QML 的 id 属性冲突），曲目 id 的 role 改叫 `trackId`，delegate 用 `required property` 逐个声明 role 而非读 `modelData`（`ListModel` 的 delegate 没有 `modelData`）。验证：编译无 error/warning、13 个测试全绿、启动日志 0 行、临时程序化展开验证 insert 路径后移除插桩。闪烁是否消失待你确认。总览 45/41/30 → 46/41/30（新增 T-H28，共 117 条） |
| 2026-12-04 | **Android 打通第二步：FFmpeg 交叉编译接入 + 按描述符解码**（新增 T-B30、T-B31）：**T-B30** 把 Windows 上那份音频专用 FFmpeg 配置原样交叉编译到 arm64（`--target-os=android` 而非 `linux`，bionic 没有 `pthread_cancel`/System V IPC；`-Wl,-z,max-page-size=16384` 满足 Android 15 的 16 KB 页要求，实测 LOAD 段对齐 `0x4000`），产物 **2,012,984 B**（Windows 版 2,067,548 B，差 2.6% 来自编译器）。`make install` 在本机 MSYS sh 下报引号错误装不上头文件，改为只拷 Windows 公开头文件集里的同名文件（25/4/103/3 个，共 1.5 MB），不带进 746 个内部头。产物形状 `third_party/ffmpeg-audio/android-arm64/{include,lib/arm64-v8a}`——`lib/<abi>/` 这层不能省，AGP 按 `jniLibs/<abi>/*.so` 认 ABI，平铺报 `is not an ABI`。**三个构建坑**：①CMake 的 Android 分支不能用 `find_library`（NDK 把 `CMAKE_FIND_ROOT_PATH_MODE_LIBRARY` 设成 `ONLY`，`PATHS` 也被重根到 sysroot），改直接拼 `.so` 路径 + `EXISTS` 检查；②pkg-config 必须显式 `set(PkgConfig_FOUND FALSE)`，否则宿主机 pkg-config 把 MSYS2 的 include 塞给 NDK clang，死在 `'__declspec' attributes are not enabled`；③`.gitignore` 的 `*.so` 会吃掉 vendored 库，照 `.dll` 写法补例外。顺带修两个 core 可移植性 bug：`fs_util.cpp:85` 的 `std::fseeko` 在 libc++ on Android 不在 `std` 里（改裸 `fseeko`）；`library.cpp` 的 `#else // !MP3_HAVE_SQLITE3` 分支缺 `struct LibraryStore::Impl {};`（`unique_ptr` 析构需完整类型），只有 Android 这种无 SQLite 的构建才暴露。**T-B31** 加 `Decoder::open_fd(fd, display_name)`（默认 `NotSupported`，只能按路径读的后端仍是合法解码器）、`create_decoder_fd`、`Player::open_fd`，与 `Player::open` 共用私有 `open_with_source(path, fd, display_name)`，设备协商/解码线程/位置上报完全一致。FFmpeg 后端用 `dup()` 包 32 KiB 的 `avio_alloc_context` + `AVFMT_FLAG_CUSTOM_IO`；`AVFMT_FLAG_CUSTOM_IO` 下 libavformat 把 `pb` 留给调用方，所以 `release()` 要自己 `av_freep(&avio_->buffer)` + `avio_context_free`，且在 `avformat_close_input` 之后。**两个会静默卡死的坑**：①`avio_alloc_context()` 不会替你设 `seekable`，必须显式 `AVIO_SEEKABLE_NORMAL`；②读回调 EOF **必须返回 `AVERROR_EOF` 不能返回 0**（`avio.h` 原文「For stream protocols, must never return 0」，`fill_buffer()` 只在 `AVERROR_EOF`/负值时置 `eof_reached`，返回 0 则 `avformat_find_stream_info()` 无限重试——实测 `read got=0` 重复二十多万次）。App 侧 JNI `nativeOpenFd` + `NativeBridge`/`NativePlayer.openFd`，`PlaybackViewModel.openUri()` 改走 `ContentResolver.openFileDescriptor`，删掉把文件拷进 `cacheDir` 的临时脚手架（选一首 40 MB 的 FLAC 就多占 40 MB）。注意 Kotlin 里 `descriptor == null` 是失败、`openFd` 返回 null 是成功，不能合并成一个 `?:`。验证：`mp3_decoder_test` 新增 15 条 fd 断言（含「调用方的描述符在解码器关闭后仍可用」与「`AVSEEK_SIZE` 生效所以时长算得出来」）后 47 条全过，13 个测试全绿；`gradle :app:assembleDebug` 成功，APK 里 `libmp3jni.so` 8.0 MB、17 个 JNI 符号含 `nativeOpenFd`；Release 未签名 APK 19.1 MB 仍在 20 MB 预算内。**SAF 打开与出声尚未在真机验证。** 总览 46/41/30 → 50/41/29（新增 T-B30、T-B31，共 120 条） |
| 2026-12-04 | **后台播放与 Media3 会话**（新增 T-B32）：播放器从 `PlaybackViewModel` 搬进 `PlaybackService : MediaSessionService`，界面改经 `MediaController` 连服务——原来换 App/熄屏就停播不是 bug 而是放错了地方，ViewModel 随界面销毁。新增 `CorePlayer : SimpleBasePlayer`（只实现 `getState()` + 若干 `handle*`，把 play/pause/seek/位置转发给 `NativePlayer`）、`PlaybackConnection`（`MediaController` 封装，界面与播放器之间唯一的路径）。三个设计点：①`getState()` 在主线程同步调用，引擎方法全是 `suspend` 排在单线程 executor 上，所以读自己缓存的状态而不是去问引擎；位置用 `PositionSupplier` 从锚点外推，否则进度只在 `invalidateState()` 时跳、要 20 Hz 失效就等于 20 Hz 重建通知。②50 ms ticker 不是优化而是引擎要求——core 只有被 `poll()` 才察觉换轨，熄屏时也得有人 poll，这才是服务保活的实质；换轨判定沿用「`position >= duration - 250 ms`」，不能只看 `is_playing()` 变假，用户暂停和自然结束在那上面长得一样。③`availableCommands` 只声明有 handler 的命令，多写一个 Media3 就派给默认空实现、界面以为成功而状态不变。音量交给系统流不转发引擎，否则手机音量键动的是 App 内音量且熄屏失效。**一个把功能全废掉的 bug**：`openFileDescriptor(...)?.use { player.openFd(...) } ?: "这个文件打不开"`——`openFd` 成功时返回 null、失败才返回错误串，于是每次成功打开都被当成失败，表现是「所有文件都打不开」；修法是把两层 null 分开（描述符 null 是系统拒绝，`openFd` null 是成功）。Manifest 加 `FOREGROUND_SERVICE`/`FOREGROUND_SERVICE_MEDIA_PLAYBACK`/`POST_NOTIFICATIONS` 与 `foregroundServiceType="mediaPlayback"`，当时没有存储权限（SAF 播放单个文件不需要；曲库扫描后来补了 `READ_MEDIA_AUDIO`，见 T-B34）；顺带做 Android 13+ 通知权限的首次启动请求，拒绝只损失通知栏、服务与锁屏不受影响。真机验证（vivo V2157A / Android 14）：出声、HOME 后 `PLAYING` 且位置继续增长、`isForeground=true types=00000002`、熄屏 8 秒 `mWakefulness=Asleep` 仍继续、`KEYCODE_MEDIA_PLAY/PAUSE` 与通知按钮双向可控、锁屏显示标题进度、重开 App 从服务恢复。总览 50/41/29 → 51/41/29（新增 T-B32，共 121 条） |
| 2026-12-04 | **手机版 UI 骨架**（新增 T-B33）：`AppShell` 四入口 M3 `NavigationBar`（库/播放/搜索/设置）+ 迷你播放器 + `Destination` 枚举 + 手写 `Glyphs.kt`；`PlaybackScreen` 重写为 `PlayerScreen`。**只有「播放」是真的**，其余三项带说明文字的占位——曲库扫描是下一个里程碑，四个空壳同时存在会看起来像坏了。迷你条在三个非播放页出现、播放页不出现（那一页本身就是大号版本，重复是噪音）。**第一版横屏重叠的根因**：按「固定高度堆叠 + `weight(1f)` 封面」写，横屏固定部分超过可用高度，`weight` 只分配剩余空间、剩余为负不会救你；重写为 `BoxWithConstraints` 按**纵横比**分支（不是宽度阈值——耗尽的是垂直空间，600 dp 平板竖屏放得下堆叠而 480 dp 手机横屏没有那个高度），横屏封面在左控件在右，竖屏封面 `weight(1f)` 排在控件之前（短屏先缩封面而不是把播放键挤出屏幕）。封面圆角走 `MaterialTheme.shapes.extraLarge` 而非 `Theme.radiusArtwork` 的 18 px（18 是桌面 96 px 缩略图的测量值，同数字在 300 dp 正方形上几乎看不出圆角）。播完按钮变「重播」：`isPlaying == false` 同时涵盖暂停与播完，故 `PlaybackUiState` 单列 `ended`。三个传输字形手写（`material-icons-core` 仅 46 个图标、无 pause/album/library，`extended` 为三个字形多几 MB 不划算）。真机验证竖屏四页与横屏双布局均正常。总览 51/41/29 → 52/41/29（新增 T-B33，共 122 条） |
| 2026-12-04 | **Android 构建前提：APK 体积修复 + vendored SQLite + 时区分支**（新增 T-B34）：**①APK 一直超预算的根因是配置 bug**——`build.gradle.kts` 把 `packaging { jniLibs { keepDebugSymbols += "**/*.so" } }` 写在 `debug {}` 块里，但那是全局 packaging 选项，release 因此也背了 6.64 MB 的 `.debug_*` 段（`libmp3jni.so` 7,846,960 B vs strip 后 1,205,936 B）。三组对照实测：原状 release APK **21,047,433 B**、删掉该块 **14,313,609 B**、恢复复核又回 21,047,433 B，所以此前记录的「19,139,082 B」是更早一次构建。改用 `ndk { debugSymbolLevel = "FULL" }`（debug/release 各写一份），符号走 `native-debug-symbols.zip`（1.76 MB）不进 APK；debug APK 31.0 MB → 23.1 MB。**②SQLite 必须 vendor**：NDK 28.2 的 sysroot 无 `sqlite3.h`/`libsqlite3`，`/system/lib64/libsqlite.so` 是平台私有 ABI；vendor 官方 amalgamation 3.54.1（`sqlite3.c` 9.58 MB + `sqlite3.h` 696 KB）到 `third_party/sqlite/`，编成独立 target `mp3_sqlite`（C 代码不能混进带 `-Wold-style-cast` 的 C++ 库），arm64 链入后 `.so` +831,008 B、release APK 15,788,169 B。**③`SQLITE_OMIT_VIRTUALTABLE` 是个陷阱**：它隐含 `SQLITE_OMIT_ALTERTABLE`，砍掉 `sqlite3AlterRenameTable` 等实现，但 amalgamation 预生成的 parser 动作表仍无条件调用它们（`sqlite3.c:185843` `case 292` 无守卫）→ 链接期一长串 undefined symbol；正确 omit 要重新生成 parser，不值 70 KB。另有一串 `SQLITE_OMIT_FTS3/4/5`、`SQLITE_OMIT_RTREE` 等 `-D` 在 `sqlite3.c` 里 grep 计数为 0（都是 opt-in 的 `SQLITE_ENABLE_*`），是空操作。**④Android 的 libc++ 没有 C++20 时区库**：`current_zone()` 编译失败，加 `#if defined(__ANDROID__)` 分支用 bionic `localtime_r` + Hinnant `days_from_civil()`。**验证**：真机静态探针（vendored `sqlite3.c` + 完整 `kLibrarySchema`）11 项全过，含外键级联、`play_history` 部分索引、`v_stats` 视图；探针两个坑——`sqlite3.c` 必须用 C 编译器单独编（clang++ 直编报 `redefinition of 'sqlite3WhereTrace'`）、`/data/local/tmp/*.db` 在 `run-as` 下不可写必须用 `files/` 内相对路径。Windows 端仍走 pkg-config、13 个测试全绿。总览 52/41/29 → 53/41/29（新增 T-B34，共 123 条） |
| 2026-12-04 | **四项定案，无新代码**：①**图标**一律从 Material Symbols 取、用哪个 vendor 哪个，不引入图标库（新增 T-H29；`material-icons-core` 只有 46 个图标、没有 pause/album/library）；②**指纹保留 SHA-256**，实测 xxHash64 快 40 倍（7875.4 vs 194.7 MB/s）仍不换，因为只在首见文件时算、它是曲库主键、碰撞等于数据损坏（新增 T-C17，论证进 DEPENDENCIES §3.1）；③**Android 增量判据用 `stat()`**，`GENERATION_MODIFIED` 被实测否决——`touch` 不改内容也 +2（假阳性），直接改写文件不发广播则两列都不变（假阴性会静默漏歌）（新增 T-B36，证据表进 ARCHITECTURE §7）；④**UI 文档拆成 WindowsUI.md 与 AndroidUI.md**，两份互链、共同规则仍只在 ARCHITECTURE §9（新增 T-H30）。另新增 T-B35（Android 曲库扫描接线，未开始）。总览 53/41/29 → 57/41/30（新增 5 条，共 128 条） |
| 2026-12-04 | **扫描器拆成枚举 + 登记两半，路径归一化规则按真机核实改写**（T-B35 第一步完成，无新条目）：把 `LibraryScanner::scan()` 拆成 `enumerate()`（只有枚举，产出 `std::vector<ScannedFile>`，零写入）+ `ingest()`（核对 + 登记 + 刷新 `has_local_file`，吃一份外部给的列表），`scan()` 变成两者串联、行为不变。`ScannedFile` 提到公开头文件，只有 `path`/`folder`/`name`/`size`/`mtime_ms` 五个字段。**为什么拆**：SAF 的 `ContentResolver.query()` 只能在 Kotlin 调，有了 `ingest()` 就是「Kotlin 打包一份列表 + 一次 JNI 调用」，没拆就得在 Kotlin 复制核对与登记两趟、且没人会去同步两份实现。**拆分处必须保留的一个细节**：枚举被取消时 `scan()` 直接返回、绝不把半份列表交给 `ingest()`——ingest 第一步是把所有 `present` 置 0，半份列表会把没走到的文件全记成缺失，`test_scan_cancel_leaves_library_intact` 靠的就是这一道拦截。新增 4 组共 21 个断言（`test_enumerate_does_not_write` / `test_ingest_accepts_an_external_list` / `test_scan_equals_enumerate_then_ingest` / `test_ingest_without_open_is_an_error`），13 个测试可执行文件全绿。**另有两条断言被删掉并注明原因**：「同一份外部列表 ingest 两次必须零变化」不成立——`register_file()` 内部自己 `stat()` 得到精确 size/mtime，与测试用 `std::filesystem::last_write_time()` 换算的毫秒值可能差一个舍入而被当成内容变了；等价性保证改由 `test_scan_equals_enumerate_then_ingest` 承担（那份列表来自 `enumerate()`，与存储行是同一次 `stat()`）。**同时把「Android 大小写敏感」这条错描述按真机实测改掉**：`stat` 对 `/sdcard/CaseProbe`/`caseprobe`/`CASEPROBE` 返回同一 inode 1858188、已有 `FooTest` 时 `mkdir /sdcard/footest` 报 `EEXIST`、而 `ProbeÄ`/`probeä` 是两个不同目录（非 ASCII 不折叠）——正好是 `folder_path_key()` 无条件 `ascii_lower()` 的语义，`/storage/emulated` 是 `/dev/fuse` 且 `grep -c casefold /proc/mounts` = 0，折叠由 FUSE 层做；同一台机器的 `/data`（ext4）确实敏感，但曲库永远不扫 `/data`。**并把外置卷的边界写明白**（你要求）：一致的是 NTFS / FUSE emulated / **exFAT、FAT32**，不一致的是 **ext4 默认（无 `casefold`）与 F2FS 默认**；不一致的后果是「两个键并成一个键」（ext4 卡上 `Drums`/`drums` 两个真目录撞 `library_folders` 主键，勾一个等于勾两个），接受理由与「典型 `Artist/Album/Track` 结构不会出现、真出现改名绕开」一并写入。文档同步：`DATA_MODEL.md` §2.8 设置（`library.scan_method` 的 `direct`/`saf` 两种方式都落到同一个 `ingest()`）、§2.8.1.1 整体重写（实测表 + 七行文件系统对照表 + 适用边界）、§2.8.2 新增「这个分界也是 API 的分界」（三行接口表 + 为什么拆 + 取消语义）；`ARCHITECTURE.md` §7 新增 ④（枚举是可替换的一层）⑤（路径比较规则与边界）；`TODOLIST.md` 的 T-B35「还没定、要先拍板的」整段替换成「拍板结论」（含批量传输的结论：扫描这条路每文件零次 JNI 交叉、1647 条路径约 100 KB，真正按文件计的成本是 `compute_fingerprint` 3.19 ms/首 + TagLib + 每新文件一个 `BEGIN IMMEDIATE`/`COMMIT`，可优化项是合并事务而不是合并传输；批量数组真正的用武之地是 `nativeLibraryTracks(h, offset, limit)` 一次一页 200 行）、T-C14 第 6 条重写 + 六行边界表、T-C15 第 6 条同步。总览不变（仍 57/41/30，共 128 条） |
| 2026-12-04 | **Android 曲库扫描接线完成（T-B35）**：从 JNI 到界面整条链路打通，真机验证 1647 个文件 → 1643 首进库、列表真实渲染、点行播放正常。**JNI 层**（`apps/android/app/src/main/cpp/jni_bridge.cpp` 392 → 约 900 行，导出符号 17 → 29）新增 12 个 `nativeLibrary*`：`Open/Close/SetFolder/Folders/ListDirectories/Scan/CancelScan/ScanProgress/ScanResult/ScanError/Tracks/TrackCount`。内部 `struct LibraryHandle` 持有**三个独立连接**（扫描器给扫描线程、文件夹 store、曲目 store 给调用线程），理由同桌面端：扫描持写锁数秒，浏览不能堵在后面，WAL 让读者并行。进度用 `std::atomic` 快照轮询而非 JNI 回调（`ScanProgressFn` 从扫描线程触发，回调要 `AttachCurrentThread`）。数组用扁平固定步长（`String[]` + stride 16）而非每行一个 Java 对象——对象方案要 `FindClass` + `NewObject` + 16 次 `Set*Field`，类名只能运行时查，和「没有头文件生成器」是同一类 bug。目录浏览器自己写 POSIX `opendir`/`readdir`/`stat`，不用 `core/src/fs_util.h`（私有头、无安装规则、跨目录 include 脆）。**Kotlin 层**新增 `audio/LibraryRepository.kt`（独立单线程 `mp3-library`，优先级 `NORM_PRIORITY` 低于播放器：扫描抢 CPU 可以、抢解码器不行；库落 `getDatabasePath("playlists.db")` 且自己 `mkdirs()`）、`ui/LibraryViewModel.kt`（200 ms 轮询、分页 200 行）、`ui/LibraryScreen.kt`（标题行 + 扫描条 + 曲目列表 + 文件夹对话框 + 目录浏览器 + 溢出菜单）；`MainActivity.kt` 加 `READ_MEDIA_AUDIO` 运行时请求；`CorePlayer.openCurrentItem()` 加 `file://` 分支；「选文件」移进曲库。**两个真机踩到的坑**：①**Android 构建没有 `MP3_HAVE_TAGLIB`**（NDK 无 pkg-config），`read_metadata()` 返回 `NotSupported` 而 `LibraryStore::register_file()` 把它当致命错误 → 1647 个文件全进 `failed_files`、`new_files` = 0、扫描「成功」但一首没进库；这同时是**契约违反**（ARCHITECTURE §6 承诺「元数据为空，仍可播放」）→ 修 `register_file()` 让 `NotSupported` 降级为空元数据、其余错误照旧。②**重扫不会补元数据**：`ingest()` 只在 size/mtime 变了才重登记，所以必须先清 `tracks`/`track_files`（保留 `library_folders`）再扫。**新增 FFmpeg 元数据后端** `core/src/backend/ffmpeg/ffmpeg_metadata.{h,cpp}`：Android 已为解码链了 FFmpeg，`AVFormatContext` 的 `AVDictionary` 里就有标签（ID3v2 / Vorbis comments / iTunes atoms），「打开、读字典、关闭」，不解码任何包；`core/src/metadata.cpp` 改为 **TagLib 优先 → FFmpeg 兜底 → 都无则 NotSupported**。封面该后端不读（内嵌图是 video stream，取一张要整包解码），`read_cover()` 继续报 `NotSupported`、UI 回落音符字形。两个后端的 `leading_int()` 规则刻意一致，否则同一曲库在两端排序不同。**数据核对**：1643 首 vs 1647 文件，差的 4 是 4 首曲目各有 2 个文件、指纹相同被正确去重合并（`track_files` 仍 1647 行）；`duration_ms = 0` 的行 0 条。**取证技巧**：设备无 `sqlite3`，拉库必须 `adb exec-out run-as ... cat`（`adb shell` 的 CRLF 会破坏 WAL）且必须连 `playlists.db-wal` 一起拉，否则读到空壳。文档同步：`docs/AndroidUI.md` 新增「曲库扫描」整节（扫描按钮禁用语义、目录浏览器为何不用 `ACTION_OPEN_DOCUMENT_TREE`、`/storage/emulated/0` 而非 `/sdcard` 的原因、点目录排最后、进度条只在登记阶段显示百分比）+ 文件划分表加 3 行 + 改写「四个入口」与「选文件按钮」两节。`AndroidManifest.xml` 顶部注释那项经核实已在上轮完成、作废。总览 57/41/30 → 58/41/29（T-B35 完成，共 128 条） |
| 2026-12-05 | **两端统一用 TagLib，删掉 FFmpeg 元数据后端**（新增 T-B37）：T-B35 时为让 Android 曲库读到标签，临时加了一个 `AVDictionary` 后端；它读得出来但写不回去（T-B07 编辑标签要用），而且同一份文件在两端由两套解析规则给出标题/音轨号，一旦分叉就是「两端各自都『对』」的 bug。你选了方案 1，两端都用 TagLib。**接入**：TagLib 2.3.2 源码 vendor 进 `third_party/taglib/`（3.4 MB，含硬依赖 `3rdparty/utfcpp/` 4.0.6），`core/CMakeLists.txt` 用 `add_subdirectory` 编静态库；Windows 侧不动（仍 pkg-config 取 MSYS2 的 2.3.2）。**五个接入细节**：①`BUILD_TESTING` 必须 `CACHE ... FORCE` 关掉——TagLib 顶层 `include(CTest)` 会把它重新置 ON；②`tag` 目标只有 `INSTALL_INTERFACE` 的 include（`taglib/CMakeLists.txt:537-540`），而公开头散在 30 个子目录、源码却按安装后的平铺形式 `#include <taglib/fileref.h>`，所以在构建树里把 163 个头（160 `.h` + `tlist.tcc`/`tmap.tcc` + 生成的 `taglib_config.h`）平铺复制到一个目录，只加一条 `-I`，`taglib_metadata.cpp` 一行不改；③`taglib_config.h` 由 configure 步骤生成，必须在 `add_subdirectory()` **之后**复制；④`TAGLIB_STATIC` 是 PUBLIC，链接方自动获得；⑤PIC 不用管，NDK toolchain 默认给 `POSITION_INDEPENDENT_CODE=ON`（探针实测无重定位报错）。**删掉**：`core/src/backend/ffmpeg/ffmpeg_metadata.{h,cpp}`、`metadata.cpp` 的 `#elif FFMPEG` 分支与 `metadata_supported()` 的 `|| FFMPEG`。**保留** `library.cpp` 的 `NotSupported` 降级——那是 ARCHITECTURE §6「元数据为空，仍可播放」契约的实现，不是 Android 补丁。**验证**：Windows 构建全绿、12 个测试全过；Android `assembleDebug` 成功，`libmp3jni.so` 里 `MP3_HAVE_TAGLIB=1`、`_ZN6TagLib*` 符号 2210 个、JNI 符号 29 个，`libtag.a` 34,498,212 B。**代价**：`libmp3jni.so` arm64 从约 20 MB 涨到 37.4 MB（debug 未 strip），release 体积待重算——有意交换，两端一致比省十几 MB 重要。文档同步：`DEPENDENCIES.md` §3.1 TagLib 行改写 + 删「元数据的两个后端」小节 + §8 删两行风险 + §9 总表六行改为已引入；`ARCHITECTURE.md` §6 依赖表两行并一行。总览 58/41/29 → 59/41/28（新增 T-B37，共 129 条） |
| 2026-12-05 | **评分改 ❤、Android 主界面按手写草图重写**（新增 T-H31）：**Windows** 评分字形 `★/☆` → `❤/♡`、分类与列头「星级」→「评分」。**选 `❤`(U+2764) 而非 `♥`(U+2665) 是实测**：11 px 下 `❤` 宽 11.0 px、`♡` 宽 7.3 px，五颗共 61 px 正好放进 62 px 最小列宽；`♥` 只有 6.5 px，五颗挤成一条线。两者都单色可染色、都来自 Microsoft YaHei UI，字体族数不变（217 → 217），不触发 `U+266F` 那次字体扫描灾难。顺带修了悬停命中没算单元格 `leftMargin` 导致第 5 颗热区偏移。**Android**：`ui/HomeScreen.kt`（约 560 行）取代旧 `PlaybackScreen.kt`（后者只留 `formatClock()`，改名 `ui/Format.kt`）——封面 `weight(1f)`、曲名、❤ 评分行、四个次按钮（各带下拉菜单：随机/顺序/单曲循环、添加到播放列表、可视化占位、睡眠定时 15/30/60）、走带、进度条、时间行（已播放 / `当前 / 总数` / 时长）。**❤ 未评分只显示一颗空心，向右拖拽按手指落点算分**（拖过第 5 颗仍算 5、拖到最左算 1 而非 0，再点同值清零）；单手势覆盖整行而非五个可点区域——五个 20 dp 目标在 4.7 寸屏上互相抢点击。**❤ 真的写库**：新增 `nativeLibrarySetRating` → `LibraryStore::set_track_rating`，实测拖出 4 颗后 `track_ratings` 里 `rating=4`，主界面与曲库页共用同一份数据。**导航重构**：`destination` 改为 `Destination?`，**`null` 就是主页**——主页是「你在的地方」不是「你去的地方」，列进底栏会让底栏一启动就有亮着的选中项、返回键含义也变成「回第一个 tab」；`BackHandler(enabled = destination != null) { destination = null }`，底栏五项（曲库/播放列表/均衡器/播放历史/设置）永远没有选中态；删「搜索」入口，搜索框进 `LibraryScreen` 标题行（与桌面一致）。五个新图标手写进 `Glyphs.kt`——实测解包 `material-icons-core-release-api.jar` 只有 49 个图标，没有 QueueMusic/Equalizer/History/SkipNext。**能力补齐**：①`CorePlayer` 加 `handleSetRepeatMode`/`handleSetShuffleModeEnabled` + `getState()` 两项 + `AVAILABLE_COMMANDS` 四项，并在 `tick()` 判到 `STATE_ENDED` 时按 repeat/shuffle 自动推进下一首（**此前队列形同虚设**：播完就停）；**shuffle 自己在 `handleSeek` 里改索引，不交给 Media3 的 `ShuffleOrder`**——实测 `SimpleBasePlayer$PlaylistTimeline.getNextWindowIndex` 全部委托 `Timeline` 默认实现，该时间线不感知 shuffle，next/previous 永远顺序。②`playQueue(tracks, startIndex)` + `playNext/playPrevious/cycleRepeatMode/toggleShuffle`，点曲目行 = 从这首开始并继续（此前只播单曲）。③`LibraryViewModel` 加搜索词 + 150 ms 防抖 + `setRatingById`。**一个必须记下的 bug**：`PlaybackViewModel` 的状态采集器原来整体 `_state.value = latest.copy(...)`，每次 20 Hz 位置 tick 都把刚按的 ❤ 冲回旧值；改为 `_state.update { current -> latest.copy(rating = if (latest.trackId == current.trackId) current.rating else latest.rating, ...) }`。**手势**挂封面不全屏：屏上还有进度条，横向拖必须能区分「拖进度」与「切歌」；下滑队列/上滑歌词阈值 64 dp，左滑下一首/右滑上一首阈值 96 dp（横向有竞争者所以更大）；队列页与歌词页未建，两个手势暂跳「曲库」。**睡眠定时归 ViewModel 不归 service**（它是「这次聆听」的承诺，显示倒计时的屏就是做承诺的屏；到点只 `pause()` 不 `stop()` 好让通知栏播放键仍可用），用协程 `delay(1000)` 递减而非墙钟 deadline——doze 后墙钟比较会在手机唤醒瞬间触发、把用户正在听的音乐暂停。**验证**：`gradle :app:assembleDebug` 成功、装机后主页/曲库页/队列播放/❤ 拖拽全部截图确认，logcat 无 FATAL；真机 1080×2400 坐标：底栏「曲库」≈(100,2280)、曲目第 3 行 ≈(300,540)、迷你条 ≈(300,2090)、❤ 行 y≈1460。文档同步：`AndroidUI.md` 重写（主页与五入口、主界面、手势三节 + 文件划分表）、`WindowsUI.md`（评分列 + ❤ 理由）、本文件 T-H20 措辞。总览 59/41/28 → 60/41/28（新增 T-H31，共 130 条） |
