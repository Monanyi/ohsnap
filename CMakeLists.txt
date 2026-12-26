cmake_minimum_required(VERSION 3.22)

project(ohsnap VERSION 0.1.1 LANGUAGES CXX RC)

include(CTest)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.5 REQUIRED COMPONENTS Core Gui Widgets)

qt_standard_project_setup()

# Everything without windows of its own, shared by the app and the tests.
qt_add_library(ohsnap_core STATIC
    src/GlobalHotkey.cpp
    src/GlobalHotkey.h
    src/scroll/ScreenGrabber.cpp
    src/scroll/ScreenGrabber.h
    src/scroll/ScrollStitcher.cpp
    src/scroll/ScrollStitcher.h
    src/scroll/Stitcher.cpp
    src/scroll/Stitcher.h
    src/scroll/StitchQueue.cpp
    src/scroll/StitchQueue.h
    src/settings/Autostart.cpp
    src/settings/Autostart.h
    src/settings/Settings.cpp
    src/settings/Settings.h
)

target_include_directories(ohsnap_core PUBLIC src)

target_compile_definitions(ohsnap_core PUBLIC
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
)

target_link_libraries(ohsnap_core PUBLIC
    Qt6::Core
    Qt6::Gui
    user32
    gdi32
    advapi32
)

# The windows: shared by the app and the UI probe.
qt_add_library(ohsnap_ui STATIC
    src/Appearance.cpp
    src/Appearance.h
    src/App.cpp
    src/App.h
    src/ImageActions.cpp
    src/ImageActions.h
    src/capture/CaptureOverlay.cpp
    src/capture/CaptureOverlay.h
    src/capture/CaptureSession.cpp
    src/capture/CaptureSession.h
    src/pin/PinWindow.cpp
    src/pin/PinWindow.h
    src/scroll/ScrollCapture.cpp
    src/scroll/ScrollCapture.h
    src/settings/SettingsDialog.cpp
    src/settings/SettingsDialog.h
)

target_link_libraries(ohsnap_ui PUBLIC
    ohsnap_core
    Qt6::Widgets
)

configure_file(src/ohsnap.rc.in ohsnap.rc @ONLY)
qt_add_executable(ohsnap
    WIN32
    src/main.cpp
    "${CMAKE_CURRENT_BINARY_DIR}/ohsnap.rc"
)

target_compile_definitions(ohsnap PRIVATE OHSNAP_VERSION="${PROJECT_VERSION}")
target_link_libraries(ohsnap PRIVATE ohsnap_ui)

# Release builds ship without debugging symbols.
if(MINGW)
    target_link_options(ohsnap PRIVATE $<$<CONFIG:Release>:-s>)
endif()

if(BUILD_TESTING)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    qt_add_executable(ohsnap_tests tests/test_core.cpp)
    target_link_libraries(ohsnap_tests PRIVATE ohsnap_core Qt6::Test)
    add_test(NAME ohsnap_tests COMMAND ohsnap_tests)

    qt_add_executable(ohsnap_stitcher_tests tests/test_stitcher.cpp tests/CommentFeed.h)
    target_link_libraries(ohsnap_stitcher_tests PRIVATE ohsnap_core Qt6::Test)
    add_test(NAME ohsnap_stitcher_tests COMMAND ohsnap_stitcher_tests)

    qt_add_executable(ohsnap_widget_tests tests/test_widgets.cpp)
    target_link_libraries(ohsnap_widget_tests PRIVATE ohsnap_ui Qt6::Test)
    set_target_properties(ohsnap_widget_tests PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/widget-tests")
    add_test(NAME ohsnap_widget_tests COMMAND ohsnap_widget_tests -platform offscreen)
    set_tests_properties(ohsnap_widget_tests PROPERTIES ENVIRONMENT "QT_QPA_FONTDIR=$ENV{WINDIR}/Fonts")

    # Opens real, non-activating test windows to measure memory, handles and
    # CPU, so it is not part of ctest: run it with tests\probe.bat.
    qt_add_executable(ohsnap_ui_probe tests/probe_ui.cpp tests/CommentFeed.h)
    target_link_libraries(ohsnap_ui_probe PRIVATE ohsnap_ui Qt6::Test psapi)
endif()
