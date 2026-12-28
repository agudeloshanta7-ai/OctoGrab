qt_add_executable(tst_applicationservice
    tst_applicationservice.cpp
    fakebackendadapter.cpp
    fakebackendadapter.h
    fakedtkserver.cpp
    fakedtkserver.h
)

target_link_libraries(tst_applicationservice PRIVATE
    Qt6::Test
    octograb_core
)
# 子目录首帧兜底全链路（v0.6 票 04）起真进程跑，假 ffmpeg 拷出来（照 tst_mediatranscoder 先例）。
add_dependencies(tst_applicationservice fakeffmpeg)
target_compile_definitions(tst_applicationservice PRIVATE
    OCTOGRAB_FAKEFFMPEG_DIR="$<TARGET_FILE_DIR:fakeffmpeg>"
)

qt_add_executable(tst_ytdlpadapter
    tst_ytdlpadapter.cpp
)

target_link_libraries(tst_ytdlpadapter PRIVATE
    Qt6::Test
    octograb_core
)

# 封面抓取器（票 21，ADR-0013）：下载接缝注假件不联网，解码与缩放用真 JPEG 字节验。
qt_add_executable(tst_coverfetcher
    tst_coverfetcher.cpp
)

target_link_libraries(tst_coverfetcher PRIVATE
    Qt6::Test
    octograb_core
)

# 格式转换器（票 22，ADR-0014）：判定矩阵与命令形状是纯函数；队列那半边（串行、
# 超时、失败保留原文件、进度）起真进程跑——进程是 fakeffmpeg 拷出来的假 ffmpeg/ffprobe，
# 不依赖本机装没装托管 ffmpeg。
qt_add_executable(tst_mediatranscoder
    tst_mediatranscoder.cpp
)

target_link_libraries(tst_mediatranscoder PRIVATE
    Qt6::Test
    octograb_core
)

# 假 ffmpeg/ffprobe：一个可执行拷两个名字认角色，环境变量指挥行为（见 fakeffmpeg/main.cpp）。
qt_add_executable(fakeffmpeg
    fakeffmpeg/main.cpp
)

target_link_libraries(fakeffmpeg PRIVATE
    Qt6::Core
)

add_dependencies(tst_mediatranscoder fakeffmpeg)
target_compile_definitions(tst_mediatranscoder PRIVATE
    OCTOGRAB_FAKEFFMPEG_DIR="$<TARGET_FILE_DIR:fakeffmpeg>"
)

# 录制 fixture 就地读取，不复制到构建目录：复制品会与仓库里的原件悄悄跑偏。
target_compile_definitions(tst_ytdlpadapter PRIVATE
    OCTOGRAB_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)

# 假 yt-dlp（v0.3 票 09）：暂停/恢复/取消的杀进程接缝起真进程跑——慢速下载、
# 挂死等杀、合并中途挂死三种演法，不依赖网络与真 yt-dlp（照 fakeffmpeg 先例）。
qt_add_executable(fakeytdlp
    fakeytdlp/main.cpp
)

target_link_libraries(fakeytdlp PRIVATE
    Qt6::Core
)

add_dependencies(tst_ytdlpadapter fakeytdlp)
target_compile_definitions(tst_ytdlpadapter PRIVATE
    OCTOGRAB_FAKEYTDLP_DIR="$<TARGET_FILE_DIR:fakeytdlp>"
)

# douyin 适配器。fixtures/douyin-upstream/run.py 是顶替上游的假 run.py：
# 它照真上游演「单条失败退出码仍是 0」与「产物落在配置 path 底下还套层级」，
# 于是起进程 → 认产物 → 报出处这条链能真跑一遍，不依赖本机装没装 douyin-downloader。
qt_add_executable(tst_douyinadapter
    tst_douyinadapter.cpp
)

target_link_libraries(tst_douyinadapter PRIVATE
    Qt6::Test
    octograb_core
)

target_compile_definitions(tst_douyinadapter PRIVATE
    OCTOGRAB_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)

# dtk 适配器（票 23，ADR-0015）。纯函数（映射/翻译/档位）不起服务就测；异步编排那半边
# 指 loopback 上的假 dtk 服务（fakedtkserver）真跑一遍 QNAM → 信封 → 轮询 → 取回，不碰外网。
qt_add_executable(tst_dtkadapter
    tst_dtkadapter.cpp
    fakedtkserver.cpp
    fakedtkserver.h
)

target_link_libraries(tst_dtkadapter PRIVATE
    Qt6::Test
    octograb_core
)

# 下载代理连通探针（v0.3 票 08）。QNAM + QNetworkProxy 指 loopback 假代理真跑一遍
# HTTP 代理 / SOCKS5 握手 / 407 鉴权往返，不碰外网（照 fakedtkserver 先例）。
qt_add_executable(tst_proxyprobe
    tst_proxyprobe.cpp
)

target_link_libraries(tst_proxyprobe PRIVATE
    Qt6::Test
    octograb_core
)

# 后端供给（ADR-0003 的自动那一半）。fixtures/provisioning 下是裁剪过的真实 GitHub
# releases/latest 响应与一个顶替 wx 发行包的小 zip——测试不联网，也不把 37MB 的真包入库。
qt_add_executable(tst_provisioning
    tst_provisioning.cpp
)

target_link_libraries(tst_provisioning PRIVATE
    Qt6::Test
    octograb_core
)

target_compile_definitions(tst_provisioning PRIVATE
    OCTOGRAB_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)

# douyin 自备目录的环境检测。fixtures/douyin-env 下是录制的真上游 pyproject.toml 与
# requirements.txt——版本与依赖清单要从它们里面读，所以拿真的来测；
# 探针那一条真起本机 python 跑仓库里的脚本，脚本与解释它的那半边于是一起被验。
qt_add_executable(tst_douyinenvironment
    tst_douyinenvironment.cpp
)

target_link_libraries(tst_douyinenvironment PRIVATE
    Qt6::Test
    octograb_core
)

target_compile_definitions(tst_douyinenvironment PRIVATE
    OCTOGRAB_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)

# 第一屏的 QML 面前那一层。只依赖 QtCore（QML_ELEMENT 在 AppSession 上，那个类型不编进来），
# 所以这个测试是无 GUI 的；两个 .cpp 直接编进来，跟 fakebackendadapter 同一个做法。
qt_add_executable(tst_entrylist
    tst_entrylist.cpp
    ${CMAKE_SOURCE_DIR}/src/app/queueactions.cpp
    ${CMAKE_SOURCE_DIR}/src/app/queueactions.h
    fakebackendadapter.cpp
    fakebackendadapter.h
    ${CMAKE_SOURCE_DIR}/src/app/entrylistmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/entrylistmodel.h
    ${CMAKE_SOURCE_DIR}/src/app/tierchoices.cpp
    ${CMAKE_SOURCE_DIR}/src/app/tierchoices.h
    ${CMAKE_SOURCE_DIR}/src/app/formatchoices.cpp
    ${CMAKE_SOURCE_DIR}/src/app/formatchoices.h
)

target_include_directories(tst_entrylist PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
add_dependencies(tst_entrylist fakeytdlp)
target_compile_definitions(tst_entrylist PRIVATE
    OCTOGRAB_FAKEYTDLP_DIR="$<TARGET_FILE_DIR:fakeytdlp>"
)

target_link_libraries(tst_entrylist PRIVATE
    Qt6::Test
    octograb_core
)

# 设置页三张状态卡的数据。buildBackendCards 是纯函数：三个后端的版本与可用性来自
# 完全不同的地方（托管清单 vs 自备目录的环境检测），压平成卡片的那一步在这里测，
# 界面那半边只负责画。与 tst_entrylist 同一个做法，.cpp 直接编进来、无 GUI。
qt_add_executable(tst_backendstatus
    tst_backendstatus.cpp
    ${CMAKE_SOURCE_DIR}/src/app/backendstatusmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/backendstatusmodel.h
)

target_include_directories(tst_backendstatus PRIVATE ${CMAKE_SOURCE_DIR}/src/app)

target_link_libraries(tst_backendstatus PRIVATE
    Qt6::Test
    octograb_core
)

# 微信后端的纯函数那一半。fixtures/wechat 下是本机跑真 exe 录制的 API 响应
# （/api/status 与 /api/proxy/certificate/status），所以"认不认得出上游说的话"这一半用真的测；
# 产物文件名那几条是按上游的模板渲染与文件名清洗规则造的，等真在微信里下一次再校准。
qt_add_executable(tst_wechatoutput
    tst_wechatoutput.cpp
)

target_link_libraries(tst_wechatoutput PRIVATE
    Qt6::Test
    octograb_core
)

target_compile_definitions(tst_wechatoutput PRIVATE
    OCTOGRAB_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
)

# 微信后端的适配器：临时区监视那半边用临时目录模拟（票 08 的验收项），
# 不起真代理——起代理要动系统代理与根证书，那是人工验收的事。
qt_add_executable(tst_wechatadapter
    tst_wechatadapter.cpp
)

target_link_libraries(tst_wechatadapter PRIVATE
    Qt6::Test
    octograb_core
)

qt_add_executable(tst_visualfoundation
    tst_visualfoundation.cpp
    ${CMAKE_SOURCE_DIR}/src/app/tierchoices.cpp
    ${CMAKE_SOURCE_DIR}/src/app/entrylistmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/entrylistmodel.h
    ${CMAKE_SOURCE_DIR}/src/app/formatchoices.cpp
    ${CMAKE_SOURCE_DIR}/src/app/fontsetup.cpp
    ${CMAKE_SOURCE_DIR}/src/app/fontsetup.h
)
target_link_libraries(tst_visualfoundation PRIVATE
    Qt6::QuickTest
    Qt6::QuickControls2
    octograb_ui
    octograb_core
)

# 断言页与样张页都从源码目录找（QUICK_TEST_SOURCE_DIR 是编译期宏），不依赖当前工作目录。
target_compile_definitions(tst_visualfoundation PRIVATE
    QUICK_TEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
)

# 中文回退的锁：QML 问不出字形实际落在哪个族（fontInfo.family 只报主族），
# 只有 C++ 把文本排一遍、看 glyph run 的 rawFont 才说实话。
qt_add_executable(tst_uifont
    tst_uifont.cpp
    ${CMAKE_SOURCE_DIR}/src/app/fontsetup.cpp
    ${CMAKE_SOURCE_DIR}/src/app/fontsetup.h
)
target_link_libraries(tst_uifont PRIVATE
    Qt6::Test
    Qt6::Gui
)

# 粘贴入口的链接提取（v0.2 票 01）。纯函数、只依赖 QtCore，.cpp 直接编进来、无 GUI，
# 与 tst_entrylist 同一个做法。
qt_add_executable(tst_pastedlink
    tst_pastedlink.cpp
    ${CMAKE_SOURCE_DIR}/src/app/pastedlink.cpp
    ${CMAKE_SOURCE_DIR}/src/app/pastedlink.h
)

target_include_directories(tst_pastedlink PRIVATE ${CMAKE_SOURCE_DIR}/src/app)

target_link_libraries(tst_pastedlink PRIVATE
    Qt6::Test
)

# 命名模板引擎（v0.6 票 03）。纯函数、只依赖 QtCore，无 GUI：逐占位符取值、缺值
# 省略带分隔符、sanitize、截断预算与无效模板校验都在这里测；盘上落点与撞名那半边
# 由 tst_applicationservice 经 MediaLibrary 接缝盯。
qt_add_executable(tst_namingtemplate
    tst_namingtemplate.cpp
)

target_link_libraries(tst_namingtemplate PRIVATE
    Qt6::Test
    octograb_core
)

# 合集实体行聚合（v0.6 票 06）。核心聚合纯函数无 GUI；CollectionListModel 与
# EntryListModel 的合集 scope 过滤随后同目标补进来（照 tst_entrylist 把 .cpp 直接编进的做法）。
qt_add_executable(tst_collection
    tst_collection.cpp
    ${CMAKE_SOURCE_DIR}/src/app/collectionlistmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/collectionlistmodel.h
    ${CMAKE_SOURCE_DIR}/src/app/entrylistmodel.cpp
    ${CMAKE_SOURCE_DIR}/src/app/entrylistmodel.h
    ${CMAKE_SOURCE_DIR}/src/app/tierchoices.cpp
    ${CMAKE_SOURCE_DIR}/src/app/tierchoices.h
    ${CMAKE_SOURCE_DIR}/src/app/formatchoices.cpp
    ${CMAKE_SOURCE_DIR}/src/app/formatchoices.h
)

target_include_directories(tst_collection PRIVATE ${CMAKE_SOURCE_DIR}/src/app)

target_link_libraries(tst_collection PRIVATE
    Qt6::Test
    octograb_core
)

foreach(test IN ITEMS tst_applicationservice tst_ytdlpadapter tst_coverfetcher tst_mediatranscoder tst_douyinadapter tst_dtkadapter tst_proxyprobe tst_provisioning tst_douyinenvironment tst_wechatoutput tst_wechatadapter tst_backendstatus tst_entrylist tst_uifont tst_pastedlink tst_namingtemplate tst_collection)
    add_test(NAME ${test} COMMAND ${test})

    # Qt 在 stderr 不是控制台时会丢弃 QTest 的输出，ctest 里失败的测试就会一点诊断信息都没有。
    set_tests_properties(${test} PROPERTIES
        ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1"
    )
endforeach()

# 视觉契约的两个测试都跑真平台：offscreen 既不认 setColorScheme 覆盖（深色验不到），
# 也没有字体库（字体族与 tnum 验不到）。代价是 ctest 时会闪窗口。
add_test(NAME tst_visualfoundation COMMAND tst_visualfoundation)
set_tests_properties(tst_visualfoundation PROPERTIES
    ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1"
)

# 样张页：逐格移鼠标、按主题截图，落在 tests/shots/ 下供人工对照 ui.md。
# 文件名不带 tst_ 前缀，quicktest 扫源码目录时不会把它当测试重复捡走，只能这样显式 -input。
add_test(NAME gallery_preview
    COMMAND tst_visualfoundation -input "${CMAKE_CURRENT_SOURCE_DIR}/gallery/preview.qml"
)
set_tests_properties(gallery_preview PROPERTIES
    WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/shots"
    ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1"
)

file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/shots")

qt_add_executable(tst_webselection web/main.cpp
    ../src/app/candidatepreview.h ../src/app/candidatepreview.cpp
    ../src/app/webvideoview.cpp ../src/app/webvideoview.h)
qt_add_resources(tst_webselection episode_reader PREFIX "/" BASE "../src/app" FILES ../src/app/episodes.js)
target_link_libraries(tst_webselection PRIVATE Qt6::QuickTest Qt6::QuickControls2
    Qt6::Network octograb_ui webview_sdk)
add_test(NAME tst_webselection COMMAND tst_webselection -input "${CMAKE_CURRENT_SOURCE_DIR}/web/selection.qml")
set_tests_properties(tst_webselection PROPERTIES ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")

if(WIN32)
    qt_add_executable(tst_secretsettings tst_secretsettings.cpp)
    target_link_libraries(tst_secretsettings PRIVATE Qt6::Test octograb_core)
    add_test(NAME tst_secretsettings COMMAND tst_secretsettings)
    set_tests_properties(tst_secretsettings PROPERTIES ENVIRONMENT "QT_FORCE_STDERR_LOGGING=1")
endif()
