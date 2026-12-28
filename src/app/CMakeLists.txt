# WIN32：窗口子系统，不然每次启动（含 VS 调试、便携包双击）Windows 都会附带一个
# 控制台窗口。入口由 Qt 在 finalize 时自动补 Qt6::EntryPoint，qDebug 输出改走
# OutputDebugString，VS 的「输出」窗口照常能看到。
qt_add_executable(octograb WIN32
    main.cpp
)

qt_add_qml_module(octograb
    URI OctoGrab
    QML_FILES
        Main.qml
        SettingsWindow.qml
        WebVideoPane.qml
        EpisodeSelection.qml
        EpisodeAcquisition.qml
        EpisodePanel.qml

    SOURCES
        appsession.h
        appsession.cpp
        webvideoview.h
        webvideoview.cpp
        candidatepreview.h
        candidatepreview.cpp
    IMPORTS
        TARGET octograb_ui
        # 设置窗选目录用 QtQuick.Dialogs 的 FolderDialog。声明在 IMPORTS 里，
        # qmldir 与 windeployqt 才看得到这条依赖；它的类型名（FolderDialog 等）
        # 不与 OctoGrab.UI 里任何控件重名，不会像 QtQuick.Controls 那样制造二义性。
        QtQuick.Dialogs
)

# EntryListModel、BackendStatusModel 与 tierchoices/formatchoices 不带任何 QML 宏，
# 只依赖 QtCore，所以 tests/ 下的测试能把这些 .cpp 直接编进去，在无 GUI 的环境里跑。
target_sources(octograb PRIVATE
    backendstatusmodel.h
    backendstatusmodel.cpp
    collectionlistmodel.h
    collectionlistmodel.cpp
    entrylistmodel.h
    entrylistmodel.cpp
    queueactions.h
    queueactions.cpp
    systemtray.h
    systemtray.cpp
    fontsetup.h
    fontsetup.cpp
    tierchoices.h
    tierchoices.cpp
    formatchoices.h
    formatchoices.cpp
    pastedlink.h
    pastedlink.cpp
)

target_link_libraries(octograb PRIVATE
    Qt6::Quick
    Qt6::QuickControls2
    octograb_ui
    octograb_core
)

# 发布 manifest：把执行级别钉成 asInvoker（只有微信装证书那一步单独提权），
# 并声明 Win10/11、PerMonitorV2、长路径。理由写在文件里。MSVC 认 .manifest 源，
# 会把它并进 exe 内嵌的那份。
# 应用图标：Windows 资源 .rc 把多分辨率 .ico 嵌进 exe（Explorer / 快捷方式），
# 下面的 qt_add_resources 把对应尺寸 PNG 打进 qrc，供 QGuiApplication::setWindowIcon 使用。
target_sources(octograb PRIVATE
    octograb.manifest
    octograb.rc
)

qt_add_resources(octograb "octograb_icons"
    PREFIX "/OctoGrab"
    FILES
        resources/octograb-16.png
        resources/octograb-24.png
        resources/octograb-32.png
        resources/octograb-48.png
        resources/octograb-256.png
)

# 单目录发布：`cmake --install <build> --prefix <stage>` 把 octograb.exe 放到包根，
# 剩下的 Qt 运行时由 scripts/package.bat 调 windeployqt 补齐（见该脚本）。
install(TARGETS octograb RUNTIME DESTINATION .)

# 包里留一张自述版本，解压出来就知道这是哪一版。CMAKE_INSTALL_PREFIX 转义后在
# 安装期求值，才会跟着 --prefix 走，而不是写死 configure 时的前缀。
install(CODE "file(WRITE \"\${CMAKE_INSTALL_PREFIX}/version.txt\" \"OctoGrab ${PROJECT_VERSION}\n\")")

# WebView2 仅静态链接加载器，浏览器运行时由系统提供。离线构建可指定同版本 NuGet 包。
set(webview_version "1.0.3537.50")
set(webview_hash "5ea526bbd728adda0da4d31219267e96460494a427e4894c4e09d9f320f4b9aa")
set(webview_dir "${CMAKE_BINARY_DIR}/webview2-${webview_version}")
set(OCTOGRAB_WEBVIEW2_PACKAGE "" CACHE FILEPATH "Local Microsoft.Web.WebView2 NuGet package")
set(webview_package "${OCTOGRAB_WEBVIEW2_PACKAGE}")
if(NOT webview_package)
    set(webview_package "${webview_dir}.zip")
    file(DOWNLOAD
        "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/${webview_version}/microsoft.web.webview2.${webview_version}.nupkg"
        "${webview_package}" EXPECTED_HASH SHA256=${webview_hash} TLS_VERIFY ON TIMEOUT 120)
else()
    file(SHA256 "${webview_package}" actual_hash)
    if(NOT actual_hash STREQUAL webview_hash)
        message(FATAL_ERROR "Expected Microsoft.Web.WebView2 ${webview_version} package (SHA256 mismatch)")
    endif()
endif()
if(NOT EXISTS "${webview_dir}/ready")
    file(ARCHIVE_EXTRACT INPUT "${webview_package}" DESTINATION "${webview_dir}"
        PATTERNS "build/native/include/*" "build/native/x64/WebView2LoaderStatic.lib" "LICENSE.txt")
    file(TOUCH "${webview_dir}/ready")
endif()
add_library(webview_sdk INTERFACE)
target_include_directories(webview_sdk SYSTEM INTERFACE "${webview_dir}/build/native/include")
target_link_libraries(webview_sdk INTERFACE "${webview_dir}/build/native/x64/WebView2LoaderStatic.lib" version shlwapi)
target_link_libraries(octograb PRIVATE webview_sdk)
qt_add_resources(octograb episode_reader PREFIX "/" FILES episodes.js)
install(FILES "${webview_dir}/LICENSE.txt" DESTINATION . RENAME WebView2-LICENSE.txt)
