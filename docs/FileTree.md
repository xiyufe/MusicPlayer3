# 源代码树

每个文件实现了什么。每个条目由三段组成：实现（链到源码，引号内是接口摘要）、`How`（实现方式）、`Why`（取舍依据）。

路径相对于本文档所在的 `docs/`。

---

## 根

- [CMakeLists.txt](../CMakeLists.txt "顶层构建脚本：C++20、产物落 bin/ 与 lib/、`MP3_BUILD_TESTS` 开关")、[How](How.md#1-构建与运行)
- [LICENSE](../LICENSE "GPL-3.0 全文")、[Why](Why.md#55-gpl-30)
- [README.md](../README.md "安装、构建、运行步骤")
- [.gitignore](../.gitignore "构建产物、第三方预编译库的例外、本地样本与测试数据")
- [.gitattributes](../.gitattributes "换行符统一为 LF、Windows 脚本保留 CRLF、二进制文件原样存储")

---

## third_party/

源码或预编译产物，逐项说明见 [Dependencise.md](Dependencise.md)。

- `utf8proc/` — 以源码形式编入的 Unicode 归一化与大小写折叠
- `sqlite/` — 合并版 SQLite 源文件
- `miniaudio/` — 单头文件音频设备库
- `taglib/` — 标签读取，Android 侧从源码构建
- `ffmpeg-audio/` — 自编译的音频专用 FFmpeg，含 Windows 与 Android arm64 两套产物

---

## core/include/mp3/

公开头文件。不依赖 Qt，不出现第三方类型。

- [core.h](../core/include/mp3/core.h "`ErrorCode` 枚举、`Status`（返回值式错误）、`make_error()`、`end_of_stream()`、`version_string()`、`MP3_API` 导出宏")、[Why](Why.md#24-错误用返回值)
- [audio_format.h](../core/include/mp3/audio_format.h "`SampleFormat`、`ChannelLayout`、`AudioFormat`；`bytes_per_sample()`、`channel_count()`、`frames_to_ns()`、`ns_to_frames()`")、[Why](Why.md#23-管线内部统一-f32)、[Why](Why.md#22-时间单位用帧)
- [decoder.h](../core/include/mp3/decoder.h "`Decoder`（`open`/`read`/`seek`/`close` 单线程契约）、`AudioBuffer`、`StreamInfo`、`DecoderOptions`；`create_decoder()`、`create_decoder_fd()`、`supported_extensions()`、`is_extension_supported()`、`is_file_supported()`")、[How](How.md#38-解码后端)
- [audio_output.h](../core/include/mp3/audio_output.h "`OutputMode`（Shared/Exclusive/BitPerfect）、`OutputBackend`、`DeviceInfo`、`OutputStats`、`AudioOutput`；`create_audio_output()`")、[How](How.md#37-输出后端)、[Why](Why.md#25-用-miniaudio-而不是手写-wasapi)
- [player.h](../core/include/mp3/player.h "`Player`：`open`/`open_fd`/`play`/`pause`/`seek`/`close`/`poll`/`set_volume`/`position`/`duration`/`set_output_mode`")、[How](How.md#31-线程模型)
- [gain.h](../core/include/mp3/gain.h "`apply_gain()`、`apply_gain_ramp()`，四种采样格式 × 两端饱和")、[How](How.md#36-音量)、[Why](Why.md#27-音量变化要渐变)
- [metadata.h](../core/include/mp3/metadata.h "`TrackMetadata`、`AudioProperties`、`CoverArt`；`read_metadata()`、`read_cover()`")、[How](How.md#42-注册一个文件)、[Why](Why.md#46-封面不进-trackmetadata)
- [fingerprint.h](../core/include/mp3/fingerprint.h "`AudioRange`；`locate_audio_range()`、`compute_fingerprint()`")、[How](How.md#44-指纹)、[Why](Why.md#310-指纹对音频区间取头尾)
- [text_normalize.h](../core/include/mp3/text_normalize.h "`normalize_name()`、`make_work_key()`、`make_pinyin_key()`、`has_han_characters()`")、[How](How.md#47-文本归一化)、[Why](Why.md#38-pinyin_key-是存储列)
- [library.h](../core/include/mp3/library.h "`LibraryStore`（注册、浏览、查询、评分、删除）、`TrackInfo`、`TrackQuery`、`LibraryGroup`、`LibraryFolderEntry`、`GroupKind`、`TrackSort`、`TrackFilter`、`RegisterResult`")、[How](How.md#42-注册一个文件)、[Why](Why.md#32-标签只在曲库存一份)
- [library_folders.h](../core/include/mp3/library_folders.h "`LibraryFolder`、`FolderCheckState`；`normalize_folder_path()`、`folder_path_key()`、`folder_is_descendant()`")、[How](How.md#46-文件夹三态)、[Why](Why.md#320-音乐文件夹用最长前缀匹配)
- [library_scanner.h](../core/include/mp3/library_scanner.h "`LibraryScanner`（`enumerate()`/`ingest()`/`scan()`）、`ScanPhase`、`ScanProgress`、`ScanResult`、`ScannedFile`")、[How](How.md#45-扫描)、[Why](Why.md#44-enumerate-与-ingest-拆开)
- [playlist.h](../core/include/mp3/playlist.h "`PlaylistStore`、`PlaylistInfo`、`PlaylistItem`、`AddItemsResult`；`make_uid()`、`now_ms()`")、[How](How.md#51-播放列表)、[Why](Why.md#39-稀疏-order_key)
- [play_queue.h](../core/include/mp3/play_queue.h "`PlayQueue`、`QueueEntry`、`RepeatMode`、`QueueOrigin`；`origin_name()`、`parse_origin()`")、[How](How.md#52-播放队列内存)、[Why](Why.md#28-洗牌生成一次顺序)、[Why](Why.md#339-origin-四值)
- [play_queue_store.h](../core/include/mp3/play_queue_store.h "`PlayQueueStore`：`load()`/`save()`/`describe()`")、[How](How.md#53-播放队列持久化)、[Why](Why.md#76-队列保存是整体重写)
- [play_stats.h](../core/include/mp3/play_stats.h "`PlayStatsStore`、`PlayRecord`、`RecordResult`、`PlayHistoryRow`、`PlayCalendarDay`、`PlayTotals`、`PlayTopEntry`、`PlayEndReason`；`local_day_of()`")、[How](How.md#6-统计)、[Why](Why.md#312-play_stats-用双主键)
- [settings.h](../core/include/mp3/settings.h "`SettingsStore`、`SettingScope`；`settings_encode_bool/int/string()`")、[How](How.md#7-设置)、[Why](Why.md#335-设置分-shared-与-device)

---

## core/src/

- [core.cpp](../core/src/core.cpp "`version_string()` 与错误码文案表")
- [audio_format.cpp](../core/src/audio_format.cpp "`to_string(SampleFormat)` / `to_string(ChannelLayout)`、帧与纳秒互转")
- [decoder.cpp](../core/src/decoder.cpp "`create_decoder()`、`create_decoder_fd()`、扩展名表、`classify_head()` 按文件头分派、`is_file_supported()`；无后端时的桩实现")、[How](How.md#38-解码后端)、[Why](Why.md#45-按文件头判格式)
- [audio_output.cpp](../core/src/audio_output.cpp "`create_audio_output()` 按后端分派；`NullOutput` 按墙钟节奏渲染")、[How](How.md#37-输出后端)
- [player.cpp](../core/src/player.cpp "`Player::Impl`：`FrameRing`、carry 缓冲、`decode_loop()`、`render()`、`handle_device_change()`、`recover_device()`、`open_fd()`")、[How](How.md#32-环形缓冲)、[Why](Why.md#21-设备即时钟)、[Why](Why.md#26-监听端点广播而不是心跳)
- [gain.cpp](../core/src/gain.cpp "`apply_gain()` / `apply_gain_ramp()`，U8 静音值 128、`s32` 走 double")、[How](How.md#36-音量)
- [metadata.cpp](../core/src/metadata.cpp "`read_metadata()` / `read_cover()` 的分派与缺后端时的降级")、[Why](Why.md#51-只有一个元数据后端)
- [fingerprint.cpp](../core/src/fingerprint.cpp "`locate_audio_range()` 剥 ID3v2/ID3v1/Lyrics3v2/APEv2，按 FLAC/MP4/Ogg 分派取音频区间；`compute_fingerprint()` 对首尾各一窗口取 SHA-256")、[How](How.md#44-指纹)、[Why](Why.md#310-指纹对音频区间取头尾)
- [sha256.cpp](../core/src/sha256.cpp "`Sha256` 增量摘要与 `sha256_hex()`，无第三方依赖")、[Why](Why.md#353-指纹与路径时间标签无关)
- [text_normalize.cpp](../core/src/text_normalize.cpp "`normalize_name()`、`make_work_key()`、`make_pinyin_key()`、`has_han_characters()`")、[How](How.md#47-文本归一化)、[Why](Why.md#350-名称归一化只做五步)
- [pinyin_data.cpp](../core/src/pinyin_data.cpp "6763 字拼音表：2 字节音节编号 + 音节字符串池 + 偏移表")、[Why](Why.md#38-pinyin_key-是存储列)
- [library_schema.h](../core/src/library_schema.h "全部 DDL：`artists`、`albums`、`tracks`、`track_files`、`track_artists`、`tracks_search`、`track_ratings`、`meta`、`settings`、`library_folders`、`play_history`、`play_stats`、`stats_hidden`、`v_stats`")、[How](How.md#41-表结构)
- [library.cpp](../core/src/library.cpp "`LibraryStore`：`register_file()`、`find_track_by_path()`、`find_track_by_fingerprint()`、`load_groups()`、`load_subfolders()`、`load_folder_roots()`、`folder_summary()`、`query_tracks()`、`load_track()`、`load_tracks()`、`track_count()`、`set_track_rating()`、`delete_tracks()`、`clear_library()`")、[How](How.md#43-浏览查询)、[Why](Why.md#329-登记时先查路径)
- [library_folders.cpp](../core/src/library_folders.cpp "`LibraryFolderRules` / `LibraryFolderStore`；`set_checked()` 写节点时先删其下所有显式节点")、[How](How.md#46-文件夹三态)
- [library_scanner.cpp](../core/src/library_scanner.cpp "`enumerate()` 只 `stat()` 不写库；`ingest()` 单事务对账：全部标 absent → 按路径恢复 → 按 (size, mtime) 认重命名 → 注册新文件 → 刷 `has_local_file`")、[How](How.md#45-扫描)、[Why](Why.md#327-重命名识别在-upsert-之前)
- [playlist.cpp](../core/src/playlist.cpp "`PlaylistStore`：列表 CRUD、`add_items()` 批量判重、`move_item()` 中点插入、间隙耗尽整表重编号")、[How](How.md#51-播放列表)、[Why](Why.md#39-稀疏-order_key)
- [play_queue.cpp](../core/src/play_queue.cpp "`PlayQueue`：`order_` 是 `items_` 的排列，`reshuffle()` 保当前曲在前，`advance_round()` 一轮结束重排")、[How](How.md#52-播放队列内存)、[Why](Why.md#28-洗牌生成一次顺序)
- [play_queue_store.cpp](../core/src/play_queue_store.cpp "单事务整体重写；`load()` 对无 `track_id` 的旧行按路径补注册")、[How](How.md#53-播放队列持久化)
- [play_stats.cpp](../core/src/play_stats.cpp "`record_play()`、`load_history()`、`load_calendar()`、`totals()`、`top_played()`、`hide_from_stats()`、`delete_history_entry()`；`local_day()` 注册为 SQLite 函数")、[How](How.md#6-统计)、[Why](Why.md#348-时区分桶必须用自定义函数)、[Why](Why.md#341-counted-不由-end_reason-决定)
- [settings.cpp](../core/src/settings.cpp "值以 JSON 标量存 TEXT 列；`meta.device_id` 由本 store 铸造")、[How](How.md#7-设置)
- [fs_util.cpp](../core/src/fs_util.cpp "UTF-8 路径打开文件、`file_stat()`、`read_at()`、`list_directory()`，两端共用")、[Why](Why.md#337-路径比较只折叠-ascii-大小写)
- [fs_util.h](../core/src/fs_util.h "`open_utf8_file()`、`close_file()`、`file_size_of()`、`FileStat`、`file_stat()`、`read_at()`、`DirEntry`、`list_directory()`")
- [sqlite_util.h](../core/src/sqlite_util.h "`db_error()`、`Stmt`（prepare/finalize 的 RAII、绑定与取值）、`Database` 封装")
- [sha256.h](../core/src/sha256.h "`Sha256`（`update`/`finish`/`reset`，`kDigestBytes = 32`）与 `sha256_hex()` 声明")
- [pinyin_data.h](../core/src/pinyin_data.h "拼音表的外部符号：`kPinyinBase`、`kPinyinCount`、`kNoSyllable`、`kSyllablePool`、`kSyllableOffsets`、`kPinyinIndex`")

### core/src/backend/ffmpeg/

- [ffmpeg_decoder.cpp](../core/src/backend/ffmpeg/ffmpeg_decoder.cpp "FFmpeg 解码后端；`open_fd` 用 `dup()` 包自定义 `AVIOContext`；单坏帧容错")、[How](How.md#38-解码后端)、[Why](Why.md#52-自编译音频专用-ffmpeg)
- [ffmpeg_decoder.h](../core/src/backend/ffmpeg/ffmpeg_decoder.h "`create_ffmpeg_decoder()` / `create_ffmpeg_decoder_fd()` 声明")

### core/src/backend/miniaudio/

- [ma_impl.cpp](../core/src/backend/miniaudio/ma_impl.cpp "`MINIAUDIO_IMPLEMENTATION` 的唯一编译单元")
- [ma_defines.h](../core/src/backend/miniaudio/ma_defines.h "关闭用不到的后端，只留 WASAPI 与 AAudio")
- [ma_output.cpp](../core/src/backend/miniaudio/ma_output.cpp "`MaOutput`：`OutputMode` 三档协商、`EndpointWatcher`（`OnDefaultDeviceChanged` / `OnDeviceRemoved`）、`can_detect_device_changes()`")、[How](How.md#35-设备变化恢复)、[Why](Why.md#26-监听端点广播而不是心跳)
- [ma_output.h](../core/src/backend/miniaudio/ma_output.h "`create_miniaudio_output()` 声明")

### core/src/backend/taglib/

- [taglib_metadata.cpp](../core/src/backend/taglib/taglib_metadata.cpp "TagLib 的唯一接触点，屏蔽两端不同的取用方式")、[Why](Why.md#58-taglib-与-sqlitewindows-用系统包android-用源码)
- [taglib_metadata.h](../core/src/backend/taglib/taglib_metadata.h "`taglib_read_metadata()` / `taglib_read_cover()` 声明")

---

## core/tests/

`ctest` 驱动，13 个可执行文件。

- [CMakeLists.txt](../core/tests/CMakeLists.txt "13 个 `add_test`、超时与工作目录设置、样本目录宏")
- [smoke_test.cpp](../core/tests/smoke_test.cpp "接口冒烟：错误码、格式换算、版本串")
- [decoder_test.cpp](../core/tests/decoder_test.cpp "解码正确性、seek、坏帧容错")
- [output_test.cpp](../core/tests/output_test.cpp "后端接口契约；独占模式需 `MP3_TEST_EXCLUSIVE=1`")、[Why](Why.md#83-验证工具必须隔离)
- [metadata_test.cpp](../core/tests/metadata_test.cpp "标签与封面读取；样本缺失时自跳过")
- [gain_test.cpp](../core/tests/gain_test.cpp "四种采样格式的增益与两端饱和")
- [play_queue_test.cpp](../core/tests/play_queue_test.cpp "顺序、洗牌、循环")
- [playback_test.cpp](../core/tests/playback_test.cpp "墙钟时间与内容长度对账，专量环满丢帧")、[Why](Why.md#82-排查先量最粗的指标)
- [playlist_test.cpp](../core/tests/playlist_test.cpp "列表 CRUD、排序、批量判重")
- [play_queue_store_test.cpp](../core/tests/play_queue_store_test.cpp "队列存取往返")
- [text_test.cpp](../core/tests/text_test.cpp "归一化、work_key、拼音键")
- [library_test.cpp](../core/tests/library_test.cpp "注册、查询、评分、删除")
- [library_scanner_test.cpp](../core/tests/library_scanner_test.cpp "枚举、对账、重命名识别、增量判据")
- [play_stats_test.cpp](../core/tests/play_stats_test.cpp "记录、日历、总量、隐藏")
- [test_wav.h](../core/tests/test_wav.h "测试用 WAV 生成器")
- [test_flac.h](../core/tests/test_flac.h "测试用 FLAC 生成器")
- [test_file.h](../core/tests/test_file.h "临时文件与隔离数据库目录的辅助")、[Why](Why.md#83-验证工具必须隔离)

---

## apps/windows/

Qt Quick 前端 + 六个 `QAbstractItemModel` 桥（其中 `LibraryFolderTreeModel` 是树模型）。

- [CMakeLists.txt](../apps/windows/CMakeLists.txt "`qt_add_executable`、QML 模块 URI `MusicPlayer3`、`Theme.qml` 注册为单例")
- [main.cpp](../apps/windows/main.cpp "单实例、字体引擎选择、Material Dense 样式、注册 provider 与控制器、加载 Main.qml、内存报告")、[How](How.md#81-启动顺序)、[Why](Why.md#71-只允许一个实例)、[Why](Why.md#64-windows-用-freetype)
- [single_instance.cpp](../apps/windows/single_instance.cpp "命名互斥体 + 已运行实例的窗口激活")、[Why](Why.md#71-只允许一个实例)
- [single_instance.h](../apps/windows/single_instance.h "`claim_single_instance()`、`register_main_window()` 声明")
- [app_storage.cpp](../apps/windows/app_storage.cpp "应用数据目录与 `playlists.db` 路径，逐级回退到可写目录")、[How](How.md#84-持久化)
- [app_storage.h](../apps/windows/app_storage.h "`resolve_storage_path()` 声明")
- [cover_provider.cpp](../apps/windows/cover_provider.cpp "`QQuickImageProvider`，`QBuffer` + `setScaledSize` 按 DCT 因子缩放")、[How](How.md#86-封面)、[Why](Why.md#46-封面不进-trackmetadata)
- [cover_provider.h](../apps/windows/cover_provider.h "`CoverProvider`：`setCover()`、`clear()`、`requestImage()`")
- [player_controller.cpp](../apps/windows/player_controller.cpp "播放、队列、标签、播放会话与记录、设置存取；`poll()` 由 QML `Timer` 驱动")、[How](How.md#83-播放会话与记录)
- [player_controller.h](../apps/windows/player_controller.h "`PlayerController`：19 个 `Q_PROPERTY`、走带与队列的 `Q_INVOKABLE`、播放历史与统计查询")
- [playlist_controller.cpp](../apps/windows/playlist_controller.cpp "播放列表页的增删改查与条目搬运")
- [playlist_controller.h](../apps/windows/playlist_controller.h "`PlaylistListModel`、`PlaylistItemModel`、`PlaylistController`（7 个 `Q_PROPERTY`）")
- [queue_model.cpp](../apps/windows/queue_model.cpp "队列的 `QAbstractListModel`，重建时 `stat()` 一次并标记缺失")
- [queue_model.h](../apps/windows/queue_model.h "`QueueListModel`：`TitleRole`…`CurrentRole` 九个角色、`reset()`")
- [library_controller.cpp](../apps/windows/library_controller.cpp "文件夹树、扫描、浏览、曲目表/分组/文件夹三个模型、设置项读写")
- [library_controller.h](../apps/windows/library_controller.h "`LibraryFolderTreeModel`、`LibraryGroupModel`、`LibraryTrackModel`、`LibraryController`（12 个 `Q_PROPERTY`）")

### apps/windows/qml/

- [Main.qml](../apps/windows/qml/Main.qml "窗口、页面切换、错误横幅、快捷键、窗口几何持久化")、[How](How.md#85-qml-页面)
- [Theme.qml](../apps/windows/qml/Theme.qml "设计 token 唯一来源：色阶、字号、间距、圆角、动效")、[Why](Why.md#15-windows-用-dense-变体)
- [LibraryNav.qml](../apps/windows/qml/LibraryNav.qml "左栏分类导航，可拖宽")
- [TrackTable.qml](../apps/windows/qml/TrackTable.qml "曲目表：排序、多选、右键菜单、星级列")
- [GroupTree.qml](../apps/windows/qml/GroupTree.qml "分组浏览树，`ListModel` 增量插入")
- [FolderHierarchy.qml](../apps/windows/qml/FolderHierarchy.qml "文件层次结构，三态勾选")、[How](How.md#46-文件夹三态)
- [NowPlayingBar.qml](../apps/windows/qml/NowPlayingBar.qml "底栏走带控件与音量滑块")
- [SeekSlider.qml](../apps/windows/qml/SeekSlider.qml "进度条：拖动时只更新显示，松手才 seek")
- [PlaylistPanel.qml](../apps/windows/qml/PlaylistPanel.qml "播放列表页")
- [QueuePanel.qml](../apps/windows/qml/QueuePanel.qml "播放队列页")
- [RecentPlays.qml](../apps/windows/qml/RecentPlays.qml "播放历史页")
- [StatsPage.qml](../apps/windows/qml/StatsPage.qml "统计页：总量、日历、排行")
- [SettingsPage.qml](../apps/windows/qml/SettingsPage.qml "设置页，顶部标签分第一层级")
- [SettingsRow.qml](../apps/windows/qml/SettingsRow.qml "设置项行控件：标题 + 说明 + 控件")

---

## apps/android/

Kotlin + Compose + JNI 薄桥。

### 构建

- [build.gradle.kts](../apps/android/build.gradle.kts "根构建文件：插件版本集中声明，AGP 9 自带 Kotlin 编译")
- [settings.gradle.kts](../apps/android/settings.gradle.kts "仓库声明与 `google()` 的内容过滤，单模块 `:app`")
- [gradle.properties](../apps/android/gradle.properties "Gradle 与 Kotlin 守护进程内存、并行与缓存、AndroidX 与非传递 R 类")
- [app/build.gradle.kts](../apps/android/app/build.gradle.kts "App 模块：Compose、Media3、NDK 交叉编译、ABI 与 minSdk")
- [AndroidManifest.xml](../apps/android/app/src/main/AndroidManifest.xml "权限、前台服务类型 `mediaPlayback`、`MediaSessionService` 声明")、[How](How.md#93-后台播放)

### cpp/

- [CMakeLists.txt](../apps/android/app/src/main/cpp/CMakeLists.txt "以仓库根为源码目录引入 `core/`，另建 `mp3jni` 共享库")
- [jni_bridge.cpp](../apps/android/app/src/main/cpp/jni_bridge.cpp "53 个 `Java_com_musicplayer3_audio_NativeBridge_*` 符号，分播放器、曲库与扫描、播放列表与队列、统计、按指纹取曲目五组")、[How](How.md#92-jni-桥)

### java/com/musicplayer3/

- [MainActivity.kt](../apps/android/app/src/main/java/com/musicplayer3/MainActivity.kt "入口、edge-to-edge、通知与音频读取权限申请")、[How](How.md#91-进程内结构)

#### audio/

- [CorePlayer.kt](../apps/android/app/src/main/java/com/musicplayer3/audio/CorePlayer.kt "`SimpleBasePlayer`，把 Media3 调用转给 C++；`PositionSupplier` 外推位置 + 50 ms ticker 驱动 `nativePoll`")、[How](How.md#93-后台播放)
- [PlaybackService.kt](../apps/android/app/src/main/java/com/musicplayer3/audio/PlaybackService.kt "`MediaSessionService` + 前台服务")
- [NativePlayer.kt](../apps/android/app/src/main/java/com/musicplayer3/audio/NativePlayer.kt "C++ 播放器的 Kotlin 侧封装")
- [NativeBridge.kt](../apps/android/app/src/main/java/com/musicplayer3/audio/NativeBridge.kt "JNI 外部函数声明")
- [LibraryRepository.kt](../apps/android/app/src/main/java/com/musicplayer3/audio/LibraryRepository.kt "曲库、播放列表、队列、统计、扫描的查询封装")、[How](How.md#91-进程内结构)
- [PlayableEntry.kt](../apps/android/app/src/main/java/com/musicplayer3/audio/PlayableEntry.kt "各来源条目到可播放条目的统一映射")
- [PlayRecorder.kt](../apps/android/app/src/main/java/com/musicplayer3/audio/PlayRecorder.kt "播放会话计时，结束时按阈值写记录")、[Why](Why.md#34-统计阈值写入时冻结)
- [MediaExtras.kt](../apps/android/app/src/main/java/com/musicplayer3/audio/MediaExtras.kt "MediaItem 额外字段的键名")

#### ui/

- [AppShell.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/AppShell.kt "四入口导航 + 迷你播放器")、[How](How.md#91-进程内结构)
- [Destination.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/Destination.kt "四个入口的枚举")
- [HomeScreen.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/HomeScreen.kt "播放页：封面、标题、评分、走带、进度条")
- [LibraryScreen.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/LibraryScreen.kt "曲库各层页面：分类、曲目、分组、文件夹、播放列表、队列")
- [LibraryViewModel.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/LibraryViewModel.kt "曲库页状态机：路由栈、分页、搜索、扫描、评分")
- [LibraryModels.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/LibraryModels.kt "`LibraryRoute` 与列表行模型")
- [PlaybackViewModel.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/PlaybackViewModel.kt "播放页状态：队列、随机、循环、评分、睡眠定时")
- [PlaybackConnection.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/PlaybackConnection.kt "UI 与 `MediaController` 的连接与状态同步")
- [StatsScreen.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/StatsScreen.kt "统计页：总量与排行")
- [EqualizerScreen.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/EqualizerScreen.kt "均衡器页：10 段、预设、混响，常驻未接入说明")
- [Format.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/Format.kt "时长与时刻的格式化")
- [Glyphs.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/Glyphs.kt "从 Material Symbols 取出的矢量图标")、[Why](Why.md#53-不引入图标库)

#### ui/theme/

- [Theme.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/theme/Theme.kt "`MusicPlayerTheme`，动态取色默认关闭")、[Why](Why.md#16-动态取色默认关闭)
- [Color.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/theme/Color.kt "配色阶")
- [Type.kt](../apps/android/app/src/main/java/com/musicplayer3/ui/theme/Type.kt "字号阶梯与行高")

### res/

- [values/colors.xml](../apps/android/app/src/main/res/values/colors.xml "窗口背景色与启动图标底色")
- [values/strings.xml](../apps/android/app/src/main/res/values/strings.xml "应用名")
- [values/themes.xml](../apps/android/app/src/main/res/values/themes.xml "首帧窗口主题：背景色、透明系统栏、深色图标")
- [drawable/ic_launcher_foreground.xml](../apps/android/app/src/main/res/drawable/ic_launcher_foreground.xml "矢量启动图标前景")
- [mipmap-anydpi-v26/ic_launcher.xml](../apps/android/app/src/main/res/mipmap-anydpi-v26/ic_launcher.xml "自适应图标：背景色 + 前景 + 单色层")

---

## 文档

`docs/` 下各文件的分工见 [MetaDocs.md](MetaDocs.md)。

---

## 本地测试数据

不入库，跑测试时在仓库根生成，可随时删除：`library_test_data/`、`playlist_test_data/`、`play_stats_test_data/`、`queue_test_data/`、`scanner_test_data/`、`signature_test/`、`test_music/`。
