import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtTest
import OctoGrab.UI

// 票 10 的人工验收样张：一个控件 × 一个状态 × 一套主题 = 一张小图，落在 tests/shots/ 下。
// 进 ctest（跑真平台，会闪窗口）；文件名不带 tst_ 前缀，所以只能靠 -input 显式跑，见 tests/CMakeLists.txt。
//
// 每格底下垫一层 canvas.default：控件本身有透明的（ghost 按钮、焦点环外圈），
// 不垫底色的话 PNG 是透明背景，深色主题那批在任何看图器里都会看成白底。
TestCase {
    id: testCase
    name: "gallery"
    when: windowShown
    width: 1240
    height: 940

    component Cell: Rectangle {
        color: Theme.canvasDefault
        width: 224
        height: 72
        radius: Theme.radiusSm
        border.width: Theme.borderWidth
        border.color: Theme.borderMuted
    }

    // 票 06 的档位样张用：照工具条那一段的样子铺一条 canvas.subtle 的底。
    component Strip: Rectangle {
        color: Theme.canvasSubtle
        border.width: Theme.borderWidth
        border.color: Theme.borderMuted
        radius: Theme.radiusSm
    }

    component StripLabel: Text {
        color: Theme.fgMuted
        font.pixelSize: Theme.fontSizeMeta
        font.weight: Theme.fontWeightRegular
        font.contextFontMerging: true
        verticalAlignment: Text.AlignVCenter
        lineHeightMode: Text.FixedHeight
        lineHeight: Theme.lineHeightMeta
    }

    // 鼠标停泊处：抓非 hover 格之前先把鼠标挪开，否则上一格的 hover 会赖着不走。
    Item { id: mousePark; x: 8; y: 8; width: 8; height: 8 }

    Column {
        id: page
        anchors.fill: parent
        anchors.margins: Theme.space4
        spacing: Theme.space3

        Text {
            text: "OctoGrab 视觉地基样张（" + (Theme.dark ? "深色" : "浅色") + "）"
            color: Theme.fgDefault
            font.pixelSize: Theme.fontSizeSection
            font.weight: Theme.fontWeightSemibold
            font.contextFontMerging: true
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightSection
        }

        Grid {
            columns: 5
            spacing: Theme.space3

            // ---- Button primary ----
            Cell { Button { id: bpRest; anchors.centerIn: parent; text: "下载"; role: Button.Primary } }
            Cell { Button { id: bpHover; anchors.centerIn: parent; text: "下载"; role: Button.Primary } }
            Cell { Button { id: bpActive; anchors.centerIn: parent; text: "下载"; role: Button.Primary; down: true } }
            Cell { Button { id: bpFocus; anchors.centerIn: parent; text: "下载"; role: Button.Primary } }
            Cell { Button { id: bpDisabled; anchors.centerIn: parent; text: "下载"; role: Button.Primary; enabled: false } }

            // ---- Button default ----
            Cell { Button { id: bdRest; anchors.centerIn: parent; text: "打开位置" } }
            Cell { Button { id: bdHover; anchors.centerIn: parent; text: "打开位置" } }
            Cell { Button { id: bdActive; anchors.centerIn: parent; text: "打开位置"; down: true } }
            Cell { Button { id: bdFocus; anchors.centerIn: parent; text: "打开位置" } }
            Cell { Button { id: bdDisabled; anchors.centerIn: parent; text: "打开位置"; enabled: false } }

            // ---- Button ghost ----
            Cell { Button { id: bgRest; anchors.centerIn: parent; text: "重试"; role: Button.Ghost } }
            Cell { Button { id: bgHover; anchors.centerIn: parent; text: "重试"; role: Button.Ghost } }
            Cell { Button { id: bgActive; anchors.centerIn: parent; text: "重试"; role: Button.Ghost; down: true } }
            Cell { Button { id: bgFocus; anchors.centerIn: parent; text: "重试"; role: Button.Ghost } }
            Cell { Button { id: bgDisabled; anchors.centerIn: parent; text: "重试"; role: Button.Ghost; enabled: false } }

            // ---- Button danger ----
            Cell { Button { id: bxRest; anchors.centerIn: parent; text: "删除"; role: Button.Danger } }
            Cell { Button { id: bxHover; anchors.centerIn: parent; text: "删除"; role: Button.Danger } }
            Cell { Button { id: bxActive; anchors.centerIn: parent; text: "删除"; role: Button.Danger; down: true } }
            Cell { Button { id: bxFocus; anchors.centerIn: parent; text: "删除"; role: Button.Danger } }
            Cell { Button { id: bxDisabled; anchors.centerIn: parent; text: "删除"; role: Button.Danger; enabled: false } }

            // ---- TextField ----
            Cell { TextField { id: tfRest; anchors.centerIn: parent; width: 200; placeholderText: "搜索标题或作者" } }
            Cell { TextField { id: tfHover; anchors.centerIn: parent; width: 200; text: "https://youtu.be/dQw4w9WgXcQ" } }
            Cell { TextField { id: tfActive; anchors.centerIn: parent; width: 200; text: "https://youtu.be/dQw4w9WgXcQ"; readOnly: true } }
            Cell { TextField { id: tfFocus; anchors.centerIn: parent; width: 200; text: "https://youtu.be/dQw4w9WgXcQ" } }
            Cell { TextField { id: tfDisabled; anchors.centerIn: parent; width: 200; text: "已停用"; enabled: false } }

            // ---- ComboBox ----
            Cell { ComboBox { id: cbRest; anchors.centerIn: parent; width: 190; model: tierModel } }
            Cell { ComboBox { id: cbHover; anchors.centerIn: parent; width: 190; currentIndex: 1; model: tierModel } }
            Cell { ComboBox { id: cbActive; anchors.centerIn: parent; width: 190; currentIndex: 1; down: true; model: tierModel } }
            Cell { ComboBox { id: cbFocus; anchors.centerIn: parent; width: 190; model: tierModel } }
            Cell { ComboBox { id: cbDisabled; anchors.centerIn: parent; width: 190; enabled: false; model: tierModel } }

            // ---- CheckBox ----
            Cell { CheckBox { id: ckRest; anchors.centerIn: parent; text: "未勾选" } }
            Cell { CheckBox { id: ckHover; anchors.centerIn: parent; text: "已勾选"; checked: true } }
            Cell { CheckBox { id: ckActive; anchors.centerIn: parent; text: "按下"; checked: true; down: true } }
            Cell { CheckBox { id: ckFocus; anchors.centerIn: parent; text: "已勾选"; checked: true } }
            Cell { CheckBox { id: ckDisabled; anchors.centerIn: parent; text: "停用"; checked: true; enabled: false } }

            // ---- CheckBox 半选（票 05 的全选框要用）----
            Cell { CheckBox { id: ckPartial; anchors.centerIn: parent; text: "半选"; checkState: Qt.PartiallyChecked } }

            // ---- MenuItem（票 04：出处那一格的下拉项）----
            Cell { MenuItem { id: miRest; anchors.centerIn: parent; text: "douyin-downloader" } }
            Cell { MenuItem { id: miHover; anchors.centerIn: parent; text: "douyin-downloader" } }
            Cell { MenuItem { id: miActive; anchors.centerIn: parent; text: "douyin-downloader"; down: true } }
            Cell { MenuItem { id: miFocus; anchors.centerIn: parent; text: "douyin-downloader" } }
            Cell { MenuItem { id: miDisabled; anchors.centerIn: parent; text: "douyin-downloader"; enabled: false } }
            // 选中态是菜单项独有的一档：下拉里要看得出当前用的是哪个后端。
            Cell { MenuItem { id: miChecked; anchors.centerIn: parent; text: "douyin-downloader"; checkable: true; checked: true } }

            // ---- ProgressBar：没有 hover/active/focus 语义，换成有信息的档 ----
            Cell { ProgressBar { id: pbRest; anchors.centerIn: parent; width: 190; value: 0 } }
            Cell { ProgressBar { id: pbHover; anchors.centerIn: parent; width: 190; value: 0.35 } }
            Cell { ProgressBar { id: pbActive; anchors.centerIn: parent; width: 190; value: 1 } }
            Cell { ProgressBar { id: pbFocus; anchors.centerIn: parent; width: 190; indeterminate: true } }
            Cell { ProgressBar { id: pbDisabled; anchors.centerIn: parent; width: 190; value: 0.5; enabled: false } }

            // ---- ScrollBar：静置 / 悬停 / 拖动 / 挂在 ScrollView 上 ----
            Cell { ScrollBar { id: sbRest; anchors.centerIn: parent; height: 56; size: 0.4; position: 0.2; policy: ScrollBar.AlwaysOn } }
            Cell { ScrollBar { id: sbHover; anchors.centerIn: parent; height: 56; size: 0.4; position: 0.2; policy: ScrollBar.AlwaysOn } }
            Cell { ScrollBar { id: sbActive; anchors.centerIn: parent; height: 56; size: 0.4; position: 0.2; pressed: true; policy: ScrollBar.AlwaysOn } }
            Cell {
                ScrollView {
                    id: sbInPane
                    anchors.centerIn: parent
                    width: 200
                    height: 56
                    ScrollBar.vertical.policy: ScrollBar.AlwaysOn
                    contentItem: Flickable {
                        contentHeight: paneColumn.height
                        Column {
                            id: paneColumn
                            spacing: Theme.space1
                            Repeater {
                                model: 8
                                Text {
                                    text: "第 " + index + " 行 · 1080p · 245 MB"
                                    color: Theme.fgDefault
                                    font.pixelSize: Theme.fontSizeBody
                                    font.contextFontMerging: true
                                    lineHeightMode: Text.FixedHeight
                                    lineHeight: Theme.lineHeightBody
                                }
                            }
                        }
                    }
                }
            }
        }

        // 色板：派生色与状态色一眼看全
        Row {
            spacing: Theme.space2
            Repeater {
                model: [Theme.buttonPrimaryBg, Theme.buttonPrimaryBgHover, Theme.buttonPrimaryBgActive,
                    Theme.buttonDangerBg, Theme.buttonDangerBgHover, Theme.buttonDangerBgActive,
                    Theme.buttonDefaultBg, Theme.buttonDefaultBgHover, Theme.buttonDefaultBgActive,
                    Theme.buttonInvisibleBgHover, Theme.buttonInvisibleBgActive, Theme.buttonBgDisabled,
                    Theme.canvasDefault, Theme.canvasSubtle, Theme.canvasInset, Theme.borderDefault,
                    Theme.borderMuted, Theme.fgDefault, Theme.fgMuted, Theme.fgDisabled, Theme.accentFg,
                    Theme.accentEmphasis, Theme.accentMuted, Theme.successFg, Theme.successMuted,
                    Theme.dangerFg, Theme.dangerMuted, Theme.severeFg, Theme.severeMuted,
                    Theme.attentionFg, Theme.doneFg, Theme.doneMuted, Theme.neutralEmphasis,
                    Theme.neutralMuted, Theme.rowHover, Theme.thumbnailScrim]
                Rectangle {
                    required property var modelData
                    width: 32
                    height: 32
                    radius: Theme.radiusSm
                    color: modelData
                    border.width: Theme.borderWidth
                    border.color: Theme.borderDefault
                }
            }
        }

    }

    // 弹出层挂在 Overlay 上，不是 page 的子项：单独抓窗口才带得到它。
    ComboBox {
        id: popupCombo
        x: Theme.space5
        y: 820
        width: 240
        model: tierModel
    }

    // 票 03 新控件的样张：整列放在窗口左外侧（x 为负），不混进整页图，单独抓这一列。
    // grabToImage 按子树离屏渲染，位置在不在窗口里都抓得到。
    Column {
        id: ticket03Demos
        x: -600
        y: 0
        spacing: Theme.space3

        // tab 行：容器底 + 选中项的字色与下沿指示条。底跟着 tab 自己的宽度走，
        // 样张里不假装有一整条工具行（整条的样子看真窗口与票 03 的验收记录）。
        Rectangle {
            width: tabBarDemo.implicitWidth + Theme.space1 * 2
            height: Theme.controlHeight + Theme.space2
            color: Theme.canvasSubtle

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: Theme.borderWidth
                color: Theme.borderDefault
            }

            TabBar {
                id: tabBarDemo

                anchors.left: parent.left
                anchors.leftMargin: Theme.space1
                anchors.bottom: parent.bottom
                currentIndex: 0
                TabButton { text: "全部" }
                TabButton { text: "视频" }
                TabButton { text: "音频" }
                TabButton { text: "已处理" }
            }
        }

        // 行尾动作：静置 / 危险 / 禁用 / 键盘聚焦（聚焦那枚在抓图前 forceActiveFocus）。
        // 末两枚是工具条设置入口与状态卡缺项标记的字形：码点画错字形既不报错也不空白
        // （E777 顶着设置入口活到 2026-11 才被人眼抓到），单独摆进人审图才抓得到。
        Row {
            spacing: Theme.space2
            height: Theme.hitAreaIcon

            IconButton { glyph: Theme.iconPlay; text: "播放" }
            IconButton { glyph: Theme.iconFolder; text: "打开所在位置" }
            IconButton { glyph: Theme.iconDelete; text: "删除"; danger: true }
            IconButton { glyph: Theme.iconDelete; text: "删除"; danger: true; enabled: false }
            IconButton { id: ibFocusDemo; glyph: Theme.iconFolder; text: "打开所在位置" }
            IconButton { glyph: Theme.iconSettings; text: "设置" }
            IconButton { glyph: Theme.iconWarning; text: "环境缺项" }
        }

        Rectangle {
            width: 460
            height: 180
            color: Theme.canvasDefault
            border.width: Theme.borderWidth
            border.color: Theme.borderMuted

            EmptyState {
                anchors.fill: parent
                title: "库里还没有条目"
                hint: "粘贴一条链接开始下载。"
            }
        }
    }

    // 菜单弹出层挂在 Overlay 上，不是 page 的子项：单独抓窗口才带得到它。
    // 位置挪到窗口上半，免得与 ComboBox 那一抓重叠。
    Menu {
        id: menuDemo
        x: 420
        y: 700

        MenuItem { text: "douyin-downloader"; checkable: true; checked: true }
        MenuItem { text: "yt-dlp"; checkable: true }
        MenuItem { text: "wx_channels_download"; checkable: true; enabled: false }
    }

    // 票 04 新状态的样张：出处那一格的三种身份与失败行。同样放在窗口左外侧单独抓。
    Column {
        id: ticket04Demos
        x: -600
        y: 420
        spacing: Theme.space3

        // 出处那一格：既成事实（无水印 / 带水印）与还没下载时的可覆盖态（带下拉箭头）。
        Rectangle {
            width: 560
            height: 48
            color: Theme.canvasDefault
            border.width: Theme.borderWidth
            border.color: Theme.borderMuted

            Row {
                anchors.centerIn: parent
                spacing: Theme.space5

                ProvenanceBadge {
                    backendName: "douyin-downloader"
                    watermarkFree: true
                }

                ProvenanceBadge {
                    backendName: "yt-dlp"
                    watermarkFree: false
                }

                ProvenanceBadge {
                    backendName: "douyin-downloader"
                    watermarkFree: true
                    choices: ["douyin-downloader", "yt-dlp"]
                    choiceIndex: 0
                }
            }
        }

        // 失败行：danger.muted 底、第三行内联原因、按钮换成「重试」。
        // 三行合计 52px 仍在 64px 的行高里，所以行高与密度档都没变。
        Rectangle {
            width: 760
            height: Theme.entryRowHeight
            color: Theme.canvasDefault
            border.width: Theme.borderWidth
            border.color: Theme.borderMuted

            EntryRow {
                anchors.fill: parent
                title: "抖音作品 7412345678901234567"
                author: "抖音作者"
                durationText: "0:37"
                downloadState: "failed"
                failureReason: "视频文件下载失败。请检查网络连接后重试。"
                backendName: "douyin-downloader"
                watermarkFree: true
                backendChoices: ["douyin-downloader", "yt-dlp"]
                backendChoiceIndex: 0
            }
        }

        // URL-only 行（票 17，ADR-0010）：抖音直投产出的行变体。缩略图槽位留空（占位骨架
        // 常驻，行的左边界不跳）、标题暂顶链接本身、时长与数值列整段省略；
        // 勾选框、出处格与行尾动作跟常规待下载行同形状。
        Rectangle {
            width: 760
            height: Theme.entryRowHeight
            color: Theme.canvasDefault
            border.width: Theme.borderWidth
            border.color: Theme.borderMuted

            EntryRow {
                anchors.fill: parent
                title: "https://www.douyin.com/user/MS4wLjABAAAA"
                selectable: true
                selected: true
                backendName: "douyin-downloader"
                watermarkFree: true
                backendChoices: ["douyin-downloader", "yt-dlp"]
                backendChoiceIndex: 0
            }
        }

        // 单条作品未返回详情时，引导检查该作品的可见性和下载许可。
        Rectangle {
            width: 760
            height: Theme.entryRowHeight
            color: Theme.canvasDefault
            border.width: Theme.borderWidth
            border.color: Theme.borderMuted

            EntryRow {
                anchors.fill: parent
                title: "https://v.douyin.com/abcd/"
                downloadState: "failed"
                failureReason: "抖音未返回作品详情。请在抖音中确认作品可见且允许下载。"
                backendName: "douyin-downloader"
                watermarkFree: true
                backendChoices: ["douyin-downloader", "yt-dlp"]
                backendChoiceIndex: 0
            }
        }
    }

    // 列位对齐样张（2026-11-12 真窗口复审）：混后端库行叠在一起看列位——
    // 已处理徽章、两列数值、水印徽章右缘逐行对齐，后端名长短只改出处列内留白。
    // 最坏内容（最长后端名 + 覆盖箭头）装不装得进列宽由契约断言钉，不在这里混状态：
    // 在飞行与库行的行尾动作区宽度本就不同，跨状态列位不是这一张样张要说的事。
    Column {
        id: rowColumnDemos
        x: -4200
        y: 60
        spacing: 0

        Rectangle {
            width: 900
            height: Theme.entryRowHeight * 3
            color: Theme.canvasDefault
            border.width: Theme.borderWidth
            border.color: Theme.borderMuted

            Column {
                anchors.fill: parent

                EntryRow {
                    width: parent.width
                    downloadState: "library"
                    title: "Introducing SwitchX 3.0 | Beeble"
                    author: "Beeble - VIDEO TO VFX"
                    durationText: "2:44"
                    sizeText: "72.9 MB"
                    resolutionText: "2160p"
                    backendName: "yt-dlp"
                    watermarkFree: true
                }
                EntryRow {
                    width: parent.width
                    downloadState: "library"
                    title: "差点忘了Google Vids也能生成视频"
                    author: "秋裤"
                    backendName: "douyin-downloader"
                    watermarkFree: true
                }
                EntryRow {
                    width: parent.width
                    downloadState: "library"
                    title: "Race Highlights | 2026 Sao Paulo Grand Prix"
                    author: "FORMULA 1"
                    durationText: "8:11"
                    sizeText: "158 MB"
                    resolutionText: "1080p"
                    backendName: "wx_channels_download"
                    watermarkFree: true
                }
            }
        }
    }

    // v0.3 票 01 的样张：帧率数值列（有值 / 缺值占位）与库行缩略图播放叠层。
    // 三行混排：yt-dlp 库行（全元数据 + 叠层）、待下载行（有帧率无叠层）、
    // douyin 库行（缺帧率列留空占位，列位不许漂）。放窗口左外侧单独抓。
    Column {
        id: v03ticket01Demos
        x: -5000
        y: 60
        spacing: 0

        Rectangle {
            width: 900
            height: Theme.entryRowHeight * 3
            color: Theme.canvasDefault
            border.width: Theme.borderWidth
            border.color: Theme.borderMuted

            Column {
                anchors.fill: parent

                EntryRow {
                    width: parent.width
                    downloadState: "library"
                    title: "Introducing SwitchX 3.0 | Beeble"
                    author: "Beeble - VIDEO TO VFX"
                    durationText: "2:44"
                    sizeText: "72.9 MB"
                    resolutionText: "2160p"
                    fpsText: "25fps"
                    backendName: "yt-dlp"
                    watermarkFree: true
                }
                EntryRow {
                    width: parent.width
                    downloadState: "pending"
                    title: "解析出来还没下载的条目"
                    author: "作者"
                    durationText: "16:13"
                    sizeText: "87.7 MB"
                    resolutionText: "1080p"
                    fpsText: "30fps"
                    backendName: "yt-dlp"
                    watermarkFree: true
                }
                EntryRow {
                    width: parent.width
                    downloadState: "library"
                    title: "差点忘了Google Vids也能生成视频"
                    author: "秋裤"
                    backendName: "douyin-downloader"
                    watermarkFree: true
                }
            }
        }
    }

    // 票 06 的样张：档位下拉的两种上下文——全可用（YouTube 那类链接）与抖音
    // （音频档与 4K 档灰掉，原因就跟在项后面）。同样放在窗口左外侧单独抓。
    Column {
        id: ticket06Demos
        x: -2800
        y: 60
        spacing: Theme.space3

        readonly property var typeLabels: ["视频", "音频"]
        readonly property var qualityLabels: ["原始", "最高可用", "4K", "1080p", "720p"]
        // 抖音那个后端兑现不了的两档。文案出自 douyinoutput.cpp，这里照抄一份：
        // 样张要的是"灰态加原因长什么样"，不是把核心再连一遍。
        readonly property var douyinTypeReasons: ["", "抖音后端只下视频作品"]
        readonly property var douyinQualityReasons: ["", "", "抖音最高到 1440p", "", ""]

        // 全可用：底是 canvas.subtle，照主屏工具条那一段的样子铺。
        Strip {
            width: fullRow.implicitWidth + Theme.space4 * 2
            height: fullRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: fullRow

                anchors.centerIn: parent
                spacing: Theme.space2

                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "类型"
                }
                TierSelect {
                    labels: ticket06Demos.typeLabels
                    reasons: ["", ""]
                    selected: 0
                }
                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "档位"
                }
                TierSelect {
                    labels: ticket06Demos.qualityLabels
                    reasons: ["", "", "", "", ""]
                    selected: 1
                }
            }
        }

        // 抖音上下文：选择已经被改到能用的那一档（视频 / 最高可用），灰掉的两项还留在列表里
        // 并各自带着原因——"为什么我的音频变视频了"这句话要在下拉里能查到。
        Strip {
            width: douyinRow.implicitWidth + Theme.space4 * 2
            height: douyinRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: douyinRow

                anchors.centerIn: parent
                spacing: Theme.space2

                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "类型"
                }
                TierSelect {
                    labels: ticket06Demos.typeLabels
                    reasons: ticket06Demos.douyinTypeReasons
                    selected: 0
                }
                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "档位"
                }
                TierSelect {
                    labels: ticket06Demos.qualityLabels
                    reasons: ticket06Demos.douyinQualityReasons
                    selected: 1
                }
            }
        }

        // 微信那张卡上多出来的一行（票 06）：这个后端没有档位可控，质量由人在微信里选。
        // 摆在这一列而不是票 08 那一列，因为这一行说的就是档位。
        BackendStatusCard {
            width: 640
            backendName: "wx_channels_download"
            kindLabel: "代理后端"
            versionText: "v260907"
            stateKey: "ready"
            stateLabel: "可用"
            stateTone: "success"
            detailText: "代理在跑（127.0.0.1:2023）。在微信里播放并暂停一条视频号内容，"
                        + "注入的下载按钮才会出现，产物会自动入库。"
            pathText: "C:\\Users\\qiuku\\AppData\\Local\\OctoGrab\\OctoGrab\\backends\\wx_channels_download\\wx_video_download.exe"
            loginKey: "none"
            proxyKey: "running"
            proxyLabel: "运行中"
            proxyTone: "success"
            tierHint: "视频号的质量在微信里选：OctoGrab 从代理收到的是微信给出的那一份，"
                      + "这里没有档位控件。"
            canStopProxy: true
            canRecheck: true
        }
    }

    // 弹出层挂在 Overlay 上，不是 page 的子项：单独抓窗口才带得到它。
    // 抓的是抖音上下文那两个下拉——灰态与原因只有在弹出层里才看得见。
    TierSelect {
        id: tierPopupTypeDemo
        x: 420
        y: 600
        labels: ticket06Demos.typeLabels
        reasons: ticket06Demos.douyinTypeReasons
        selected: 0
    }

    TierSelect {
        id: tierPopupDemo
        x: 760
        y: 600
        labels: ticket06Demos.qualityLabels
        reasons: ticket06Demos.douyinQualityReasons
        selected: 1
    }

    // 票 07 的状态卡样张：三张卡各演一种形态，把卡上会出现的段落都铺一遍。
    // 同样放在窗口左外侧单独抓。
    Column {
        id: ticket07Demos
        x: -700
        y: 60
        spacing: Theme.space3

        // 托管副本已装好、且上游有新版：版本行 + 状态芯片 + 更新按钮。
        BackendStatusCard {
            width: 640
            backendName: "yt-dlp"
            kindLabel: "通用后端"
            versionText: "2026.10.21"
            stateKey: "update"
            stateLabel: "有新版本 2026.10.26"
            stateTone: "accent"
            pathText: "C:\\Users\\qiuku\\AppData\\Local\\OctoGrab\\OctoGrab\\backends\\yt-dlp\\yt-dlp.exe"
            loginKey: "none"
            canUpdate: true
            canRecheck: true
        }

        // 自备目录：逐项检测有缺项、给出可复制的命令、登录态没登录过（修复入口在这一行）。
        BackendStatusCard {
            width: 640
            backendName: "douyin-downloader"
            kindLabel: "专用后端 · 自备目录"
            versionText: "2.0.0"
            stateKey: "incomplete"
            stateLabel: "有缺失项"
            stateTone: "severe"
            detailText: "还没登录过抖音，有缺失项，照着下面的命令补。"
            pathText: "D:\\tools\\douyin-downloader"
            // 直投预告（票 17）。文案出自 backendstatusmodel.cpp，这里照抄一份：
            // 样张要的是"这一行长什么样、占几行"，不是把 app 层再连一遍。
            routeHint: "支持抖音单条视频下载和作者主页批量下载。请保持登录状态有效。"
                       + "下载作者主页作品时，可能会打开浏览器进行验证。"
            loginKey: "missing"
            loginLabel: "没登录过"
            checks: [
                { "key": "entryPoint", "item": "run.py", "state": "ok", "detail": "上游的入口脚本在" },
                { "key": "interpreter", "item": "Python 解释器", "state": "ok",
                  "detail": "D:\\tools\\douyin-downloader\\.venv\\Scripts\\python.exe" },
                { "key": "dependencies", "item": "依赖", "state": "missing",
                  "detail": "缺 gmssl、imageio-ffmpeg" },
                { "key": "browser", "item": "浏览器（Playwright）", "state": "missing",
                  "detail": "playwright 的 chromium 还没下载" },
                { "key": "login", "item": "登录态", "state": "missing",
                  "detail": "没登录过。点下面的「登录 / 刷新 cookie」" }
            ]
            setupCommands: [
                "cd /d \"D:\\tools\\douyin-downloader\"",
                "uv pip install -r requirements.txt",
                "uv pip install playwright",
                "uv run playwright install chromium"
            ]
            canLogin: true
            canBrowse: true
            canRecheck: true
        }

        // 托管副本正在下载：状态芯片带百分比，底下是进度条。
        BackendStatusCard {
            width: 640
            backendName: "wx_channels_download"
            kindLabel: "代理后端"
            stateKey: "downloading"
            stateLabel: "下载中"
            stateTone: "accent"
            loginKey: "none"
            percent: 42
            busy: true
            canInstall: true
        }
    }

    // 票 08 的新控件：代理常驻芯片四态 + 微信状态卡上的起停那一行。同样放窗口左外侧单独抓。
    Column {
        id: ticket08Demos
        x: -1400
        y: 60
        spacing: Theme.space3

        // 芯片四态。配色是契约写死的两档（运行中 success、已停止 severe），
        // 启动中与启动失败各占 accent 与 danger。
        Rectangle {
            width: chipsRow.implicitWidth + Theme.space3 * 2
            height: chipsRow.implicitHeight + Theme.space3 * 2
            color: Theme.canvasDefault
            radius: Theme.radiusSm
            border.width: Theme.borderWidth
            border.color: Theme.borderMuted

            Row {
                id: chipsRow

                anchors.centerIn: parent
                spacing: Theme.space3

                ProxyChip { stateLabel: "运行中"; tone: "success" }
                ProxyChip { stateLabel: "已停止"; tone: "severe" }
                ProxyChip { stateLabel: "启动中…"; tone: "accent" }
                ProxyChip { stateLabel: "启动失败"; tone: "danger" }
            }
        }

        // 卡上的起停那一行：没在跑时只有「启动代理」。
        BackendStatusCard {
            width: 640
            backendName: "wx_channels_download"
            kindLabel: "代理后端"
            versionText: "v260907"
            stateKey: "ready"
            stateLabel: "可用"
            stateTone: "success"
            detailText: "代理没在跑。点「启动代理」，然后到微信里播放并暂停一条视频号内容。"
            pathText: "C:\\Users\\qiuku\\AppData\\Local\\OctoGrab\\OctoGrab\\backends\\wx_channels_download\\wx_video_download.exe"
            loginKey: "none"
            proxyKey: "stopped"
            proxyLabel: "已停止"
            proxyTone: "severe"
            canStartProxy: true
            canRecheck: true
        }

        // 跑起来之后只有「停止代理」：运行中不给启动，点了会撞端口而界面上看不出为什么。
        BackendStatusCard {
            width: 640
            backendName: "wx_channels_download"
            kindLabel: "代理后端"
            versionText: "v260907"
            stateKey: "ready"
            stateLabel: "可用"
            stateTone: "success"
            detailText: "代理在跑（127.0.0.1:2023）。在微信里播放并暂停一条视频号内容，"
                        + "注入的下载按钮才会出现，产物会自动入库。"
            pathText: "C:\\Users\\qiuku\\AppData\\Local\\OctoGrab\\OctoGrab\\backends\\wx_channels_download\\wx_video_download.exe"
            loginKey: "none"
            proxyKey: "running"
            proxyLabel: "运行中"
            proxyTone: "success"
            canStopProxy: true
            canRecheck: true
        }
    }

    // 票 05 的样张：条目行的四种新形态（可勾 / 已勾 / 排队中 / 已处理）与批量操作条的三态。
    // 同样放在窗口左外侧单独抓。
    Column {
        id: ticket05Demos
        x: -2100
        y: 60
        spacing: Theme.space3

        // 待下载的批量行：勾选框默认勾上（未处理），行尾是「下载」。
        Rectangle {
            width: 760
            height: Theme.entryRowHeight
            color: Theme.canvasDefault
            border.width: Theme.borderWidth
            border.color: Theme.borderMuted

            EntryRow {
                anchors.fill: parent
                title: "Rick Astley - Angels On My Side (Live at The O2, London, April 2026)"
                author: "Rick Astley"
                durationText: "3:51"
                sizeText: "78.6 MB"
                resolutionText: "1080p"
                downloadState: "pending"
                backendName: "yt-dlp"
                watermarkFree: true
                selectable: true
                selected: true
            }
        }

        // 用户取消勾选的那一行：方块收起来、只留白占位，行的左边界不跳。
        Rectangle {
            width: 760
            height: Theme.entryRowHeight
            color: Theme.canvasDefault
            border.width: Theme.borderWidth
            border.color: Theme.borderMuted

            EntryRow {
                anchors.fill: parent
                title: "Rick Astley - Dance (Live at The O2, London, April 2026)"
                author: "Rick Astley"
                durationText: "3:54"
                sizeText: "46.1 MB"
                resolutionText: "1080p"
                downloadState: "pending"
                backendName: "yt-dlp"
                watermarkFree: true
                selectable: true
                selected: false
            }
        }

        // 排队中：按钮换成禁用的进行时，位置与尺寸都不动（ui.md：不换图标位置）。
        Rectangle {
            width: 760
            height: Theme.entryRowHeight
            color: Theme.canvasDefault
            border.width: Theme.borderWidth
            border.color: Theme.borderMuted

            EntryRow {
                anchors.fill: parent
                title: "Rick Astley - Keep Singing (Live at The O2, London, April 2026)"
                author: "Rick Astley"
                durationText: "4:08"
                resolutionText: "1080p"
                downloadState: "queued"
                backendName: "yt-dlp"
                watermarkFree: true
            }
        }

        // 已处理：整行文字降到 fg.muted、元数据行右端多一枚 neutral.emphasis 徽章、
        // 没有勾选框（库条目不可勾）、行尾三个动作换成播放 / 打开位置 / 删除。
        Rectangle {
            width: 760
            height: Theme.entryRowHeight
            color: Theme.canvasDefault
            border.width: Theme.borderWidth
            border.color: Theme.borderMuted

            EntryRow {
                anchors.fill: parent
                title: "Rick Astley - Never Gonna Give You Up (Official Video) (4K Remaster)"
                author: "Rick Astley"
                durationText: "3:33"
                sizeText: "232 MB"
                resolutionText: "2160p"
                downloadState: "library"
                backendName: "yt-dlp"
                watermarkFree: true
            }
        }

        // 批量操作条三态：一个没勾（按钮灰着）/ 勾了一些（全选半选）/ 全勾上了。
        // 三条都是同一批 18 条：「本次 N 条」不随勾选变，「已选 M 条」变（票 15）。
        Rectangle {
            width: 760
            height: 48 * 3 + Theme.space3 * 2
            color: Theme.canvasDefault
            border.width: Theme.borderWidth
            border.color: Theme.borderMuted

            Column {
                anchors.fill: parent
                spacing: Theme.space3

                SelectionBar {
                    width: parent.width
                    allSelected: false
                    someSelected: false
                    selectedCount: 0
                    batchCount: 18
                }

                SelectionBar {
                    width: parent.width
                    allSelected: false
                    someSelected: true
                    selectedCount: 2
                    batchCount: 18
                }

                SelectionBar {
                    width: parent.width
                    allSelected: true
                    someSelected: true
                    selectedCount: 18
                    batchCount: 18
                }
            }
        }
    }

    // 启动代理前的确认：提权与改系统代理都在「需要确认的走对话框」那一档。
    Dialog {
        id: startProxyDialogDemo

        anchors.centerIn: parent
        title: "启动微信代理？"

        contentItem: ColumnLayout {
            spacing: Theme.space3

            Text {
                Layout.fillWidth: true
                text: "启动后整机的网络流量会经过本地代理（127.0.0.1），"
                      + "微信视频号详情页上才会出现注入的下载按钮。"
                      + "首次启动还要装一张根证书，Windows 会弹一次管理员确认。"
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
                text: "在微信里要先播放、再暂停，按钮才出现。停止代理时系统代理会还原成启动前的样子。"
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
                    text: "取消"
                }

                Button {
                    role: Button.Primary
                    text: "启动代理"
                }
            }
        }
    }

    // 删除确认对话框样张：模态遮罩与居中位置要在整窗上看。
    Dialog {
        id: dialogDemo
        anchors.centerIn: parent
        title: "删除这个条目？"

        contentItem: ColumnLayout {
            spacing: Theme.space3

            Text {
                Layout.fillWidth: true
                text: "「测试标题 117」的媒体文件与元数据会一起从库目录删掉，不进回收站。"
                color: Theme.fgMuted
                font.pixelSize: Theme.fontSizeBody
                font.weight: Theme.fontWeightRegular
                font.contextFontMerging: true
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightBody
                wrapMode: Text.Wrap
            }

            RowLayout {
                Layout.alignment: Qt.AlignRight
                spacing: Theme.space2

                Button {
                    text: "取消"
                }

                Button {
                    role: Button.Danger
                    text: "删除"
                }
            }
        }
    }

    // 票 19 的样张：可点路径的静置与键盘聚焦两态（聚焦那枚抓图前 forceActiveFocus），
    // 加 ToolTip 弹出层。同样放窗口左外侧单独抓。
    QtObject {
        id: gallerySession
        property string libraryDirectory: "C:/Users/qiuku/Videos/OctoGrab"
    }

    Column {
        id: ticket19Demos
        x: -3500
        y: 60
        spacing: Theme.space3

        // 静置：fg.muted 等宽路径，工具条那一段的底。
        Strip {
            width: pathRestRow.implicitWidth + Theme.space4 * 2
            height: pathRestRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: pathRestRow

                anchors.centerIn: parent
                spacing: Theme.space2

                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "保存位置"
                }
                SaveLocationPath {
                    id: pathRestDemo
                    Layout.preferredWidth: 360
                    session: gallerySession
                }
            }
        }

        // 键盘聚焦：文字变 accent.fg + 焦点环（链接语义 + 无障碍契约）。
        Strip {
            width: pathFocusRow.implicitWidth + Theme.space4 * 2
            height: pathFocusRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: pathFocusRow

                anchors.centerIn: parent
                spacing: Theme.space2

                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "保存位置"
                }
                SaveLocationPath {
                    id: pathFocusDemo
                    Layout.preferredWidth: 360
                    session: gallerySession
                }
            }
        }
    }

    // 2026-12-13 定案样张：工具条三颗下拉统一取最宽候选宽（短值也吃统一宽），
    // 箭头钉盒内右缘、多出的宽是值与箭头之间的空档；余量归空位 spacer（票 19 样张照旧）。
    Column {
        id: toolbarWidthDemos
        x: -7200
        y: 60
        spacing: Theme.space3

        Strip {
            width: toolbarWidthRow.implicitWidth + Theme.space4 * 2
            height: toolbarWidthRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: toolbarWidthRow

                anchors.centerIn: parent
                spacing: Theme.space2

                readonly property real uniformWidth: Theme.toolbarSelectWidth(
                    [["视频", "音频"],
                     ["原始", "最高可用", "4K", "1080p", "720p"],
                     ["保持原样", "MP4", "MKV"],
                     ["保持原样", "MP3", "M4A", "OGG"]])

                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "类型"
                }
                TierSelect {
                    labels: ["视频", "音频"]
                    reasons: ["", ""]
                    selected: 0
                    uniformWidth: toolbarWidthRow.uniformWidth
                }
                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "档位"
                }
                TierSelect {
                    labels: ["原始", "最高可用", "4K", "1080p", "720p"]
                    reasons: ["", "", "", "", ""]
                    selected: 0
                    uniformWidth: toolbarWidthRow.uniformWidth
                }
                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "格式"
                }
                FormatSelect {
                    containerLabels: ["保持原样", "MP4", "MKV"]
                    codecLabels: ["跟随源", "H.264", "H.265"]
                    containerIndex: 1
                    codecIndex: 0
                    summary: "MP4"
                    uniformWidth: toolbarWidthRow.uniformWidth
                }
            }
        }
    }

    // ToolTip 弹出层挂在 Overlay 上，不是 page 的子项：单独抓窗口才带得到它。
    ToolTip {
        id: toolTipDemo
        x: 420
        y: 500
        text: "点击更换保存目录"
    }

    // 票 22 的样张：格式下拉三态（保持原样 / 已选目标 / ffmpeg 缺失灰掉；v0.3 票 02 起内联文字式）与转换两态的行。
    // 子菜单弹出层单独抓整窗（它挂在 Overlay 上）。
    Column {
        id: ticket22Demos
        x: -3500
        y: 320
        spacing: Theme.space3

        Strip {
            width: formatRestRow.implicitWidth + Theme.space4 * 2
            height: formatRestRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: formatRestRow

                anchors.centerIn: parent
                spacing: Theme.space2

                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "格式"
                }
                FormatSelect {
                    id: formatRestDemo
                    containerLabels: ["保持原样", "MP4", "MKV"]
                    codecLabels: ["跟随源", "H.264", "H.265"]
                    containerIndex: 0
                    codecIndex: 0
                    summary: "保持原样"
                }
            }
        }

        Strip {
            width: formatSelectedRow.implicitWidth + Theme.space4 * 2
            height: formatSelectedRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: formatSelectedRow

                anchors.centerIn: parent
                spacing: Theme.space2

                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "格式"
                }
                FormatSelect {
                    id: formatSelectedDemo
                    containerLabels: ["保持原样", "MP4", "MKV"]
                    codecLabels: ["跟随源", "H.264", "H.265"]
                    containerIndex: 1
                    codecIndex: 2
                    summary: "MP4"
                }
            }
        }

        Strip {
            width: formatDisabledRow.implicitWidth + Theme.space4 * 2
            height: formatDisabledRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: formatDisabledRow

                anchors.centerIn: parent
                spacing: Theme.space2

                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "格式"
                }
                FormatSelect {
                    id: formatDisabledDemo
                    containerLabels: ["保持原样", "MP4", "MKV"]
                    codecLabels: ["跟随源", "H.264", "H.265"]
                    containerIndex: 1
                    codecIndex: 2
                    summary: "MP4"
                    disabledReason: "缺少 ffmpeg"
                }
            }
        }

        Strip {
            width: 680
            height: Theme.entryRowHeight + Theme.space3 * 2

            EntryRow {
                anchors.centerIn: parent
                width: 640
                downloadState: "waitingConvert"
                title: "等待转换的条目"
                author: "作者"
                backendName: "yt-dlp"
            }
        }

        Strip {
            width: 680
            height: Theme.entryRowHeight + Theme.space3 * 2

            EntryRow {
                anchors.centerIn: parent
                width: 640
                downloadState: "converting"
                progress: 0.42
                title: "转换中的条目"
                author: "作者"
                backendName: "yt-dlp"
            }
        }

        Strip {
            width: 680
            height: Theme.entryRowHeight + Theme.space3 * 2

            EntryRow {
                anchors.centerIn: parent
                width: 640
                downloadState: "converting"
                progress: -1
                title: "探不到时长的条目"
                author: "作者"
                backendName: "yt-dlp"
            }
        }
    }

    // 票 23 的样张：dtk 卡两种形态（已连通 / 未测试）与全灰档位。放窗口左外侧单独抓。
    Column {
        id: ticket23Demos
        x: -4200
        y: 60
        spacing: Theme.space3

        // 已连通：版本行 + 可用芯片 + 地址/key + 测试结论那行字。
        BackendStatusCard {
            width: 640
            backendName: "dtk"
            kindLabel: "专用后端 · 自托管服务"
            configKey: "dtk"
            addressText: "http://127.0.0.1:8000"
            apiKeyText: "dtk_xxxxxxxx_your_key_here"
            stateKey: "ready"
            stateLabel: "可用"
            stateTone: "success"
            versionText: "5.1.11"
            testLabel: "已连通 · v5.1.11"
            testTone: "success"
            canTest: true
            loginKey: "none"
            tierHint: "dtk 的下载端点没有质量参数：抖音路由到它时工具条的档位全灰，原因在下拉里。"
            routeHint: "抖音链接走真解析：单条出元数据、作者主页翻整批，开解析窗挑选；"
                       + "下载由 dtk 服务端完成后取回入库。"
        }

        // 未测试：引导句 + 空的 key 框。
        BackendStatusCard {
            width: 640
            backendName: "dtk"
            kindLabel: "专用后端 · 自托管服务"
            configKey: "dtk"
            addressText: "http://127.0.0.1:8000"
            apiKeyText: ""
            stateKey: "untested"
            stateLabel: "未测试"
            stateTone: "muted"
            testLabel: "填好地址与 API key，点「测试连接」确认服务在跑。"
            testTone: "muted"
            canTest: true
            loginKey: "none"
        }

        // 路由到 dtk 时质量阶梯全灰（每一项都带原因）。
        Strip {
            width: dtkTierRow.implicitWidth + Theme.space4 * 2
            height: dtkTierRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: dtkTierRow

                anchors.centerIn: parent
                spacing: Theme.space2

                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "档位"
                }
                TierSelect {
                    labels: ["原始", "最高可用", "4K", "1080p", "720p"]
                    reasons: ["dtk 下载没有质量参数", "dtk 下载没有质量参数", "dtk 下载没有质量参数",
                              "dtk 下载没有质量参数", "dtk 下载没有质量参数"]
                    selected: 1
                }
            }
        }
    }

    // 全灰档位下拉的弹出层（挂在 Overlay 上，单独抓整窗才带得到）。加宽让原因整句放得下。
    TierSelect {
        id: dtkTierPopupDemo
        x: 420
        y: 600
        width: 360
        labels: ["原始", "最高可用", "4K", "1080p", "720p"]
        reasons: ["dtk 下载没有质量参数", "dtk 下载没有质量参数", "dtk 下载没有质量参数",
                  "dtk 下载没有质量参数", "dtk 下载没有质量参数"]
        selected: 1
    }

    // 增强档位下拉的弹出层（票 04，挂在 Overlay 上单独抓整窗）：内联盒窄、
    // 弹层随最宽附注撑开——离屏列里开弹层会跟着离屏，抓不到（票 23 同款摆法）。
    TierSelect {
        id: ticket04TierPopupDemo
        x: 420
        y: 600
        labels: ["原始", "最高可用", "4K", "1080p", "720p"]
        reasons: ["", "", "", "", ""]
        details: ["2160p · AV01 · 60fps · 约971 MB",
                  "2160p · AV01 · 60fps · 约971 MB",
                  "2160p · AV01 · 60fps · 约971 MB",
                  "1080p · AV01 · 60fps · 约205 MB",
                  "720p · AV01 · 60fps · 约129 MB"]
        selected: 1
        fitPopupToContent: true
    }

    // v0.3 票 05：字幕多选弹层整窗（勾着两项，菜单不关）。
    SubtitleSelect {
        id: ticket05SubtitlePopupDemo
        x: 420
        y: 760
        labels: ["简体中文 (zh-CN)", "英语 (en)", "日语 (ja)"]
        checkedLanguages: [true, true, false]
        summary: "2 种语言"
    }

    // v0.2 票 01 的样张：工具条左段新形状——「粘贴链接」Primary 按钮 + 紧跟的
    // 「智能模式」灯泡 Switch（v0.3 票 03 起）+ 类型下拉。两态：静置（开关开着）与解析中（按钮内联 loading）。
    Column {
        id: ticket01Demos
        x: -5000
        y: 60
        spacing: Theme.space3

        Strip {
            width: pasteRow.implicitWidth + Theme.space4 * 2
            height: pasteRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: pasteRow

                anchors.centerIn: parent
                spacing: Theme.space2

                Button {
                    text: "粘贴链接"
                    role: Button.Primary
                }
                RowLayout {
                    Layout.alignment: Qt.AlignVCenter
                    spacing: Theme.space1

                    Text {
                        Layout.alignment: Qt.AlignVCenter
                        text: Theme.iconLightbulb
                        font.family: Theme.fontFamilyIcon
                        font.pixelSize: Theme.fontSizeSection
                        color: Theme.successFg
                    }
                    Switch {
                        Layout.preferredHeight: Theme.hitAreaToolbar
                        text: "智能模式"
                        checked: true
                    }
                }
                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    Layout.leftMargin: Theme.space3
                    text: "类型"
                }
                TierSelect {
                    labels: ["视频", "音频"]
                    reasons: ["", ""]
                    selected: 0
                }
            }
        }

        Strip {
            width: resolvingRow.implicitWidth + Theme.space4 * 2
            height: resolvingRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: resolvingRow

                anchors.centerIn: parent
                spacing: Theme.space2

                Button {
                    text: "解析中…"
                    role: Button.Primary
                    enabled: false
                }
                RowLayout {
                    Layout.alignment: Qt.AlignVCenter
                    spacing: Theme.space1

                    Text {
                        Layout.alignment: Qt.AlignVCenter
                        text: Theme.iconLightbulb
                        font.family: Theme.fontFamilyIcon
                        font.pixelSize: Theme.fontSizeSection
                        color: Theme.successFg
                    }
                    Switch {
                        Layout.preferredHeight: Theme.hitAreaToolbar
                        text: "智能模式"
                        checked: true
                    }
                }
                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    Layout.leftMargin: Theme.space3
                    text: "类型"
                }
                TierSelect {
                    labels: ["视频", "音频"]
                    reasons: ["", ""]
                    selected: 0
                }
            }
        }
    }

    // v0.3 票 03 的样张：Smart Mode 开关（灯泡 + Switch）开 / 关 / 禁用三态。
    // 灯泡是领域装饰：开 = success 绿、关 = 次要灰，与轨道同一条状态语言。
    Column {
        id: v03ticket03Demos
        x: -5000
        y: 60
        spacing: Theme.space3

        Strip {
            width: smartModeRow.implicitWidth + Theme.space4 * 2
            height: smartModeRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: smartModeRow

                anchors.centerIn: parent
                spacing: Theme.space4

                RowLayout {
                    spacing: Theme.space1

                    Text {
                        Layout.alignment: Qt.AlignVCenter
                        text: Theme.iconLightbulb
                        font.family: Theme.fontFamilyIcon
                        font.pixelSize: Theme.fontSizeSection
                        color: Theme.successFg
                    }
                    Switch {
                        Layout.preferredHeight: Theme.hitAreaToolbar
                        text: "智能模式"
                        checked: true
                    }
                }

                RowLayout {
                    spacing: Theme.space1

                    Text {
                        Layout.alignment: Qt.AlignVCenter
                        text: Theme.iconLightbulb
                        font.family: Theme.fontFamilyIcon
                        font.pixelSize: Theme.fontSizeSection
                        color: Theme.fgMuted
                    }
                    Switch {
                        Layout.preferredHeight: Theme.hitAreaToolbar
                        text: "智能模式"
                        checked: false
                    }
                }

                Switch {
                    Layout.preferredHeight: Theme.hitAreaToolbar
                    text: "智能模式"
                    checked: true
                    enabled: false
                }
            }
        }
    }

    Column {
        id: v03ticket04Demos
        x: -5000
        y: 60
        spacing: Theme.space3

        Strip {
            width: ticket04Row.implicitWidth + Theme.space4 * 2
            height: ticket04Row.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: ticket04Row

                anchors.centerIn: parent
                spacing: Theme.space2

                // MetaLabel 是主窗/解析窗的内联 component，样张里照它的字色字号铺同款。
                Text {
                    Layout.alignment: Qt.AlignVCenter
                    text: "档位"
                    color: Theme.fgMuted
                    font.pixelSize: Theme.fontSizeBody
                    font.weight: Theme.fontWeightRegular
                    font.contextFontMerging: true
                    font.features: Theme.fontFeaturesTabular
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightBody
                }

                // 单条待挑时的增强形态（票 04）：内联文字式照旧，附注住弹层。
                TierSelect {
                    id: ticket04TierDemo
                    labels: ["原始", "最高可用", "4K", "1080p", "720p"]
                    reasons: ["", "", "", "", ""]
                    details: ["2160p · AV01 · 60fps · 约971 MB",
                              "2160p · AV01 · 60fps · 约971 MB",
                              "2160p · AV01 · 60fps · 约971 MB",
                              "1080p · AV01 · 60fps · 约205 MB",
                              "720p · AV01 · 60fps · 约129 MB"]
                    selected: 1
                    fitPopupToContent: true
                }
            }
        }
    }

    // v0.3 票 05：字幕下拉两形——解析窗工具条内联形（勾两项摘要「2 种语言」）
    // 与设置窗 yt-dlp 类的字幕节形状（预设盒子下拉 + 嵌入 Switch）。
    Column {
        id: v03ticket05Demos
        x: -5000
        y: 60
        spacing: Theme.space3

        Strip {
            width: ticket05ToolbarRow.implicitWidth + Theme.space4 * 2
            height: ticket05ToolbarRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: ticket05ToolbarRow

                anchors.centerIn: parent
                spacing: Theme.space2

                Text {
                    Layout.alignment: Qt.AlignVCenter
                    text: "字幕"
                    color: Theme.fgMuted
                    font.pixelSize: Theme.fontSizeBody
                    font.weight: Theme.fontWeightRegular
                    font.contextFontMerging: true
                    font.features: Theme.fontFeaturesTabular
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightBody
                }

                SubtitleSelect {
                    labels: ["简体中文 (zh-CN)", "英语 (en)", "日语 (ja)"]
                    checkedLanguages: [true, true, false]
                    summary: "2 种语言"
                }
            }
        }

        Strip {
            width: ticket05SettingsRow.implicitWidth + Theme.space4 * 2
            height: ticket05SettingsRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: ticket05SettingsRow

                anchors.centerIn: parent
                spacing: Theme.space2

                Text {
                    Layout.alignment: Qt.AlignVCenter
                    text: "智能模式字幕"
                    color: Theme.fgDefault
                    font.pixelSize: Theme.fontSizeBody
                    font.weight: Theme.fontWeightRegular
                    font.contextFontMerging: true
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightBody
                }

                ComboBox {
                    model: ["不下载", "中文+英文", "全部可用语言"]
                    currentIndex: 1
                }

                Switch {
                    Layout.leftMargin: Theme.space3
                    text: "将字幕嵌入视频文件"
                    checked: true
                }
            }
        }
    }

    // v0.3 票 06 的样张：音频格式下拉两态（保持原样 / 已选 MP3，单级四项菜单）。
    // 音频菜单弹出层单独抓整窗（它挂在 Overlay 上）。
    Column {
        id: v03ticket06Demos
        x: -5600
        y: 60
        spacing: Theme.space3

        Strip {
            width: ticket06AudioRestRow.implicitWidth + Theme.space4 * 2
            height: ticket06AudioRestRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: ticket06AudioRestRow

                anchors.centerIn: parent
                spacing: Theme.space2

                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "格式"
                }
                FormatSelect {
                    id: ticket06AudioRestDemo
                    audioMode: true
                    audioLabels: ["保持原样", "MP3", "M4A", "OGG"]
                    audioIndex: 0
                    summary: "保持原样"
                }
            }
        }

        Strip {
            width: ticket06AudioSelectedRow.implicitWidth + Theme.space4 * 2
            height: ticket06AudioSelectedRow.implicitHeight + Theme.space3 * 2

            RowLayout {
                id: ticket06AudioSelectedRow

                anchors.centerIn: parent
                spacing: Theme.space2

                StripLabel {
                    Layout.alignment: Qt.AlignVCenter
                    text: "格式"
                }
                FormatSelect {
                    id: ticket06AudioSelectedDemo
                    audioMode: true
                    audioLabels: ["保持原样", "MP3", "M4A", "OGG"]
                    audioIndex: 1
                    summary: "MP3"
                }
            }
        }
    }

    // v0.3 票 08：连接卡两态——已配好启用（代理节 + 并发 + 限速）与从未配好
    //（Switch 灰 + 原因细行 + 非法输入红字）。真卡住 app 层（SettingsWindow.qml，
    // 依赖 AppSession），进不了只链 UI 模块的样张；用基础组件拼同款，整体组合由
    // 真窗口验收兜（票 02 设置窗外壳同款先例）。
    Column {
        id: v03ticket08Demos
        x: -6200
        y: 60
        spacing: Theme.space3

        Strip {
            id: ticket08ConfiguredStrip
            width: ticket08ConfiguredCard.width + Theme.space4 * 2
            height: ticket08ConfiguredCard.implicitHeight + Theme.space3 * 2

            Card {
                id: ticket08ConfiguredCard

                x: Theme.space4
                y: Theme.space3
                width: 560
                implicitHeight: ticket08ConfiguredBody.implicitHeight + padding * 2

                ColumnLayout {
                    id: ticket08ConfiguredBody

                    anchors.fill: parent
                    spacing: Theme.space2

                    Text {
                        text: "下载代理"
                        color: Theme.fgDefault
                        font.pixelSize: Theme.fontSizeSection
                        font.weight: Theme.fontWeightSemibold
                        font.contextFontMerging: true
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Theme.lineHeightSection
                    }
                    Text {
                        Layout.fillWidth: true
                        text: "只作用于 yt-dlp 的解析与下载进程。抖音 / 微信视频号 / dtk 走各自上游机制，不受这里影响。"
                        color: Theme.fgMuted
                        font.pixelSize: Theme.fontSizeMeta
                        font.contextFontMerging: true
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Theme.lineHeightMeta
                        wrapMode: Text.Wrap
                    }
                    Switch {
                        text: "启用下载代理"
                        checked: true
                    }
                    RowLayout {
                        spacing: Theme.space2
                        Text {
                            text: "类型"
                            color: Theme.fgDefault
                            font.pixelSize: Theme.fontSizeBody
                            font.contextFontMerging: true
                            lineHeightMode: Text.FixedHeight
                            lineHeight: Theme.lineHeightBody
                        }
                        ComboBox {
                            model: ["HTTP", "HTTPS", "SOCKS5"]
                            currentIndex: 2
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space2
                        Text {
                            text: "地址"
                            color: Theme.fgDefault
                            font.pixelSize: Theme.fontSizeBody
                            font.contextFontMerging: true
                            lineHeightMode: Text.FixedHeight
                            lineHeight: Theme.lineHeightBody
                        }
                        TextField {
                            Layout.fillWidth: true
                            text: "127.0.0.1"
                            font.family: Theme.fontFamilyMono
                            font.pixelSize: Theme.fontSizeMeta
                        }
                        Text {
                            Layout.leftMargin: Theme.space3
                            text: "端口"
                            color: Theme.fgDefault
                            font.pixelSize: Theme.fontSizeBody
                            font.contextFontMerging: true
                            lineHeightMode: Text.FixedHeight
                            lineHeight: Theme.lineHeightBody
                        }
                        TextField {
                            Layout.preferredWidth: 90
                            text: "7890"
                            font.family: Theme.fontFamilyMono
                            font.pixelSize: Theme.fontSizeMeta
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space2
                        Text {
                            text: "账号"
                            color: Theme.fgDefault
                            font.pixelSize: Theme.fontSizeBody
                            font.contextFontMerging: true
                            lineHeightMode: Text.FixedHeight
                            lineHeight: Theme.lineHeightBody
                        }
                        TextField {
                            Layout.fillWidth: true
                            text: "user"
                            font.family: Theme.fontFamilyMono
                            font.pixelSize: Theme.fontSizeMeta
                        }
                        Text {
                            Layout.leftMargin: Theme.space3
                            text: "密码"
                            color: Theme.fgDefault
                            font.pixelSize: Theme.fontSizeBody
                            font.contextFontMerging: true
                            lineHeightMode: Text.FixedHeight
                            lineHeight: Theme.lineHeightBody
                        }
                        TextField {
                            Layout.fillWidth: true
                            text: "secret"
                            echoMode: TextInput.Password
                            font.family: Theme.fontFamilyMono
                            font.pixelSize: Theme.fontSizeMeta
                        }
                    }
                    RowLayout {
                        spacing: Theme.space2
                        Button { text: "测试连接" }
                        Text {
                            text: "已连通：代理可达，YouTube 探针通过。"
                            color: Theme.successFg
                            font.pixelSize: Theme.fontSizeMeta
                            font.contextFontMerging: true
                            lineHeightMode: Text.FixedHeight
                            lineHeight: Theme.lineHeightMeta
                        }
                    }
                    Text {
                        Layout.topMargin: Theme.space3
                        text: "同时下载数"
                        color: Theme.fgDefault
                        font.pixelSize: Theme.fontSizeSection
                        font.weight: Theme.fontWeightSemibold
                        font.contextFontMerging: true
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Theme.lineHeightSection
                    }
                    ComboBox {
                        model: ["1", "2", "3", "4", "5", "6", "7", "8"]
                        currentIndex: 2
                    }
                    Text {
                        Layout.topMargin: Theme.space3
                        text: "限速"
                        color: Theme.fgDefault
                        font.pixelSize: Theme.fontSizeSection
                        font.weight: Theme.fontWeightSemibold
                        font.contextFontMerging: true
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Theme.lineHeightSection
                    }
                    TextField {
                        Layout.preferredWidth: 240
                        text: "2M"
                        placeholderText: "如 500K 或 2M，留空不限速"
                        font.family: Theme.fontFamilyMono
                        font.pixelSize: Theme.fontSizeMeta
                    }
                    Text {
                        Layout.fillWidth: true
                        text: "只对 yt-dlp 下载进程生效，是每个任务各自的限速：并发 3 × 限速 2M = 总吞吐最高约 6M。"
                        color: Theme.fgMuted
                        font.pixelSize: Theme.fontSizeMeta
                        font.contextFontMerging: true
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Theme.lineHeightMeta
                        wrapMode: Text.Wrap
                    }
                }
            }
        }

        Strip {
            id: ticket08UnconfiguredStrip
            width: ticket08UnconfiguredCard.width + Theme.space4 * 2
            height: ticket08UnconfiguredCard.implicitHeight + Theme.space3 * 2

            Card {
                id: ticket08UnconfiguredCard

                x: Theme.space4
                y: Theme.space3
                width: 560
                implicitHeight: ticket08UnconfiguredBody.implicitHeight + padding * 2

                ColumnLayout {
                    id: ticket08UnconfiguredBody

                    anchors.fill: parent
                    spacing: Theme.space2

                    Text {
                        text: "下载代理（从未配好）"
                        color: Theme.fgDefault
                        font.pixelSize: Theme.fontSizeSection
                        font.weight: Theme.fontWeightSemibold
                        font.contextFontMerging: true
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Theme.lineHeightSection
                    }
                    Switch {
                        text: "启用下载代理"
                        checked: false
                        enabled: false
                    }
                    Text {
                        Layout.fillWidth: true
                        text: "先填好代理地址与端口，才能启用。"
                        color: Theme.severeFg
                        font.pixelSize: Theme.fontSizeMeta
                        font.contextFontMerging: true
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Theme.lineHeightMeta
                        wrapMode: Text.Wrap
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space2
                        TextField {
                            Layout.fillWidth: true
                            placeholderText: "代理服务器地址"
                            font.family: Theme.fontFamilyMono
                            font.pixelSize: Theme.fontSizeMeta
                        }
                        TextField {
                            Layout.preferredWidth: 90
                            text: "99999"
                            font.family: Theme.fontFamilyMono
                            font.pixelSize: Theme.fontSizeMeta
                        }
                    }
                    Text {
                        Layout.fillWidth: true
                        text: "端口要是 1–65535 的数字，这次修改没有保存。"
                        color: Theme.severeFg
                        font.pixelSize: Theme.fontSizeMeta
                        font.contextFontMerging: true
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Theme.lineHeightMeta
                        wrapMode: Text.Wrap
                    }
                    RowLayout {
                        spacing: Theme.space2
                        Button { text: "测试连接"; enabled: false }
                        Text {
                            text: "尚未测试。配好后点「测试连接」验证代理。"
                            color: Theme.fgMuted
                            font.pixelSize: Theme.fontSizeMeta
                            font.contextFontMerging: true
                            lineHeightMode: Text.FixedHeight
                            lineHeight: Theme.lineHeightMeta
                        }
                    }
                }
            }
        }
    }

    // v0.3 票 09 的样张：行内暂停/恢复/取消三形——下载中（yt-dlp：速度 + 暂停 + 取消）、
    // 下载中（后端不支持：两钮灰掉）、已暂停（进度冻结 + 恢复主按钮 + 取消）。
    // 灰掉原因 tooltip 单独抓整窗（弹层挂在钮上，抓前把样张临时挪上屏）。
    Column {
        id: v03ticket09Demos
        x: -6800
        y: 60
        spacing: Theme.space3

        Strip {
            width: 900 + Theme.space4 * 2
            height: Theme.entryRowHeight * 3 + Theme.space3 * 2

            Column {
                x: Theme.space4
                y: Theme.space3
                spacing: 0

                EntryRow {
                    width: 900
                    downloadState: "downloading"
                    progress: 0.4
                    speedText: "1.2 MB/s"
                    pauseSupported: true
                    title: "Big Buck Bunny (4K)"
                    author: "Blender Foundation"
                    sizeText: "926 MB"
                    resolutionText: "2160p"
                    fpsText: "60fps"
                    backendName: "yt-dlp"
                    watermarkFree: true
                }
                EntryRow {
                    id: ticket09UnsupportedRow
                    width: 900
                    downloadState: "downloading"
                    progress: 0.4
                    speedText: "800 KB/s"
                    pauseSupported: false
                    title: "抖音作品（整批下载中）"
                    author: "抖音作者"
                    backendName: "douyin-downloader"
                    watermarkFree: true
                }
                EntryRow {
                    width: 900
                    downloadState: "paused"
                    progress: 0.42
                    pauseSupported: true
                    title: "已暂停的下载"
                    author: "作者"
                    sizeText: "158 MB"
                    resolutionText: "1080p"
                    backendName: "yt-dlp"
                    watermarkFree: true
                }
            }
        }
    }

    // v0.6 票 05：归档设置卡两态——默认（不分目录 + 默认预设）与自定义（按作者 + 作者前置）。
    // 真卡住 app 层（SettingsWindow.qml，依赖 AppSession），进不了只链 UI 模块的样张；
    // 用基础组件拼同款，整体组合由真窗口验收兜（票 08 连接卡同款先例）。
    component ArchiveCard: Card {
        property string presetLabel: "默认（平台 + 作者 + 标题）"
        property string pattern: "[{platform}] {author} - {title} [{id}]"
        property string ruleLabel: "不分目录"
        property string fullPreview: "[youtube] Rick Astley - Never Gonna Give You Up [dQw4w9WgXcQ]"
        property string sparsePreview: "[youtube] Sample Video [abc123]"

        width: 560
        implicitHeight: archiveBody.implicitHeight + padding * 2

        ColumnLayout {
            id: archiveBody

            anchors.fill: parent
            spacing: Theme.space2

            Text {
                text: "命名模板"
                color: Theme.fgDefault
                font.pixelSize: Theme.fontSizeSection
                font.weight: Theme.fontWeightSemibold
                font.contextFontMerging: true
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightSection
            }
            StripLabel {
                Layout.fillWidth: true
                text: "占位符：{title} 标题 · {author} 作者 · {platform} 平台 · {id} 内容ID · "
                      + "{date} 上传日期 · {resolution} 分辨率 · {collection} 合集 · {index} 合集内序号。"
                wrapMode: Text.Wrap
            }
            RowLayout {
                spacing: Theme.space2
                Text {
                    text: "预设"
                    color: Theme.fgDefault
                    font.pixelSize: Theme.fontSizeBody
                    font.contextFontMerging: true
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightBody
                }
                ComboBox { model: [presetLabel, "自定义"]; currentIndex: 0 }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.space2
                Text {
                    text: "模板"
                    color: Theme.fgDefault
                    font.pixelSize: Theme.fontSizeBody
                    font.contextFontMerging: true
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightBody
                }
                TextField {
                    Layout.fillWidth: true
                    text: pattern
                    font.family: Theme.fontFamilyMono
                    font.pixelSize: Theme.fontSizeMeta
                }
            }
            Text {
                text: "分目录"
                color: Theme.fgDefault
                font.pixelSize: Theme.fontSizeSection
                font.weight: Theme.fontWeightSemibold
                font.contextFontMerging: true
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightSection
                Layout.topMargin: Theme.space3
            }
            RowLayout {
                spacing: Theme.space2
                Text {
                    text: "规则"
                    color: Theme.fgDefault
                    font.pixelSize: Theme.fontSizeBody
                    font.contextFontMerging: true
                    lineHeightMode: Text.FixedHeight
                    lineHeight: Theme.lineHeightBody
                }
                ComboBox { model: [ruleLabel]; currentIndex: 0 }
            }
            Text {
                text: "样例预览"
                color: Theme.fgDefault
                font.pixelSize: Theme.fontSizeSection
                font.weight: Theme.fontWeightSemibold
                font.contextFontMerging: true
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightSection
                Layout.topMargin: Theme.space3
            }
            StripLabel {
                Layout.fillWidth: true
                text: "相对库根：D:\\Videos\\OctoGrab"
                wrapMode: Text.Wrap
            }
            StripLabel { text: "字段齐全" }
            Text {
                Layout.fillWidth: true
                text: fullPreview
                color: Theme.fgDefault
                font.family: Theme.fontFamilyMono
                font.pixelSize: Theme.fontSizeMeta
                font.contextFontMerging: true
                lineHeightMode: Text.FixedHeight
                lineHeight: Theme.lineHeightMeta
                wrapMode: Text.WrapAnywhere
            }
            StripLabel { text: "缺值" }
            Text {
                Layout.fillWidth: true
                text: sparsePreview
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

    Column {
        id: v06ticket05Demos
        x: -7400
        y: 60
        spacing: Theme.space3

        Strip {
            id: ticket05ArchiveDefaultStrip
            width: ticket05ArchiveDefaultCard.width + Theme.space4 * 2
            height: ticket05ArchiveDefaultCard.implicitHeight + Theme.space3 * 2

            ArchiveCard {
                id: ticket05ArchiveDefaultCard
                x: Theme.space4
                y: Theme.space3
            }
        }

        Strip {
            id: ticket05ArchiveCustomStrip
            width: ticket05ArchiveCustomCard.width + Theme.space4 * 2
            height: ticket05ArchiveCustomCard.implicitHeight + Theme.space3 * 2

            ArchiveCard {
                id: ticket05ArchiveCustomCard
                x: Theme.space4
                y: Theme.space3
                presetLabel: "作者前置"
                pattern: "{author} - {title} [{id}]"
                ruleLabel: "按作者"
                fullPreview: "Rick Astley\\Rick Astley - Never Gonna Give You Up [dQw4w9WgXcQ]"
                sparsePreview: "Sample Video [abc123]"
            }
        }

        // 窄窗态：480 卡宽窄于最小窗（720）右 pane 内容宽（约 496），验路径换行不溢出。
        Strip {
            id: ticket05ArchiveNarrowStrip
            width: ticket05ArchiveNarrowCard.width + Theme.space4 * 2
            height: ticket05ArchiveNarrowCard.implicitHeight + Theme.space3 * 2

            ArchiveCard {
                id: ticket05ArchiveNarrowCard
                x: Theme.space4
                y: Theme.space3
                width: 480
                presetLabel: "作者前置"
                pattern: "{author} - {title} [{id}]"
                ruleLabel: "按作者"
                fullPreview: "Rick Astley\\Rick Astley - Never Gonna Give You Up [dQw4w9WgXcQ]"
                sparsePreview: "Sample Video [abc123]"
            }
        }
    }

    // v0.6 票 07：合集封面网格。卡片契约用真 GridView + ListModel 铺（GridView 是 QtQuick
    // 原生类型，不依赖 AppSession）；视图切换钮 + 菜单照排序钮模式用基础组件拼，整体组合
    // 由真窗口验收兜。封面样图是内联 16:9 纯色 PNG（data URI），不新增资产；骨架态递空 source。
    readonly property url sampleCoverBlue: "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAACAAAAASCAIAAAC1qksFAAAAH0lEQVR4nGNwy9tCU8QwasGoBaMWjFowasGoBfSwAADrGSouduAkXQAAAABJRU5ErkJggg=="
    readonly property url sampleCoverGreen: "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAACAAAAASCAIAAAC1qksFAAAAH0lEQVR4nGNwm5ZCU8QwasGoBaMWjFowasGoBfSwAACjK9AfEI8W6gAAAABJRU5ErkJggg=="
    readonly property url sampleCoverPurple: "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAACAAAAASCAIAAAC1qksFAAAAH0lEQVR4nGNoilpFU8QwasGoBaMWjFowasGoBfSwAADFom2uDNGsFwAAAABJRU5ErkJggg=="

    function sampleCover(key) {
        if (key === "blue")
            return sampleCoverBlue
        if (key === "green")
            return sampleCoverGreen
        if (key === "purple")
            return sampleCoverPurple
        return ""
    }

    ListModel {
        id: gridSampleModel
        ListElement { title: "Never Gonna Give You Up"; count: 3; cover: "blue" }
        ListElement { title: "Rick Astley 合集"; count: 12; cover: "green" }
        ListElement { title: "频道日常"; count: 1; cover: "purple" }
        ListElement { title: "无封面合集"; count: 2; cover: "" }
        ListElement { title: "一个非常非常长的合集标题，单行放不下，必须按主题契约在卡片右缘省略"; count: 5; cover: "blue" }
        ListElement { title: "另一个骨架"; count: 4; cover: "" }
        ListElement { title: "短标题"; count: 8; cover: "green" }
        ListElement { title: "聚焦看我"; count: 6; cover: "purple" }
    }

    Column {
        id: v06ticket07Demos
        x: -8200
        y: 60
        spacing: Theme.space3

        // 四列两行：有封面 / 骨架 / 长标题省略 / 焦点环（抓前真聚焦第一张）。
        // 列数 = floor(宽 / cellWidth)，末列间隙也占位：四列要整 4×cellWidth，不减间隙。
        Strip {
            id: ticket07GridStrip
            width: 4 * (Theme.collectionCardWidth + Theme.collectionGridGap) + Theme.space4 * 2
            height: 2 * (Theme.collectionCardHeight + Theme.collectionGridGap) + Theme.space3 * 2

            GridView {
                id: ticket07Grid
                x: Theme.space4
                y: Theme.space3
                width: parent.width - Theme.space4 * 2
                height: parent.height - Theme.space3 * 2
                cellWidth: Theme.collectionCardWidth + Theme.collectionGridGap
                cellHeight: Theme.collectionCardHeight + Theme.collectionGridGap
                model: gridSampleModel
                interactive: false

                delegate: CollectionCard {
                    width: Theme.collectionCardWidth
                    title: model.title
                    count: model.count
                    coverSource: testCase.sampleCover(model.cover)
                }
            }
        }

        // 窄窗态：640 窗扣左右 space4 剩 608，两列不溢出不截断。
        Strip {
            id: ticket07GridNarrowStrip
            width: 608 + Theme.space4 * 2
            height: 2 * (Theme.collectionCardHeight + Theme.collectionGridGap) + Theme.space3 * 2

            GridView {
                x: Theme.space4
                y: Theme.space3
                width: 608
                height: parent.height - Theme.space3 * 2
                cellWidth: Theme.collectionCardWidth + Theme.collectionGridGap
                cellHeight: Theme.collectionCardHeight + Theme.collectionGridGap
                model: gridSampleModel
                interactive: false

                delegate: CollectionCard {
                    width: Theme.collectionCardWidth
                    title: model.title
                    count: model.count
                    coverSource: testCase.sampleCover(model.cover)
                }
            }
        }

    }

    // 视图切换钮 + 菜单（照排序钮模式）：弹层挂 Overlay，单独抓整窗。宿主平时离屏，
    // 抓前挪上屏（照 v0.3 票 09 先例），不然弹层被夹到窗角看不出就地展开的形状。
    Strip {
        id: ticket07ViewMenuHost
        x: -8600
        y: 60
        width: 200
        height: Theme.controlHeight + Theme.space3 * 2

        IconButton {
            id: ticket07ViewButton
            x: Theme.space4
            y: Theme.space3
            glyph: Theme.iconGrid
            text: "视图"
            hint: text
            onClicked: ticket07ViewMenu.open()

            Menu {
                id: ticket07ViewMenu
                x: 0
                y: ticket07ViewButton.height + Theme.space1
                MenuItem { text: "列表"; checkable: true; checked: true }
                MenuItem { text: "封面网格"; checkable: true }
            }
        }
    }

    Column {
        id: ticket02Demos
        x: -5000
        y: 60
        spacing: Theme.space3

        // 设置窗外壳（v0.2 票 02）：左栏七类导航（v0.6 票 05 起）+ 右 pane 顶行。真窗住 app 层
        //（SettingsWindow.qml，依赖 AppSession），进不了只链 UI 模块的样张；外壳用基础组件
        // 拼，整体组合由真窗口验收兜（票 01 同款先例）。
        Rectangle {
            width: settingsChrome.implicitWidth + Theme.space4 * 2
            height: settingsChrome.implicitHeight + Theme.space3 * 2
            color: Theme.canvasDefault
            border.width: Theme.borderWidth
            border.color: Theme.borderMuted
            radius: Theme.radiusSm

            RowLayout {
                id: settingsChrome

                anchors.centerIn: parent
                spacing: 0

                Rectangle {
                    Layout.preferredWidth: 176
                    // Rectangle 没有隐式高，RowLayout 的高度账要自己报：nav 列高 + 上下边距。
                    Layout.preferredHeight: settingsNavColumn.implicitHeight + Theme.space2 * 2
                    color: Theme.canvasSubtle

                    Rectangle {
                        anchors.top: parent.top
                        anchors.bottom: parent.bottom
                        anchors.right: parent.right
                        width: Theme.borderWidth
                        color: Theme.borderDefault
                    }

                    ColumnLayout {
                        id: settingsNavColumn

                        anchors.fill: parent
                        anchors.margins: Theme.space2
                        spacing: Theme.space1

                        NavItem { Layout.fillWidth: true; text: "常规"; checked: true }
                        NavItem { Layout.fillWidth: true; text: "归档" }
                        NavItem { Layout.fillWidth: true; text: "连接" }
                        NavItem { Layout.fillWidth: true; text: "yt-dlp" }
                        NavItem { Layout.fillWidth: true; text: "抖音" }
                        NavItem { Layout.fillWidth: true; text: "微信视频号" }
                        NavItem { Layout.fillWidth: true; text: "dtk" }
                    }
                }

                ColumnLayout {
                    Layout.preferredWidth: 460
                    Layout.margins: Theme.space5
                    Layout.alignment: Qt.AlignTop
                    spacing: Theme.space3

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.space3

                        Text {
                            text: "常规"
                            color: Theme.fgDefault
                            font.pixelSize: Theme.fontSizePageTitle
                            font.weight: Theme.fontWeightSemibold
                            font.contextFontMerging: true
                            lineHeightMode: Text.FixedHeight
                            lineHeight: Theme.lineHeightPageTitle
                        }

                        Item {
                            Layout.fillWidth: true
                        }

                        Button {
                            text: "检查后端更新"
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        text: "库目录是媒体库唯一的事实来源：条目按统一命名存放在这里，旁边一个同主名的元数据文件。"
                        color: Theme.fgMuted
                        font.pixelSize: Theme.fontSizeMeta
                        font.weight: Theme.fontWeightRegular
                        font.contextFontMerging: true
                        lineHeightMode: Text.FixedHeight
                        lineHeight: Theme.lineHeightMeta
                        wrapMode: Text.Wrap
                    }
                }
            }
        }
    }

    ListModel {
        id: tierModel
        ListElement { text: "1080p · 245 MB" }
        ListElement { text: "720p · 118 MB" }
        ListElement { text: "480p · 62 MB" }
        ListElement { text: "360p · 31 MB" }
    }

    // 控件名 → 五个状态格。名字就是文件名前缀。
    readonly property var matrix: [
        { name: "button-primary", cells: [bpRest, bpHover, bpActive, bpFocus, bpDisabled] },
        { name: "button-default", cells: [bdRest, bdHover, bdActive, bdFocus, bdDisabled] },
        { name: "button-ghost", cells: [bgRest, bgHover, bgActive, bgFocus, bgDisabled] },
        { name: "button-danger", cells: [bxRest, bxHover, bxActive, bxFocus, bxDisabled] },
        { name: "textfield", cells: [tfRest, tfHover, tfActive, tfFocus, tfDisabled] },
        { name: "combobox", cells: [cbRest, cbHover, cbActive, cbFocus, cbDisabled] },
        { name: "checkbox", cells: [ckRest, ckHover, ckActive, ckFocus, ckDisabled] },
        { name: "checkbox-partial", cells: [ckPartial] },
        { name: "menuitem", cells: [miRest, miHover, miActive, miFocus, miDisabled, miChecked] },
        { name: "progressbar", cells: [pbRest, pbHover, pbActive, pbFocus, pbDisabled] },
        { name: "scrollbar", cells: [sbRest, sbHover, sbActive, sbInPane] }
    ]
    readonly property var stateNames: ["rest", "hover", "active", "focus", "disabled", "extra"]

    function test_gallery() {
        var schemes = [{ name: "light", value: Qt.ColorScheme.Light }, { name: "dark", value: Qt.ColorScheme.Dark }]

        for (var s = 0; s < schemes.length; ++s) {
            Qt.styleHints.colorScheme = schemes[s].value
            wait(500)
            console.log("GALLERY 主题", schemes[s].name, "| Theme.dark =", Theme.dark,
                        "| UI 字体", Theme.fontFamilyUi, "实际匹配", fontProbe.fontInfo.family,
                        "| 图标字体", Theme.fontFamilyIcon)

            for (var m = 0; m < matrix.length; ++m) {
                var entry = matrix[m]
                for (var c = 0; c < entry.cells.length; ++c) {
                    var control = entry.cells[c]
                    var state = stateNames[c]

                    if (state === "focus" && control.forceActiveFocus)
                        control.forceActiveFocus(Qt.TabFocusReason)
                    // hovered 只读，只能真把鼠标移过去；其余格先把鼠标挪到停泊处。
                    if (state === "hover")
                        mouseMove(control, control.width / 2, control.height / 2)
                    else
                        mouseMove(mousePark, 4, 4)
                    wait(450)
                    // 后台会话或窗口没在前台时鼠标事件送不达，而 grabToImage 离屏渲染照样出图，
                    // hover 那一列会静默变成 rest 态的假图。送不达就明说作废，别让它冒充证据。
                    if (state === "hover" && !control.hovered)
                        console.log("GALLERY 警告 hover 未送达：" + entry.name + "，本列作废，别拿它对照 ui.md")

                    // 抓格子而不是控件：格子上有主题底色。
                    grabItem(control.parent, entry.name + "-" + state + "-" + schemes[s].name + ".png")
                }
            }

            popupCombo.popup.open()
            wait(700)
            grabItem(testCase.Window.window.contentItem, "combobox-popup-" + schemes[s].name + ".png")
            popupCombo.popup.close()
            wait(300)

            menuDemo.open()
            wait(700)
            grabItem(testCase.Window.window.contentItem, "menu-popup-" + schemes[s].name + ".png")
            menuDemo.close()
            wait(300)

            // 票 03 的新控件：焦点环那枚先真聚焦，再整列抓；对话框要连模态遮罩一起抓整窗。
            ibFocusDemo.forceActiveFocus(Qt.TabFocusReason)
            wait(300)
            grabItem(ticket03Demos, "ticket03-controls-" + schemes[s].name + ".png")

            grabItem(ticket04Demos, "ticket04-controls-" + schemes[s].name + ".png")
            grabItem(rowColumnDemos, "entryrow-columns-" + schemes[s].name + ".png")

            // 票 05：行上的勾选框与已处理标记，加批量操作条的三态。
            grabItem(ticket05Demos, "ticket05-batch-" + schemes[s].name + ".png")

            // 票 06：档位下拉的两种上下文与微信卡上那一行；灰态与原因要在弹出层里才看得见，
            // 所以弹出层单独抓一张整窗（它挂在 Overlay 上，不是这一列的子项）。
            grabItem(ticket06Demos, "ticket06-tiers-" + schemes[s].name + ".png")

            tierPopupTypeDemo.popup.open()
            wait(700)
            grabItem(testCase.Window.window.contentItem,
                     "ticket06-popup-type-" + schemes[s].name + ".png")
            tierPopupTypeDemo.popup.close()
            wait(300)

            tierPopupDemo.popup.open()
            wait(700)
            grabItem(testCase.Window.window.contentItem,
                     "ticket06-popup-quality-" + schemes[s].name + ".png")
            tierPopupDemo.popup.close()
            wait(300)

            grabItem(ticket07Demos, "ticket07-cards-" + schemes[s].name + ".png")
            grabItem(ticket08Demos, "ticket08-proxy-" + schemes[s].name + ".png")

            // 票 19：聚焦那枚先真聚焦，再整列抓；ToolTip 与保存位置菜单弹出层单独抓整窗。
            pathFocusDemo.forceActiveFocus(Qt.TabFocusReason)
            wait(300)
            grabItem(ticket19Demos, "ticket19-path-" + schemes[s].name + ".png")

            toolTipDemo.open()
            wait(500)
            grabItem(testCase.Window.window.contentItem, "ticket19-tooltip-" + schemes[s].name + ".png")
            toolTipDemo.close()
            wait(300)

            pathRestDemo.menu.open()
            wait(500)
            grabItem(testCase.Window.window.contentItem, "ticket19-menu-" + schemes[s].name + ".png")
            pathRestDemo.menu.close()
            wait(300)

            // 票 22：格式下拉三态与转换行整列；子菜单弹出层单独抓整窗
            //（父 Menu 开着、子 Menu 也开着，两级一起才看得出形状）。
            grabItem(ticket22Demos, "ticket22-controls-" + schemes[s].name + ".png")

            formatRestDemo.menu.open()
            wait(500)
            formatRestDemo.menu.itemAt(0).subMenu.open()
            wait(500)
            grabItem(testCase.Window.window.contentItem, "ticket22-menu-" + schemes[s].name + ".png")
            formatRestDemo.menu.itemAt(0).subMenu.close()
            formatRestDemo.menu.close()
            wait(300)

            // 票 23：dtk 卡两种形态与全灰档位列；全灰下拉弹出层单独抓整窗。
            grabItem(ticket23Demos, "ticket23-dtk-" + schemes[s].name + ".png")

            dtkTierPopupDemo.popup.open()
            wait(700)
            grabItem(testCase.Window.window.contentItem,
                     "ticket23-tier-popup-" + schemes[s].name + ".png")
            dtkTierPopupDemo.popup.close()
            wait(300)

            // v0.2 票 01：工具条左段新形状（粘贴按钮 + 智能模式灯泡 Switch）两态。
            grabItem(ticket01Demos, "ticket01-paste-entry-" + schemes[s].name + ".png")

            // 2026-12-13 定案：工具条三颗统一宽（短值吃统一宽、箭头钉盒内右缘）。
            grabItem(toolbarWidthDemos, "toolbar-uniform-width-" + schemes[s].name + ".png")

            // v0.2 票 02：设置窗外壳（左栏七类导航 + 右 pane 顶行）。
            grabItem(ticket02Demos, "ticket02-settings-window-" + schemes[s].name + ".png")

            // v0.3 票 01：帧率列与播放叠层三行混排。
            grabItem(v03ticket01Demos, "v03ticket01-list-info-" + schemes[s].name + ".png")

            // v0.3 票 03：Smart Mode 开关开 / 关 / 禁用三态。
            grabItem(v03ticket03Demos, "v03ticket03-smart-mode-" + schemes[s].name + ".png")

            // v0.3 票 04：增强档位列（单条待挑形状）与撑宽弹层整窗。
            grabItem(v03ticket04Demos, "v03ticket04-tier-details-" + schemes[s].name + ".png")
            ticket04TierPopupDemo.popup.open()
            wait(700)
            grabItem(testCase.Window.window.contentItem,
                     "v03ticket04-tier-popup-" + schemes[s].name + ".png")
            ticket04TierPopupDemo.popup.close()
            wait(300)

            // v0.3 票 05：字幕下拉两形（工具条内联 + 设置卡形状）与多选弹层整窗。
            grabItem(v03ticket05Demos, "v03ticket05-subtitles-" + schemes[s].name + ".png")
            ticket05SubtitlePopupDemo.popup.open()
            wait(700)
            grabItem(testCase.Window.window.contentItem,
                     "v03ticket05-subtitle-popup-" + schemes[s].name + ".png")
            ticket05SubtitlePopupDemo.popup.close()
            wait(300)

            // v0.3 票 06：音频格式下拉两态与单级菜单弹出层整窗。
            grabItem(v03ticket06Demos, "v03ticket06-audio-formats-" + schemes[s].name + ".png")
            ticket06AudioRestDemo.menu.open()
            wait(500)
            grabItem(testCase.Window.window.contentItem,
                     "v03ticket06-audio-menu-" + schemes[s].name + ".png")
            ticket06AudioRestDemo.menu.close()
            wait(300)

            // v0.3 票 08：连接卡两态（已配好启用 / 从未配好灰 Switch + 红字）。
            grabItem(ticket08ConfiguredStrip, "v03ticket08-connection-configured-" + schemes[s].name + ".png")
            grabItem(ticket08UnconfiguredStrip, "v03ticket08-connection-unconfigured-" + schemes[s].name + ".png")

            // v0.6 票 05：归档设置卡两态（默认平铺 / 按作者 + 作者前置）+ 窄窗态。
            grabItem(ticket05ArchiveDefaultStrip, "v06ticket05-archive-default-" + schemes[s].name + ".png")
            grabItem(ticket05ArchiveCustomStrip, "v06ticket05-archive-custom-" + schemes[s].name + ".png")
            grabItem(ticket05ArchiveNarrowStrip, "v06ticket05-archive-narrow-" + schemes[s].name + ".png")

            // v0.6 票 07：封面网格卡片契约（有封面 / 骨架 / 长标题 / 焦点环）+ 窄窗两列；
            // 视图切换菜单弹出层单独抓整窗（挂 Overlay，宿主挪上屏才看得出就地展开）。
            wait(300)
            ticket07Grid.itemAtIndex(0).forceActiveFocus(Qt.TabFocusReason)
            // 焦点环上屏要等一帧场景图同步：活渲染线程下 grabToImage 抓的是当前节点树。
            wait(150)
            grabItem(ticket07GridStrip, "v06ticket07-grid-" + schemes[s].name + ".png")
            grabItem(ticket07GridNarrowStrip, "v06ticket07-grid-narrow-" + schemes[s].name + ".png")
            ticket07ViewMenuHost.x = Theme.space4
            ticket07ViewMenuHost.y = 300
            ticket07ViewMenu.open()
            wait(500)
            grabItem(testCase.Window.window.contentItem,
                     "v06ticket07-view-menu-" + schemes[s].name + ".png")
            ticket07ViewMenu.close()
            wait(300)
            ticket07ViewMenuHost.x = -8600
            ticket07ViewMenuHost.y = 60

            // v0.3 票 09：行内暂停/恢复/取消三形整列 + 灰掉原因 tooltip 整窗
            //（弹层挂在钮上，样张临时挪上屏才抓得到，抓完挪回离屏区）。
            grabItem(v03ticket09Demos, "v03ticket09-pause-rows-" + schemes[s].name + ".png")
            v03ticket09Demos.x = Theme.space4
            v03ticket09Demos.y = 300
            ticket09UnsupportedRow.pauseButton.hintTooltip.open()
            wait(500)
            grabItem(testCase.Window.window.contentItem,
                     "v03ticket09-pause-gray-tooltip-" + schemes[s].name + ".png")
            ticket09UnsupportedRow.pauseButton.hintTooltip.close()
            wait(300)
            v03ticket09Demos.x = -6800
            v03ticket09Demos.y = 60

            startProxyDialogDemo.open()
            wait(500)
            grabItem(testCase.Window.window.contentItem,
                     "ticket08-dialog-" + schemes[s].name + ".png")
            startProxyDialogDemo.close()
            wait(300)

            dialogDemo.open()
            wait(500)
            grabItem(testCase.Window.window.contentItem, "ticket03-dialog-" + schemes[s].name + ".png")
            dialogDemo.close()
            wait(300)

            grabItem(page, "page-" + schemes[s].name + ".png")
        }

        Qt.styleHints.colorScheme = Qt.ColorScheme.Unknown

        // 每张图都必须真存盘：存盘失败会让样张变成"跑过但什么都没留下"的假绿。
        var expected = 84  // 每主题四十二张：combobox 弹出层、菜单弹出层、整页、
                           // 票 03 控件列、票 03 对话框、票 04 控件列、票 05 批量列、
                           // 票 06 档位列、票 06 类型弹出层、票 06 档位弹出层、票 07 状态卡、
                           // 票 08 芯片与状态卡列、票 08 确认对话框、票 19 路径列、票 19 提示弹出层、
                           // 票 19 保存位置菜单弹出层、列位对齐样张、票 22 格式控件列、票 22 子菜单弹出层、
                           // 票 23 dtk 卡列、票 23 全灰档位弹出层、v0.2 票 01 粘贴入口列、
                           // v0.2 票 02 设置窗外壳、v0.3 票 01 帧率列与播放叠层、
                           // v0.3 票 03 Smart Mode 开关三态、v0.3 票 04 增强档位列与撑宽弹层、
                           // v0.3 票 05 字幕下拉两形与多选弹层、v0.3 票 06 音频格式两态与单级菜单、
                           // v0.3 票 08 连接卡两态、v0.3 票 09 暂停三形与灰掉原因 tooltip、
                           // 2026-12-13 工具条三颗统一宽、v0.6 票 05 归档设置卡两态与窄窗态、
                           // v0.6 票 07 封面网格卡片列与窄窗两列、视图切换菜单弹出层
        for (var e = 0; e < matrix.length; ++e)
            expected += matrix[e].cells.length * 2
        compare(savedCount, expected)
    }

    property int savedCount: 0

    function grabItem(item, fileName) {
        var saved = false
        item.grabToImage(function (result) {
            saved = result.saveToFile(fileName)
        })
        tryVerify(function () { return saved }, 5000, "存图失败：" + fileName)
        savedCount += 1
    }

    Text { id: fontProbe; visible: false; text: "Aa"; font.family: Theme.fontFamilyUi; font.pixelSize: Theme.fontSizeBody }
}
