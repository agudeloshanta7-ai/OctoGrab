#include "candidatepreview.h"

#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QSet>
#include <QTimer>
#include <QtEndian>

namespace {
constexpr int MiB = 1024 * 1024;

QByteArrayView box(QByteArrayView data, QByteArrayView type)
{
    while (data.size() >= 8) {
        auto size = qFromBigEndian<quint32>(data.data());
        if (size < 8 || size > data.size())
            break;
        if (data.sliced(4, 4) == type)
            return data.sliced(8, size - 8);
        data = data.sliced(size);
    }
    return {};
}
}

// 每次点击独占网络、解码与计时。取消先解绑回调，abort 也可能同步触发 finished。
struct CandidatePreview::Job : QObject
{
    CandidatePreview *owner;
    QNetworkAccessManager network;
    QNetworkReply *reply = nullptr;
    QProcess decoder;
    QTimer deadline;
    QUrl source;
    QSet<QUrl> visited;
    QString tool;
    QByteArray body;
    int remaining = 8 * MiB;
    double seconds = 0;

    Job(CandidatePreview *parent, const QString &path) : QObject(parent), owner(parent), tool(path)
    {
        deadline.setSingleShot(true);
        deadline.setTimerType(Qt::PreciseTimer);
        connect(&deadline, &QTimer::timeout, this, [this] { finish(tr("预览超时")); });
        deadline.start(10000);
    }

    void stop()
    {
        deadline.stop();
        if (reply) {
            reply->disconnect(this);
            reply->abort();
        }
        decoder.disconnect(this);
        if (decoder.state() != QProcess::NotRunning)
            decoder.kill();
        deleteLater();
    }

    void finish(const QString &error, const QByteArray &png = {})
    {
        if (owner->m_job != this)
            return;
        owner->m_job = nullptr;
        stop();
        owner->m_error = error;
        owner->m_seconds = seconds;
        if (!png.isEmpty())
            owner->m_frame = "data:image/png;base64," + QString::fromLatin1(png.toBase64());
        emit owner->changed();
    }

    void begin(const QVariantMap &media, const QString &proxy)
    {
        if (!media.value("restricted").toString().isEmpty())
            return finish(media.value("restricted").toString());
        if (!QFileInfo(tool).isFile())
            return finish(tr("未安装 FFmpeg，无法预览"));
        source = QUrl(media.value("url").toString(), QUrl::StrictMode);
        if (!source.isValid() || source.host().isEmpty() || !source.userInfo().isEmpty()
            || (source.scheme() != "http" && source.scheme() != "https"))
            return finish(tr("不支持此资源地址"));
        if (proxy.isEmpty()) {
            network.setProxy(QNetworkProxy::NoProxy);
        } else {
            const QUrl url(proxy);
            if (!url.isValid() || url.host().isEmpty() || url.port() <= 0
                || (url.scheme() != "http" && url.scheme() != "socks5"))
                return finish(tr("当前代理不支持预览"));
            network.setProxy(QNetworkProxy(url.scheme() == "http" ? QNetworkProxy::HttpProxy
                                                                 : QNetworkProxy::Socks5Proxy,
                                           url.host(), url.port(), url.userName(QUrl::FullyDecoded),
                                           url.password(QUrl::FullyDecoded)));
        }
        fetch(source, media.value("protocol") == "HLS" ? Part::Playlist : Part::Mp4, media);
    }

    enum class Part { Mp4, Playlist, Segment };
    void fetch(QUrl url, Part part, const QVariantMap &credentials = {})
    {
        url.setFragment({});
        if (!url.isValid() || url.scheme() != source.scheme() || url.authority() != source.authority())
            return finish(tr("不支持跨来源预览"));
        if (visited.contains(url))
            return finish(tr("清单引用重复"));
        visited.insert(url);
        const bool range = part == Part::Mp4;
        const int limit = range ? 2 * MiB : part == Part::Playlist ? 65536 : remaining;
        QNetworkRequest request(url);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        request.setRawHeader("Accept-Encoding", "identity");
        for (const auto &name : {"cookie", "userAgent"}) {
            const auto value = credentials.value(name).toString().toUtf8();
            if (!value.isEmpty() && !value.contains('\r') && !value.contains('\n'))
                request.setRawHeader(QByteArray(name) == "cookie" ? "Cookie" : "User-Agent", value);
        }
        if (range)
            request.setRawHeader("Range", "bytes=0-2097151");
        body.clear();
        reply = network.get(request);
        reply->setReadBufferSize(32768);
        connect(reply, &QNetworkReply::metaDataChanged, this, [this, range] {
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 401 || status == 403)
                return finish(tr("未获授权或链接已过期"));
            if (status >= 300 && status < 400)
                return finish(tr("预览不跟随重定向"));
            if (range) {
                const auto header = reply->rawHeader("Content-Range");
                const QByteArray prefix = "bytes 0-2097151/";
                if (status != 206 || !header.startsWith(prefix)
                    || header.mid(prefix.size()).toLongLong() <= 2 * MiB)
                    return finish(tr("无法限量读取此视频"));
            } else if (status != 200) {
                return finish(tr("无法读取预览"));
            }
        });
        connect(reply, &QNetworkReply::readyRead, this, [this, limit, range] {
            const auto chunk = reply->read(limit - body.size());
            body += chunk;
            remaining -= chunk.size();
            if (body.size() == limit && (!range || reply->bytesAvailable()))
                finish(tr("超过预览读取上限"));
        });
        connect(reply, &QNetworkReply::finished, this, [this, limit, range, part, url] {
            const bool failed = reply->error() || body.isEmpty() || (range && body.size() != limit);
            reply->deleteLater();
            reply = nullptr;
            if (failed)
                return finish(tr("无法读取预览，请检查网络"));
            if (part == Part::Playlist)
                return playlist(url);
            if (range) {
                const auto header = box(box(body, "moov"), "mvhd");
                if (header.size() < 20 || header[0] != 0)
                    return finish(tr("样本中没有可用的视频索引"));
                const auto scale = qFromBigEndian<quint32>(header.data() + 12);
                const auto duration = qFromBigEndian<quint32>(header.data() + 16);
                if (scale && duration != UINT32_MAX)
                    seconds = double(duration) / scale;
            }
            decode(range ? "mov" : "mpegts");
        });
    }

    // 至多一层主清单。仅取明文点播的首个独立分片，子请求不继承凭据。
    void playlist(const QUrl &url)
    {
        if (!body.startsWith("#EXTM3U") || body.contains("#EXT-X-KEY")
            || body.contains("#EXT-X-SESSION-KEY") || body.contains("#EXT-X-MAP")
            || body.contains("#EXT-X-BYTERANGE"))
            return finish(tr("仅支持明文 TS 点播预览"));
        const auto lines = body.split('\n');
        if (body.contains("#EXT-X-STREAM-INF:")) {
            if (visited.size() != 1)
                return finish(tr("不支持多层嵌套清单"));
            static const QRegularExpression rate(R"((?:[:,])BANDWIDTH=(\d+)(?:,|$))");
            qint64 lowest = LLONG_MAX;
            QByteArray child;
            for (int i = 0; i + 1 < lines.size(); ++i) {
                const auto line = lines[i].trimmed();
                if (!line.startsWith("#EXT-X-STREAM-INF:"))
                    continue;
                const auto value = rate.match(QString::fromUtf8(line)).captured(1).toLongLong();
                if (value > 0 && value < lowest) {
                    lowest = value;
                    child = lines[i + 1].trimmed();
                }
            }
            if (child.isEmpty() || child.startsWith('#'))
                return finish(tr("没有可预览的档位"));
            return fetch(url.resolved(QUrl::fromEncoded(child, QUrl::StrictMode)), Part::Playlist);
        }
        QByteArray first;
        int count = 0;
        double duration = 0, total = 0;
        bool ended = false;
        for (auto line : lines) {
            line = line.trimmed();
            if (line == "#EXT-X-ENDLIST") {
                ended = true;
            } else if (line.startsWith("#EXTINF:")) {
                if (duration)
                    return finish(tr("分片时长无效"));
                duration = line.mid(8).split(',').first().toDouble();
                if (!(duration > 0) || !qIsFinite(duration))
                    return finish(tr("分片时长无效"));
            } else if (!line.isEmpty() && !line.startsWith('#')) {
                if (!duration || ended)
                    return finish(tr("点播清单无效"));
                if (++count == 1)
                    first = line;
                total += duration;
                duration = 0;
            }
        }
        if (!ended || duration || count < 2 || !qIsFinite(total))
            return finish(tr("无法限量读取此点播清单"));
        seconds = total;
        fetch(url.resolved(QUrl::fromEncoded(first, QUrl::StrictMode)), Part::Segment);
    }

    void decode(const QString &format)
    {
        connect(&decoder, &QProcess::errorOccurred, this, [this](auto error) {
            if (error == QProcess::FailedToStart)
                finish(tr("无法启动 FFmpeg"));
        });
        connect(&decoder, &QProcess::finished, this, [this](int code, auto status) {
            const auto png = decoder.readAllStandardOutput();
            if (code || status != QProcess::NormalExit || png.isEmpty())
                return finish(tr("样本无法独立解码"));
            finish({}, png);
        });
        decoder.start(tool, {"-loglevel", "quiet", "-protocol_whitelist", "pipe",
                             "-f", format, "-i", "pipe:0", "-map", "0:V:0", "-frames:v", "1",
                             "-vf", "scale=320:180:force_original_aspect_ratio=decrease,setsar=1",
                             "-c:v", "png", "-f", "image2pipe", "pipe:1"});
        decoder.write(body);
        decoder.closeWriteChannel();
    }
};

void CandidatePreview::start(const QVariantMap &media, const QString &tool, const QString &proxy)
{
    cancel();
    m_job = new Job(this, tool);
    m_job->begin(media, proxy);
}

void CandidatePreview::cancel()
{
    if (m_job)
        m_job->stop();
    m_job = nullptr;
    m_frame.clear();
    m_error.clear();
    m_seconds = 0;
    emit changed();
}
