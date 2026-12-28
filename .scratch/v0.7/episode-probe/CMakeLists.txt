cmake_minimum_required(VERSION 3.22)
project(EpisodeProbe LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Quick QuickControls2 Test)
qt_standard_project_setup(REQUIRES 6.8)

get_filename_component(repo "${CMAKE_CURRENT_SOURCE_DIR}/../../.." ABSOLUTE)
set(sdk "${repo}/build/msvc-ninja/webview2-1.0.3537.50/build/native")
if(NOT EXISTS "${sdk}/include/WebView2.h")
    message(FATAL_ERROR "Configure the main project's msvc-ninja preset first (WebView2 SDK).")
endif()
set(QT_QML_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/qt/qml")
add_subdirectory("${repo}/src/core" core)
add_subdirectory("${repo}/src/ui" ui)

# 仅在独立构建树给原控件挂上观察器。保留真实的请求、清单、延迟发布及显隐实现。
set(view "${repo}/src/app/webvideoview.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${view}")
file(READ "${view}" original)
string(REPLACE "self->bind();" [=[
    self->bind();
    extern void observe(WebVideoView *, ICoreWebView2Controller *, ICoreWebView2_4 *);
    observe(self->view, self->controller.Get(), self->web.Get());
]=] instrumented "${original}")
if(instrumented STREQUAL original)
    message(FATAL_ERROR "WebVideoView binding changed. Check the probe attachment point.")
endif()
file(CONFIGURE OUTPUT observedview.cpp CONTENT "@instrumented@" @ONLY)

qt_add_executable(episode_probe main.cpp acquire.cpp observedview.cpp "${repo}/src/app/webvideoview.h"
                  "${repo}/src/app/fontsetup.cpp")
qt_add_resources(episode_probe pages PREFIX "/" FILES Window.qml page.js)
target_include_directories(episode_probe PRIVATE "${repo}/src/app" "${sdk}/include")
target_link_libraries(episode_probe PRIVATE Qt6::Quick Qt6::QuickControls2 Qt6::Test
                      octograb_ui octograb_core "${sdk}/x64/WebView2LoaderStatic.lib" version shlwapi)
