# 路线图

版本按"能听 → 好听 → 好用"推进，每个版本结束时软件可用。

两端各用各的原生 UI 技术栈：Windows = Qt 6 Quick / QML，Android = Kotlin + Jetpack Compose + Material 3；Core 层一份共用（见 [Architecture.md](Architecture.md) §9）。功能在两端之间排期时 Android 优先（见 [Why.md](Why.md) §6.1、§6.2）。

本文档只记哪个版本做什么、做到没有、以什么为完成标准。逐文件实现见 [FileTree.md](FileTree.md)，机制见 [How.md](How.md)，未完成项见 [Todolist.md](Todolist.md)。

## v0.1 — 最小可听 ✅

目标：打开一个音频文件，听到声音。

- [x] Core 接口定义（`Status`、`AudioFormat`、`Decoder`、`AudioOutput`）
- [x] Null 输出后端（按墙钟速度渲染，无声卡环境可测）
- [x] 冒烟测试（38 项断言）
- [x] CMake 构建跑通，四个依赖全部探测到
- [x] FFmpeg 解码后端
- [x] FFmpeg 换成自编译的音频专用版（4 个 DLL 合计 2.07 MB，见 [Dependencise.md](Dependencise.md) §6）
- [x] miniaudio 输出适配层，共享 / 独占 / 位精确三档
- [x] Core 播放器 `mp3::Player`（解码线程 + 环形缓冲 + 设备回调）
- [x] Qt Quick 最小界面：播放/暂停、进度条、键盘快捷键
- [x] Windows 上出声（`underruns=0`）

完成标准：解码结果与 ffmpeg 逐位一致（六组 `max_abs_diff=0.00000000`）；seek 精确到帧；暂停时位置完全冻结；`ctest` 九套全绿。

## v0.2 — 能听整张专辑（Windows）✅

目标：日常听歌不别扭。

- [x] 环形缓冲丢帧修复：10.000 s 的文件 6.214 s 播完而进度条正确；新增 `core.playback` 测墙钟时间与内容长度。
- [x] 拔耳机不卡死：监听 WASAPI 端点广播（见 [Why.md](Why.md) §2.6）。
- [x] 播放列表（添加、移除、拖拽排序）：`PlaylistStore` + `PlaylistController` + `PlaylistPanel.qml`，表结构见 [DataModel.md](DataModel.md) §2.7。
- [x] 上一首/下一首、随机、循环（单曲/列表）：`PlayQueue` + `RepeatMode{Off,All,One}`，`Ctrl+Left`/`Ctrl+Right`/`S`/`R`。
- [x] 音量（Core 层带渐变）：`core/include/mp3/gain.h` + `core/src/gain.cpp` + `Player::volume()`/`set_volume()`，跨一个设备块线性渐变，31 项断言。
- [x] 元数据读取（TagLib）：标题、艺术家、专辑、时长、封面。读标签 0.06–0.07 ms，在 GUI 线程同步读；封面按需单独取（见 [Why.md](Why.md) §4.6）。
- [x] 播放队列跨重启保留 + 侧栏队列页 + 下一首播放：`PlayQueueStore` 存进 `playlists.db`，单事务整体重写，当前曲按 uid 记；侧栏分「播放列表 / 播放队列」两页签。
- [x] 字体引擎改用 FreeType：落地在 `apps/windows/main.cpp` 的 `configure_font_engine()`，须在 `QGuiApplication` 构造前 `qputenv`；1000 行 68.7 → 48.0 MB、20000 行 80.1 → 63.7 MB；留 `MP3_FONT_ENGINE` 口子，设置界面见 [Todolist.md](Todolist.md)。
- [x] 队列 20000 行加载修复：补 `idx_play_queue_position`。
- [x] 移除「打开文件」按钮与拖放：音频只从侧栏进来（见 [Why.md](Why.md) §7.3）。
- [x] 记住上次的音量、播放模式、窗口布局：音量/循环/随机走 `PlayerController::saveSettings()`，窗口几何走 QML `Settings { category: "window" }`，同一个 `QSettings` 文件；只在关窗时写几何、最大化时不存、恢复前检查那块屏幕还在。
- [x] 键盘快捷键、拖拽进度条时预览时间

界面规则（左栏宽度可拖、窄窗口下曲目表与底栏的退让顺序）见 [WindowsUI.md](WindowsUI.md)。

## v0.3 — 曲库（Windows）

目标：不用每次手动找文件。

- [x] 曲库核心 + 播放列表/播放队列接入：`LibraryStore`、`register_file()`、指纹
- [x] SQLite 媒体库：扫描目录、增量更新、删除失效条目
- [x] 按文件夹/艺术家/专辑/流派/年代浏览：左栏九个分类 + 分组列表
- [x] 搜索（标题、艺术家、专辑）：`LIKE` + 150 ms 防抖，在当前分类的范围内过滤
- [x] 曲库维护：清空曲库 + 「可从磁盘中删除」
- [x] 播放统计（播放次数、播放历史）：`play_history` + `play_stats` + `v_stats`，50% 阈值写入时冻结
- [x] 曲库成为唯一的标签来源：播放列表与队列条目只登记 `track_id`，显示时读 `tracks`；`playlist_items`/`play_queue_sources` 不存标签副本（见 [Why.md](Why.md) §3.2）
- [ ] 封面缓存（缩略图按需生成，不每次读原图）— **v0.3 唯一剩余项**
  当前曲目表是纯文本行、没有网格，不影响已完成的界面；等出现需要缩略图的视图（如专辑网格）再做，缓存键用 `tracks.fingerprint`。

## v0.4 — Android 打通

目标：手机上能听完整一张专辑。**这一步是主线，也是这一版最重的活**（见 [Why.md](Why.md) §6.2）。

- [x] Android 工具链接入（JDK 21 + SDK + NDK + Gradle）
- [x] Kotlin + Compose 工程骨架，Core 经 JNI 薄包装接入：53 个 `Java_com_musicplayer3_audio_NativeBridge_*` 符号，`libmp3jni.so` 进包 4.8 MB
- [x] Material 3 主题（含动态取色）、edge-to-edge + SafeArea：动态取色默认关（见 [Why.md](Why.md) §1.6）
- [x] AAudio 输出后端：经 vendored miniaudio 的 `ma_backend_aaudio`，`OutputBackend::Auto` 先试 AAudio 再退 OpenSL ES；**出声未确认**
- [x] 通过 SAF 访问音乐目录；`Decoder` 支持从文件描述符打开：`Decoder::open_fd` + FFmpeg 自定义 `AVIOContext`，不把文件拷进缓存
- [x] 后台播放：`MediaSessionService` + 前台服务；切后台/熄屏/锁屏均连续播放
- [x] Media3 `SimpleBasePlayer` 接入：通知栏、锁屏、蓝牙耳机按键、耳机拔出暂停由 Media3 接管（见 [Dependencise.md](Dependencise.md) §1.2）
- [x] 手机版 UI：底部导航、大按钮、单手可达；`AppShell` 四入口 + 迷你播放器，曲库、均衡器、统计三页已接真界面，设置页仍是占位
- [x] Android 侧 FFmpeg 交叉编译（NDK）：音频专用 arm64 构建 2.0 MB（见 [Dependencise.md](Dependencise.md) §3.2）
- [x] 移动端曲库扫描：应用内直接 `stat()` 枚举音乐目录，按文件夹/艺术家/专辑/流派浏览，增量扫描与评分都走 Core
  `READ_MEDIA_AUDIO` 下 `opendir`/`stat` 可用（见 [Architecture.md](Architecture.md) §7）；SAF 树枚举留在 [Todolist.md](Todolist.md) 的「未定」项，仅在目录遍历覆盖不到时才做。

## v0.5 — 音质

目标：发烧友愿意用。

- [ ] 10 段图形均衡器 + 预设
  界面与六个预置已经在了（`ui/EqualizerScreen.kt`），参数只存在页面自己的 `remember` 里；缺的是 `core/` 侧的 DSP 图与 JNI。
- [ ] WASAPI 独占模式
- [ ] `BitPerfect` 档：协商失败必须报错，不许静默降级
- [ ] 不同采样率连播时重开流
- [ ] ReplayGain / EBU R128 响度扫描与归一化（用现成实现）
- [ ] gapless 播放
- [ ] 交叉淡化（0–12 秒可调；当前在解码线程做，见 [Why.md](Why.md) §2.10）
- [ ] 输出设备切换、采样率显示
- [ ] DSD：Windows 走 DoP，Android 只转 PCM

## v0.6 — 打磨（两端同步推进）

- [ ] Material 3 完整主题（Windows 端对齐 Android 端的视觉规格）
- [ ] 频谱可视化
- [ ] 歌词（LRC 内嵌/外挂）
- [ ] 睡眠定时器
  播放页的菜单已经能设四档（关闭 / 15 / 30 / 60 分钟），到点 `pause()`；缺的是设置页的持久化与 Windows 端。
- [ ] 多语言（中文、英文）
- [ ] 无障碍（屏幕阅读器、键盘导航全覆盖）

## v1.0 — 发布

- [ ] Windows 安装包（MSI 或便携版 zip）
- [ ] Android APK/AAB（F-Droid 与 GitHub Releases）
- [ ] 自动构建与发布流水线（两条）
- [ ] 用户文档

## 明确不做

- **串流与云端曲库。** 两端各自维护本地库，不做服务端。
- **在线音乐服务集成。** 不做 Spotify/网易云之类的对接。
- **视频播放。** 只做音乐。
- **社交功能。** 不做分享、评论、关注。

## 技术债与已知取舍

| 事项 | 现状 | 何时处理 |
| --- | --- | --- |
| 无 CTest 之外的测试框架 | 手写断言 | — |
| 无持续集成 | — | — |
| 交叉淡化在解码线程做 | 占用解码线程 | v0.6 若成为瓶颈再移到混音线程 |
| DSD 原生输出 | 不做：Windows DoP、Android 转 PCM | 不处理 |
| `.dff`（DSDIFF）容器 | 未支持：FFmpeg 9.1 无 DSDIFF 解复用器，`.dff` 已从扩展名列表移除（`.dsf` 可用） | 未定（需自写解复用器或找第三方实现） |
| 跨采样率边界无法 gapless | 采样率优先于 gapless | 不处理 |
| Android bit-perfect | 设备特性可选，绝大多数手机不支持 | 遥不可期 |
| **两套 UI 的一致性维护** | 靠一份集中设计规格约束 | 持续；每次加功能都要过两端 |
| Windows 端 FFmpeg 自编译 | 已完成：2.07 MB | 已完成 |
| Android 端 FFmpeg 交叉编译 | 已完成：arm64 2.0 MB | 已完成 |
| 体积预算 | Android APK ≤ 20 MB、Windows 包 ≤ 40 MB | 每版发布前量一次（[Dependencise.md](Dependencise.md) §3） |
