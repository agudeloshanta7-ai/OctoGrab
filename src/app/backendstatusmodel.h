#pragma once

#include <optional>

#include <QAbstractListModel>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariant>

#include <core/backendid.h>
#include <core/douyinenvironment.h>
#include <core/provisioning.h>
#include <core/wechatadapter.h>

namespace octograb {

// 微信后端多出来的那一层：代理在不在跑（票 08）。
// 供给说的是"可执行文件装没装好"，代理说的是"现在能不能去微信里点下载"，
// 两件事同时为真才算这条路能用，所以卡上各占一处。
struct WeChatProxyStatus {
    ProxyState state = ProxyState::Stopped;
    // 适配器翻译好的那句话：运行时是给用户的下一步，失败时是原因。
    QString detail;
    bool ownsProcess = false;
};

// dtk 卡多出来的那一层（票 23，ADR-0015）：自托管服务的地址 / key / 测试连接结论。
// dtk 不托管供给（不安装不启动），卡上只有配置与「测试连接」，没有下载/更新按钮。
struct DtkCardStatus {
    QString address;
    QString apiKey;
    // untested / testing / ok / failed。测试连接是一次性动作，结论留在卡上。
    QString testKey = QStringLiteral("untested");
    // 一句可直接显示的话：连通+版本 / 失败原因 / 未测试时的引导。
    QString testDetail;
    // ok 时服务端自报的版本（填版本行）。
    QString version;
};

// 代理状态 → 界面用的 key、文案与配色档。
// 工具条上那颗常驻芯片与设置窗的状态卡共用这一份：两边各写一张表，
// 迟早会一个说"运行中"、另一个说"代理已启动"。
struct ProxyText {
    QString key;    // stopped / starting / running / failed
    QString label;
    QString tone;   // success / severe / accent / danger
};
ProxyText proxyTextFor(ProxyState state);

// 设置窗一张状态卡上会出现的全部内容。
//
// 三个后端的版本与可用性来自完全不同的地方：yt-dlp 与微信后端是托管副本，版本来自安装清单；
// douyin-downloader 是用户自备，版本从上游的 pyproject.toml 读，可用性是环境检测的结论。
// 这张结构体把三份输入压成界面能直接显示的形状，于是 QML 里不必再分支判断"这是哪一种后端"。
struct BackendCard {
    BackendId backend = BackendId::YtDlp;
    QString backendName;
    // 通用后端 / 专用后端是 GLOSSARY.md 的词汇；代理后端取自 ADR-0002 的代理模式，
    // 不是我自己发明的第四种分类。
    QString kindLabel;
    QString versionText;
    // 下面这两组 key 是给 QML 挑颜色与挑按钮用的：界面认 key，不认中文文案，
    // 改文案不会改坏配色。
    QString stateKey;   // ready / missing / checking / downloading / installing / update / failed
    QString stateLabel;
    QString stateTone;  // success / severe / muted / accent
    QString detailText;
    // 这句 detail 是"出过事"的话（托管副本下载失败之类），要用 severe 色而不是 fg.muted。
    // 单独一个布尔而不是从 stateTone 推：生效副本可用、托管副本下载失败时，
    // 芯片说的是"可用"（success），而那句话仍然得是警告色——两件事同时为真。
    bool detailIsWarning = false;
    // 实际生效的那个路径。托管副本与用户覆盖可能不是同一个，卡上显示的是"现在会用它"。
    QString pathText;
    QString loginKey;   // ok / missing / broken / unknown / none
    QString loginLabel;
    // 微信后端的代理这一层。别的后端没有，proxyKey 为 "none" 时整段不显示
    //（与登录态那一行同一个处理）。默认值就是 "none"：只有微信那张卡会去改它，
    // 靠每个建造函数各写一遍"我没有代理"迟早会漏一个。
    QString proxyKey = QStringLiteral("none");   // none / stopped / starting / running / failed
    QString proxyLabel;
    QString proxyTone;  // success / severe / accent / danger
    bool canStartProxy = false;
    bool canStopProxy = false;
    // dtk 卡的配置段（票 23）。configKey 为 "none" 时整段不显示（另外三个后端没有可编辑的
    // 服务地址/key）；"dtk" 时显示地址 + API key + 测试连接。与登录态/代理那几行同一个处理。
    QString configKey = QStringLiteral("none");
    QString addressText;
    QString apiKeyText;
    QString testLabel;
    QString testTone;   // success / danger / accent / muted
    bool canTest = false;
    // 这个后端为什么没有档位可选（票 06）。只有微信后端有话说：它的质量由人在微信客户端里选，
    // OctoGrab 既不提供也不假装提供（spec 故事 14）。空串 = 整行不出现，
    // 另外两个后端的档位就在工具条上，写一句"这里没有"是假话。
    QString tierHint;
    // 这个后端接到的链接会怎么走（票 17，ADR-0010）。只有 douyin-downloader 有话说：抖音链接
    // 直投它，作者主页链接会弹一次浏览器窗口——那是应用外的可见事件，值得一句预告而不是事后
    // 解释。空串 = 整行不出现：另外两个后端的解析下载没有需要预告的分岔。
    QString routeHint;
    // douyin 的逐项环境检测。别的后端没有这一层，列表为空时整段不显示。
    QVariantList checks;
    QStringList setupCommands;
    int percent = -1;
    bool canInstall = false;
    bool canUpdate = false;
    bool canLogin = false;
    bool canBrowse = false;
    bool canRecheck = false;
    // 下载/解包/探针在飞：按钮一律禁掉，文字换成进行时（ui.md：单点操作用按钮内联 loading）。
    bool busy = false;

    // 模型靠它决定哪一行真的变了。逐字段写一遍等于每次加字段都要记得改比较，
    // 忘了就是一条永远不发 dataChanged 的死卡。
    bool operator==(const BackendCard &) const = default;
};

// 几份输入 → 四张卡（票 23 起含 dtk）。纯函数：版本从哪来、什么时候说"可用"、哪个按钮该亮，
// 这些规则都能在没有界面的测试里断言（所以"那个文件在不在"由调用方查好了递进来，
// 函数自己不碰文件系统）。
//
// ytdlpPath 是**实际生效**的那个（设置项 / 环境变量 / 托管副本 / PATH 里挑出来的），
// ytdlpVersion 是问它 --version 问回来的。三者都可能为空，空了就整段省略，不显示"未知"。
//
// wechatProxy 只影响第三张卡，给个默认值是为了让"这一层跟它无关"的调用点不必写它。
// dtk 只影响第四张卡（票 23），同一个理由给默认值。
QList<BackendCard> buildBackendCards(const QList<BackendSupply> &supplies,
                                     const DouyinEnvironment &douyin,
                                     const QString &ytdlpPath,
                                     const QString &ytdlpVersion,
                                     bool ytdlpAvailable,
                                     const WeChatProxyStatus &wechatProxy = {},
                                     const DtkCardStatus &dtk = {});

// 四张卡的数据源。行序固定，与 buildBackendCards 返回的顺序一致。
class BackendStatusModel : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Role {
        BackendIdRole = Qt::UserRole + 1,
        BackendNameRole,
        KindLabelRole,
        VersionTextRole,
        StateKeyRole,
        StateLabelRole,
        StateToneRole,
        DetailTextRole,
        DetailWarningRole,
        PathTextRole,
        LoginKeyRole,
        LoginLabelRole,
        ProxyKeyRole,
        ProxyLabelRole,
        ProxyToneRole,
        CanStartProxyRole,
        CanStopProxyRole,
        ConfigKeyRole,
        AddressTextRole,
        ApiKeyTextRole,
        TestLabelRole,
        TestToneRole,
        CanTestRole,
        TierHintRole,
        RouteHintRole,
        ChecksRole,
        SetupCommandsRole,
        PercentRole,
        CanInstallRole,
        CanUpdateRole,
        CanLoginRole,
        CanBrowseRole,
        CanRecheckRole,
        BusyRole,
    };

    explicit BackendStatusModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    // 逐行比对再发 dataChanged：下载进度每来一次就重发整个模型的话，
    // 卡上的按钮会闪、焦点会丢。
    void sync(const QList<BackendCard> &cards);

    // 界面递上来的行号认后端。回调里一律用 BackendId，不用行号——
    // 行号会随卡片增减而指错人，后端 id 不会。
    std::optional<BackendId> backendAt(int row) const;

private:
    QList<BackendCard> m_cards;
};

} // namespace octograb
