# 构建与测试

ohsnap 使用 C++17、Qt 6 和 Windows API。应用入口位于 `src/main.cpp`。CMake 将核心逻辑和窗口组件分别编译为 `ohsnap_core` 和 `ohsnap_ui`。

## 开发环境

在 Windows 上准备以下工具。

- Qt 6.11.1（MinGW 64 位），包含 Core、Gui、Widgets 和 Test
- MinGW 13.1、CMake 3.22 或更高版本、Ninja

### 使用 CMake

将 Qt、MinGW、CMake 和 Ninja 的可执行文件目录加入当前终端的 `PATH`，并将 `QT_ROOT` 指向 Qt 安装目录。在项目根目录用 PowerShell 运行以下命令。

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$env:QT_ROOT" -DCMAKE_CXX_COMPILER=g++
cmake --build build --parallel
ctest --test-dir build --output-on-failure
.\build\ohsnap.exe
```

### 使用批处理脚本

脚本从 `QT_ROOT` 和 `MINGW_ROOT` 加载工具链，也可以将 `OHSNAP_QT_ENV` 指向设置这两个变量的批处理文件。脚本预期 Qt 根目录中有 `ninja.exe`，其 `bin` 子目录中有 CMake、CTest 和 windeployqt。

| 命令 | 用途 |
| --- | --- |
| `.\build.bat` | 编译 Release 版 |
| `.\run.bat` | 编译并启动应用，支持传入启动参数 |
| `.\test.bat` | 编译并运行核心逻辑、滚动拼接和离屏界面测试 |
| `.\deploy.bat` | 构建并测试，将程序和运行库打包到 `dist/` |

打包前请退出正在运行的便携版。`deploy.bat` 会更新 `dist/` 中的程序和运行库，保留配置、日志及其他已有文件。分发时请仅打包运行所需的文件和许可说明。

## 滚动截图测试

在可交互的 Windows 桌面中启动一个 ohsnap 实例，使用默认的 `F1` 快捷键。在 PowerShell 中运行双向滚动测试。

```powershell
.\tests\scroll-smoke.ps1 -OhsnapPid (Get-Process ohsnap).Id -OutDir build\smoke -Scenario Both
```

脚本会模拟键鼠操作，测试时请勿操作键鼠。默认会保存桌面截图，添加 `-NoScreenshots` 可仅在内存中比对像素。复制测试会尝试恢复剪贴板中的文字或图片，其他格式可能丢失。若要保持剪贴板不变，请使用 `-Finish Pin`。

`-Scenario` 可选 `Down`、`Up`、`Both`、`Fast`、`Jump` 和 `Contents`。使用 `-Finish Pin` 测试长图贴图，使用 `-CancelSaveFirst` 检查取消保存后能否继续操作。

### 性能与拼接验证

运行 `.\tests\probe.bat` 可测量私有内存、句柄和单核 CPU 占用。以下测试可以单独运行，不会模拟键鼠输入。

| 命令 | 验证内容 |
| --- | --- |
| `.\tests\probe.bat realScrollingViewport` | 在 Windows 窗口中抓取列表，逐像素核对双向长图 |
| `.\tests\probe.bat playingVideoViewport` | 在持续播放动态内容的评论区慢滚、反向滚动，检查长图高度和分隔线位置 |
| `.\tests\probe.bat commentFeedSweep` | 检查明暗主题下不同滚动步长、中间帧恢复和跨评论串误拼 |
| `.\tests\probe.bat longDocumentCost` | 测量 12,240 行长图的扩展、失配、重定位耗时和额外私有内存 |
| `.\tests\probe.bat integerZoomPreservesPixels` | 逐像素验证两倍贴图 |

## 诊断选项

- `--capture-now` 启动后立即截图。
- `--show-settings` 启动后打开设置。
- `--log` 将日志写入与 `ohsnap.ini` 同目录的 `ohsnap.log`。设置 `QT_LOGGING_RULES=ohsnap.scroll.debug=true` 可记录每帧的拼接结果和耗时。
- `OHSNAP_SCROLL_DUMP` 指定保存滚动截图原始帧的目录。原始帧包含屏幕内容，仅在本地排查问题时启用。
