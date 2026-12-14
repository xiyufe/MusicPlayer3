# MusicPlayer3

一款开源音乐播放器，**以 Android 为主线**，Windows 为次要端（功能不残，只是排期在后）。GPL-3.0-or-later。

当前进度：v0.4 Android 打通已完成（曲库、均衡器、统计三页接真界面，设置页仍是占位）；v0.3 曲库只剩封面缩略图缓存。版本状态见 [docs/Roadmap.md](docs/Roadmap.md)，逐条功能与完成情况见 [docs/Todolist.md](docs/Todolist.md)。

## 依赖

Core 依赖 FFmpeg、TagLib、SQLite、miniaudio、utf8proc。FFmpeg、miniaudio、utf8proc 与 Android 用的 TagLib、SQLite 都已 vendor 进仓库；Windows 端的 TagLib 与 SQLite 从 MSYS2 装，见下一节。

## 构建与运行（Windows）

### 1. 装 MSYS2 UCRT64 工具链

装 [MSYS2](https://www.msys2.org/)，在 **UCRT64** shell 里装：

```sh
pacman -S --needed mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-cmake \
  mingw-w64-ucrt-x86_64-qt6-base mingw-w64-ucrt-x86_64-qt6-declarative \
  mingw-w64-ucrt-x86_64-qt6-shadertools \
  mingw-w64-ucrt-x86_64-taglib mingw-w64-ucrt-x86_64-sqlite \
  mingw-w64-ucrt-x86_64-ninja mingw-w64-ucrt-x86_64-pkgconf
```

Qt 6 要 base、declarative、shadertools 三个包，`qt6-shadertools` 是 `QtQuick.Effects` 的依赖，漏了运行时报 QML 模块缺失。

`pkgconf` 提供 `pkg-config`，CMake 靠它找 TagLib 与 SQLite。

### 2. 配置与编译

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/bin/mp3_windows_app.exe
```

只有这一个构建目录。FFmpeg 默认用仓库里的 `third_party/ffmpeg-audio/win64/`，配置输出里有一行 `FFmpeg backend from MP3_FFMPEG_ROOT=...` 确认选了哪个。`-DMP3_USE_SYSTEM_FFMPEG=ON` 改为由 pkg-config 找系统 FFmpeg。

| 开关 | 作用 |
| --- | --- |
| `MP3_BUILD_WINDOWS_APP=OFF` | 只构建 Core 与测试；没有 Qt 的机器上自动跳过前端 |
| `MP3_BUILD_TESTS=OFF` | 跳过测试 |
| `MP3_ENABLE_WARNINGS_AS_ERRORS=ON` | 警告当错误（CI 用） |

配置阶段逐项打印探测结果（`TagLib enabled (2.3.2)`、`SQLite enabled (3.54.1)`、`miniaudio backend enabled`）。缺任何一个库不会中断构建，对应的功能被关掉。

### 3. 发布

`windeployqt6.exe build/bin/mp3_windows_app.exe` 把 Qt 的 DLL 和 QML 模块拷到 exe 旁边。

## 构建与运行（Android）

### 1. 装 JDK 21

AGP 9 要求 JDK 17+，用 21。

### 2. 装 Gradle 9.9.3

仓库没有 gradle wrapper，用独立安装的 Gradle，并把它的 `bin` 加进 `PATH`。AGP 9.4.1 要求 Gradle 9.x。

### 3. 装 Android SDK 组件

用 `sdkmanager`：

```sh
sdkmanager "platforms;android-37.2" "build-tools;37.0.0" "ndk;28.2.13676358"
```

- `compileSdk = 37`、`compileSdkMinor = 2`：androidx.core 1.19 与 compose-ui 1.13 都要求 37.1，minor 必须写死，否则解析到 37.0 然后失败。
- `ndk;28.2.13676358`：版本号 AGP 从 `local.properties` 的 SDK 路径下找，装错版本会找不到工具链。
- CMake 由 Gradle 调用宿主机的那一份，不需要装 SDK 里的 cmake 包。

### 4. 写 `local.properties`

这个文件不进版本库（每台机器的 SDK 路径不同）：

```properties
sdk.dir=<Android SDK 路径>
```

### 5. 编译

```sh
cd apps/android
JAVA_HOME=<JDK 21 路径> gradle :app:assembleRelease
```

产物在 `apps/android/app/build/outputs/apk/release/app-release-unsigned.apk`（18,114,773 B）。`assembleDebug` 打调试包，装到手机用 `adb install -r`。

只有 `arm64-v8a` 一个 ABI，不能用 x86_64 模拟器测试。

native 部分由 AGP 通过 `apps/android/app/src/main/cpp/CMakeLists.txt` 调用同一份 `core/` 源码编译，参数是 `-DMP3_BUILD_TESTS=OFF -DMP3_BUILD_WINDOWS_APP=OFF -DMP3_FFMPEG_ROOT=<仓库>/third_party/ffmpeg-audio/android-arm64`。

## 架构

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
  android/            Kotlin + Compose 前端
docs/                 设计文档
third_party/miniaudio/ 单头文件，vendor 进仓库（MIT-0）
third_party/utf8proc/  归一化库源码，vendor 进仓库（MIT）
third_party/taglib/    TagLib 源码，vendor 进仓库（LGPL-2.1 / MPL-2.0）
third_party/sqlite/    SQLite amalgamation，vendor 进仓库（public domain）
third_party/ffmpeg-audio/win64/  自编译的音频专用 FFmpeg 9.1（4 个 DLL + 头文件 + 导入库，LGPL-2.1+）
```

逐文件职责见 [docs/FileTree.md](docs/FileTree.md)。

## 文档

| 文件 | 内容 |
| --- | --- |
| [docs/Why.md](docs/Why.md) | 全项目的「为什么」：每个决策的依据 |
| [docs/How.md](docs/How.md) | 全项目的实现索引，链到 `文件:行` |
| [docs/Architecture.md](docs/Architecture.md) | 分层、线程模型、平台差异 |
| [docs/DataModel.md](docs/DataModel.md) | SQLite schema 与字段语义 |
| [docs/Dependencise.md](docs/Dependencise.md) | 依赖清单、许可证矩阵、体积预算 |
| [docs/Roadmap.md](docs/Roadmap.md) | 版本状态与范围 |
| [docs/Todolist.md](docs/Todolist.md) | 功能清单与完成状态 |
| [docs/WindowsUI.md](docs/WindowsUI.md) | Windows 端界面：布局、列宽、右键菜单、分组浏览、空状态 |
| [docs/AndroidUI.md](docs/AndroidUI.md) | Android 端界面：布局、控件参数、手势、曲库扫描、迷你播放器 |
| [docs/KnownIssues.md](docs/KnownIssues.md) | 已复现但决定不绕过的平台/第三方问题 |
| [docs/Collaboration.md](docs/Collaboration.md) | 协作规则、已犯错误的清单与做法 |
| [docs/FileTree.md](docs/FileTree.md) | 源代码树：每个文件实现了什么 |
| [docs/MetaDocs.md](docs/MetaDocs.md) | 文档体系自身：每份文档该写什么 |

## 协议

GPL-3.0-or-later，见 [LICENSE](LICENSE)。依赖许可证矩阵见 [docs/Dependencise.md](docs/Dependencise.md) §5。
