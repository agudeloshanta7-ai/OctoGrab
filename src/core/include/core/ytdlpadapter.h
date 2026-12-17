#pragma once

#include <QHash>
#include <QString>
#include <QStringList>

#include <core/backendadapter.h>
#include <core/tier.h>

class QProcess;

namespace octograb {

// yt-dlp 适配器：通用后端。进程外驱动 yt-dlp 可执行文件，不链接、不 fork、不 vendoring（ADR-0001）。
// 档位翻译、后端参数构造与原始输出解析都在 ytdlpoutput 里，那里是纯函数、可用录制 fixture 测；
// 这一层只负责起进程、喂参数、把输出接回统一事件。
class YtDlpAdapter : public BackendAdapter
{
    Q_OBJECT
public:
    // 可执行文件位置由设置项手动指定（本票没有自动供给，那是票 07）；
    // 临时区也由外面给：产物落哪儿不该由适配器自己决定。
    YtDlpAdapter(QString executablePath,
                 QString ffmpegLocation,
                 QString stagingDirectory,
                 QObject *parent = nullptr);

    BackendId id() const override;
    bool accepts(const QUrl &url) const override;
    Provenance provenanceFor(const QString &platform) const override;

    void resolve(const QUrl &url, quint64 requestId = 0) override;
    void cancelResolve(quint64 requestId) override;
    void download(const MediaEntry &entry, const TierSelection &tier) override;

    // 暂停/恢复/取消（v0.3 票 09）：yt-dlp 的 .part 断点续传是上游默认 --continue 行为
    //（探针 09 实测 Resuming download at byte N），所以机制是杀进程 + 同参重启，
    // 不用挂起（占并发名额、长暂停可能断连、不冻 ffmpeg 合并子进程、Windows 专属）。
    bool canPauseDownloads() const override;
    qint64 discardableBytes(const QString &platform, const QString &contentId) const override;
    void cancelDownload(const QString &platform,
                        const QString &contentId,
                        bool discardStagedFiles) override;

    // 供给刚装好一份托管副本、或用户在设置窗改了路径时换掉它。
    // 已经起来的进程不受影响（它们的程序名早就传给了系统），改的是下一次起哪个。
    void setExecutablePath(const QString &executablePath);
    const QString &executablePath() const;
    // 托管 yt-dlp 配托管 ffmpeg 时由 AppSession 递进来；下载参数会带上
    // --ffmpeg-location，合流不再依赖用户 PATH 上碰巧有没有 ffmpeg。
    void setFfmpegLocation(const QString &path);
    // 下载代理与限速（v0.3 票 08）：AppSession 在设置提交时递进来，起进程时读当前值——
    // 代理是网络环境不是内容属性，不做逐条派发承诺（定案 6），在飞进程不受改动影响。
    // 代理作用于解析 + 下载（定案 1），限速只作用于下载（定案 4）。空串 = 不带该参数。
    void setProxyUrl(const QString &proxyUrl);
    void setLimitRate(const QString &limitRate);

private:
    // 建好进程、填上程序与参数，但不 start()：调用方连完信号再启动，
    // 因为 FailedToStart 可能是同步发出的，先启动后连接就会漏掉它。
    QProcess *prepareProcess(const QStringList &arguments);
    QStringList discardableFiles(const QString &key) const;
    bool removeStagedFilesFor(const QString &key);
    // 取消后的删净退避重试（Windows 句柄释放比进程退出通知晚）：200ms 首发、
    // 800ms 步进退避共五轮，删净即停；代际不符（取消后已重下）即弃。
    void scheduleDiscard(const QString &key, int attempt, int revision);

    QString m_executablePath;
    QString m_ffmpegLocation;
    QString m_stagingDirectory;
    QString m_proxyUrl;
    QString m_limitRate;
    QHash<quint64, QProcess *> m_resolveProcesses;
    // 在飞的下载进程（键 = 平台 + 内容 ID）：cancelDownload 靠它找到该杀谁。
    // finished / FailedToStart 时摘账；被杀的进程打标记，事件全吞（票 09）。
    QHash<QString, QProcess *> m_downloadProcesses;
    // 删净代际（票 09）：每次 download() 递增；退避清理认代际，取消后重下的新 .part 不被误删。
    QHash<QString, int> m_discardRevision;
    // 临时区文件名没有平台字段。不同任务共用前缀时放弃清理。
    QHash<QString, QString> m_stagingOwners;
    QHash<QString, QStringList> m_preexisting;
};

} // namespace octograb
