import QtQuick
import QtQuick.Layouts

// 后端状态卡（领域层，票 07 建）：版本 / 可用性 / 登录态 / 修复入口。
//
// 数据一律由 BackendStatusModel 的角色喂进来，卡片自己不判断"这是哪一种后端"：
// 三个后端的版本与可用性来自完全不同的地方（托管副本的安装清单 vs 自备目录的环境检测），
// 那些分支已经在 buildBackendCards 里压平成同一组字段了，这里只画。
//
// 段落一律按"没内容就整段不出现"处理（ui.md：缺字段整段省略，不显示"未知"）——
// 登录态那一行只有抖音有，逐项检测与命令只有自备目录有。
Card {
    id: card

    property string backendName
    property string kindLabel
    property string versionText
    property string stateKey
    property string stateLabel
    // success / severe / danger / accent / muted，出自 ui.md 的状态色那一节。
    property string stateTone
    property string detailText
    property bool detailWarning: false
    property string pathText
    // none 时登录态整行不出现：v0.1 不给 yt-dlp 与微信后端存凭证，
    // 摆一行"登录态：无"是在暗示这里有个其实不存在的开关。
    property string loginKey
    property string loginLabel
    // 微信后端的代理这一层（票 08）。"none" 时整行不出现：另外几个后端没有这个东西，
    // 摆一行"代理：已停止"是在暗示那儿有个不存在的开关。默认 "none" 与 BackendCard 同值，
    // 没喂这一层的卡（如 dtk）整行自然不出现。
    property string proxyKey: "none"
    property string proxyLabel
    property string proxyTone
    // 这个后端为什么没有档位可选（票 06）。空串时整行不出现：另外两个后端的档位就在
    // 工具条上，摆一行"这里没有档位"是在暗示那儿有个其实不存在的开关。
    property string tierHint
    // 这个后端接到的链接会怎么走（票 17）。空串时整行不出现：只有抖音那张卡有话说，
    // 另外两个后端的解析下载没有需要预告的分岔。
    property string routeHint
    property var checks: []
    property var setupCommands: []
    // -1 是不知道总大小；那时进度条整条不画，只剩状态文字。
    property int percent: -1
    property bool canInstall: false
    property bool canUpdate: false
    property bool canLogin: false
    property bool canBrowse: false
    property bool canRecheck: false
    property bool canStartProxy: false
    property bool canStopProxy: false
    property bool busy: false
    // dtk 卡的配置段（票 23）。configKey 为 "none" 时整段不显示；"dtk" 时显示
    // 服务地址 + API key + 测试连接。地址/key 是可编辑输入，测试结论一行字。
    property string configKey: "none"
    property string addressText
    property string apiKeyText
    property string testLabel
    property string testTone
    property bool canTest: false

    signal installClicked()
    signal updateClicked()
    signal loginClicked()
    signal browseClicked()
    signal recheckClicked()
    signal copyCommandsClicked()
    signal startProxyClicked()
    signal stopProxyClicked()
    signal testConnectionClicked()
    signal addressEdited(string address)
    signal apiKeyEdited(string apiKey)

    readonly property color toneFg: stateTone === "success" ? Theme.successFg
            : stateTone === "danger" ? Theme.dangerFg
            : stateTone === "severe" ? Theme.severeFg
            : stateTone === "accent" ? Theme.accentFg
            : Theme.fgMuted
    readonly property color toneBg: stateTone === "success" ? Theme.successMuted
            : stateTone === "danger" ? Theme.dangerMuted
            : stateTone === "severe" ? Theme.severeMuted
            : stateTone === "accent" ? Theme.accentMuted
            : Theme.neutralMuted
    readonly property bool downloading: stateKey === "downloading"

    // 检测项标签列的列宽由这组检测里最宽的标签撑出：固定列宽时比列宽的标签不换行，
    // 直接溢出去盖住右边的取值列（"浏览器（Playwright）"就比三档 space6 宽）。
    // 宽度由每行标签的隐形分身（见下）报上来：TextMetrics 量全角括号这类首族里没有的字
    // 会比实际排版窄几个像素，它撑出的列宽反而会把最长的标签省掉。
    // 窗口窄时封顶到卡宽的一半，超出的标签省成省略号。
    property real widestCheckLabel: 0
    // 代理那一行的字色。与上面那组 toneFg 分开算：供给可用（success）而代理启动失败（danger）
    // 是同时为真的两件事，共用一个颜色就会少说一件。
    readonly property color proxyFg: proxyTone === "success" ? Theme.successFg
            : proxyTone === "danger" ? Theme.dangerFg
            : proxyTone === "accent" ? Theme.accentFg
            : Theme.severeFg
    // 测试连接结论那行字的颜色（票 23）。muted 是未测试的引导句。
    readonly property color testFg: testTone === "success" ? Theme.successFg
            : testTone === "danger" ? Theme.dangerFg
            : testTone === "accent" ? Theme.accentFg
            : Theme.fgMuted

    implicitHeight: body.implicitHeight + padding * 2

    ColumnLayout {
        id: body

        anchors.fill: parent
        spacing: Theme.space2

        // ---- 标题行：状态圆点 + 后端名 + 它是什么后端 ----
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space2

            Rectangle {
                Layout.preferredWidth: Theme.space2
                Layout.preferredHeight: Theme.space2
                Layout.alignment: Qt.AlignVCenter
                radius: Theme.radiusFull
                color: card.toneFg
            }

            Text {
                text: card.backendName
                color: Theme.fgDefault
                font.pixelSize: Theme.fontSizeSection
                font.weight: Theme.fontWeightSemibold
                font.contextFontMerging: true
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightSection
            }

            Text {
                Layout.fillWidth: true
                text: card.kindLabel
                visible: text.length > 0
                color: Theme.fgMuted
                font.pixelSize: Theme.fontSizeMeta
                font.weight: Theme.fontWeightRegular
                font.contextFontMerging: true
                horizontalAlignment: Text.AlignRight
                verticalAlignment: Text.AlignVCenter
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightMeta
            }
        }

        // ---- 版本 + 状态芯片 + 动作 ----
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.space2

            // 版本号用等宽族：它是数字与点组成的串，比例字体会让不同版本宽度跳。
            Text {
                text: card.versionText
                visible: text.length > 0
                color: Theme.fgDefault
                font.family: Theme.fontFamilyMono
                font.pixelSize: Theme.fontSizeMeta
                font.weight: Theme.fontWeightRegular
                font.features: Theme.fontFeaturesTabular
                verticalAlignment: Text.AlignVCenter
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightMeta
            }

            Rectangle {
                Layout.preferredHeight: Theme.lineHeightMeta + Theme.space1
                Layout.alignment: Qt.AlignVCenter
                implicitWidth: stateChipText.implicitWidth + Theme.space2 * 2
                radius: Theme.radiusSm
                color: card.toneBg

                Text {
                    id: stateChipText

                    anchors.centerIn: parent
                    // 下载中把百分比并进芯片：进度条在下面，但"下载中"三个字不说进度，
                    // 用户就得把视线移下去才知道走到哪了。
                    text: card.downloading && card.percent >= 0
                          ? card.stateLabel + " " + card.percent + "%"
                          : card.stateLabel
                    color: card.toneFg
                    font.pixelSize: Theme.fontSizeMeta
                    font.weight: Theme.fontWeightSemibold
                    font.contextFontMerging: true
                    font.features: Theme.fontFeaturesTabular
                }
            }

            Item {
                Layout.fillWidth: true
            }

            Button {
                visible: card.canInstall
                enabled: !card.busy
                text: card.busy && card.downloading ? qsTr("下载中…") : qsTr("下载")
                onClicked: card.installClicked()
            }

            Button {
                visible: card.canUpdate
                enabled: !card.busy
                role: Button.Primary
                text: card.busy ? qsTr("更新中…") : qsTr("更新")
                onClicked: card.updateClicked()
            }

            Button {
                visible: card.canRecheck
                enabled: !card.busy
                text: qsTr("重新检测")
                onClicked: card.recheckClicked()
            }
        }

        // ---- 下载进度 ----
        //
        // 只在总大小已知时画：不知道总大小的进度条只会一直停在 0%，那比没有更误导。
        ProgressBar {
            Layout.fillWidth: true
            visible: card.downloading && card.percent >= 0
            value: card.percent / 100
        }

        // ---- 一句总述 / 失败原因 ----
        Text {
            Layout.fillWidth: true
            text: card.detailText
            visible: text.length > 0
            color: card.stateTone === "danger" ? Theme.dangerFg
                   : card.stateTone === "severe" || card.detailWarning ? Theme.severeFg
                   : Theme.fgMuted
            font.pixelSize: Theme.fontSizeMeta
            font.weight: Theme.fontWeightRegular
            font.contextFontMerging: true
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightMeta
            wrapMode: Text.Wrap
        }

        // ---- 生效的路径 ----
        Text {
            Layout.fillWidth: true
            text: card.pathText
            visible: text.length > 0
            color: Theme.fgMuted
            font.family: Theme.fontFamilyMono
            font.pixelSize: Theme.fontSizeMeta
            font.weight: Theme.fontWeightRegular
            font.contextFontMerging: true
            // 路径两头都比中段有信息：盘符与文件名要留着，中间省略。
            elide: Text.ElideMiddle
        }

        // ---- 代理的起停（微信后端）----
        //
        // 用 Button 不用 Switch（ui.md 组件归属表后面那条）：Switch 承诺"点了就翻"，
        // 而起停要过提权确认、可能失败，状态还不完全由我们掌控（系统代理能被别的程序改）。
        // Button 表达动作，状态由这一行的字与工具条上那颗常驻芯片表达。
        RowLayout {
            Layout.fillWidth: true
            visible: card.proxyKey !== "none"
            spacing: Theme.space2

            Text {
                text: qsTr("代理")
                color: Theme.fgMuted
                font.pixelSize: Theme.fontSizeMeta
                verticalAlignment: Text.AlignVCenter
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightMeta
            }

            Text {
                text: card.proxyLabel
                color: card.proxyFg
                font.pixelSize: Theme.fontSizeMeta
                font.weight: Theme.fontWeightSemibold
                font.contextFontMerging: true
                verticalAlignment: Text.AlignVCenter
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightMeta
            }

            Item {
                Layout.fillWidth: true
            }

            Button {
                visible: card.canStartProxy
                enabled: !card.busy
                role: Button.Primary
                // 起代理要几秒（首次还夹着一次管理员确认），那段时间文字换成进行时、按钮禁掉
                //（ui.md 加载态：单点操作用按钮内联 loading）。
                text: card.busy ? qsTr("启动中…") : qsTr("启动代理")
                onClicked: card.startProxyClicked()
            }

            Button {
                visible: card.canStopProxy
                enabled: !card.busy
                text: qsTr("停止代理")
                onClicked: card.stopProxyClicked()
            }
        }

        // ---- 档位（微信后端）----
        //
        // 这一行说的是"这个后端没有档位可控"，而不是某一档不可用：视频号的质量由人在微信里
        // 决定，OctoGrab 从代理收到的就是微信给出的那一份（spec 故事 14）。
        Text {
            Layout.fillWidth: true
            text: card.tierHint
            visible: text.length > 0
            color: Theme.fgMuted
            font.pixelSize: Theme.fontSizeMeta
            font.weight: Theme.fontWeightRegular
            font.contextFontMerging: true
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightMeta
            wrapMode: Text.Wrap
        }

        // ---- 直投预告（douyin-downloader）----
        //
        // 这一行说的是"这个后端接到的链接会怎么走"（票 17，ADR-0010）。浏览器窗口是应用外的
        // 可见事件：作者主页链接跑到一半弹出一个窗口，没预告过就会被当成出事了。
        Text {
            Layout.fillWidth: true
            text: card.routeHint
            visible: text.length > 0
            color: Theme.fgMuted
            font.pixelSize: Theme.fontSizeMeta
            font.weight: Theme.fontWeightRegular
            font.contextFontMerging: true
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightMeta
            wrapMode: Text.Wrap
        }

        // ---- dtk 的配置段（票 23）----
        //
        // 自托管服务没有供给可装，卡上能做的就是填地址/key、测一次连接。输入框初值取一次、
        // 之后由输入框自己管（与设置窗 yt-dlp 路径框同一个坑：绑成属性会在第一次敲字时断绑定）。
        ColumnLayout {
            Layout.fillWidth: true
            visible: card.configKey === "dtk"
            spacing: Theme.space2

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space2

                Text {
                    text: qsTr("服务地址")
                    color: Theme.fgMuted
                    font.pixelSize: Theme.fontSizeMeta
                    verticalAlignment: Text.AlignVCenter
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightMeta
                }

                TextField {
                    id: addressField
                    Layout.fillWidth: true
                    font.family: Theme.fontFamilyMono
                    font.pixelSize: Theme.fontSizeMeta
                    Component.onCompleted: text = card.addressText
                    onEditingFinished: card.addressEdited(text)
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space2

                Text {
                    text: qsTr("API key")
                    color: Theme.fgMuted
                    font.pixelSize: Theme.fontSizeMeta
                    verticalAlignment: Text.AlignVCenter
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightMeta
                }

                TextField {
                    id: apiKeyField
                    echoMode: TextInput.Password
                    Layout.fillWidth: true
                    font.family: Theme.fontFamilyMono
                    font.pixelSize: Theme.fontSizeMeta
                    Component.onCompleted: text = card.apiKeyText
                    onEditingFinished: card.apiKeyEdited(text)
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space2

                Button {
                    text: card.busy ? qsTr("测试中…") : qsTr("测试连接")
                    enabled: card.canTest && !card.busy
                    onClicked: card.testConnectionClicked()
                }

                Text {
                    Layout.fillWidth: true
                    text: card.testLabel
                    visible: text.length > 0
                    color: card.testFg
                    font.pixelSize: Theme.fontSizeMeta
                    font.weight: Theme.fontWeightRegular
                    font.contextFontMerging: true
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightMeta
                    wrapMode: Text.Wrap
                }
            }
        }

        // ---- 登录态与它的修复入口 ----
        //
        // 这一行是"登录态过期导致的失败要指向修复入口"（spec 故事 32）落地的那个入口：
        // 失败原因那一句把人指到这张卡，卡上这颗按钮拉起上游自己的 cookie 获取工具。
        RowLayout {
            Layout.fillWidth: true
            visible: card.loginKey !== "none"
            spacing: Theme.space2

            Text {
                text: qsTr("登录态")
                color: Theme.fgMuted
                font.pixelSize: Theme.fontSizeMeta
                verticalAlignment: Text.AlignVCenter
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightMeta
            }

            Text {
                Layout.fillWidth: true
                text: card.loginLabel
                visible: text.length > 0
                color: card.loginKey === "ok" ? Theme.successFg
                       : card.loginKey === "missing" || card.loginKey === "broken" ? Theme.severeFg
                       : Theme.fgMuted
                font.pixelSize: Theme.fontSizeMeta
                font.weight: Theme.fontWeightSemibold
                font.contextFontMerging: true
                verticalAlignment: Text.AlignVCenter
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightMeta
            }

            Button {
                visible: card.canLogin
                text: qsTr("登录 / 刷新 cookie")
                onClicked: card.loginClicked()
            }
        }

        // ---- 环境检测的逐项结论 ----
        Repeater {
            model: card.checks

            delegate: RowLayout {
                required property var modelData

                Layout.fillWidth: true
                spacing: Theme.space2

                readonly property string checkState: modelData.state

                Text {
                    Layout.preferredWidth: Theme.hitAreaIcon
                    text: checkState === "ok" ? Theme.iconCheck
                          : checkState === "unknown" ? ""
                          : Theme.iconWarning
                    color: checkState === "ok" ? Theme.successFg
                           : checkState === "unknown" ? Theme.fgMuted
                           : Theme.severeFg
                    font.family: Theme.fontFamilyIcon
                    font.pixelSize: Theme.fontSizeBody
                    horizontalAlignment: Text.AlignLeft
                    verticalAlignment: Text.AlignVCenter
                }

                // 标签的隐形分身：字体属性与标签逐条相同，但不受列宽约束也不省略，
                // 它的 implicitWidth 就是标签真正排出来的宽度。
                Text {
                    visible: false
                    text: modelData.item
                    font.pixelSize: Theme.fontSizeMeta
                    font.weight: Theme.fontWeightSemibold
                    font.contextFontMerging: true
                    onImplicitWidthChanged:
                        card.widestCheckLabel = Math.max(card.widestCheckLabel, implicitWidth)
                }

                Text {
                    Layout.preferredWidth: Math.min(card.widestCheckLabel, card.width * 0.5)
                    text: modelData.item
                    color: Theme.fgDefault
                    font.pixelSize: Theme.fontSizeMeta
                    font.weight: Theme.fontWeightSemibold
                    font.contextFontMerging: true
                    verticalAlignment: Text.AlignVCenter
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightMeta
                    elide: Text.ElideRight
                }

                // 检测通过时 detail 是中文整句（继承 UI 族），没通过时是命令输出（等宽族）。
                // QML 的 font 给不了多族列表，切族会丢中文族，所以拆成两个 Text。
                Text {
                    Layout.fillWidth: true
                    text: modelData.detail
                    visible: text.length > 0 && checkState === "ok"
                    color: Theme.fgMuted
                    font.pixelSize: Theme.fontSizeMeta
                    font.contextFontMerging: true
                    verticalAlignment: Text.AlignVCenter
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightMeta
                    elide: Text.ElideRight
                }
                Text {
                    Layout.fillWidth: true
                    text: modelData.detail
                    visible: text.length > 0 && checkState !== "ok"
                    color: Theme.fgMuted
                    font.family: Theme.fontFamilyMono
                    font.pixelSize: Theme.fontSizeMeta
                    font.contextFontMerging: true
                    verticalAlignment: Text.AlignVCenter
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightMeta
                    elide: Text.ElideRight
                }
            }
        }

        // ---- 缺什么补什么：可复制的命令 ----
        //
        // OctoGrab 不代跑安装（ADR-0003：替用户维护 Python 环境等于把上游的依赖变动
        // 变成自己的运维负担），所以这里给的是能整段复制到终端里去的命令。
        ColumnLayout {
            Layout.fillWidth: true
            visible: card.setupCommands.length > 0
            spacing: Theme.space1

            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space2

                Text {
                    Layout.fillWidth: true
                    text: qsTr("照着敲，缺什么补什么")
                    color: Theme.fgMuted
                    font.pixelSize: Theme.fontSizeMeta
                    verticalAlignment: Text.AlignVCenter
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightMeta
                }

                Button {
                    text: qsTr("复制全部")
                    onClicked: card.copyCommandsClicked()
                }
            }

            // 命令块的底比卡片再深一档：canvas.inset 是契约里给"内凹"用的那一档。
            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: commandColumn.implicitHeight + Theme.space2 * 2
                radius: Theme.radiusSm
                color: Theme.canvasInset
                border.width: Theme.borderWidth
                border.color: Theme.borderDefault

                Column {
                    id: commandColumn

                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.margins: Theme.space2
                    spacing: 0

                    Repeater {
                        model: card.setupCommands

                        delegate: Text {
                            required property string modelData

                            width: commandColumn.width
                            text: modelData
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
            }
        }

        // ---- 自备目录的选择 ----
        Button {
            visible: card.canBrowse
            text: card.pathText.length > 0 ? qsTr("换一个目录…") : qsTr("选择目录…")
            onClicked: card.browseClicked()
        }
    }
}
