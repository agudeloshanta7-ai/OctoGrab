// Standalone experiment for controlled fixtures only.
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QProcess>
#include <QFileInfo>
#include <QTimer>
#include <QtEndian>

constexpr int MiB = 1024 * 1024;

struct Sample {
    QNetworkAccessManager network;
    QElapsedTimer clock;
    QTimer stop;
    QUrl source;
    QByteArray token;
    QString tool;
    QString cancel;
    bool restricted = false;
    int bytes = 0;
    double seconds = 0;
    QJsonArray frames;

    static QString responseError(const QNetworkReply &reply, int rangeBytes)
    {
        int status = reply.attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 403 || status == 401)
            return "expired";
        if (status >= 300 && status < 400)
            return "redirect";
        if (!rangeBytes)
            return status == 200 ? QString() : QString("http");
        auto header = reply.rawHeader("Content-Range");
        auto prefix = "bytes 0-" + QByteArray::number(rangeBytes - 1) + "/";
        if (status != 206 || !header.startsWith(prefix)
            || header.mid(prefix.size()).toLongLong() <= rangeBytes)
            return "range";
        return {};
    }

    QByteArray fetch(QUrl url, int limit, bool range = false)
    {
        if (url.scheme() != source.scheme() || url.authority() != source.authority())
            throw QString("origin");
        limit = qMin(limit, 8 * MiB - bytes);
        if (limit <= 0)
            throw QString("limit");
        QNetworkRequest request(url);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        request.setRawHeader("Accept-Encoding", "identity");
        if (url == source) {
            request.setRawHeader("Cookie", "sid=" + token);
            request.setRawHeader("Authorization", "Bearer " + token);
        }
        if (range)
            request.setRawHeader("Range", "bytes=0-" + QByteArray::number(limit - 1));

        QScopedPointer<QNetworkReply> reply(network.get(request));
        reply->setReadBufferSize(32768);
        QEventLoop loop;
        QByteArray body;
        QString error;
        auto read = [&] {
            if (error.isEmpty())
                error = responseError(*reply, range ? limit : 0);
            if (error.isEmpty() && reply->bytesAvailable()) {
                if (body.size() == limit) {
                    error = "limit";
                    loop.quit();
                    return;
                }
                auto chunk = reply->read(limit - body.size());
                bytes += chunk.size();
                body += chunk;
                if (cancel == "read")
                    error = "cancel";
                else if (!range && body.size() == limit)
                    error = "limit";
            }
            if (!error.isEmpty())
                loop.quit();
        };
        QObject::connect(reply.data(), &QNetworkReply::metaDataChanged, &loop, read);
        QObject::connect(reply.data(), &QNetworkReply::readyRead, &loop, read);
        QObject::connect(reply.data(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
        QObject::connect(&stop, &QTimer::timeout, &loop, &QEventLoop::quit);
        loop.exec();
        if (!reply->isFinished())
            reply->abort();
        if (!error.isEmpty())
            throw error;
        if (!stop.isActive())
            throw QString("timeout");
        if (reply->error() || body.isEmpty() || (range && body.size() != limit))
            throw QString("network");
        return body;
    }

    void decode(const QByteArray &data, QString format)
    {
        QProcess ff;
        QEventLoop loop;
        QObject::connect(&ff, &QProcess::finished, &loop, &QEventLoop::quit);
        // FFmpeg may close stdin after one frame while Qt still has bytes queued.
        QObject::connect(&ff, &QProcess::errorOccurred, &loop, [&](auto code) {
            if (code == QProcess::FailedToStart)
                loop.quit();
        });
        QObject::connect(&stop, &QTimer::timeout, &loop, &QEventLoop::quit);
        if (cancel == "decode")
            QObject::connect(&ff, &QProcess::started, &loop, &QEventLoop::quit, Qt::QueuedConnection);
        ff.start(tool, {"-loglevel", "quiet", "-protocol_whitelist", "pipe",
                        "-f", format, "-i", "pipe:0", "-frames:v", "1",
                        "-vf", "scale=160:90", "-pix_fmt", "rgb24", "-f", "rawvideo", "pipe:1"});
        ff.write(data);
        ff.closeWriteChannel();
        loop.exec();
        if (ff.state() != QProcess::NotRunning) {
            ff.kill();
            if (!ff.waitForFinished())
                throw QString("cleanup");
            throw QString(cancel == "decode" ? "cancel" : "timeout");
        }
        auto rgb = ff.readAllStandardOutput();
        if (ff.exitCode() || rgb.size() != 160 * 90 * 3)
            throw QString("decode");
        const auto *p = reinterpret_cast<const uchar *>(rgb.constData()) + (15 * 160 + 80) * 3;
        frames.append(p[1] > 200 && p[0] < 40 && p[2] < 40 ? "green" :
                      p[0] > 200 && p[1] < 40 && p[2] < 40 ? "red" :
                      p[0] < 40 && p[1] > 200 && p[2] > 200 ? "cyan" : "other");
    }

    // Only two-level VOD fixtures with one TS URI per EXTINF.
    void hls()
    {
        auto master = fetch(source, 65536).split('\n');
        int lowest = INT_MAX;
        QUrl playlist;
        for (int i = 0; i + 1 < master.size(); ++i) {
            if (!master[i].startsWith("#EXT-X-STREAM-INF:BANDWIDTH="))
                continue;
            int rate = master[i].split('=').last().toInt();
            if (rate > 0 && rate < lowest) {
                lowest = rate;
                playlist = source.resolved(QUrl::fromEncoded(master[i+1].trimmed()));
            }
        }
        if (playlist.isEmpty())
            throw QString("playlist");
        auto media = fetch(playlist, 65536);
        if (!media.contains("#EXT-X-ENDLIST") || media.contains("#EXT-X-KEY"))
            throw QString("unsupported");
        QUrl first;
        double total = 0;
        int count = 0;
        for (auto line : media.split('\n')) {
            line = line.trimmed();
            if (line.startsWith("#EXTINF:")) {
                double duration = line.mid(8).split(',').first().toDouble();
                if (!(duration > 0))
                    throw QString("duration");
                total += duration;
            } else if (!line.isEmpty() && !line.startsWith('#')) {
                if (++count == 1)
                    first = playlist.resolved(QUrl::fromEncoded(line));
            }
        }
        if (count < 2)
            throw QString("playlist");
        seconds = total;
        decode(fetch(first, 8 * MiB), "mpegts");
    }

    // Only standard 32-bit box lengths. Never scan compressed payload for a tag.
    static QByteArrayView box(QByteArrayView data, QByteArrayView type)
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

    void preview()
    {
        if (restricted)
            throw QString("restricted");
        if (!QFileInfo(tool).isFile())
            throw QString("tool");
        if (source.path().endsWith(".m3u8"))
            return hls();
        auto data = fetch(source, 2 * MiB, true);
        // Fixture uses a version 0 movie header.
        auto header = box(box(data, "moov"), "mvhd");
        if (header.size() < 20 || header[0] != 0)
            throw QString("index");
        auto scale = qFromBigEndian<quint32>(header.data() + 12);
        auto duration = qFromBigEndian<quint32>(header.data() + 16);
        if (scale && duration != UINT32_MAX)
            seconds = double(duration) / scale;
        decode(data, "mov");
    }
};

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QFile input;
    input.open(stdin, QIODevice::ReadOnly);
    auto config = QJsonDocument::fromJson(input.readAll()).object();
    Sample s;
    s.source = QUrl(config["url"].toString());
    s.token = config["token"].toString().toUtf8();
    s.tool = config["tool"].toString();
    s.cancel = config["cancel"].toString();
    s.restricted = config["restricted"].toBool();
    int proxy = config["proxy"].toInt();
    s.network.setProxy(proxy ? QNetworkProxy(QNetworkProxy::HttpProxy, "127.0.0.1", proxy)
                             : QNetworkProxy(QNetworkProxy::NoProxy));
    s.clock.start();
    s.stop.setSingleShot(true);
    s.stop.setTimerType(Qt::PreciseTimer);
    s.stop.start(config["deadline"].toInt(10000));
    QString error;
    try {
        s.preview();
    } catch (const QString &reason) {
        error = reason;
    }
    QJsonObject result{{"frames", s.frames}, {"bytes", s.bytes}, {"seconds", s.seconds},
                       {"ms", s.clock.elapsed()}, {"error", error}};
    puts(QJsonDocument(result).toJson(QJsonDocument::Compact).constData());
}
