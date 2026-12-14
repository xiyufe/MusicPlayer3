# Android 端

结构与控件参数。数字取自 `apps/android/app/src/main/java/com/musicplayer3/ui/` 下的实现。

## 1. 主界面

```
┌────────────────────────────────────────────────────┐
│                                                    │
│        ┌──────────────────────────────────┐        │
│        │                                  │        │
│        │            【封面】              │        │
│        │                                  │        │
│        └──────────────────────────────────┘        │
│                                                    │
│ 【曲名】                                           │
│ 【艺术家·专辑】                                     │
│                                                    │
│ 【❤ ❤ ❤ ❤ ❤】                                  │
│                                                    │
│  【随机】【加入列表】【可视化】【睡眠定时】        │
│                                                    │
│          【上一首】  【播放/暂停】  【下一首】      │
│                                                    │
│  【────────────●───────────────────】              │
│  【已播放】       【当前 / 总数】      【时长】     │
│                                                    │
│         【▤】      【≋】      【▦】      【⚙】      │
└────────────────────────────────────────────────────┘
```

底栏四项只有图标：曲库 / 均衡器与混响 / 统计 / 设置。

- 主界面下滑显示播放队列，上滑显示歌词，左滑下一首，右滑上一首。
- 【播放列表】和【播放历史】并入曲库。
- 【星级】：未评分时只显示一颗 ❤，向右拖拽拉出 ❤ 评分，评分后正常显示 ❤ 数量。
- 【播放列表信息】：`当前 / 总数`，如 `23 / 256`。
- 【随机播放】：展开 顺序播放 / 随机播放 / 单曲循环 三个选项。
- 【可视化】：占位。

## 2. 文件划分

| 文件 | 职责 |
| --- | --- |
| `MainActivity.kt` | `enableEdgeToEdge()`、通知与读音频权限请求、`setContent { AppShell() }` |
| `ui/AppShell.kt` | 主页 + 四个入口 + 迷你播放器 + 返回键处理 |
| `ui/HomeScreen.kt` | **主界面（播放页）**，横竖两套布局，手势 |
| `ui/Destination.kt` | 四个入口的枚举（名称 + 图标），**不含主页** |
| `ui/LibraryScreen.kt` | 曲库：分类首页、下钻屏、文件夹对话框、目录浏览器 |
| `ui/LibraryViewModel.kt` | 曲库状态：路由栈、曲目分页、搜索词、分组、扫描进度 |
| `ui/LibraryModels.kt` | `LibraryRoute`（路由栈的元素）与 `HistoryRow` |
| `ui/StatsScreen.kt` | 统计：总时长、曲目数、次数排行 |
| `ui/EqualizerScreen.kt` | 均衡器 / 效果 / 混响三页参数界面（**尚未接引擎**） |
| `ui/Glyphs.kt` | 手写的 `ImageVector`，清单见 §15 |
| `ui/Format.kt` | `formatClock()`、`formatTotalClock()`、`formatPlayed()`、`formatHistoryTime()` |
| `ui/theme/Color.kt` | 调色板常量 |
| `ui/theme/Theme.kt` | 深色与浅色两套 `ColorScheme` |
| `ui/theme/Type.kt` | `MusicPlayerTypography`、`Weights`、`RowText` |
| `ui/PlaybackViewModel.kt` | 界面状态。**不含播放器**，播放器在服务里 |
| `ui/PlaybackConnection.kt` | `MediaController` 封装，界面通往播放器的唯一路径 |
| `audio/PlayableEntry.kt` | 四种可播行（曲目 / 播放列表项 / 队列项 / 历史项）的公共形状 |
| `audio/MediaExtras.kt` | 塞进 `MediaItem` 的附加字段键（曲目 id、评分、时长等） |
| `audio/PlaybackService.kt` | `MediaSessionService`，持有播放器 |
| `audio/CorePlayer.kt` | `SimpleBasePlayer` 实现，把命令转发给 C++ 引擎 |
| `audio/NativePlayer.kt` | JNI 薄包装，单线程 |
| `audio/NativeBridge.kt` | 所有 `external fun` 的声明处（播放器与曲库两套） |
| `audio/LibraryRepository.kt` | 曲库 JNI 的 Kotlin 封装，独立单线程 `mp3-library` |
| `audio/PlayRecorder.kt` | 播放记账：结束时按「听够一半」写一条历史 |

## 3. 配色与字号

颜色全部走 M3 角色，种子色 `#6750A4`。`MusicPlayerTheme` 跟随系统明暗（`isSystemInDarkTheme()`），深色与浅色各一套 `ColorScheme`；动态取色与 App 内主题开关尚未做。

`MusicPlayerTypography` 保持 M3 默认。各页面另写的字号：

| 位置 | 字号 |
| --- | --- |
| 曲库标题 | **22 sp / Bold** |
| 曲库分类行标签 | **16 sp** |
| 曲目行标题 | `bodyMedium`（14 sp） |
| 曲目行副标题 / 时长 / 底部「共 N 首」 | `bodySmall`（12 sp） |
| 主界面曲名 | `headlineSmall`（24 sp） |
| 主界面时间行 | `bodySmall`（12 sp） |
| 迷你条曲名 / 时间 | `bodyMedium` / `bodySmall` |
| 统计大字 | **24 sp / SemiBold** |
| 统计「次数排行」 | `bodyMedium` |
| 均衡器页签 | **13 sp** |
| 均衡器区块标题 | **15 sp / Medium** |
| 均衡器引擎提示 | **12 sp** |
| 频段 Hz 与数值、旋钮数值、chip 文字 | **13 sp** |
| 旋钮标签 | **12 sp** |
| 加减按钮符号 | **16 sp** |

系统字号缩放跟随系统，不钉死。

## 4. 主页与四个入口

**主页就是播放页**，App 启动即主页。底栏四扇门：曲库 / 均衡器与混响 / 统计 / 设置。点任一项进入那一页，系统返回键（或返回手势）回主页。

- 底栏只画图标，不写文字。用 M3 `NavigationBar` 的默认高度与默认图标尺寸（80 dp / 24 dp）。
- 主页不在底栏里。`destination` 的类型是 `Destination?`，`null` 就是主页，`BackHandler(enabled = destination != null) { destination = null }`。
- 底栏永远没有选中态：`NavigationBarItem(selected = false)`。
- 没有「搜索」入口：搜索框在曲库的曲目列表页。

## 5. 主界面

从上到下：封面、曲名、❤ 评分行、四个次按钮、走带、进度条、时间行（已播放 / `当前 / 总数` / 时长）。页面内边距 horizontal 24 / vertical 16。

**封面**：`weight(1f)` 分配剩余高度，内部 `fillMaxHeight().aspectRatio(1f)` 居中，圆角 `MaterialTheme.shapes.extraLarge`，底色 `surfaceContainerHigh`，中间一个 ♫ 占位。播放忙时叠 32 dp 的 `CircularProgressIndicator`。

**曲名**：`headlineSmall`，单行到两行省略，居中。没有播放内容时显示「还没有播放」。

**❤ 评分**：未评分时只显示一颗空心 ❤；已评分显示五颗，前 N 颗实心。心形 22 dp、间距 6 dp；实心用 `error`，空心用 `outlineVariant`。向右拖拽按手指落点算分（拖过第 5 颗仍算 5，拖到最左算 1），再点同值清零。评分写进 `track_ratings`（键是 `fingerprint`），主界面的 ❤ 与曲库页的评分是同一份数据。

**四个次按钮**（随机播放 / 添加到播放列表 / 可视化 / 睡眠定时）`SpaceEvenly` 等距，默认 48 dp 热区：

| 按钮 | 字形 | 菜单 |
| --- | --- | --- |
| 随机播放 | `ShuffleGlyph` | 顺序播放 / 随机播放 / 单曲循环，选中项带 ✓；开着时图标用 `primary` |
| 添加到播放列表 | `PlaylistAddGlyph` | 播放列表还没建时是一条禁用的「还没有播放列表」 |
| 可视化 | `EqualizerGlyph` | 占位，`onClick` 为空 |
| 睡眠定时 | `SleepTimerGlyph` | 关闭 / 15 / 30 / 60 分钟，选后开始倒计时，到点暂停 |

睡眠定时归 ViewModel。到点只 `pause()` 不 `stop()`。

**走带**：`SpaceEvenly`。中间是 `FilledIconButton`，竖屏 72 dp、横屏 56 dp，`primary` 底 `onPrimary` 图标；上一首与下一首是 `IconButton`，直径为中间键的 0.7 倍，图标为中间键的 0.45 倍，`onSurface` 着色。字形：`SkipPreviousGlyph` / `SkipNextGlyph`，中间键按状态取 `PlayGlyph` / `PauseGlyph` / `ReplayGlyph`。队列为空时上一首与下一首置灰。

**进度条**：M3 `Slider`，全宽，松手才 seek。

**时间行**：`SpaceBetween` 三段，都是 `bodySmall`：已播放时长、`当前 / 总数`、总时长。

## 6. 手势

挂在封面上，不是全屏。

| 手势 | 动作 | 阈值 |
| --- | --- | --- |
| 下滑 | 播放队列 | 64 dp |
| 上滑 | 歌词 | 64 dp |
| 左滑 | 下一首 | 96 dp |
| 右滑 | 上一首 | 96 dp |

队列页与歌词页还没建，两个手势暂时跳到「曲库」。

## 7. 曲库首页

十一个分类行，一屏看完，不分组不加标题：

文件层次结构 / 标题 / 艺术家 / 专辑 / 艺术家专辑 / 流派 / 年代 / 评分 / 播放列表 / 播放队列 / 播放历史

**行尺寸**：圆盘 36 dp（26% 透明的角色色填充 + 1.5 dp 同色描边，图标 19 dp）、圆盘到标签 20 dp、标签 16 sp、行内边距 horizontal 24 / vertical 8。

**标题行**：`曲库` 22 sp Bold，内边距 start 24 / end 20 / top 24 / bottom 18，右侧一个 38 dp 的溢出圆盘（`surfaceContainerHigh` 底，`MoreVert` 20 dp），菜单为 扫描曲库 / 停止扫描（仅扫描中）/ 打开单个文件 / 曲库文件夹。

圆盘不实心，三种角色色轮换（primary / secondary / tertiary）。

**扫描放进溢出菜单**，不做常驻按钮。扫描进行中，标题行下面加一条进度区：一行状态文字（`bodySmall`）加一条 2 dp 的 `LinearProgressIndicator`，内边距 horizontal 24 / vertical 4。

**没有文件夹时整页只剩空态**：一行「还没有曲库文件夹」、一句说明，加一个「添加文件夹」。

## 8. 曲库的下钻页

点一行进下一屏，标题行换成「返回箭头（22 dp 字形，44 dp 热区）+ 该行名称」，`BackHandler` 退一层。路由存在 ViewModel 的栈里。下钻页标题行左侧内边距 12 dp。

| 分类 | 下钻内容 |
| --- | --- |
| 文件层次结构 | 一层文件夹（点进去再下一层）+ 本层直接文件，见 §9 |
| 标题 / 评分 | 曲目列表 |
| 艺术家 / 专辑 / 艺术家专辑 / 流派 / 年代 | 分组列表，再点进曲目列表 |
| 播放列表 | 播放列表 → 其中的曲目 |
| 播放队列 | 队列（当前播放位置高亮） |
| 播放历史 | 历史行（含时间，曲目已不在曲库的行灰显保留） |

**行样式**：内边距 horizontal 24 / vertical 7，标题 `bodyMedium`，副标题 `bodySmall`，右侧尾部文字 `bodySmall`，行间一条 `outlineVariant` 分隔线。禁用的行不整行改透明度，而是逐行降对比：标题降到 `onSurfaceVariant` 50%，副标题与尾部降到 40%。

**曲目列表**：标题行右侧显示「N 首」，下面一个 `OutlinedTextField` 搜索框（占位「搜索标题、艺术家或专辑」，带搜索图标与清除按钮）。列表滚动到离末尾 8 行时预取下一页，底部显示「共 N 首」。

**分组列表**：副标题带能区分同名行的信息，右侧显示「N 首」。

**播放列表**：标题行右侧一个「新建」按钮；每行尾部是条数加一个删除图标（18 dp），删除前弹二次确认。

## 9. 文件层次结构

- 标题永远叫「文件层次结构」，不随所在的层变成文件夹名。当前在哪一层由每行副标题说明（相对根的位置，如 `Music / Chinese_etc`）。
- 只列一层。子文件夹是打开的对象，不摊平。
- 数据全部来自曲库扫描，不枚举磁盘：根是 `library_folders` 里勾选的目录（`load_folder_roots`），子层是 `track_files` 里出现过的目录（`load_subfolders`）。
- 根行不带位置副标题。根行右侧也显示 `N 首 | 时长`，空根显示 `0 首`。
- 计数按曲目去重（`SELECT DISTINCT t.id`）。
- 文件行是直接在本层的文件。点一行从这首开始往下放，队列就是这一层的这些文件。
- 左上角返回只回上一层。层级是这一屏自己的状态，不进路由栈。系统返回键同理，见 `BackHandler` 里的 `inFolder` 分支。
- 这一屏没有「添加文件夹」。
- 搜索框只出现在曲目列表页。
- 播放历史不丢解析不出的行：按 `fingerprint` 记，曲目已删掉的行保留并灰显。
- 点曲目行是「从这首开始往下放」，不是「只放这一首」。

## 10. 统计

三样东西，与桌面端 `StatsPage.qml` 一致：**总时长**（累计收听时间，不是曲库总长）、**曲目数**（听够一半被记过一次的曲目数）、**次数排行**（前 50 名，前三名序号用强调色）。

- 措辞与桌面端逐字相同（`formatPlayed()`：不到 1 分钟 / N 分钟 / N 小时 / N 小时 M 分钟）。
- 没有标题行。顶部两个大字（24 sp SemiBold）并排，间距 36 dp，内边距 start 24 / end 20 / top 24 / bottom 18；下面一条分隔线。
- 「次数排行」一行 `bodyMedium`，内边距 start 24 / end 20 / top 18 / bottom 6。
- 排行行：序号列宽 28 dp 右对齐，间隔 12 dp，标题 `bodyLarge`，艺术家 `bodySmall`，右侧「N 次」`bodySmall`，上下内边距 10 dp。
- 空排行分两种文案：「听过的曲目会按次数排在这里。」与「超过阈值才计一次播放，跳过的只计入总时长。」
- 播放历史不在这里，它搬进曲库当一个分类行。

## 11. 均衡器与混响

一页三个页签（`TabRow`）：均衡器 / 效果 / 混响，页签文字 13 sp。内容是一个 `LazyColumn`，内边距 start 24 / end 24 / top 12 / bottom 28，行距 18 dp。

顶部常驻一条说明：「参数尚未接入音频引擎，改动不会影响播放」，`surfaceContainerHigh` 底、圆角 12 dp、内边距 horizontal 14 / vertical 8、12 sp。

### 11.1 均衡器页

- 区块标题「十段均衡 · Hz」15 sp Medium。
- 十个频段 16 / 20 / 25 / 32 / 40 / 50 / 63 / 80 / 100 / 125 Hz，横向滚动，列距 4 dp。每列宽 40 dp，条 32 × 62 dp（圆角 50），轨道高 200 dp；条整条上下移动表示增益（−15…+15 dB），条上画一条 11 × 4 dp 的把手；上下各一条 1 dp 虚线导引（3 dp 实、6 dp 空），距顶距底各 32 dp；条下两行 13 sp，Hz 与带符号增益。
- 增益一行：左列宽 64 dp（「增益」13 sp + 带符号数值 13 sp），右侧一个 `Slider`，范围 −12…+12。
- 预置行横向滚动，间距 10 dp：「已开启 / 已关闭」加 自定义 / 流行 / 摇滚 / 爵士 / 古典 / 人声。选预置会把对应曲线写进十个频段。
- 第二行：「音调」「压限器」两个 chip。
- 底部「低音」「高音」两个 69 dp 旋钮。

### 11.2 效果页

- 「平衡」与「扩展立体声」两个 103 dp 旋钮，`SpaceBetween`。
- 「变速」一行：左 chip，中间 115 dp 旋钮（0.50×–2.00×），右侧上下两个 52 × 40 dp 加减按钮（圆角 20 dp、1 dp 描边、间距 6 dp、符号 16 sp）。
- 一行「单声道」「重置」两个 chip。
- 「音量」一个 152 dp 旋钮，居中。

### 11.3 混响页

- 3 × 2 共六个 86 dp 旋钮，顺序：潮湿混响 / 过滤器 / 淡入淡出 / 预延时 / 预延时混合 / 大小，行距 14 dp。
- 一行 chip（横向滚动，间距 10 dp）：混响 / 车载 / 保存 / 重置。
- 「混合」一行：左侧标签加数值（各 13 sp），右侧 122 dp 旋钮。

### 11.4 旋钮与 chip

- **旋钮**：底圆 `surfaceContainerHighest`，沿外缘画 270° 弧（`primary`，3 dp 描线，起角 135°，顺时针扫 270°×比例），再画一条从半径 30% 到 74% 的指针线（`onPrimary`，3 dp）。手势是竖直拖动、按落点绝对取值：`fraction = 1 - y / height`。旋钮下 8 dp 一行 12 sp 标签，再 2 dp 一行 13 sp 数值。
- **chip**：高 36 dp，圆角 18 dp，1 dp 描边（选中 `primary`，未选中 `outlineVariant`），内边距 horizontal 18，文字 13 sp（选中 Medium）。
- **加减按钮**：52 × 40 dp，圆角 20 dp，1 dp `outlineVariant` 描边，符号 16 sp `primary`。

## 12. 曲库扫描

入口在曲库首页的溢出菜单：「曲库文件夹」打开文件夹对话框，「打开单个文件」直接进播放。

文件夹对话框列出已勾选的目录，勾上就写进 `library_folders`。「添加文件夹」用应用内目录浏览器，从 `/storage/emulated/0` 起逐层往下，只列目录、点目录进入、`..` 上一级、「用这个文件夹」确认。

- 记录的路径必须是 `/storage/emulated/0/...` 形式。
- 点目录排在最后，但不隐藏。
- 扫描在 native 线程上跑，界面每 200 ms 轮询一次进度。
- 进度条从「正在读取标签」阶段起才有百分比（`ScanProgress.fraction` 在 `phase < PHASE_REGISTERING` 时返回 null，走不确定态）；枚举阶段写「正在查找文件… 已找到 N」，比对阶段写「正在比对改动… N/M」，收尾阶段写「正在收尾…」。

## 13. 迷你播放器

`NavigationBar` 正上方一条，底色 `surfaceContainer`，整条可点，点了进主页。在主页上不显示。

- 行内边距 start 16 / end 8 / top 8 / bottom 8，元素间距 12 dp。
- 文字区：曲名 `bodyMedium` 单行省略（空时「未知曲目」），下一行 `bodySmall` 显示 `已播放 / 时长`。
- 播放键：40 dp `FilledIconButton`，`primary` 底，图标 20 dp，`isPlaying` 时换暂停、播完换重播。
- 底部一条全宽 `LinearProgressIndicator`（`primary` 已播、`surfaceVariant` 未播）。
- 没有封面缩略图。

## 14. 两种布局

判据是纵横比（`maxWidth > maxHeight`），不是宽度阈值。

| 方向 | 布局 |
| --- | --- |
| 横屏 | 左右两栏，间距 24 dp，内边距 horizontal 24 / vertical 12。左栏封面 `fillMaxHeight().aspectRatio(1f)`；右栏竖排曲名、评分、次按钮、进度、走带，元素间距 8 dp，走带键 56 dp |
| 竖屏 | 单列，封面在上占 `weight(1f)`，下面曲名、评分、次按钮、走带（72 dp）、进度、时间行 |

封面圆角用 `MaterialTheme.shapes.extraLarge`。

`ended` 单列一个状态，播完之后按钮变「重播」字形。

## 15. 字形

手写在 `apps/android/app/src/main/java/com/musicplayer3/ui/Glyphs.kt`，24 × 24 视口，一个 `glyph(pathData)` 构造器，路径全部实心（`SolidColor(Color.White)`，由调用处 `Icon` 着色）。

| 字形 | 用途 |
| --- | --- |
| `PlayGlyph` / `PauseGlyph` / `ReplayGlyph` | 播放 / 暂停 / 播完重播 |
| `SkipPreviousGlyph` / `SkipNextGlyph` | 上一首 / 下一首 |
| `ShuffleGlyph` | 播放方式 |
| `PlaylistAddGlyph` | 添加到播放列表 |
| `EqualizerGlyph` | 均衡器入口、主界面「可视化」 |
| `SleepTimerGlyph` | 睡眠定时 |
| `HeartGlyph` / `HeartOutlineGlyph` | 评分 |
| `FolderGlyph` / `TitleGlyph` / `AlbumGlyph` / `ArtistAlbumGlyph` / `GenreGlyph` | 曲库分类行 |
| `PlaylistGlyph` / `QueueGlyph` / `HistoryGlyph` | 曲库分类行 |
| `StatsGlyph` | 底栏「统计」 |
| `BackGlyph` | 下钻页返回 |

艺术家、年代、评分、设置四个图标来自 `material-icons-core`（`Person` / `DateRange` / `Favorite` / `Settings`）。

## 16. 选文件按钮

在曲库首页的溢出菜单里，不在主页。用 `ActivityResultContracts.OpenDocument`。

## 17. 尚未接引擎的部分

界面已经可以操作，但下面这些只改屏幕自己的 `remember` 状态，引擎不做对应处理：

| 控件 | 状态 |
| --- | --- |
| 音量旋钮 | 仅界面状态：`EqualizerScreen.kt:157` 的 `mutableStateOf(0.7f)`，`PlaybackConnection` 没有 `setVolume`。底层 `NativePlayer.setVolume` 与 `CorePlayer.handleSetVolume` 已存在，只差界面这一跳 |
| 均衡器十个频段 | 仅界面状态 |
| 增益 / 音调 / 压限器 | 仅界面状态 |
| 平衡 / 扩展立体声 | 仅界面状态 |
| 变速 / 单声道 | 仅界面状态 |
| 混响六个参数 / 混合 / 车载 | 仅界面状态 |
| 低音 / 高音 | 仅界面状态 |

`core/` 里没有均衡器、混响、变速的实现，要在这些控件上生效，得先在 C++ 侧做 DSP 图，再开 JNI。

数据层已全部打通：`nativeLibraryTracks` 的 `filter` / `sort` 都是入参，分组走 `nativeLibraryGroups`，播放历史走 `nativeLibraryTracksByFingerprint`。
