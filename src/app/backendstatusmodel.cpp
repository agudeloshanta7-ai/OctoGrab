#include "backendstatusmodel.h"

#include <QVariantMap>

#include <core/platform.h>

namespace octograb {

namespace {

// 状态 key → 界面上的文案与配色档。tone 是 ui.md 状态色那一节的语义名，
// QML 侧按它挑 Theme 里的颜色，不认中文文案。
struct StateText {
    QString key;
    QString label;
    QString tone;
};

const StateText kStateReady{QStringLiteral("ready"), QStringLiteral("可用"),
                            QStringLiteral("success")};
const StateText kStateMissing{QStringLiteral("missing"), QStringLiteral("未安装"),
                              QStringLiteral("severe")};
const StateText kStateChecking{QStringLiteral("checking"), QStringLiteral("检查中…"),
                               QStringLiteral("muted")};
const StateText kStateDownloading{QStringLiteral("downloading"), QStringLiteral("下载中"),
                                  QStringLiteral("accent")};
const StateText kStateInstalling{QStringLiteral("installing"), QStringLiteral("安装中…"),
                                 QStringLiteral("accent")};
const StateText kStateFailed{QStringLiteral("failed"), QStringLiteral("不可用"),
                             QStringLiteral("danger")};

StateText stateForSupply(const BackendSupply &supply)
{
    switch (supply.state) {
    case SupplyState::NotInstalled:
        return kStateMissing;
    case SupplyState::Checking:
        return kStateChecking;
    case SupplyState::Downloading:
        return kStateDownloading;
    case SupplyState::Installing:
        return kStateInstalling;
    case SupplyState::UpdateAvailable:
        // 新版本号写进标签里：卡上另起一行说"最新 x.y.z"会和版本行抢位置，
        // 而"有更新"这件事不说清是哪一版，用户没法判断值不值得点。
        return StateText{QStringLiteral("update"),
                         supply.latestVersion.isEmpty()
                             ? QStringLiteral("有新版本")
                             : QStringLiteral("有新版本 %1").arg(supply.latestVersion),
                         QStringLiteral("accent")};
    case SupplyState::Failed:
        return kStateFailed;
    case SupplyState::Ready:
        return kStateReady;
    }
    return kStateMissing;
}

bool isBusyState(const QString &key)
{
    return key == kStateChecking.key || key == kStateDownloading.key
           || key == kStateInstalling.key;
}


QString checkStateKey(CheckState state)
{
    switch (state) {
    case CheckState::Ok:
        return QStringLiteral("ok");
    case CheckState::Missing:
        return QStringLiteral("missing");
    case CheckState::Broken:
        return QStringLiteral("broken");
    case CheckState::Unknown:
        break;
    }
    return QStringLiteral("unknown");
}

QVariantList checksToVariantList(const QList<EnvironmentCheck> &checks)
{
    QVariantList list;
    list.reserve(checks.size());
    for (const EnvironmentCheck &check : checks) {
        // 登录态在卡上有自己的一行（带「登录 / 刷新 cookie」按钮），
        // 逐项列表里再摆一条同样的结论只是重复。
        if (check.key == checks::kLogin)
            continue;
        QVariantMap map;
        map.insert(QStringLiteral("key"), check.key);
        map.insert(QStringLiteral("item"), check.item);
        map.insert(QStringLiteral("state"), checkStateKey(check.state));
        map.insert(QStringLiteral("detail"), check.detail);
        list.append(map);
    }
    return list;
}

const BackendSupply *supplyFor(const QList<BackendSupply> &supplies, BackendId backend)
{
    for (const BackendSupply &supply : supplies) {
        if (supply.backend == backend)
            return &supply;
    }
    return nullptr;
}

const EnvironmentCheck *checkFor(const DouyinEnvironment &douyin, const QString &key)
{
    for (const EnvironmentCheck &check : douyin.checks) {
        if (check.key == key)
            return &check;
    }
    return nullptr;
}

BackendCard makeYtDlpCard(const QList<BackendSupply> &supplies,
                          const QString &path,
                          const QString &version,
                          bool available)
{
    BackendCard card;
    card.backend = BackendId::YtDlp;
    card.backendName = backendName(BackendId::YtDlp);
    card.kindLabel = QStringLiteral("通用后端");
    card.pathText = path;
    // 登录态：v0.1 不给 yt-dlp 存 cookie，所以这一整行不显示（key = none）。
    // 抖音解析要 cookie 而拿不到这件事，由失败原因那一句如实说，不在卡上装作有个开关。
    card.loginKey = QStringLiteral("none");

    const BackendSupply *supply = supplyFor(supplies, BackendId::YtDlp);
    const bool managedInUse = supply && !supply->executablePath.isEmpty()
                              && supply->executablePath == path;

    if (managedInUse) {
        const StateText state = stateForSupply(*supply);
        // 更新失败不等于后端死了：managedInUse 意味着磁盘上那份正在被用，
        // 芯片说"可用"、失败句转警告——与非托管分支同一个原则（票 11）。
        const bool failedButUsable = supply->state == SupplyState::Failed;
        if (failedButUsable) {
            card.stateKey = kStateReady.key;
            card.stateLabel = kStateReady.label;
            card.stateTone = kStateReady.tone;
            card.detailIsWarning = true;
        } else {
            card.stateKey = state.key;
            card.stateLabel = state.label;
            card.stateTone = state.tone;
        }
        card.percent = supply->percent;
        card.detailText = supply->detail;
        card.busy = isBusyState(state.key);
        card.canInstall = supply->state == SupplyState::NotInstalled;
        card.canUpdate = supply->state == SupplyState::UpdateAvailable || failedButUsable;
        // 托管副本的版本以安装清单为准：升级比较用的就是它，探针问 --version 问出来的
        // 是磁盘上那个文件的自述。两者在清单丢失时会对不上，那时显示清单值并标"有待办"，
        // 好过显示探针值却声称"有新版本 x"——那会读成"新版本就是我现在这个版本"。
        card.versionText = supply->installedVersion;
    } else {
        // 生效的是用户覆盖或 PATH 上那一份。这时托管副本的状态与"现在能不能用"无关，
        // 可用性照那个文件判；供给那套按钮照样给——装一份托管副本是另一件事，
        // 装了之后升级检查才有得比。
        const StateText supplyState = supply ? stateForSupply(*supply) : kStateMissing;
        const bool supplyBusy = supply && isBusyState(supplyState.key);
        if (supplyBusy) {
            // 托管副本正在下载/解包时，卡上不能只显示"可用"：用户点了「下载」之后
            // 什么都看不见，会以为那一下没点上。
            card.stateKey = supplyState.key;
            card.stateLabel = supplyState.label;
            card.stateTone = supplyState.tone;
            card.percent = supply->percent;
            card.busy = true;
        } else {
            const bool supplyFailed = supply && supply->state == SupplyState::Failed;
            if (!available && supplyFailed) {
                // 没有任何能用的副本、托管那次又下载失败：失败原因才是能 actionable 的一句，
                // 说"未安装"等于把它藏起来，用户只会再点一次下载、再失败一次。
                card.stateKey = supplyState.key;
                card.stateLabel = supplyState.label;
                card.stateTone = supplyState.tone;
            } else {
                const StateText state = available ? kStateReady : kStateMissing;
                card.stateKey = state.key;
                card.stateLabel = available ? state.label : QStringLiteral("未找到");
                card.stateTone = state.tone;
                // 生效副本可用、托管副本下载失败：芯片说"可用"是真的，那句话是警告也是真的。
                card.detailIsWarning = supplyFailed;
            }
        }
        card.detailText = supply ? supply->detail : QString();
        card.versionText = version;
        card.canInstall = !supplyBusy;
        card.canUpdate = supply && supply->state == SupplyState::UpdateAvailable;
    }
    // 合并依赖 ffmpeg 挂在这张卡上（它不是下载后端，不配自己的卡）：它缺着时视频档
    // 整档不能用，总得在一个地方说清。只在托管卡上说——用户自备的 yt-dlp 自己在
    // PATH 上找 ffmpeg，OctoGrab 托管目录里有没有它不关心。
    if (managedInUse) {
        if (const BackendSupply *ffmpeg = supplyFor(supplies, BackendId::Ffmpeg)) {
            const bool ffmpegThere = !ffmpeg->executablePath.isEmpty();
            const StateText ffmpegState = stateForSupply(*ffmpeg);
            const bool ffmpegBusy = isBusyState(ffmpegState.key);
            QVariantMap row;
            row.insert(QStringLiteral("key"), QStringLiteral("ffmpeg"));
            row.insert(QStringLiteral("item"), QStringLiteral("合并依赖 ffmpeg"));
            row.insert(QStringLiteral("state"),
                       ffmpegThere ? QStringLiteral("ok")
                                   : ffmpegBusy ? QStringLiteral("unknown")
                                                : QStringLiteral("missing"));
            row.insert(QStringLiteral("detail"),
                       ffmpegThere ? ffmpeg->installedVersion
                                   : ffmpegBusy ? QStringLiteral("供给中…")
                                                : (ffmpeg->detail.isEmpty()
                                                       ? QStringLiteral("没有它多流视频合并不了")
                                                       : ffmpeg->detail));
            card.checks.append(row);
            if (!ffmpegThere && !ffmpegBusy)
                card.canInstall = true;
            if (ffmpegBusy && !card.busy) {
                card.busy = true;
                card.percent = ffmpeg->percent;
            }
        }
    }
    card.canRecheck = true;
    return card;
}

BackendCard makeDouyinCard(const DouyinEnvironment &douyin)
{
    BackendCard card;
    card.backend = BackendId::DouyinDownloader;
    card.backendName = backendName(BackendId::DouyinDownloader);
    card.kindLabel = QStringLiteral("专用后端 · 自备目录");
    // 直投预告（票 17，ADR-0010）。写在环境检测之前：这句话说的是这个后端接到的链接会怎么走，
    // 与目录配没配好无关。浏览器窗口是应用外的可见事件，作者主页链接跑到一半弹出来一个窗口，
    // 没预告过就会被当成出事了。
    card.routeHint = QStringLiteral("抖音链接直投本后端解析下载：作者主页链接走浏览器兜底"
                                    "（会弹一次浏览器窗口），单条视频可能取不到作品详情。");
    card.versionText = douyin.upstreamVersion;
    card.pathText = douyin.directory;
    card.detailText = douyin.summary;
    card.checks = checksToVariantList(douyin.checks);
    card.setupCommands = douyin.setupCommands;
    card.canBrowse = true;
    card.canRecheck = !douyin.directory.isEmpty();
    card.canLogin = douyin.canStartCookieLogin;
    card.busy = douyin.probePending;

    if (douyin.checks.isEmpty()) {
        // 目录没配、或配的不是上游仓库根：detectDouyinEnvironment 那时不给逐项结论，
        // 一句 summary 就是全部——逐项列缺失只会把那句话埋掉。
        card.stateKey = kStateMissing.key;
        card.stateLabel = douyin.directory.isEmpty() ? QStringLiteral("未配置")
                                                     : QStringLiteral("目录不对");
        card.stateTone = kStateMissing.tone;
        card.loginKey = QStringLiteral("none");
        return card;
    }

    bool anythingMissing = false;
    for (const EnvironmentCheck &check : douyin.checks) {
        if (check.state == CheckState::Missing || check.state == CheckState::Broken)
            anythingMissing = true;
    }
    // 命令表非空也算缺失：它是从 MissingParts 排出来的，与逐项结论来自同一份报告，
    // 但万一两边跑偏，卡上出现"可用"配一段要敲的命令比出现"有缺失项"更让人困惑。
    anythingMissing = anythingMissing || !douyin.setupCommands.isEmpty();
    if (douyin.probePending) {
        card.stateKey = kStateChecking.key;
        card.stateLabel = kStateChecking.label;
        card.stateTone = kStateChecking.tone;
    } else if (anythingMissing) {
        card.stateKey = QStringLiteral("incomplete");
        card.stateLabel = QStringLiteral("有缺失项");
        card.stateTone = QStringLiteral("severe");
    } else {
        card.stateKey = kStateReady.key;
        card.stateLabel = kStateReady.label;
        card.stateTone = kStateReady.tone;
    }

    if (const EnvironmentCheck *login = checkFor(douyin, checks::kLogin)) {
        card.loginKey = checkStateKey(login->state);
        switch (login->state) {
        case CheckState::Ok:
            card.loginLabel = QStringLiteral("已登录");
            break;
        case CheckState::Missing:
            card.loginLabel = QStringLiteral("没登录过");
            break;
        case CheckState::Broken:
            card.loginLabel = QStringLiteral("登录入口用不了");
            break;
        case CheckState::Unknown:
            card.loginLabel = QStringLiteral("要等环境补齐");
            break;
        }
    } else {
        card.loginKey = QStringLiteral("none");
    }
    return card;
}

BackendCard makeWeChatCard(const QList<BackendSupply> &supplies, const WeChatProxyStatus &proxy)
{
    BackendCard card;
    card.backend = BackendId::WxChannelsDownload;
    card.backendName = backendName(BackendId::WxChannelsDownload);
    card.kindLabel = QStringLiteral("代理后端");
    card.loginKey = QStringLiteral("none");
    // 档位那一行（票 06）。写在供给判断之前：这句话说的是这个后端的工作方式，
    // 与托管副本装没装好无关，装之前用户也该知道去哪儿选质量。
    card.tierHint = QStringLiteral("视频号的质量在微信里选：OctoGrab 从代理收到的是微信给出的"
                                   "那一份，这里没有档位控件。");

    const BackendSupply *supply = supplyFor(supplies, BackendId::WxChannelsDownload);
    if (!supply) {
        card.stateKey = kStateMissing.key;
        card.stateLabel = kStateMissing.label;
        card.stateTone = kStateMissing.tone;
        return card;
    }

    const StateText state = stateForSupply(*supply);
    // 更新失败不等于后端死了：旧副本还在磁盘上干活（起停那一行都还亮着），
    // 芯片说"可用"、失败句转警告——yt-dlp 卡非托管分支早已写明这个原则（票 11）。
    const bool failedButUsable =
        supply->state == SupplyState::Failed && !supply->executablePath.isEmpty();
    if (failedButUsable) {
        card.stateKey = kStateReady.key;
        card.stateLabel = kStateReady.label;
        card.stateTone = kStateReady.tone;
        card.detailIsWarning = true;
    } else {
        card.stateKey = state.key;
        card.stateLabel = state.label;
        card.stateTone = state.tone;
    }
    card.percent = supply->percent;
    card.versionText = supply->installedVersion;
    card.pathText = supply->executablePath;
    card.canInstall = supply->state == SupplyState::NotInstalled
                      || (supply->state == SupplyState::Failed && !failedButUsable);
    card.canUpdate = supply->state == SupplyState::UpdateAvailable || failedButUsable;
    card.canRecheck = true;

    // 可执行文件不在就别摆起停那一行：那时该做的是「下载」，摆一颗点了必失败的
    // 「启动代理」是在给用户一个坑（与 douyin 卡"没有 venv 就不亮登录按钮"同一个道理）。
    const bool usable = !supply->executablePath.isEmpty();
    if (usable) {
        const ProxyText proxyState = proxyTextFor(proxy.state);
        card.proxyKey = proxyState.key;
        card.proxyLabel = proxyState.label;
        card.proxyTone = proxyState.tone;
        card.canStartProxy = proxy.state == ProxyState::Stopped || proxy.state == ProxyState::Failed;
        card.canStopProxy = proxy.state == ProxyState::Running && proxy.ownsProcess;
    }
    // 启动中要算忙：那几秒里起停与下载/更新都不该能点（点了会撞端口）。
    card.busy = isBusyState(state.key) || proxy.state == ProxyState::Starting;

    // 供给那句话优先：托管副本下载失败时，代理起不起来是次要的。
    if (!supply->detail.isEmpty())
        card.detailText = supply->detail;
    else if (!proxy.detail.isEmpty())
        card.detailText = proxy.detail;
    else if (usable)
        card.detailText = QStringLiteral("可执行文件已就位。代理没起，微信里不会出现下载按钮。");
    return card;
}

// dtk 卡（票 23，ADR-0015）：自托管服务，不托管供给——没有下载/更新/重新检测按钮，
// 只有地址 + API key + 测试连接。状态芯片与版本行反映最近一次测试连接的结论。
BackendCard makeDtkCard(const DtkCardStatus &dtk)
{
    BackendCard card;
    card.backend = BackendId::Dtk;
    card.backendName = backendName(BackendId::Dtk);
    card.kindLabel = QStringLiteral("专用后端 · 自托管服务");
    card.loginKey = QStringLiteral("none");
    card.configKey = QStringLiteral("dtk");
    card.addressText = dtk.address;
    card.apiKeyText = dtk.apiKey;
    card.testLabel = dtk.testDetail;
    card.tierHint = QStringLiteral("dtk 的下载端点没有质量参数：抖音路由到它时工具条的档位全灰，"
                                   "原因在下拉里。");
    card.routeHint = QStringLiteral("抖音链接走真解析：单条出元数据、作者主页翻整批，开解析窗挑选；"
                                   "下载由 dtk 服务端完成后取回入库。");
    card.canTest = dtk.testKey != QLatin1StringView{"testing"};
    card.busy = dtk.testKey == QLatin1StringView{"testing"};

    if (dtk.testKey == QLatin1StringView{"ok"}) {
        card.stateKey = kStateReady.key;
        card.stateLabel = kStateReady.label;
        card.stateTone = kStateReady.tone;
        card.versionText = dtk.version;
        card.testTone = QStringLiteral("success");
    } else if (dtk.testKey == QLatin1StringView{"testing"}) {
        card.stateKey = kStateChecking.key;
        card.stateLabel = kStateChecking.label;
        card.stateTone = QStringLiteral("accent");
        card.testTone = QStringLiteral("accent");
    } else if (dtk.testKey == QLatin1StringView{"failed"}) {
        card.stateKey = kStateFailed.key;
        card.stateLabel = kStateFailed.label;
        card.stateTone = kStateFailed.tone;
        card.testTone = QStringLiteral("danger");
    } else {
        card.stateKey = QStringLiteral("untested");
        card.stateLabel = QStringLiteral("未测试");
        card.stateTone = QStringLiteral("muted");
        card.testTone = QStringLiteral("muted");
        if (card.testLabel.isEmpty())
            card.testLabel = QStringLiteral("填好地址与 API key，点「测试连接」确认服务在跑。");
    }
    return card;
}

} // namespace

// 代理状态 → 界面用的 key、文案与配色档。
// 「已停止」用 severe 而不是 muted：契约里写死了这两档（ui.md 屏幕骨架 7），
// 理由是系统代理会被别的程序改掉，"现在没在跑"是一件要看得见的事，不是缺信息。
ProxyText proxyTextFor(ProxyState state)
{
    switch (state) {
    case ProxyState::Running:
        return ProxyText{QStringLiteral("running"), QStringLiteral("运行中"),
                         QStringLiteral("success")};
    case ProxyState::Starting:
        return ProxyText{QStringLiteral("starting"), QStringLiteral("启动中…"),
                         QStringLiteral("accent")};
    case ProxyState::Failed:
        return ProxyText{QStringLiteral("failed"), QStringLiteral("启动失败"),
                         QStringLiteral("danger")};
    case ProxyState::Stopped:
        break;
    }
    return ProxyText{QStringLiteral("stopped"), QStringLiteral("已停止"),
                     QStringLiteral("severe")};
}

QList<BackendCard> buildBackendCards(const QList<BackendSupply> &supplies,
                                     const DouyinEnvironment &douyin,
                                     const QString &ytdlpPath,
                                     const QString &ytdlpVersion,
                                     bool ytdlpAvailable,
                                     const WeChatProxyStatus &wechatProxy,
                                     const DtkCardStatus &dtk)
{
    // 顺序就是卡片的排列：通用后端在最上面（它兜所有平台），专用后端其次，代理后端再次，
    // 自托管的 dtk 最后（票 23）。
    return {
        makeYtDlpCard(supplies, ytdlpPath, ytdlpVersion, ytdlpAvailable),
        makeDouyinCard(douyin),
        makeWeChatCard(supplies, wechatProxy),
        makeDtkCard(dtk),
    };
}

BackendStatusModel::BackendStatusModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int BackendStatusModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_cards.size();
}

QVariant BackendStatusModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_cards.size())
        return {};

    const BackendCard &card = m_cards.at(index.row());
    switch (role) {
    case BackendIdRole:
        return static_cast<int>(card.backend);
    case BackendNameRole:
        return card.backendName;
    case KindLabelRole:
        return card.kindLabel;
    case VersionTextRole:
        return card.versionText;
    case StateKeyRole:
        return card.stateKey;
    case StateLabelRole:
        return card.stateLabel;
    case StateToneRole:
        return card.stateTone;
    case DetailTextRole:
        return card.detailText;
    case DetailWarningRole:
        return card.detailIsWarning;
    case PathTextRole:
        return card.pathText;
    case LoginKeyRole:
        return card.loginKey;
    case LoginLabelRole:
        return card.loginLabel;
    case ProxyKeyRole:
        return card.proxyKey;
    case ProxyLabelRole:
        return card.proxyLabel;
    case ProxyToneRole:
        return card.proxyTone;
    case CanStartProxyRole:
        return card.canStartProxy;
    case CanStopProxyRole:
        return card.canStopProxy;
    case ConfigKeyRole:
        return card.configKey;
    case AddressTextRole:
        return card.addressText;
    case ApiKeyTextRole:
        return card.apiKeyText;
    case TestLabelRole:
        return card.testLabel;
    case TestToneRole:
        return card.testTone;
    case CanTestRole:
        return card.canTest;
    case TierHintRole:
        return card.tierHint;
    case RouteHintRole:
        return card.routeHint;
    case ChecksRole:
        return card.checks;
    case SetupCommandsRole:
        return card.setupCommands;
    case PercentRole:
        return card.percent;
    case CanInstallRole:
        return card.canInstall;
    case CanUpdateRole:
        return card.canUpdate;
    case CanLoginRole:
        return card.canLogin;
    case CanBrowseRole:
        return card.canBrowse;
    case CanRecheckRole:
        return card.canRecheck;
    case BusyRole:
        return card.busy;
    }
    return {};
}

QHash<int, QByteArray> BackendStatusModel::roleNames() const
{
    return {
        {BackendIdRole, "backendId"},
        {BackendNameRole, "backendName"},
        {KindLabelRole, "kindLabel"},
        {VersionTextRole, "versionText"},
        {StateKeyRole, "stateKey"},
        {StateLabelRole, "stateLabel"},
        {StateToneRole, "stateTone"},
        {DetailTextRole, "detailText"},
        {DetailWarningRole, "detailWarning"},
        {PathTextRole, "pathText"},
        {LoginKeyRole, "loginKey"},
        {LoginLabelRole, "loginLabel"},
        {ProxyKeyRole, "proxyKey"},
        {ProxyLabelRole, "proxyLabel"},
        {ProxyToneRole, "proxyTone"},
        {CanStartProxyRole, "canStartProxy"},
        {CanStopProxyRole, "canStopProxy"},
        {ConfigKeyRole, "configKey"},
        {AddressTextRole, "addressText"},
        {ApiKeyTextRole, "apiKeyText"},
        {TestLabelRole, "testLabel"},
        {TestToneRole, "testTone"},
        {CanTestRole, "canTest"},
        {TierHintRole, "tierHint"},
        {RouteHintRole, "routeHint"},
        {ChecksRole, "checks"},
        {SetupCommandsRole, "setupCommands"},
        {PercentRole, "percent"},
        {CanInstallRole, "canInstall"},
        {CanUpdateRole, "canUpdate"},
        {CanLoginRole, "canLogin"},
        {CanBrowseRole, "canBrowse"},
        {CanRecheckRole, "canRecheck"},
        {BusyRole, "busy"},
    };
}

void BackendStatusModel::sync(const QList<BackendCard> &cards)
{
    if (m_cards == cards)
        return;

    // 行数变了只能整个重置：beginInsertRows/beginRemoveRows 要按差额发，
    // 而这四张卡的数量在本版本里恒定，真变了就是后端表被改过，重置比算差额更不容易错。
    if (m_cards.size() != cards.size()) {
        beginResetModel();
        m_cards = cards;
        endResetModel();
        return;
    }

    // 逐行比对：下载进度每来一次就重发整个模型的话，卡上的按钮会闪、焦点会丢。
    for (int row = 0; row < cards.size(); ++row) {
        if (m_cards.at(row) == cards.at(row))
            continue;
        m_cards[row] = cards.at(row);
        // 必须用 index(row, 0) 拿：QModelIndex{}.sibling(row, 0) 是在一个无效索引上要兄弟，
        // 返回的还是无效索引，信号发出去视图那边一行也不会重画。
        const QModelIndex topLeft = index(row, 0);
        emit dataChanged(topLeft, topLeft);
    }
}

std::optional<BackendId> BackendStatusModel::backendAt(int row) const
{
    if (row < 0 || row >= m_cards.size())
        return std::nullopt;
    return m_cards.at(row).backend;
}

} // namespace octograb
