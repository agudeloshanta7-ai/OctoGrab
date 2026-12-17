import QtQuick

// 「全部」和队列共用主列表的行号和动作。解析窗另有批次模型。
EntryRow {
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
    pauseSupported: model?.pauseSupported ?? false
    restartOnResume: paused && session.restartOnResume(index)
    recoveryKey: failed ? session.webRecoveryKey(index) : ""
    onDownloadClicked: session.download(index)
    onPauseClicked: session.pauseDownload(index)
    onResumeClicked: session.resumeDownload(index)
    onCancelClicked: session.cancelDownload(index)
    onBackendChoiceSelected: choice => session.setBackendChoice(index, choice)
}
