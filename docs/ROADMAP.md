# 路线图

版本按"能听 → 好听 → 好用"推进。每个版本结束时软件都是可用的，不是半成品。

**两端各用各的原生 UI 技术栈**：Windows = Qt 6 Quick / QML，Android = Kotlin + Jetpack Compose + Material 3。Core 层一份共用（见 [ARCHITECTURE.md](ARCHITECTURE.md) §9）。

**主次关系**：当必须在两端之间做取舍时，Android 的权重更高；但这不是让 Windows 委曲求全。之所以 v0.1/v0.2 先在 Windows 上出声，纯属工程原因——开发机是 Windows，没有能出声的东西就没法调试解码器。

## v0.1 — 最小可听 ✅ 已完成（2026-11-26）

目标：打开一个音频文件，听到声音。

- [x] Core 层接口定义（`Status`、`AudioFormat`、`Decoder`、`AudioOutput`）
- [x] Null 输出后端（按墙钟速度渲染，可在无声卡环境测试）
- [x] 冒烟测试（38 项断言）
- [x] CMake 构建脚本跑通（首次真实 configure，四个依赖全部探测到）
- [x] FFmpeg 解码后端（开发期用 MSYS2 大包，9.1）
- [x] FFmpeg 换成自编译的音频专用版（2026-11-28，4 个 DLL 合计 2.07 MB，减少 92%）
- [x] 输出后端：miniaudio 适配层，共享 / 独占 / 位精确三档
- [x] Core 层播放器 `mp3::Player`（解码线程 + 环形缓冲 + 设备回调）
- [x] Qt Quick 最小界面：打开文件、播放/暂停、进度条、键盘快捷键
- [x] Windows 上能听到声音（`underruns=0`）

验收时实际验证过的（不是"看起来对"）：解码结果与 ffmpeg 逐位一致（六组 `max_abs_diff=0.00000000`）；seek 精确到帧；暂停时位置完全冻结；`ctest` 全绿（现在是九套）。


## v0.2 — 能听整张专辑（Windows）

目标：日常听歌不别扭。

- [x] 修掉环形缓冲丢帧（播放"加速 + 破音"的根因）— 2026-11-27 完成
  `FrameRing::write()` 是部分写语义（生产者不能阻塞音频回调，这是对的），但两处调用都忽略了返回值，环满时把没写进去的帧**直接丢弃**。解码器按 MP3 帧粒度交付（实测 ~1254 帧/次）、设备按 480 帧消费，不整除 → 环几乎总是接近满 → 这是常见路径而非边界。症状：10.000 s 的文件 6.214 s 就播完（丢 3.76 s 音频），进度条却是对的，听感是明显加速加破音（逐块拟合出 30 ms 周期的相位断裂，FFT 出现 431.4 / 467.65 Hz 两根边带）。修法是加 carry 缓冲保留没进环的尾巴，下次写之前先补完；`poll()` 也改成 carry 未清空时不报 EOS。修后同一段 440 Hz 采集是 440.01 Hz、相关系数 0.999、边带完全消失；293.427 s 的 FLAC 播了 293.402 s。
  **为什么原有单测全绿也没发现**：没有测试量"墙钟时间 vs 内容长度"，解码与设备各自都是对的。新增 `core.playback` 专门堵这个洞。
- [x] 拔耳机不再卡死：监听 WASAPI 端点广播 — 2026-11-27 完成
  `core/src/backend/miniaudio/ma_output.cpp` 的 `EndpointWatcher`（`IMMNotificationClient`）订阅 `OnDefaultDeviceChanged` / `OnDeviceStateChanged` / `OnDeviceRemoved`；默认设备一变就由 `Player::Impl::handle_device_change()` 在控制线程重建输出流并回到原位置。**为什么必须自己监听**：miniaudio 的 `ma_device_stop__wasapi_nolock()` 直接 `return MA_SUCCESS` 不发 `stopped`，`ma_device_reroute__wasapi()` 失败时只打日志不发 `rerouted` —— 拔耳机对上层完全静默。**不用心跳**（第一版已删）。新增 `AudioOutput::can_detect_device_changes()` / `Player::can_detect_device_changes()` 让调用方能区分"什么都没发生"与"这个后端根本没在监听"。
- [x] 播放列表（添加、移除、拖拽排序）— 2026-11-27 完成
  Core 层 `PlaylistStore`（`core/include/mp3/playlist.h`）+ App 层 `PlaylistController`（两个 `QAbstractListModel`）+ `PlaylistPanel.qml` 侧栏。表结构照 [DATA_MODEL.md](DATA_MODEL.md) §2.7 建，v0.3 曲库落地时不用改表。五个实现要点：①**文件路径放设备私有侧表** `playlist_item_sources`，不能放进参与同步的条目行；②**顺序用稀疏 `order_key`**（间隔 1024），移动一条是单次 UPDATE，只有中点插到没有间隙时才整表重编号；③**每次改动后整体重查 SQLite**，不做增量维护模型——几十行全量重载是微秒级，换来"模型与数据库不可能不一致"；④**拖拽是两步手势**（按下记起点、移动只更新落点线、松手才提交）；⑤**从列表点一行 ≠ 打开一个文件**：`openFile()` 会把所在文件夹设成队列（文件管理器双击需要），列表里点一行则用 `playWithQueue(paths, index)` 显式给队列，next/previous 才跟着用户正在看的列表走。丢失文件的条目仍显示但不进队列——塞进队列会变成播放中的静默停顿。
  **加歌只有一条路（2026-11-28 改）**：从队列页或播放列表页多选后右键「添加到播放列表」。原来有个「添加」按钮开文件选择器，一次只能挑一个文件，而且会把列表里已有的歌再加一遍——`addUrls()` 只按后缀过滤，从不判重。现在选择器整条路径删掉。判重**按路径**：`PlaylistStore::add_items()` 一次 SELECT 出全部现有路径进 `unordered_set`，整批单事务，用 `AddItemsResult{added, duplicate, no_path}` 回报并拼成「已添加 N 条，跳过：已存在 N 条，N 条没有文件路径」（静默跳过会让用户以为加进去了）。不用内容指纹——读指纹要读文件，而"同一首歌"在这里只意味着同一个文件。路径必须由控制器 `QFileInfo::absoluteFilePath()` 归一化后再入库，否则相对与绝对路径会让同一文件进两次。
- [x] 上一首/下一首、随机、循环（单曲/列表）— 2026-11-26 完成
  Core 层 `PlayQueue`（`core/include/mp3/play_queue.h`，`RepeatMode{Off,All,One}`）+ 界面上的四个按钮与 `Ctrl+Left`/`Ctrl+Right`/`S`/`R`。打开文件时把**所在文件夹**设为队列，自然排序（"Track 2" 在 "Track 10" 之前）。**洗牌是生成一次顺序并保存**，不是每次随机取——后者会重复刚播过的歌，且"上一首"回不到真正的上一首。三个实现要点：①循环 `One` 时"播完自动下一首"要原地重播，手动点下一首才换曲，所以 `next(bool manual)` 带参数；②**"播完"与"用户暂停"必须分开判**，否则在结尾附近暂停会被当成播完而跳下一首；③队首按"上一首"回到当前曲开头，这是所有播放器的共识。
- [x] 音量（Core 层带渐变）— 2026-11-26 完成
  `core/include/mp3/gain.h` + `core/src/gain.cpp`，`Player::volume()`/`set_volume()`。增益平凡、"不产生咔哒"才是难点，所以变化跨一个设备块（约 10 ms）线性渐变。做成自由函数而不是成员方法：算术才是有风险的部分（四种采样格式、两端饱和），也是唯一能脱离声卡做单测的部分（31 项断言）。三个必须记住的细节：U8 的静音是 **128 不是 0**（搞错不是削波而是直流偏置，听起来是低频嗡嗡声）；`s32` 必须用 double 算 `llround`；增益等于 1.0 时直接返回不乘，保持采样逐位一致。
- [x] 元数据读取（TagLib）：标题、艺术家、专辑、时长、封面 — 2026-11-26 完成
  四个实现要点：①封面不做 `TrackMetadata` 成员（一张 18–42 KB，一万首白占几百 MB）；②Windows 上 `TagLib::FileName` 用 `char*` 构造走 ANSI 码页，**UTF-8 路径必失败**，必须自己转 UTF-16；③`FileName` 既不可默认构造也不可赋值，只能返回临时对象；④读标签实测只要 0.06–0.07 ms，所以在 GUI 线程同步读，不另开线程。
- [x] 播放队列跨重启保留 + 侧栏队列页 + 下一首播放 — 2026-11-27 完成
  Core `PlayQueueStore`（`core/include/mp3/play_queue_store.h`，存进**同一个 `playlists.db`**，单事务整体重写、当前曲按 uid 记）+ `QueueListModel` + `QueuePanel.qml`，侧栏改成「播放列表 / 播放队列」两页签。队列条目缺失文件时变灰不播，右键提供「下一首播放」与「添加到播放队列」。**四个关键取舍**：①保存是整体重写而不是增量——增量是给同步合并用的，队列不同步、没有合并，几千行重写约 1 ms；②加载时**不校验文件是否存在**（一堆已经搬走的文件必须仍能加载，缺失是界面问题不是丢队列的理由），恢复时也**不自动播放**；③「add to queue」与「play next」是两个不同调用（`append()` vs `insert_after_current()`），`play_next` 播它期间仍在队列里、离开时才 erase；④界面只给 `play_next` 上色，四种 origin 都上色要用户记四套规则。**四个真缺陷是这一轮修掉的**：重启后显示「尚未打开文件」（只恢复了队列没恢复标签）、重启后封面是空方块（队列恢复跑在 `setCoverProvider()` 之前，新增 `metadata_path_`）、空队列提示被 `ListView` 挤到底部、`make_queue_entry()` 用 `has_tags()` 做门导致裸 WAV 时长永远是 0。另：**目录可写性不能用 `QDir::mkpath()` 判断**（对已存在但不可写的目录仍返回成功，而 SQLite 要在库旁建 `-wal`/`-shm`），改为真建临时文件再删。
- [x] 字体引擎改用 FreeType，压掉缺字形时的字体库扫描 — 2026-11-28 完成
  Qt 的 Windows 平台插件默认用 DirectWrite；某个控件要渲染它当前字体没有的字形时，DirectWrite 会让 Qt 扫描并注册整个字体目录。实测一行标题里出现一个 `U+266F`（♯）：私有工作集 **+18 MB**、句柄 **+400**、多注册 **217 个字体族**，而**与行数无关**——1 行和 1000 行代价一样，所以这不是"队列太大的问题"。触发码位实测为 ♯/∀/罗马数字/emoji，`☆ △ π é` 不触发。改 FreeType 后 1000 行真实标题 68.7 → 48.0 MB、5000 行 69.2 → 52.0 MB、20000 行 80.1 → 63.7 MB，对照截图（emoji 与中文都在）无可辨差异。落地在 `apps/windows/main.cpp` 的 `configure_font_engine()`，必须在 `QGuiApplication` 构造之前 `qputenv`，平台插件只读一次。因为这是换掉 Qt 的一个后端，留了切回 DirectWrite 的口子：`MP3_FONT_ENGINE` 环境变量 > 已显式指定的 `QT_QPA_PLATFORM` > 设置键 `ui/font_engine` > 默认 freetype（设置界面见 TODOLIST T-B27）。试过但更差、已回滚：只给一个 `Label` 指定字体族（其他控件仍触发扫描）、全局 `setFont().setFamilies()`（Material 各控件自己设 font，实测反而涨到 66.9 MB）、改用 `Noto Sans SC`（有效但非所有 Windows 都装了）。
- [x] 修掉队列 20000 行加载失败 — 2026-11-28 完成
  `PlayQueueStore::load()` 的 `ORDER BY q.position` 没有索引，SQLite 会建临时排序文件；临时目录不可用时整条查询失败，报的是误导性的 `unable to open database file`，队列直接变空且界面无提示。加 `idx_play_queue_position` 索引后 20000 行正常加载。
- [x] 移除「打开文件」按钮与拖放 — 2026-11-27 完成
  音频只从侧栏进来。原来的「打开文件」把单个文件变成它所在文件夹的队列，等于第二个看不见的"我在听什么"，与侧栏的队列语义打架。命令行参数当时保留（测试要用），后来在 T-C13 收敛加歌入口时一并删除。
- [x] 记住上次的音量、播放模式、窗口布局 — 2026-11-26 完成
  音量、循环档位、随机开关走 `PlayerController::saveSettings()`/`loadSettings()`，窗口几何走 QML 的 `Settings { category: "window" }`，两者落在同一个 `QSettings` 文件里。三条关键取舍：①**只在关窗时写几何**，拖动中写会把配置文件刷成几十次每秒；②**最大化时不存几何**，否则取消最大化会得到全屏大小的矩形；③恢复位置前检查那块屏幕还在，否则拔掉显示器后窗口开在屏幕外、拖不回来。读到的坏值（配置文件是可手改的文本）做 `clamp` 而非报错，写失败静默继续——丢一个偏好不该变成播放错误。
- [x] 键盘快捷键（空格播放/暂停、方向键跳转）— v0.1 已顺手做完
- [x] 拖拽进度条时预览时间，松开才真正 seek — v0.1 已顺手做完
- [x] **FFmpeg 改为自编译的音频专用版**（见 [DEPENDENCIES.md](DEPENDENCIES.md) §6）— 2026-11-28 完成，与 v0.1 的大包构建做过 A/B 比对

**侧栏的两套布局**：底栏有约 470 px 的硬下限，250 + 470 = 720，所以窗口宽度低于 760 px 时侧栏不再占布局、改为浮在播放器上（抽屉式），且首次变窄时自动收起。侧栏内分「播放列表」与「播放队列」两页，工具栏右侧的「队列 N」同时是页签与计数。

**这一轮顺带定下的界面规则**：底栏在最小窗口（620 px）下按固定优先级退让——先隐藏音量滑块（<900 px），再隐藏队列位置与采样率那行（<760 px），间距从 14 收到 10/6，最后才让进度条从 140 收到 90 px；标题列始终保底 130 px，因为"看不到在放哪首歌"比"少一个音量条"更糟。另有一条实测结论：喇叭图标（U+1F507–U+1F50A）**不在 `Segoe UI Symbol` 里**，会回退到 `Segoe UI Emoji`，所以音量标签用「音量」两个字而不是字形。

## v0.3 — 曲库（Windows）

目标：不用每次手动找文件。

- [x] 曲库核心 + 播放列表/播放队列接入（2026-11-29，`LibraryStore`、`register_file()`、指纹、条目只存 `track_id`；界面未做）
- [x] SQLite 媒体库：扫描目录、增量更新、删除失效条目（T-C14，2026-11-29 完成；设置页「曲库」可添加文件夹、三态勾选、立即扫描）
- [x] 按文件夹/艺术家/专辑/流派/年代浏览（T-H20，2026-11-30 完成；左栏九个分类 + 分组列表，另有艺术家专辑与星级）
- [x] 搜索（标题、艺术家、专辑）（T-H20，2026-11-30 完成；`LIKE` + 150 ms 防抖，叠加在当前分类上而非替换）
- [x] 曲库维护：清空曲库 + 「可从磁盘中删除」（T-C16，2026-11-30 完成；`clear_library()` 删 `tracks`/`albums`/`artists` 三表、其余靠级联，保留文件夹选择/播放列表/队列/评分/播放历史，提交后事务外 `VACUUM`；删除曲目可选连源文件一起删，先删行后删文件，设置默认关）
- [ ] 封面缓存（缩略图按需生成，不每次读原图）——**v0.3 唯一剩余项**。当前曲目表是纯文本行、没有网格，所以这条不影响已完成的界面；等出现需要缩略图的视图（如专辑网格）再做，缓存键用 `tracks.fingerprint`，实测数据见 TODOLIST T-B08
- [x] 播放统计（播放次数、最近播放）（T-H22，2026-11-30 完成；`play_history` + `play_stats` + `stats_hidden` + `v_stats`，50% 阈值写入时冻结，最近播放页列表/日历双视图，统计页总量 + 最常听榜单，排行榜条目右键可隐藏）
- [x] **曲库成为唯一的标签来源**（T-C13，2026-11-29 完成）：建表按 [DATA_MODEL.md](DATA_MODEL.md) §2.2–2.5 一次建全 `artists` + `albums` + `tracks` + `track_files`，不建临时简化版（`tracks` 的 `album_id`/`primary_artist_id` 是外键，先放纯文本列再拆表等于 schema 改两次）；`artists`/`albums` 的 `pinyin_key` 与 `tracks.work_key` 可留 NULL 等扫描器填，`tracks.fingerprint` 不行（`NOT NULL UNIQUE`）。播放列表与播放队列不再各存一份标签，条目只登记 `track_id`，显示时读 `tracks`；`play_queue_sources` 的 `title`/`artist`/`album`/`duration_ms` 四列删除（v0.2 已建表，需迁移）。
  - 列表→列表用**复制**不用引用（被引用的列表没同步到本机时引用悬空）；队列↔列表互拷先回曲库取曲目再复制；登记找不到时**失败并提示「曲库无相应条目！」**。
  - `ref_title`/`ref_artist`/`ref_album` 保留作**同步兜底**（对端没有这条文件时显示歌名而非空白，曲库不同步见 T-E14）。`register_file()` 只在加入播放队列/播放列表时调用，不对"任何进入应用的文件"执行；已登记的文件只查 `track_files` 不读盘，未登记的走扫描器同一套入库流程（含算指纹）。
  - **命令行添加歌曲一并删除**：`mp3_windows_app.exe <文件>` 是"音频只从侧栏进来"的唯一例外，入口收敛后没有存在理由。
  - 现有数据的迁移**不做**：库里旧条目没有 `track_id`，届时按兜底规则用 `ref_*` 显示，能看不能拷。

## v0.4 — Android 打通

目标：手机上能听完整一张专辑。**这一步不是"移植"，是主线，而且是这一版最重的活。**

- [x] Android 工具链接入（JDK 21 + SDK + NDK + Gradle）（2026-12-04）
- [x] Kotlin + Compose 工程骨架，Core 经 JNI 薄包装接入（2026-12-04；16 个 `Java_com_musicplayer3_audio_NativeBridge_*` 符号，`libmp3jni.so` 7.8 MB）
- [x] Material 3 主题（含动态取色）、edge-to-edge + SafeArea（2026-12-04）
- [x] AAudio 输出后端（2026-12-04；经 vendored miniaudio 的 `ma_backend_aaudio`，`OutputBackend::Auto` 在 Android 上先试 AAudio 再退 OpenSL ES）——**未在真机上验证出声**
- [x] 通过 SAF 访问音乐目录；`Decoder` 支持从文件描述符打开（2026-12-04；`Decoder::open_fd` + `Player::open_fd`，FFmpeg 后端用 `dup()` 包自定义 `AVIOContext`；App 侧 `openUri` 走 `ContentResolver.openFileDescriptor`，不再把文件拷进缓存）
- [x] 后台播放：`MediaSessionService` + 前台服务（2026-12-04；`PlaybackService` + `CorePlayer`，前台服务类型 `mediaPlayback`，切后台/熄屏/锁屏均连续播放）
- [x] **Media3 `SimpleBasePlayer` 接入**：把播放/暂停/seek/位置转发给 C++ 引擎，通知栏、锁屏、蓝牙耳机按键、耳机拔出暂停由 Media3 接管（见 [DEPENDENCIES.md](DEPENDENCIES.md) §3.2）（2026-12-04；真机验证通知栏显示标题/进度、通知按钮与 `KEYCODE_MEDIA_PLAY/PAUSE` 双向可控、重开 App 后进度与状态从服务恢复）
- [x] 手机版 UI：底部导航、大按钮、单手可达（2026-12-04；`AppShell` 四入口 `NavigationBar`（库/播放/搜索/设置）+ 迷你播放器，`PlayerScreen` 按纵横比切横竖两种布局，三个非播放页暂为占位）
- [ ] 移动端曲库扫描：应用内直接 `stat()` 枚举 `/storage/emulated/0/Music`（不是 SAF 树枚举——实测 `READ_MEDIA_AUDIO` 下 `opendir`/`stat` 完全可用，见 [ARCHITECTURE.md](ARCHITECTURE.md) §7、T-B36；`SAF` 树枚举退为[「未定」项](TODOLIST.md)，仅在目录遍历覆盖不到时才做）
- [x] Android 侧 FFmpeg 交叉编译（NDK）（2026-12-04；音频专用 arm64 构建 2.0 MB，见 [DEPENDENCIES.md](DEPENDENCIES.md) §6.2）

> 为什么这一版最重：Android 的坑（SAF、前台服务、MediaSession、JNI、交叉编译）全部集中在**平台集成层**，跟播放引擎的复杂度不在一个维度上，但**发现得越晚，返工越贵**。如果等 UI 和曲库都按桌面形态做完再上手机，"手机是主线"这句话就变成了事后重构。

## v0.5 — 音质

目标：发烧友愿意用。

- [ ] 10 段图形均衡器 + 预设
- [ ] WASAPI 独占模式
- [ ] `BitPerfect` 档（见 T-B15）：协商失败必须报错，不许静默降级
- [ ] 不同采样率连播时重开流（方案 A，见 T-B16）
- [ ] ReplayGain / EBU R128 响度扫描与归一化（用现成实现，不自写）
- [ ] gapless 播放
- [ ] 交叉淡化（0–12 秒可调）
- [ ] 输出设备切换、采样率显示
- [ ] DSD：Windows 走 DoP，Android 只转 PCM

## v0.6 — 打磨（两端同步推进）

- [ ] Material 3 完整主题（Windows 端对齐 Android 端的视觉规格）
- [ ] 频谱可视化
- [ ] 歌词（LRC 内嵌/外挂）
- [ ] 睡眠定时器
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
- **单一 UI 代码库跑两端。** 已定案用两套原生 UI（理由见 ARCHITECTURE §9），代价是维护两遍一致性，这一点是清楚的取舍而非疏忽。

## 技术债与已知取舍

| 事项 | 现状 | 何时处理 |
| --- | --- | --- |
| 无 CTest 之外的测试框架 | 手写断言 | v0.2 后视需要引入 Catch2 |
| 无持续集成 | — | v0.1 完成时加 GitHub Actions |
| 交叉淡化在解码线程做 | 简单但占用解码线程 | v0.6 若成为瓶颈再移到混音线程 |
| DSD 原生输出 | 不做：Windows DoP、Android 转 PCM | 不处理 |
| `.dff`（DSDIFF）容器 | 未支持：FFmpeg 9.1 无 DSDIFF 解复用器，`.dff` 已从扩展名列表移除（`.dsf` 可用） | 未定（需自写解复用器或找第三方实现，见 [TODOLIST.md](TODOLIST.md) 「未定」） |
| 跨采样率边界无法 gapless | 有意接受：采样率优先于 gapless | 不处理 |
| Android bit-perfect | 设备特性可选，绝大多数手机不支持 | 遥遥无期（T-B17） |
| **两套 UI 的一致性维护** | 靠一份集中设计规格约束 | 持续；每次加功能都要过两端 |
| Windows 端 FFmpeg 自编译 | 已完成：2.07 MB | 已完成（2026-11-28） |
| Android 端 FFmpeg 交叉编译 | 未开始 | v0.4 |
| 体积预算 | Android APK ≤ 20 MB、Windows 包 ≤ 40 MB | 每版发布前量一次（[DEPENDENCIES.md](DEPENDENCIES.md) §6） |
