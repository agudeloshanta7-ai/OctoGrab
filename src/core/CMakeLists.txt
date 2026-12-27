qt_add_library(octograb_core STATIC
    include/core/backendadapter.h
    include/core/processshutdown.h
    include/core/backendid.h
    include/core/collectionaggregate.h
    include/core/coverfetcher.h
    include/core/downloadqueue.h
    include/core/douyinadapter.h
    include/core/douyinenvironment.h
    include/core/douyinoutput.h
    include/core/dtkadapter.h
    include/core/dtkoutput.h
    include/core/format.h
    include/core/linkprobe.h
    include/core/mediaentry.h
    include/core/medialibrary.h
    include/core/mediatranscoder.h
    include/core/namingtemplate.h
    include/core/applicationservice.h
    include/core/networktransfer.h
    include/core/platform.h
    include/core/provisioning.h
    include/core/proxyprobe.h
    include/core/router.h
    include/core/secretsettings.h
    include/core/routedentry.h
    include/core/tier.h
    include/core/thumbnailextractor.h
    include/core/wechatadapter.h
    include/core/wechatoutput.h
    include/core/ytdlpoutput.h
    include/core/ytdlpadapter.h
    applicationservice.cpp
    backendid.cpp
    collectionaggregate.cpp
    coverfetcher.cpp
    downloadqueue.cpp
    douyinadapter.cpp
    douyinenvironment.cpp
    douyinoutput.cpp
    dtkadapter.cpp
    dtkoutput.cpp
    linkprobe.cpp
    medialibrary.cpp
    mediatranscoder.cpp
    namingtemplate.cpp
    networktransfer.cpp
    platform.cpp
    processshutdown.cpp
    provisioning.cpp
    proxyprobe.cpp
    router.cpp
    secretsettings.cpp
    thumbnailextractor.cpp
    wechatadapter.cpp
    wechatoutput.cpp
    ytdlpoutput.cpp
    ytdlpadapter.cpp
)

target_include_directories(octograb_core
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

# 应用服务层与适配器只依赖 QtCore：QProcess、QJsonDocument 都在这里，不链接 Quick / Qml。
# Network 是后端供给（ADR-0003 的自动那一半）要的：HttpTransfer 的真实实现在 networktransfer.cpp。
# Gui 是封面抓取（票 21）要的：QImage 解码与缩放。它不是 QML 模块，QImage 在无 QGuiApplication
# 的 guiless 测试里照样能用，所以无 GUI 的测试照样跑得动。
target_link_libraries(octograb_core
    PUBLIC
        Qt6::Core
        Qt6::Network
        Qt6::Gui
)

if(WIN32)
    target_link_libraries(octograb_core PRIVATE Crypt32)
endif()
