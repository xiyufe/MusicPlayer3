# Android 端

Windows 端的界面在 [WindowsUI.md](WindowsUI.md)，这一份只管手机。

手机端不是把桌面布局压小，容器不同、信息架构相同（`docs/ARCHITECTURE.md` §9 ②）。

## 文件划分

| 文件 | 职责 |
| --- | --- |
| `MainActivity.kt` | `enableEdgeToEdge()`、通知权限请求、`setContent { AppShell() }` |
| `ui/AppShell.kt` | 四个入口 + 迷你播放器 + 每个入口的容器 |
| `ui/PlaybackScreen.kt` | 「播放」页，横竖两套布局 |
| `ui/Destination.kt` | 四个入口的枚举（标题 + 图标） |
| `ui/Glyphs.kt` | 手写的 `ImageVector`：播放、暂停、重播 |
| `ui/PlaybackViewModel.kt` | 界面状态。**不含播放器**，播放器在服务里 |
| `ui/PlaybackConnection.kt` | `MediaController` 封装，界面通往播放器的唯一路径 |
| `audio/PlaybackService.kt` | `MediaSessionService`，持有播放器 |
| `audio/CorePlayer.kt` | `SimpleBasePlayer` 实现，把命令转发给 C++ 引擎 |
| `audio/NativePlayer.kt` | JNI 薄包装，单线程 |

## 四个入口

`NavigationBar` 四项：库 / 播放 / 搜索 / 设置，与桌面左栏一一对应（桌面的八个分类是「库」的内部结构，不是并列入口）。

**现在只有「播放」是真的**。库、搜索、设置是带说明文字的占位页——曲库扫描是下一个里程碑，把四个页面同时做出来只会让三个空壳看起来像坏了。占位文案写清「曲库扫描在下一个里程碑接入」，而不是留白。

## 迷你播放器

`NavigationBar` 正上方一条，两侧缩略图位先不放、只有标题、时间与播放键，底下 2 px 进度条。点击进「播放」页。

**在「播放」页里不显示**：那一页本身就是这条信息的大号版本，重复一遍是噪音。判据是 `destination != Player` 而不是「有没有在播」。

## 播放页的两种布局

判据是**纵横比**（`maxWidth > maxHeight`），不是宽度阈值。真正会耗尽的是垂直空间：600 dp 的平板竖屏放得下堆叠布局，480 dp 的手机横屏没有那个高度。第一版按「一堆固定高度 + `weight(1f)` 的封面」写，横屏直接重叠成一片——`weight` 只能分配剩余空间，剩余为负时它不会救你。

- 横屏：封面在左（正方形，`fillMaxHeight().aspectRatio(1f)`），右侧竖排标题、进度、走带、错误、选文件按钮。
- 竖屏：封面在上（占 `weight(1f)`，**排在控件之前**），下面进度、走带、按钮。短屏时封面先缩——被挤扁的正方形比跑到屏幕外的播放键错得少。

**封面圆角用 `MaterialTheme.shapes.extraLarge`，不用 `Theme.radiusArtwork` 的 18 px**：18 是桌面 96 px 缩略图的测量值，同样的数字放在 300 dp 的正方形上几乎看不出圆角，这不是「保持一致」，是照抄了一个不同尺度的数字。

**播完之后按钮变「重播」字形**：`isPlaying == false` 同时涵盖「暂停」和「播完」，但按下去是两件不同的事。状态里因此单列一个 `ended`。

## 传输字形为什么是手写的

`material-icons-core` 只有 46 个图标，里面没有 pause，也没有 album/library。`material-icons-extended` 为三个字形多几 MB，不划算。三个 `ImageVector` 各自是一个路径字符串（`Glyphs.kt`），换成 `extended` 只值一次评估，而这次评估的结论是不换（`docs/DEPENDENCIES.md` §2 第 3 问）。

## 选文件按钮

还在「播放」页。这是临时位置：曲库扫描上线后，选文件的入口属于「库」，这一页只从迷你条或曲目行进入。现在留着是因为**没有它就没有任何办法把音频放进 App**，一个只能播空文件的播放器不算跑起来。

用 `ActivityResultContracts.OpenDocument` 而不是 `GetContent`：前者给的是可持久化的读授权，曲库扫描要用。
