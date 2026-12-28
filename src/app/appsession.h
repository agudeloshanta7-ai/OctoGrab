#pragma once

#include <QAbstractItemModel>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>

#include <QtQml/qqmlregistration.h>

#include <core/applicationservice.h>
#include <core/douyinadapter.h>
#include <core/douyinenvironment.h>
#include <core/dtkadapter.h>
#include <core/linkprobe.h>
#include <core/networktransfer.h>
#include <core/provisioning.h>
#include <core/proxyprobe.h>
#include <core/wechatadapter.h>
#include <core/ytdlpadapter.h>
#include <core/ytdlpoutput.h>

#include "backendstatusmodel.h"
#include "collectionlistmodel.h"
#include "entrylistmodel.h"
#include "queueactions.h"
#include "systemtray.h"

class QProcess;

namespace octograb {

// QML 面前的那一层：把应用服务层的用户动作与媒体库状态翻译成属性、模型与可调用方法。
// 只有这一个类型链接 Qml——core 与两个模型都只依赖 QtCore，所以能在无 GUI 的测试里跑。
class AppSession : public QObject
{
    Q_OBJECT
    QML_ELEMENT

    Q_PROPERTY(QAbstractItemModel *entries READ entries CONSTANT)
    Q_PROPERTY(QObject *queueActions READ queueActions CONSTANT)
    // 解析窗的批次模型（票 18，ADR-0011）：批次只住窗口，主列表回归「库 + 在飞下载」。
    Q_PROPERTY(QAbstractItemModel *batchEntries READ batchEntries CONSTANT)
    Q_PROPERTY(bool resolving READ resolving NOTIFY resolvingChanged)
    // 工具条下面那一行内联提示（v0.2 票 01 起住工具条下方）。ui.md：用户能就地修复的走内联，文案两句封顶。
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged)
    // danger = 这句是失败、要用户动手；accent = 一句进展或确认（档位被可用性改掉那种）。
    // 同一行文字两种颜色，所以色调单独一个属性，不靠 QML 猜内容——与设置窗那句同一个分法。
    Q_PROPERTY(QString noticeTone READ noticeTone NOTIFY noticeChanged)
    // 设置窗顶上那一行内联提示（v0.2 票 02 起住设置窗右 pane 顶行下方，跨分类可见）。
    // 与 notice 分开：那是主屏工具条下面的，混用会让主屏留下的一句话跑到设置窗上来。
    Q_PROPERTY(QString settingsNotice READ settingsNotice NOTIFY settingsNoticeChanged)
    // accent = 一句进展/确认，severe = 这句是失败、要用户动手。同一行文字两种颜色，
    // 所以色调单独一个属性，不靠 QML 猜内容。
    Q_PROPERTY(QString settingsNoticeTone READ settingsNoticeTone NOTIFY settingsNoticeChanged)
    Q_PROPERTY(QStringList mediaTypeLabels READ mediaTypeLabels CONSTANT)
    Q_PROPERTY(QStringList qualityTierLabels READ qualityTierLabels CONSTANT)

    // ---- 档位（票 06）----

    // 工具条上那两个下拉的当前选择：会话级的，启动时取默认档位，之后被可用性改掉也只改它。
    Q_PROPERTY(int mediaTypeIndex READ mediaTypeIndex NOTIFY tierChanged)
    Q_PROPERTY(int qualityTierIndex READ qualityTierIndex NOTIFY tierChanged)
    // 灰掉的项与它的原因，与上面两个 labels 同序同长：空串 = 这一档可选，
    // 非空 = 灰掉、并把这句原因显示在它后面。原因是适配器翻译好的（core/tier.h 的 TierSupport），
    // 这一层只递，不判断"这是哪一种后端"。
    Q_PROPERTY(QStringList mediaTypeReasons READ mediaTypeReasons NOTIFY tierSupportChanged)
    Q_PROPERTY(QStringList qualityReasons READ qualityReasons NOTIFY tierSupportChanged)
    // 解析窗档位下拉的附注（v0.3 票 04）：与 labels 同序同长。灰档原因优先（同槽互斥），
    // 其余项在「待挑恰好 1 条且类型=视频」时带「2160p · AV01 · 60fps · 约971MB」，否则空串。
    // 主窗工具条不绑它（决策 6：增强只住解析窗）。
    Q_PROPERTY(QStringList qualityTierDetails READ qualityTierDetails NOTIFY qualityDetailsChanged)
    // 增强是否生效（待挑恰好 1 条 + 视频 + 有候选）：解析窗拿它开撑开弹层——
    // 非增强态（批量 / 音频 / 灰档）弹层契约一字不动（票 04 决策 7）。
    Q_PROPERTY(bool qualityTierDetailsEnhanced READ qualityTierDetailsEnhanced NOTIFY qualityDetailsChanged)
    // 设置窗那一节「默认档位」：持久化的偏好，工具条的初值取自它。
    // 它不按可用性灰：默认值是对"下次粘进来的随便什么链接"说的，那时还没有路由上下文。
    Q_PROPERTY(int defaultMediaTypeIndex READ defaultMediaTypeIndex NOTIFY defaultTierChanged)
    Q_PROPERTY(int defaultQualityTierIndex READ defaultQualityTierIndex NOTIFY defaultTierChanged)

    // ---- 格式选择（票 22，ADR-0014）----
    //
    // 工具条「格式」盒子的两维选择与盒面摘要。与档位不同：没有「默认 vs 当前」两份——
    // 工具条是唯一入口，选择本身即默认（持久化），设置窗不另设入口。
    // 可用性两条原因：类型=音频（会话自己的选择）与 ffmpeg 缺失（服务层给），
    // 灰掉时盒子点不开，tooltip 说原因（照档位灰掉项的先例）。
    Q_PROPERTY(QStringList formatContainerLabels READ formatContainerLabels CONSTANT)
    Q_PROPERTY(QStringList formatCodecLabels READ formatCodecLabels CONSTANT)
    Q_PROPERTY(int formatContainerIndex READ formatContainerIndex NOTIFY formatChanged)
    Q_PROPERTY(int formatCodecIndex READ formatCodecIndex NOTIFY formatChanged)
    Q_PROPERTY(QString formatSummary READ formatSummary NOTIFY formatChanged)
    Q_PROPERTY(bool formatEnabled READ formatEnabled NOTIFY formatSupportChanged)
    Q_PROPERTY(QString formatReason READ formatReason NOTIFY formatSupportChanged)
    // 音频格式（v0.3 票 06）：类型=音频时同一颗格式盒换单级四项菜单（保持原样/MP3/M4A/OGG），
    // 盒面摘要显当前音频格式。与视频格式选择互不覆盖、各自持久化。formatAudioMode 随类型变，
    // 搭 formatChanged 通知（类型切换时发它，盒面摘要与菜单形状一起换）。
    Q_PROPERTY(QStringList formatAudioLabels READ formatAudioLabels CONSTANT)
    Q_PROPERTY(int formatAudioIndex READ formatAudioIndex NOTIFY formatChanged)
    Q_PROPERTY(bool formatAudioMode READ formatAudioMode NOTIFY formatChanged)

    // 媒体库的分类 tabs 与搜索（票 03）。过滤本身发生在模型里，这一层只递下标与文本：
    // 界面认下标、核心认枚举，两者的翻译表在 EntryListModel 里，改一边不会漏另一边。
    Q_PROPERTY(QStringList categoryLabels READ categoryLabels CONSTANT)
    Q_PROPERTY(int categoryIndex READ categoryIndex NOTIFY categoryIndexChanged)
    Q_PROPERTY(QString searchText READ searchText NOTIFY searchTextChanged)
    // 排序（v0.3 票 01）：只作用于主列表模型，解析窗的批次序 = 后端序，不随排序。
    Q_PROPERTY(QStringList sortLabels READ sortLabels CONSTANT)
    Q_PROPERTY(int sortOrderIndex READ sortOrderIndex NOTIFY sortOrderIndexChanged)

    // ---- 合集浏览（v0.6 票 06）----
    //
    // 「播放列表」「频道」两个分类 tab 的合集实体行模型（封面 / 标题 / 库条目计数）。
    // 点实体行进详情：详情复用主列表模型加合集 scope 过滤（只收该合集库条目），搜索与
    // 排序段内照常。详情是独立视图栈不是分组头，显隐与标题住这一层（照解析窗分工）。
    Q_PROPERTY(QAbstractItemModel *collections READ collections CONSTANT)
    Q_PROPERTY(bool collectionDetailActive READ collectionDetailActive NOTIFY collectionDetailChanged)
    Q_PROPERTY(QString collectionDetailTitle READ collectionDetailTitle NOTIFY collectionDetailChanged)
    // 列表 / 封面网格切换（v0.6 票 07）：两个合集 tab 共用一个偏好，QSettings 持久化、
    // 下次打开沿用。详情保持列表形态，不受偏好影响。
    Q_PROPERTY(bool collectionGridView READ collectionGridView NOTIFY collectionGridViewChanged)

    // ---- 批量勾选（票 05，票 18 移进解析窗）----

    // 批量操作条上的四个读数，全部来自解析窗的批次模型——主列表不再有任何可勾的行。
    // 全选那颗勾选框是三态的，所以「全勾了」与「勾了一些」
    // 分成两个布尔给界面，让它自己拼 checkState——传一个 0/1/2 的下标过去，
    // 界面上就得再抄一份「哪个数字是哪个态」的对照表。
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap spacePreview READ spacePreview NOTIFY spacePreviewChanged)
    Q_PROPERTY(bool spaceBlocked READ spaceBlocked NOTIFY spaceBlockedChanged)
    Q_PROPERTY(QVariantMap queueSummary READ queueSummary NOTIFY queueSummaryChanged)
    Q_PROPERTY(int restoredCount READ restoredCount CONSTANT)
    Q_PROPERTY(int selectedDirectCount READ selectedDirectCount NOTIFY selectionChanged)
    Q_PROPERTY(bool groupedPreview READ groupedPreview NOTIFY resolveWindowChanged)
    // 「本次 N 条 · 已选 M 条」里的 N（票 15）。两个数同一个作用域——全部可勾的行、
    // 不限可见，所以搭同一个 selectionChanged 通知，不新增信号。
    Q_PROPERTY(int selectableRowCount READ selectableRowCount NOTIFY selectionChanged)
    Q_PROPERTY(bool allVisibleSelected READ allVisibleSelected NOTIFY selectionChanged)
    Q_PROPERTY(bool someVisibleSelected READ someVisibleSelected NOTIFY selectionChanged)
    // 一行可勾的都没有时整条批量条不出现：一条永远点不动的操作条只是在占地方。
    Q_PROPERTY(bool selectionBarVisible READ selectionBarVisible NOTIFY selectionChanged)

    // ---- Smart Mode（票 16，ADR-0009；v0.3 票 03 升级为 Smart Mode 开关）----

    // 工具条上紧跟「粘贴链接」按钮的常驻开关「智能模式」。开着时粘贴即按工具条预设直下：
    // 单条照旧，合集解析完去重后全入队、解析窗不开；关掉就完整回到两步流（单条也开窗挑选），
    // 行上「出处」那一格的覆盖入口随之回来。是偏好不是会话状态，所以持久化（QSettings）。
    Q_PROPERTY(bool smartMode READ smartMode NOTIFY smartModeChanged)
    Q_PROPERTY(bool autoResumeDownloads READ autoResumeDownloads NOTIFY autoResumeDownloadsChanged)
    Q_PROPERTY(QString closeAction READ closeAction WRITE setCloseAction NOTIFY closeActionChanged)
    Q_PROPERTY(bool queueNotifications READ queueNotifications WRITE setQueueNotifications NOTIFY queueNotificationsChanged)

    // ---- 字幕（v0.3 票 05）----
    //
    // 解析窗「字幕」内联下拉：候选 = 待挑条目人工字幕的并集（排序去重），勾选是会话态
    // （新批零勾选、不记历史——照批量勾选同一政策）。整批无字幕时入口整体缺席。
    // 主窗工具条不加字幕盒：解析前语言未知，不装样子（定案 1）。
    Q_PROPERTY(QStringList subtitleLanguages READ subtitleLanguages NOTIFY subtitleSelectionChanged)
    Q_PROPERTY(QStringList subtitleMenuLabels READ subtitleMenuLabels NOTIFY subtitleSelectionChanged)
    Q_PROPERTY(QStringList subtitleSelection READ subtitleSelection NOTIFY subtitleSelectionChanged)
    Q_PROPERTY(QString subtitleSummary READ subtitleSummary NOTIFY subtitleSelectionChanged)
    Q_PROPERTY(bool subtitleSelectVisible READ subtitleSelectVisible NOTIFY subtitleSelectionChanged)
    // 设置窗 yt-dlp 类：Smart Mode 字幕预设三档（持久化，直下时按预设取所有）与
    // 嵌入开关（持久化；ffmpeg 缺失灰掉 + 原因，照格式盒先例）。
    Q_PROPERTY(QStringList subtitlePresetLabels READ subtitlePresetLabels CONSTANT)
    Q_PROPERTY(int subtitlePresetIndex READ subtitlePresetIndex NOTIFY subtitlePresetChanged)
    Q_PROPERTY(bool embedSubtitles READ embedSubtitles NOTIFY embedSubtitlesChanged)
    Q_PROPERTY(bool embedSubtitlesEnabled READ embedSubtitlesEnabled NOTIFY formatSupportChanged)
    Q_PROPERTY(QString embedSubtitlesReason READ embedSubtitlesReason NOTIFY formatSupportChanged)

    // ---- 连接（v0.3 票 08，设置窗「连接」类）----
    //
    // 下载代理（yt-dlp 解析 + 下载都走，定案 1）/ 同时下载数（1–8 默认 3，四后端共用
    // 全局队列）/ 限速（仅 yt-dlp 下载进程，每任务口径）。八键住 download 组，起进程时
    // 读当前值——代理是网络环境不是内容属性，不做逐条派发承诺（定案 6）。
    // 抖音/微信/dtk 各自上游机制不受影响；微信系统代理（抓包用）与这里完全两层。
    // 这一组属性共用一个通知：它们在提交边界上一起变（照 resolveWindowChanged 先例）。
    Q_PROPERTY(QString webProxyUrl READ webProxyUrl NOTIFY proxyChanged)
    Q_PROPERTY(bool proxyEnabled READ proxyEnabled NOTIFY proxyChanged)
    // Switch 可用性：仅「从未配好过」（地址+端口从未合法提交）时灰 + 原因细行（定案 5，
    // 照票 05 嵌入开关缺 ffmpeg 先例）——杜绝「开了代理却静默直连」的隐私泄漏式失败。
    Q_PROPERTY(bool proxyConfigured READ proxyConfigured NOTIFY proxyChanged)
    Q_PROPERTY(QStringList proxyTypeLabels READ proxyTypeLabels CONSTANT)
    Q_PROPERTY(int proxyTypeIndex READ proxyTypeIndex NOTIFY proxyChanged)
    // 已提交的合法值：输入框初值取一次（Component.onCompleted），之后输入框自己管。
    Q_PROPERTY(QString proxyHost READ proxyHost NOTIFY proxyChanged)
    Q_PROPERTY(QString proxyPort READ proxyPort NOTIFY proxyChanged)
    Q_PROPERTY(QString proxyUser READ proxyUser NOTIFY proxyChanged)
    Q_PROPERTY(QString proxyPassword READ proxyPassword NOTIFY proxyChanged)
    // A 案非法输入的红字细行（地址空/端口非 1–65535：不提交不持久化、保留上次合法值）。
    // 空串 = 无错。改合法即清。
    Q_PROPERTY(QString proxyError READ proxyError NOTIFY proxyChanged)
    // 测试连接结论（照 dtk 卡先例）：untested / testing / ok / failed。改任一代理字段
    // 清回未测试——旧结论说的是旧配置。
    Q_PROPERTY(QString proxyTestLabel READ proxyTestLabel NOTIFY proxyChanged)
    Q_PROPERTY(QString proxyTestTone READ proxyTestTone NOTIFY proxyChanged)
    Q_PROPERTY(bool proxyTestEnabled READ proxyTestEnabled NOTIFY proxyChanged)
    Q_PROPERTY(QStringList maxConcurrentLabels READ maxConcurrentLabels CONSTANT)
    Q_PROPERTY(int maxConcurrentIndex READ maxConcurrentIndex NOTIFY maxConcurrentChanged)
    // 已提交的规范化限速（空 = 不限速）与非法输入红字（不生效不持久化）。
    Q_PROPERTY(QString limitRate READ limitRate NOTIFY limitRateChanged)
    Q_PROPERTY(QString limitRateError READ limitRateError NOTIFY limitRateChanged)

    // ---- 归档（v0.6 票 05，设置窗「归档」类）----
    //
    // 命名模板（预设 + 自定义占位符）与分目录规则（单选），编辑时实时预览两组固定样例的
    // 完整相对路径。模板与规则在入库时按当前设置生效，只影响新下载；已 prepareIngest 落盘
    // destinationHash 的任务按原落点恢复（ADR-0017/0018）。这一组属性共用一个通知：它们在
    // 提交边界上一起变（照 proxyChanged 先例）。预览经核心 archivePreviewPaths 产出，与入库
    // 落点同一引擎，不另写一套。
    // 预设下拉末项是「自定义」：当前模板不匹配任何预设时落在它上面。
    Q_PROPERTY(QStringList namingPresetLabels READ namingPresetLabels CONSTANT)
    Q_PROPERTY(int namingPresetIndex READ namingPresetIndex NOTIFY archiveChanged)
    // 已生效的模板串（编辑框初值取一次；选预设时由界面写回编辑框）。
    Q_PROPERTY(QString namingPattern READ namingPattern NOTIFY archiveChanged)
    // 非法模板的红字细行（A 案：不生效不持久化、保留上次合法值）。空串 = 无错。
    Q_PROPERTY(QString namingPatternError READ namingPatternError NOTIFY archiveChanged)
    Q_PROPERTY(QStringList directoryRuleLabels READ directoryRuleLabels CONSTANT)
    Q_PROPERTY(int directoryRuleIndex READ directoryRuleIndex NOTIFY archiveChanged)
    // 两组样例预览 [{label, path}]：齐全 / 缺值，path 相对库根（native 分隔符）。
    Q_PROPERTY(QVariantList archivePreviews READ archivePreviews NOTIFY archiveChanged)

    // ---- 解析窗（票 18，ADR-0011）----
    //
    // 窗口的显隐、芯片三档与置前都在这一层接线（照票 16 G1 的分工：服务层持有事实，
    // 界面那一层持有用户的选择）。这些属性共用一个通知：它们全在解析边界上一起变
    // （开始 / 结果到达 / 领走 / 关窗），拆成五个信号只会让 QML 绑五遍同一件事。

    // 窗口显隐。关即藏：关闭只把它设假，批次留在内存里，芯片重开。
    Q_PROPERTY(bool resolveWindowVisible READ resolveWindowVisible NOTIFY resolveWindowChanged)
    // 标题 = 合集标题（后端输出），没有退到链接原文，解析进行中显「正在解析…」。
    Q_PROPERTY(QString resolveWindowTitle READ resolveWindowTitle NOTIFY resolveWindowChanged)
    // 最近一次解析为什么没成（空串 = 没失败）。窗口内 EmptyState 解析失败变体的正文。
    Q_PROPERTY(QString resolveFailureReason READ resolveFailureReason NOTIFY resolveWindowChanged)
    // 解析出了条目、但去重后一条都不剩（都已在库）：窗口的零条空态换一句说法——
    // 「没解析出条目」在这时是谎话，后端明明报了一整批。
    Q_PROPERTY(bool resolveAllProcessed READ resolveAllProcessed NOTIFY resolveWindowChanged)
    // 「待挑选 N 条」芯片（ui.md 屏幕骨架 11）：窗口被藏起时才出现，三档文案与配色。
    Q_PROPERTY(bool resolveChipVisible READ resolveChipVisible NOTIFY resolveWindowChanged)
    Q_PROPERTY(QString resolveChipLabel READ resolveChipLabel NOTIFY resolveWindowChanged)
    Q_PROPERTY(QString resolveChipTone READ resolveChipTone NOTIFY resolveWindowChanged)
    // 窗口搜索框的词：过滤本批（标题 / 作者），勾选跨过滤保留。新批换旧批时清空。
    Q_PROPERTY(QString batchSearchText READ batchSearchText NOTIFY batchSearchTextChanged)

    // ---- 设置窗（v0.2 票 02）----
    //
    // 显隐与分类选中态住这一层（照解析窗的分工：QML 只画与转发）。关即藏：窗体常驻，
    // 关闭只把显隐设假，分类选中态与未提交输入留在窗体里。不持久化：尺寸、位置、
    // 选中态跨重启都回默认（注册表零新增）。

    Q_PROPERTY(bool settingsWindowVisible READ settingsWindowVisible NOTIFY settingsWindowChanged)
    Q_PROPERTY(int settingsCategoryIndex READ settingsCategoryIndex NOTIFY settingsWindowChanged)
    Q_PROPERTY(QStringList settingsCategoryLabels READ settingsCategoryLabels CONSTANT)

    // ---- 设置（票 07；v0.2 票 02 起住设置窗）----

    Q_PROPERTY(QAbstractItemModel *backendCards READ backendCards CONSTANT)
    // 生效的那个 yt-dlp：设置项 → 环境变量 → 托管副本 → PATH，第一个非空的赢。
    Q_PROPERTY(QString ytdlpPath READ ytdlpPath NOTIFY backendsChanged)
    Q_PROPERTY(bool ytdlpReady READ ytdlpReady NOTIFY backendsChanged)
    // 设置项里填的那个覆盖值本身。与 ytdlpPath 分开是因为两者常常不是同一个：
    // 输入框要显示用户填的，状态卡要显示实际会用的。
    Q_PROPERTY(QString ytdlpOverride READ ytdlpOverride NOTIFY backendsChanged)
    Q_PROPERTY(QString douyinDirectory READ douyinDirectory NOTIFY backendsChanged)
    Q_PROPERTY(QString libraryDirectory READ libraryDirectory NOTIFY libraryDirectoryChanged)
    // 托管后端的根目录。界面上只读显示：它不是设置项（那是"统一后端根目录"那个决定，
    // 推迟到 v0.1 的规划票之后），但用户有权知道东西下载到哪去了。
    Q_PROPERTY(QString backendRoot READ backendRoot CONSTANT)
    Q_PROPERTY(QStringList themeModeLabels READ themeModeLabels CONSTANT)
    Q_PROPERTY(int themeMode READ themeMode NOTIFY themeModeChanged)
    Q_PROPERTY(QVariantList routeTable READ routeTable NOTIFY routeTableChanged)
    // 首次运行的下载确认。从上游拉可执行文件并运行它，是 ui.md「需要确认的走对话框」那一档。
    Q_PROPERTY(bool provisioningOfferVisible READ provisioningOfferVisible
                   NOTIFY provisioningOfferChanged)
    Q_PROPERTY(QString provisioningOfferText READ provisioningOfferText CONSTANT)

    // ---- 微信代理（票 08）----

    // 工具条右端那颗常驻芯片要的三样（ui.md 屏幕骨架 7）。key 给 QML 挑颜色与挑文案，
    // label 与 tone 由 backendstatusmodel 里那张共用的表给——状态卡上那一行用的是同一份，
    // 两边不会一个说"运行中"、另一个说"代理已启动"。
    Q_PROPERTY(QString proxyStateLabel READ proxyStateLabel NOTIFY proxyStateChanged)
    Q_PROPERTY(QString proxyStateTone READ proxyStateTone NOTIFY proxyStateChanged)

public:
    explicit AppSession(QObject *parent = nullptr);

    QAbstractItemModel *entries();
    QAbstractItemModel *batchEntries();
    QAbstractItemModel *collections();
    bool collectionDetailActive() const;
    QString collectionDetailTitle() const;
    // 点合集实体行进详情（row 是合集模型的可见行号）；返回导航退出详情、tab 状态保留。
    Q_INVOKABLE void enterCollection(int row);
    Q_INVOKABLE void exitCollection();
    bool collectionGridView() const;
    Q_INVOKABLE void setCollectionGridView(bool grid);
    bool resolving() const;
    QString webProxyUrl() const;
    Q_INVOKABLE QString previewTool() const { return managedFfmpegOrEmpty(); }
    Q_INVOKABLE QString previewProxy() const;
    Q_INVOKABLE QString clipboardUrl() const;
    Q_INVOKABLE QString failedResolveUrl() const;
    Q_INVOKABLE QVariantMap webRecoveryInfo(const QString &key) const;
    Q_INVOKABLE QString replacePlaylist(const QString &key, const QString &address);
    Q_INVOKABLE QString downloadWebVideo(const QVariantMap &candidate, int type, int quality,
                                         int container, int codec, int audioFormat,
                                         const QString &audioLanguage, const QString &replaceKey);
    QString notice() const;
    QString noticeTone() const;
    QString settingsNotice() const;
    QString settingsNoticeTone() const;
    QStringList mediaTypeLabels() const;
    QStringList qualityTierLabels() const;
    int mediaTypeIndex() const;
    int qualityTierIndex() const;
    QStringList mediaTypeReasons() const;
    QStringList qualityReasons() const;
    QStringList qualityTierDetails() const;
    bool qualityTierDetailsEnhanced() const;
    int defaultMediaTypeIndex() const;
    int defaultQualityTierIndex() const;
    QStringList formatContainerLabels() const;
    QStringList formatCodecLabels() const;
    int formatContainerIndex() const;
    int formatCodecIndex() const;
    QString formatSummary() const;
    bool formatEnabled() const;
    QString formatReason() const;
    QStringList formatAudioLabels() const;
    int formatAudioIndex() const;
    bool formatAudioMode() const;
    QStringList categoryLabels() const;
    int categoryIndex() const;
    QString searchText() const;
    QStringList sortLabels() const;
    int sortOrderIndex() const;
    int selectedCount() const;
    QVariantMap spacePreview() const;
    bool spaceBlocked() const { return m_service.spaceBlocked(); }
    QVariantMap queueSummary() const;
    int restoredCount() const { return m_restoredCount; }
    Q_INVOKABLE void continueRestoredDownloads() { m_service.continueRestoredDownloads(); }
    Q_INVOKABLE bool saveAndShutdown(bool allowUnsaved);
    Q_INVOKABLE void continueAfterSpace() { m_service.continueAfterSpace(); }
    int selectedDirectCount() const { return m_batchModel.selectedDirectCount(); }
    bool groupedPreview() const { return m_service.resolveGroups().size() > 1; }
    Q_INVOKABLE void toggleGroup(int row) { m_batchModel.toggleGroup(row); }
    Q_INVOKABLE void setGroupSelected(int row, bool selected) { m_batchModel.setGroupSelected(row, selected); }
    int selectableRowCount() const;
    bool allVisibleSelected() const;
    bool someVisibleSelected() const;
    bool selectionBarVisible() const;
    bool smartMode() const;
    bool autoResumeDownloads() const { return m_autoResumeDownloads; }
    QString closeAction() const { return m_closeAction; }
    void setCloseAction(const QString &action);
    bool queueNotifications() const { return m_queueNotifications; }
    void setQueueNotifications(bool enabled);
    Q_INVOKABLE bool ensureTray() { return m_tray.ensureIcon(); }

    QStringList subtitleLanguages() const;
    QStringList subtitleMenuLabels() const;
    QStringList subtitleSelection() const;
    QString subtitleSummary() const;
    bool subtitleSelectVisible() const;
    QStringList subtitlePresetLabels() const;
    int subtitlePresetIndex() const;
    bool embedSubtitles() const;
    bool embedSubtitlesEnabled() const;
    QString embedSubtitlesReason() const;

    bool proxyEnabled() const;
    bool proxyConfigured() const;
    QStringList proxyTypeLabels() const;
    int proxyTypeIndex() const;
    QString proxyHost() const;
    QString proxyPort() const;
    QString proxyUser() const;
    QString proxyPassword() const;
    QString proxyError() const;
    QString proxyTestLabel() const;
    QString proxyTestTone() const;
    bool proxyTestEnabled() const;
    QStringList maxConcurrentLabels() const;
    int maxConcurrentIndex() const;
    QString limitRate() const;
    QString limitRateError() const;

    QStringList namingPresetLabels() const;
    int namingPresetIndex() const;
    QString namingPattern() const;
    QString namingPatternError() const;
    QStringList directoryRuleLabels() const;
    int directoryRuleIndex() const;
    QVariantList archivePreviews() const;

    bool resolveWindowVisible() const;
    QString resolveWindowTitle() const;
    QString resolveFailureReason() const;
    bool resolveAllProcessed() const;
    bool resolveChipVisible() const;
    QString resolveChipLabel() const;
    QString resolveChipTone() const;
    QString batchSearchText() const;

    bool settingsWindowVisible() const;
    int settingsCategoryIndex() const;
    QStringList settingsCategoryLabels() const;

    QAbstractItemModel *backendCards();
    QString ytdlpPath() const;
    bool ytdlpReady() const;
    QString ytdlpOverride() const;
    QString douyinDirectory() const;
    QString libraryDirectory() const;
    QString backendRoot() const;
    QStringList themeModeLabels() const;
    int themeMode() const;
    QVariantList routeTable() const;
    bool provisioningOfferVisible() const;
    QString provisioningOfferText() const;
    QString proxyStateLabel() const;
    QString proxyStateTone() const;

    // 第一屏的两个用户动作。返回 false 时 notice 里有一句能直接显示的话。
    // 档位不再从界面递下标进来：工具条上那两个下拉的选择归会话持有（票 06），
    // 于是"批量与单条用同一个选择"与"选择被可用性改掉"两件事只有一处会发生。
    Q_INVOKABLE bool resolveUrl(const QString &pastedText);
    // 下载粘贴入口按唯一 HTTP(S) 链接数分流，网页嗅探仍只取首条。
    // 不监听剪贴板，不点不读；空 / 提不出链接时 notice 里有一句能直接显示的话。
    Q_INVOKABLE bool pasteAndResolve();
    Q_INVOKABLE bool download(int row);
    // 行内暂停/恢复/取消（v0.3 票 09，只主列表）：认行取条目，动作归服务层。
    // 恢复走与下载/重试同一颗主按钮，但调的是 resumeDownload（重新入队等名额）。
    Q_INVOKABLE bool pauseDownload(int row);
    Q_INVOKABLE bool retryNow(const QString &key, qint64 retryAtMs) { return m_service.retryNow(key, retryAtMs); }
    Q_INVOKABLE bool restartOnResume(int row) const;
    Q_INVOKABLE bool resumeDownload(int row);
    QObject *queueActions() { return &m_queueActions; }

    // 批量（票 05，票 18 移进解析窗）：勾选、全选与「下载所选」，全作用于批次模型。
    // 档位与类型取的还是工具条上那两个下拉——批量不是另一套参数，是同一个选择用在一批上。
    Q_INVOKABLE void toggleSelected(int row, bool selected);
    Q_INVOKABLE void setAllSelected(bool selected);
    // 反选（票 14）：作用域与全选同一个——当前可见的可勾行。
    Q_INVOKABLE void invertSelection();
    Q_INVOKABLE bool downloadSelected();
    // 解析窗里单行的下载按钮：与「下载所选」同一条路，只是批里只有这一条。
    Q_INVOKABLE bool downloadBatchRow(int row);
    // 解析窗里出处那一格的覆盖（主列表那份 setBackendChoice 留给直投载体行）。
    Q_INVOKABLE void setBatchBackendChoice(int row, int choice);
    Q_INVOKABLE void setBatchSearchText(const QString &text);

    // 解析窗的显隐（票 18）。关即藏：关闭只藏窗口，批次留内存；芯片点击重开并置前。
    Q_INVOKABLE void hideResolveWindow();
    Q_INVOKABLE void clearPreview();
    Q_INVOKABLE void retrySource(int group) { m_service.retrySource(group); }
    Q_INVOKABLE void reopenResolveWindow();

    // 设置窗的显隐（v0.2 票 02）。齿轮 / Ctrl+, 走 showSettingsWindow：幂等开 + 置前，
    // 分类不动（非模态下「可见但被压底」该捞上来，不是藏掉）。showSettingsCategory 是
    // 代理芯片的深链：切到指定分类再开 + 置前（骨架 7 的承诺，滚动定位退役）。
    Q_INVOKABLE void showSettingsWindow();
    Q_INVOKABLE void showSettingsCategory(const QString &key);
    Q_INVOKABLE void hideSettingsWindow();
    Q_INVOKABLE void setSettingsCategoryIndex(int index);

    // 工具条上「智能模式」那颗开关（票 16；v0.3 票 03）。即时生效、不会失败，所以是个简单开关；
    // 改完立刻持久化，重启后记住上次的选择。
    Q_INVOKABLE void setSmartMode(bool enabled);
    Q_INVOKABLE void setAutoResumeDownloads(bool enabled);

    // 解析窗字幕下拉的勾选（v0.3 票 05）：下标是 subtitleLanguages 里的位置。
    Q_INVOKABLE void setSubtitleLanguageChecked(int index, bool checked);
    // 设置窗的 Smart Mode 字幕预设与嵌入开关：改完立刻持久化；嵌入开关在 ffmpeg
    // 缺失时递上来会被拒绝（与格式盒同一条理由）。
    Q_INVOKABLE void setSubtitlePresetIndex(int index);
    Q_INVOKABLE void setEmbedSubtitles(bool embed);

    // 工具条上换档。灰掉的项递上来会被拒绝：界面上它点不动，但键盘那一路仍可能送到这里，
    // 而"选了却兑现不了"正是票面要避免的那件事。
    Q_INVOKABLE void setMediaType(int index);
    Q_INVOKABLE void setQualityTier(int index);
    // 工具条「格式」盒子的两个子菜单（票 22）。改完立刻持久化并递给服务层；
    // 灰掉的盒子递上来会被拒绝（与档位同一条理由）。
    Q_INVOKABLE void setFormatContainer(int index);
    Q_INVOKABLE void setFormatCodec(int index);
    // 类型=音频时格式盒的单级菜单（v0.3 票 06）。改完立刻持久化并递给服务层；
    // 灰掉的盒子递上来会被拒绝（与视频格式同一条理由）。
    Q_INVOKABLE void setFormatAudio(int index);
    // 设置窗那一节「默认档位」。改完立刻也在工具条上生效：用户改完看不到工具条跟着动，
    // 会以为没存上。当前上下文兑现不了它时，可用性重算会把它改回来并说明原因。
    Q_INVOKABLE void setDefaultMediaType(int index);
    Q_INVOKABLE void setDefaultQualityTier(int index);

    // 覆盖：用户在出处那一格换选了后端（ui.md 屏幕骨架 2）。下标是那一行的 backendChoices
    // 里的位置，界面只递下标、不递后端名——名字是显示用的，认后端要靠 id。
    Q_INVOKABLE void setBackendChoice(int row, int choice);

    // 媒体库的浏览与操作（票 03）。
    Q_INVOKABLE void setCategoryIndex(int index);
    Q_INVOKABLE void setSearchText(const QString &text);
    Q_INVOKABLE void setSortOrderIndex(int index);
    Q_INVOKABLE void play(int row);
    Q_INVOKABLE void openContainingFolder(int row);
    Q_INVOKABLE void openLibraryDirectory();
    // 删除是破坏性动作，确认对话框在界面上（ui.md：需要确认的走对话框）；
    // 能走到这里就是已经确认过了。认条目用库路径而不是行号：对话框开着的时候
    // 模型可能重排，行号会指错人。删不掉时返回 false 并在 notice 里说一句。
    Q_INVOKABLE bool removeEntry(const QString &libraryPath);

    // ---- 设置窗的动作 ----

    // row 一律是状态卡模型里的行号，认后端靠它换出来的 BackendId，不把 id 穿过 QML 边界。
    Q_INVOKABLE void installBackend(int row);
    Q_INVOKABLE void checkForBackendUpdates();
    Q_INVOKABLE void recheckBackend(int row);
    Q_INVOKABLE void startDouyinCookieLogin();
    Q_INVOKABLE void setYtdlpOverride(const QString &path);
    Q_INVOKABLE void setDouyinDirectory(const QString &path);
    // dtk 自托管服务（票 23）：key 用 DPAPI 加密；测试连接打 /system/status，
    // 结论由 connectionTested 异步送到状态卡。改地址/key 会把上一次测试结论清回未测试。
    Q_INVOKABLE void setDtkAddress(const QString &address);
    Q_INVOKABLE void setDtkApiKey(const QString &apiKey);
    Q_INVOKABLE void testDtkConnection();
    // ---- 连接类的动作（v0.3 票 08）----
    // 启用开关：从未配好过时递上来会被拒绝（界面上它灰着，键盘那一路仍可能送到这里）。
    Q_INVOKABLE void setProxyEnabled(bool enabled);
    Q_INVOKABLE void setProxyTypeIndex(int index);
    // A 案提交：非法（地址空/端口非 1–65535）返回 false + proxyError 红字，不持久化、
    // 保留上次合法值生效；合法即存并清错。改任一代理字段把测试结论清回未测试。
    Q_INVOKABLE bool commitProxyHost(const QString &host);
    Q_INVOKABLE bool commitProxyPort(const QString &port);
    Q_INVOKABLE void commitProxyUser(const QString &user);
    Q_INVOKABLE void commitProxyPassword(const QString &password);
    // QNAM + QNetworkProxy 按已提交字段配代理，GET YouTube generate_204，10s 超时。
    // 测「代理可达 + 鉴权通过」，非 yt-dlp 进程端到端（局限卡面如实说）。
    Q_INVOKABLE void testProxyConnection();
    // 1–8 默认 3。即时生效：调大即泵队列多起、调小不取消在飞（服务层语义）。
    Q_INVOKABLE void setMaxConcurrentIndex(int index);
    // 限速提交：空 = 不限速；纯数字或 K/M 后缀（大小写不敏感、允许小数）规范化后存；
    // 非法返回 false + limitRateError 红字，不生效不持久化。
    Q_INVOKABLE bool commitLimitRate(const QString &text);
    // ---- 归档类的动作（v0.6 票 05）----
    // 选预设：把对应模板串提交生效（编辑框由界面写回）。末项「自定义」是状态不是预设，
    // 递上来不动模板。
    Q_INVOKABLE void setNamingPresetIndex(int index);
    // 自定义模板提交（A 案）：复用票 03 校验，非法返回 false + namingPatternError 红字，
    // 不生效不持久化、保留上次合法值；合法即存并清错，经 syncModels 刷新任务详情预计路径。
    Q_INVOKABLE bool commitNamingPattern(const QString &text);
    // 编辑框每键入一次的活预览草稿：只刷新预览与红字（当场提示），不提交不持久化。
    // 草稿合法时预览跟草稿走（实时），非法时预览保持上次合法值、不产出半截路径。
    Q_INVOKABLE void previewNamingDraft(const QString &text);
    // 分目录规则单选：下标映射 directoryRules()，即时生效并持久化（存名字不存下标）。
    Q_INVOKABLE void setDirectoryRuleIndex(int index);
    // fromSettingsWindow 只决定「文件没跟着搬」那句提示说给哪个面：设置窗改的留在设置窗，
    // 工具条 / 解析窗改的走主窗 notice——改目录时用户站在哪个面，话就说给哪个面。
    Q_INVOKABLE void setLibraryDirectory(const QString &path, bool fromSettingsWindow);
    Q_INVOKABLE QString libraryFolderPath(const QUrl &folder) const;
    // 导出 / 导入下载列表（v0.3 票 07，设置窗常规类媒体库节）。导出聚合全部库条目成单个
    // JSON；导入产出主列表会话态待下载行（不触发下载、不建库记录），按去重键吸收。
    // 两者的结果都走 settingsNotice 细行（票 19 按入口路由先例：用户站在设置窗，话说给设置窗）。
    Q_INVOKABLE void exportList(const QString &path);
    Q_INVOKABLE void importList(const QString &path);
    Q_INVOKABLE void setThemeMode(int mode);
    Q_INVOKABLE void setRouteDefault(int row, int choice);
    Q_INVOKABLE void acceptProvisioningOffer();
    Q_INVOKABLE void declineProvisioningOffer();
    // 缺失项那几行命令是给人复制到终端里去的，所以给一个一键复制。
    Q_INVOKABLE void copyText(const QString &text);
    Q_INVOKABLE void copyTaskText(const QString &text);

    // ---- 微信代理的起停（票 08）----

    // 启动前的确认对话框在界面上（ui.md：需要确认的走对话框——提权与改系统代理都在这一档），
    // 能走到这里就是已经确认过了。两个动作都是异步的，结果由 proxyStateChanged 报。
    Q_INVOKABLE void startWeChatProxy();
    Q_INVOKABLE void stopWeChatProxy();

signals:
    void resolvingChanged();
    void noticeChanged();
    void settingsNoticeChanged();
    void categoryIndexChanged();
    void searchTextChanged();
    void sortOrderIndexChanged();
    // 合集详情显隐与标题共用一个通知（进出详情边界上一起变，照 resolveWindowChanged 先例）。
    void collectionDetailChanged();
    void collectionGridViewChanged();
    // 工具条上那两个下拉（票 06）：选择变了与可用性变了分成两个通知——
    // 用户换一次档只该动选中项，不该让下拉把整份列表重建一遍。
    void tierChanged();
    void tierSupportChanged();
    // 档位附注（票 04）：批次变了 / 换档了 / 可用性变了都要重算，共用这一个通知。
    void qualityDetailsChanged();
    void defaultTierChanged();
    // 格式选择变了 / 格式盒子可用性变了（票 22），与档位那两个通知同一个分法。
    void formatChanged();
    void formatSupportChanged();
    // 转发批次模型的 selectionChanged：QML 绑的是这一层的属性，模型自己不发通知给它。
    void selectionChanged();
    void spacePreviewChanged();
    void spaceBlockedChanged();
    void queueSummaryChanged();
    void smartModeChanged();
    void autoResumeDownloadsChanged();
    void closeActionChanged();
    void queueNotificationsChanged();
    void trayOpenRequested(bool showQueue);
    void trayExitRequested();
    // 字幕候选 / 勾选 / 摘要共用一个通知（它们在批次与勾选边界上一起变）；
    // 预设与嵌入开关是设置窗的持久化偏好，各自一个。
    void subtitleSelectionChanged();
    void subtitlePresetChanged();
    void embedSubtitlesChanged();
    // 连接类那一组属性共用的通知（提交边界上一起变，理由见属性声明处）。
    void proxyChanged();
    void maxConcurrentChanged();
    void limitRateChanged();
    // 归档那一组属性共用的通知（提交边界上一起变，理由见属性声明处）。
    void archiveChanged();
    // 解析窗那一组属性（显隐 / 标题 / 芯片 / 失败原因）共用的通知，理由见属性声明处。
    void resolveWindowChanged();
    // 把解析窗置前（raise + requestActivate）。显隐由 resolveWindowVisible 驱动，
    // 置前是单独一个动作：结果到达时无条件执行（票 18 取代票 15 的滚动），芯片点击也走它。
    void resolveWindowRaiseRequested();
    void batchSearchTextChanged();
    // 设置窗显隐与分类选中态共用的通知（理由同 resolveWindowChanged：它们在开关窗 /
    // 深链边界上一起变，拆两个信号只会让 QML 绑两遍同一件事）。
    void settingsWindowChanged();
    // 把设置窗置前（raise + requestActivate）。显隐由 settingsWindowVisible 驱动，
    // 置前是单独一个动作：齿轮 / Ctrl+, / 芯片深链都走它。
    void settingsWindowRaiseRequested();
    void backendsChanged();
    void libraryDirectoryChanged();
    void themeModeChanged();
    void routeTableChanged();
    void provisioningOfferChanged();
    // 登录终端已经拉起来了。界面上给一句提示，因为那个窗口不归本程序管、
    // 什么时候登录完只有人知道。
    void cookieLoginStarted();
    void proxyStateChanged();

private:
    bool resolveLinks(const QList<QUrl> &urls);
    bool hasPendingPreview() const;
    bool hasResolveFailure() const;
    void syncGroupedPreview();
    // 两个模型一起同步（票 18）：主列表收「库 + 被下载领走的行 + 直投载体行」，
    // 解析窗收这一批里还没被领走的条目（不收库行）。入库的领走行由库行接手。
    void syncModels();
    // 合集实体行模型随库与当前分类同步（v0.6 票 06）：种类取当前 tab，搜索词跨模型共享。
    // 详情态下若合集已空（末条删除）自动退出详情。
    void syncCollectionModel();
    // 把真收下的那一批记成「被下载领走」。单链接直投载体仍由服务层保留到 run 结束。
    void takeEntries(const QList<DownloadRequest> &accepted);
    // 收下之后的统一收尾：领走行移回主列表、标排队、行全被领走时藏窗。
    void enqueueAccepted(const QList<DownloadRequest> &accepted);
    void setResolveWindowVisible(bool visible);
    void setSettingsWindowVisible(bool visible);
    void setNotice(const QString &notice, const QString &tone = QStringLiteral("danger"));
    void setSettingsNotice(const QString &notice);
    void setSettingsWarning(const QString &notice);

    // Smart Mode 直下（票 16，ADR-0009；v0.3 票 03）：一次解析收尾后，若开关开着，就把这批里
    // 全部未处理的条目自动入队（单条 / 合集 / dtk 主页批 / 直投载体行一视同仁）。走 downloadBatch
    // 同一条路——排队、并发上限、专用后端优先与回退、失败态、入库与 sidecar 全部照旧，
    // 不新起一条下载路径。判定是 core 侧的 smartModeRequests。
    void maybeSmartModeDownload();

    // 重算档位的可用性（票 06），并在当前选择落到灰掉的档上时把它改到能用的档。
    // 解析出新的一批、路由表改了、后端换了都要跑一次：可用性是"这批链接会走哪个后端"的函数。
    void refreshTierSupport();
    // 待挑恰好 1 条时那一条的条目（票 04 增强与钉死共用的判据）；否则 nullopt。
    std::optional<MediaEntry> soleSelectableEntry() const;
    // 未处理、未被领走的解析条目（票 05 字幕候选并集与 soleSelectableEntry 共用）。
    QList<MediaEntry> pendingSelectableEntries() const;
    // 解析窗派发时这一条点名的字幕：勾选 ∩ 该条候选（缺的静默跳过）；音频路空。
    QStringList subtitleRequestsFor(const MediaEntry &entry) const;
    // 这一条这一次下载要不要钉死候选（票 04 决策 3/8）：单条批的派发，或该条失败后
    // 作为唯一未入库领走行的重试。批量与音频路一律 false。
    bool pinFormatsFor(const MediaEntry &entry) const;
    // 重算格式盒子的可用性（票 22）：类型=音频或 ffmpeg 缺失时灰掉 + 原因。
    void refreshFormatSupport();
    // 把默认档位取过来当作当前选择（改默认与启动时都走这一条），然后按可用性收一遍。
    void adoptDefaultTier();

    // 供给与环境检测的结论变了之后，重算三张卡与两个适配器的接线。
    void refreshBackends();
    void refreshBackendCards();
    void refreshDouyinEnvironment();
    void probeYtdlpVersion();
    // 生效的 yt-dlp 路径与托管 ffmpeg 的位置一起递进适配器：两者同属「这次起哪个进程、
    // 带什么合并依赖」，分开递就会有一条路径忘了刷。托管 ffmpeg 也在这里递给服务层
    // 抽首帧（票 20）：供给状态每轮刷新，装好的那一刻存量缺图行随之补齐。
    void applyYtDlpPaths();
    // 生效的 yt-dlp 路径。全项目只有这一处推导它，取值顺序的理由写在那里。
    QString resolveYtdlpPath() const;
    // 托管 ffmpeg 的可执行文件，不在就空串。合流与首帧抽帧共用这一份取值。
    QString managedFfmpegOrEmpty() const;
    void applyThemeMode(int mode);
    void loadPersistedSettings();
    bool ytdlpFileAvailable() const;
    // 连接类提交后的统一接线（v0.3 票 08）：按已提交字段算代理 URL（启用且配好才非空）
    // 递给适配器，限速一并递。起进程时读值，在飞进程不受影响（定案 6）。
    void applyConnectionSettings();
    // 改任一代理字段把测试结论清回未测试（照 dtk 地址/key 先例）。
    void clearProxyTest();

    QString m_ytdlpPath;
    QString m_ytdlpOverride;
    QString m_ytdlpVersion;
    QString m_douyinDirectory;
    // dtk 自托管服务（票 23）：地址默认预填 127.0.0.1:8000，key 默认空。
    QString m_dtkAddress;
    QString m_dtkApiKey;
    int m_themeMode = 0;
    bool m_provisioningOfferVisible = false;

    NetworkTransfer m_transfer;
    // 供给链路探测（ADR-0008）：先于 m_provisioner 声明，构造顺序就是依赖顺序。
    TcpLinkProbe m_linkProbe;
    BackendProvisioner m_provisioner;
    DouyinEnvironment m_douyinEnvironment;
    DouyinEnvironmentProbe m_probe;
    // 探针是为哪个目录跑的。它在飞的时候用户可能换目录，那时回来的结论说的已经是上一个目录。
    QString m_probeDirectory;
    YtDlpAdapter m_adapter;
    DouyinAdapter m_douyinAdapter;
    // dtk 适配器（票 23）：抖音的可选后端，真解析 + 服务端下载 + 取回。注册进路由候选，
    // 路由默认仍是 douyin-downloader（Router 不变），用户在路由表里选 dtk 才翻回真解析。
    DtkAdapter m_dtkAdapter;
    // dtk 测试连接的结论（状态卡消费）：untested / testing / ok / failed + 一句话 + 版本。
    QString m_dtkTestKey = QStringLiteral("untested");
    QString m_dtkTestDetail;
    QString m_dtkVersion;
    // 微信后端不是 BackendAdapter（它没有 URL 入口），走服务层另一个注入点。
    // 构造时给的是空的可执行文件路径：托管副本要等供给那边扫过磁盘才知道在哪儿，
    // refreshBackends() 会把真值填进去。
    WeChatAdapter m_wechat;
    ApplicationService m_service;
    EntryListModel m_model;
    QueueActions m_queueActions{m_model, m_service};
    SystemTray m_tray{m_service};
    // 解析窗的批次模型（票 18）：选择状态、退役标志那套机制原样复用，只是不收库行。
    EntryListModel m_batchModel;
    // 合集实体行模型（v0.6 票 06）：「播放列表」「频道」tab 的封面 / 标题 / 计数行。
    CollectionListModel m_collectionModel;
    // 列表 / 封面网格偏好（v0.6 票 07）：默认列表，启动时从 QSettings 读回。
    bool m_collectionGridView = false;
    // 当前详情过滤的合集身份（v0.6 票 06）：nullopt = 不在详情。镜像递给 m_model。
    std::optional<CollectionScope> m_collectionScope;
    // 被下载领走或导入（v0.3 票 07）、还没入库的行（票 18）。它们离开批次、住主列表，走既有
    // 进度 / 失败 / 重试；入库那一刻由库行接手（sync 的吸收），这里随之 prune。新解析换批不丢
    // 它们——丢弃的只是旧批**未下载**的行（服务层既有替换语义）。导入行与解析结果同待遇：
    // 会话态待下载、不自动下载、重启即散。
    QList<RoutedEntry> m_taken;
    BackendStatusModel m_backendCards;
    QProcess *m_versionProbe = nullptr;
    QString m_notice;
    QString m_settingsNotice;
    // 上一次代理启动失败时顶上去的那句。记着它才分得清"设置窗顶上这句是代理的失败原因"
    // 与"别的操作留下的提示"，后者不该被代理的重试成功清掉。
    QString m_proxyFailureNotice;
    QString m_settingsNoticeTone = QStringLiteral("accent");
    int m_categoryIndex = EntryListModel::defaultCategoryIndex();
    int m_sortOrderIndex = EntryListModel::defaultSortOrderIndex();
    QString m_searchText;
    // 上一次的 resolving：分得清「这一次通知是解析收尾」与「是解析开始」（票 15）。
    bool m_wasResolving = false;
    // 工具条上「智能模式」那颗开关的状态（票 16；v0.3 票 03）。默认开，启动时从 QSettings 读回
    //（旧键 download/autoAfterResolve 一次性迁移）。
    bool m_smartMode = true;
    bool m_autoResumeDownloads = false;
    QString m_closeAction = QStringLiteral("ask");
    bool m_queueNotifications = true;
    int m_restoredCount = 0;

    // ---- 字幕（v0.3 票 05）----
    // 解析窗的勾选：会话态，新批清空（不记勾选历史，照批量勾选政策）。
    QStringList m_subtitleSelection;
    // Smart Mode 字幕预设与嵌入开关：持久化偏好（设置窗 yt-dlp 类）。
    ytdlp::SubtitlePreset m_subtitlePreset = ytdlp::SubtitlePreset::None;
    bool m_embedSubtitles = false;

    // ---- 连接（v0.3 票 08）----
    // 已提交的合法值（A 案：非法输入不落这里）。默认类型 SOCKS5（本地 Clash 类混合
    // 端口最常见形态，定案 5）；账密可空 = 无鉴权，密码用 DPAPI 加密。
    bool m_proxyEnabled = false;
    ytdlp::ProxyType m_proxyType = ytdlp::ProxyType::Socks5;
    QString m_proxyHost;
    QString m_proxyPort;
    QString m_proxyUser;
    QString m_proxyPassword;
    // 红字按字段各持一份：合法提交地址不该清掉端口的红字（端口非法输入还留在框里）。
    QString m_proxyHostError;
    QString m_proxyPortError;
    QString m_proxyTestKey = QStringLiteral("untested");
    QString m_proxyTestDetail;
    // 配置代际：改任一代理字段递增；测试结论落地时对代际，不符即弃——
    // testing 中改字段后，旧结论不许复活覆盖「未测试」。
    int m_proxyConfigRevision = 0;
    int m_proxyTestRevision = 0;
    int m_maxConcurrent = 3;
    QString m_limitRate;
    QString m_limitRateError;
    ProxyProbe m_proxyProbe;

    // ---- 归档（v0.6 票 05）----
    // 非法模板红字（A 案：非法输入不落生效值）。生效的模板与规则住 m_service.library()，
    // 这一层只持红字与递属性，不另存一份模板/规则真相。
    QString m_namingPatternError;
    // 编辑框当前草稿（活预览用）：合法时预览跟它走，非法时预览回落生效值。空 = 还没键入。
    QString m_namingDraft;

    // ---- 解析窗的状态（票 18）----
    // 当前 / 最近一次解析是不是「拥有窗口的」那种（非直投）。直投不开窗，芯片也不出现。
    bool m_windowResolve = false;
    bool m_resolveWindowVisible = false;
    // 这一次解析的链接原文：标题没有合集标题时退到它。
    QString m_resolveUrlText;
    QString m_batchSearchText;

    // ---- 设置窗的状态（v0.2 票 02）----
    bool m_settingsWindowVisible = false;
    // 左栏分类的下标，0 = 常规。深链认 key 不认下标（翻译表在 .cpp），重排不会指错类。
    int m_settingsCategoryIndex = 0;

    // 档位（票 06）。两个值刻意分开：默认档位是持久化的偏好（设置窗那一节），
    // 当前选择是这一次会话的、会被可用性改掉的那一个。解析到 douyin 这类后端时，
    // 灰掉的档要改到能用的档上，而偏好不动——否则用户为一条抖音链接改一次档，
    // 下次粘 YouTube 链接就发现偏好被悄悄改了。
    TierSelection m_defaultTier;
    TierSelection m_tier;
    // 格式选择（票 22）。只有一份：工具条是唯一入口，选择本身即默认（持久化）。
    FormatSelection m_format;
    // 音频格式选择（v0.3 票 06）：与视频格式互不覆盖，独立持久化（download/audioFormat）。
    AudioFormat m_audioFormat = AudioFormat::Keep;
    QString m_formatReason;
    // 可用性变化时重算的两份原因列表（与 labels 同序）。缓存下来、比对过再发通知：
    // 批量下载期间每入库一条都会触发一次重算，次次发通知会让那两个下拉白白重建模型。
    QStringList m_mediaTypeReasons;
    QStringList m_qualityReasons;
    QString m_noticeTone = QStringLiteral("danger");
};

} // namespace octograb
