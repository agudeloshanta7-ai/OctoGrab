qt_add_library(octograb_ui STATIC)

# Theme 是单例：源属性必须在 qt_add_qml_module 之前设，否则生成的 qmldir 里不会写 singleton 指令。
set_source_files_properties(Theme.qml PROPERTIES
    QT_QML_SINGLETON_TYPE TRUE
)

qt_add_qml_module(octograb_ui
    URI OctoGrab.UI
    # 纯 QML 模块，没有 C++ 类型要注册：不生成插件。留默认值会让 qmldir 写上
    # plugin octograb_uiplugin，而静态库形态下引擎在 :/qt/qml/OctoGrab/UI 找不到这个动态插件，
    # 整个 import 连带 OctoGrab 一起失败。
    NO_PLUGIN
    # Thumbnail 的圆角遮罩用 QtQuick.Effects 的 MultiEffect。声明在 IMPORTS 里，
    # qmldir 与 windeployqt 才看得到这条依赖；Effects 的类型名不与任何控件重名，
    # 不会像 QtQuick.Controls 那样透过 qmldir 给消费方制造二义性。
    # SaveLocationPath 的目录选择框用 QtQuick.Dialogs 的 FolderDialog，同样不重名。
    IMPORTS
        QtQuick.Effects
        QtQuick.Dialogs
    QML_FILES
        Theme.qml
        ControlSurface.qml
        FocusRing.qml
        Button.qml
        Card.qml
        CheckBox.qml
        ComboBox.qml
        Dialog.qml
        IconButton.qml
        Menu.qml
        MenuItem.qml
        ProgressBar.qml
        ScrollBar.qml
        TabBar.qml
        TabButton.qml
        TextField.qml
        ToolTip.qml
        # v0.2 票 02 建 NavItem（设置窗左栏竖向导航行：持久选中态，基础层新形状）。
        NavItem.qml
        # v0.3 票 03 建 Switch（Smart Mode 开关：轨道 + 拇指，基础层新形状）。
        Switch.qml
        # 领域层（ui.md 组件归属表）：票 02 首建前三个，票 03 建 EmptyState 并扩展 EntryRow，
        # 票 04 扩展 ProvenanceBadge（出处那一格未入库时可点、就地展开覆盖下拉），
        # 票 05 建 SelectionBar（批量勾选的全选与操作条）并给 EntryRow 加勾选框、
        #   已处理徽章与排队态，票 06 建 TierSelect（档位下拉 + 可用性 + 灰态原因提示），
        # 票 07 建 BackendStatusCard（版本 / 可用性 / 登录态 / 修复入口），
        # 票 08 建 ProxyChip（代理运行状态的常驻芯片）并给 BackendStatusCard 加起停那一行，
        # 票 18 建 ResolveWindow（解析窗：批次的唯一住所）与 ResolveChip（「待挑选 N 条」重开芯片），
        # 票 19 建 SaveLocationPath（工具条可点的保存位置路径）并首建基础层 ToolTip，
        # 票 22 建 FormatSelect（格式下拉：封装/编码两维子菜单）并给 MenuItem 补子菜单箭头。
        # v0.3 票 05 建 SubtitleSelect（解析窗字幕下拉：多语言勾选、勾不关菜单）。
        Thumbnail.qml
        ProvenanceBadge.qml
        EntryRow.qml
        MainEntryRow.qml
        # v0.6 票 06 建 CollectionRow（合集实体行：封面 + 标题 + 计数，点击进详情）。
        CollectionRow.qml
        # v0.6 票 07 建 CollectionCard（合集封面网格卡片：16:9 封面 + 标题 + 计数）。
        CollectionCard.qml
        DownloadQueue.qml
        QueueDiscardDialog.qml
        QueueExitDialog.qml
        QueueRecoveryBar.qml
        EmptyState.qml
        SelectionBar.qml
        TierSelect.qml
        BackendStatusCard.qml
        ProxyChip.qml
        ResolveWindow.qml
        ResolveChip.qml
        WebDrawer.qml
        SaveLocationPath.qml
        LibraryChangeDialog.qml
        FormatSelect.qml
        SubtitleSelect.qml
)

# 纯 QML 模块：控件基线（QtQuick.Controls.Basic）是运行时按模块名加载的，
# 这里只需要 Qt6::Quick 提供 QML 引擎与类型注册。
target_link_libraries(octograb_ui PUBLIC
    Qt6::Quick
)
