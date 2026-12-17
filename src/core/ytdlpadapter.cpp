#include <core/ytdlpadapter.h>

#include <memory>
#include <QDebug>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTimer>
#include <QTemporaryFile>
#include <QRegularExpression>

#include <core/platform.h>
#include <core/ytdlpoutput.h>

namespace octograb {

namespace {

// 失败原因一律是翻译过的两句话（ui.md：`<出了什么>。<你可以怎么办>`，禁止贴后端 stderr）。
// 后端自己说了什么进日志，不进界面——人工验收时看日志，用户看这一句。
// "要登录态"与"内容不可见"分开翻译在 ytdlpoutput 里，那里是纯函数、能拿真实 stderr 测。
const QString kReasonNotStarted =
    QStringLiteral("yt-dlp 没能启动。到设置里检查它的可执行文件路径。");
const QString kReasonProductMissing =
    QStringLiteral("没能从临时区取到 yt-dlp 的产物。再试一次。");

const QString kResultFileSuffix = QStringLiteral(".octograb-result");

// 被 cancelDownload 杀掉的进程打这个标记：finished 仍会来（CrashExit），但那是用户
// 主动的暂停/取消，不是失败——事件全吞，状态迁移由服务层驱动（票 09 定案 2/5）。
const char kKilledProperty[] = "octograbKilled";
// 取消（而非暂停）再打这个标记：删文件推迟到 finished 再做——Windows 上
// 杀进程是异步的，垂死进程还握着 .part 句柄，立即删会撞共享冲突。
const char kDiscardOnDeathProperty[] = "octograbDiscardOnDeath";
// 取消那一刻的删净代际：finished 迟到时新下载可能已递增代际，守卫要认取消时的值。
const char kDiscardRevisionProperty[] = "octograbDiscardRevision";

bool directPlaylist(const QUrl &url)
{
    return url.path().endsWith(QStringLiteral(".m3u8"), Qt::CaseInsensitive);
}

// 央视播放器专用分片可成功封装却无法正常解码。用网页解析公开流，
// 并核对清单中的 GUID，避免把同页其他候选下载成主视频。
QString cctvPlayerId(const MediaEntry &entry)
{
    if (!entry.web || !entry.web->discovered)
        return {};
    const auto host = entry.sourceUrl.host();
    if (host != QStringLiteral("cctv.com") && !host.endsWith(QStringLiteral(".cctv.com")))
        return {};
    static const QRegularExpression playlist(QStringLiteral(
        R"(^/asp/(?:h5e|enc2?)/hls/(?:[^/]+/)+([0-9a-fA-F]{32})/[^/]+\.m3u8$)"));
    return playlist.match(entry.web->url.path()).captured(1).toLower();
}

// yt-dlp 的 stdin 配置使用 shlex。带签名的 URL 及认证参数不进入进程参数表。
QByteArray quotedOption(QString value)
{
    return "'" + value.replace(QLatin1Char(39), QStringLiteral("'\\''")).toUtf8() + "'\n";
}

void startProcess(QProcess *process, const QByteArray &input)
{
    process->start();
    if (!input.isEmpty()) {
        process->write(input);
        process->closeWriteChannel();
    }
}

// 用每进程独占的 Netscape cookie jar，避免向其他 CDN 全局附加 Cookie 请求头。
bool writeCookies(QTemporaryFile &file, const WebMedia &media)
{
    if (!file.open())
        return false;
    QByteArray data("# Netscape HTTP Cookie File\n");
    const auto domain = media.url.host(QUrl::FullyEncoded).toUtf8();
    for (const QString &pair : media.cookie.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const auto pos = pair.indexOf(QLatin1Char('='));
        if (pos <= 0 || pair.contains(QLatin1Char('\t')) || pair.contains(QLatin1Char('\n'))
            || pair.contains(QLatin1Char('\r')))
            return false;
        data += domain + "\tFALSE\t/\t"
                + (media.url.scheme() == QStringLiteral("https") ? "TRUE" : "FALSE")
                + "\t0\t" + pair.left(pos).trimmed().toUtf8() + '\t'
                + pair.mid(pos + 1).trimmed().toUtf8() + '\n';
    }
    const bool ok = file.write(data) == data.size() && file.flush();
    file.close();
    return ok;
}

bool succeeded(int exitCode, QProcess::ExitStatus exitStatus)
{
    return exitCode == 0 && exitStatus == QProcess::NormalExit;
}

// finished 回调的起手式，两个动作共用：成败、后端自己说的话，然后把进程所有权交还事件循环。
// stderr 必须在 deleteLater 之前读：读的是还活着的进程。
struct FinishedReport {
    bool ok;
    QString backendOutput;
};

FinishedReport takeFinished(QProcess *process, int exitCode, QProcess::ExitStatus exitStatus)
{
    const bool ok = succeeded(exitCode, exitStatus);
    const QString backendOutput = QString::fromUtf8(process->readAllStandardError()).trimmed();
    process->deleteLater();
    return FinishedReport{ok, backendOutput};
}

// 进程起不来（可执行文件路径没配、被杀软拦了）在界面上只有一句「没能启动」，
// 具体原因留一条日志，否则人工验收时只看得见「什么都没发生」。
void warnOnStartFailure(QProcess *process)
{
    QObject::connect(process,
                     &QProcess::errorOccurred,
                     process,
                     [process](QProcess::ProcessError error) {
                         if (error == QProcess::FailedToStart)
                             qWarning() << "yt-dlp 起不来:" << process->program()
                                        << process->errorString();
                     });
}

} // namespace

YtDlpAdapter::YtDlpAdapter(QString executablePath,
                           QString ffmpegLocation,
                           QString stagingDirectory,
                           QObject *parent)
    : BackendAdapter(parent),
      m_executablePath(std::move(executablePath)),
      m_ffmpegLocation(std::move(ffmpegLocation)),
      m_stagingDirectory(std::move(stagingDirectory))
{
}

BackendId YtDlpAdapter::id() const
{
    return BackendId::YtDlp;
}

void YtDlpAdapter::setExecutablePath(const QString &executablePath)
{
    m_executablePath = executablePath;
}

const QString &YtDlpAdapter::executablePath() const
{
    return m_executablePath;
}

void YtDlpAdapter::setFfmpegLocation(const QString &path)
{
    m_ffmpegLocation = path;
}

void YtDlpAdapter::setProxyUrl(const QString &proxyUrl)
{
    m_proxyUrl = proxyUrl;
}

void YtDlpAdapter::setLimitRate(const QString &limitRate)
{
    m_limitRate = limitRate;
}

bool YtDlpAdapter::accepts(const QUrl &url) const
{
    // 通用后端：yt-dlp 支持上千个站点，逐个列 host 既列不全也维护不动。
    // 认不出来的链接一律接下来，让 yt-dlp 自己说「不支持」——它那句比我们猜准。
    const QString scheme = url.scheme().toLower();
    return (scheme == QLatin1StringView{"http"} || scheme == QLatin1StringView{"https"})
           && !url.host().isEmpty();
}

Provenance YtDlpAdapter::provenanceFor(const QString &platform) const{
    // 同一个后端在不同平台上产物不一样：抖音经 yt-dlp 下到的是带水印的那一版
    // （spec 的 Problem Statement 里，用户每次要权衡的就是这件事），已核实，所以按平台判。
    // 其余平台 yt-dlp 取的是源流，按无水印报——这个默认是乐观的：哪天核实出第二个
    // 带水印的平台，往这个判断里加一个名字，别让它悄悄继续报 true。
    return Provenance{BackendId::YtDlp, platform != platforms::kDouyin};
}

QProcess *YtDlpAdapter::prepareProcess(const QStringList &arguments)
{
    auto *process = new QProcess(this);
    process->setProgram(m_executablePath);
    process->setArguments(arguments);
    warnOnStartFailure(process);
    return process;
}

void YtDlpAdapter::resolve(const QUrl &url, quint64 requestId)
{
    if (directPlaylist(url)) {
        // 直链不需要解析网页。避免上游把临时路径作为标题、ID 或缩略图。
        MediaEntry entry;
        entry.platform = url.host();
        entry.contentId = QStringLiteral("hls-") + QString::fromLatin1(
            QCryptographicHash::hash(url.toEncoded(), QCryptographicHash::Sha256).toHex().left(24));
        entry.title = url.host();
        entry.sourceUrl = url.adjusted(QUrl::RemoveUserInfo | QUrl::RemovePath
                                       | QUrl::RemoveQuery | QUrl::RemoveFragment);
        entry.web.emplace();
        entry.web->url = url;
        entry.web->discovered = false;
        QTimer::singleShot(0, this, [this, url, entry, requestId] { emit resolved(url, {entry}, requestId); });
        return;
    }
    QProcess *process = prepareProcess(ytdlp::resolveArguments(url, m_proxyUrl));
    m_resolveProcesses.insert(requestId, process);

    // 解析结果要回带请求 URL：真实子进程是异步的，迟到的结果不能覆盖更新的一次请求。
    connect(process,
            &QProcess::finished,
            this,
            [this, url, process, requestId](int exitCode, QProcess::ExitStatus exitStatus) {
                m_resolveProcesses.remove(requestId);
                const QByteArray output = process->readAllStandardOutput();
                const FinishedReport report = takeFinished(process, exitCode, exitStatus);
                const QList<MediaEntry> entries = ytdlp::parseDumpJson(output, url);
                // 合集里夹着一条取不到的内容（私密的、已删的）时 yt-dlp 会继续走完其余的、
                // 但退出码非 0。那时该报的是「解析出了这些条目」，不是「整批失败」：
                // 一条视频不该让一个频道批量下不了。一条都没解析出来才是真失败。
                if (!report.ok && entries.isEmpty()) {
                    qWarning() << "yt-dlp 解析失败:" << url.toString() << report.backendOutput;
                    emit resolveFailed(
                        ResolveFailure{url,
                                       ytdlp::resolveFailureReason(report.backendOutput,
                                                                   platformForUrl(url))}, requestId);
                    return;
                }
                if (!report.ok)
                    qWarning() << "yt-dlp 解析部分失败（已按解析出的条目继续）:"
                               << url.toString() << report.backendOutput;
                emit resolved(url, entries, requestId);
            });

    // 进程起不来时 finished 不会发（只有 errorOccurred），同样要收尾，
    // 否则界面永远停在「正在解析…」。
    connect(process,
            &QProcess::errorOccurred,
            this,
            [this, url, process, requestId](QProcess::ProcessError error) {
                if (error != QProcess::FailedToStart)
                    return;
                m_resolveProcesses.remove(requestId);
                process->deleteLater();
                emit resolveFailed(ResolveFailure{url, kReasonNotStarted}, requestId);
            });

    process->start();
}

void YtDlpAdapter::cancelResolve(quint64 requestId)
{
    if (auto *process = m_resolveProcesses.take(requestId)) {
        // 不把主动终止解释成解析失败或启动回退。
        process->disconnect(this);
        connect(process, &QProcess::finished, process, &QObject::deleteLater);
        process->kill();
    }
}

void YtDlpAdapter::download(const MediaEntry &entry, const TierSelection &tier)
{
    QDir staging(m_stagingDirectory);
    if (!staging.mkpath(QStringLiteral("."))) {
        qWarning() << "临时区建不出来:" << m_stagingDirectory;
        emit downloadFailed(DownloadFailure{entry.platform,
                                            entry.contentId,
                                            kReasonProductMissing});
        return;
    }

    static const QRegularExpression invalidId(QStringLiteral(R"([\\/:*?"<>|\r\n])"));
    if (entry.contentId.isEmpty() || entry.contentId.contains(invalidId)) {
        emit downloadFailed({entry.platform, entry.contentId, kReasonProductMissing});
        return;
    }
    const QString key = dedupeKey(entry);
    const QString prefix = entry.contentId.toCaseFolded();
    const bool privateMedia = entry.web || directPlaylist(entry.sourceUrl);
    if (!m_stagingOwners.contains(prefix)) {
        m_stagingOwners.insert(prefix, key);
        if (!privateMedia)
            m_preexisting.insert(key, ytdlp::stagedFilesForContent(
                staging.entryList(QDir::Files), entry.contentId));
    } else if (m_stagingOwners.value(prefix) != key) {
        m_stagingOwners[prefix].clear();
    }
    // 合并多格式时产物名与扩展名都由 yt-dlp 决定，所以让它自己把最终路径写进这个文件。
    const QString resultFilePath = staging.absoluteFilePath(entry.contentId + kResultFileSuffix);
    // 上一次失败留下的结果文件会让这一次读到旧路径。
    QFile::remove(resultFilePath);

    auto cookies = std::make_unique<QTemporaryFile>();
    if (privateMedia && (m_stagingOwners.value(prefix) != key || removeStagedFilesFor(key))) {
        emit downloadFailed({entry.platform, entry.contentId, kReasonProductMissing});
        return;
    }
    QStringList arguments = ytdlp::downloadArguments(
        tier, m_stagingDirectory, resultFilePath, entry.sourceUrl, m_ffmpegLocation,
        ytdlp::pinnedFormatFor(entry, tier), entry.requestedSubtitles,
        privateMedia ? QString() : m_proxyUrl, m_limitRate);
    QByteArray input;
    if (privateMedia) {
        arguments.removeLast();
        const auto cctvId = cctvPlayerId(entry);
        arguments << QStringLiteral("--ignore-config") << QStringLiteral("--config-locations")
                  << QStringLiteral("-");
        if (cctvId.isEmpty())
            arguments << QStringLiteral("--force-generic-extractor");
        arguments << QStringLiteral("--match-filter")
                  << (cctvId.isEmpty() ? QStringLiteral("!is_live")
                                       : QStringLiteral("!is_live & id = %1").arg(cctvId))
                  << QStringLiteral("--downloader") << QStringLiteral("m3u8:native")
                  << QStringLiteral("--abort-on-unavailable-fragments")
                  << QStringLiteral("--fragment-retries") << QStringLiteral("5")
                  << QStringLiteral("--retries") << QStringLiteral("5")
                  << QStringLiteral("--concurrent-fragments") << QStringLiteral("4");
        if (!m_proxyUrl.isEmpty())
            input += "--proxy " + quotedOption(m_proxyUrl);
        arguments[arguments.indexOf(QStringLiteral("-o")) + 1] =
            staging.filePath(entry.contentId + QStringLiteral(".%(ext)s"));
        auto &selector = arguments[arguments.indexOf(QStringLiteral("-f")) + 1];
        selector.replace(QStringLiteral("height<="), QStringLiteral("height<=?"));
        if (entry.web && cctvId.isEmpty()) {
            const auto &media = *entry.web;
            if (!media.audioLanguage.isEmpty()) {
                selector = selector.section(QLatin1Char('/'), 0, 0);
                selector.replace(QStringLiteral("bestaudio"),
                                 QStringLiteral("bestaudio[language=%1]").arg(media.audioLanguage));
            }
            if (!media.cookie.isEmpty()) {
                if (!writeCookies(*cookies, media)) {
                    emit downloadFailed({entry.platform, entry.contentId,
                                         QStringLiteral("未能准备登录信息。请重新获取视频。")});
                    return;
                }
                arguments << QStringLiteral("--cookies") << cookies->fileName();
            }
            if (!media.userAgent.isEmpty())
                input += "--user-agent " + quotedOption(media.userAgent);
            if (media.discovered)
                input += "--referer " + quotedOption(entry.sourceUrl.toString(QUrl::FullyEncoded));
        }
        if (tier.mediaType == MediaType::Audio)
            arguments << QStringLiteral("--extract-audio");
        const auto mediaUrl = entry.web && cctvId.isEmpty() ? entry.web->url : entry.sourceUrl;
        input += quotedOption(mediaUrl.toString(QUrl::FullyEncoded));
    }
    QProcess *process = prepareProcess(arguments);
    if (!cookies->fileName().isEmpty())
        cookies.release()->setParent(process);
    m_downloadProcesses.insert(key, process);
    // 代际递增：取消后立刻重下时，旧进程迟到的退避删文件认代际即弃，
    // 不许删新下载的半截产物（与摘账「只认自己」同一条守卫理由）。
    ++m_discardRevision[key];

    // --newline 保证一行一条进度，所以能按行读；半行留在 QIODevice 的行缓冲里等下一次。
    // 被杀的进程缓冲里可能还有迟到的进度行：不吞掉会把已暂停的行翻回下载中（票 09）。
    connect(process, &QProcess::readyReadStandardOutput, this, [this, process, privateMedia, entry] {
        if (process->property(kKilledProperty).toBool())
            return;
        while (process->canReadLine()) {
            auto progress = ytdlp::parseProgressLine(QString::fromUtf8(process->readLine()));
            if (progress && privateMedia) {
                progress->platform = entry.platform;
                progress->contentId = entry.contentId;
            }
            if (progress.has_value())
                emit downloadProgressed(*progress);
        }
    });

    connect(process,
            &QProcess::finished,
            this,
            [this, entry, resultFilePath, process, key, privateMedia](int exitCode, QProcess::ExitStatus exitStatus) {
                // 摘账只认自己：暂停后立刻恢复时新进程已登记同一个键，旧进程的迟到
                // finished 不许把新进程的账摘掉。
                if (m_downloadProcesses.value(key) == process)
                    m_downloadProcesses.remove(key);
                const bool killed = process->property(kKilledProperty).toBool();
                const bool discardOnDeath = process->property(kDiscardOnDeathProperty).toBool();
                const FinishedReport report = takeFinished(process, exitCode, exitStatus);
                if (killed) {
                    // 进程已死，但 Windows 上句柄释放比退出通知晚（真窗口验收实测 200ms
                    // 时还锁着）：退避重试删几轮。删不掉的不算失败：.part 留临时区无害
                    //（重粘同链下载自然续上，定案 3）。
                    if (discardOnDeath) {
                        const int revision = process->property(kDiscardRevisionProperty).toInt();
                        QTimer::singleShot(200, this, [this, key, revision] {
                            scheduleDiscard(key, 0, revision);
                        });
                    }
                    return;
                }

                if (!report.ok) {
                    if (!privateMedia)
                        qWarning() << "yt-dlp 下载失败:" << entry.sourceUrl.toString()
                                   << report.backendOutput;
                    const bool missingFragment = privateMedia
                        && report.backendOutput.contains(QRegularExpression(
                            QStringLiteral(R"((?i)(?:fragment \d+ (?:not found|unavailable)|unable to download (?:video )?fragment|giving up after .*fragment))")));
                    const auto reason = missingFragment
                        ? QStringLiteral("视频分片下载失败，无法保存完整视频。请重试或重新获取视频。")
                        : ytdlp::downloadFailureReason(report.backendOutput, entry.platform);
                    emit downloadFailed(DownloadFailure{entry.platform, entry.contentId, reason});
                    return;
                }

                QFile result(resultFilePath);
                if (!result.open(QIODevice::ReadOnly)) {
                    qWarning() << "yt-dlp 没写出产物路径文件:" << resultFilePath;
                    emit downloadFailed(
                        DownloadFailure{entry.platform, entry.contentId, kReasonProductMissing});
                    return;
                }
                const QString stagedFilePath = QString::fromUtf8(result.readAll()).trimmed();
                result.close();
                QFile::remove(resultFilePath);

                if (stagedFilePath.isEmpty() || !QFileInfo::exists(stagedFilePath)
                    || (privateMedia && !QFileInfo(stagedFilePath).fileName().startsWith(
                            entry.contentId + QLatin1Char('.')))) {
                    qWarning() << "yt-dlp 报的产物不在临时区里:" << stagedFilePath;
                    emit downloadFailed(DownloadFailure{
                        entry.platform,
                        entry.contentId,
                        ytdlp::productMissingReason(report.backendOutput)});
                    return;
                }

                // 字幕附件（票 05）：命名约定 %(id)s.<lang>.srt，从临时区文件名里认。
                // 字幕下载失败 yt-dlp 只警告仍以 0 退出——认到几个算几个，静默不连坐视频。
                QStringList subtitleFiles;
                const QStringList stagedNames =
                    QDir(m_stagingDirectory).entryList(QDir::Files);
                for (const QString &name :
                     ytdlp::stagedSubtitleFiles(stagedNames, entry.contentId))
                    subtitleFiles.append(QDir(m_stagingDirectory).absoluteFilePath(name));

                MediaEntry product = entry;
                product.web.reset();
                if (privateMedia && !entry.web)
                    product.sourceUrl = entry.sourceUrl.adjusted(QUrl::RemoveUserInfo | QUrl::RemovePath
                                                                 | QUrl::RemoveQuery | QUrl::RemoveFragment);
                emit downloadCompleted(DownloadOutcome{
                    entry.platform,
                    entry.contentId,
                    {DownloadArtifact{product, stagedFilePath, subtitleFiles}},
                    provenanceFor(entry.platform),
                    QString(),
                });
            });

    connect(process,
            &QProcess::errorOccurred,
            this,
            [this, entry, process, key](QProcess::ProcessError error) {
                if (error != QProcess::FailedToStart)
                    return;
                if (m_downloadProcesses.value(key) == process)
                    m_downloadProcesses.remove(key);
                process->deleteLater();
                emit downloadFailed(
                    DownloadFailure{entry.platform, entry.contentId, kReasonNotStarted});
            });

    startProcess(process, input);
}

bool YtDlpAdapter::canPauseDownloads() const
{
    return true;
}

void YtDlpAdapter::cancelDownload(const QString &platform,
                                  const QString &contentId,
                                  bool discardStagedFiles)
{
    QProcess *process = m_downloadProcesses.value(dedupeKey(platform, contentId));
    if (process) {
        // 先打标记再杀：finished 是异步来的，标记必须在它之前立好。
        process->setProperty(kKilledProperty, true);
        if (discardStagedFiles) {
            process->setProperty(kDiscardOnDeathProperty, true);
            process->setProperty(kDiscardRevisionProperty,
                                 m_discardRevision.value(dedupeKey(platform, contentId)));
        }
        process->kill();
        return;
    }
    // 没有在飞进程（已暂停的那条取消）：直接删。
    if (discardStagedFiles)
        scheduleDiscard(dedupeKey(platform, contentId), 0,
                        m_discardRevision.value(dedupeKey(platform, contentId)));
}

QStringList YtDlpAdapter::discardableFiles(const QString &key) const
{
    const QString id = key.section(QLatin1Char('\n'), 1);
    if (m_stagingOwners.value(id.toCaseFolded()) != key)
        return {};
    // 只认分片、续传记录、分流中间文件、字幕与结果路径。保留完整媒体和未知后缀。
    static const QRegularExpression temporary(QStringLiteral(
        R"(^(?:octograb-result|[a-zA-Z]{2,3}(?:-[a-zA-Z0-9]+)*\.srt|)"
        R"((?:f[0-9]+\.)?(?:mp4|m4a|webm|mkv|ts|opus|mp3|ogg|flv)\.part(?:\.ytdl|-Frag\d+)?|)"
        R"(f[0-9]+\.(?:mp4|m4a|webm))$)"));
    const QDir staging(m_stagingDirectory);
    const auto existing = m_preexisting.value(key);
    QStringList paths;
    for (const QString &name : ytdlp::stagedFilesForContent(
             staging.entryList(QDir::Files | QDir::NoSymLinks), id)) {
        if (!existing.contains(name) && temporary.match(name.mid(id.size() + 1)).hasMatch())
            paths.append(staging.absoluteFilePath(name));
    }
    return paths;
}

qint64 YtDlpAdapter::discardableBytes(const QString &platform, const QString &contentId) const
{
    qint64 bytes = 0;
    for (const auto &path : discardableFiles(dedupeKey(platform, contentId)))
        bytes += QFileInfo(path).size();
    return bytes;
}

bool YtDlpAdapter::removeStagedFilesFor(const QString &key)
{
    bool remaining = false;
    for (const auto &path : discardableFiles(key))
        remaining |= !QFile::remove(path);
    return remaining;
}

void YtDlpAdapter::scheduleDiscard(const QString &key, int attempt, int revision)
{
    // 代际守卫：这条内容取消后已重下就停手——旧进程的迟到清理不许碰新 .part。
    if (m_discardRevision.value(key) != revision)
        return;
    const bool anyLeft = removeStagedFilesFor(key);
    if (!anyLeft || attempt >= 4)
        return;
    QTimer::singleShot(800 * (attempt + 1), this, [this, key, attempt, revision] {
        scheduleDiscard(key, attempt + 1, revision);
    });
}

} // namespace octograb
