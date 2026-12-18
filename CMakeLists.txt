cmake_minimum_required(VERSION 3.22)

project(OctoGrab
    VERSION 0.5.0
    DESCRIPTION "多后端视频聚合下载工具"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Quick QuickControls2 QuickTest Test)
qt_standard_project_setup(REQUIRES 6.8)

enable_testing()

# QML 模块的构建产物按 URI 落位（<build>/qt/qml/OctoGrab/UI）。不设这个，Qt 会在 configure 时
# 警告 src/ui 的输出目录不以 OctoGrab/UI 结尾，qmllint 也就找不到模块——源码目录名从此与 URI 脱钩。
set(QT_QML_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/qt/qml")

add_subdirectory(src/core)
add_subdirectory(src/ui)
add_subdirectory(src/app)
add_subdirectory(tests)
