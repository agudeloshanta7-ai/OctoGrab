pragma ComponentBehavior: Bound
import QtQuick

// 「全部」和队列共用主列表的行号和动作。解析窗另有批次模型。
EntryRow {
    id: row
    required property var session
    required property var model
    required property int index

    // 刷新列表时，Loader 可能先解除模型绑定，再销毁旧委托。
    title: model?.title ?? ""
    author: model?.author ?? ""
    durationText: model?.durationText ?? ""
    sizeText: model?.sizeText ?? ""
    resolutionText: model?.resolutionText ?? ""
    fpsText: model?.fpsText ?? ""
    thumbnailSource: model?.thumbnailUrl ?? ""
    platform: model?.platform ?? ""
    formatText: model?.formatText ?? ""
    downloadState: model?.downloadState ?? ""
    progress: model?.downloadProgress ?? -1
    speedText: model?.speedText ?? ""
    remainingText: model?.remainingText ?? ""
    backendName: model?.backendName ?? ""
    watermarkFree: model?.watermarkFree ?? false
    backendChoices: model?.backendChoices ?? []
    backendChoiceIndex: model?.backendChoiceIndex ?? 0
    failureReason: model?.failureReason ?? ""
    retrySeconds: details.retrySeconds ?? 0
    loginRequired: details.login ?? false
    onLoginClicked: session.showSettingsCategory("douyin")
    onRetryClicked: session.retryNow(model.taskKey, details.retryAtMs)
    missingSource: details.missingSource ?? false
    submissionUncertain: details.submissionUncertain ?? false
    confirmDirect: details.confirmDirect ?? false
    pauseSupported: model?.pauseSupported ?? false
    selectable: queueMode && (model?.selectable ?? false)
    selected: queueMode && (model?.selected ?? false)
    onQueueSelectionToggled: (value, extend) => session.entries.selectQueueRow(index, value, extend)
    restartOnResume: paused && session.restartOnResume(index)
    recoveryKey: details.web ? model.taskKey : ""
    playlist: details.playlist ?? false
    onDownloadClicked: confirmDirect ? session.queueActions.request("retry", model.taskKey) : session.download(index)
    onPauseClicked: session.pauseDownload(index)
    onResumeClicked: confirmDirect ? session.queueActions.request("resume", model.taskKey) : session.resumeDownload(index)
    onCancelClicked: session.queueActions.request("cancel", model.taskKey)
    onBackendChoiceSelected: choice => session.setBackendChoice(index, choice)

    readonly property var details: model?.taskDetails ?? ({})
    readonly property string taskError: details.failure || failureReason
    readonly property bool expanded: model?.detailsExpanded ?? false
    // 主列表各行共享动作栏宽度。窄窗把数值放回作者行，保留出处与操作。
    inlineMetrics: !queueMode && width < 960
    actionColumnWidth: queueMode ? 0 : inlineMetrics ? 160 : 224
    trailingSpace: more.visible ? more.width + Theme.space2 : 0
    detailsHeight: panel.active ? panel.height + Theme.space3 : 0

    IconButton {
        id: more
        objectName: "taskMenuButton"
        visible: !!row.details.created
        anchors.right: parent.right
        anchors.rightMargin: Theme.space4
        y: (row.summaryHeight - height) / 2
        glyph: Theme.iconMore
        text: qsTr("任务菜单")
        hint: text
        onClicked: actions.open()

        Menu {
            id: actions
            x: more.width - width
            y: more.height + Theme.space1
            onAboutToShow: currentIndex = 0
            MenuItem {
                objectName: "toggleDetails"
                text: row.expanded ? qsTr("收起详情") : qsTr("展开详情")
                onTriggered: row.session.entries.toggleTaskDetails(row.index)
            }
            MenuItem {
                objectName: "openDestination"
                text: qsTr("打开保存位置")
                enabled: !!row.session.libraryDirectory
                onTriggered: row.session.openLibraryDirectory()
            }
            MenuItem {
                objectName: "copySource"
                text: qsTr("复制来源链接")
                enabled: !!row.details.source
                onTriggered: row.session.copyTaskText(row.details.source)
            }
            MenuItem {
                objectName: "copyFailure"
                text: qsTr("复制脱敏错误")
                enabled: row.failed && !!row.taskError
                onTriggered: row.session.copyTaskText(row.taskError)
            }
            MenuItem {
                objectName: "moveFirst"
                visible: row.queueMode && row.queued
                height: visible ? implicitHeight : 0
                text: qsTr("移到最前")
                onTriggered: row.session.queueActions.move(row.model.taskKey, "first")
            }
            MenuItem {
                objectName: "moveLast"
                visible: row.queueMode && row.queued
                height: visible ? implicitHeight : 0
                text: qsTr("移到最后")
                onTriggered: row.session.queueActions.move(row.model.taskKey, "last")
            }
            MenuItem {
                objectName: "removeFailed"
                visible: row.failed
                height: visible ? implicitHeight : 0
                text: qsTr("移除失败任务")
                onTriggered: row.session.queueActions.request("remove", row.model.taskKey)
            }
        }
    }

    component DetailLine: Text {
        width: parent.width
        color: Theme.fgMuted
        font.pixelSize: Theme.fontSizeMeta
        font.weight: Theme.fontWeightRegular
        font.contextFontMerging: true
        font.features: Theme.fontFeaturesTabular
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineHeightMeta
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
    }

    Loader {
        id: panel
        active: row.expanded
        x: Theme.space4
        width: Math.max(0, row.width - 2 * x)
        y: row.summaryHeight
        sourceComponent: Column {
            spacing: Theme.space1
            DetailLine {
                text: [qsTr("来源  %1").arg(row.platform), qsTr("后端  %1").arg(row.details.backend),
                       row.backendName && row.backendName !== row.details.backend
                       ? (row.failed ? qsTr("下次使用  %1") : qsTr("实际使用  %1")).arg(row.backendName) : ""]
                    .filter(Boolean).join("    ")
            }
            DetailLine {
                text: qsTr("下载参数  %1").arg(row.details.parameters)
                color: Theme.fgDefault
            }
            DetailLine {
                objectName: "taskDestination"
                // 预计保存路径（v0.6 票 04）：能估算时显示相对库根的目录段 + 主名，
                // 直投等无法预知产出的任务显示「入库时确定」，不虚报。
                text: row.details.savePath
                      ? qsTr("保存位置  %1").arg(row.details.savePath)
                      : qsTr("保存位置  入库时确定")
                font.family: Theme.fontFamilyMono
            }
            DetailLine {
                text: qsTr("进度  %1    重试  %2 次    创建于  %3")
                      .arg(row.queueStatus).arg(row.details.retries).arg(row.details.created)
            }
            DetailLine {
                visible: row.failed && !!row.taskError
                color: Theme.fgDefault
                text: qsTr("失败原因  %1").arg(row.taskError)
            }
        }
    }
}
