# 已知问题

记录"平台/第三方库自身的问题"：我们复现了、确认了成因、但决定不改代码绕过的那一类。每条写清现象、测量数据、结论，以及用户反馈时可以先试的排查手段。

---

## 1. Qt 6 在 Windows 上用 D3D11 后端时，拖拽/调整窗口大小偶发长帧

**现象**：拖动标题栏或拖右下角调整大小时，画面偶发顿一下。不是持续卡顿，帧率不掉。

**环境**：Qt 6.12.0，Windows，AMD Radeon 610M 核显（驱动 32.0.21041.1000），3200×2000 @165 Hz，DPI 192（2×），DWM 合成开启，默认 RHI 后端 Direct3D11 + threaded 渲染循环。

**测量方法**：`QQuickWindow` + 真 `app.exec()`，工作线程用 `SendInput` 完整模拟拖拽（窗口移动会进入 Windows 模态循环，`WM_ENTERSIZEMOVE` → `WM_EXITSIZEMOVE`），统计两个消息之间的 `frameSwapped` 间隔。每后端各跑 5–6 次。

| 场景 | Direct3D11 | OpenGL |
| --- | --- | --- |
| 空闲 | 165.0 fps，p99 6.5 ms | 165.0 fps，p99 6.1 ms |
| 拖拽移动（1 秒） | 156–165 fps，每次 0–5 帧 **20–22 ms** | 165.0 fps，基本 0 帧超 10 ms |
| 拖拽调整大小（1 秒） | 165 fps，每次 **4–9 帧 10–15.7 ms** | 165.0 fps，0 帧超 10 ms |

20–22 ms 在 165 Hz 下约等于多等 2–3 个垂直同步周期。

**已排除的因素**：
- 不是帧率问题：两后端都跑满 165 fps，均值差 0.1–0.3 ms，差异只在尾部延迟。
- 与绘制负载无关：1 个动画矩形与 120 个 delegate 的场景数字几乎相同。
- 与窗口大小无关：400×300 同样出现。
- `ApplicationWindow` 与裸 `Window` 表现相同，差异只来自后端。
- 静态场景（无动画）拖拽时两后端都是 0 帧——窗口移动本身不触发重绘，只有"窗口在动 + 场景同时在重绘"时才可测。
- 按下到进入模态循环的响应两后端一致（3–12 ms）。

**试过但无效**：`QT_ENABLE_HIGHDPI_SCALING=0`、`QSG_RHI_D3D11_NO_DEBUG_LAYER=1`。`QSG_RHI_BACKEND=d3d12` 被 Qt 忽略（落到 `other`，表现与 D3D11 相同）。`QSG_NO_VSYNC=1` 改变了表现但引入 10–15 ms 抖动。

**结论：不改默认后端。** Qt 在 Windows 上的主力后端是 D3D11，OpenGL 在 Qt 6 里是次要路径（驱动依赖更强、后续版本支持在收缩）。为偶发一帧 20 ms 换成次要路径，风险大于收益。

**排查手段**：用户反馈拖拽卡顿时，可临时用 `QSG_RHI_BACKEND=opengl` 启动对比。若换成 OpenGL 后消失，就是这个问题；若仍存在，是别的原因，需要重新定位。

**测量时的坑**：手工用 `QCoreApplication::processEvents()` 泵事件会饿死 threaded 渲染循环——同一 D3D11 在这种驱动方式下空闲只有 68–70 fps，在真 `app.exec()` 下是 165 fps。任何帧率测量必须走真实事件循环，否则结论会完全相反。

---

## 2. Qt 6.12.1 的 QML `easing.bezierCurve` 赋值无效

**现象**：给动画写 `easing.type: Easing.BezierSpline` + `easing.bezierCurve: [0.2, 0.0, 0.0, 1.0]`，曲线不生效，动画按 Linear 走。属性读回来是空数组。

**环境**：Qt 6.12.1，MinGW UCRT64，`qml.exe` 与编译后的应用都复现。

**测量数据**：

| 曲线 | t=0.3 时位移（to=1000） |
| --- | --- |
| `Easing.BezierSpline` + `[0.9, 0.0, 1.0, 0.1]` | 303.0 px |
| `Easing.BezierSpline` + 8 值数组 | 303.0 px |
| `Easing.Linear` | 303.0 px |
| `Easing.InQuad` | 92 px |
| `Easing.OutQuad` | 514 px |
| 目标 M3 标准曲线 (0.2,0,0,1) | 688 px |

`easing.bezierCurve` 读回 `length = 0`，无论用字面量、`property var`、`property list<real>`、运行时赋值、4 值还是 8 值数组。`easingCurve` 的其他子属性正常（`overshoot` 可写可读、`type` 可改、整体赋值 `= Easing.OutQuad` 生效）。

**成因**：缺陷在 QML 值类型包装层，不在 `QEasingCurve` 核心。同一曲线用 C++ `QEasingCurve::addCubicBezierSegment(QPointF(0.2,0.0), QPointF(0.0,1.0), QPointF(1.0,1.0))` 构造，`valueForProgress(0.3) = 0.688`，与目标一致。`qqmlvaluetype_p.h:376` 声明 `Q_PROPERTY(QList<qreal> bezierCurve READ bezierCurve WRITE setBezierCurve FINAL)`，而 `QQmlEasingValueType` 以私有继承方式持有 `QEasingCurve`，`QEasingCurve` 没有 `bezierCurve()` 访问器（只有 `addCubicBezierSegment`/`fromCubicBezier`），故该属性读写的不是底层曲线。

**结论：不改 Qt，改用命名曲线。** `apps/windows/qml/Theme.qml` 的三个动效 token 取最接近各自 M3 目标的命名曲线，并记录目标值：

| token | M3 目标控制点 | 采用 | 全区间最大误差 |
| --- | --- | --- | --- |
| `easingStandard` | (0.2, 0.0, 0.0, 1.0) | `Easing.OutCubic` | 0.132 |
| `easingDecelerate` | (0.05, 0.7, 0.1, 1.0) | `Easing.OutExpo` | 0.155 |
| `easingAccelerate` | (0.3, 0.0, 0.8, 0.15) | `Easing.InCubic` | 0.046 |

误差按 1001 个采样点逐点比较命名曲线与 M3 曲线的 `valueForProgress` 得出。

**排查手段**：升级 Qt 后先用 `qml.exe` 跑一次赋值读回，`length` 非 0 即已修复，此时把三个 token 换回 bezier 数组，其余代码不动。

**测量时的坑**：`Easing.Linear` 的 `valueForProgress()` 在 QML 里调用会报 `TypeError: Property 'valueForProgress' of object 0 is not a function`，其他命名曲线正常。要比较曲线形状，用真实动画在固定时刻读目标属性，不要用 `valueForProgress`。

---

## 3. 首次打开设置页后常驻内存 +18~19 MB，不随开关次数增长

**现象**：打开设置页再关掉，working set 比打开前高约 18–19 MB，之后不再回落。反复开关不再累积。

**环境**：Qt 6.12.1，MinGW UCRT64，D3D11 后端，DPI 192，1400×800 窗口。

**测量数据**：

| 阶段 | working set | handles |
| --- | --- | --- |
| 启动后基线 | 94.6 MB | 805 |
| 首次打开设置页 | 125.8 MB | 807 |
| 关闭后 | 116.1 MB | 808 |
| 再开 → 再关 ×3 | 112.8 → 113.4 → 113.7 MB | 805 |

不是泄漏：第二次及以后开关不再增长，句柄几乎不动（+2~3）。

**已排除的因素**（逐项实测，均非主因）：
- `QtQuick.Dialogs` 模块与 `TreeView` 模块本身：0 成本。
- 字形图集：46 条真实文案按 9 种字号渲染了 414 个 `Text`，多字号反而略低于单字号（94.5 vs 98.6 MB）。
- 新增 DLL：打开前后模块 149→154 个、总大小只 +1.3 MB。
- `Material.elevation` 阴影层：elevation 0 与默认零差异。
- 字体族：显式 `Segoe UI` 渲染中文的回退代价约 +2 MB。
- 切 OpenGL（作者/社区常见建议）：基线反而高 86 MB（182 vs 96），增量更大（+69 vs +19），**不切**。

**成因**：一次性成本，两部分。①外壳固定 +5.2 MB，其中 `FolderDialog` 实例占 2.9 MB 且不回收；②标签内容约 +13 MB，主要是 **第一个 `ComboBox` 一次性 +12 MB / +96 handles**（之后每个只 +0.35 MB）。设置页现有 4 个 `ComboBox` 全是 `enabled: false` 的 TODO 占位。

**结论：接受 +18~19 MB，不改。** 已做过的优化是把 7 个标签页改成 `Loader { active: tabs.currentIndex === n }` 惰性建页，把常驻增量从 +60 MB 压到 +18~19 MB。继续压缩只能靠减少控件（把 4 个 ComboBox 换成只读文字，实测只省 0 MB）或把 `FolderDialog` 改成按需 `createObject`（上限约 3 MB），收益与改动量不成比例。

**排查手段**：用户反馈内存高时，先用 `GetProcessMemoryInfo` 看 working set 与 private 的差值、`GetProcessHandleCount` 看句柄；**private bytes 单次采样可摆动 ±40 MB，不可作判据**，working set 与句柄数才可靠。

---

## 4. 数据库落在 `build/bin/data` 而不是 AppData（沙箱环境特有）

**现象**：`docs` 定的存储策略是优先 `QStandardPaths::AppDataLocation`（`C:/Users/<user>/AppData/Roaming/MusicPlayer3/MusicPlayer3`），不可写才回退到可执行文件旁的 `data/`。实测本机启动后实际用的是 `build/bin/data/playlists.db`，AppData 里那份 49 KB 的库自 2026-11-27 起再没被写过。

**根因**：`directory_is_writable()` 在 AppData 目录里创建探测文件失败，报「拒绝访问」，于是 `resolve_storage_path()` 走回退分支。**这不是 ACL 问题，也不是程序 bug**：同一个 Qt 探针程序放在 `D:/Existent/`、`/tmp`、`C:/Users/xiyufe/` 下运行都能成功写入 AppData，只有放在工作区 `D:/Stuff/Documents/deepseek-harness/Music Player` 下运行时被拒。这是 DSH 沙箱按可执行文件所在目录施加的写限制，只影响在这个工作区里运行的构建产物。

**影响**：仅限开发期。用户从正式安装目录运行时不触发（不在沙箱工作区内），会正常使用 AppData。因此不改代码、不调整回退逻辑——回退本身就是为「AppData 不可写」设计的正确行为，删掉它反而会让程序在真正不可写的环境下直接失败。

**验证方法（复现）**：把同一个写探测程序分别复制到工作区内与工作区外运行，对比 `QTemporaryFile::open()` 的结果。工作区内返回 0 +「拒绝访问」，工作区外返回 1。

---

## 5. 内存占用：实测账本与三处已修的浪费

**现象**：用户报「内存占用太大了」。满库（1482 首 + 400 条队列）启动后 working set 约 159 MB、private 约 331 MB，启动瞬间峰值 394 MB / private 697 MB。看起来比记事本大一个数量级。

**先给结论**：**working set 159 MB 对 Qt Quick 桌面应用属正常量级**，不是缺陷。同一台机器、同一个 Qt、同样的 D3D11 后端，只放 Button/Switch/CheckBox/ProgressBar/Text 的纯 Qt 基线程序就要 **85.4 MB**（private 173.8，`QGuiApplication` 之后只有 23.3 MB，剩下 62 MB 全是场景与控件样式）。用户报的「太大」大约对应 private 或者启动峰值，那两个确实可以解释也可以压。

**启动峰值不是稳态**：`WS=393.8 / private=697.2` 只出现在启动后一秒内，约 3 秒回落到 159.7。是分配峰值，不是常驻。

**四项测试（用户 m09922 指定的顺序）**：

| # | 测试 | 结果 |
| --- | --- | --- |
| 1 | `cacheBuffer: 0` + `reuseItems: true` | **降幅大，锁定 QML 视图层**：点开 1482 行曲目表，167.5/425.4 MB → **144.2/320.1 MB**，省 23 MB working set / 105 MB private |
| 2 | `Image` 加 `sourceSize` | 全项目只有一处 `Image`（底栏 44×44 封面）。已加 `sourceSize`（2× 供高 DPI），但**降幅无法单独归因**——同一轮还改了 `cacheBuffer`，且封面只在换歌时解码 |
| 3 | C++ 侧模型内存估算 | **模型不是问题**：`MP3_MEM_REPORT=1` 打印每 200 行约 117 KiB，1482 行约 **0.85 MB**，远低于 40 MB 阈值，**不需要惰性加载** |
| 4 | 对象数与绑定数 | **没有对象泄漏**：整轮切七个页面，3 秒与 20 秒两次采样都是 **855 objects**，完全相同 |

**三处真浪费，已修**：

1. **`ListView` 默认的屏幕外缓冲**。每个 `ListView` 默认在两端之外保留一屏 delegate 并在离开时销毁，滚 1482 行等于反复建/扔几百棵 delegate 树。全部列表加 `cacheBuffer: 0` + `reuseItems: true`（`TrackTable`/`GroupTree`/`RecentPlays`/`StatsPage`/`QueuePanel`/`PlaylistPanel`×2/`LibraryNav`）。两个 `TreeView`（`LibraryNav` 文件夹树、`SettingsPage:355`）只加 `reuseItems: true`——**`TreeView` 是 `TableView` 的子类，有 `reuseItems` 但没有 `cacheBuffer`**（查 `QtQuick/plugins.qmltypes`：`QQuickItemView` 两个都有、`QQuickTableView` 只有 `reuseItems`）。

2. **三个 `GroupTree` 实例同时存在**。`Main.qml` 原来写的是 `GroupTree { kind: 0 }` / `{ kind: 1 }` / `{ kind: 2 }` 三份，各自持有一份完整数据（艺术家列表、约 1400 个专辑/艺术家对、所有展开 map）。用户把三个视图都点过一遍之后，这三份副本常驻不回落——实测 145 → 225 MB。改为单个 `GroupTree { kind: Math.max(0, window.libraryView - 1) }`，`StackLayout` 的 `currentIndex` 改成 `=== 0 ? 0 : 1`（`GroupTree` 本来就有 `onKindChanged: reload()`）。

3. **`Image` 缺 `sourceSize`**。`CoverProvider` 已把 pixmap 限到 512 px，但底栏那个 `Image` 只画 44 px，没有 `sourceSize` 时 512 px 的副本会一直驻留到换歌。

**修复后**：启动 `WS=136.4 / private=263.6`；切过全部页面并静置后 `136.5 / 332.8`；连续三轮页面循环（标题→艺术家→专辑→艺术家专辑→标题）后静置 30 秒仍是 `136.6 / 335`。**working set 比修复前降约 23 MB，且不再出现「越用越大不回落」。** 切换瞬间仍会看到 255–412 MB 的采样，那是分配峰值，约 30 秒后回落到起点。

**还想再压只有三条路，都属动结构，本轮没做**：①三个 `GroupTree` 的数据改按需分页；②`StackLayout` 里不活跃的页面真正销毁（现在靠 `SettingsPage` 的 `Loader{active:}` 已做，曲库页没有）；③换原生控件（`QTreeView`/`QListView` + `QQuickWidget`）——等于放弃 QML 的样式统一，与 ARCHITECTURE §9 的定案冲突。

**测量注意**：`private bytes` 单次采样可摆动 ±40 MB，**不可作判据**；只有 working set 与 handles 稳定（见第 3 条末尾）。测页面前先用 `pin.ps1` 固定窗口位置，`click.ps1` 本身会让窗口移动，位置一变所有行坐标都失效。

**复现手段**：`MP3_MEM_REPORT=1 ./build/bin/mp3_windows_app.exe` 会在启动 3 秒与 20 秒各打一次 `[objects] N objects` 与前十名类型计数，以及 `track model: N rows, ~K KiB`。
