import QtQuick
import QtQuick.Layouts

// 批量勾选后的全选、反选与操作条（ui.md 组件归属表：票 05 建，14 扩展反选，15 扩展计数）。
//
// 它出现的位置在分类 tabs 与列表之间：这一条说的是「下面这批里你勾了哪些」，
// 所以跟着列表走，不挂在工具条上——工具条那三个（类型 / 档位 / 保存位置）是全局参数，
// 一次批量与一次单条下载共用。
//
// 没有可勾的行时整条不出现（一行可勾的都没有 = 整个列表都是库条目）：
// 一条永远点不动的操作条只是在占地方。
Item {
    id: bar

    // 全选那颗框的三态由外面给：可见行里全勾了 / 勾了一部分 / 一个都没勾。
    property bool allSelected: false
    property bool someSelected: false
    property int selectedCount: 0
    property bool grouped: false
    property int directCount: 0
    // 「本次 N 条」的 N：全部可勾的行数，与 selectedCount 同域（都不限可见），
    // 所以过滤态下 M 可以等于或小于 N，永远不会大于（票 15，ui.md 批量节）。
    property int batchCount: 0

    signal selectAllToggled(bool selected)
    signal invertClicked()
    signal downloadClicked()

    implicitHeight: Theme.controlHeight + Theme.space2 * 2

    // 底与列表同色，只在下沿画一条边框：这一条是列表的头，不是第二条工具条。
    Rectangle {
        anchors.fill: parent
        color: Theme.canvasDefault
    }

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: Theme.borderWidth
        color: Theme.borderDefault
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.space2
        anchors.rightMargin: Theme.space4
        spacing: Theme.space2

        CheckBox {
            id: selectAllBox

            text: qsTr("全选")
            // 三态由外面算回来，控件自己不许翻：点它的含义是「可见的都勾上 / 都取消」，
            // 半选时点一下该是全选，不是回到未选。checkable 为假就是为此——
            // 可勾的控件被点一下会自己改 checkState，那次赋值会把这条绑定打断。
            checkable: false
            checkState: bar.allSelected ? Qt.Checked
                                         : bar.someSelected ? Qt.PartiallyChecked : Qt.Unchecked
            onClicked: bar.selectAllToggled(!bar.allSelected)
        }

        // 反选（票 14，ui.md 批量节）：作用域与全选同一个——当前可见的可勾行。
        // 整条操作条已经由「有可勾的可见行」门控，所以这颗按钮不需要自己的禁用条件。
        Button {
            role: Button.Ghost
            text: qsTr("反选")
            onClicked: bar.invertClicked()
        }

        Text {
            objectName: "selectionSummary"
            Layout.fillWidth: true
            // 0 也照实说：那时「下载所选」是灰的，「已选 0 条」就是它灰着的原因。
            // 前面那个数是这一批有多大——批次可能几百行，屏幕上只看得到开头几行，
            // 而滚动只把视图带到批次首行，说不出"总共有多少条"（票 15）。
            text: !bar.grouped ? qsTr("本次 %1 条 · 已选 %2 条").arg(bar.batchCount).arg(bar.selectedCount)
                  : qsTr("预计入队 %1 条").arg(bar.selectedCount - bar.directCount)
                    + (bar.directCount ? qsTr(" · 直投 %1 个任务（视频数量未知）").arg(bar.directCount) : "")
            wrapMode: Text.Wrap
            color: Theme.fgMuted
            font.pixelSize: Theme.fontSizeMeta
            font.weight: Theme.fontWeightRegular
            font.contextFontMerging: true
            // 条数是数字列，等宽字形才不会每勾一条整行就晃一下。
            font.features: Theme.fontFeaturesTabular
            verticalAlignment: Text.AlignVCenter
            lineHeightMode: Text.FixedHeight
            lineHeight: Theme.lineHeightMeta
        }

        Button {
            objectName: "downloadSelected"
            role: Button.Primary
            text: qsTr("下载所选")
            enabled: bar.selectedCount > 0
            onClicked: bar.downloadClicked()
        }
    }
}
