# 架构设计

MusicPlayer3 的分层、线程模型与跨平台约定。决策依据见 [Why.md](Why.md)，实现位置见 [How.md](How.md)，逐文件对应见 [FileTree.md](FileTree.md)。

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

UI 层各自包含像素、手势、动画、平台惯例，不含任何播放逻辑。App 层持有状态、做平台集成，不碰音频数据。

## 2. 线程模型：设备即时钟

**声卡回调就是主时钟。** 设备每次需要 N 帧，直接在回调里从环形缓冲区取 N 帧；取不到就写静音并记一次 underrun。不存在第二个时钟。

```text
   ┌──────────────┐   解码    ┌──────────────┐   取帧    ┌──────────────┐
   │ 解码线程      │ ────────▶ │ 环形缓冲区    │ ────────▶ │ 声卡回调线程  │
   │ (预读 1–2 s) │  写入     │ (无锁 SPSC)  │  读取     │ (实时优先级)  │
   └──────────────┘           └──────────────┘           └──────────────┘
```

- 解码线程跑到缓冲区满，然后等待。
- 缓冲区水位低于阈值（约 0.5 s）时唤醒解码线程。
- 声卡回调只做：读环形缓冲区 → 过 DSP（EQ、音量）→ 写入设备缓冲。全部定长、无分配、无锁。
- 解码慢于实时时，症状是一次可听见的 underrun；音调不会逐渐变调。

由此得到三条性质：seek 不必停流（清空环、重新填充，插入的静音长度等于重填时间）；gapless 自然成立（换曲对声卡不可见）；交叉淡化在写入环时完成。取舍见 [Why.md](Why.md) §2.1。

## 3. 时间单位：帧

引擎内部所有位置、长度、时长都用 `FrameCount`（`int64_t` 帧数），不用 `double` 秒。

- 换算成秒是 `frames_to_seconds()`，换算成纳秒是 `frames_to_ns()`，都是一次除法，不丢信息。
- 判断「播到结尾」用整数相等，不需要 epsilon。

`double` 秒只出现在两处：从文件读到的时长（FFmpeg 给的就是 double），以及 UI 显示。转换集中在少数几个函数里。依据见 [Why.md](Why.md) §2.2。

## 4. 音频格式

`AudioFormat` 描述三件事：采样率、声道布局、采样格式。

- **采样格式**区分交错（`S16`/`S32`/`F32`）与平面（`S16P`/`S32P`/`F32P`）。
- **声道布局**用枚举表示，「5.1 有 6 个声道」这个知识只存在于 `channel_count()` 一处。
- **管线内部统一 F32**，只在最后写设备缓冲时按设备要求转换。依据见 [Why.md](Why.md) §2.3。

## 5. 错误处理

Core 全部用返回值表达错误，不抛异常。

```cpp
struct Status {
    ErrorCode code = ErrorCode::Ok;
    std::string message;   // 仅用于诊断，不是给用户看的文案
    explicit operator bool() const { return code == ErrorCode::Ok; }
};
```

- 成功/失败一律用 `Status`。
- `message` 是给开发者看的英文诊断文本；面向用户的本地化文案由 App 层按 `ErrorCode` 生成。
- 实时线程内的失败路径必须无分配，那里用的 `Status` 消息要么是空串，要么来自静态字符串。逐接口的规则见各头文件注释。依据见 [Why.md](Why.md) §2.4。

## 6. 依赖与可选性

| 依赖 | 用途 | 缺失时 |
| --- | --- | --- |
| FFmpeg (libavformat/codec/util/swresample) | 解码与重采样 | 解码器报告 `NotSupported` |
| miniaudio（单头文件，vendor 进仓库） | 设备封装 | — |
| TagLib | 元数据与封面（两端同一个后端） | 元数据为空，仍可播放；封面回落音符字形 |
| SQLite | 媒体库 | 库功能不可用，仍可播放文件 |
| utf8proc（vendor 进仓库，C） | NFC/NFKC/casefold 归一化 | 派生键退化为原样字符串，不影响播放 |
| Qt 6 Quick | Windows 端 UI | App 层不构建 |

清单、许可证与体积见 [Dependencise.md](Dependencise.md)。

元数据只有一个后端：TagLib 2.3.2，两端同一版本。Windows 从 pkg-config 取，Android 从 `third_party/taglib/` vendor 源码并交叉编译成静态库。它也是唯一能写标签与唯一能读封面的后端。代价是 `libmp3jni.so` arm64 从约 20 MB 到 37 MB（未 strip）。依据见 [Why.md](Why.md) §5.1、§5.8。

两条约束：

- **Core 层在缺少任何一个可选依赖时都必须能编译通过**，`cmake -B build` 在只装了编译器的机器上也能成功。
- **所有第三方库只能出现在 `core/src/` 的某个 `.cpp` 里**，`core/include/mp3/` 下不许 `#include <libavcodec/...>`。

## 7. 平台差异

| 事项 | Windows | Android |
| --- | --- | --- |
| 音频输出 | WASAPI（共享 / 独占 / 位精确） | AAudio（8.0+），OpenSL ES 兜底 |
| 位精确可达性 | 独占模式可做到 | 仅 Android 14+ 部分 USB DAC 支持 `MIXER_BEHAVIOR_BIT_PERFECT`，属可选设备特性 |
| 缓冲大小 | 可低至 64 帧 | 通常 192–960 帧，由系统决定 |
| 采样率切换 | 重开流，断点至多几十毫秒 | 同；`Shared` 模式下 AAudio 走系统混音，通常固定 48 kHz |
| 后台播放 | 窗口关闭即退出（可配置） | `MediaSessionService` 前台服务 + 通知 |
| 文件访问 | 任意路径 | 读：`READ_MEDIA_AUDIO` 下 `/storage/emulated/0` 可直接 `opendir`/`stat`；写：不可（`EPERM`）。单个文件播放走 SAF 的 per-document 授权（`content://` → fd） |
| 曲库扫描 | 直接 `stat()` 枚举目录 | 同样直接 `stat()` 枚举目录，根是 `/storage/emulated/0/Music` 这类真实路径 |
| 元数据来源 | 文件本身 | 文件本身；MediaStore 可作补充 |

`AudioOutput` 把这些差异封装在两个实现后面。`Decoder` 在 Android 上要经文件描述符打开：`Decoder::open_fd(fd, display_name)` 的默认实现返回 `NotSupported`——只能按路径读的后端仍是合法解码器，只是不能服务 SAF；`Player::open_fd` 与 `Player::open` 共用同一段设备格式协商、解码线程与位置上报，只在「怎么拿到字节」这一步分叉。实现见 [How.md](How.md) §3.8。

**播放器不能住在界面里。** Android 端播放器的持有者是 `PlaybackService : MediaSessionService`，界面通过 `MediaController` 与它对话，`CorePlayer : SimpleBasePlayer` 把 Media3 的 play/pause/seek/位置转发给 `NativePlayer`。依据与三条推论见 [Why.md](Why.md) §6.3。

**两端跑同一份 `core/src/library_scanner.cpp`。** 扫描根不同，`fs_util.cpp` 里的 `opendir`/`readdir`/`stat` 是纯 POSIX，NDK 下不用改一行；增量判据用 `(file_size, file_mtime, fp_verified_at)`，与 Windows 一致。MediaStore 不参与变化检测。证据见 [Why.md](Why.md) §4.1、§4.2。

**路径比较规则是 ASCII 大小写不敏感，两端一致**（`folder_path_key()`，`core/src/library_folders.cpp:78`，无平台条件编译），且只对曲库的扫描根成立。外置卷上的边界见 [Why.md](Why.md) §4.3。

**枚举是可替换的一层。** `LibraryScanner` 拆成 `enumerate()`（只做步骤 1，产出 `std::vector<ScannedFile>`）与 `ingest()`（步骤 2–4），`scan()` 是两者串联；两端默认都走 `scan()`。`library.scan_method = saf` 那条路只能在 Kotlin 里枚举，届时是「Kotlin 打包列表 + 一次 JNI 调用」，三态剪枝、改名识别、指纹登记都不必复制。拆分细节见 [DataModel.md](DataModel.md) §2.8.2。

## 8. 尚未决定的事项

- 频谱可视化所需的 FFT 放在 Core 还是 App 层。
- 是否提供 Linux/macOS 构建（目前「尽力而为」；Web 端明确不做）。
- Android 端 UI 动效与桌面端的一致性标准（见 §9）。

已定案、不再讨论的两条：DSD 走 Windows DoP、Android 转 PCM；媒体库检索用普通列 + `LIKE`。

## 9. 两端各用各的 UI 框架

| | Windows | Android |
| --- | --- | --- |
| UI 技术栈 | Qt 6 Quick（QML + C++ 绑定） | Kotlin + Compose + Material 3 |
| 与 Core 的接口 | 直接 C++ 调用，QML 属性绑定 | JNI（App 层写桥，Core 侧只是一层薄 C 包装） |
| 媒体生态 | 自己管（窗口、任务栏缩略图、媒体键） | Media3 接管通知栏、锁屏、蓝牙按键 |
| 构建 | CMake + MinGW/MSVC + `windeployqt` | Gradle + AGP + NDK（交叉编译 Core） |

### 不变量

- Core 层一行代码都不用为此改。
- [DataModel.md](DataModel.md) 里所有表两端共用；曲库本就不同步，不存在「手机库和电脑库打架」。
- 同步协议、播放统计口径、`work_key` 聚合规则全部与平台无关。

### 一致性约束

- **设计规格先于实现**：配色、圆角、间距、字号、动效时长集中在一份规格里，两端只做「翻译」不做「发挥」。代码里的落点是 `apps/windows/qml/Theme.qml`（Windows 端唯一的设计规格来源，QML 里不出现 `Material.color(...)`、`Material.Shade*`、字面 hex 与数字字号），Android 侧对应 `ui/theme/`。
- **功能边界两端一致**：不允许「这个功能只有 Android 有」。允许平台特有交互（Windows 右键菜单、Android 长按菜单），不允许功能缺失。
- **Core 的能力只暴露一次**：JNI 桥与 QML 绑定都是对同一组 Core 接口的包装，不因「Android 好写」多开一个 Core 入口。
- **导航形态按输入设备分**：手机用 Material 3 `NavigationBar`（曲库 / 均衡器&混响 / 统计 / 设置，80 dp 高），桌面用左侧常驻侧栏；两端信息架构相同，容器不同。见 [WindowsUI.md](WindowsUI.md)、[AndroidUI.md](AndroidUI.md)。

### 视觉规格

- **统一设计语言**：Android 用 Material 3，Windows 用 Qt Quick 的 Material 风格向同一份规格对齐。允许的平台差异只有交互惯例与窗口形态两类。
- **Windows 用 Dense 变体**（`QT_QUICK_CONTROLS_MATERIAL_VARIANT=Dense`）：同一套设计语言，密度按输入设备调——手机 48 dp 触摸目标，桌面 32 dp 级。
- **标题栏与窗口边框走原生**（Windows 11 的 Mica / 自定义标题栏），不纳入「视觉规格必须一致」的范围。
- **字体引擎用 FreeType**：它属于渲染后端，不在视觉规格范围内，两套引擎在同一份界面上产出的截图无可辨差异。Android 走系统字体栈。
- **动态取色默认关闭**：设置里给开关（`ui.dynamic_color`，`device` 作用域）。开启后覆盖主色，强调色与语义色仍由项目控制。深色模式默认跟随系统，不属于风格选项。
- **动效曲线是形状近似**：Qt 6.12.1 的 QML `easing.bezierCurve` 赋值无效，当前取最接近各自 M3 目标的 Qt 命名曲线（`OutCubic`/`OutExpo`/`InCubic`），与 Android 端不是数值相同而是形状近似。见 [KnownIssues.md](KnownIssues.md) 第 2 条。

### 硬约束

- **Android 15 起对 targetSdk 35 的应用强制 edge-to-edge**，SafeArea 不是可选项，必须从一开始按「沉浸式 + 安全区避让」设计。