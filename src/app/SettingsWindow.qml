import QtQuick
import QtQuick.Layouts
import QtQuick.Dialogs
import QtQuick.Window
import QtQuick.Templates as T
import OctoGrab.UI

// 设置窗（v0.2 票 02，ui.md 屏幕骨架 6 反转）：设置的唯一住所。主窗推入式设置页随本票退役。
// 非模态、原生标题栏、任务栏独立一条、关即藏、开时居中于主窗——照解析窗（票 18，ADR-0011）
// 同一包语义。左栏七类（v0.6 票 05 起）：常规 + 归档 + 连接 + 每后端一类；右 pane 顶行是分类大标题
// 与跨分类常驻的「检查后端更新」，顶行下方是 settingsNotice 细行（跨分类可见，非空才出现）。
//
// 分类页常驻、visible 切换，不用 Loader：yt-dlp 覆盖框与 dtk 地址/key 走「初值取一次、
// 之后自己管」的模式，销毁重建会丢未提交输入；各类滚动位置也顺势保住（骨架 6 不用 Loader
// 的老约束延伸到分类维度）。这一页只画与转发：卡的数据由 BackendStatusModel 压平过，
// 显隐与分类选中态在 AppSession 里，两者都不在这里重复一遍。
Window {
    id: settingsWindow

    property AppSession session
    // 主窗口：打开时居中于它。位置不跨次记忆——每次从藏到显都重新居中（照解析窗）。
    property var hostWindow

    // 四张状态卡各归其类：Instantiator 的 delegate 重parent 进对应分类页的列。
    // 行序固定（yt-dlp / 抖音 / 微信 / dtk），与左栏后端分类同序（AppSession 那张表）。
    property var backendPageColumns: [ytdlpCardSlot, douyinPage.column, wechatPage.column, dtkPage.column]

    width: 840
    height: 600
    minimumWidth: 720
    minimumHeight: 520
    title: qsTr("设置")
    color: Theme.canvasDefault
    visible: session ? session.settingsWindowVisible : false

    // 关即藏：关闭只是藏起窗口，分类选中态与未提交输入留在窗体里。
    // 这里不能写 close.accepted = false：退出时 QGuiApplication 会先 closeAllWindows()，
    // 被拒的关闭会取消 quit——解析窗实测过 CPU 0 僵尸进程（票 18）。接受关闭同样是藏。
    onClosing: function (close) {
        if (session)
            session.hideSettingsWindow()
    }

    onVisibleChanged: {
        if (visible && hostWindow) {
            x = hostWindow.x + (hostWindow.width - width) / 2
            y = hostWindow.y + (hostWindow.height - height) / 2
        }
    }

    // 置前与显隐分开（照解析窗）：显隐由 settingsWindowVisible 驱动，置前是单独一个动作——
    // 齿轮 / Ctrl+, / 芯片深链都走它。
    Connections {
        target: session

        function onSettingsWindowRaiseRequested() {
            settingsWindow.raise()
            settingsWindow.requestActivate()
        }
    }

    // Ctrl+, 的藏窗那半不在这里注册：全应用唯一一份应用作用域快捷键住 Main.qml，
    // 按 activeFocusItem 分岔（焦点项在设置窗 → 藏）。嵌套 Window 下再注册一份同键
    // 快捷键实测不响应（激活上报坏，窗口作用域认不对窗），见 Main.qml 注释。
    // 不做窗口级 Esc：Esc 归 ComboBox 弹层与菜单（基础层既有契约），关窗走 X 与 Ctrl+,。

    component SectionTitle: Text {
        color: Theme.fgDefault
        // ui.md 字号五档：20 给设置窗区块标题。
        font.pixelSize: Theme.fontSizePageTitle
        font.weight: Theme.fontWeightSemibold
        font.contextFontMerging: true
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineHeightPageTitle
    }

    component FieldLabel: Text {
        color: Theme.fgDefault
        font.pixelSize: Theme.fontSizeBody
        font.weight: Theme.fontWeightRegular
        font.contextFontMerging: true
        verticalAlignment: Text.AlignVCenter
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineHeightBody
    }

    component HintText: Text {
        Layout.fillWidth: true
        color: Theme.fgMuted
        font.pixelSize: Theme.fontSizeMeta
        font.weight: Theme.fontWeightRegular
        font.contextFontMerging: true
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineHeightMeta
        wrapMode: Text.Wrap
    }

    // 卡内小节标题（v0.3 票 08 连接卡）：16px 档，比页级 SectionTitle（20px）低一档。
    component CardTitle: Text {
        color: Theme.fgDefault
        font.pixelSize: Theme.fontSizeSection
        font.weight: Theme.fontWeightSemibold
        font.contextFontMerging: true
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineHeightSection
    }

    // 分类页外壳：常驻 + visible 切换 + 独立滚动，六类共一个形状。内容走 default alias
    // 进页内列；状态卡由根上的 Instantiator 重parent 进 column（或页内声明的卡槽）。
    // paneWidth 从外面递页容器宽：列宽不能绑 contentItem 宽（Flickable 的 contentWidth
    // 反过来由子项隐式宽算，会成绑定环）。
    component CategoryPage: Flickable {
        property int pageIndex
        property real paneWidth
        property alias column: pageColumn
        default property alias content: pageColumn.data

        anchors.fill: parent
        visible: settingsWindow.session.settingsCategoryIndex === pageIndex
        clip: true
        contentHeight: pageColumn.implicitHeight + Theme.space5 * 2
        boundsBehavior: Flickable.StopAtBounds

        ColumnLayout {
            id: pageColumn

            x: Theme.space5
            y: Theme.space5
            width: paneWidth - Theme.space5 * 2
            spacing: Theme.space5
        }

        // 附加属性走 Templates，与 Main.qml 的条目列表同一个做法：
        // ScrollBar 这个名字在本模块里是我们自己的覆写，不是附加属性的那个。
        T.ScrollBar.vertical: ScrollBar {}
    }

    // 两个目录选择器共用一个 FolderDialog：差别只在选完之后写哪个键。
    // 用一个 purpose 字符串分流，比摆两个几乎一样的 Dialog 少一处会跑偏的地方。
    property string folderPurpose: ""

    // file:/// URL ↔ 本地路径（v0.3 票 07，导出/导入共用）。读选中结果必须解码：
    // url.toString() 把空格等编码成 %20，不去掉就会把含空格的路径当成字面 %20 写错地方。
    // 设起始目录反过来：反斜杠换正斜杠拼 file:///（QUrl 容忍空格，读侧 toLocalFile 自会解码）。
    function urlToLocalPath(u) {
        return decodeURIComponent(u.toString().replace(/^file:\/*/, ""))
    }
    function localPathToFolderUrl(p) {
        return "file:///" + p.replace(/\\/g, "/")
    }

    LibraryChangeDialog {
        id: libraryChange
        session: settingsWindow.session
        fromSettings: true
    }

    FolderDialog {
        id: folderDialog

        onAccepted: {
            // FolderDialog 的选中结果是 selectedFolder；selectedFile 是 FileDialog 的属性，
            // 在这里是未定义标识符，onAccepted 会抛 ReferenceError 而把选中的目录丢掉。
            // 目录 URL 恒以 / 结尾，去掉尾斜杠再交给会话，避免与已存路径比出假差异。
            const path = selectedFolder.toString().replace(/^file:\/*/, "").replace(/\/+$/, "")
            if (settingsWindow.folderPurpose === "library")
                libraryChange.request(settingsWindow.session.libraryFolderPath(selectedFolder))
            else if (settingsWindow.folderPurpose === "douyin")
                settingsWindow.session.setDouyinDirectory(path)
        }
    }

    // 导出 / 导入下载列表（v0.3 票 07）。两个 FileDialog：导出走保存（覆盖确认交原生保存
    // 对话框自带语义），导入走打开。起始目录都 = 库目录、每次开都重设（不记忆上次目录，
    // 注册表零新增）。过滤器只认 JSON。选中结果 selectedFile 是 file:/// URL，解码交给会话。
    FileDialog {
        id: exportFileDialog

        fileMode: FileDialog.SaveFile
        nameFilters: [qsTr("JSON 文件 (*.json)")]
        defaultSuffix: "json"
        onAccepted: settingsWindow.session.exportList(settingsWindow.urlToLocalPath(selectedFile))
    }

    FileDialog {
        id: importFileDialog

        fileMode: FileDialog.OpenFile
        nameFilters: [qsTr("JSON 文件 (*.json)")]
        onAccepted: settingsWindow.session.importList(settingsWindow.urlToLocalPath(selectedFile))
    }

    // 启动代理前的确认（ui.md 反馈三级：需要确认的走对话框——提权与改系统代理都在这一档）。
    // 这里说清三件用户不点进来就看不到的事：整机流量会走本地代理、首次要装根证书所以
    // Windows 会弹一次管理员确认、以及停止时系统代理会被还原成启动前的样子。
    Dialog {
        id: startProxyDialog

        anchors.centerIn: parent
        title: qsTr("启动微信代理？")

        contentItem: ColumnLayout {
            spacing: Theme.space3

            Text {
                Layout.fillWidth: true
                text: qsTr("启动后整机的网络流量会经过本地代理（127.0.0.1），"
                           + "微信视频号详情页上才会出现注入的下载按钮。"
                           + "首次启动还要装一张根证书，Windows 会弹一次管理员确认。")
                color: Theme.fgMuted
                font.pixelSize: Theme.fontSizeBody
                font.weight: Theme.fontWeightRegular
                font.contextFontMerging: true
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightBody
                wrapMode: Text.Wrap
            }

            Text {
                Layout.fillWidth: true
                text: qsTr("在微信里播放再暂停即可看到下载按钮。停止时会尝试恢复代理设置，已安装的根证书会保留。")
                color: Theme.fgMuted
                font.pixelSize: Theme.fontSizeMeta
                font.weight: Theme.fontWeightRegular
                font.contextFontMerging: true
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightMeta
                wrapMode: Text.Wrap
            }

            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: Theme.space2

                Button {
                    text: qsTr("取消")
                    onClicked: startProxyDialog.close()
                }

                Button {
                    role: Button.Primary
                    text: qsTr("启动代理")
                    onClicked: {
                        settingsWindow.session.startWeChatProxy()
                        startProxyDialog.close()
                    }
                }
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        // ---- 左栏：七类导航 ----
        // 分层靠 canvas.subtle 底与右缘 1px border.default（照工具条做法），不出阴影。
        // 固定宽不随窗口拉伸：导航是扫读入口，不是内容区。
        Rectangle {
            Layout.preferredWidth: 176
            Layout.fillHeight: true
            color: Theme.canvasSubtle

            Rectangle {
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                width: Theme.borderWidth
                color: Theme.borderDefault
            }

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: Theme.space2
                spacing: Theme.space1

                Repeater {
                    model: settingsWindow.session.settingsCategoryLabels

                    delegate: NavItem {
                        required property int index
                        required property string modelData

                        Layout.fillWidth: true
                        text: modelData
                        checked: settingsWindow.session.settingsCategoryIndex === index
                        onClicked: settingsWindow.session.setSettingsCategoryIndex(index)
                    }
                }

                Item {
                    Layout.fillHeight: true
                }
            }
        }

        // ---- 右 pane ----
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // 顶行：分类大标题 + 「检查后端更新」。升级检查是跨两个托管后端的动作，
            // 住顶行跨分类常驻（照旧页头的理由）：用户想问的是"有没有新版本"，
            // 不是"yt-dlp 有没有新版本"，住进任何一个分类都会在别的分类里消失。
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.space5
                Layout.rightMargin: Theme.space5
                Layout.topMargin: Theme.space5
                spacing: Theme.space3

                SectionTitle {
                    text: settingsWindow.session.settingsCategoryLabels[
                              settingsWindow.session.settingsCategoryIndex]
                }

                Item {
                    Layout.fillWidth: true
                }

                Button {
                    text: qsTr("检查后端更新")
                    onClicked: settingsWindow.session.checkForBackendUpdates()
                }
            }

            // 设置窗自己的内联提示，住顶行下方、跨分类可见：它承载更新检查结果、代理起停
            // 报错这类跨分类事件，只住在某一类里会让站在别的分类的用户什么都看不到。
            // 与主屏工具条下面那一行分开：共用一个字符串会让主屏留下的一句话跑到这里来。
            Text {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.space5
                Layout.rightMargin: Theme.space5
                Layout.topMargin: Theme.space2
                text: settingsWindow.session.settingsNotice
                visible: text.length > 0
                color: settingsWindow.session.settingsNoticeTone === "severe" ? Theme.severeFg
                                                                              : Theme.accentFg
                font.pixelSize: Theme.fontSizeMeta
                font.contextFontMerging: true
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightMeta
                wrapMode: Text.Wrap
            }

            // ---- 七类页：常驻、visible 切换，各类独立滚动 ----
            Item {
                id: categoryPane

                Layout.fillWidth: true
                Layout.fillHeight: true

                // ---- 常规：外观 / 媒体库 / 路由默认表 / 默认档位 ----
                CategoryPage {
                    pageIndex: 0
                    paneWidth: categoryPane.width

                    // ---- 外观 ----
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space2

                        SectionTitle {
                            text: qsTr("外观")
                        }

                        RowLayout {
                            spacing: Theme.space2

                            FieldLabel {
                                text: qsTr("主题")
                            }

                            ComboBox {
                                id: themeCombo

                                model: settingsWindow.session.themeModeLabels
                                // 三态覆盖（ui.md 主题一节）：选浅/深时调 setColorScheme()，
                                // 选回跟随时调 unsetColorScheme()，那两步都在 AppSession 里。
                                Component.onCompleted: currentIndex = settingsWindow.session.themeMode
                                onActivated: settingsWindow.session.setThemeMode(currentIndex)
                            }
                        }
                    }

                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space2

                        SectionTitle { text: qsTr("下载队列") }

                        Switch {
                            text: qsTr("启动时自动继续未完成任务")
                            checked: settingsWindow.session.autoResumeDownloads
                            onToggled: settingsWindow.session.setAutoResumeDownloads(checked)
                        }

                        HintText {
                            text: qsTr("仅继续来源可核实的普通下载。已暂停和失败的任务仍需手动处理。")
                        }

                        RowLayout {
                            spacing: Theme.space2
                            FieldLabel { text: qsTr("有任务执行或等待时关闭主窗口") }
                            ComboBox {
                                readonly property var actions: ["ask", "save", "tray"]
                                model: [qsTr("每次询问"), qsTr("保存队列并退出"), qsTr("转入系统托盘")]
                                currentIndex: actions.indexOf(settingsWindow.session.closeAction)
                                onActivated: settingsWindow.session.closeAction = actions[currentIndex]
                            }
                        }

                        Switch {
                            text: qsTr("队列处理完毕时发送汇总通知")
                            checked: settingsWindow.session.queueNotifications
                            onToggled: settingsWindow.session.queueNotifications = checked
                        }
                    }

                    // ---- 媒体库 ----
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space2

                        SectionTitle {
                            text: qsTr("媒体库")
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.space2

                            FieldLabel {
                                text: qsTr("库目录")
                            }

                            TextField {
                                Layout.fillWidth: true
                                readOnly: true
                                text: settingsWindow.session.libraryDirectory
                                font.family: Theme.fontFamilyMono
                                font.pixelSize: Theme.fontSizeMeta
                            }

                            Button {
                                text: qsTr("换目录…")
                                onClicked: {
                                    settingsWindow.folderPurpose = "library"
                                    folderDialog.open()
                                }
                            }
                        }

                        // 导出 / 导入列表（v0.3 票 07）：紧挨库目录。空库照导（entries: []），
                        // 按钮不灰。起始目录 = 库目录；导出默认文件名预填可改。
                        RowLayout {
                            spacing: Theme.space2

                            Button {
                                text: qsTr("导出列表…")
                                onClicked: {
                                    const folder = settingsWindow.localPathToFolderUrl(
                                                       settingsWindow.session.libraryDirectory)
                                    exportFileDialog.currentFolder = folder
                                    exportFileDialog.currentFile = folder + "/octograb-export-"
                                            + Qt.formatDate(new Date(), "yyyyMMdd") + ".json"
                                    exportFileDialog.open()
                                }
                            }

                            Button {
                                text: qsTr("导入列表…")
                                onClicked: {
                                    importFileDialog.currentFolder =
                                            settingsWindow.localPathToFolderUrl(
                                                settingsWindow.session.libraryDirectory)
                                    importFileDialog.open()
                                }
                            }
                        }

                        HintText {
                            text: qsTr("库目录是媒体库唯一的事实来源：条目按统一命名存放在这里，"
                                       + "旁边一个同主名的元数据文件。换目录不搬已有文件，重启后按新目录重建索引。")
                        }

                        // 指向归档分类的提示行（v0.6 票 05）：点「归档」深链过去。
                        HintText {
                            textFormat: Text.RichText
                            linkColor: Theme.accentFg
                            text: qsTr("命名模板与分目录规则在<a href='archive'>归档</a>分类设置，"
                                       + "换模板只影响新下载。")
                            onLinkActivated: settingsWindow.session.showSettingsCategory("archive")
                        }
                    }

                    // ---- 路由默认表 ----
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space2

                        SectionTitle {
                            text: qsTr("路由默认表")
                        }

                        HintText {
                            text: qsTr("每个平台默认交给哪个后端。专用后端失败时会自动回退到通用后端，"
                                       + "回退是既成事实，由条目上的出处如实反映；单条链接也能就地覆盖。")
                        }

                        Repeater {
                            model: settingsWindow.session.routeTable

                            delegate: RowLayout {
                                required property int index
                                required property var modelData

                                Layout.fillWidth: true
                                spacing: Theme.space2

                                FieldLabel {
                                    Layout.preferredWidth: Theme.controlImplicitWidth * 0.5
                                    text: modelData.platformLabel
                                }

                                ComboBox {
                                    model: modelData.choices
                                    enabled: modelData.editable
                                    Component.onCompleted: currentIndex = modelData.choiceIndex
                                    onActivated: settingsWindow.session.setRouteDefault(index, currentIndex)
                                }

                                Item {
                                    Layout.fillWidth: true
                                }

                                Text {
                                    visible: !modelData.editable
                                    text: qsTr("只有一个后端接这个平台")
                                    color: Theme.fgMuted
                                    font.pixelSize: Theme.fontSizeMeta
                                    font.contextFontMerging: true
                                    verticalAlignment: Text.AlignVCenter
                                    lineHeightMode: Text.FixedHeight
                                    lineHeight: Theme.lineHeightMeta
                                }
                            }
                        }
                    }

                    // ---- 默认档位（票 06）----
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space2

                        SectionTitle {
                            text: qsTr("默认档位")
                        }

                        HintText {
                            text: qsTr("每次启动时工具条上的类型与档位取自这里。粘进来的链接如果路由到"
                                       + "兑现不了某一档的后端（抖音没有音频档、最高到 1440p），"
                                       + "工具条会改到能用的那一档并说明原因，这里的默认值不动。")
                        }

                        RowLayout {
                            spacing: Theme.space2

                            FieldLabel {
                                text: qsTr("类型")
                            }

                            ComboBox {
                                model: settingsWindow.session.mediaTypeLabels
                                // 这两个下拉不按可用性灰：默认值是对"下次粘进来的随便什么链接"说的，
                                // 那时还没有路由上下文，灰掉任何一项都是凭空造一个限制。
                                Component.onCompleted: currentIndex = settingsWindow.session.defaultMediaTypeIndex
                                onActivated: settingsWindow.session.setDefaultMediaType(currentIndex)
                            }

                            FieldLabel {
                                text: qsTr("档位")
                                Layout.leftMargin: Theme.space3
                            }

                            ComboBox {
                                model: settingsWindow.session.qualityTierLabels
                                Component.onCompleted: currentIndex = settingsWindow.session.defaultQualityTierIndex
                                onActivated: settingsWindow.session.setDefaultQualityTier(currentIndex)
                            }
                        }
                    }
                }

                // ---- 归档（v0.6 票 05）：命名模板 + 分目录规则 + 实时样例预览 ----
                CategoryPage {
                    pageIndex: 1
                    paneWidth: categoryPane.width

                    // ---- 命名模板 ----
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space2

                        SectionTitle {
                            text: qsTr("命名模板")
                        }

                        HintText {
                            text: qsTr("占位符：{title} 标题 · {author} 作者 · {platform} 平台 · "
                                       + "{id} 内容ID · {date} 上传日期 · {resolution} 分辨率 · "
                                       + "{collection} 合集 · {index} 合集内序号。"
                                       + "缺值的占位符整段省略，不显示「未知」。")
                        }

                        RowLayout {
                            spacing: Theme.space2

                            FieldLabel {
                                text: qsTr("预设")
                            }

                            ComboBox {
                                model: settingsWindow.session.namingPresetLabels
                                // 活绑定：自定义提交后模板不匹配任何预设时，盒面跟着落到「自定义」。
                                currentIndex: settingsWindow.session.namingPresetIndex
                                onActivated: {
                                    settingsWindow.session.setNamingPresetIndex(currentIndex)
                                    // 选预设把对应模板串写回编辑框，可继续改（票 05）。
                                    // 末项「自定义」是状态不是预设：不覆盖编辑框，框里是什么继续是什么。
                                    if (currentIndex < settingsWindow.session.namingPresetLabels.length - 1)
                                        namingPatternField.text = settingsWindow.session.namingPattern
                                }
                            }
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.space2

                            FieldLabel {
                                text: qsTr("模板")
                            }

                            TextField {
                                id: namingPatternField

                                Layout.fillWidth: true
                                font.family: Theme.fontFamilyMono
                                font.pixelSize: Theme.fontSizeMeta
                                // 初值取一次、editingFinished 提交（照代理字段先例）；选预设时由上面写回。
                                // A 案：非法模板红字不生效不持久化，保留上次合法值。
                                Component.onCompleted: text = settingsWindow.session.namingPattern
                                // 活预览：每键入一次刷新样例与红字（当场提示），提交边界才生效。
                                onTextChanged: settingsWindow.session.previewNamingDraft(text)
                                onEditingFinished: settingsWindow.session.commitNamingPattern(text)
                            }
                        }

                        HintText {
                            visible: settingsWindow.session.namingPatternError.length > 0
                            text: settingsWindow.session.namingPatternError
                            color: Theme.severeFg
                        }
                    }

                    // ---- 分目录 ----
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space2

                        SectionTitle {
                            text: qsTr("分目录")
                        }

                        RowLayout {
                            spacing: Theme.space2

                            FieldLabel {
                                text: qsTr("规则")
                            }

                            ComboBox {
                                model: settingsWindow.session.directoryRuleLabels
                                currentIndex: settingsWindow.session.directoryRuleIndex
                                onActivated: settingsWindow.session.setDirectoryRuleIndex(currentIndex)
                            }
                        }

                        HintText {
                            text: qsTr("在库根下按规则建一层子目录。缺值的目录段回落库根，不造「未知」目录。")
                        }
                    }

                    // ---- 样例预览 ----
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space2

                        SectionTitle {
                            text: qsTr("样例预览")
                        }

                        HintText {
                            text: qsTr("相对库根：%1").arg(settingsWindow.session.libraryDirectory)
                        }

                        // 两组固定样例（齐全 / 缺值），路径经核心同一引擎产出，随模板与规则即时刷新。
                        Repeater {
                            model: settingsWindow.session.archivePreviews

                            delegate: ColumnLayout {
                                required property var modelData

                                Layout.fillWidth: true
                                spacing: Theme.space1

                                Text {
                                    text: modelData.label
                                    color: Theme.fgMuted
                                    font.pixelSize: Theme.fontSizeMeta
                                    font.weight: Theme.fontWeightRegular
                                    font.contextFontMerging: true
                                    lineHeightMode: Text.FixedHeight
                                    lineHeight: Theme.lineHeightMeta
                                }

                                Text {
                                    Layout.fillWidth: true
                                    text: modelData.path
                                    color: Theme.fgDefault
                                    font.family: Theme.fontFamilyMono
                                    font.pixelSize: Theme.fontSizeMeta
                                    font.contextFontMerging: true
                                    lineHeightMode: Text.FixedHeight
                                    lineHeight: Theme.lineHeightMeta
                                    wrapMode: Text.WrapAnywhere
                                }
                            }
                        }

                        HintText {
                            text: qsTr("扩展名入库时才定，预览到主名止。换模板或规则只影响新下载，"
                                       + "已有文件与已排队任务的落点不动。")
                        }
                    }
                }

                // ---- 连接（v0.3 票 08）：一张连接卡（代理节 + 并发 + 限速），无状态卡 ----
                CategoryPage {
                    pageIndex: 2
                    paneWidth: categoryPane.width

                    Card {
                        Layout.fillWidth: true
                        implicitHeight: connectionBody.implicitHeight + padding * 2

                        ColumnLayout {
                            id: connectionBody

                            anchors.fill: parent
                            spacing: Theme.space2

                            // ---- 下载代理 ----
                            CardTitle {
                                text: qsTr("下载代理")
                            }

                            HintText {
                                text: qsTr("只作用于 yt-dlp 的解析与下载进程。抖音 / 微信视频号 / dtk "
                                           + "走各自上游机制，不受这里影响；微信的「启动代理」是抓包用的"
                                           + "系统代理，与这里互不干扰。")
                            }

                            Switch {
                                text: qsTr("启用下载代理")
                                checked: settingsWindow.session.proxyEnabled
                                enabled: settingsWindow.session.proxyConfigured
                                onToggled: settingsWindow.session.setProxyEnabled(checked)
                            }

                            HintText {
                                visible: !settingsWindow.session.proxyConfigured
                                text: qsTr("先填好代理地址与端口，才能启用。")
                                color: Theme.severeFg
                            }

                            RowLayout {
                                spacing: Theme.space2

                                FieldLabel {
                                    text: qsTr("类型")
                                }

                                ComboBox {
                                    model: settingsWindow.session.proxyTypeLabels
                                    Component.onCompleted: currentIndex = settingsWindow.session.proxyTypeIndex
                                    onActivated: settingsWindow.session.setProxyTypeIndex(currentIndex)
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Theme.space2

                                FieldLabel {
                                    text: qsTr("地址")
                                }

                                TextField {
                                    Layout.fillWidth: true
                                    font.family: Theme.fontFamilyMono
                                    font.pixelSize: Theme.fontSizeMeta
                                    // 初值取一次、editingFinished 提交（照 dtk/yt-dlp 覆盖框先例）。
                                    // A 案：非法输入红字不提交，保留上次合法值生效。
                                    Component.onCompleted: text = settingsWindow.session.proxyHost
                                    onEditingFinished: settingsWindow.session.commitProxyHost(text)
                                }

                                FieldLabel {
                                    Layout.leftMargin: Theme.space3
                                    text: qsTr("端口")
                                }

                                TextField {
                                    Layout.preferredWidth: 90
                                    font.family: Theme.fontFamilyMono
                                    font.pixelSize: Theme.fontSizeMeta
                                    Component.onCompleted: text = settingsWindow.session.proxyPort
                                    onEditingFinished: settingsWindow.session.commitProxyPort(text)
                                }
                            }

                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Theme.space2

                                FieldLabel {
                                    text: qsTr("账号")
                                }

                                TextField {
                                    Layout.fillWidth: true
                                    font.family: Theme.fontFamilyMono
                                    font.pixelSize: Theme.fontSizeMeta
                                    Component.onCompleted: text = settingsWindow.session.proxyUser
                                    onEditingFinished: settingsWindow.session.commitProxyUser(text)
                                }

                                FieldLabel {
                                    Layout.leftMargin: Theme.space3
                                    text: qsTr("密码")
                                }

                                TextField {
                                    Layout.fillWidth: true
                                    echoMode: TextInput.Password
                                    font.family: Theme.fontFamilyMono
                                    font.pixelSize: Theme.fontSizeMeta
                                    Component.onCompleted: text = settingsWindow.session.proxyPassword
                                    onEditingFinished: settingsWindow.session.commitProxyPassword(text)
                                }
                            }

                            HintText {
                                text: qsTr("账号和密码可留空。Windows 会为当前用户加密保存密码和 dtk API key。")
                            }

                            RowLayout {
                                spacing: Theme.space2

                                Button {
                                    text: qsTr("测试连接")
                                    enabled: settingsWindow.session.proxyTestEnabled
                                    onClicked: settingsWindow.session.testProxyConnection()
                                }

                                Text {
                                    Layout.fillWidth: true
                                    text: settingsWindow.session.proxyTestLabel
                                    color: settingsWindow.session.proxyTestTone === "success" ? Theme.successFg
                                            : settingsWindow.session.proxyTestTone === "danger" ? Theme.dangerFg
                                            : settingsWindow.session.proxyTestTone === "accent" ? Theme.accentFg
                                            : Theme.fgMuted
                                    font.pixelSize: Theme.fontSizeMeta
                                    font.contextFontMerging: true
                                    verticalAlignment: Text.AlignVCenter
                                    lineHeightMode: Text.FixedHeight
                                    lineHeight: Theme.lineHeightMeta
                                    wrapMode: Text.Wrap
                                }
                            }

                            HintText {
                                text: qsTr("测试验证的是代理可达与鉴权通过（访问 YouTube 的连通探针），"
                                           + "不代表 yt-dlp 进程端到端连通。")
                            }

                            HintText {
                                visible: settingsWindow.session.proxyError.length > 0
                                text: settingsWindow.session.proxyError
                                color: Theme.severeFg
                            }

                            // ---- 同时下载数 ----
                            CardTitle {
                                Layout.topMargin: Theme.space3
                                text: qsTr("同时下载数")
                            }

                            RowLayout {
                                spacing: Theme.space2

                                ComboBox {
                                    model: settingsWindow.session.maxConcurrentLabels
                                    Component.onCompleted: currentIndex = settingsWindow.session.maxConcurrentIndex
                                    onActivated: settingsWindow.session.setMaxConcurrentIndex(currentIndex)
                                }
                            }

                            HintText {
                                text: qsTr("同时在飞的下载上限，四个后端共用。调大立即多起；"
                                           + "调小不打断在飞的下载，它们跑完后落到新上限。")
                            }

                            // ---- 限速 ----
                            CardTitle {
                                Layout.topMargin: Theme.space3
                                text: qsTr("限速")
                            }

                            TextField {
                                Layout.preferredWidth: 240
                                placeholderText: qsTr("如 500K 或 2M，留空不限速")
                                font.family: Theme.fontFamilyMono
                                font.pixelSize: Theme.fontSizeMeta
                                Component.onCompleted: text = settingsWindow.session.limitRate
                                onEditingFinished: settingsWindow.session.commitLimitRate(text)
                            }

                            HintText {
                                visible: settingsWindow.session.limitRateError.length > 0
                                text: settingsWindow.session.limitRateError
                                color: Theme.severeFg
                            }

                            HintText {
                                text: qsTr("只对 yt-dlp 下载进程生效，是每个任务各自的限速："
                                           + "并发 3 × 限速 2M = 总吞吐最高约 6M。"
                                           + "抖音 / 微信视频号 / dtk 上游没有这个能力。")
                            }
                        }
                    }
                }

                // ---- yt-dlp：供给说明 + 状态卡 + 路径覆盖 ----
                CategoryPage {
                    pageIndex: 3
                    paneWidth: categoryPane.width

                    HintText {
                        text: qsTr("yt-dlp 由 OctoGrab 从上游官方发行页拉取并升级。")
                    }

                    // 卡槽：状态卡由根上的 Instantiator 重parent 进来（行 0）。
                    // 槽声明在覆盖节之前，布局顺序靠声明序——Layouts 没有 order 附加属性。
                    ColumnLayout {
                        id: ytdlpCardSlot

                        Layout.fillWidth: true
                    }

                    // ---- yt-dlp 可执行文件 ----
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space2

                        SectionTitle {
                            text: qsTr("yt-dlp 可执行文件")
                        }

                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Theme.space2

                            TextField {
                                id: ytdlpField

                                Layout.fillWidth: true
                                placeholderText: qsTr("留空就用 OctoGrab 自己下载的那一份")
                                font.family: Theme.fontFamilyMono
                                font.pixelSize: Theme.fontSizeMeta
                                // 初值取一次，之后由输入框自己管：绑成 session 的属性会让用户第一次敲字
                                // 就把绑定打断，留下一条看着还活其实已死的绑定（票 03 的 tab 同一个坑）。
                                Component.onCompleted: text = settingsWindow.session.ytdlpOverride
                                onEditingFinished: settingsWindow.session.setYtdlpOverride(text)
                            }

                            Button {
                                text: qsTr("清除")
                                enabled: ytdlpField.text.length > 0
                                onClicked: {
                                    ytdlpField.text = ""
                                    settingsWindow.session.setYtdlpOverride("")
                                }
                            }
                        }

                        HintText {
                            // 生效路径与覆盖值分开显示：填了覆盖但那个文件不在时，用户得看得出
                            // 现在实际用的是哪一个，否则"我明明填了"和"它怎么还在用别的"对不上。
                            text: qsTr("现在生效的是：%1").arg(settingsWindow.session.ytdlpReady
                                                               ? settingsWindow.session.ytdlpPath
                                                               : qsTr("找不到可用的 yt-dlp"))
                            color: settingsWindow.session.ytdlpReady ? Theme.fgMuted : Theme.severeFg
                        }

                        HintText {
                            text: qsTr("OctoGrab 托管的后端装在：%1").arg(settingsWindow.session.backendRoot)
                        }
                    }

                    // ---- 字幕（v0.3 票 05）----
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space2

                        SectionTitle {
                            text: qsTr("字幕")
                        }

                        HintText {
                            text: qsTr("只有 yt-dlp 路有字幕，只收人工字幕。智能模式直下时按下面的预设取语言；"
                                       + "关着智能模式走解析窗时，在那批的真实语言里勾选。"
                                       + "字幕以 SRT 与视频同主名存放，删除视频时一起删。")
                        }

                        RowLayout {
                            spacing: Theme.space2

                            FieldLabel {
                                text: qsTr("智能模式字幕")
                            }

                            ComboBox {
                                model: settingsWindow.session.subtitlePresetLabels
                                Component.onCompleted: currentIndex = settingsWindow.session.subtitlePresetIndex
                                onActivated: settingsWindow.session.setSubtitlePresetIndex(currentIndex)
                            }
                        }

                        Switch {
                            text: qsTr("将字幕嵌入视频文件")
                            checked: settingsWindow.session.embedSubtitles
                            enabled: settingsWindow.session.embedSubtitlesEnabled
                            onToggled: settingsWindow.session.setEmbedSubtitles(checked)
                        }

                        HintText {
                            text: qsTr("只有 MP4 / MKV 容器收得下字幕轨；嵌入成功后外挂字幕也保留，"
                                       + "嵌入失败保留外挂并提示。")
                        }

                        HintText {
                            visible: !settingsWindow.session.embedSubtitlesEnabled
                            text: settingsWindow.session.embedSubtitlesReason
                            color: Theme.severeFg
                        }
                    }
                }

                // ---- 抖音：供给说明 + 状态卡 ----
                CategoryPage {
                    id: douyinPage

                    pageIndex: 4
                    paneWidth: categoryPane.width

                    HintText {
                        text: qsTr("douyin-downloader 由你自备目录，OctoGrab 只检测环境与给指引。")
                    }

                    // 状态卡由根上的 Instantiator 重parent 进 column（行 1）。
                }

                // ---- 微信视频号：供给说明 + 状态卡 ----
                CategoryPage {
                    id: wechatPage

                    pageIndex: 5
                    paneWidth: categoryPane.width

                    HintText {
                        text: qsTr("wx_channels_download 由 OctoGrab 从上游官方发行页拉取并升级。")
                    }

                    // 状态卡由根上的 Instantiator 重parent 进 column（行 2）。
                }

                // ---- dtk：供给说明 + 状态卡 ----
                CategoryPage {
                    id: dtkPage

                    pageIndex: 6
                    paneWidth: categoryPane.width

                    HintText {
                        text: qsTr("dtk 由你自己跑服务，OctoGrab 只按地址与 API key 连它。")
                    }

                    // 状态卡由根上的 Instantiator 重parent 进 column（行 3）。
                }
            }
        }
    }

    // 四张状态卡：一个 Instantiator，delegate 重parent 进对应分类页（backendPageColumns）。
    // 用 Instantiator 不用 Repeater：卡各归不同的父布局，Repeater 的兄弟堆叠逻辑会对着
    // 不同父的 delegate 报 stackAfter 警告；Instantiator 专管「造出来放别处」，不堆叠。
    // 卡本身不改（票 07/08/23 的形状），这里只画与转发。
    Instantiator {
        model: settingsWindow.session.backendCards

        delegate: BackendStatusCard {
            parent: settingsWindow.backendPageColumns[index]
            Layout.fillWidth: true

            backendName: model.backendName
            kindLabel: model.kindLabel
            versionText: model.versionText
            stateKey: model.stateKey
            stateLabel: model.stateLabel
            stateTone: model.stateTone
            detailText: model.detailText
            detailWarning: model.detailWarning
            pathText: model.pathText
            loginKey: model.loginKey
            loginLabel: model.loginLabel
            proxyKey: model.proxyKey
            proxyLabel: model.proxyLabel
            proxyTone: model.proxyTone
            tierHint: model.tierHint
            routeHint: model.routeHint
            checks: model.checks
            setupCommands: model.setupCommands
            percent: model.percent
            canInstall: model.canInstall
            canUpdate: model.canUpdate
            canLogin: model.canLogin
            canBrowse: model.canBrowse
            canRecheck: model.canRecheck
            canStartProxy: model.canStartProxy
            canStopProxy: model.canStopProxy
            busy: model.busy
            configKey: model.configKey
            addressText: model.addressText
            apiKeyText: model.apiKeyText
            testLabel: model.testLabel
            testTone: model.testTone
            canTest: model.canTest

            onInstallClicked: settingsWindow.session.installBackend(index)
            onUpdateClicked: settingsWindow.session.installBackend(index)
            onRecheckClicked: settingsWindow.session.recheckBackend(index)
            onLoginClicked: settingsWindow.session.startDouyinCookieLogin()
            onCopyCommandsClicked: settingsWindow.session.copyText(setupCommands.join("\n"))
            onTestConnectionClicked: settingsWindow.session.testDtkConnection()
            onAddressEdited: settingsWindow.session.setDtkAddress(address)
            onApiKeyEdited: settingsWindow.session.setDtkApiKey(apiKey)
            // 启动代理要改系统代理、首次还要装根证书（Windows 会弹管理员确认），
            // 属于 ui.md「需要确认的走对话框」那一档，所以先问一句再起。
            onStartProxyClicked: startProxyDialog.open()
            onStopProxyClicked: settingsWindow.session.stopWeChatProxy()
            onBrowseClicked: {
                settingsWindow.folderPurpose = "douyin"
                // 已经指着某个目录就从那里开始选；没配过就不设 currentFolder，
                // 让对话框停在上一次的位置。QtQuick.Dialogs 不提供 StandardPaths，
                // 而 Qt.labs.platform 里那个同名 FolderDialog 会和这里的撞。
                if (pathText.length > 0)
                    folderDialog.currentFolder = "file:///" + pathText.replace(/\\/g, "/")
                folderDialog.open()
            }
        }
    }
}
