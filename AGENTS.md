# Repository Guidelines

## Project Structure

ohsnap is a Windows screenshot utility built with C++17 and Qt 6. Start with `src/main.cpp` and `src/App.cpp` for startup, hotkeys, and the tray icon, which Qt draws at runtime. Under `src/`, use `capture/` for selection overlays, `pin/` for pinned images, `scroll/` for scrolling capture and stitching, and `settings/` for preferences and autostart.

Register new files in `CMakeLists.txt`. Put logic that works without windows in `ohsnap_core` and Qt Widgets code in `ohsnap_ui`. Keep generated files in `build/` and `dist/` out of commits.

## Build, Test, and Run

Run these commands in PowerShell from the repository root. `scripts/load-qt-env.bat` looks for `QT_ROOT` and `MINGW_ROOT` first, then a `qt-env.bat` specified by `OHSNAP_QT_ENV`, then the shared Qt 6.11.1 and MinGW 13 toolchain.

- `.\build.bat` builds `build\ohsnap.exe` in Release mode with CMake and Ninja.
- `.\run.bat --log` builds and launches the tray app with logging enabled. Press F1 to capture.
- `.\test.bat` builds and runs both Qt Test suites through CTest.
- `.\deploy.bat` builds, tests, and refreshes the standalone `dist/` package. It preserves `ohsnap.ini` and `ohsnap.log`.

## Coding Style

Indent with four spaces. Open class and function braces on a new line and control-flow braces on the same line. Use PascalCase for classes and matching filenames (`CaptureSession.h`, `CaptureSession.cpp`), lowerCamelCase for functions, `m_` for members, and `k` for constants such as `kOverlayGoneMs`. Follow nearby code for formatting. No formatter or linter is configured.

## Testing Guidelines

Add regression cases as descriptive private slots in `tests/test_core.cpp` or `tests/test_stitcher.cpp`. Pair data-driven cases with a matching `_data()` slot. No coverage threshold is configured.

For scrolling changes, launch one instance with the default F1 hotkey, then run the bidirectional smoke test. Leave the mouse and keyboard idle while the script controls them.

```powershell
.\tests\scroll-smoke.ps1 -OhsnapPid (Get-Process ohsnap).Id -OutDir build\smoke -Scenario Both
```

## Commits and Pull Requests

Git history is unavailable in this checkout. Use short, imperative subjects such as `Fix duplicate rows when scrolling upward`. In pull requests, describe the behavior change, link relevant issues, and list tests run. Include redacted screenshots for visible UI changes.
