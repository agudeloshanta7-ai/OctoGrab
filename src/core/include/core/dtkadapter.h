#pragma once

#include <functional>

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QUrl>

#include <core/backendadapter.h>
#include <core/dtkoutput.h>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;

namespace octograb {

// dtk 的适配器（票 23，ADR-0015）：抖音的可选后端，接用户自托管的 dtk 数据服务。
// 与 douyin-downloader 的直投相反，dtk 是**真解析**——单条出元数据、主页 cursor 翻整批，
// 开解析窗、反选、自动下载开关照常规平台运转；下载走 dtk 服务端下载 + 文件取回进临时区。
//
// 形态由上游决定（照 DouyinAdapter 头注的分工）：
// 1. 真解析：canResolve 真、resolvesToUrlOnly 假。解析先 GET /tools/parse-url 认链接形状
//    （短链 needs_expansion 时 POST /parse 展开），单条 → /douyin/video，主页 → /douyin/user/posts
//    cursor 翻完全部页，图文/直播过滤出批次。
// 2. 服务端下载 + 取回：POST /downloads（skip_existing）→ 轮询 /downloads/{id} → 取回视频文件。
//    一条产物一条库行，元数据用解析时已得的条目。
// 3. 不自动回退（fallsBackToGeneric 假）：yt-dlp 对抖音必败账没变，跨语义回退 douyin-downloader
//    会把元数据行突然变载体行。手动覆盖与路由表仍是逃生门。
//
// HTTP 走 QNAM 异步（照 NetworkTransfer/CoverFetcher 先例），每个请求带 X-API-Key。
// 测试注假 dtk 服务（loopback 上的假 HTTP 服务）不联网。纯函数映射与话术在 dtkoutput。
class DtkAdapter : public BackendAdapter
{
    Q_OBJECT
public:
    // 地址与 key 由设置窗给；地址空是合法状态（还没配），动作可读失败。
    // 轮询间隔与两个超时留给测试注短值（照 MediaTranscoder 先例）。
    DtkAdapter(QString baseUrl,
               QString apiKey,
               QString stagingDirectory,
               QObject *parent = nullptr,
               int pollIntervalMs = 1000,
               int taskTimeoutMs = 5 * 60 * 1000,
               int downloadTimeoutMs = 30 * 60 * 1000);
    ~DtkAdapter() override;

    BackendId id() const override;
    bool accepts(const QUrl &url) const override;
    // 真解析（默认 canResolve 真、resolvesToUrlOnly 假），不自动回退。
    bool fallsBackToGeneric() const override;
    Provenance provenanceFor(const QString &platform) const override;

    // 质量阶梯与音频全灰（dtk 下载端点无质量参数）。结论出自 dtkoutput 纯函数。
    TierSupport supportsMediaType(MediaType mediaType) const override;
    TierSupport supportsQuality(QualityTier quality) const override;

    void resolve(const QUrl &url, quint64 requestId = 0) override;
    void cancelResolve(quint64 requestId) override;
    void download(const MediaEntry &entry, const TierSelection &tier) override;
    void resumeRemote(const MediaEntry &entry, const dtk::RemoteDownload &remote);

    // 设置窗改了地址 / key 时换掉。在飞的请求用的是发起那一刻的配置快照，不受影响。
    void setConfiguration(const QString &baseUrl, const QString &apiKey);

    // 设置窗「测试连接」：拿当前 key 打 GET /system/status，如实报连通/鉴权/版本。
    // 结果由 connectionTested 送达（ok + 一句可直接显示的话）。
    void testConnection();

signals:
    void submitted(const MediaEntry &entry, const dtk::RemoteDownload &remote);
    // ok + 一句可直接显示的话 + 版本（ok 时有值，失败时空）。版本单独带出来，
    // 状态卡用它填版本行，不去解析那句显示文案。
    void connectionTested(bool ok, const QString &detail, const QString &version);

private:
    struct Config {
        QString baseUrl;
        QString apiKey;
    };
    struct HttpResponse {
        int status = 0;            // 0 = 传输层失败（连不上 / 超时），没有 HTTP 响应
        QString transportError;    // 传输层错误串（仅日志用，不进界面）
        QByteArray body;
        bool transient = false;
    };
    struct ResolveJob;
    struct DownloadJob;
    void beginDownload(const MediaEntry &entry, const std::optional<dtk::RemoteDownload> &remote);
    QString endpointHash(const Config &config) const;

    // 发一个请求：填 X-API-Key 与（POST 时）Content-Type，设传输超时，finished 时把
    // 状态码与响应体交给回调。context 是连接的生命周期锚——它被销毁时连接自动断开，
    // 于是取消一次解析/下载只要删掉它的 job，迟到的响应不会再触发任何动作。
    void send(const Config &config,
              const QByteArray &method,
              const QUrl &url,
              const QByteArray &body,
              int timeoutMs,
              QObject *context,
              std::function<void(const HttpResponse &)> callback);
    // 信封拆解在 dtkoutput（纯函数）。这里只管 IO 与编排。
    QUrl apiUrl(const Config &config, const QString &path) const;

    // 解析链的各步。配置快照存在 job 里（发起那一刻的 m_config），各步读它，
    // 于是设置窗中途改地址/key 不会混进在飞的这一次。job 同时是所有连接的 context。
    void identifyLink(ResolveJob *job);
    // 数据端点共用的一步：postBody 空 = GET、非空 = POST；wait=30，202 回落 pollTask，
    // 成功把 data 交 onDone，失败整次解析失败。expandShortLink/fetchVideo/fetchPostsPage 共用。
    void requestData(ResolveJob *job, const QUrl &url, const QByteArray &postBody,
                     std::function<void(const QJsonObject &)> onDone);
    void expandShortLink(ResolveJob *job);
    void handleParseResult(ResolveJob *job, const QJsonObject &result);
    void fetchVideo(ResolveJob *job, const QString &awemeId);
    void fetchPostsPage(ResolveJob *job, const QString &cursor);
    void handlePostContent(ResolveJob *job, const QJsonObject &content);
    void handlePostsPage(ResolveJob *job, const QJsonObject &page);
    // wait=30 回落：202 拿到 task_id 后轮询 /tasks/{id}，done 把结果交 onDone，failed 报失败。
    void pollTask(ResolveJob *job, const QString &taskId,
                  std::function<void(const QJsonObject &)> onDone);
    void failResolve(ResolveJob *job, const QString &reason);
    void finishResolve(ResolveJob *job);

    // 下载链的各步。
    void startDownload(DownloadJob *job);
    void pollDownload(DownloadJob *job);
    void fetchVideoFile(DownloadJob *job, const QJsonObject &record);
    void failDownload(DownloadJob *job, const QString &reason, bool transient = false,
                      bool diskFull = false);
    void finishDownload(DownloadJob *job);

    Config m_config;
    QString m_stagingDirectory;
    QNetworkAccessManager *m_manager;
    int m_pollIntervalMs;
    int m_taskTimeoutMs;
    int m_downloadTimeoutMs;
    // 当前在飞的解析（单条；新解析换旧解析）。空 = 没有解析在飞。
    ResolveJob *m_resolveJob = nullptr;
};

} // namespace octograb
