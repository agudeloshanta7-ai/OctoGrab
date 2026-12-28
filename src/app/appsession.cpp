#include "appsession.h"

#include <QClipboard>
#include <QCryptographicHash>
#include <QRegularExpression>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QProcess>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QStyleHints>
#include <QUrl>
#include <QVariantMap>

#include <core/backendid.h>
#include <core/medialibrary.h>
#include <core/platform.h>
#include <core/processshutdown.h>
#include <core/routedentry.h>
#include <core/secretsettings.h>
#include <core/ytdlpoutput.h>

#include "tierchoices.h"
#include "formatchoices.h"
#include "pastedlink.h"

namespace octograb {

namespace {

// 设置键。全项目只在这一处出现字面量：散在各处的键名改一个漏一个，
// 表现出来是"设置存了但重启就没了"，很难查。
const QLatin1StringView kKeyYtdlpOverride{"backend/ytdlp/executablePath"};
const QLatin1StringView kKeyDouyinDirectory{"backend/douyin/directory"};
// dtk 自托管服务（票 23）：地址存普通设置，key 由 Windows DPAPI 保护。
const QLatin1StringView kKeyDtkBaseUrl{"backend/dtk/baseUrl"};
const QLatin1StringView kKeyDtkApiKey{"backend/dtk/apiKey"};
const QLatin1StringView kKeyLibraryDirectory{"library/directory"};
// 归档（v0.6 票 05）：命名模板存模板串、目录规则存名字（照 directoryRuleName 往返），
// 与库目录同组。非法模板/认不出的规则名启动时不猜，留在内置默认。
const QLatin1StringView kKeyNamingPattern{"library/namingPattern"};
const QLatin1StringView kKeyDirectoryRule{"library/directoryRule"};
const QLatin1StringView kKeyThemeMode{"appearance/themeMode"};
const QLatin1StringView kKeyCollectionGridView{"appearance/collectionGridView"};
const QLatin1StringView kKeyRoutePrefix{"route/"};
// 默认档位（票 06）。存的是名字（"audio" / "1080p"）而不是下拉里的下标：
// 与 sidecar 的 mediaType、路由表的后端名同一条规则——下标一改顺序，已存的偏好就指错档。
const QLatin1StringView kKeyTierMediaType{"tier/mediaType"};
const QLatin1StringView kKeyTierQuality{"tier/quality"};
// 格式选择（票 22）。与档位同一条规则：存名字不存下标。工具条是唯一入口，
// 选择本身即默认（设置窗不另设入口，ADR-0014）。
const QLatin1StringView kKeyFormatContainer{"format/container"};
const QLatin1StringView kKeyFormatCodec{"format/codec"};
// 音频格式（v0.3 票 06）：独立键，与视频格式互不覆盖（类型来回切各自记住）。存名字不存下标。
const QLatin1StringView kKeyAudioFormat{"download/audioFormat"};
const QLatin1StringView kKeyProvisioningDeclined{"provisioning/declined"};
// 工具条上「智能模式」那颗开关（票 16；v0.3 票 03）。是偏好不是会话状态，所以持久化。
const QLatin1StringView kKeySmartMode{"download/smartMode"};
// 字幕（v0.3 票 05）：Smart Mode 预设存名字（照格式键先例），嵌入开关存布尔。
const QLatin1StringView kKeySubtitlePreset{"download/subtitlePreset"};
const QLatin1StringView kKeyEmbedSubtitles{"download/embedSubtitles"};
// 旧键（票 16 的「解析后自动下载」）：只在启动迁移时读一次，读旧写新后删除。
const QLatin1StringView kKeyAutoDownloadLegacy{"download/autoAfterResolve"};
// 连接（v0.3 票 08）：八键住 download 组（照 audioFormat 先例）。代理类型存名字不存
// 下标；密码用 DPAPI 保护；限速存规范化字符串；并发存整数。
const QLatin1StringView kKeyProxyEnabled{"download/proxyEnabled"};
const QLatin1StringView kKeyProxyType{"download/proxyType"};
const QLatin1StringView kKeyProxyHost{"download/proxyHost"};
const QLatin1StringView kKeyProxyPort{"download/proxyPort"};
const QLatin1StringView kKeyProxyUser{"download/proxyUser"};
const QLatin1StringView kKeyProxyPassword{"download/proxyPassword"};
const QLatin1StringView kKeyMaxConcurrent{"download/maxConcurrent"};
const QLatin1StringView kKeyAutoResume{"download/autoResume"};
const QLatin1StringView kKeyCloseAction{"download/closeAction"};
const QLatin1StringView kKeyQueueNotifications{"download/queueNotifications"};
const QLatin1StringView kKeyLimitRate{"download/limitRate"};

QString storedValue(const QString &key)
{
    return QSettings().value(key).toString().trimmed();
}

void storeValue(const QString &key, const QString &value)
{
    QSettings settings;
    // 空值要 remove 而不是存一个空串：留着空键，下一次读的时候分不清
    // "用户显式清空了"与"从来没设过"，而这两件事在这里含义相同、在别处未必。
    if (value.isEmpty())
        settings.remove(key);
    else
        settings.setValue(key, value);
}

// 库目录。票 02 刻意只留默认值、不读一个还没人写的键；票 07 的设置页出现了，读侧补上。
QString resolvedLibraryDirectory()
{
    const QString stored = storedValue(QString::fromLatin1(kKeyLibraryDirectory));
    if (!stored.isEmpty())
        return stored;

    const QString videos = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    return QDir(videos).filePath(QStringLiteral("OctoGrab"));
}

// 自备目录的取值顺序：已持久化的值 → 环境变量。环境变量留着是给验收与临时切换用的覆盖，
// 不是主入口——设置窗才是。
QString resolvedDouyinDirectory()
{
    const QString stored = storedValue(QString::fromLatin1(kKeyDouyinDirectory));
    if (!stored.isEmpty())
        return stored;

    return qEnvironmentVariable("OCTOGRAB_DOUYIN").trimmed();
}

// dtk 服务地址：已持久化的值 → 默认预填 127.0.0.1:8000（票 23 定案⑤）。
// 默认值让卡上一开就有地址可测；用户清空后动作以「未配置」可读失败。
QString resolvedDtkBaseUrl()
{
    const QString stored = storedValue(QString::fromLatin1(kKeyDtkBaseUrl));
    if (!stored.isEmpty())
        return stored;
    return QStringLiteral("http://127.0.0.1:8000");
}

QString resolvedYtdlpOverride()
{
    const QString stored = storedValue(QString::fromLatin1(kKeyYtdlpOverride));
    if (!stored.isEmpty())
        return stored;

    return qEnvironmentVariable("OCTOGRAB_YTDLP").trimmed();
}

// 临时区：后端自己的输出目录一律视为临时区，产物入库前暂存于此（GLOSSARY.md）。
// 它不进设置项——落哪儿不该由用户操心，也不该由适配器自己决定。
QString stagingDirectory()
{
    const QString temp = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    return QDir(temp).filePath(QStringLiteral("octograb-staging"));
}

// 微信后端的临时区是它自己的一个子目录：认产物靠"这个目录里出现了什么视频"，
// 与 douyin 的产物混在同一层就会认错人。
QString wechatStagingDirectory()
{
    return QDir(stagingDirectory()).filePath(QStringLiteral("wechat"));
}

// 微信后端的运行时目录：我们生成的 config.yaml 与上游自己的 data.db 都落在这里。
// 不进托管副本那一层——那是"装了什么"的地方，升级会整包重解，运行时状态混在里面会被覆盖。
QString wechatRuntimeDirectory()
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    return QDir(base).filePath(QStringLiteral("wechat"));
}

// 平台的显示名。路由表的键用的是 yt-dlp 的 extractor 名（platform.h），
// 那是给去重键与文件名用的，不是给人看的。
QString platformLabel(const QString &platform)
{
    if (platform == platforms::kYouTube)
        return QStringLiteral("YouTube");
    if (platform == platforms::kDouyin)
        return QStringLiteral("抖音");
    if (platform == platforms::kX)
        return QStringLiteral("X");
    return platform;
}

// 档位可用性那两份列表里第一个"空串"（= 这一档可选）的下标。全灰返回 -1。
int firstAvailableIndex(const QStringList &reasons)
{
    for (int index = 0; index < reasons.size(); ++index) {
        if (reasons.at(index).isEmpty())
            return index;
    }
    return -1;
}

// 设置窗分类（v0.2 票 02）：顺序即左栏顺序，0 = 常规。key 是深链的稳定名字，
// 与档位存名字不存下标同一条规则——左栏重排不会让芯片深链指错类。
// 「归档」插第 2 位（v0.6 票 05，常规之后）：命名模板与分目录是媒体库政策，紧挨常规媒体库节。
// 「连接」随之后移一位（v0.3 票 08 定案 7 的「非后端」组相对序不变）；后端四类相对序不动。
const QStringList kSettingsCategoryLabels = {
    QStringLiteral("常规"),
    QStringLiteral("归档"),
    QStringLiteral("连接"),
    QStringLiteral("yt-dlp"),
    QStringLiteral("抖音"),
    QStringLiteral("微信视频号"),
    QStringLiteral("dtk"),
};

int settingsCategoryIndexForKey(const QString &key)
{
    static const QStringList keys = {
        QStringLiteral("general"),
        QStringLiteral("archive"),
        QStringLiteral("connection"),
        QStringLiteral("ytdlp"),
        QStringLiteral("douyin"),
        QStringLiteral("wechat"),
        QStringLiteral("dtk"),
    };
    return keys.indexOf(key);
}

// 去重键相等（平台 + 内容 ID，GLOSSARY.md）。票 04 的两处判据共用，不再各写一份。
bool sameDedupeKey(const MediaEntry &a, const MediaEntry &b)
{
    return a.platform == b.platform && a.contentId == b.contentId;
}

// 当前模板匹配哪个预设；都不匹配落在末项「自定义」（下标 = 预设数）。
int namingPresetIndexForPattern(const QString &pattern)
{
    const QList<NamingPreset> &presets = namingPresets();
    for (int index = 0; index < presets.size(); ++index) {
        if (presets.at(index).pattern == pattern)
            return index;
    }
    return presets.size();
}

// 当前规则在 directoryRules() 里的下标（首项 None）。认不出落 0（默认不分目录）。
int directoryRuleIndexForRule(DirectoryRule rule)
{
    const QList<DirectoryRulePreset> &rules = directoryRules();
    for (int index = 0; index < rules.size(); ++index) {
        if (rules.at(index).rule == rule)
            return index;
    }
    return 0;
}

} // namespace

AppSession::AppSession(QObject *parent)
    : QObject(parent),
      m_ytdlpOverride(resolvedYtdlpOverride()),
      m_douyinDirectory(resolvedDouyinDirectory()),
      m_dtkAddress(resolvedDtkBaseUrl()),
      m_provisioner(defaultBackendRoot(), &m_transfer, &m_linkProbe),
      m_adapter(QString(), QString(), stagingDirectory()),
      m_douyinAdapter(QString(), QString(), stagingDirectory()),
      m_dtkAdapter(m_dtkAddress, m_dtkApiKey, stagingDirectory()),
      m_wechat(QString(), wechatRuntimeDirectory(), wechatStagingDirectory()),
      m_service(MediaLibrary{resolvedLibraryDirectory()}, &m_transfer),
      m_model(this),
      m_batchModel(this),
      m_backendCards(this)
{
    // 解析窗的默认勾选不用于主列表，队列单独管理多选。
    m_model.setSelectionEnabled(false);
    connect(&m_tray, &SystemTray::openRequested, this, &AppSession::trayOpenRequested);
    connect(&m_tray, &SystemTray::exitRequested, this, &AppSession::trayExitRequested);
    connect(&m_tray, &SystemTray::pauseRequested, &m_queueActions, &QueueActions::pauseAll);
    connect(&m_tray, &SystemTray::resumeRequested, &m_queueActions, &QueueActions::resumeAll);
    connect(&m_service, &ApplicationService::queueFinished, this, [this](QueueResult result) {
        if (m_queueNotifications)
            m_tray.notify(result);
    });
    connect(&m_service, &ApplicationService::spaceBlockedChanged, this, &AppSession::spaceBlockedChanged);
    connect(&m_model, &EntryListModel::queueChanged, this, &AppSession::queueSummaryChanged);
    // 微信补扫产物可以直接进入转换，主列表中还没有对应的行。
    connect(&m_service, &ApplicationService::conversionQueued, this, &AppSession::queueSummaryChanged);
    connect(&m_service, &ApplicationService::activeDownloadsChanged, this, &AppSession::queueSummaryChanged);
    connect(&m_service, &ApplicationService::libraryChanged, this, &AppSession::queueSummaryChanged);
    for (auto changed : {&AppSession::resolveWindowChanged, &AppSession::tierChanged,
                         &AppSession::formatChanged, &AppSession::libraryDirectoryChanged,
                         &AppSession::embedSubtitlesChanged, &AppSession::subtitleSelectionChanged,
                         &AppSession::subtitlePresetChanged, &AppSession::smartModeChanged,
                         &AppSession::maxConcurrentChanged})
        connect(this, changed, this, &AppSession::spacePreviewChanged);
    connect(&m_queueActions, &QueueActions::reported, this, [this](const QString &summary) {
        setNotice(summary, QStringLiteral("accent"));
    });
    connect(&m_queueActions, &QueueActions::failedTasksRemoved, this, [this](const QSet<QString> &keys) {
        m_taken.removeIf([&](const RoutedEntry &row) { return keys.contains(dedupeKey(row.entry)); });
    });
    m_service.addAdapter(&m_adapter);
    // 没配目录也照样注册：路由默认表说抖音走 douyin-downloader，那是用户政策（spec 明写不得
    // 在实现中偷偷改回）。不注册等于把这条政策悄悄废掉，注册了则是一次可读的失败加一次回退。
    m_service.addAdapter(&m_douyinAdapter);
    // dtk 也照样注册（票 23）：它是抖音的可选后端，进路由候选与手动覆盖逃生门。
    // 路由默认仍是 douyin-downloader，选 dtk 才翻回真解析；没配地址时动作可读失败。
    m_service.addAdapter(&m_dtkAdapter);
    // 暂停/恢复/取消的能力表（v0.3 票 09）：从适配器问来注入模型，模型不内置后端行为。
    // 探针 09 实测只有 yt-dlp 路成立；微信产物直接入库、没有在飞下载行，不进这张表。
    QList<BackendId> pauseCapable;
    for (const BackendAdapter *adapter :
         {static_cast<const BackendAdapter *>(&m_adapter),
          static_cast<const BackendAdapter *>(&m_douyinAdapter),
          static_cast<const BackendAdapter *>(&m_dtkAdapter)}) {
        if (adapter->canPauseDownloads())
            pauseCapable.append(adapter->id());
    }
    m_model.setPauseCapableBackends(pauseCapable);
    // 测试连接的结论送到状态卡（异步）。改地址/key 会清回未测试，见 setDtkAddress/setDtkApiKey。
    connect(&m_dtkAdapter, &DtkAdapter::connectionTested, this,
            [this](bool ok, const QString &detail, const QString &version) {
                m_dtkTestKey = ok ? QStringLiteral("ok") : QStringLiteral("failed");
                m_dtkTestDetail = detail;
                m_dtkVersion = version;
                refreshBackendCards();
                emit backendsChanged();
            });
    // 下载代理的测试结论（v0.3 票 08）：住连接卡那一行，不进状态卡（四张卡各归后端类）。
    // 对配置代际：testing 中改过字段的话，这份结论说的是旧配置，丢弃。
    connect(&m_proxyProbe, &ProxyProbe::tested, this, [this](bool ok, const QString &detail) {
        if (m_proxyTestRevision != m_proxyConfigRevision)
            return;
        m_proxyTestKey = ok ? QStringLiteral("ok") : QStringLiteral("failed");
        m_proxyTestDetail = detail;
        emit proxyChanged();
    });
    // 微信后端不进路由：视频号没有 URL 入口，粘进来的链接一条也不会分派给它（ADR-0002）。
    // 服务层从它这儿只收"临时区里出现了一个写完的产物"，收到就入库。
    m_service.addWeChatAdapter(&m_wechat);

    connect(&m_service, &ApplicationService::resolvedEntriesChanged, this, [this] {
        syncModels();
        // 换了一批条目就换了一个路由上下文，档位的可用性跟着变（票 06）。
        if (!groupedPreview())
            refreshTierSupport();
    });
    connect(&m_service, &ApplicationService::activeDownloadsChanged, this, [this] {
        if (groupedPreview() && m_batchModel.hasRows())
            syncGroupedPreview();
    });
    connect(&m_service, &ApplicationService::resolvingChanged, this, [this] {
        const bool resolving = m_service.isResolving();
        // 收尾那一次（true→false）单独认：判据不用「resolvedEntriesChanged + !resolving」——
        // 那个信号在批量下载途中也会响（每入库一条就跑一次 recomputeProcessed()）。
        const bool finished = m_wasResolving && !resolving;
        m_wasResolving = resolving;
        emit resolvingChanged();
        emit resolveWindowChanged();
        if (finished && m_service.resolveGroups().isEmpty())
            return; // 清空不是解析完成，不能开窗或触发智能下载。
        if (finished && groupedPreview()) {
            if (m_batchModel.hasRows())
                reopenResolveWindow();
        } else if (finished) {
            // 新批里又出现的键：上一次领走的那一行（多是失败态）让位给新批的行。
            // 重解析同一合集就是要重新挑一遍；不让位的话新批会被 takenKeys 整个剔空，
            // 窗口对着三条解析结果说「没解析出条目」。只在这一刻让位：下载途中的
            // resolvedEntriesChanged（入库重算）不走这里，不会把在飞的行误放回去。
            QSet<QString> freshKeys;
            for (const RoutedEntry &routed : m_service.resolvedEntries()) {
                if (!routed.urlOnly)
                    freshKeys.insert(dedupeKey(routed.entry));
            }
            m_taken.removeIf([&freshKeys](const RoutedEntry &routed) {
                return freshKeys.contains(dedupeKey(routed.entry));
            });
            syncModels();
            // Smart Mode 直下（票 16；v0.3 票 03 含合集整批）与直投的自动入队都走这里；
            // 行被领走时移进主列表。
            maybeSmartModeDownload();
            if (m_windowResolve) {
                // 结果到达时无条件置前窗口（票 18 取代票 15 的滚动，理由原样继承：
                // 解析是用户主动发起的动作，那一批就是他要的答案）。解析期间窗口被藏了
                // 也照样显形置前。唯一的例外是直下领走了全部未处理行：没有挑选发生，窗口自动藏。
                if (resolveOpensWindow(m_service.resolvedEntries(), m_smartMode)) {
                    setResolveWindowVisible(true);
                    emit resolveWindowRaiseRequested();
                } else {
                    setResolveWindowVisible(false);
                }
            }
        }
    });
    connect(&m_service, &ApplicationService::libraryChanged, this, [this] { syncModels(); });
    // 直投的占位行在 run 结束时消失（票 17）。必须排在 resolvedEntriesChanged → syncModel
    // 之前接：模型会留住「还在飞」的行，先重排再标记就会留下一条永远「排队中…」的僵尸行。
    connect(&m_service,
            &ApplicationService::resolvedEntryRetired,
            &m_model,
            &EntryListModel::retireRow);
    connect(&m_service, &ApplicationService::resolvedEntryRetired, this,
            [this](const QString &platform, const QString &id) {
        m_taken.removeIf([&](const RoutedEntry &row) {
            return row.urlOnly && row.entry.platform == platform && row.entry.contentId == id;
        });
    });
    connect(&m_model, &EntryListModel::selectionChanged, this, &AppSession::selectionChanged);
    // 批次模型的勾选变动既要喂操作条的读数，也要喂芯片的 N（「待挑选 N 条」同一口径）。
    connect(&m_batchModel, &EntryListModel::selectionChanged, this, [this] {
        if (groupedPreview()) {
            m_service.setPreviewBackends(m_batchModel.selectedBackends());
            refreshTierSupport();
        }
        emit selectionChanged();
        emit resolveWindowChanged();
    });
    connect(&m_service,
            &ApplicationService::downloadProgressed,
            &m_model,
            &EntryListModel::applyProgress);
    connect(&m_service, &ApplicationService::downloadsAccepted, this, &AppSession::enqueueAccepted);
    connect(&m_service, &ApplicationService::queueWarning, this,
            [this](const QString &warning) { setNotice(warning); });
    connect(&m_service, &ApplicationService::downloadStarted, &m_model, &EntryListModel::applyStarted);
    // 回退穷尽之后才会到这里：行上留着原因，用户能就地看懂并再试一次（ui.md 反馈三级）。
    connect(&m_service, &ApplicationService::downloadFailed, &m_model, &EntryListModel::applyFailure);
    connect(&m_service, &ApplicationService::downloadRetryChanged, &m_model, &EntryListModel::applyRetry);
    // 暂停/恢复/取消三态（v0.3 票 09）：只住主列表（在飞与暂停的行都在那边，批次是纯挑选面）。
    connect(&m_service, &ApplicationService::downloadPaused, &m_model, &EntryListModel::applyPaused);
    connect(&m_service, &ApplicationService::pausedWebSourceUpdated, this,
            [this](const DownloadRequest &request) {
                takeEntries({request});
                m_model.applyRecoveredSource(request);
            });
    connect(&m_service, &ApplicationService::directSourceUpdated, this,
            [this](const DownloadRequest &request) {
                for (auto &row : m_taken) {
                    if (sameDedupeKey(row.entry, request.entry))
                        row = m_service.restoredEntry(request);
                }
                m_model.applyRecoveredSource(request);
                setNotice(tr("已补回抖音链接。请在下载队列中核对直投。"), "accent");
            });
    connect(&m_service,
            &ApplicationService::downloadResumed,
            &m_model,
            &EntryListModel::applyResumed);
    connect(&m_service,
            &ApplicationService::downloadCancelled,
            &m_model,
            &EntryListModel::applyCancelled);
    // 直投跑完却一个产物都没有、而上游认这不是失败（票 17）：占位行已经消失，这里说一句
    // info 级的话。走 accent 而不是默认的 danger——它不需要用户修复任何东西（ui.md 状态与反馈 9）。
    connect(&m_service,
            &ApplicationService::downloadProducedNothing,
            this,
            [this](const QString &notice) { setNotice(notice, QStringLiteral("accent")); });
    connect(&m_service, &ApplicationService::ingestFailed, this,
            [this](const QString &reason) { setNotice(reason); });
    // 转换三态（票 22，ADR-0014）：两个模型都接——主列表住被领走的行，解析窗住批次，
    // 转换中的行在哪边，进度就该在哪边显示。失败是 info 级（下载本身成功了，
    // 原文件照常入库），走 accent 不走 danger，与 downloadProducedNothing 同一档。
    connect(&m_service,
            &ApplicationService::conversionQueued,
            &m_model,
            &EntryListModel::applyConversionQueued);
    connect(&m_service,
            &ApplicationService::conversionQueued,
            &m_batchModel,
            &EntryListModel::applyConversionQueued);
    connect(&m_service,
            &ApplicationService::conversionProgressed,
            &m_model,
            &EntryListModel::applyConversionProgress);
    connect(&m_service,
            &ApplicationService::conversionProgressed,
            &m_batchModel,
            &EntryListModel::applyConversionProgress);
    connect(&m_service,
            &ApplicationService::conversionFailed,
            this,
            [this](bool ffmpegMissing) {
                setNotice(ffmpegMissing ? QStringLiteral("ffmpeg 缺失，已保留原文件。")
                                        : QStringLiteral("转换失败，已保留原文件。"),
                          QStringLiteral("accent"));
            });

    // 供给状态变了（下载进度、装完、查更新回来）就重算一遍接线与卡片。
    // refreshBackends 内部只在生效路径真变了时才重探版本，所以进度每来一次调它也不贵。
    connect(&m_provisioner,
            &BackendProvisioner::suppliesChanged,
            this,
            &AppSession::refreshBackends);

    // 探针回来之前先给一版静态结论，回来之后补上依赖那几项。
    m_probeDirectory = m_douyinDirectory;
    connect(&m_probe, &DouyinEnvironmentProbe::finished, this, [this](const ProbeResult &result) {
        // 用户在探针跑着的时候换了目录：这份结论说的是上一个目录，采纳就会张冠李戴。
        if (m_probeDirectory != m_douyinDirectory)
            return;
        m_douyinEnvironment = applyProbeResult(m_douyinEnvironment, result);
        refreshBackendCards();
        emit backendsChanged();
    });

    // 状态卡只给本次启动的代理提供停止操作。
    connect(&m_wechat, &WeChatAdapter::stateChanged, this, [this] {
        const ProxyState state = m_wechat.state();
        refreshBackendCards();
        emit proxyStateChanged();
        // 启动失败要在设置窗顶上说一句：卡上那句在设置窗里，而用户点完「启动代理」
        // 可能已经切回主屏去等微信那边了（设置窗非模态，主屏照常可用）。
        // 重试成功（或放弃）时这句必须走，
        // 不然界面会一边说"运行中"一边留着上一次的失败原因。
        if (state == ProxyState::Failed) {
            m_proxyFailureNotice = m_wechat.detail();
            setSettingsWarning(m_proxyFailureNotice);
        } else if (!m_proxyFailureNotice.isEmpty()) {
            m_proxyFailureNotice.clear();
            setSettingsNotice(QString());
        }
    });

    // 退出时把代理收掉。不收的话系统代理还指着一个死端口，用户看到的是"网断了"，
    // 而那时窗口已经没了，他没有任何入口能把它关掉。
    connect(qApp, &QCoreApplication::aboutToQuit, this, [this] { saveAndShutdown(true); });

    loadPersistedSettings();

    // 供给状态先按磁盘读一遍（不发网络请求），于是三张卡在窗口出现时就有版本可显示。
    m_provisioner.rescan();
    refreshDouyinEnvironment();
    m_ytdlpPath = resolveYtdlpPath();
    applyYtDlpPaths();
    // 微信后端只有托管副本这一个来源：它不像 yt-dlp 那样在 PATH 上有一份也有意义
    //（跑起来的代理要与我们生成的配置、临时区对得上，随便一份 exe 对不上）。
    m_wechat.setExecutablePath(m_provisioner.managedExecutable(BackendId::WxChannelsDownload));
    refreshBackendCards();
    probeYtdlpVersion();

    // 先接回任务，再合并库中的同键旧版本，最后才允许同步应答的后端启动。
    const QDir data(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation));
    const auto restored = m_service.restoreQueue(data.filePath("queue.jsonl"), stagingDirectory());
    m_restoredCount = restored.size();
    if (!restored.isEmpty()) {
        for (const auto &task : restored)
            m_taken.append(m_service.restoredEntry(task.request));
        m_model.sync(m_taken, {});
        m_model.restoreTasks(restored);
    }
    syncModels();
    if (m_autoResumeDownloads)
        m_service.continueRestoredDownloads();
    // 档位可用性同理：此刻还没有解析出任何条目，所以是全可用，但两份原因列表要先成形，
    // 工具条上那两个下拉一出现就该拿到与 labels 同长的列表。
    refreshTierSupport();

    m_wechat.adoptIfRunning();

    // 首次运行的下载确认要在一切都就位之后再问：那时候才知道到底缺哪几个。
    m_provisioningOfferVisible = !QSettings()
                                        .value(QString::fromLatin1(kKeyProvisioningDeclined), false)
                                        .toBool()
                                 && (m_provisioner.supply(BackendId::YtDlp).state
                                         == SupplyState::NotInstalled
                                     || m_provisioner.supply(BackendId::WxChannelsDownload).state
                                            == SupplyState::NotInstalled
                                     // 合并依赖是这一版新增的供给项、也是新的上游来源：
                                     // 老机器上要约不会再为两个后端弹一次，为它得弹。
                                     || m_provisioner.supply(BackendId::Ffmpeg).state
                                            == SupplyState::NotInstalled);

    // "并保持更新"（spec 故事 29）是每次启动的事，不只是首次运行那一次：两次 GET 的代价
    // 换"有新版本自己会说出来"，比让用户记得点「检查后端更新」可靠。查只更新 latestVersion，
    // 不下载，所以没确认过下载的用户也不会被偷偷拉流量。
    m_provisioner.checkForUpdates();
}

QAbstractItemModel *AppSession::entries()
{
    return &m_model;
}

QAbstractItemModel *AppSession::batchEntries()
{
    return &m_batchModel;
}

QAbstractItemModel *AppSession::collections()
{
    return &m_collectionModel;
}

bool AppSession::collectionDetailActive() const
{
    return m_collectionScope.has_value();
}

QString AppSession::collectionDetailTitle() const
{
    return m_collectionScope ? m_collectionScope->title : QString();
}

void AppSession::enterCollection(int row)
{
    const auto scope = m_collectionModel.scopeAt(row);
    if (!scope)
        return;
    m_collectionScope = scope;
    m_model.setCollectionScope(scope);
    // 进详情从头看：清搜索词（合集标题的搜索词不转而过滤条目标题）。词归会话持有，
    // 框经 searchTextChanged 信号回写（照解析窗先例，不绑 text）——在 C++ 清而非委托
    // handler 里清：enterCollection 会把合集列表模型置空销毁委托，handler 后续语句不可靠。
    m_searchText.clear();
    m_model.setSearchText(QString());
    m_collectionModel.setSearchText(QString());
    emit searchTextChanged();
    emit collectionDetailChanged();
}

void AppSession::exitCollection()
{
    if (!m_collectionScope)
        return;
    m_collectionScope.reset();
    m_model.setCollectionScope(std::nullopt);
    emit collectionDetailChanged();
}

bool AppSession::collectionGridView() const
{
    return m_collectionGridView;
}

void AppSession::setCollectionGridView(bool grid)
{
    if (m_collectionGridView == grid)
        return;

    m_collectionGridView = grid;
    QSettings().setValue(QString::fromLatin1(kKeyCollectionGridView), grid);
    emit collectionGridViewChanged();
}

bool AppSession::resolving() const
{
    return m_service.isResolving();
}

QString AppSession::notice() const
{
    return m_notice;
}

QString AppSession::noticeTone() const
{
    return m_noticeTone;
}

QString AppSession::settingsNotice() const
{
    return m_settingsNotice;
}

QString AppSession::settingsNoticeTone() const
{
    return m_settingsNoticeTone;
}

QString AppSession::libraryDirectory() const
{
    return m_service.library().directory();
}

QString AppSession::ytdlpPath() const
{
    return m_ytdlpPath;
}

bool AppSession::ytdlpReady() const
{
    return ytdlpFileAvailable();
}

QString AppSession::ytdlpOverride() const
{
    return m_ytdlpOverride;
}

QString AppSession::douyinDirectory() const
{
    return m_douyinDirectory;
}

QString AppSession::backendRoot() const
{
    return m_provisioner.backendRoot();
}

QStringList AppSession::themeModeLabels() const
{
    return {QStringLiteral("跟随系统"), QStringLiteral("浅色"), QStringLiteral("深色")};
}

int AppSession::themeMode() const
{
    return m_themeMode;
}

QVariantList AppSession::routeTable() const
{
    QVariantList rows;
    const QStringList platforms = knownPlatforms();
    for (const QString &platform : platforms) {
        const QList<BackendId> candidates =
            m_service.candidateBackends(sampleUrlForPlatform(platform));
        QStringList labels;
        int choiceIndex = -1;
        const BackendId current = m_service.routeDefault(platform);
        for (int index = 0; index < candidates.size(); ++index) {
            labels << backendName(candidates.at(index));
            if (candidates.at(index) == current)
                choiceIndex = index;
        }

        QVariantMap row;
        row.insert(QStringLiteral("platform"), platform);
        row.insert(QStringLiteral("platformLabel"), platformLabel(platform));
        row.insert(QStringLiteral("choices"), labels);
        row.insert(QStringLiteral("choiceIndex"), choiceIndex);
        // 候选只有一个时不给下拉：一个只有一项的选择器是在浪费一次点击，
        // 而且会让人以为这里能选出别的东西来。
        row.insert(QStringLiteral("editable"), candidates.size() > 1);
        rows.append(row);
    }
    return rows;
}

bool AppSession::provisioningOfferVisible() const
{
    return m_provisioningOfferVisible;
}

QString AppSession::provisioningOfferText() const
{
    return QStringLiteral("OctoGrab 要从上游的官方发行页下载缺着的托管供给"
                          "（yt-dlp 与 wx_channels_download 两个后端，加上 yt-dlp 合流用的 "
                          "ffmpeg，ffmpeg 那一份约 110 MB），装到下面这个目录。"
                          "douyin-downloader 不下载——它由你自备目录。");
}

QAbstractItemModel *AppSession::backendCards()
{
    return &m_backendCards;
}

QString AppSession::proxyStateLabel() const
{
    return proxyTextFor(m_wechat.state()).label;
}

QString AppSession::proxyStateTone() const
{
    return proxyTextFor(m_wechat.state()).tone;
}

QStringList AppSession::mediaTypeLabels() const
{
    return octograb::mediaTypeLabels();
}

QStringList AppSession::qualityTierLabels() const
{
    return octograb::qualityTierLabels();
}

int AppSession::mediaTypeIndex() const
{
    return mediaTypeIndexFor(m_tier.mediaType);
}

int AppSession::qualityTierIndex() const
{
    return qualityTierIndexFor(m_tier.quality);
}

QStringList AppSession::mediaTypeReasons() const
{
    return m_mediaTypeReasons;
}

QStringList AppSession::qualityReasons() const
{
    return m_qualityReasons;
}

std::optional<MediaEntry> AppSession::soleSelectableEntry() const
{
    if (m_batchModel.selectableRowCount() != 1)
        return std::nullopt;
    // 窗口里可勾的那一条 = 未处理、未被领走的解析行（模型 selectable 同判据）。
    const QList<MediaEntry> pending = pendingSelectableEntries();
    if (pending.size() != 1)
        return std::nullopt;
    return pending.first();
}

QList<MediaEntry> AppSession::pendingSelectableEntries() const
{
    QList<MediaEntry> pending;
    const auto active = m_service.activeDownloads();
    for (const RoutedEntry &routed : m_service.resolvedEntries()) {
        if (routed.urlOnly || routed.processed)
            continue;
        if (routed.sourceGroup >= 0) {
            if (!routed.routes.isEmpty() && !active.contains(dedupeKey(routed.entry)))
                pending.append(routed.entry);
            continue;
        }
        const bool taken = std::ranges::any_of(m_taken, [&routed](const RoutedEntry &other) {
            return sameDedupeKey(other.entry, routed.entry);
        });
        if (!taken)
            pending.append(routed.entry);
    }
    return pending;
}

bool AppSession::pinFormatsFor(const MediaEntry &entry) const
{
    if (m_tier.mediaType != MediaType::Video || !entry.tierFormats.contains(m_tier.quality))
        return false;
    // 单条批：派发的就是待挑那一条（解析窗点下载 / 下载所选 / Smart Mode 单条直下）。
    if (const auto sole = soleSelectableEntry(); sole && sameDedupeKey(*sole, entry))
        return true;
    // 重试路：认派发时记下的承诺（takeEntries 把标记随领走行记住），不事后反推——
    // 批量领走的行标记是假，入库 prune 与新批待挑都改不了它当初有没有做过显示承诺。
    return entry.pinTierFormats;
}

bool AppSession::qualityTierDetailsEnhanced() const
{
    return m_tier.mediaType == MediaType::Video && soleSelectableEntry().has_value();
}

QStringList AppSession::qualityTierDetails() const
{
    const auto sole = soleSelectableEntry();
    const bool enhance = qualityTierDetailsEnhanced();
    QStringList details;
    const QStringList labels = octograb::qualityTierLabels();
    for (int index = 0; index < labels.size(); ++index) {
        // 灰档原因优先：附注与原因同槽（ComboBox detailTexts），灰项不许换字。
        const QString reason = m_qualityReasons.value(index);
        if (!reason.isEmpty()) {
            details << reason;
            continue;
        }
        const auto quality = qualityTierAt(index);
        if (!enhance || !quality) {
            details << QString();
            continue;
        }
        const auto candidate = sole->tierFormats.constFind(*quality);
        details << (candidate != sole->tierFormats.constEnd() ? tierFormatDetail(*candidate)
                                                              : QString());
    }
    return details;
}

// 设置窗那一节显示的是持久化的偏好，不是工具条上的当前选择：两者常常不是同一个值
//（当前选择被这一批链接的可用性改过），把它们混成一个属性，用户就会看到设置窗
// 跟着他粘的链接变。
int AppSession::defaultMediaTypeIndex() const
{
    return mediaTypeIndexFor(m_defaultTier.mediaType);
}

int AppSession::defaultQualityTierIndex() const
{
    return qualityTierIndexFor(m_defaultTier.quality);
}

QStringList AppSession::categoryLabels() const
{
    return EntryListModel::categoryLabels();
}

int AppSession::categoryIndex() const
{
    return m_categoryIndex;
}

QString AppSession::searchText() const
{
    return m_searchText;
}

int AppSession::selectedCount() const
{
    return m_batchModel.selectedCount();
}

QVariantMap AppSession::spacePreview() const
{
    if (!resolveWindowVisible() || !selectedCount())
        return {{"text", QString()}, {"insufficient", false}};
    auto requests = m_batchModel.selectedRequests();
    for (auto &request : requests)
        request.entry.requestedSubtitles = subtitleRequestsFor(request.entry);
    const auto space = m_service.previewSpace(requests, m_tier, m_format);
    QStringList parts;
    if (space.libraryBytes > 0) {
        parts << tr("预计入库 %1").arg(formatBytes(space.libraryBytes));
        if (!space.sharedVolume || space.stagingBytes != space.libraryBytes)
            parts << tr("临时峰值约 %1").arg(formatBytes(space.stagingBytes));
    }
    if (space.unknownCount)
        parts << tr("%1 项大小未知").arg(space.unknownCount);
    if (space.stagingAvailable >= 0)
        parts << (space.sharedVolume ? tr("同卷可用 %1") : tr("临时区可用 %1"))
                     .arg(formatBytes(space.stagingAvailable));
    if (!space.sharedVolume && space.libraryAvailable >= 0)
        parts << tr("库可用 %1").arg(formatBytes(space.libraryAvailable));
    return {{"text", parts.join(tr(" · "))}, {"insufficient", space.insufficient()}};
}

int AppSession::selectableRowCount() const
{
    return m_batchModel.selectableRowCount();
}

bool AppSession::allVisibleSelected() const
{
    return m_batchModel.allVisibleSelected();
}

bool AppSession::someVisibleSelected() const
{
    return m_batchModel.someVisibleSelected();
}

bool AppSession::selectionBarVisible() const
{
    // 即使搜索无匹配，也要能看见隐藏项的选择总数并提交。
    return selectableRowCount() > 0;
}

bool AppSession::smartMode() const
{
    return m_smartMode;
}

bool AppSession::resolveWindowVisible() const
{
    return m_resolveWindowVisible;
}

QString AppSession::resolveWindowTitle() const
{
    if (groupedPreview())
        return QStringLiteral("下载预览 · %1 个来源").arg(m_service.resolveGroups().size());
    if (resolving())
        return QStringLiteral("正在解析…");
    // 合集标题来自后端输出：一批条目来自同一个合集，取第一个报了的。
    for (const RoutedEntry &routed : m_service.resolvedEntries()) {
        if (routed.entry.collection && !routed.entry.collection->title.isEmpty())
            return routed.entry.collection->title;
    }
    // 没有合集标题（单条链接、或后端没报）退到链接原文。
    return m_resolveUrlText;
}

QString AppSession::resolveFailureReason() const
{
    return m_service.resolveFailureReason();
}

bool AppSession::resolveAllProcessed() const
{
    return !resolving() && resolveFailureReason().isEmpty()
           && !m_service.resolvedEntries().isEmpty() && selectableRowCount() == 0;
}

bool AppSession::resolveChipVisible() const
{
    return !m_resolveWindowVisible && hasPendingPreview();
}

bool AppSession::hasPendingPreview() const
{
    return m_windowResolve && (resolving() || m_batchModel.hasRows() || hasResolveFailure());
}

bool AppSession::hasResolveFailure() const
{
    return std::ranges::any_of(m_service.resolveGroups(), [](const ResolveGroup &group) {
        return !group.failure.isEmpty();
    });
}

QString AppSession::resolveChipLabel() const
{
    if (resolving())
        return QStringLiteral("正在解析…");
    if (hasResolveFailure())
        return groupedPreview() && selectableRowCount() > 0
            ? QStringLiteral("解析失败 · 待挑选 %1 条").arg(selectableRowCount())
            : QStringLiteral("解析失败");
    if (groupedPreview() && !selectableRowCount())
        return QStringLiteral("查看解析结果");
    return QStringLiteral("待挑选 %1 条").arg(selectableRowCount());
}

QString AppSession::resolveChipTone() const
{
    if (resolving())
        return QStringLiteral("accent");
    if (hasResolveFailure())
        return QStringLiteral("danger");
    return QStringLiteral("neutral");
}

QString AppSession::batchSearchText() const
{
    return m_batchSearchText;
}

bool AppSession::settingsWindowVisible() const
{
    return m_settingsWindowVisible;
}

int AppSession::settingsCategoryIndex() const
{
    return m_settingsCategoryIndex;
}

QStringList AppSession::settingsCategoryLabels() const
{
    return kSettingsCategoryLabels;
}

bool AppSession::resolveUrl(const QString &pastedText)
{
    setNotice(QString());

    const auto urls = extractHttpUrls(pastedText);
    if (!urls.isEmpty())
        return resolveLinks(urls);
    // fromUserInput 会补 scheme：粘进来的常常是 "youtu.be/xxx" 这种没头的。
    const QUrl url = QUrl::fromUserInput(pastedText.trimmed());
    if (!url.isValid()) {
        setNotice(QStringLiteral("这不是一条可用的链接。检查是不是少粘了一段。"));
        return false;
    }
    return resolveLinks({url});
}

bool AppSession::resolveLinks(const QList<QUrl> &urls)
{
    if (hasPendingPreview()) {
        if (!m_service.appendUrls(urls))
            return false;
        reopenResolveWindow();
        return true;
    }
    const bool grouped = urls.size() > 1;
    const bool directInjection = !grouped && m_service.resolveIsDirectInjection(urls.first());
    // 直投及部分错误会同步返回，开始解析前先确定窗口归属。
    m_resolveUrlText = urls.first().toString();
    m_windowResolve = !directInjection;
    if (!m_service.resolveUrls(urls)) {
        setNotice(QStringLiteral("没有后端能处理这条链接。检查它指向的平台是否受支持。"));
        return false;
    }
    // 仅新批清词，追加沿用现有搜索、选择和字幕。
    setBatchSearchText(QString());
    // 字幕勾选同理（票 05）：新批零勾选，不记历史（照批量勾选政策）。
    if (!m_subtitleSelection.isEmpty()) {
        m_subtitleSelection.clear();
        emit subtitleSelectionChanged();
    }
    if (directInjection) {
        setResolveWindowVisible(false);
        return true;
    }
    if (!resolving())
        return true; // 同步结果已由 resolvingChanged 处理。
    // 智能模式单链接只通过芯片报告进度，其余情况立即开窗。
    if (m_smartMode && !grouped)
        setResolveWindowVisible(false);
    else
        reopenResolveWindow();
    return true;
}

QString AppSession::webProxyUrl() const
{
    if (!m_proxyEnabled || !proxyConfigured())
        return {};
    return ytdlp::proxyUrlFor(m_proxyType, m_proxyHost, m_proxyPort, {}, {}).value_or(QString());
}

QString AppSession::clipboardUrl() const
{
    return extractFirstHttpUrl(QGuiApplication::clipboard()->text());
}

QString AppSession::failedResolveUrl() const
{
    return resolveFailureReason().isEmpty() ? QString() : m_resolveUrlText;
}

QVariantMap AppSession::webRecoveryInfo(const QString &key) const
{
    return m_model.webRecoveryInfo(key);
}

QString AppSession::replacePlaylist(const QString &key, const QString &address)
{
    WebMedia media;
    media.discovered = false;
    media.url = QUrl(address.trimmed(), QUrl::StrictMode);
    if (!media.validSource())
        return tr("地址无效。请粘贴一条 HTTP 或 HTTPS 的 M3U8 链接。");
    return m_service.replaceWebSource(key, media) ? QString() : tr("原任务已变化。请返回队列核对。");
}

QString AppSession::downloadWebVideo(const QVariantMap &candidate, int type, int quality,
                                     int container, int codec, int audioFormat,
                                     const QString &audioLanguage, const QString &replaceKey)
{
    const auto text = [&candidate](const char *key) {
        return candidate.value(QString::fromLatin1(key)).toString().trimmed();
    };
    if (!text("restricted").isEmpty())
        return text("restricted");
    const auto tier = tierSelection(type, quality);
    const auto target = containerFormatAt(container);
    const auto video = videoCodecAt(codec);
    const auto audio = audioFormatAt(audioFormat);
    static const QRegularExpression language(QStringLiteral("^[a-zA-Z0-9_-]{1,35}$"));
    if (!tier || !target || !video || !audio
        || (!audioLanguage.isEmpty() && !language.match(audioLanguage).hasMatch()))
        return QStringLiteral("下载选项无效。请重新选择。");

    WebMedia media;
    media.url = QUrl(text("url"));
    media.page = QUrl(text("source"));
    media.cookie = text("cookie");
    media.userAgent = text("userAgent").simplified();
    media.audioLanguage = audioLanguage;
    media.tier = *tier;
    media.format = {*target, *video};
    if (!media.validSource()
        || (text("protocol") != QStringLiteral("HLS") && text("protocol") != QStringLiteral("MP4")))
        return QStringLiteral("无法使用这个视频地址。请刷新网页。");

    for (const auto &row : std::as_const(m_taken)) {
        if (dedupeKey(row.entry) != replaceKey && row.entry.web && row.entry.web->url == media.url)
            return QStringLiteral("这个视频已在列表中。请在原任务上重试。");
    }
    if (!replaceKey.isEmpty())
        return m_service.replaceWebSource(replaceKey, media) ? QString() : tr("原任务已变化。请返回队列核对。");

    MediaEntry entry;
    entry.web = media;
    entry.platform = media.page.host();
    entry.author = entry.platform;
    entry.sourceUrl = media.requestSource();
    entry.contentId = QStringLiteral("web-") + QString::fromLatin1(
        QCryptographicHash::hash(media.url.toEncoded(), QCryptographicHash::Sha256).toHex().left(24));
    entry.title = text("title");
    if (entry.title.isEmpty() || entry.title.contains(QStringLiteral("://")))
        entry.title = entry.platform;
    entry.mediaType = tier->mediaType;
    if (entry.mediaType == MediaType::Audio)
        entry.requestedAudioFormat = *audio;
    const auto seconds = candidate.value(QStringLiteral("duration")).toLongLong();
    if (seconds > 0)
        entry.durationSeconds = seconds;
    if (!m_service.download(entry, *tier, BackendId::YtDlp, media.format))
        return QStringLiteral("视频已入库、正在下载或后端不可用。请检查下载列表。");
    return {};
}

bool AppSession::pasteAndResolve()
{
    const auto urls = extractHttpUrls(QGuiApplication::clipboard()->text());
    if (urls.isEmpty()) {
        setNotice(QStringLiteral("剪贴板里没有链接。先复制一条视频链接再点。"));
        return false;
    }
    setNotice(QString());
    return resolveLinks(urls);
}

bool AppSession::download(int row)
{
    if (const auto retry = m_model.retryRequestAt(row))
        return !m_service.downloadBatch({*retry}, {}).isEmpty();
    const auto entry = m_model.entryAt(row);
    if (!entry)
        return false;
    MediaEntry dispatched = *entry;
    dispatched.pinTierFormats = pinFormatsFor(dispatched);
    // 取消后重新下载算新请求，普通音频格式由服务在入队时统一补齐。
    if (!dispatched.web || !dispatched.web->discovered)
        dispatched.requestedAudioFormat.reset();
    // 用户在出处那一格换选过后端就照他选的走（覆盖）；没换选、或这一行压根没有候选
    // （已入库的条目）就交给服务层按路由表决定。
    return m_service.download(dispatched, m_tier, m_model.backendChoiceAt(row), m_format);
}

bool AppSession::pauseDownload(int row)
{
    const auto entry = m_model.entryAt(row);
    return entry && m_service.pauseDownload(entry->platform, entry->contentId);
}

bool AppSession::restartOnResume(int row) const
{
    const auto entry = m_model.entryAt(row);
    return entry && entry->web.has_value();
}

bool AppSession::resumeDownload(int row)
{
    const auto entry = m_model.entryAt(row);
    if (!entry)
        return false;
    const bool restart = entry->web.has_value();
    if (!m_service.resumeDownload(entry->platform, entry->contentId))
        return false;
    if (restart)
        setNotice(QStringLiteral("无法确认视频内容未变，已从头下载。"));
    return true;
}

void AppSession::toggleSelected(int row, bool selected)
{
    m_batchModel.setSelected(row, selected);
}

void AppSession::setAllSelected(bool selected)
{
    m_batchModel.setAllVisibleSelected(selected);
}

void AppSession::invertSelection()
{
    m_batchModel.invertVisibleSelection();
}

bool AppSession::downloadSelected()
{
    QList<DownloadRequest> requests = m_batchModel.selectedRequests();
    if (requests.isEmpty())
        return false;
    for (DownloadRequest &request : requests) {
        request.entry.pinTierFormats = pinFormatsFor(request.entry);
        // 字幕勾选在派发点落成这一条点名的语言（票 05）：重试认领走时记下的那份。
        request.entry.requestedSubtitles = subtitleRequestsFor(request.entry);
    }

    setNotice(QString());
    if (m_service.downloadBatch(requests, m_tier, m_format).isEmpty()) {
        setNotice(QStringLiteral("没有新增下载。请检查任务是否已在队列中或缺少可用后端。"));
        return false;
    }
    return true;
}

bool AppSession::downloadBatchRow(int row)
{
    if (groupedPreview())
        return false;
    const auto entry = m_batchModel.entryAt(row);
    if (!entry)
        return false;
    MediaEntry dispatched = *entry;
    dispatched.pinTierFormats = pinFormatsFor(dispatched);
    dispatched.requestedSubtitles = subtitleRequestsFor(dispatched);
    return m_service.download(dispatched, m_tier, m_batchModel.backendChoiceAt(row), m_format);
}

void AppSession::enqueueAccepted(const QList<DownloadRequest> &accepted)
{
    takeEntries(accepted);
    syncModels();
    // 只把真收下的那些行标成排队中：downloadBatch 会丢掉没有后端接的条目，
    // 把没被收下的行也标成排队中，它就会永远停在那一态。
    m_model.markQueuedFor(accepted);
    // 行全被下载领走时窗口自动藏（勾部分下载时走的走、留的留，窗口不动）。
    if (!groupedPreview() && m_batchModel.selectableRowCount() == 0)
        setResolveWindowVisible(false);
}

void AppSession::setBatchBackendChoice(int row, int choice)
{
    m_batchModel.setBackendChoice(row, choice);
}

void AppSession::setBatchSearchText(const QString &text)
{
    const QString trimmed = text.trimmed();
    if (m_batchSearchText == trimmed)
        return;
    m_batchSearchText = trimmed;
    m_batchModel.setSearchText(trimmed);
    emit batchSearchTextChanged();
}

void AppSession::clearPreview()
{
    m_windowResolve = false;
    m_resolveUrlText.clear();
    setResolveWindowVisible(false);
    m_service.clearPreview();
    setBatchSearchText({});
    m_subtitleSelection.clear();
    emit subtitleSelectionChanged();
}

void AppSession::hideResolveWindow()
{
    setResolveWindowVisible(false);
}

void AppSession::reopenResolveWindow()
{
    setResolveWindowVisible(true);
    emit resolveWindowRaiseRequested();
}

void AppSession::setResolveWindowVisible(bool visible)
{
    if (m_resolveWindowVisible == visible)
        return;
    m_resolveWindowVisible = visible;
    emit resolveWindowChanged();
}

void AppSession::showSettingsWindow()
{
    setSettingsWindowVisible(true);
    emit settingsWindowRaiseRequested();
}

void AppSession::showSettingsCategory(const QString &key)
{
    const int index = settingsCategoryIndexForKey(key);
    if (index < 0)
        return;
    setSettingsCategoryIndex(index);
    setSettingsWindowVisible(true);
    emit settingsWindowRaiseRequested();
}

void AppSession::hideSettingsWindow()
{
    setSettingsWindowVisible(false);
}

void AppSession::setSettingsCategoryIndex(int index)
{
    if (m_settingsCategoryIndex == index)
        return;
    m_settingsCategoryIndex = index;
    emit settingsWindowChanged();
}

void AppSession::setSettingsWindowVisible(bool visible)
{
    if (m_settingsWindowVisible == visible)
        return;
    m_settingsWindowVisible = visible;
    emit settingsWindowChanged();
}

QVariantMap AppSession::queueSummary() const
{
    const auto summary = m_service.queueSummary();
    return {{"running", summary.running}, {"waiting", summary.waiting},
            {"paused", summary.paused}, {"failed", summary.failed},
            {"awaitingConsent", summary.awaitingConsent}};
}

bool AppSession::saveAndShutdown(bool allowUnsaved)
{
    if (!m_service.saveAndShutdown(allowUnsaved))
        return false;
    stopOwnedProcesses(m_probe);
    stopOwnedProcesses(*this);
    m_wechat.shutdown();
    return true;
}

void AppSession::setCloseAction(const QString &action)
{
    if (action == m_closeAction || (action != "ask" && action != "tray" && action != "save"))
        return;
    m_closeAction = action;
    storeValue(QString::fromLatin1(kKeyCloseAction), action);
    emit closeActionChanged();
}

void AppSession::setQueueNotifications(bool enabled)
{
    if (enabled == m_queueNotifications)
        return;
    m_queueNotifications = enabled;
    QSettings().setValue(QString::fromLatin1(kKeyQueueNotifications), enabled);
    emit queueNotificationsChanged();
}

void AppSession::setAutoResumeDownloads(bool enabled)
{
    if (m_autoResumeDownloads == enabled)
        return;
    m_autoResumeDownloads = enabled;
    QSettings().setValue(QString::fromLatin1(kKeyAutoResume), enabled);
    emit autoResumeDownloadsChanged();
}

void AppSession::setSmartMode(bool enabled)
{
    if (m_smartMode == enabled)
        return;

    m_smartMode = enabled;
    if (groupedPreview())
        syncGroupedPreview();
    QSettings().setValue(QString::fromLatin1(kKeySmartMode), enabled);
    emit smartModeChanged();
}

QStringList AppSession::subtitleLanguages() const
{
    QStringList languages;
    for (const MediaEntry &entry : pendingSelectableEntries()) {
        for (const QString &language : entry.subtitleCandidates) {
            if (!languages.contains(language))
                languages.append(language);
        }
    }
    languages.sort();
    return languages;
}

QStringList AppSession::subtitleMenuLabels() const
{
    QStringList labels;
    for (const QString &language : subtitleLanguages())
        labels << subtitleLanguageMenuItem(language);
    return labels;
}

QStringList AppSession::subtitleSelection() const
{
    return m_subtitleSelection;
}

QString AppSession::subtitleSummary() const
{
    return subtitleSelectionSummary(m_subtitleSelection);
}

bool AppSession::subtitleSelectVisible() const
{
    // 音频时字幕盒整体缺席（照票 04「类型=音频一律纯档位名」先例：不装样子）。
    return m_tier.mediaType == MediaType::Video && !subtitleLanguages().isEmpty();
}

QStringList AppSession::subtitlePresetLabels() const
{
    return octograb::subtitlePresetLabels();
}

int AppSession::subtitlePresetIndex() const
{
    return static_cast<int>(m_subtitlePreset);
}

bool AppSession::embedSubtitles() const
{
    return m_embedSubtitles;
}

bool AppSession::embedSubtitlesEnabled() const
{
    // 只看 ffmpeg（嵌入没有「类型=音频」那条会话原因：音频条目压根不参与，
    // 开关是对「将来的视频下载」说的，照默认档位不灰的先例）。
    return m_service.formatSupport().supported;
}

QString AppSession::embedSubtitlesReason() const
{
    return m_service.formatSupport().reason;
}

// ---- 连接（v0.3 票 08）----

bool AppSession::proxyEnabled() const
{
    return m_proxyEnabled;
}

bool AppSession::proxyConfigured() const
{
    // 只有合法值才提交得进来（A 案），所以「配好过」= 地址与端口都非空。
    return !m_proxyHost.isEmpty() && !m_proxyPort.isEmpty();
}

QStringList AppSession::proxyTypeLabels() const
{
    return {QStringLiteral("HTTP"), QStringLiteral("HTTPS"), QStringLiteral("SOCKS5")};
}

int AppSession::proxyTypeIndex() const
{
    return static_cast<int>(m_proxyType);
}

QString AppSession::proxyHost() const
{
    return m_proxyHost;
}

QString AppSession::proxyPort() const
{
    return m_proxyPort;
}

QString AppSession::proxyUser() const
{
    return m_proxyUser;
}

QString AppSession::proxyPassword() const
{
    return m_proxyPassword;
}

QString AppSession::proxyError() const
{
    if (!m_proxyHostError.isEmpty() && !m_proxyPortError.isEmpty())
        return m_proxyHostError + QLatin1Char(' ') + m_proxyPortError;
    return m_proxyHostError.isEmpty() ? m_proxyPortError : m_proxyHostError;
}

QString AppSession::proxyTestLabel() const
{
    if (m_proxyTestKey == QLatin1StringView{"testing"})
        return QStringLiteral("正在测试连接…");
    if (m_proxyTestKey == QLatin1StringView{"ok"} || m_proxyTestKey == QLatin1StringView{"failed"})
        return m_proxyTestDetail;
    return QStringLiteral("尚未测试。配好后点「测试连接」验证代理。");
}

QString AppSession::proxyTestTone() const
{
    if (m_proxyTestKey == QLatin1StringView{"ok"})
        return QStringLiteral("success");
    if (m_proxyTestKey == QLatin1StringView{"failed"})
        return QStringLiteral("danger");
    if (m_proxyTestKey == QLatin1StringView{"testing"})
        return QStringLiteral("accent");
    return QStringLiteral("muted");
}

bool AppSession::proxyTestEnabled() const
{
    return proxyConfigured() && m_proxyTestKey != QLatin1StringView{"testing"};
}

QStringList AppSession::maxConcurrentLabels() const
{
    QStringList labels;
    for (int value = 1; value <= 8; ++value)
        labels.append(QString::number(value));
    return labels;
}

int AppSession::maxConcurrentIndex() const
{
    return m_maxConcurrent - 1;
}

QString AppSession::limitRate() const
{
    return m_limitRate;
}

QString AppSession::limitRateError() const
{
    return m_limitRateError;
}

QStringList AppSession::namingPresetLabels() const
{
    QStringList labels;
    for (const NamingPreset &preset : namingPresets())
        labels.append(preset.label);
    labels.append(QStringLiteral("自定义"));
    return labels;
}

int AppSession::namingPresetIndex() const
{
    return namingPresetIndexForPattern(m_service.library().namingPattern());
}

QString AppSession::namingPattern() const
{
    return m_service.library().namingPattern();
}

QString AppSession::namingPatternError() const
{
    return m_namingPatternError;
}

QStringList AppSession::directoryRuleLabels() const
{
    QStringList labels;
    for (const DirectoryRulePreset &preset : directoryRules())
        labels.append(preset.label);
    return labels;
}

int AppSession::directoryRuleIndex() const
{
    return directoryRuleIndexForRule(m_service.library().directoryRule());
}

QVariantList AppSession::archivePreviews() const
{
    // 活预览：草稿合法跟草稿走（键入即时更新），非法回落生效值——不产出半截路径。
    const QString pattern = validateNamingPattern(m_namingDraft)
                                ? m_service.library().namingPattern()
                                : m_namingDraft;
    const QStringList paths =
        archivePreviewPaths(pattern, m_service.library().directoryRule());
    return {QVariantMap{{"label", QStringLiteral("字段齐全")}, {"path", paths.value(0)}},
            QVariantMap{{"label", QStringLiteral("缺值")}, {"path", paths.value(1)}}};
}

QString AppSession::previewProxy() const
{
    QString proxyUrl;
    if (m_proxyEnabled && proxyConfigured()) {
        proxyUrl = ytdlp::proxyUrlFor(m_proxyType, m_proxyHost, m_proxyPort,
                                      m_proxyUser, m_proxyPassword)
                       .value_or(QString());
    }
    return proxyUrl;
}

void AppSession::applyConnectionSettings()
{
    const auto proxyUrl = previewProxy();
    m_adapter.setProxyUrl(proxyUrl);
    m_adapter.setLimitRate(m_limitRate);
}

void AppSession::clearProxyTest()
{
    ++m_proxyConfigRevision;
    m_proxyTestKey = QStringLiteral("untested");
    m_proxyTestDetail.clear();
}

void AppSession::setProxyEnabled(bool enabled)
{
    // 从未配好过时拒绝：开了代理却静默直连是隐私泄漏式失败（定案 5）。
    if (enabled && !proxyConfigured())
        return;
    if (enabled == m_proxyEnabled)
        return;
    m_proxyEnabled = enabled;
    QSettings().setValue(QString::fromLatin1(kKeyProxyEnabled), enabled);
    applyConnectionSettings();
    emit proxyChanged();
}

void AppSession::setProxyTypeIndex(int index)
{
    if (index < 0 || index > 2 || index == static_cast<int>(m_proxyType))
        return;
    m_proxyType = static_cast<ytdlp::ProxyType>(index);
    storeValue(QString::fromLatin1(kKeyProxyType), ytdlp::proxyTypeName(m_proxyType));
    clearProxyTest();
    applyConnectionSettings();
    emit proxyChanged();
}

bool AppSession::commitProxyHost(const QString &host)
{
    const QString trimmed = host.trimmed();
    // A 案：地址空/夹空白不提交不持久化，保留上次合法值生效。校验与 URL 构造同一处
    //（proxyUrlFor），端口用占位合法值——这里只裁地址这一维。
    if (!ytdlp::proxyUrlFor(m_proxyType, trimmed, QStringLiteral("1"), QString(), QString())) {
        m_proxyHostError = QStringLiteral("代理地址不能为空或含空格，这次修改没有保存。");
        emit proxyChanged();
        return false;
    }
    m_proxyHostError.clear();
    if (trimmed != m_proxyHost) {
        m_proxyHost = trimmed;
        storeValue(QString::fromLatin1(kKeyProxyHost), trimmed);
        clearProxyTest();
        applyConnectionSettings();
    }
    emit proxyChanged();
    return true;
}

bool AppSession::commitProxyPort(const QString &port)
{
    const QString trimmed = port.trimmed();
    if (!ytdlp::proxyUrlFor(m_proxyType, QStringLiteral("127.0.0.1"), trimmed,
                            QString(), QString())) {
        m_proxyPortError = QStringLiteral("端口要是 1–65535 的数字，这次修改没有保存。");
        emit proxyChanged();
        return false;
    }
    m_proxyPortError.clear();
    if (trimmed != m_proxyPort) {
        m_proxyPort = trimmed;
        storeValue(QString::fromLatin1(kKeyProxyPort), trimmed);
        clearProxyTest();
        applyConnectionSettings();
    }
    emit proxyChanged();
    return true;
}

void AppSession::commitProxyUser(const QString &user)
{
    // 账密不修剪：真实凭证的首尾空格不能被静默改写（其余键走 storedValue 的修剪，
    // 这两个键的读侧也原样读）。空 = 无鉴权。
    if (user == m_proxyUser)
        return;
    m_proxyUser = user;
    storeValue(QString::fromLatin1(kKeyProxyUser), user);
    clearProxyTest();
    applyConnectionSettings();
    emit proxyChanged();
}

void AppSession::commitProxyPassword(const QString &password)
{
    if (password == m_proxyPassword)
        return;
    QSettings settings;
    if (!writeSecret(settings, QString::fromLatin1(kKeyProxyPassword), password)) {
        setSettingsWarning(QStringLiteral("无法安全保存代理密码。请检查 Windows 用户设置后重试。"));
        return;
    }
    m_proxyPassword = password;
    clearProxyTest();
    applyConnectionSettings();
    emit proxyChanged();
}

void AppSession::testProxyConnection()
{
    if (!proxyTestEnabled())
        return;
    m_proxyTestKey = QStringLiteral("testing");
    m_proxyTestDetail.clear();
    m_proxyTestRevision = m_proxyConfigRevision;
    emit proxyChanged();
    // 测的是已提交字段配出的代理，与启用开关无关：用户配好先测再启用是正常顺序。
    const QString proxyUrl =
        ytdlp::proxyUrlFor(m_proxyType, m_proxyHost, m_proxyPort, m_proxyUser, m_proxyPassword)
            .value_or(QString());
    m_proxyProbe.test(proxyUrl);
}

void AppSession::setMaxConcurrentIndex(int index)
{
    const int value = qBound(1, index + 1, 8);
    if (value == m_maxConcurrent)
        return;
    m_maxConcurrent = value;
    QSettings().setValue(QString::fromLatin1(kKeyMaxConcurrent), value);
    m_service.setMaxConcurrentDownloads(value);
    emit maxConcurrentChanged();
}

bool AppSession::commitLimitRate(const QString &text)
{
    const auto normalized = ytdlp::normalizeLimitRate(text);
    if (!normalized) {
        m_limitRateError =
            QStringLiteral("认不出这个限速写法。用纯数字或 K/M 后缀，如 500K 或 2M。");
        emit limitRateChanged();
        return false;
    }
    m_limitRateError.clear();
    if (*normalized != m_limitRate) {
        m_limitRate = *normalized;
        storeValue(QString::fromLatin1(kKeyLimitRate), m_limitRate);
        applyConnectionSettings();
    }
    emit limitRateChanged();
    return true;
}

void AppSession::setNamingPresetIndex(int index)
{
    const QList<NamingPreset> &presets = namingPresets();
    // 末项「自定义」是状态不是预设：选它不改模板（编辑框里是什么就继续是什么）。
    if (index < 0 || index >= presets.size())
        return;
    commitNamingPattern(presets.at(index).pattern);
}

bool AppSession::commitNamingPattern(const QString &text)
{
    // 复用票 03 校验（A 案）：非法当场红字、不生效不持久化，保留上次合法值。
    if (const auto error = validateNamingPattern(text)) {
        m_namingPatternError = *error;
        emit archiveChanged();
        return false;
    }
    m_namingPatternError.clear();
    m_namingDraft = text;
    // 合法即落盘（即使与生效值相同）：注册表被手改坏时启动回落默认，重提交同值也要写回自愈。
    storeValue(QString::fromLatin1(kKeyNamingPattern), text);
    if (text != m_service.library().namingPattern()) {
        m_service.setNamingPattern(text);
        // 任务详情预计路径随命名上下文刷新（票 04 接缝）；已落盘落点的任务不漂移。
        syncModels();
    }
    emit archiveChanged();
    return true;
}

void AppSession::previewNamingDraft(const QString &text)
{
    m_namingDraft = text;
    // 当场提示：非法草稿即时红字，改合法即清；不提交不持久化（生效值只经 commit 变）。
    m_namingPatternError = validateNamingPattern(text).value_or(QString());
    emit archiveChanged();
}

void AppSession::setDirectoryRuleIndex(int index)
{
    const QList<DirectoryRulePreset> &rules = directoryRules();
    if (index < 0 || index >= rules.size())
        return;
    const DirectoryRule rule = rules.at(index).rule;
    if (rule == m_service.library().directoryRule())
        return;
    storeValue(QString::fromLatin1(kKeyDirectoryRule), directoryRuleName(rule));
    m_service.setDirectoryRule(rule);
    syncModels();
    emit archiveChanged();
}

void AppSession::setSubtitleLanguageChecked(int index, bool checked)
{
    const QString language = subtitleLanguages().value(index);
    if (language.isEmpty())
        return;
    const bool contained = m_subtitleSelection.contains(language);
    if (contained == checked)
        return;
    if (checked)
        m_subtitleSelection.append(language);
    else
        m_subtitleSelection.removeAll(language);
    emit subtitleSelectionChanged();
}

void AppSession::setSubtitlePresetIndex(int index)
{
    if (index < 0 || index >= subtitlePresetLabels().size())
        return;
    const auto preset = static_cast<ytdlp::SubtitlePreset>(index);
    if (m_subtitlePreset == preset)
        return;
    m_subtitlePreset = preset;
    QSettings().setValue(QString::fromLatin1(kKeySubtitlePreset),
                         ytdlp::subtitlePresetName(preset));
    emit subtitlePresetChanged();
}

void AppSession::setEmbedSubtitles(bool embed)
{
    // ffmpeg 缺失时不收（与格式盒同一条理由：选了却兑现不了）。
    if (!embedSubtitlesEnabled() || m_embedSubtitles == embed)
        return;
    m_embedSubtitles = embed;
    m_service.setEmbedSubtitles(embed);
    QSettings().setValue(QString::fromLatin1(kKeyEmbedSubtitles), embed);
    emit embedSubtitlesChanged();
}

QStringList AppSession::subtitleRequestsFor(const MediaEntry &entry) const
{
    return previewSubtitles(entry, m_tier, groupedPreview() && m_smartMode,
                            m_subtitlePreset, m_subtitleSelection);
}

void AppSession::setMediaType(int index)
{
    const auto mediaType = mediaTypeAt(index);
    // 灰掉的项不收：界面上它点不动，但键盘那一路仍可能把它递上来，
    // 而"选了却兑现不了"正是票面要避免的那件事（spec 故事 13）。
    if (!mediaType || !m_service.mediaTypeSupport(*mediaType).supported)
        return;
    if (m_tier.mediaType == *mediaType)
        return;

    m_tier.mediaType = *mediaType;
    emit tierChanged();
    // 类型切音频时附注整体退场（票 04 决策 5）。
    emit qualityDetailsChanged();
    // 字幕盒的显隐判据含类型（票 05：音频整体缺席），visible 绑的是这一个通知。
    emit subtitleSelectionChanged();
    // 格式盒的菜单形状与盒面摘要含类型（票 06：音频换单级菜单），搭 formatChanged 一起换。
    emit formatChanged();
    // 格式盒可用性跟着刷（票 22 起只问 ffmpeg；类型切换不再改变亮灰，但重算一次无妨）。
    refreshFormatSupport();
}

void AppSession::setQualityTier(int index)
{
    const auto quality = qualityTierAt(index);
    if (!quality || !m_service.qualitySupport(*quality).supported)
        return;
    if (m_tier.quality == *quality)
        return;

    m_tier.quality = *quality;
    emit tierChanged();
    emit qualityDetailsChanged();
}

// ---- 格式选择（票 22，ADR-0014）----

QStringList AppSession::formatContainerLabels() const
{
    return containerFormatLabels();
}

QStringList AppSession::formatCodecLabels() const
{
    return videoCodecLabels();
}

int AppSession::formatContainerIndex() const
{
    return containerFormatIndexFor(m_format.container);
}

int AppSession::formatCodecIndex() const
{
    return videoCodecIndexFor(m_format.codec);
}

QString AppSession::formatSummary() const
{
    // 类型=音频时盒面显当前音频格式（单级菜单），否则显视频封装摘要。
    if (m_tier.mediaType == MediaType::Audio)
        return audioFormatSummary(m_audioFormat);
    return octograb::formatSummary(m_format);
}

bool AppSession::formatEnabled() const
{
    return m_formatReason.isEmpty();
}

QString AppSession::formatReason() const
{
    return m_formatReason;
}

QStringList AppSession::formatAudioLabels() const
{
    return audioFormatLabels();
}

int AppSession::formatAudioIndex() const
{
    return audioFormatIndexFor(m_audioFormat);
}

bool AppSession::formatAudioMode() const
{
    return m_tier.mediaType == MediaType::Audio;
}

void AppSession::setFormatContainer(int index)
{
    const auto container = containerFormatAt(index);
    if (!container || m_format.container == *container)
        return;
    // 灰掉的盒子不收（与档位同一条理由：键盘那一路仍可能递上来）。
    if (!formatEnabled())
        return;

    m_format.container = *container;
    storeValue(QString::fromLatin1(kKeyFormatContainer), containerFormatName(*container));
    m_service.setFormatSelection(m_format);
    emit formatChanged();
}

void AppSession::setFormatCodec(int index)
{
    const auto codec = videoCodecAt(index);
    if (!codec || m_format.codec == *codec)
        return;
    if (!formatEnabled())
        return;

    m_format.codec = *codec;
    storeValue(QString::fromLatin1(kKeyFormatCodec), videoCodecName(*codec));
    m_service.setFormatSelection(m_format);
    emit formatChanged();
}

void AppSession::setFormatAudio(int index)
{
    const auto format = audioFormatAt(index);
    if (!format || m_audioFormat == *format)
        return;
    // 灰掉的盒子不收（与视频格式同一条理由：键盘那一路仍可能递上来）。
    if (!formatEnabled())
        return;

    m_audioFormat = *format;
    storeValue(QString::fromLatin1(kKeyAudioFormat), audioFormatName(*format));
    m_service.setAudioFormat(m_audioFormat);
    emit formatChanged();
}

void AppSession::refreshFormatSupport()
{
    // 可用性只问服务层 ffmpeg 在不在（v0.3 票 06 起音频也参与转换，「类型=音频」那条
    // 灰掉原因退役）。缓存比对过再发通知（照档位原因列表的先例：批量下载期间每入库一条
    // 都会触发重算，次次发通知会让盒子白白重建）。
    const QString reason = m_service.formatSupport().reason;
    if (reason == m_formatReason)
        return;
    m_formatReason = reason;
    emit formatSupportChanged();
}

void AppSession::setDefaultMediaType(int index)
{
    const auto mediaType = mediaTypeAt(index);
    if (!mediaType || m_defaultTier.mediaType == *mediaType)
        return;

    m_defaultTier.mediaType = *mediaType;
    storeValue(QString::fromLatin1(kKeyTierMediaType), mediaTypeName(*mediaType));
    emit defaultTierChanged();
    adoptDefaultTier();
}

void AppSession::setDefaultQualityTier(int index)
{
    const auto quality = qualityTierAt(index);
    if (!quality || m_defaultTier.quality == *quality)
        return;

    m_defaultTier.quality = *quality;
    storeValue(QString::fromLatin1(kKeyTierQuality), qualityTierName(*quality));
    emit defaultTierChanged();
    adoptDefaultTier();
}

void AppSession::setBackendChoice(int row, int choice)
{
    m_model.setBackendChoice(row, choice);
}

void AppSession::setCategoryIndex(int index)
{
    const auto category = EntryListModel::categoryAt(index);
    // 认不出的下标不改状态：tab 递上来的下标是唯一输入，拿它去索引枚举表就会越界。
    if (!category || m_categoryIndex == index)
        return;

    m_categoryIndex = index;
    m_model.setCategory(*category);
    // 换分类即退出合集详情（v0.6 票 06）：详情只住在两个合集 tab 里，tab 状态保留。
    exitCollection();
    syncCollectionModel();
    emit categoryIndexChanged();
}

QStringList AppSession::sortLabels() const
{
    return EntryListModel::sortLabels();
}

int AppSession::sortOrderIndex() const
{
    return m_sortOrderIndex;
}

void AppSession::setSortOrderIndex(int index)
{
    const auto order = EntryListModel::sortOrderAt(index);
    if (!order || m_sortOrderIndex == index)
        return;

    m_sortOrderIndex = index;
    m_model.setSortOrder(*order);
    emit sortOrderIndexChanged();
}

void AppSession::setSearchText(const QString &text)
{
    if (m_searchText == text)
        return;

    m_searchText = text;
    m_model.setSearchText(text);
    // 合集实体行模型共享同一搜索词（v0.6 票 06）：列表态按合集标题过滤，详情态按条目过滤。
    m_collectionModel.setSearchText(text);
    emit searchTextChanged();
}

void AppSession::play(int row)
{
    const auto entry = m_model.entryAt(row);
    if (!entry || entry->libraryPath.isEmpty())
        return;

    // 交给系统的默认播放器：OctoGrab 不做播放，也不假装能替用户挑播放器。
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(entry->libraryPath)))
        setNotice(QStringLiteral("打不开这个文件。到库目录里看看它还在不在。"));
}

void AppSession::openContainingFolder(int row)
{
    const auto entry = m_model.entryAt(row);
    if (!entry || entry->libraryPath.isEmpty())
        return;

    // explorer 的 /select, 会在打开的窗口里选中这个条目；QDesktopServices 只能打开文件夹，
    // 几十条条目的库里让用户自己找等于没打开。"/select," 与路径要拆成两个参数，explorer 自己拼。
    QProcess::startDetached(QStringLiteral("explorer"),
                            {QStringLiteral("/select,"),
                             QDir::toNativeSeparators(entry->libraryPath)});
}

void AppSession::openLibraryDirectory()
{
    // 库目录在第一条内容入库时才建起来；还没建时 openUrl 会失败，如实说一句。
    if (!QDesktopServices::openUrl(QUrl::fromLocalFile(libraryDirectory())))
        setNotice(QStringLiteral("打不开库目录。它可能还没建起来——先下载一条内容。"));
}

bool AppSession::removeEntry(const QString &libraryPath)
{
    if (!m_service.removeFromLibrary(libraryPath)) {
        setNotice(QStringLiteral("删不掉这个文件。它可能正被别的程序占用，关掉再试一次。"));
        return false;
    }
    return true;
}

// ---- 设置窗 ----

void AppSession::installBackend(int row)
{
    const auto backend = m_backendCards.backendAt(row);
    if (!backend)
        return;
    // 不托管的后端（douyin-downloader）在这里什么都不发生：install 认不出它就返回。
    // 界面上那颗按钮本来也不会亮，这一层只是不把"点了没反应"变成崩溃。
    // yt-dlp 自己好好的、只缺合并依赖 ffmpeg 时只补 ffmpeg：重拉一遍 yt-dlp
    // 只是让用户多等一次四十兆，修的不是他点这颗按钮想修的那件事。
    if (*backend == BackendId::YtDlp
        && m_provisioner.supply(BackendId::YtDlp).state == SupplyState::Ready) {
        const SupplyState ffmpeg = m_provisioner.supply(BackendId::Ffmpeg).state;
        if (ffmpeg == SupplyState::NotInstalled || ffmpeg == SupplyState::Failed) {
            m_provisioner.install(BackendId::Ffmpeg);
            return;
        }
    }
    m_provisioner.install(*backend);
}

void AppSession::checkForBackendUpdates()
{
    setSettingsNotice(QStringLiteral("正在向上游查最新版…"));
    m_provisioner.checkForUpdates();
}

void AppSession::recheckBackend(int row)
{
    const auto backend = m_backendCards.backendAt(row);
    if (!backend)
        return;

    switch (*backend) {
    case BackendId::DouyinDownloader:
        refreshDouyinEnvironment();
        setSettingsNotice(QStringLiteral("重新检测完了。"));
        return;
    case BackendId::YtDlp:
        m_provisioner.rescan();
        refreshBackends();
        return;
    case BackendId::WxChannelsDownload:
        // 走 refreshBackends 而不是只重算卡片：可执行文件的路径也要跟着托管副本重扫一遍，
        // 不然刚装好的那一份要等到下一次供给变化才被认出来。
        m_provisioner.rescan();
        refreshBackends();
        return;
    case BackendId::Dtk:
        // dtk 没有供给可重扫，"重新检测"就是再测一次连接（卡上那颗按钮本来也只管这个）。
        testDtkConnection();
        return;
    case BackendId::Ffmpeg:
        return;
    }
}

void AppSession::startDouyinCookieLogin()
{
    const QString reason =
        startCookieLogin(m_douyinEnvironment.directory, m_douyinEnvironment.pythonExecutable);
    if (!reason.isEmpty()) {
        setSettingsWarning(reason);
        return;
    }
    // 那个终端窗口不归本程序管，什么时候登录完只有人知道，所以这里只说"已经拉起来了"，
    // 不装作能等到结果。终端里只有 ASCII 步骤（cmd 解析不了 .bat 里的 UTF-8 中文），
    // 中文的分步说明放在这句通知里，尤其是"登录完要回终端按回车"——不按就不写 cookie。
    emit cookieLoginStarted();
    setSettingsNotice(QStringLiteral("登录终端已经打开：在浏览器里扫码登录，然后回到那个终端按一次回车"
                                     "（不按回车 cookie 不会写入）。等它打印 Saved 再关窗，回这里点「重新检测」。"));
}

void AppSession::setYtdlpOverride(const QString &path)
{
    const QString trimmed = path.trimmed();
    if (trimmed == m_ytdlpOverride)
        return;

    m_ytdlpOverride = trimmed;
    storeValue(QString::fromLatin1(kKeyYtdlpOverride), trimmed);
    refreshBackends();
}

void AppSession::setDouyinDirectory(const QString &path)
{
    const QString trimmed = QDir::toNativeSeparators(path.trimmed());
    if (trimmed == m_douyinDirectory)
        return;

    m_douyinDirectory = trimmed;
    storeValue(QString::fromLatin1(kKeyDouyinDirectory), trimmed);
    m_probeDirectory = trimmed;
    refreshDouyinEnvironment();
    m_service.backendsChanged();
    emit backendsChanged();
}

void AppSession::setDtkAddress(const QString &address)
{
    const QString trimmed = address.trimmed();
    if (trimmed == m_dtkAddress)
        return;
    m_dtkAddress = trimmed;
    storeValue(QString::fromLatin1(kKeyDtkBaseUrl), trimmed);
    // 地址变了，上一次测试结论说的已经是旧地址：清回未测试，不拿旧结论冒充新地址的状态。
    m_dtkTestKey = QStringLiteral("untested");
    m_dtkTestDetail.clear();
    m_dtkVersion.clear();
    m_dtkAdapter.setConfiguration(m_dtkAddress, m_dtkApiKey);
    refreshBackendCards();
    emit backendsChanged();
}

void AppSession::setDtkApiKey(const QString &apiKey)
{
    const QString trimmed = apiKey.trimmed();
    if (trimmed == m_dtkApiKey)
        return;
    QSettings settings;
    if (!writeSecret(settings, QString::fromLatin1(kKeyDtkApiKey), trimmed)) {
        setSettingsWarning(QStringLiteral("无法安全保存 API key。请检查 Windows 用户设置后重试。"));
        return;
    }
    m_dtkApiKey = trimmed;
    m_dtkTestKey = QStringLiteral("untested");
    m_dtkTestDetail.clear();
    m_dtkVersion.clear();
    m_dtkAdapter.setConfiguration(m_dtkAddress, m_dtkApiKey);
    refreshBackendCards();
    emit backendsChanged();
}

void AppSession::testDtkConnection()
{
    if (m_dtkTestKey == QLatin1StringView{"testing"})
        return;
    m_dtkTestKey = QStringLiteral("testing");
    m_dtkTestDetail = QStringLiteral("正在测试连接…");
    refreshBackendCards();
    emit backendsChanged();
    m_dtkAdapter.testConnection();
}

QString AppSession::libraryFolderPath(const QUrl &folder) const
{
    return folder.isLocalFile() ? QDir::cleanPath(folder.toLocalFile()) : QString();
}

void AppSession::setLibraryDirectory(const QString &path, bool fromSettingsWindow)
{
    const QString trimmed = path.trimmed();
    if (trimmed.isEmpty() || trimmed == libraryDirectory())
        return;

    storeValue(QString::fromLatin1(kKeyLibraryDirectory), trimmed);
    m_service.setLibraryDirectory(trimmed);
    syncModels();
    emit libraryDirectoryChanged();
    // 换目录不搬文件，这件事得说出来：不说，用户会以为旧目录里那批跟着过来了。
    const QString message = QStringLiteral("库目录换好了，媒体文件没有跟着搬。旧目录里的条目要在原地找。");
    if (fromSettingsWindow)
        setSettingsNotice(message);
    else
        setNotice(message, QStringLiteral("accent"));
}

void AppSession::exportList(const QString &path)
{
    if (!m_service.exportLibrary(path)) {
        setSettingsWarning(QStringLiteral("导出没写成。检查保存位置是否可写。"));
        return;
    }
    setSettingsNotice(QStringLiteral("导出了 %1 条库条目。")
                          .arg(m_service.library().entries().size()));
}

void AppSession::importList(const QString &path)
{
    const auto imported = m_service.importLibrary(path);
    if (!imported.ok) {
        setSettingsWarning(imported.failureReason);
        return;
    }

    // 撞既有非库行（解析 / 在飞 / 失败 / 已导入）静默吸收：不生第二行、不覆盖其状态
    //（定案 4，行身份本来就是去重键）。服务层已吸收「已在库」，这里吸收「已在主列表/批次」。
    QSet<QString> existingKeys;
    for (const RoutedEntry &routed : m_taken)
        existingKeys.insert(dedupeKey(routed.entry));
    for (const RoutedEntry &routed : m_service.resolvedEntries())
        existingKeys.insert(dedupeKey(routed.entry));

    int added = 0;
    for (const RoutedEntry &routed : imported.entries) {
        const QString key = dedupeKey(routed.entry);
        if (existingKeys.contains(key))
            continue;
        existingKeys.insert(key);
        // 导入行住主列表待下载桶（m_taken）：与解析结果同待遇，走既有 sync 吸收与下载/重试。
        m_taken.append(routed);
        ++added;
    }
    syncModels();
    // 成功路也报三段计数（定案 5）；空文件 / 全吸收报 0 条不算失败。
    setSettingsNotice(QStringLiteral("导入 %1 条新条目，吸收 %2 条已在库，跳过 %3 条坏条目。")
                          .arg(added)
                          .arg(imported.absorbed)
                          .arg(imported.skipped));
}

void AppSession::setThemeMode(int mode)
{
    const int clamped = qBound(0, mode, 2);
    if (clamped == m_themeMode)
        return;

    m_themeMode = clamped;
    QSettings().setValue(QString::fromLatin1(kKeyThemeMode), clamped);
    applyThemeMode(clamped);
    emit themeModeChanged();
}

void AppSession::setRouteDefault(int row, int choice)
{
    const QStringList platforms = knownPlatforms();
    if (row < 0 || row >= platforms.size())
        return;

    const QString platform = platforms.at(row);
    const QList<BackendId> candidates =
        m_service.candidateBackends(sampleUrlForPlatform(platform));
    if (choice < 0 || choice >= candidates.size())
        return;

    const BackendId backend = candidates.at(choice);
    if (!m_service.setRouteDefault(platform, backend))
        return;

    // 存后端名而不是枚举下标：与 sidecar 里的出处同一个理由——下标一改顺序，
    // 存下来的偏好就全指错人。
    storeValue(QString::fromLatin1(kKeyRoutePrefix) + platform, backendName(backend));
    emit routeTableChanged();
}

void AppSession::acceptProvisioningOffer()
{
    m_provisioningOfferVisible = false;
    QSettings().remove(QString::fromLatin1(kKeyProvisioningDeclined));
    emit provisioningOfferChanged();
    m_provisioner.installMissing();
}

void AppSession::declineProvisioningOffer()
{
    m_provisioningOfferVisible = false;
    QSettings().setValue(QString::fromLatin1(kKeyProvisioningDeclined), true);
    emit provisioningOfferChanged();
}

void AppSession::copyText(const QString &text)
{
    if (text.isEmpty())
        return;
    QGuiApplication::clipboard()->setText(text);
    setSettingsNotice(QStringLiteral("命令已复制到剪贴板。"));
}

void AppSession::copyTaskText(const QString &text)
{
    if (text.isEmpty())
        return;
    QGuiApplication::clipboard()->setText(text);
    setNotice(QStringLiteral("已复制到剪贴板。"), QStringLiteral("accent"));
}

void AppSession::startWeChatProxy()
{
    // 提权确认对话框在界面上（ui.md：需要确认的走对话框——提权与改系统代理都在这一档），
    // 走到这里就是已经确认过了。失败不返回布尔值：那是异步的，结果由状态卡与顶部那句报。
    m_wechat.start();
}

void AppSession::stopWeChatProxy()
{
    // 已经停了就什么都不说：那时按钮本该是禁的，界面上判错了也不该冒出一句"停好了"。
    if (m_wechat.state() == ProxyState::Stopped)
        return;

    m_wechat.stop();
    if (m_wechat.state() == ProxyState::Stopped)
        setSettingsNotice(QStringLiteral("代理已停止。"));
}

void AppSession::refreshBackends()
{
    const QString path = resolveYtdlpPath();
    if (path != m_ytdlpPath) {
        m_ytdlpPath = path;
        m_ytdlpVersion.clear();
        // 路由与"哪个后端能用"跟着变：已经解析出来的那些行要重算出处那一格。
        m_service.backendsChanged();
        probeYtdlpVersion();
    }
    // ffmpeg 的供给状态会自己变（后台装完），不跟 yt-dlp 路径同变，所以每轮都递一遍。
    applyYtDlpPaths();
    // 格式盒子的亮灰跟着 ffmpeg 走（票 22）：装好的那一刻盒子亮起来，与抽帧补齐同一轮。
    refreshFormatSupport();
    // 托管副本刚装好（或升级完）时，微信那张卡上的起停那一行才亮得起来。
    m_wechat.setExecutablePath(m_provisioner.managedExecutable(BackendId::WxChannelsDownload));
    refreshBackendCards();
    emit backendsChanged();
}

void AppSession::applyYtDlpPaths()
{
    m_adapter.setExecutablePath(m_ytdlpPath);
    // 托管 yt-dlp 配托管 ffmpeg：下载参数带 --ffmpeg-location，合流不再依赖用户 PATH 上
    // 碰巧有没有 ffmpeg。生效的是用户自备那一份时递空串——它怎么找 ffmpeg 是它自己的事。
    QString ffmpeg;
    if (m_ytdlpPath == m_provisioner.managedExecutable(BackendId::YtDlp))
        ffmpeg = managedFfmpegOrEmpty();
    m_adapter.setFfmpegLocation(ffmpeg);

    // 首帧抽帧只认托管 ffmpeg（票 20，ADR-0012），与生效的是哪份 yt-dlp 无关：
    // 托管副本在就用、不在就算没有，不用 PATH 上用户自备的副本。缺失时服务层静默跳过，
    // 供给装好后的下一次 refreshBackends 会把真路径递进去，存量缺图行随之补齐。
    m_service.setFfmpegPath(managedFfmpegOrEmpty());
}

QString AppSession::managedFfmpegOrEmpty() const
{
    QString path = m_provisioner.managedExecutable(BackendId::Ffmpeg);
    if (!QFileInfo::exists(path))
        path.clear();
    return path;
}

void AppSession::refreshBackendCards()
{
    m_backendCards.sync(buildBackendCards(m_provisioner.supplies(),
                                          m_douyinEnvironment,
                                          m_ytdlpPath,
                                          m_ytdlpVersion,
                                          ytdlpFileAvailable(),
                                          WeChatProxyStatus{m_wechat.state(), m_wechat.detail(), m_wechat.ownsProxyProcess()},
                                          DtkCardStatus{m_dtkAddress, m_dtkApiKey, m_dtkTestKey,
                                                        m_dtkTestDetail, m_dtkVersion}));
}

void AppSession::refreshDouyinEnvironment()
{
    m_douyinEnvironment = detectDouyinEnvironment(m_douyinDirectory);
    // 解释器是按目录推出来的，所以目录与解释器要一起换：只换一个就会跑错 Python。
    m_douyinAdapter.setEnvironment(m_douyinDirectory, m_douyinEnvironment.pythonExecutable);
    m_probeDirectory = m_douyinDirectory;
    refreshBackendCards();
    emit backendsChanged();

    if (m_douyinEnvironment.probePending) {
        m_probe.run(m_douyinEnvironment.pythonExecutable,
                    m_douyinEnvironment.directory,
                    m_douyinEnvironment.requiredPackages);
    }
}

void AppSession::probeYtdlpVersion()
{
    if (m_versionProbe)
        return;
    // 托管副本在用时版本以安装清单为准（升级比较用的就是它），不必再起一次进程问：
    // 问了反而会在清单与文件对不上时给出两个互相打架的版本号。
    if (m_ytdlpPath == m_provisioner.managedExecutable(BackendId::YtDlp))
        return;
    if (!ytdlpFileAvailable()) {
        if (!m_ytdlpVersion.isEmpty()) {
            m_ytdlpVersion.clear();
            refreshBackendCards();
        }
        return;
    }

    m_versionProbe = new QProcess(this);
    m_versionProbe->setProgram(m_ytdlpPath);
    m_versionProbe->setArguments({QStringLiteral("--version")});

    connect(m_versionProbe,
            &QProcess::finished,
            this,
            [this](int, QProcess::ExitStatus) {
                const QByteArray output = m_versionProbe->readAllStandardOutput();
                m_versionProbe->deleteLater();
                m_versionProbe = nullptr;
                // 问不出版本不是错误：状态卡上省掉那一段就是了（ui.md：不显示"未知"）。
                m_ytdlpVersion = ytdlp::parseVersionOutput(output);
                refreshBackendCards();
                emit backendsChanged();
            });
    connect(m_versionProbe,
            &QProcess::errorOccurred,
            this,
            [this](QProcess::ProcessError error) {
                if (error != QProcess::FailedToStart)
                    return;
                m_versionProbe->deleteLater();
                m_versionProbe = nullptr;
            });

    m_versionProbe->start();
}

QString AppSession::resolveYtdlpPath() const
{
    // 取值顺序：设置项 → 环境变量 → 托管副本 → PATH。
    //
    // 托管副本排在 PATH 之前是有意的：PATH 上可能是包管理器装的一个 shim，
    // 它不跟着 OctoGrab 的升级检查走，排在前面就会让"有新版本"永远兑现不到实际用的那一份上。
    // 设置项与环境变量仍然优先——它们是显式覆盖，验收与临时切换都靠它们。
    if (!m_ytdlpOverride.isEmpty())
        return m_ytdlpOverride;

    const QString managed = m_provisioner.managedExecutable(BackendId::YtDlp);
    if (!managed.isEmpty())
        return managed;

    return QStandardPaths::findExecutable(QStringLiteral("yt-dlp"));
}

bool AppSession::ytdlpFileAvailable() const
{
    if (m_ytdlpPath.isEmpty())
        return false;
    // 存进来的可能是一个绝对路径，也可能是裸名字（QProcess 会在 PATH 上找它），
    // 两种都得判得出来，否则界面上会一直说「没找到」。
    return QFileInfo::exists(m_ytdlpPath)
           || !QStandardPaths::findExecutable(m_ytdlpPath).isEmpty();
}

void AppSession::applyThemeMode(int mode)
{
    // ui.md：选浅/深时调 setColorScheme()，选回跟随时调 unsetColorScheme()。
    // Theme 单例的 dark 绑的是 Qt.styleHints.colorScheme，它带 NOTIFY，所以切完不用重启窗口。
    QStyleHints *hints = QGuiApplication::styleHints();
    switch (mode) {
    case 1:
        hints->setColorScheme(Qt::ColorScheme::Light);
        break;
    case 2:
        hints->setColorScheme(Qt::ColorScheme::Dark);
        break;
    default:
        hints->unsetColorScheme();
        break;
    }
}

void AppSession::loadPersistedSettings()
{
    m_themeMode = qBound(0, QSettings().value(QString::fromLatin1(kKeyThemeMode), 0).toInt(), 2);
    applyThemeMode(m_themeMode);

    // 合集视图偏好（v0.6 票 07）：没存过默认列表；两个合集 tab 共用这一个键。
    m_collectionGridView =
        QSettings().value(QString::fromLatin1(kKeyCollectionGridView), false).toBool();

    // 「智能模式」默认开（票 16；v0.3 票 03）：没存过就是第一次用，按 ADR-0009 的默认走直下。
    // 旧键一次性迁移：读旧写新、删旧键——旧键留着会让注册表终态验收分不清哪份是真相。
    QSettings smartModeSettings;
    if (smartModeSettings.contains(QString::fromLatin1(kKeyAutoDownloadLegacy))) {
        m_smartMode = smartModeSettings.value(QString::fromLatin1(kKeyAutoDownloadLegacy)).toBool();
        smartModeSettings.setValue(QString::fromLatin1(kKeySmartMode), m_smartMode);
        smartModeSettings.remove(QString::fromLatin1(kKeyAutoDownloadLegacy));
    } else {
        m_smartMode =
            smartModeSettings.value(QString::fromLatin1(kKeySmartMode), true).toBool();
    }

    // 路由默认表：只恢复认得出来的后端名。认不出来的（枚举改了、或存过别的字符串）
    // 一律留在内置默认上，不猜。
    QSettings settings;
    const QStringList platforms = knownPlatforms();
    for (const QString &platform : platforms) {
        const QString stored =
            settings.value(QString::fromLatin1(kKeyRoutePrefix) + platform).toString();
        if (stored.isEmpty())
            continue;
        if (const auto backend = backendIdForName(stored))
            m_service.setRouteDefault(platform, *backend);
    }

    // 默认档位（票 06）同一条规则：认不出的名字不猜，留在内置默认上。
    if (const auto mediaType =
            mediaTypeForName(settings.value(QString::fromLatin1(kKeyTierMediaType)).toString()))
        m_defaultTier.mediaType = *mediaType;
    if (const auto quality =
            qualityTierForName(settings.value(QString::fromLatin1(kKeyTierQuality)).toString()))
        m_defaultTier.quality = *quality;
    // 当前选择从默认值起。不发通知：构造期间还没有人绑着这些属性，
    // 而可用性那两份列表由构造函数末尾的 refreshTierSupport() 一次成形。
    m_tier = m_defaultTier;

    // 格式选择（票 22）：认不出的名字不猜，留在内置默认（保持原样）上。
    if (const auto container = containerFormatForName(
            settings.value(QString::fromLatin1(kKeyFormatContainer)).toString()))
        m_format.container = *container;
    if (const auto codec = videoCodecForName(
            settings.value(QString::fromLatin1(kKeyFormatCodec)).toString()))
        m_format.codec = *codec;
    m_service.setFormatSelection(m_format);

    // 音频格式（v0.3 票 06）：认不出的名字不猜，留在内置默认（保持原样）上。
    if (const auto audioFormat = audioFormatForName(
            settings.value(QString::fromLatin1(kKeyAudioFormat)).toString()))
        m_audioFormat = *audioFormat;
    m_service.setAudioFormat(m_audioFormat);

    // 字幕（票 05）：预设认不出的名字不猜，留在「不下载」；嵌入开关默认关。
    if (const auto preset = ytdlp::subtitlePresetForName(
            settings.value(QString::fromLatin1(kKeySubtitlePreset)).toString()))
        m_subtitlePreset = *preset;
    m_embedSubtitles = settings.value(QString::fromLatin1(kKeyEmbedSubtitles), false).toBool();
    m_service.setEmbedSubtitles(m_embedSubtitles);

    // 连接（v0.3 票 08）：八键住 download 组。认不出的名字/值不猜，留在内置默认。
    // 地址+端口一起过一遍 proxyUrlFor 才认（注册表被手改坏时不发明半个配置）；
    // 启用位只在配好过时才认——杜绝「开了代理却静默直连」。
    if (const auto type = ytdlp::proxyTypeForName(
            settings.value(QString::fromLatin1(kKeyProxyType)).toString()))
        m_proxyType = *type;
    const QString proxyHost = storedValue(QString::fromLatin1(kKeyProxyHost));
    const QString proxyPort = storedValue(QString::fromLatin1(kKeyProxyPort));
    if (ytdlp::proxyUrlFor(m_proxyType, proxyHost, proxyPort, QString(), QString())) {
        m_proxyHost = proxyHost;
        m_proxyPort = proxyPort;
    }
    // 账密原样读（不修剪）：与提交侧同一条理由，真实凭证的首尾空格不被改写。
    m_proxyUser = settings.value(QString::fromLatin1(kKeyProxyUser)).toString();
    const auto password = readSecret(settings, QString::fromLatin1(kKeyProxyPassword));
    const auto apiKey = readSecret(settings, QString::fromLatin1(kKeyDtkApiKey));
    if (!password || !apiKey)
        setSettingsWarning(QStringLiteral("凭据读取或加密失败。请重新填写代理密码或 dtk API key。"));
    m_proxyPassword = password.value_or(QString());
    m_dtkApiKey = apiKey.value_or(QString()).trimmed();
    m_dtkAdapter.setConfiguration(m_dtkAddress, m_dtkApiKey);
    m_proxyEnabled = settings.value(QString::fromLatin1(kKeyProxyEnabled), false).toBool()
                     && proxyConfigured();
    m_maxConcurrent = qBound(1, settings.value(QString::fromLatin1(kKeyMaxConcurrent), 3).toInt(), 8);
    m_autoResumeDownloads = settings.value(QString::fromLatin1(kKeyAutoResume), false).toBool();
    const auto closeAction = settings.value(QString::fromLatin1(kKeyCloseAction)).toString();
    if (closeAction == "tray" || closeAction == "save")
        m_closeAction = closeAction;
    m_queueNotifications = settings.value(QString::fromLatin1(kKeyQueueNotifications), true).toBool();
    m_service.setMaxConcurrentDownloads(m_maxConcurrent);
    // 存的是规范化字符串；万一被手改成认不出的写法，按不限速处理，不猜。
    m_limitRate = ytdlp::normalizeLimitRate(storedValue(QString::fromLatin1(kKeyLimitRate)))
                      .value_or(QString());
    applyConnectionSettings();

    // 归档（v0.6 票 05）：命名模板与目录规则。模板经 setNamingPattern 前置校验，非法
    // （注册表被手改坏）不生效、留在内置默认；规则认不出的名字不猜，留在不分目录。
    const QString storedPattern = storedValue(QString::fromLatin1(kKeyNamingPattern));
    if (!storedPattern.isEmpty())
        m_service.setNamingPattern(storedPattern);
    if (const auto rule = directoryRuleForName(
            settings.value(QString::fromLatin1(kKeyDirectoryRule)).toString()))
        m_service.setDirectoryRule(*rule);
}

void AppSession::refreshTierSupport()
{
    // 格式盒子的可用性跟着一起刷（票 22）：解析出新批、路由表改了都走这里；
    // ffmpeg 到位/缺失走 refreshBackends 里那一发，类型切换走 setMediaType 里那一发。
    refreshFormatSupport();

    // 两个下拉的灰态与原因，与 labels 同序同长：空串 = 这一档可选。
    // 结论由服务层给（它持有路由表与适配器），原因是适配器翻译好的那一句，
    // 这一层一个字的文案都不写——与失败原因、状态卡上的 detail 同一个分工。
    QStringList typeReasons;
    const QStringList typeLabels = octograb::mediaTypeLabels();
    for (int index = 0; index < typeLabels.size(); ++index) {
        const auto mediaType = mediaTypeAt(index);
        typeReasons << (mediaType ? m_service.mediaTypeSupport(*mediaType).reason : QString());
    }
    QStringList qualityReasons;
    const QStringList qualityLabels = octograb::qualityTierLabels();
    for (int index = 0; index < qualityLabels.size(); ++index) {
        const auto quality = qualityTierAt(index);
        qualityReasons << (quality ? m_service.qualitySupport(*quality).reason : QString());
    }

    bool supportChanged = false;
    if (typeReasons != m_mediaTypeReasons) {
        m_mediaTypeReasons = typeReasons;
        supportChanged = true;
    }
    if (qualityReasons != m_qualityReasons) {
        m_qualityReasons = qualityReasons;
        supportChanged = true;
    }
    if (supportChanged)
        emit tierSupportChanged();
    // 原因列表是附注的同槽优先项（票 04）：它变了附注也要重算。
    if (supportChanged)
        emit qualityDetailsChanged();

    // 当前选择落在灰掉的档上时，改到能用的档并说一句为什么：工具条上留着一个下载时
    // 兑现不了的档位，比没有这一档更糟——用户点下载，拿到的是另一个东西。
    // 一个能用的都没有时保持原样：那批链接本来就下不了，灰态与原因已经在下拉里了。
    QStringList movedLabels;
    QStringList movedReasons;
    const MediaType typeBefore = m_tier.mediaType;

    if (const TierSupport support = m_service.mediaTypeSupport(m_tier.mediaType);
        !support.supported) {
        // 改到哪一档：默认档位还能用就用它，否则用表里第一个能用的。直接落到"第一个"
        // 会让 4K 变成"原始"——那只是列表顺序，与用户的偏好无关。
        int target = mediaTypeIndexFor(m_defaultTier.mediaType);
        if (!m_service.mediaTypeSupport(m_defaultTier.mediaType).supported)
            target = firstAvailableIndex(typeReasons);
        if (const auto replacement = mediaTypeAt(target)) {
            m_tier.mediaType = *replacement;
            movedLabels << mediaTypeLabel(*replacement);
            movedReasons << support.reason;
        }
    }

    if (const TierSupport support = m_service.qualitySupport(m_tier.quality); !support.supported) {
        int target = qualityTierIndexFor(m_defaultTier.quality);
        if (!m_service.qualitySupport(m_defaultTier.quality).supported)
            target = firstAvailableIndex(qualityReasons);
        if (const auto replacement = qualityTierAt(target)) {
            m_tier.quality = *replacement;
            movedLabels << qualityTierLabel(*replacement);
            movedReasons << support.reason;
        }
    }

    if (movedLabels.isEmpty())
        return;

    emit tierChanged();
    // 被改的可能含类型：字幕盒显隐判据跟着重算（票 05）。
    emit subtitleSelectionChanged();
    // 类型被可用性改掉时格式盒菜单形状与摘要也跟着换（票 06）。
    if (m_tier.mediaType != typeBefore)
        emit formatChanged();

    // 已经挂着一句失败提示时不盖掉它：那句是 danger、要用户动手，比这句确认要紧；
    // 灰掉的下拉项自己带着原因，这一句不说也不会没人解释。
    if (!m_notice.isEmpty() && m_noticeTone == QLatin1StringView{"danger"})
        return;

    // ui.md 状态与反馈 6 的两句格式：一句说清改成了什么、为什么，一句说能怎么办。
    // 类型与档位同时被改就并成一句——各说一句再加出路句就三句了，超两句封顶。
    setNotice(QStringLiteral("已改用「%1」：%2。要别的档就在工具条上重选。")
                  .arg(movedLabels.join(QStringLiteral(" / ")),
                       movedReasons.join(QStringLiteral("；"))),
              QStringLiteral("accent"));
}

void AppSession::adoptDefaultTier()
{
    m_tier = m_defaultTier;
    emit tierChanged();
    // 默认的类型可能与当前不同：字幕盒显隐判据跟着重算（票 05）。
    emit subtitleSelectionChanged();
    // 格式盒菜单形状与摘要含类型（票 06）。
    emit formatChanged();
    // 刚设的默认可能正是当前这批链接兑现不了的（默认设成音频，而列表里还是抖音那批）：
    // 就地按可用性收一遍，工具条上不会留着一个点了没反应的档。
    refreshTierSupport();
}

void AppSession::maybeSmartModeDownload()
{
    // 开关关就什么都不做：全部回到两步流（ADR-0009 留的唯一逃生门——关掉它，
    // 行上「出处」那一格的覆盖才回得来）。开着时领走全部未处理条目：单条、合集、
    // dtk 主页批一视同仁（v0.3 票 03）；直投的载体行也是未处理行，开关同样管辖它（票 17）。
    QList<DownloadRequest> requests = smartModeRequests(m_service.resolvedEntries());
    if (!m_smartMode || requests.isEmpty())
        return;
    // 单条直下与解析窗单条同一判据（票 04）：显示承诺在哪，钉死就在哪。
    for (DownloadRequest &request : requests) {
        request.entry.pinTierFormats = pinFormatsFor(request.entry);
        // 直下不开解析窗，字幕按设置窗预设展开（票 05 定案 1）；音频路不参与。
        request.entry.requestedSubtitles =
            m_tier.mediaType == MediaType::Video
                ? ytdlp::subtitleRequestForPreset(m_subtitlePreset, request.entry)
                : QStringList{};
    }

    // backend 传 nullopt：自动入队时还没有行，也就没有「覆盖」可言，由服务层按路由表决定
    //（抖音单条于是落到专用后端上，出处徽章显示 douyin-downloader）。档位取工具条上的当前选择。
    m_service.downloadBatch(requests, m_tier, m_format);
}

void AppSession::syncGroupedPreview()
{
    m_batchModel.syncGrouped(m_service.resolveGroups(), m_service.resolvedEntries(),
                             m_service.activeDownloads(), m_smartMode);
    emit subtitleSelectionChanged();
    emit qualityDetailsChanged();
    if (!m_batchModel.hasRows() && !resolving())
        setResolveWindowVisible(false);
}

void AppSession::syncModels()
{
    // 入库的领走行由库行接手（sync 按去重键把旧行接到库身份上），这里随之收掉，
    // 不然 m_taken 会攒下每一批下载过的条目。
    auto unfinished = m_model.failedTaskKeys();
    const auto active = m_service.activeDownloads();
    for (auto it = active.keyBegin(); it != active.keyEnd(); ++it)
        unfinished.insert(*it);
    m_taken.removeIf([this, &unfinished](const RoutedEntry &routed) {
        return !unfinished.contains(dedupeKey(routed.entry))
               && m_service.library().contains(routed.entry.platform, routed.entry.contentId);
    });

    QSet<QString> takenKeys;
    for (const RoutedEntry &routed : m_taken)
        takenKeys.insert(dedupeKey(routed.entry));

    QList<RoutedEntry> mainInput = m_taken;
    QList<RoutedEntry> batchInput;
    for (const RoutedEntry &routed : m_service.resolvedEntries()) {
        // 直投的载体行住主列表（票 17 / ADR-0010）：它是下载的替身，不是可挑选的解析结果。
        if (routed.sourceGroup >= 0)
            continue;
        if (routed.urlOnly && !takenKeys.contains(dedupeKey(routed.entry)))
            mainInput.append(routed);
        else if (!takenKeys.contains(dedupeKey(routed.entry)))
            batchInput.append(routed);
    }

    // 归档命名上下文随每次同步注入（v0.6 票 04）：任务详情据此算预计保存路径，
    // 票 05 设置变更经此刷新。
    m_model.setNamingContext(m_service.library().namingPattern(), m_service.library().directoryRule());
    m_model.sync(mainInput, m_service.library().entries(), true, unfinished);
    // 窗口模型不收库行：批次只住窗口，库住主列表（票 18）。
    if (groupedPreview())
        syncGroupedPreview();
    else
        m_batchModel.sync(batchInput, m_service.library().entries(), false);
    // 批次大小与标题可能变了：芯片的 N 与窗口标题跟着重算。
    emit resolveWindowChanged();
    // 待挑条数变了：档位附注的增强判据跟着变（票 04）。
    emit qualityDetailsChanged();
    // 字幕候选并集也跟着批次变（票 05）。
    emit subtitleSelectionChanged();
    // 合集实体行随库同步（v0.6 票 06）。
    syncCollectionModel();
}

void AppSession::syncCollectionModel()
{
    const auto category = EntryListModel::categoryAt(m_categoryIndex);
    CollectionKind kind = CollectionKind::Playlist;
    if (category && *category == EntryListModel::Category::Channel)
        kind = CollectionKind::Channel;
    const auto &entries = m_service.library().entries();
    m_collectionModel.sync(entries, kind);
    m_collectionModel.setSearchText(m_searchText);
    // 详情自愈：合集末条删除后实体行消失，详情随之退出（回到合集列表或空态）。
    if (m_collectionScope) {
        bool any = false;
        for (const MediaEntry &entry : entries) {
            if (m_collectionScope->matches(entry)) {
                any = true;
                break;
            }
        }
        if (!any)
            exitCollection();
    }
}

void AppSession::takeEntries(const QList<DownloadRequest> &accepted)
{
    for (const DownloadRequest &request : accepted) {
        if (request.entry.web) {
            m_taken.removeIf([&request](const RoutedEntry &old) {
                return dedupeKey(old.entry) == dedupeKey(request.entry);
            });
            m_taken.append(RoutedEntry{request.entry, {m_adapter.provenanceFor(request.entry.platform)}});
            continue;
        }
        for (const RoutedEntry &routed : m_service.resolvedEntries()) {
            if (routed.urlOnly && routed.sourceGroup < 0)
                continue;
            if (routed.entry.platform != request.entry.platform
                || routed.entry.contentId != request.entry.contentId)
                continue;
            if (routed.sourceGroup >= 0) {
                // 上次失败或取消的同键任务可能还在主列表，以本次确认的参数为准。
                m_taken.removeIf([&](const RoutedEntry &old) {
                    return sameDedupeKey(old.entry, request.entry);
                });
            }
            const bool alreadyTaken =
                std::ranges::any_of(m_taken, [&routed](const RoutedEntry &taken) {
                    return taken.entry.platform == routed.entry.platform
                           && taken.entry.contentId == routed.entry.contentId;
                });
            if (!alreadyTaken) {
                // 派发时认下的钉死承诺随领走行记住（票 04）：重试认它，不事后反推。
                // 字幕点名同理（票 05）：重试继承派发时的选择。
                // 音频格式承诺同理（票 06）：重试继承派发时的音频格式。
                RoutedEntry taken = routed;
                taken.entry.pinTierFormats = request.entry.pinTierFormats;
                taken.entry.requestedSubtitles = request.entry.requestedSubtitles;
                taken.entry.requestedAudioFormat = request.entry.requestedAudioFormat;
                m_taken.append(taken);
            }
            break;
        }
    }
}

void AppSession::setNotice(const QString &notice, const QString &tone)
{
    if (m_notice == notice && m_noticeTone == tone)
        return;
    m_notice = notice;
    m_noticeTone = tone;
    emit noticeChanged();
}

void AppSession::setSettingsNotice(const QString &notice)
{
    if (m_settingsNotice == notice && m_settingsNoticeTone == QLatin1StringView{"accent"})
        return;
    m_settingsNotice = notice;
    m_settingsNoticeTone = QStringLiteral("accent");
    emit settingsNoticeChanged();
}

void AppSession::setSettingsWarning(const QString &notice)
{
    if (m_settingsNotice == notice && m_settingsNoticeTone == QLatin1StringView{"severe"})
        return;
    m_settingsNotice = notice;
    m_settingsNoticeTone = QStringLiteral("severe");
    emit settingsNoticeChanged();
}

} // namespace octograb
