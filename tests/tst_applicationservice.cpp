#include <algorithm>
#include <functional>
#include <memory>

#include <QBuffer>
#include <QCryptographicHash>
#include <QDate>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariant>

#include <QtTest>

#include <core/applicationservice.h>
#include <core/backendid.h>
#include <core/coverfetcher.h>
#include <core/douyinadapter.h>
#include <core/douyinoutput.h>
#include <core/dtkadapter.h>
#include <core/medialibrary.h>
#include <core/namingtemplate.h>
#include <core/platform.h>
#include <core/routedentry.h>
#include <core/thumbnailextractor.h>
#include <core/tier.h>
#include <core/wechatadapter.h>
#include <core/ytdlpoutput.h>

#include "fakebackendadapter.h"
#include "fakedtkserver.h"

using namespace octograb;

namespace {

const QUrl kYouTubeUrl{QStringLiteral("https://www.youtube.com/watch?v=dQw4w9WgXcQ")};
const QUrl kOtherYouTubeUrl{QStringLiteral("https://www.youtube.com/watch?v=jNQXAC9IVRw")};
const QString kYouTubeHost = QStringLiteral("www.youtube.com");
const QString kPlatform = QStringLiteral("youtube");
const QString kContentId = QStringLiteral("dQw4w9WgXcQ");
const QString kAuthor = QStringLiteral("Rick Astley");
const QString kTitle = QStringLiteral("Never Gonna Give You Up");

const QUrl kDouyinUrl{QStringLiteral("https://www.douyin.com/video/7412345678901234567")};
const QString kDouyinHost = QStringLiteral("www.douyin.com");
const QString kDouyinPlatform = QStringLiteral("douyin");
const QString kDouyinContentId = QStringLiteral("7412345678901234567");
const QString kDouyinTitle = QStringLiteral("抖音作品");

const QString kDouyinBackendName = QStringLiteral("douyin-downloader");
const QString kGenericBackendName = QStringLiteral("yt-dlp");

MediaEntry candidate(const QString &title = kTitle,
                     const QString &author = kAuthor,
                     const QString &contentId = kContentId,
                     const QUrl &sourceUrl = kYouTubeUrl)
{
    return MediaEntry{
        .platform = kPlatform,
        .contentId = contentId,
        .title = title,
        .author = author,
        .sourceUrl = sourceUrl,
    };
}

MediaEntry douyinCandidate(const QString &title = kDouyinTitle)
{
    return MediaEntry{
        .platform = kDouyinPlatform,
        .contentId = kDouyinContentId,
        .title = title,
        .author = QStringLiteral("抖音作者"),
        .sourceUrl = kDouyinUrl,
    };
}

// 从合集里解析出来的一条：比单条链接多出 collection 那一段。
// ID 与序号（v0.6 票 02）缺省不报——与 dtk 主页批、老 sidecar 同一个形状。
MediaEntry collectionCandidate(CollectionKind kind,
                               const QString &collectionTitle,
                               const QString &contentId = kContentId,
                               std::optional<QString> collectionId = std::nullopt,
                               std::optional<int> collectionIndex = std::nullopt)
{
    MediaEntry scripted = candidate(kTitle, kAuthor, contentId);
    scripted.collection = Collection{kind, collectionTitle, collectionId, collectionIndex};
    return scripted;
}

// 界面上「下载所选」递下来的那一批。这里每条都没换选后端（覆盖另有测试盯着）。
QList<DownloadRequest> requestsFor(const QList<MediaEntry> &entries)
{
    return QList<DownloadRequest>{entries.begin(), entries.end()};
}

// AppSession::maybeSmartModeDownload 的判定那半步（票 16；v0.3 票 03 放宽成 Smart Mode）。
// 开关开着就给出这批里全部未处理的条目（单条 / 合集 / 直投载体行一视同仁），否则空表。
// 用的是 core 侧同一个 smartModeRequests，所以这里断言的就是生产里的判定而不是一份抄本
// ——「开关」只是它外面那一层 `enabled &&`。
QList<DownloadRequest> smartRequests(bool enabled, const QList<RoutedEntry> &entries)
{
    if (!enabled)
        return {};
    return smartModeRequests(entries);
}

// 一次完整的用户动作：粘贴链接 → 条目出现 → 下载 → 入库。
// 返回入库后的条目，失败返回 std::nullopt。
std::optional<MediaEntry> ingestThroughService(ApplicationService &service,
                                               FakeBackendAdapter &adapter,
                                               const MediaEntry &scripted,
                                               const TierSelection &tier = {})
{
    adapter.scriptResolution({scripted});
    if (!service.resolveUrl(scripted.sourceUrl))
        return std::nullopt;
    if (!service.download(service.resolvedEntries().first().entry, tier))
        return std::nullopt;
    // 库条目按最近入库在前，刚入库的那条在最前面。
    return service.library().entries().first();
}

// 条目的 sidecar 路径：与媒体文件同主名、扩展名换成 .json。
QString sidecarPathFor(const QString &libraryPath)
{
    const QFileInfo mediaFile(libraryPath);
    return mediaFile.dir().filePath(mediaFile.completeBaseName() + QStringLiteral(".json"));
}

// 条目的首帧图路径（ADR-0012 的盘上契约）：同主名、扩展名换成 .jpg。
// 测试里独立抄一份约定而不是调生产函数：断言的就是契约本身。
QString firstFramePathFor(const QString &libraryPath)
{
    const QFileInfo mediaFile(libraryPath);
    return mediaFile.dir().filePath(mediaFile.completeBaseName() + QStringLiteral(".jpg"));
}

// 在媒体文件旁边造一张首帧图（内容无所谓，发现只认文件名）。
void plantFirstFrameJpeg(const QString &libraryPath)
{
    QFile jpeg(firstFramePathFor(libraryPath));
    QVERIFY(jpeg.open(QIODevice::WriteOnly));
    jpeg.write("fake-jpeg-bytes");
    jpeg.close();
}

// 写一个临时区文件，返回绝对路径（命名模板撞名用例造媒体与字幕原件）。
QString writeStagedFile(const QString &directory, const QString &name, const QByteArray &bytes)
{
    const QString path = QDir(directory).absoluteFilePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        QTest::qFail("临时区文件创建失败", __FILE__, __LINE__);
        return {};
    }
    file.write(bytes);
    file.close();
    return path;
}

// v0.6 票 01：把一条已入库条目连同同主名附件整体搬进库的某个子目录，构造分层库，
// 返回搬移后的媒体路径。sidecar 的 fileName 只存文件名，同主名约定与目录段无关。
// 附件名字复用既有契约 helper（夹具构造，不是契约断言）。
QString moveEntrySet(const QString &libraryRoot, const MediaEntry &entry, const QString &relDir)
{
    const QDir target(QDir(libraryRoot).filePath(relDir));
    if (!target.mkpath(QStringLiteral("."))) {
        QTest::qFail("子目录创建失败", __FILE__, __LINE__);
        return {};
    }
    const QFileInfo media(entry.libraryPath);
    QStringList names{media.fileName(),
                      QFileInfo(sidecarPathFor(entry.libraryPath)).fileName(),
                      QFileInfo(firstFramePathFor(entry.libraryPath)).fileName()};
    for (const QString &language : entry.subtitleLanguages)
        names.append(QFileInfo(librarySubtitlePath(entry.libraryPath, language)).fileName());
    for (const QString &name : names) {
        const QString from = media.dir().filePath(name);
        if (QFileInfo::exists(from) && !QFile::rename(from, target.filePath(name))) {
            QTest::qFail("附件搬移失败", __FILE__, __LINE__);
            return {};
        }
    }
    return target.filePath(media.fileName());
}

// 入库条目的 sidecar。读不出来就是空对象。
QJsonObject readSidecar(const MediaEntry &ingested)
{
    QFile sidecarFile(sidecarPathFor(ingested.libraryPath));
    if (!sidecarFile.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(sidecarFile.readAll()).object();
}

// 改一条已入库条目的 sidecar：读出来、按 callback 改、写回去。
// 用来造「将来某个版本写的、这一版读不懂的字段」这种只有在真库里才会出现的情况。
void patchSidecar(const QString &libraryPath, const std::function<void(QJsonObject &)> &patch)
{
    QFile file(sidecarPathFor(libraryPath));
    QVERIFY(file.open(QIODevice::ReadOnly));
    QJsonObject sidecar = QJsonDocument::fromJson(file.readAll()).object();
    file.close();

    patch(sidecar);

    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    file.write(QJsonDocument(sidecar).toJson(QJsonDocument::Indented));
    file.close();
}

// 按 URL 精确应答的假封面下载（票 21）：同步给字节，测试不联网。
class FakeCoverTransfer : public HttpTransfer
{
    Q_OBJECT
public:
    explicit FakeCoverTransfer(QObject *parent = nullptr) : HttpTransfer(parent) {}

    void script(const QUrl &url, QByteArray payload)
    {
        m_errors.remove(url);
        m_responses.insert(url, std::move(payload));
    }
    void scriptError(const QUrl &url, QString error) { m_errors.insert(url, std::move(error)); }

    void get(const QUrl &url) override
    {
        m_requested.append(url);
        if (m_errors.contains(url)) {
            emit finished(url, QByteArray(), m_errors.value(url));
            return;
        }
        if (m_responses.contains(url))
            emit finished(url, m_responses.value(url), QString());
        else
            emit finished(url, QByteArray(), QStringLiteral("没有为这个 URL 备好应答"));
    }

    const QList<QUrl> &requested() const { return m_requested; }

private:
    QHash<QUrl, QByteArray> m_responses;
    QHash<QUrl, QString> m_errors;
    QList<QUrl> m_requested;
};

// 假转换器（票 22）：enqueue 只记账不起进程，由测试挑时机发 finished/progressed，
// 于是入库接缝与载体行退役的时序在无 GUI 测试里看得见。setFfmpegPath 默认走基类
//（hasFfmpeg 读的是基类存的路径），基类队列恒空，cancelAll 不会多发 finished；
// synchronousCancel 打开时照真转换器 cancelAll 的形状同步发 finished(失败)，
// 验服务层摘账与递空路径的先后（账还在就会把「ffmpeg 缺失」认成「转换失败」）。
class FakeTranscoder : public MediaTranscoder
{
public:
    void enqueue(const ConversionJob &job) override { jobs.append(job); }

    bool setFfmpegPath(const QString &path) override
    {
        if (synchronousCancel && path.isEmpty()) {
            const QList<ConversionJob> pending = jobs;
            jobs.clear();
            for (const ConversionJob &job : pending)
                emit finished(job.inputPath, job.inputPath, false);
        }
        return MediaTranscoder::setFfmpegPath(path);
    }

    void finishNext(bool succeeded, const QString &outputPath = {})
    {
        const ConversionJob job = jobs.takeFirst();
        emit finished(job.inputPath, succeeded ? outputPath : job.inputPath, succeeded);
    }

    QList<ConversionJob> jobs;
    bool synchronousCancel = false;
};

// 造一张指定尺寸的真 JPEG 字节：封面转正与覆盖断言要有真的图可解。
QByteArray coverJpegBytes(int width = 640, int height = 360)
{
    QImage image(width, height, QImage::Format_RGB32);
    image.fill(Qt::blue);
    QByteArray bytes;
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "JPG");
    return bytes;
}

// 封面那条纵切的夹具（票 21）：临时库 + 临时临时区 + 封面临时区 + 假下载 + 假适配器。
class CoverSeam
{
public:
    CoverSeam()
        : library(libraryDir.path()),
          service(library, &transfer, cacheDir.path()),
          adapter(BackendId::YtDlp, kYouTubeHost, stagingDir.path())
    {
        service.addAdapter(&adapter);
    }

    QTemporaryDir libraryDir;
    QTemporaryDir stagingDir;
    QTemporaryDir cacheDir;
    FakeCoverTransfer transfer;
    MediaLibrary library;
    ApplicationService service;
    FakeBackendAdapter adapter;
};

// 主接缝夹具：临时库目录 + 临时临时区 + 假适配器已经接好。
class MainSeam
{
public:
    MainSeam()
        : library(libraryDir.path()),
          service(library),
          adapter(BackendId::YtDlp, kYouTubeHost, stagingDir.path())
    {
        service.addAdapter(&adapter);
    }

    std::optional<MediaEntry> ingest(const MediaEntry &scripted, const TierSelection &tier = {})
    {
        return ingestThroughService(service, adapter, scripted, tier);
    }

    QTemporaryDir libraryDir;
    QTemporaryDir stagingDir;
    MediaLibrary library;
    ApplicationService service;
    FakeBackendAdapter adapter;
};

// 格式转换那一纵切的夹具（票 22）：假转换器注入服务层，ffmpeg 路径给一个假值
//（hasFfmpeg 为真即可，真进程不起）。下载与入库走与生产同一条接缝。
class FormatSeam
{
public:
    FormatSeam()
        : library(libraryDir.path()),
          service(library, nullptr, QString(), &transcoder),
          adapter(BackendId::YtDlp, kYouTubeHost, stagingDir.path())
    {
        service.addAdapter(&adapter);
        service.setFfmpegPath(QStringLiteral("C:/fake/ffmpeg.exe"));
    }

    QTemporaryDir libraryDir;
    QTemporaryDir stagingDir;
    FakeTranscoder transcoder;
    MediaLibrary library;
    ApplicationService service;
    FakeBackendAdapter adapter;
};

// 抖音那一纵切的夹具：专用与通用两个适配器都接抖音 host，谁上由路由表决定。
// 真程序里的通用后端接任何 http/https 链接，所以它也接抖音链接——让假适配器接同一个 host，
// 断言的就是路由而不是 accepts。
class DouyinSeam
{
public:
    DouyinSeam()
        : library(libraryDir.path()),
          service(library),
          specialized(BackendId::DouyinDownloader, kDouyinHost, specializedStaging.path()),
          generic(BackendId::YtDlp, kDouyinHost, genericStaging.path())
    {
        service.addAdapter(&specialized);
        service.addAdapter(&generic);
        // 通用后端在抖音上带水印、专用后端无水印：出处那一格的两种答案都从这里来。
        generic.scriptProvenance(Provenance{BackendId::YtDlp, false});
    }

    QTemporaryDir libraryDir;
    QTemporaryDir specializedStaging;
    QTemporaryDir genericStaging;
    MediaLibrary library;
    ApplicationService service;
    FakeBackendAdapter specialized;
    FakeBackendAdapter generic;
};

// 直投那一纵切的夹具（票 17，ADR-0010）。专用后端用**真** DouyinAdapter：它的 resolve()
// 是纯合成，不起进程也不需要目录，所以「抖音链接不发任何解析请求」这件事能在主接缝上真断言，
// 而不是靠一个假适配器演出来。目录留空是合法状态，download() 于是同步报一句可读的失败——
// 正好用来断言「抖音不跑自动回退」。
//
// 通用后端用假适配器，为的是能数出它被问到几次：0 次才叫「不在解析候选里」。
class DirectInjectSeam
{
public:
    DirectInjectSeam()
        : library(libraryDir.path()),
          service(library),
          douyin(QString(), QString(), douyinStaging.path()),
          generic(BackendId::YtDlp, kDouyinHost, genericStaging.path())
    {
        service.addAdapter(&douyin);
        service.addAdapter(&generic);
        generic.scriptProvenance(Provenance{BackendId::YtDlp, false});
        // 一旦被问到就给出元数据行：断言「没被问到」靠的是它没出现在结果里。
        generic.scriptResolution({douyinCandidate(QStringLiteral("通用后端解析的版本"))});
    }

    QTemporaryDir libraryDir;
    QTemporaryDir douyinStaging;
    QTemporaryDir genericStaging;
    MediaLibrary library;
    ApplicationService service;
    DouyinAdapter douyin;
    FakeBackendAdapter generic;
};

// dtk 那一纵切的夹具（票 23，ADR-0015）。三个适配器都接抖音 host：
// 真 DouyinAdapter（直投，resolve 纯合成）、真 DtkAdapter（指 loopback 假服务，真解析）、
// 假通用后端（数它被问到几次）。路由默认仍是 douyin-downloader，测试按需切到 Dtk。
class DtkSeam
{
public:
    DtkSeam()
        : library(libraryDir.path()),
          service(library),
          douyin(QString(), QString(), douyinStaging.path()),
          generic(BackendId::YtDlp, kDouyinHost, genericStaging.path())
    {
        QVERIFY(server.listen());
        dtk = std::make_unique<DtkAdapter>(server.baseUrl().toString(),
                                           QStringLiteral("test-key"),
                                           dtkStaging.path(),
                                           nullptr, 5, 2000, 2000);
        service.addAdapter(&douyin);
        service.addAdapter(dtk.get());
        service.addAdapter(&generic);
        generic.scriptProvenance(Provenance{BackendId::YtDlp, false});
        generic.scriptResolution({douyinCandidate(QStringLiteral("通用后端解析的版本"))});
        serveHappyPath(kDouyinContentId, QByteArrayLiteral("dtk-video-bytes"));
    }

    // 假服务的标准应答：单条视频解析 + 服务端下载 + 取回。contentId 与字节由测试给。
    void serveHappyPath(const QString &contentId, const QByteArray &bytes)
    {
        server.setHandler([contentId, bytes](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
            if (request.path == QStringLiteral("/api/v1/tools/parse-url")) {
                QJsonObject data;
                data.insert(QStringLiteral("allowed"), true);
                data.insert(QStringLiteral("resource"), QStringLiteral("video"));
                data.insert(QStringLiteral("resource_id"), contentId);
                return {200, dtkSuccessEnvelope(data)};
            }
            if (request.path == QStringLiteral("/api/v1/douyin/video")) {
                QJsonObject author;
                author.insert(QStringLiteral("nickname"), QStringLiteral("抖音作者"));
                QJsonObject content;
                content.insert(QStringLiteral("kind"), QStringLiteral("video"));
                content.insert(QStringLiteral("content_id"), contentId);
                content.insert(QStringLiteral("title"), QStringLiteral("抖音作品"));
                content.insert(QStringLiteral("author"), author);
                content.insert(QStringLiteral("platform"), QStringLiteral("douyin"));
                content.insert(QStringLiteral("web_url"),
                               QStringLiteral("https://www.douyin.com/video/") + contentId);
                return {200, dtkSuccessEnvelope(content)};
            }
            if (request.path == QStringLiteral("/api/v1/downloads")
                && request.method == QByteArrayLiteral("POST")) {
                QJsonObject data;
                data.insert(QStringLiteral("download_id"), QStringLiteral("dl-1"));
                return {202, dtkSuccessEnvelope(data)};
            }
            if (request.path == QStringLiteral("/api/v1/downloads/dl-1")) {
                QJsonObject file;
                file.insert(QStringLiteral("kind"), QStringLiteral("video"));
                file.insert(QStringLiteral("name"), QStringLiteral("video.mp4"));
                file.insert(QStringLiteral("state"), QStringLiteral("done"));
                QJsonObject record;
                record.insert(QStringLiteral("state"), QStringLiteral("done"));
                record.insert(QStringLiteral("on_disk"), true);
                record.insert(QStringLiteral("files"), QJsonArray{file});
                return {200, dtkSuccessEnvelope(record)};
            }
            if (request.path == QStringLiteral("/api/v1/downloads/dl-1/files/video.mp4"))
                return {200, bytes, QByteArrayLiteral("video/mp4")};
            return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
        });
    }

    // 只服务解析，下载一律 404：用来断言下载失败与不自动回退。
    void serveResolveOnly(const QString &contentId)
    {
        server.setHandler([contentId](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
            if (request.path == QStringLiteral("/api/v1/tools/parse-url")) {
                QJsonObject data;
                data.insert(QStringLiteral("allowed"), true);
                data.insert(QStringLiteral("resource"), QStringLiteral("video"));
                data.insert(QStringLiteral("resource_id"), contentId);
                return {200, dtkSuccessEnvelope(data)};
            }
            if (request.path == QStringLiteral("/api/v1/douyin/video")) {
                QJsonObject content;
                content.insert(QStringLiteral("kind"), QStringLiteral("video"));
                content.insert(QStringLiteral("content_id"), contentId);
                content.insert(QStringLiteral("title"), QStringLiteral("抖音作品"));
                content.insert(QStringLiteral("platform"), QStringLiteral("douyin"));
                return {200, dtkSuccessEnvelope(content)};
            }
            return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
        });
    }

    QTemporaryDir libraryDir;
    QTemporaryDir douyinStaging;
    QTemporaryDir dtkStaging;
    QTemporaryDir genericStaging;
    FakeDtkServer server;
    MediaLibrary library;
    ApplicationService service;
    DouyinAdapter douyin;
    std::unique_ptr<DtkAdapter> dtk;
    FakeBackendAdapter generic;
};

// 一次 run 落下的一个产物：内容 ID 与标题都是它自己的，与请求里那条载体行对不上。
MediaEntry douyinProduct(const QString &contentId, const QString &title)
{
    return MediaEntry{
        .platform = kDouyinPlatform,
        .contentId = contentId,
        .title = title,
        .author = QStringLiteral("抖音作者"),
        .sourceUrl = kDouyinUrl,
    };
}

// 微信代理那一纵切的夹具（票 08 的验收项：以临时目录模拟临时区验证入库路径）。
// 用的是真适配器与真服务层，只是不起代理进程——起代理要动系统代理与根证书，
// 那是人工验收的事；入库这条路只需要临时区里出现一个写完的文件。
class WeChatSeam
{
public:
    WeChatSeam()
        : library(libraryDir.path()),
          service(library),
          adapter(QString(), runtimeDir.path(), stagingDir.path())
    {
        service.addWeChatAdapter(&adapter);
        // 判"写完了"靠两次扫描之间大小没变，默认的 500ms 会让每条断言都等上一秒。
        adapter.setScanInterval(20);
    }

    // 往临时区放一个产物并等它入库。返回库里最新那条；等不到返回 std::nullopt。
    // 库要从服务层拿：ApplicationService 收的是 MediaLibrary 的**副本**，
    // 夹具自己那一份从构造完就没再变过。
    //
    // 哈希命中被跳过时也走「等不到」这条路（服务层压根不发 libraryChanged），所以
    // 断言跳过的测试给一个短超时——扫描间隔是 20ms，500ms 足够它扫完两轮。
    std::optional<MediaEntry> ingestProduct(const QString &fileName,
                                            const QByteArray &payload,
                                            int timeoutMilliseconds = 10'000)
    {
        QSignalSpy spy(&service, &ApplicationService::libraryChanged);

        QFile file(QDir(stagingDir.path()).filePath(fileName));
        if (!file.open(QIODevice::WriteOnly))
            return std::nullopt;
        file.write(payload);
        file.close();

        if (!spy.wait(timeoutMilliseconds))
            return std::nullopt;
        return service.library().entries().first();
    }

    QTemporaryDir libraryDir;
    QTemporaryDir runtimeDir;
    QTemporaryDir stagingDir;
    MediaLibrary library;
    ApplicationService service;
    WeChatAdapter adapter;
};

// 条目入库时写全的元数据。重建要能把它一样一样读回来，缺一个就是 sidecar 白写了。
MediaEntry fullyReportedCandidate()
{
    MediaEntry scripted = candidate();
    scripted.durationSeconds = 213;
    scripted.sizeBytes = 243768398;
    scripted.resolutionHeight = 2160;
    scripted.fps = 25;
    scripted.uploadDate = QDate{2009, 10, 25};
    scripted.thumbnailUrl = QUrl{QStringLiteral("https://i.ytimg.com/vi/dQw4w9WgXcQ/maxres.jpg")};
    scripted.collection = Collection{CollectionKind::Playlist,
                                     QStringLiteral("Never Gonna Give You Up 合集"),
                                     QStringLiteral("PLnever123"),
                                     42};
    return scripted;
}

// 「不报错」要有断言才算数：装上消息处理器，重建期间一条 warning 都不许出现。
// 缺 sidecar 的文件是用户自己拷进来的正常情况，日志里冒出一条就是界面上那句「不做猜测」没说住。
class WarningCollector
{
public:
    WarningCollector()
    {
        s_sink = &m_messages;
        qInstallMessageHandler(&WarningCollector::collect);
    }
    ~WarningCollector()
    {
        qInstallMessageHandler(nullptr);
        s_sink = nullptr;
    }

    const QStringList &messages() const { return m_messages; }

private:
    static void collect(QtMsgType type, const QMessageLogContext &, const QString &message)
    {
        // 不用 type >= QtWarningMsg：QtInfoMsg 的枚举值排在 QtFatalMsg 之后，会被一起收进来。
        const bool isProblem =
            type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg;
        if (isProblem && s_sink)
            s_sink->append(message);
    }

    static inline QStringList *s_sink = nullptr;
    QStringList m_messages;
};

} // namespace

class TstApplicationService : public QObject
{
    Q_OBJECT

private slots:
    void splitStreamsNeedMergeSpaceEvenWhenKeepingFormat()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        auto video = candidate();
        video.tierFormats[QualityTier::BestAvailable] = {"137", "140", 1080, 30, "avc1", 100};
        qint64 free = 150;
        auto probe = [&](const QString &) { return VolumeSpace{"shared", free}; };
        {
            MainSeam first;
            first.service.setSpaceProbe(probe);
            first.service.restoreQueue(path);
            const auto preview = first.service.previewSpace({video}, {}, {});
            QCOMPARE(preview.libraryBytes, 100);
            QCOMPARE(preview.stagingBytes, 200);
            QVERIFY(preview.insufficient());
            // 后端合并后才交给转换器。两份额外成品不会同时存在。
            QCOMPARE(first.service.previewSpace({video}, {}, {ContainerFormat::Mp4}).stagingBytes, 200);
            QVERIFY(first.service.download(video, {}));
            QCOMPARE(first.adapter.startedDownloads(), 0);
        }
        MainSeam next;
        next.service.setSpaceProbe(probe);
        QCOMPARE(next.service.restoreQueue(path).size(), 1);
        next.service.continueRestoredDownloads();
        QVERIFY(next.service.spaceBlocked());
        free = 200;
        next.service.continueAfterSpace();
        QCOMPARE(next.adapter.startedDownloads(), 1);
    }

    void restoredSubtitleMuxStillNeedsOutputSpace()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        FakeBackendAdapter adapter(BackendId::YtDlp, kYouTubeHost, data.path());
        adapter.scriptSubtitles({"en"});
        {
            FakeTranscoder converter;
            ApplicationService first(MediaLibrary(data.filePath("library")), nullptr, {}, &converter);
            first.addAdapter(&adapter);
            first.setFfmpegPath("fake");
            first.setEmbedSubtitles(true);
            first.restoreQueue(path, data.path());
            auto item = candidate();
            item.requestedSubtitles = {"en"};
            QVERIFY(first.download(item, {}));
            QCOMPARE(converter.jobs.size(), 1);
        }
        FakeTranscoder converter;
        ApplicationService next(MediaLibrary(data.filePath("library")), nullptr, {}, &converter);
        next.addAdapter(&adapter);
        next.setFfmpegPath("fake");
        qint64 free = 1;
        next.setSpaceProbe([&](const QString &) { return VolumeSpace{"one", free}; });
        QCOMPARE(next.restoreQueue(path, data.path()).size(), 1);
        next.continueRestoredDownloads();
        QVERIFY(next.spaceBlocked());
        QVERIFY(converter.jobs.isEmpty());
        free = 100;
        next.continueAfterSpace();
        QCOMPARE(converter.jobs.size(), 1);
        QCOMPARE(adapter.startedDownloads(), 1);
    }

    void remoteProgressDoesNotFreeLocalSpace()
    {
        MainSeam seam;
        FakeBackendAdapter dtk(BackendId::Dtk, kDouyinHost, seam.stagingDir.path());
        dtk.holdDownload(true);
        seam.service.addAdapter(&dtk);
        seam.service.setSpaceProbe([](const QString &) { return VolumeSpace{"one", 100}; });
        QVERIFY(seam.service.download(douyinCandidate(), {}, BackendId::Dtk));
        emit dtk.downloadProgressed({kDouyinPlatform, kDouyinContentId, 90, 100});
        auto next = candidate();
        next.sizeBytes = 50;
        QVERIFY(seam.service.download(next, {}));
        QVERIFY(seam.service.spaceBlocked());
        QCOMPARE(seam.adapter.startedDownloads(), 0);
    }

    void restartingWebDownloadCannotReuseOldProgressAsFreeSpace()
    {
        MainSeam seam;
        seam.adapter.holdDownload(true);
        seam.adapter.scriptPauseSupport(true);
        auto item = candidate();
        item.web.emplace();
        item.web->page = item.sourceUrl;
        item.web->url = QUrl("https://cdn.test/video.mp4");
        qint64 free = 100;
        seam.service.setSpaceProbe([&](const QString &) { return VolumeSpace{"one", free}; });
        QVERIFY(seam.service.download(item, {}));
        emit seam.adapter.downloadProgressed({item.platform, item.contentId, 90, 100});
        QVERIFY(seam.service.pauseDownload(item.platform, item.contentId));
        free = 10;
        QVERIFY(seam.service.resumeDownload(item.platform, item.contentId));
        QCOMPARE(seam.adapter.startedDownloads(), 1);
        QVERIFY(seam.service.spaceBlocked());
        free = 100;
        seam.service.continueAfterSpace();
        QCOMPARE(seam.adapter.startedDownloads(), 2);
    }

    void restoredSpaceCheckKeepsSelectedSizeAndDirectConsent()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        qint64 free = 80;
        auto probe = [&](const QString &) { return VolumeSpace{"shared", free}; };
        const auto direct = douyin::urlOnlyEntry(kDouyinUrl);
        auto video = candidate();
        video.tierFormats[QualityTier::BestAvailable].sizeBytes = 90;
        FakeBackendAdapter specialized(BackendId::DouyinDownloader, kDouyinHost, data.path());
        specialized.holdDownload(true);
        {
            MainSeam first;
            first.service.addAdapter(&specialized);
            first.service.setSpaceProbe(probe);
            first.service.restoreQueue(path);
            QVERIFY(first.service.download(video, {}));
            QVERIFY(first.service.download(direct, {}, BackendId::DouyinDownloader));
            QVERIFY(first.service.spaceBlocked());
        }
        MainSeam next;
        next.service.addAdapter(&specialized);
        next.service.setSpaceProbe(probe);
        next.adapter.holdDownload(true);
        QCOMPARE(next.service.restoreQueue(path).size(), 2);
        next.service.continueRestoredDownloads();
        QVERIFY(next.service.spaceBlocked());
        QCOMPARE(next.adapter.startedDownloads(), 0);
        free = 90;
        next.service.continueAfterSpace();
        QCOMPARE(next.adapter.startedDownloads(), 1);
        QCOMPARE(specialized.startedDownloads(), 0);
        QCOMPARE(next.service.activeDownloads().value(dedupeKey(direct)), ActiveDownload::Paused);
    }

    void conversionStillNeedsSpaceAfterReleasingDownloadSlot()
    {
        FormatSeam seam;
        qint64 free = 100;
        seam.service.setSpaceProbe([&](const QString &) { return VolumeSpace{"one", free}; });
        QVERIFY(seam.service.download(candidate(), {}, {}, {ContainerFormat::Mp4}));
        QCOMPARE(seam.transcoder.jobs.size(), 1);
        free = 20;
        auto next = candidate("next", {}, "next");
        next.sizeBytes = 12;
        QVERIFY(seam.service.download(next, {}));
        QCOMPARE(seam.adapter.startedDownloads(), 1);
        QVERIFY(seam.service.spaceBlocked());
        seam.transcoder.finishNext(false);
        seam.service.continueAfterSpace();
        QCOMPARE(seam.adapter.startedDownloads(), 2);
    }

    void diskFullErrorStopsEvenUnknownDownloads()
    {
        MainSeam seam;
        auto &service = seam.service;
        service.setSpaceProbe([](const QString &) { return VolumeSpace{"one", 10}; });
        service.setMaxConcurrentDownloads(1);
        seam.adapter.holdDownload(true);
        QSignalSpy failures(&service, &ApplicationService::downloadFailed);
        const auto next = candidate("next", {}, "next");
        service.downloadBatch(requestsFor({candidate(), next}), {});
        emit seam.adapter.downloadFailed(ytdlp::downloadFailure(
            u"ERROR: [Errno 28] No space left on device", candidate()));
        QCOMPARE(failures.size(), 1);
        QCOMPARE(seam.adapter.startedDownloads(), 1);
        QVERIFY(service.spaceBlocked());
        service.continueAfterSpace();
        QCOMPARE(seam.adapter.startedDownloads(), 2);
        QCOMPARE(seam.adapter.lastRequestedEntry()->contentId, next.contentId);
    }

    void spaceStopKeepsQueuedTasksUntilExplicitContinue()
    {
        MainSeam seam;
        QTemporaryDir other;
        auto &service = seam.service;
        service.restoreQueue(seam.stagingDir.filePath("queue.jsonl"), seam.stagingDir.path());
        qint64 staging = 100;
        qint64 library = 39;
        service.setSpaceProbe([&](const QString &path) {
            if (path == seam.stagingDir.path())
                return VolumeSpace{"temp", staging};
            return VolumeSpace{"library", path == other.path() ? 100 : library};
        });
        service.setMaxConcurrentDownloads(1);
        seam.adapter.holdDownload(true);
        auto first = candidate();
        auto next = candidate("next", {}, "next");
        next.sizeBytes = 40;
        auto paused = candidate("paused", {}, "paused");
        const auto estimate = service.previewSpace({next}, {}, {ContainerFormat::Mkv});
        QVERIFY(!estimate.sharedVolume);
        QCOMPARE(estimate.libraryAvailable, 39);
        QCOMPARE(estimate.stagingBytes, 80);
        QVERIFY(estimate.insufficient());

        QSignalSpy failures(&service, &ApplicationService::downloadFailed);
        QSignalSpy results(&service, &ApplicationService::queueFinished);
        QCOMPARE(service.downloadBatch(requestsFor({first, next, paused}), {}).size(), 3);
        QCOMPARE(seam.adapter.startedDownloads(), 1); // 未知大小可以下载。
        QVERIFY(service.pauseDownload(paused.platform, paused.contentId));
        seam.adapter.completeNextDownload();
        QCOMPARE(seam.adapter.startedDownloads(), 1);
        QVERIFY(service.spaceBlocked());
        QCOMPARE(service.activeDownloads().value(dedupeKey(next)), ActiveDownload::Queued);
        QCoreApplication::processEvents();
        QVERIFY(results.isEmpty());
        staging = 39;
        service.setLibraryDirectory(other.path());
        QVERIFY(!service.previewSpace({next}, {}, {}).sharedVolume);
        service.continueAfterSpace();
        QVERIFY(service.spaceBlocked());
        staging = 40;
        service.setMaxConcurrentDownloads(3);
        QCOMPARE(seam.adapter.startedDownloads(), 1);
        service.continueAfterSpace();
        QVERIFY(!service.spaceBlocked());
        QCOMPARE(seam.adapter.startedDownloads(), 2);
        QCOMPARE(seam.adapter.lastRequestedEntry()->contentId, next.contentId);
        QCOMPARE(service.activeDownloads().value(dedupeKey(paused)), ActiveDownload::Paused);
        QVERIFY(failures.isEmpty());
        seam.adapter.completeNextDownload();
        QTRY_COMPARE(results.size(), 1);
        QCOMPARE(results.first().first().value<QueueResult>(), (QueueResult{2, 0, 1}));
    }

    void previewUsesSelectedTierAndOneSharedVolume()
    {
        QTemporaryDir data;
        qint64 free = 149;
        ApplicationService service(MediaLibrary{data.path()});
        service.setSpaceProbe([&](const QString &) { return VolumeSpace{"shared", free}; });
        auto video = candidate();
        video.sizeBytes = 200;
        video.tierFormats[QualityTier::Resolution720].sizeBytes = 60;
        auto second = candidate("second", {}, "2");
        second.sizeBytes = 30;
        auto unknown = candidate("unknown", {}, "3");
        const auto requests = requestsFor({video, second, unknown});
        const TierSelection tier{MediaType::Video, QualityTier::Resolution720};
        const auto estimate = service.previewSpace(requests, tier, {ContainerFormat::Mp4});
        QCOMPARE(estimate.unknownCount, 1);
        QCOMPARE(estimate.libraryBytes, 90);
        // 串行转换，最大的一条多留一份成品。入库同卷移动，不再多占一份。
        QCOMPARE(estimate.stagingBytes, 150);
        QVERIFY(estimate.sharedVolume);
        QVERIFY(estimate.insufficient());
        free = 150;
        QVERIFY(!service.previewSpace(requests, tier, {ContainerFormat::Mp4}).insufficient());
        const auto reduced = service.previewSpace({video}, tier, {});
        QCOMPARE(reduced.unknownCount, 0);
        QCOMPARE(reduced.stagingBytes, 60);
        QCOMPARE(reduced.stagingAvailable, 150);
    }

    void transientFailuresBackOffAndStopAfterThreeRetries()
    {
        QTemporaryDir data;
        qint64 now = 1000000;
        ApplicationService service(MediaLibrary(data.path()), nullptr, {}, nullptr, nullptr, [&] { return now; });
        FakeBackendAdapter adapter(BackendId::YtDlp, kYouTubeHost, data.path());
        service.addAdapter(&adapter);
        adapter.holdDownload(true);
        QSignalSpy failed(&service, &ApplicationService::downloadFailed);
        QSignalSpy waiting(&service, &ApplicationService::downloadRetryChanged);
        QSignalSpy results(&service, &ApplicationService::queueFinished);
        service.restoreQueue(data.filePath("queue.jsonl"));
        const auto original = service.downloadBatch({DownloadRequest{candidate()}}, {MediaType::Audio});
        QCOMPARE(original.size(), 1);
        const DownloadFailure timeout{kPlatform, kContentId, "连接超时", false, true};
        int calls = 1;
        for (int seconds : {10, 30, 90}) {
            emit adapter.downloadFailed(timeout);
            QCOMPARE(failed.size(), 0);
            QCOMPARE(service.activeDownloads().value(dedupeKey(candidate())), ActiveDownload::Queued);
            QCOMPARE(waiting.last().at(2).toInt(), seconds);
            QCoreApplication::processEvents();
            QVERIFY(results.isEmpty());
            now += seconds * 1000 - 1;
            service.updateRetries();
            QCOMPARE(waiting.last().at(2).toInt(), 1);
            QCOMPARE(adapter.startedDownloads(), calls);
            ++now;
            service.updateRetries();
            QCOMPARE(adapter.startedDownloads(), ++calls);
            QCOMPARE(adapter.lastRequestedTier()->mediaType, MediaType::Audio);
        }
        emit adapter.downloadFailed(timeout);
        now += 1000000;
        service.updateRetries();
        QCOMPARE(adapter.startedDownloads(), 4);
        QCOMPARE(failed.size(), 1);
        QCOMPARE(failed.first().first().value<DownloadFailure>().reason, timeout.reason);
        QTRY_COMPARE(results.size(), 1);
        QCOMPARE(results.first().first().value<QueueResult>(), (QueueResult{0, 1, 0}));
        QVERIFY(service.activeDownloads().isEmpty());
        // 即使用户拿原始请求手动重试，也不能把已用完的自动重试次数清零。
        const auto manual = service.downloadBatch(original, {});
        QCOMPARE(manual.size(), 1);
        QCOMPARE(manual.first().options->retries, 4);
        emit adapter.downloadFailed(timeout);
        QCOMPARE(failed.size(), 2);
        now += 1000000;
        service.updateRetries();
        QCOMPARE(adapter.startedDownloads(), 5);
    }

    void retryWaitSurvivesConsentPauseAndCancellation()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        qint64 now = 1000000;
        FakeBackendAdapter adapter(BackendId::YtDlp, kYouTubeHost, data.path());
        adapter.holdDownload(true);
        const DownloadFailure outage{kPlatform, kContentId, "网络中断", false, true};
        {
            ApplicationService first(MediaLibrary(data.path()), nullptr, {}, nullptr, nullptr, [&] { return now; });
            first.addAdapter(&adapter);
            first.restoreQueue(path);
            first.setMaxConcurrentDownloads(1);
            QVERIFY(first.download(candidate(), {}));
            QVERIFY(first.download(candidate("other", kAuthor, "other"), {}));
            emit adapter.downloadFailed(outage);
            QCOMPARE(adapter.startedDownloads(), 2);
            QCOMPARE(adapter.lastRequestedEntry()->contentId, "other");
            emit adapter.downloadFailed({kPlatform, "other", "已删除"});
            now += 10000;
            first.updateRetries();
            QCOMPARE(adapter.startedDownloads(), 3);
            emit adapter.downloadFailed(outage);
        }
        ApplicationService next(MediaLibrary(data.path()), nullptr, {}, nullptr, nullptr, [&] { return now; });
        next.addAdapter(&adapter);
        QSignalSpy waiting(&next, &ApplicationService::downloadRetryChanged);
        const auto tasks = next.restoreQueue(path);
        QCOMPARE(tasks.size(), 2);
        QCOMPARE(tasks.first().request.options->retries, 1);
        now += 5000;
        next.updateRetries();
        QCOMPARE(adapter.startedDownloads(), 3);
        next.continueRestoredDownloads();
        QCOMPARE(adapter.startedDownloads(), 3);
        QCOMPARE(waiting.last().at(2).toInt(), 25);
        QVERIFY(next.pauseDownload(kPlatform, kContentId));
        now += 30000;
        next.updateRetries();
        QCOMPARE(adapter.startedDownloads(), 3);
        QVERIFY(next.resumeDownload(kPlatform, kContentId));
        QCOMPARE(adapter.startedDownloads(), 4);
        emit adapter.downloadFailed(outage);
        QCOMPARE(waiting.last().at(2).toInt(), 90);
        QVERIFY(next.cancelDownload(kPlatform, kContentId));
        emit adapter.downloadFailed(outage);
        now += 100000;
        next.updateRetries();
        QCOMPARE(adapter.startedDownloads(), 4);
        QVERIFY(next.activeDownloads().isEmpty());
    }

    void retryCannotSpendAnAttemptBeforeAWindowOpens()
    {
        QTemporaryDir data;
        qint64 now = 1000000;
        const auto path = data.filePath("queue.jsonl");
        FakeBackendAdapter adapter(BackendId::YtDlp, kYouTubeHost, data.path());
        adapter.holdDownload(true);
        {
            ApplicationService first(MediaLibrary(data.path()), nullptr, {}, nullptr, nullptr, [&] { return now; });
            first.addAdapter(&adapter);
            first.restoreQueue(path);
            first.setMaxConcurrentDownloads(1);
            QVERIFY(first.download(candidate(), {}));
            QVERIFY(first.download(candidate("busy", kAuthor, "busy"), {}));
            emit adapter.downloadFailed({kPlatform, kContentId, "连接超时", false, true});
            now += 10000;
            first.updateRetries();
            QCOMPARE(adapter.startedDownloads(), 2);
            QVERIFY(first.pauseDownload(kPlatform, kContentId));
        }
        ApplicationService next(MediaLibrary(data.path()), nullptr, {}, nullptr, nullptr, [&] { return now; });
        next.addAdapter(&adapter);
        QSignalSpy waiting(&next, &ApplicationService::downloadRetryChanged);
        const auto tasks = next.restoreQueue(path);
        QCOMPARE(tasks.size(), 2);
        QCOMPARE(tasks.last().request.options->retries, 0);
        QVERIFY(next.resumeDownload(kPlatform, kContentId));
        QCOMPARE(adapter.startedDownloads(), 3);
        emit adapter.downloadFailed({kPlatform, kContentId, "连接超时", false, true});
        QCOMPARE(waiting.last().at(2).toInt(), 30);
    }

    void immediateRetryAndDeadlineClaimTheSameAttemptOnce()
    {
        QTemporaryDir data;
        qint64 now = 1000000;
        ApplicationService service(MediaLibrary(data.path()), nullptr, {}, nullptr, nullptr, [&] { return now; });
        FakeBackendAdapter adapter(BackendId::YtDlp, kYouTubeHost, data.path());
        service.addAdapter(&adapter);
        adapter.holdDownload(true);
        QVERIFY(service.download(candidate(), {}));
        const auto key = dedupeKey(candidate());
        const DownloadFailure outage{kPlatform, kContentId, "网络中断", false, true};
        emit adapter.downloadFailed(outage);
        QVERIFY(service.retryNow(key, 1010000));
        now += 10000;
        service.updateRetries();
        QCOMPARE(adapter.startedDownloads(), 2);
        emit adapter.downloadFailed(outage);
        now += 30000;
        service.updateRetries();
        QCOMPARE(adapter.startedDownloads(), 3);
        emit adapter.downloadFailed(outage);
        QVERIFY(!service.retryNow(key, 1040000));
        QCOMPARE(adapter.startedDownloads(), 3);
        QVERIFY(service.cancelDownload(kPlatform, kContentId));
        QVERIFY(!service.retryNow(key, 1130000));
    }

    void unverifiedDirectIdentityDoesNotLoseOtherProducts()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        const auto library = data.filePath("library");
        FakeBackendAdapter adapter(BackendId::DouyinDownloader, kDouyinHost, data.path());
        const auto carrier = douyin::urlOnlyEntry(kDouyinUrl);
        adapter.scriptProducts({douyinProduct("1001", "可核实"), douyinProduct("name@private", "无作品号")});
        {
            FakeTranscoder converter;
            ApplicationService first(MediaLibrary(library), nullptr, {}, &converter);
            first.addAdapter(&adapter);
            first.setFfmpegPath("fake");
            first.restoreQueue(path);
            QVERIFY(first.download(carrier, {}, {}, {ContainerFormat::Mkv, VideoCodec::H265}));
        }
        ApplicationService next{MediaLibrary(library)};
        next.addAdapter(&adapter);
        const auto tasks = next.restoreQueue(path);
        QCOMPARE(tasks.size(), 1);
        QSignalSpy failed(&next, &ApplicationService::ingestFailed);
        next.continueRestoredDownloads();
        QCOMPARE(adapter.startedDownloads(), 1);
        QCOMPARE(failed.size(), 1);
        QCOMPARE(next.library().entries().size(), 1);
        QVERIFY(next.library().contains(kDouyinPlatform, "1001"));
        QVERIFY(QFileInfo::exists(data.filePath("name@private.mp4")));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("@private"));
    }

    void missingOptionalSubtitleDoesNotBlockFirstIngest()
    {
        FormatSeam seam;
        seam.adapter.scriptSubtitles({"en", "zh"});
        QVERIFY(seam.service.download(candidate(), {}, {}, {ContainerFormat::Mkv, VideoCodec::H265}));
        QVERIFY(QFile::remove(seam.stagingDir.filePath(kContentId + ".zh.srt")));
        seam.transcoder.finishNext(false);
        QCOMPARE(seam.service.library().entries().size(), 1);
        const auto &item = seam.service.library().entries().first();
        QCOMPARE(item.subtitleLanguages, QStringList{"en"});
        QVERIFY(QFileInfo::exists(librarySubtitlePath(item.libraryPath, "en")));
    }

    void localProcessingDoesNotWaitForNetworkCapacity()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        const auto library = data.filePath("library");
        FakeBackendAdapter adapter(BackendId::YtDlp, kYouTubeHost, data.path());
        {
            FakeTranscoder converter;
            ApplicationService first(MediaLibrary(library), nullptr, {}, &converter);
            first.addAdapter(&adapter);
            first.setFfmpegPath("fake");
            first.restoreQueue(path);
            QVERIFY(first.download(candidate(), {}, {}, {ContainerFormat::Mkv, VideoCodec::H265}));
        }
        FakeTranscoder converter;
        ApplicationService next(MediaLibrary(library), nullptr, {}, &converter);
        next.addAdapter(&adapter);
        next.setFfmpegPath("fake");
        next.setMaxConcurrentDownloads(1);
        QCOMPARE(next.restoreQueue(path).size(), 1);
        adapter.holdDownload(true);
        QVERIFY(next.download(candidate("下载", {}, "other", kOtherYouTubeUrl), {}));
        next.continueRestoredDownloads();
        QCOMPARE(adapter.startedDownloads(), 2);
        QCOMPARE(converter.jobs.size(), 1);
        QCOMPARE(converter.jobs.first().inputPath, data.filePath(kContentId + ".mp4"));
    }

    void localRecoveryRejectsFilesOutsideConfiguredStaging()
    {
        QTemporaryDir data;
        const auto queue = data.filePath("queue.jsonl");
        const auto library = data.filePath("library");
        FakeBackendAdapter adapter(BackendId::YtDlp, kYouTubeHost, data.filePath("old"));
        {
            FakeTranscoder converter;
            ApplicationService first(MediaLibrary(library), nullptr, {}, &converter);
            first.addAdapter(&adapter);
            first.setFfmpegPath("fake");
            first.restoreQueue(queue);
            QVERIFY(first.download(candidate(), {}, {}, {ContainerFormat::Mkv, VideoCodec::H265}));
        }
        ApplicationService next{MediaLibrary(library)};
        next.addAdapter(&adapter);
        QSignalSpy failed(&next, &ApplicationService::ingestFailed);
        QCOMPARE(next.restoreQueue(queue, data.path() + "/current").size(), 1);
        next.continueRestoredDownloads();
        QCOMPARE(failed.size(), 1);
        QCOMPARE(adapter.startedDownloads(), 1);
        QVERIFY(next.library().entries().isEmpty());
        QVERIFY(QFileInfo::exists(data.filePath("old/" + kContentId + ".mp4")));
    }

    void replacedProductAndConflictingMetadataArePreserved()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        const auto library = data.filePath("library");
        FakeBackendAdapter adapter(BackendId::DouyinDownloader, kDouyinHost, data.path());
        const auto carrier = douyin::urlOnlyEntry(kDouyinUrl);
        adapter.scriptProducts({douyinProduct("1001", "已入库"), douyinProduct("1002", "转换中")});
        QString moved;
        {
            FakeTranscoder converter;
            ApplicationService first(MediaLibrary(library), nullptr, {}, &converter);
            first.addAdapter(&adapter);
            first.setFfmpegPath("fake");
            first.restoreQueue(path);
            QVERIFY(first.download(carrier, {}, {}, {ContainerFormat::Mkv, VideoCodec::H265}));
            QCOMPARE(converter.jobs.size(), 2);
            converter.finishNext(false);
            QCOMPARE(first.library().entries().size(), 1);
            moved = first.library().entries().first().libraryPath;
            patchSidecar(moved, [](auto &metadata) { metadata["contentId"] = "other"; });
            QFile replacement(converter.jobs.first().inputPath);
            QVERIFY(replacement.open(QIODevice::WriteOnly));
            replacement.write("FAKE MEDIA BYTES");
        }
        FakeTranscoder converter;
        ApplicationService next(MediaLibrary(library), nullptr, {}, &converter);
        next.addAdapter(&adapter);
        next.setFfmpegPath("fake");
        QCOMPARE(next.restoreQueue(path).size(), 1);
        QSignalSpy notice(&next, &ApplicationService::ingestFailed);
        next.continueRestoredDownloads();
        QCOMPARE(notice.size(), 1);
        QVERIFY(notice.first().first().toString().startsWith("2 "));
        QVERIFY(converter.jobs.isEmpty());
        QCOMPARE(adapter.startedDownloads(), 1);
        QVERIFY(next.library().contains(kDouyinPlatform, "other"));
        QVERIFY(QFileInfo::exists(moved));
        QFile replacement(data.filePath("1002.mp4"));
        QVERIFY(replacement.open(QIODevice::ReadOnly));
        QCOMPARE(replacement.readAll(), "FAKE MEDIA BYTES");
        replacement.close();
        next.forgetFailedTasks({carrier});
        QVERIFY(replacement.exists());
    }

    void wechatRescanLeavesRestoredConversionForUserConsent()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        const auto library = data.filePath("library");
        const auto staging = data.filePath("wechat");
        const auto runtime = data.filePath("runtime");
        const auto movie = QDir(staging).filePath("movie.mp4");
        {
            FakeTranscoder converter;
            ApplicationService first(MediaLibrary(library), nullptr, {}, &converter);
            first.restoreQueue(path);
            first.setFormatSelection({ContainerFormat::Mkv, VideoCodec::H265});
            first.setFfmpegPath("fake");
            WeChatAdapter wx({}, runtime, staging);
            wx.setScanInterval(20);
            first.addWeChatAdapter(&wx);
            QFile file(movie);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("wechat movie");
            file.close();
            QTRY_COMPARE(converter.jobs.size(), 1);
        }
        FakeTranscoder converter;
        ApplicationService next(MediaLibrary(library), nullptr, {}, &converter);
        next.setFfmpegPath("fake");
        WeChatAdapter wx({}, runtime, staging);
        wx.setScanInterval(20);
        next.addWeChatAdapter(&wx);
        QSignalSpy found(&wx, &WeChatAdapter::artifactReady);
        const auto tasks = next.restoreQueue(path);
        QCOMPARE(tasks.size(), 1);
        QTRY_COMPARE(found.size(), 1);
        QVERIFY(next.library().entries().isEmpty());
        QVERIFY(converter.jobs.isEmpty());
        const auto &entry = tasks.first().request.entry;
        QVERIFY(next.resumeDownload(entry.platform, entry.contentId));
        QCOMPARE(converter.jobs.size(), 1);
        QCOMPARE(converter.jobs.first().format.container, ContainerFormat::Mkv);
        converter.finishNext(false);
        QCOMPARE(next.library().entries().size(), 1);
    }

    void interruptedDirectRunReconcilesMovedAndCommittedProducts()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        const auto library = data.filePath("library");
        FakeBackendAdapter adapter(BackendId::DouyinDownloader, kDouyinHost, data.path());
        const auto carrier = douyin::urlOnlyEntry(kDouyinUrl);
        adapter.scriptProducts({douyinProduct("1001", "Episode: One"), douyinProduct("1002", "作者 @name"),
                                douyinProduct("1003", "等待转换")});
        adapter.scriptSubtitles({"en", "zh"});
        QString moved;
        {
            FakeTranscoder converter;
            ApplicationService first(MediaLibrary(library), nullptr, {}, &converter);
            first.addAdapter(&adapter);
            first.setFfmpegPath("fake");
            first.restoreQueue(path);
            QVERIFY(first.download(carrier, {}, {}, {ContainerFormat::Mkv, VideoCodec::H265}));
            QCOMPARE(converter.jobs.size(), 3);
            for (int i = 0; i < 2; ++i) {
                QFile output(converter.jobs.first().inputPath + ".conv.mkv");
                QVERIFY(output.open(QIODevice::WriteOnly));
                output.write("finished");
                output.close();
                converter.finishNext(true, output.fileName());
            }
            QCOMPARE(first.library().entries().size(), 2);
            moved = first.library().entries().first().libraryPath;
            // 模拟第二条只移走了媒体和一个附件，第一条已提交但仍在本批队列里。
            QVERIFY(QFile::remove(sidecarPathFor(moved)));
            QVERIFY(QFile::rename(librarySubtitlePath(moved, "zh"), data.filePath("1002.zh.srt")));
        }
        for (int restart = 0; restart < 2; ++restart) {
            FakeTranscoder converter;
            ApplicationService next(MediaLibrary(library), nullptr, {}, &converter);
            next.addAdapter(&adapter);
            next.setFfmpegPath("fake");
            const auto tasks = next.restoreQueue(path);
            QCOMPARE(tasks.size(), 1);
            QVERIFY(!tasks.first().request.options->confirmDirect);
            QVERIFY(next.restoredEntry(tasks.first().request).urlOnly);
            QSignalSpy retired(&next, &ApplicationService::resolvedEntryRetired);
            next.continueRestoredDownloads();
            QCOMPARE(adapter.startedDownloads(), 1);
            QCOMPARE(next.library().entries().size(), 2);
            QCOMPARE(converter.jobs.size(), 1);
            QCOMPARE(converter.jobs.first().contentId, "1003");
            QVERIFY(QFileInfo::exists(sidecarPathFor(moved)));
            QVERIFY(QFileInfo::exists(librarySubtitlePath(moved, "zh")));
            QVERIFY(QFileInfo::exists(librarySubtitlePath(moved, "en")));
            QCOMPARE(retired.size(), 0);
            if (restart == 1) {
                converter.finishNext(false);
                QCOMPARE(retired.size(), 1);
            }
        }
        ApplicationService done{MediaLibrary(library)};
        QVERIFY(done.restoreQueue(path).isEmpty());
        QCOMPARE(done.library().entries().size(), 3);
        QCOMPARE(QDir(library).entryList({"*.json"}, QDir::Files).size(), 3);
        QCOMPARE(QDir(library).entryList({"*.mkv"}, QDir::Files).size(), 2);
    }

    void retryAfterBlockedIngestUsesVerifiedOutputAndSubtitles()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        const auto library = data.filePath("library");
        FakeBackendAdapter adapter(BackendId::YtDlp, kYouTubeHost, data.path());
        adapter.scriptSubtitles({"en"});
        QFile blocker(library);
        QVERIFY(blocker.open(QIODevice::WriteOnly));
        {
            FakeTranscoder converter;
            ApplicationService first(MediaLibrary(library), nullptr, {}, &converter);
            first.addAdapter(&adapter);
            first.setFfmpegPath("fake");
            first.restoreQueue(path);
            QVERIFY(first.download(candidate(), {}, {}, {ContainerFormat::Mkv, VideoCodec::H265}));
            QCOMPARE(converter.jobs.size(), 1);
            QFile output(converter.jobs.first().inputPath + ".conv.mkv");
            QVERIFY(output.open(QIODevice::WriteOnly));
            output.write("complete movie");
            output.close();
            converter.finishNext(true, output.fileName());
            QVERIFY(first.library().entries().isEmpty());
        }
        QVERIFY(blocker.remove());
        FakeTranscoder converter;
        ApplicationService next(MediaLibrary(library), nullptr, {}, &converter);
        next.addAdapter(&adapter);
        next.setFfmpegPath("fake");
        const auto restored = next.restoreQueue(path);
        QCOMPARE(restored.size(), 1);
        QCOMPARE(restored.first().state, QueueState::Failed);
        next.continueRestoredDownloads();
        QVERIFY(next.library().entries().isEmpty());
        QCOMPARE(next.downloadBatch({restored.first().request}, {}).size(), 1);
        QCOMPARE(adapter.startedDownloads(), 1);
        QVERIFY(converter.jobs.isEmpty());
        QCOMPARE(next.library().entries().size(), 1);
        const auto item = next.library().entries().first();
        QFile movie(item.libraryPath);
        QVERIFY(movie.open(QIODevice::ReadOnly));
        QCOMPARE(movie.readAll(), "complete movie");
        QFile subtitle(librarySubtitlePath(item.libraryPath, "en"));
        QVERIFY(subtitle.open(QIODevice::ReadOnly));
        QCOMPARE(subtitle.readAll(), "fake srt bytes");
        QCOMPARE(item.subtitleLanguages, QStringList{"en"});
    }

    void interruptedConversionsRestartFromOriginalsWithoutDownloading()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        const auto library = data.filePath("library");
        const FormatSelection format{ContainerFormat::Mkv, VideoCodec::H265};
        FakeBackendAdapter adapter(BackendId::YtDlp, kYouTubeHost, data.filePath("作者@private"));
        QStringList inputs;
        {
            FakeTranscoder converter;
            ApplicationService first(MediaLibrary(library), nullptr, {}, &converter);
            first.addAdapter(&adapter);
            first.setFfmpegPath("fake");
            first.restoreQueue(path);
            const auto second = candidate("第二条", {}, "b", kOtherYouTubeUrl);
            QCOMPARE(first.downloadBatch(requestsFor({candidate(), second}), {}, format).size(), 2);
            QCOMPARE(converter.jobs.size(), 2);
            for (const auto &job : converter.jobs)
                inputs.append(job.inputPath);
            emit converter.progressed(kPlatform, kContentId, 50);
            QFile partial(inputs.first() + ".conv.mkv");
            QVERIFY(partial.open(QIODevice::WriteOnly));
            partial.write("half");
            QCOMPARE(first.queueSummary().running, 2);
            QVERIFY(first.saveAndShutdown());
            converter.finishNext(false);
            QVERIFY(first.library().entries().isEmpty());
        }
        QFile queue(path);
        QVERIFY(queue.open(QIODevice::ReadOnly));
        QVERIFY(!queue.readAll().contains("@private"));
        queue.close();
        FakeTranscoder converter;
        ApplicationService next(MediaLibrary(library), nullptr, {}, &converter);
        next.addAdapter(&adapter);
        next.setFfmpegPath("fake");
        QCOMPARE(next.restoreQueue(path).size(), 2);
        QVERIFY(converter.jobs.isEmpty());
        next.continueRestoredDownloads();
        QCOMPARE(adapter.startedDownloads(), 2);
        QCOMPARE(converter.jobs.size(), 2);
        QVERIFY(next.library().entries().isEmpty());
        for (const auto &job : std::as_const(converter.jobs)) {
            QVERIFY(inputs.removeOne(job.inputPath));
            QVERIFY(QFileInfo::exists(job.inputPath));
            QCOMPARE(job.format, format);
        }
        QSignalSpy notices(&next, &ApplicationService::conversionFailed);
        converter.finishNext(false);
        converter.finishNext(false);
        QCOMPARE(notices.size(), 2);
        QCOMPARE(next.library().entries().size(), 2);
        for (const auto &entry : next.library().entries()) {
            QFile media(entry.libraryPath);
            QVERIFY(media.open(QIODevice::ReadOnly));
            QCOMPARE(media.readAll(), "fake media bytes");
        }
        ApplicationService done{MediaLibrary(library)};
        QVERIFY(done.restoreQueue(path).isEmpty());
    }

    void pastedDirectSourceOnlyUnlocksConfirmationForTheMatchingTask()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("queue.jsonl");
        const auto item = douyin::urlOnlyEntry(QUrl("https://www.douyin.com/user/name?token=private"));
        {
            DirectInjectSeam first;
            first.service.restoreQueue(path);
            QVERIFY(first.service.download(item, {}, BackendId::DouyinDownloader));
        }
        DirectInjectSeam next;
        const auto tasks = next.service.restoreQueue(path);
        QCOMPARE(tasks.size(), 1);
        QVERIFY(tasks.first().request.entry.missingSource());
        QSignalSpy started(&next.service, &ApplicationService::downloadStarted);
        QVERIFY(next.service.resolveUrl(QUrl("https://www.douyin.com/user/other")));
        QVERIFY(!next.service.confirmDirectDownload(dedupeKey(item)));
        QVERIFY(next.service.resolveUrl(item.sourceUrl));
        next.service.continueRestoredDownloads();
        QVERIFY(!next.service.download(item, {}, BackendId::DouyinDownloader));
        QCOMPARE(started.size(), 0);
        QVERIFY(next.service.confirmDirectDownload(dedupeKey(item)));
        QCOMPARE(started.size(), 1);
        QFile queue(path);
        QVERIFY(queue.open(QIODevice::ReadOnly));
        QVERIFY(!queue.readAll().contains("private"));
    }
    void restoredDirectLoginFailureKeepsItsAction()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("queue.jsonl");
        const auto item = douyin::urlOnlyEntry(kDouyinUrl);
        FakeBackendAdapter adapter(BackendId::DouyinDownloader, kDouyinHost, dir.path());
        adapter.holdDownload(true);
        {
            ApplicationService first(MediaLibrary(dir.path()));
            first.addAdapter(&adapter);
            first.restoreQueue(path);
            QVERIFY(first.download(item, {}, BackendId::DouyinDownloader));
            emit adapter.downloadFailed(douyin::downloadFailure(u"登录态失效", item));
        }
        DirectInjectSeam next;
        const auto tasks = next.service.restoreQueue(path);
        QCOMPARE(tasks.size(), 1);
        QVERIFY(tasks.first().loginRequired);
        QCOMPARE(tasks.first().state, QueueState::Failed);
    }

    void restoredDirectFailureAllowsConfirmedGenericOverride()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("queue.jsonl");
        const auto item = douyin::urlOnlyEntry(kDouyinUrl);
        {
            DirectInjectSeam first;
            first.service.restoreQueue(path);
            QVERIFY(first.service.download(item, {}, BackendId::DouyinDownloader));
        }
        DtkSeam next;
        const auto tasks = next.service.restoreQueue(path);
        QCOMPARE(tasks.size(), 1);
        const auto row = next.service.restoredEntry(tasks.first().request);
        QVERIFY(row.urlOnly);
        QCOMPARE(row.routes.size(), 2);
        QCOMPARE(row.routes.first().backend, BackendId::DouyinDownloader);
        QCOMPARE(row.routes.last().backend, BackendId::YtDlp);
        QVERIFY(!next.service.confirmDirectDownload(dedupeKey(item), BackendId::Dtk));
        QVERIFY(!next.service.download(item, {}, BackendId::YtDlp));
        QVERIFY(next.service.confirmDirectDownload(dedupeKey(item), BackendId::YtDlp));
        QCOMPARE(next.generic.startedDownloads(), 1);
    }
    void wechatStartupIgnoresConversionOutputsAndExplainsIncompleteDownloads()
    {
        QTemporaryDir dir;
        const auto staging = dir.filePath("wechat");
        QVERIFY(QDir().mkpath(staging));
        const auto original = QDir(staging).filePath("1761724800~作者~上次下载.conv.mp4");
        const auto conversion = original + ".conv.mp4";
        const auto partial = original + ".tmp";
        for (const auto &path : {original, conversion, partial}) {
            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QVERIFY(file.write(path.toUtf8()) > 0);
        }
        ApplicationService service{MediaLibrary{dir.filePath("library")}};
        WeChatAdapter adapter({}, dir.filePath("runtime"), staging);
        service.addWeChatAdapter(&adapter);
        QSignalSpy warnings(&service, &ApplicationService::queueWarning);
        adapter.scanStagingDirectory();
        adapter.scanStagingDirectory();
        QCOMPARE(service.library().entries().size(), 1);
        QCOMPARE(service.library().entries().first().title, QString("上次下载.conv"));
        QVERIFY(QFileInfo::exists(conversion));
        QVERIFY(QFileInfo::exists(partial));
        QCOMPARE(warnings.size(), 1);
        QVERIFY(warnings.first().first().toString().contains("微信"));
        QVERIFY(warnings.first().first().toString().contains("重新"));
        QVERIFY(!adapter.ownsProxyProcess());
        adapter.shutdown();
        QCOMPARE(adapter.state(), ProxyState::Stopped);
    }
    void temporaryDtkOutageRetriesOnlyTheOriginalRemoteTask()
    {
        QTemporaryDir dir;
        FakeDtkServer server;
        QVERIFY(server.listen());
        int posts = 0, polls = 0;
        server.setHandler([&](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
            if (request.method == "POST") {
                ++posts;
                return {202, dtkSuccessEnvelope({{"download_id", "original"}})};
            }
            if (request.path.endsWith("/files/video.mp4"))
                return {200, "partial", "video/mp4", 256};
            if (request.path == "/api/v1/downloads/original") {
                if (++polls == 1)
                    return {503, "Unavailable"};
                if (polls == 2) {
                    QJsonObject file{{"kind", "video"}, {"state", "done"}, {"name", "video.mp4"},
                                     {"sha256", QString(64, 'a')}};
                    return {200, dtkSuccessEnvelope({{"state", "done"}, {"on_disk", true},
                                                     {"files", QJsonArray{file}}})};
                }
            }
            return {403, "Forbidden"};
        });
        qint64 now = 1000000;
        DtkAdapter adapter(server.baseUrl().toString(), "secret", dir.path());
        ApplicationService service(MediaLibrary(dir.path()), nullptr, {}, nullptr, nullptr, [&] { return now; });
        service.addAdapter(&adapter);
        QSignalSpy waiting(&service, &ApplicationService::downloadRetryChanged);
        QSignalSpy failed(&service, &ApplicationService::downloadFailed);
        QVERIFY(service.download(douyinCandidate(), {}, BackendId::Dtk));
        QTRY_VERIFY(!waiting.isEmpty() || !failed.isEmpty());
        QCOMPARE(failed.size(), 0);
        now += 10000;
        service.updateRetries();
        QTRY_VERIFY(waiting.last().at(2).toInt() == 30 || !failed.isEmpty());
        QCOMPARE(failed.size(), 0);
        QVERIFY(service.library().entries().isEmpty());
        now += 30000;
        service.updateRetries();
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(posts, 1);
        QCOMPARE(polls, 3);
        QVERIFY(failed.first().first().value<DownloadFailure>().reason.contains("权限"));
    }

    void dtkChecksRemoteIdentityStateAndContentBeforeIngest()
    {
        QTemporaryDir dir;
        FakeDtkServer server;
        QVERIFY(server.listen());
        const auto path = dir.filePath("queue.jsonl");
        const auto entry = douyinCandidate();
        int posts = 0, polls = 0, fetches = 0;
        enum Scenario { Interrupted, ChangedService, UnknownState, WrongContent, MissingDigest, WrongBytes };
        Scenario scenario = Interrupted;
        server.setHandler([&](const FakeDtkServer::Request &req) -> FakeDtkServer::Response {
            if (req.method == "POST") {
                ++posts;
                return {202, dtkSuccessEnvelope({{"download_id", "dl-1"}})};
            }
            if (req.path.endsWith("/files/video.mp4")) {
                ++fetches;
                return {200, "wrong bytes", "video/mp4"};
            }
            ++polls;
            if (scenario == Interrupted)
                return {0};
            QJsonObject file{{"kind", "video"}, {"state", "done"}, {"name", "video.mp4"}};
            if (scenario != MissingDigest)
                file.insert("sha256", QString(64, 'a'));
            return {200, dtkSuccessEnvelope({{"state", scenario == UnknownState ? "unknown" : "done"}, {"on_disk", true},
                {"content_id", scenario == WrongContent ? QString("123") : entry.contentId}, {"files", QJsonArray{file}}})};
        });
        for (auto test : {Interrupted, ChangedService, UnknownState, WrongContent, MissingDigest, WrongBytes}) {
            scenario = test;
            polls = 0;
            const auto base = server.baseUrl().toString() + (scenario == ChangedService ? "/other" : "");
            DtkAdapter adapter(base, "secret", dir.path(), nullptr, 20, 1000, 2000);
            ApplicationService service{MediaLibrary{dir.filePath("library")}};
            service.addAdapter(&adapter);
            QSignalSpy failure(&service, &ApplicationService::downloadFailed);
            const auto tasks = service.restoreQueue(path);
            if (scenario == Interrupted) {
                QVERIFY(service.download(entry, {}, BackendId::Dtk));
                QTRY_COMPARE(polls, 1);
                continue;
            }
            QCOMPARE(tasks.size(), 1);
            service.continueRestoredDownloads();
            if (scenario != ChangedService) {
                QCOMPARE(tasks.first().state, QueueState::Failed);
                QCOMPARE(service.downloadBatch({tasks.first().request}, {}).size(), 1);
            }
            QTRY_COMPARE_WITH_TIMEOUT(failure.size(), 1, 1000);
            QCOMPARE(posts, 1);
            QCOMPARE(polls, scenario == ChangedService ? 0 : 1);
            QCOMPARE(fetches, scenario == WrongBytes ? 1 : 0);
            QVERIFY(service.library().entries().isEmpty());
        }
    }
    void dtkLostSubmissionResponseRequiresManualCheck()
    {
        QTemporaryDir dir;
        FakeDtkServer server;
        QVERIFY(server.listen());
        server.setHandler([](const auto &) { return FakeDtkServer::Response{0}; });
        const auto path = dir.filePath("queue.jsonl");
        const auto entry = douyinCandidate();
        for (int i = 0; i < 3; ++i) {
            DtkAdapter adapter(server.baseUrl().toString(), "secret-key", dir.path());
            ApplicationService service{MediaLibrary{dir.filePath("library")}};
            service.addAdapter(&adapter);
            const auto tasks = service.restoreQueue(path);
            if (i == 0) {
                QVERIFY(service.download(entry, {}, BackendId::Dtk));
                QTRY_COMPARE(server.requests().size(), 1);
                continue;
            }
            QCOMPARE(tasks.size(), 1);
            QCOMPARE(tasks.first().state, QueueState::Failed);
            QVERIFY(tasks.first().failure.contains("核对"));
            service.continueRestoredDownloads();
            QVERIFY(!service.download(entry, {}, BackendId::Dtk));
            QVERIFY(service.downloadBatch({tasks.first().request}, {}).isEmpty());
            QVERIFY(service.activeDownloads().isEmpty());
            QCOMPARE(server.requests().size(), 1);
        }
    }
    void dtkRecoversPollingAndInterruptedFetchWithoutResubmitting()
    {
        QTemporaryDir dir;
        FakeDtkServer server;
        QVERIFY(server.listen());
        const auto path = dir.filePath("queue.jsonl");
        const auto entry = douyinCandidate();
        int posts = 0, polls = 0, fetches = 0;
        const QByteArray bytes("verified video bytes");
        const auto sha = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        int session = 0;
        server.setHandler([&](const FakeDtkServer::Request &req) -> FakeDtkServer::Response {
            if (req.method == "POST") {
                ++posts;
                return {202, dtkSuccessEnvelope({{"download_id", "original"}})};
            }
            if (req.path == "/api/v1/downloads/original") {
                ++polls;
                if (session == 0 || polls == 1)
                    return {200, dtkSuccessEnvelope({{"state", "running"}, {"progress", QJsonObject{{"bytes", 3}}}})};
                QJsonObject file{{"kind", "video"}, {"state", "done"}, {"name", "video.mp4"}, {"sha256", sha}};
                return {200, dtkSuccessEnvelope({{"state", "done"}, {"on_disk", true},
                    {"content_id", entry.contentId}, {"platform", entry.platform}, {"files", QJsonArray{file}}})};
            }
            if (req.path == "/api/v1/downloads/original/files/video.mp4") {
                ++fetches;
                return {session == 1 ? 0 : 200, bytes, "video/mp4"};
            }
            return {404};
        });
        for (; session < 4; ++session) {
            DtkAdapter adapter(server.baseUrl().toString(), "private-test-key", dir.path(), nullptr, 10);
            ApplicationService service{MediaLibrary{dir.filePath("library")}};
            service.addAdapter(&adapter);
            const auto tasks = service.restoreQueue(path);
            polls = 0;
            if (session == 0) {
                QVERIFY(service.download(entry, {}, BackendId::Dtk));
                QTRY_VERIFY(polls > 0);
            } else if (session < 3) {
                QCOMPARE(tasks.size(), 1);
                QCOMPARE(tasks.first().request.backend, BackendId::Dtk);
                service.continueRestoredDownloads();
                service.continueRestoredDownloads();
                QTRY_COMPARE(fetches, session);
                QVERIFY(polls >= 2);
                if (session == 2) {
                    QTRY_COMPARE(service.library().entries().size(), 1);
                    QFile video(service.library().entries().first().libraryPath);
                    QVERIFY(video.open(QIODevice::ReadOnly));
                    QCOMPARE(video.readAll(), bytes);
                }
            } else {
                QVERIFY(tasks.isEmpty());
            }
            QCOMPARE(posts, 1);
            QFile queue(path);
            QVERIFY(queue.open(QIODevice::ReadOnly));
            QVERIFY(!queue.readAll().contains("private-test-key"));
        }
    }
    void directRecoveryRequiresIndividualConfirmation()
    {
        QTemporaryDir dir;
        const auto path = dir.filePath("queue.jsonl");
        const auto entry = douyin::urlOnlyEntry(QUrl("https://www.douyin.com/user/MS4wLjABAAAAsec"));
        {
            DouyinSeam first;
            first.specialized.holdDownload(true);
            first.service.restoreQueue(path);
            QVERIFY(first.service.download(entry, {}, BackendId::DouyinDownloader));
        }
        DouyinSeam next;
        next.specialized.holdDownload(true);
        const auto tasks = next.service.restoreQueue(path);
        QCOMPARE(tasks.size(), 1);
        QCOMPARE(tasks.first().request.entry.sourceUrl, entry.sourceUrl);
        next.service.continueRestoredDownloads();
        QVERIFY(!next.service.resumeDownload(entry.platform, entry.contentId));
        QVERIFY(next.service.downloadBatch({tasks.first().request}, {}).isEmpty());
        QCOMPARE(next.specialized.startedDownloads(), 0);
        QVERIFY(next.service.confirmDirectDownload(dedupeKey(entry)));
        QVERIFY(!next.service.confirmDirectDownload(dedupeKey(entry)));
        QCOMPARE(next.specialized.startedDownloads(), 1);
    }
    void traySpeedIncludesOnlyCurrentDownloads()
    {
        MainSeam seam;
        auto &service = seam.service;
        seam.adapter.holdDownload(true);
        seam.adapter.scriptPauseSupport(true);
        const auto a = candidate("a", {}, "a");
        const auto b = candidate("b", {}, "b");
        QCOMPARE(service.downloadBatch({a, b}, {}).size(), 2);
        QCOMPARE(service.queueSummary().downloading, 2);
        QVERIFY(!service.queueSummary().bytesPerSecond);
        emit seam.adapter.downloadProgressed({kPlatform, "a", 1, 10, 100.0});
        emit seam.adapter.downloadProgressed({kPlatform, "b", 2, 10, 200.0});
        QCOMPARE(service.queueSummary().bytesPerSecond.value_or(-1), 300.0);
        QVERIFY(service.pauseDownload(kPlatform, "a"));
        QCOMPARE(service.queueSummary().bytesPerSecond.value_or(-1), 200.0);
        QVERIFY(service.resumeDownload(kPlatform, "a"));
        QVERIFY(!service.queueSummary().bytesPerSecond);
    }

    void queueReportsOneResultAfterTheLastRunnableTask()
    {
        MainSeam seam;
        auto &service = seam.service;
        seam.adapter.holdDownload(true);
        seam.adapter.scriptPauseSupport(true);
        service.setMaxConcurrentDownloads(4);
        QSignalSpy results(&service, &ApplicationService::queueFinished);
        const auto a = candidate("a", {}, "a");
        const auto b = candidate("b", {}, "b");
        const auto c = candidate("c", {}, "c");
        const auto d = candidate("d", {}, "d");
        QCOMPARE(service.downloadBatch({a, b, c, d}, {}).size(), 4);
        QVERIFY(service.pauseDownload(kPlatform, "d"));
        emit seam.adapter.downloadFailed({kPlatform, "b", "失败"});
        emit seam.adapter.downloadFailed({kPlatform, "c", "请登录", false, false, true});
        QCoreApplication::processEvents();
        QVERIFY(results.isEmpty());
        seam.adapter.completeNextDownload();
        QTRY_COMPARE(results.size(), 1);
        QCOMPARE(results.first().first().value<QueueResult>(), (QueueResult{1, 1, 2}));
        QVERIFY(service.resumeDownload(kPlatform, "d"));
        QVERIFY(service.cancelDownload(kPlatform, "d"));
        QCoreApplication::processEvents();
        QCOMPARE(results.size(), 1);
    }

    void saveAndExitFreezesDispatchAndKeepsLatestProgress()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        MainSeam first;
        first.service.restoreQueue(path);
        first.adapter.holdDownload(true);
        first.service.setMaxConcurrentDownloads(1);
        const auto a = candidate("a", {}, "a", QUrl("https://www.youtube.com/watch?v=a"));
        const auto b = candidate("b", {}, "b", QUrl("https://www.youtube.com/watch?v=b"));
        QCOMPARE(first.service.downloadBatch({a, b}, {}).size(), 2);
        emit first.adapter.downloadProgressed({kPlatform, "a", 42, 100});
        QVERIFY(first.service.saveAndShutdown());
        emit first.adapter.downloadFailed({kPlatform, "a", "退出时进程结束"});
        first.service.setMaxConcurrentDownloads(2);
        QVERIFY(first.service.saveAndShutdown());
        QCOMPARE(first.adapter.startedDownloads(), 1);

        MainSeam next;
        next.adapter.holdDownload(true);
        const auto tasks = next.service.restoreQueue(path);
        QCOMPARE(tasks.size(), 2);
        QCOMPARE(tasks.first().downloadedBytes, 42);
        QCOMPARE(tasks.last().request.entry.contentId, "b");
        QCOMPARE(next.adapter.startedDownloads(), 0);
        next.service.continueRestoredDownloads();
        QCOMPARE(next.adapter.startedDownloads(), 2);
    }

    void failedExitSaveLeavesDispatchAvailableUntilConfirmed()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        MainSeam first;
        first.service.restoreQueue(path);
        QVERIFY(QDir().mkdir(path));
        first.adapter.holdDownload(true);
        QVERIFY(first.service.download(candidate(), {}));
        QVERIFY(!first.service.saveAndShutdown());
        QVERIFY(first.service.download(candidate("second", {}, "second"), {}));
        QCOMPARE(first.adapter.startedDownloads(), 2);
        QVERIFY(first.service.saveAndShutdown(true));
        QVERIFY(!first.service.download(candidate("third", {}, "third"), {}));
    }

    void startupSkipsPausedFailedAndDiscardedTasks();
    void storedQueueRejectsSecretsAndRequiresANewSource();
    void unverifiedSourceKeepsUserIntentWithoutSavingUnrelatedIdentifiers();
    void damagedQueuePreservesOriginalAndRecoversOnlyIntactRecords();
    void restoredQueueKeepsCollectionIdAndIndex();
    void interruptedQueueWaitsForConsentAndKeepsDispatchOrder();
    void progressIsSavedBeforeShutdownAndIngestFailureSurvives();
    void failedFinalSaveDoesNotNotifyADestroyingWindow();
    void batchRetryKeepsAudioAndBackendAfterRouteChange()
    {
        DouyinSeam seam;
        QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::YtDlp));
        seam.service.setAudioFormat(AudioFormat::Mp3);
        seam.generic.scriptDownloadFailure("timeout");
        auto second = douyinCandidate();
        second.contentId = "second";
        const auto batch = seam.service.downloadBatch(
            {{douyinCandidate()}, {second}}, {MediaType::Audio, QualityTier::BestAvailable});
        QCOMPARE(batch.size(), 2);
        QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::DouyinDownloader));
        seam.service.setAudioFormat(AudioFormat::Ogg);
        const auto retried = seam.service.downloadBatch(batch, {});
        QCOMPARE(seam.specialized.startedDownloads(), 0);
        QCOMPARE(seam.generic.startedDownloads(), 4);
        QCOMPARE(seam.generic.lastRequestedTier()->mediaType, MediaType::Audio);
        QCOMPARE(seam.generic.lastRequestedEntry()->requestedAudioFormat, AudioFormat::Mp3);
        QCOMPARE(retried.size(), 2);
        QVERIFY(retried.first().options->created.isValid());
        QCOMPARE(retried.first().options->created, batch.first().options->created);
        QCOMPARE(retried.first().options->retries, 1);

        auto changed = retried.first();
        changed.backend = BackendId::DouyinDownloader;
        seam.specialized.scriptDownloadFailure("timeout");
        const auto overridden = seam.service.downloadBatch({changed}, {});
        QCOMPARE(seam.specialized.startedDownloads(), 1);
        QCOMPARE(overridden.first().options->retries, 1);
        QCOMPARE(overridden.first().options->created, batch.first().options->created);
        const auto again = seam.service.downloadBatch(overridden, {});
        QCOMPARE(again.first().options->retries, 2);
    }

    void retryKeepsAcceptedOptionsThroughConversionAndLibrarySwitch()
    {
        FormatSeam seam;
        MediaEntry entry = candidate();
        entry.pinTierFormats = true;
        entry.requestedSubtitles = {QStringLiteral("en")};
        seam.service.setEmbedSubtitles(true);
        seam.adapter.scriptDownloadFailure("timeout");
        const auto accepted = seam.service.downloadBatch(
            {DownloadRequest{entry}}, {MediaType::Video, QualityTier::Resolution720},
            {ContainerFormat::Mp4, VideoCodec::H264});
        QCOMPARE(accepted.size(), 1);

        seam.adapter.scriptDownloadFailure({});
        seam.adapter.scriptSubtitles({"en"});
        seam.service.setEmbedSubtitles(false);
        const auto retry = seam.service.downloadBatch(
            accepted, {MediaType::Audio, QualityTier::Original}, {ContainerFormat::Mkv});
        QCOMPARE(retry.size(), 1);
        QCOMPARE(seam.adapter.lastRequestedTier()->mediaType, MediaType::Video);
        QCOMPARE(seam.adapter.lastRequestedTier()->quality, QualityTier::Resolution720);
        QVERIFY(seam.adapter.lastRequestedEntry()->pinTierFormats);
        QCOMPARE(seam.adapter.lastRequestedEntry()->requestedSubtitles, QStringList{"en"});
        QCOMPARE(seam.transcoder.jobs.size(), 1);
        QCOMPARE(seam.transcoder.jobs.first().format.container, ContainerFormat::Mp4);
        QCOMPARE(seam.transcoder.jobs.first().format.codec, VideoCodec::H264);
        QCOMPARE(seam.transcoder.jobs.first().subtitlePaths.size(), 1);

        QTemporaryDir destination;
        QVERIFY(destination.isValid());
        seam.service.setLibraryDirectory(destination.path());
        seam.transcoder.finishNext(false, {});
        QCOMPARE(seam.service.library().entries().size(), 1);
        const QFileInfo file(seam.service.library().entries().first().libraryPath);
        QVERIFY(file.exists());
        QCOMPARE(file.absolutePath(), destination.path());
    }

    void restoredDiscoveryRequiresConfirmationEvenWithAPublicPage()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        auto item = candidate();
        item.web.emplace();
        item.web->page = QUrl(kYouTubeUrl.toString() + "&session=secret");
        item.web->url = QUrl("https://cdn.test/movie.m3u8?signature=secret");
        item.web->cookie = "sid=secret";
        item.web->userAgent = "secret";
        item.web->audioLanguage = "zh-CN";
        item.web->tier.quality = QualityTier::Resolution720;
        item.web->format = {ContainerFormat::Mkv, VideoCodec::H265};
        {
            MainSeam first;
            first.service.restoreQueue(path);
            first.adapter.holdDownload(true);
            QVERIFY(first.service.download(item, {}));
        }
        MainSeam next;
        const auto tasks = next.service.restoreQueue(path);
        QCOMPARE(tasks.size(), 1);
        const auto &request = tasks.first().request;
        QVERIFY(request.entry.web && request.entry.web->discovered);
        QCOMPARE(request.entry.web->page, kYouTubeUrl);
        QCOMPARE(request.entry.web->audioLanguage, "zh-CN");
        QVERIFY(request.entry.missingSource());
        next.service.continueRestoredDownloads();
        QVERIFY(next.service.downloadBatch({request}, {}).isEmpty());
        QCOMPARE(next.adapter.startedDownloads(), 0);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto bytes = file.readAll();
        QVERIFY(!bytes.contains("secret"));
        QVERIFY(!bytes.contains("cdn.test"));
        file.close();

        auto fresh = *item.web;
        fresh.url = QUrl("https://cdn.test/movie.m3u8?signature=renewed");
        fresh.cookie = "sid=renewed";
        fresh.page = QUrl(kYouTubeUrl.toString() + "&token=renewed");
        fresh.tier = {MediaType::Audio};
        fresh.format = {};
        fresh.audioLanguage.clear();
        next.adapter.holdDownload(true);
        QSignalSpy accepted(&next.service, &ApplicationService::downloadsAccepted);
        QVERIFY(next.service.replaceWebSource(dedupeKey(item), fresh));
        QVERIFY(!next.service.replaceWebSource(dedupeKey(item), fresh));
        QCOMPARE(accepted.size(), 1);
        const auto updated = accepted.first().first().value<QList<DownloadRequest>>().first();
        QCOMPARE(updated.options->created, request.options->created);
        QCOMPARE(updated.options->format.codec, VideoCodec::H265);
        QCOMPARE(next.adapter.lastRequestedTier()->quality, QualityTier::Resolution720);
        const auto sent = *next.adapter.lastRequestedEntry();
        QCOMPARE(dedupeKey(sent), dedupeKey(item));
        QCOMPARE(sent.web->url, fresh.url);
        QCOMPARE(sent.web->cookie, fresh.cookie);
        QCOMPARE(sent.web->audioLanguage, "zh-CN");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("renewed"));
        file.close();
        next.adapter.completeNextDownload();
        QCOMPARE(next.service.library().entries().size(), 1);
        const auto stored = next.service.library().entries().first();
        QCOMPARE(stored.sourceUrl, kYouTubeUrl);
        QVERIFY(!stored.web);
        QFile sidecar(sidecarPathFor(stored.libraryPath));
        QVERIFY(sidecar.open(QIODevice::ReadOnly));
        QVERIFY(!sidecar.readAll().contains("renewed"));
    }

    void directPlaylistRestoresOnlyPublicAddresses()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        auto playlist = [](const QString &id, const QString &path) {
            auto item = candidate(id, {}, id, QUrl("https://www.youtube.com"));
            item.web.emplace();
            item.web->discovered = false;
            item.web->url = QUrl("https://www.youtube.com/" + path);
            return item;
        };
        {
            MainSeam first;
            first.service.restoreQueue(path);
            first.adapter.holdDownload(true);
            first.service.downloadBatch({playlist("public", "hls/master.M3U8"),
                                         playlist("signed", "master.m3u8?sig=secret"),
                                         playlist("path", "auth/secret/master.m3u8"),
                                         playlist("paused", "index.m3u8")}, {MediaType::Audio});
            QVERIFY(first.service.pauseDownload(kPlatform, "paused"));
        }
        MainSeam next;
        next.adapter.holdDownload(true);
        const auto tasks = next.service.restoreQueue(path);
        QCOMPARE(tasks.size(), 4);
        QCOMPARE(tasks.last().state, QueueState::Paused);
        QVERIFY(tasks.at(1).request.entry.missingSource());
        QVERIFY(tasks.at(2).request.entry.missingSource());
        QCOMPARE(next.adapter.startedDownloads(), 0);
        next.service.continueRestoredDownloads();
        QCOMPARE(next.adapter.startedDownloads(), 1);
        const auto item = *next.adapter.lastRequestedEntry();
        QVERIFY(item.web && !item.web->discovered);
        QCOMPARE(item.web->url, QUrl("https://www.youtube.com/hls/master.M3U8"));
        QCOMPARE(next.adapter.lastRequestedTier()->mediaType, MediaType::Audio);
        QVERIFY(safeTaskSource(item).isEmpty());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("secret"));
    }

    void confirmedPagePathIsUsedForRefererOnlyInThisSession()
    {
        MainSeam seam;
        auto item = candidate();
        item.web.emplace();
        item.web->url = QUrl("https://cdn.test/old.mp4");
        seam.adapter.scriptDownloadFailure("地址已过期。");
        QVERIFY(seam.service.download(item, {}));
        auto fresh = *item.web;
        fresh.page = QUrl("https://www.youtube.com/episodes/42.html?sig=secret");
        fresh.url = QUrl("https://cdn.test/new.mp4");
        seam.adapter.scriptDownloadFailure({});
        QVERIFY(seam.service.replaceWebSource(dedupeKey(item), fresh));
        const auto sent = *seam.adapter.lastRequestedEntry();
        QCOMPARE(sent.sourceUrl, QUrl("https://www.youtube.com/episodes/42.html"));
        QVERIFY(safeTaskSource(sent).isEmpty());
        QCOMPARE(seam.service.library().entries().first().sourceUrl, QUrl("https://www.youtube.com"));
    }

    void newPlaylistForPausedTaskWaitsForExplicitResume()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        auto item = candidate("stream", {}, "hls-1", QUrl("https://www.youtube.com"));
        item.web.emplace();
        item.web->discovered = false;
        item.web->url = QUrl("https://www.youtube.com/index.m3u8?sig=expired");
        {
            MainSeam first;
            first.service.restoreQueue(path);
            first.adapter.holdDownload(true);
            first.adapter.scriptPauseSupport(true);
            first.service.setAudioFormat(AudioFormat::Ogg);
            QVERIFY(first.service.download(item, {MediaType::Audio}));
            QVERIFY(first.service.pauseDownload(item.platform, item.contentId));
        }
        MainSeam next;
        next.adapter.holdDownload(true);
        QCOMPARE(next.service.restoreQueue(path).size(), 1);
        QVERIFY(!next.service.resumeDownload(item.platform, item.contentId));
        WebMedia fresh;
        fresh.discovered = false;
        fresh.url = QUrl("https://www.youtube.com/index.mp4");
        QVERIFY(!next.service.replaceWebSource(dedupeKey(item), fresh));
        fresh.url = QUrl("https://www.youtube.com/index.m3u8?sig=fresh");
        QVERIFY(next.service.replaceWebSource(dedupeKey(item), fresh));
        next.service.continueRestoredDownloads();
        QCOMPARE(next.adapter.startedDownloads(), 0);
        QVERIFY(next.service.resumeDownload(item.platform, item.contentId));
        QCOMPARE(next.adapter.startedDownloads(), 1);
        const auto sent = *next.adapter.lastRequestedEntry();
        QCOMPARE(sent.web->url, fresh.url);
        QCOMPARE(*sent.requestedAudioFormat, AudioFormat::Ogg);
        QCOMPARE(dedupeKey(sent), dedupeKey(item));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("fresh"));
    }

    void webEpisodeSubmission()
    {
        QTemporaryDir libraryDir, staging;
        FakeBackendAdapter adapter(BackendId::YtDlp, kYouTubeHost, staging.path());
        ApplicationService service{MediaLibrary{libraryDir.path()}};
        service.addAdapter(&adapter);
        auto item = candidate("第 4 集", {}, "web-episode-4");
        item.web.emplace();
        item.web->url = QUrl("https://cdn.test/movie.mp4?sig=old");
        adapter.scriptDownloadFailure("timeout");
        QVERIFY(service.download(item, {}));
        item.web->url = QUrl("https://cdn.test/movie.mp4?sig=new");
        QVERIFY(service.webDownloadConflict(item).contains("失败"));
        QVERIFY(!service.download(item, {}));
    }

    void manualRecoveryCannotDuplicateKnownEpisode()
    {
        MainSeam seam;
        WebMedia media;
        media.page = kYouTubeUrl;
        media.url = QUrl("https://cdn.test/ep4.mp4?sig=first");
        const auto fourth = webMediaEntry(media, {}, 4, "海边", "sea-s1", {});
        QVERIFY(seam.service.download(fourth, {}));
        media.url = QUrl("https://cdn.test/manual.mp4");
        const auto manual = webMediaEntry(media, "手选", 0, {}, {}, {});
        seam.adapter.scriptDownloadFailure("timeout");
        QVERIFY(seam.service.download(manual, {}));
        media.url = QUrl("https://cdn.test/ep4.mp4?sig=second");
        const auto fresh = webMediaEntry(media, {}, 4, "海边", "sea-s1", {});
        QVERIFY(!seam.service.replaceWebSource(dedupeKey(manual), *fresh.web));
        QCOMPARE(seam.service.library().entries().size(), 1);
    }

    void failedEpisodeRecoveryWithoutPublicPage()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        WebMedia media;
        media.page = QUrl("https://www.youtube.com/private/secret?auth=secret");
        media.url = QUrl("https://cdn.test/main.mp4?sig=secret");
        media.cookie = "sid=secret";
        media.audioLanguage = "zh-CN";
        media.tier.quality = QualityTier::Resolution720;
        media.format = {ContainerFormat::Mkv, VideoCodec::H265};
        const auto item = webMediaEntry(media, "重逢", 4, "海边", {}, "ep4");
        {
            MainSeam first;
            first.service.restoreQueue(path);
            first.adapter.scriptDownloadFailure("Authorization: Bearer secret");
            QVERIFY(first.service.download(item, {}));
        }
        MainSeam next;
        const auto tasks = next.service.restoreQueue(path);
        QCOMPARE(tasks.size(), 1);
        const auto &task = tasks.first();
        QVERIFY(task.request.entry.web->page.isEmpty());
        QCOMPARE(task.request.entry.web->episode.number, 4);
        QCOMPARE(task.request.entry.web->episode.show, "海边");
        QVERIFY(!task.failure.contains("secret"));
        next.service.continueRestoredDownloads();
        QCOMPARE(next.adapter.startedDownloads(), 0);
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("secret"));
        file.close();

        media.url = QUrl("https://cdn.test/new.mp4?sig=secret");
        media.audioLanguage.clear();
        media.tier = {};
        media.format = {};
        const auto wrong = webMediaEntry(media, {}, 4, "海边", {}, "another");
        QVERIFY(!next.service.replaceWebSource(dedupeKey(item), *wrong.web));
        QVERIFY(next.service.replaceWebSource(dedupeKey(item), media));
        QCOMPARE(next.adapter.startedDownloads(), 1);
        const auto sent = *next.adapter.lastRequestedEntry();
        QCOMPARE(sent.contentId, item.contentId);
        QCOMPARE(sent.title, item.title);
        QCOMPARE(sent.web->audioLanguage, "zh-CN");
        QCOMPARE(sent.web->tier.quality, QualityTier::Resolution720);
        QCOMPARE(sent.web->format.codec, VideoCodec::H265);
        QCOMPARE(next.service.library().entries().size(), 1);
        const auto stored = next.service.library().entries().first();
        QVERIFY(!stored.web);
        QFile sidecar(sidecarPathFor(stored.libraryPath));
        QVERIFY(sidecar.open(QIODevice::ReadOnly));
        QVERIFY(!sidecar.readAll().contains("secret"));
        QVERIFY(!next.service.replaceWebSource(dedupeKey(item), media));
    }

    void webEpisodeRestart()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        WebMedia media;
        media.page = kYouTubeUrl;
        media.url = QUrl("https://cdn.test/file?signature=secret");
        media.cookie = "sid=secret";
        auto item = webMediaEntry(media, "重逢", 4, "海边", "sea-s1", "ep4");
        auto other = media;
        other.url = QUrl("https://cdn.test/05.mp4?sig=secret");
        const auto fifth = webMediaEntry(other, "归途", 5, "海边", "sea-s1", "ep5");
        {
            MainSeam first;
            first.service.restoreQueue(path);
            first.adapter.holdDownload(true);
            first.adapter.scriptPauseSupport(true);
            QVERIFY(first.service.download(item, {}));
            QVERIFY(first.service.pauseDownload(item.platform, item.contentId));
            QVERIFY(first.service.download(fifth, {}));
            QVERIFY(first.service.pauseDownload(fifth.platform, fifth.contentId));
        }
        MainSeam next;
        const auto tasks = next.service.restoreQueue(path);
        QCOMPARE(tasks.size(), 2);
        QVERIFY(next.service.activeDownloads().value(dedupeKey(fifth)) == ActiveDownload::Paused);
        QVERIFY(!next.service.replaceWebSource(dedupeKey(item), other));
        const auto &restored = tasks.first().request.entry.contentId == item.contentId
            ? tasks.first().request.entry : tasks.last().request.entry;
        QCOMPARE(restored.collection, item.collection);
        QCOMPARE(restored.contentId, item.contentId);
        QCOMPARE(restored.title, item.title);
        QVERIFY(next.service.webDownloadConflict(webMediaEntry(media, "手选", 0, {}, {}, {})).contains("暂停"));
        media.url = QUrl("https://other.test/new.mp4");
        const auto again = webMediaEntry(media, "改名", 4, "海边", "sea-s1", "ep4");
        QVERIFY(next.service.webDownloadConflict(again).contains("暂停"));
        QVERIFY(!next.service.download(again, {}));
        for (const auto &wrong : {webMediaEntry(media, {}, 5, "海边", "sea-s1", "ep5"),
                                  webMediaEntry(media, {}, 4, "海边", "sea-s2", "ep4")})
            QVERIFY(!next.service.replaceWebSource(dedupeKey(item), *wrong.web));
        QSignalSpy updated(&next.service, &ApplicationService::pausedWebSourceUpdated);
        QVERIFY(next.service.replaceWebSource(dedupeKey(item), *again.web));
        QCOMPARE(updated.size(), 1);
        const auto sent = get<DownloadRequest>(updated.first().first()).entry;
        QCOMPARE(sent.title, item.title);
        QCOMPARE(sent.collection, item.collection);
        QCOMPARE(sent.web->url, media.url);
        QCOMPARE(next.service.activeDownloads().value(dedupeKey(item)), ActiveDownload::Paused);
        QVERIFY(next.service.webDownloadConflict(fifth).contains("暂停"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains("secret"));
    }

    void webEpisodeFallbackAfterReplacement()
    {
        QTemporaryDir data;
        const auto path = data.filePath("queue.jsonl");
        WebMedia media;
        media.page = kYouTubeUrl;
        media.url = QUrl("https://cdn.test/old.mp4");
        const auto item = webMediaEntry(media, "重逢", 4, "海边", {}, {});
        media.url = QUrl("https://cdn.test/new.mp4?sig=secret");
        const auto replacement = webMediaEntry(media, "手选", 0, {}, {}, {});
        {
            MainSeam first;
            first.service.restoreQueue(path);
            first.adapter.holdDownload(true);
            first.adapter.scriptPauseSupport(true);
            QVERIFY(first.service.download(item, {}));
            QVERIFY(first.service.pauseDownload(item.platform, item.contentId));
            QVERIFY(first.service.replaceWebSource(dedupeKey(item), media));
        }
        MainSeam next;
        const auto tasks = next.service.restoreQueue(path);
        QCOMPARE(tasks.size(), 1);
        QCOMPARE(tasks.first().request.entry.contentId, item.contentId);
        QVERIFY(tasks.first().request.entry.web->episode.episodeKey.isEmpty());
        QVERIFY(next.service.webDownloadConflict(replacement).contains("暂停"));
        QVERIFY(next.service.replaceWebSource(dedupeKey(item), media));
        QVERIFY(next.service.resumeDownload(item.platform, item.contentId));
        MediaLibrary rebuilt(next.libraryDir.path());
        rebuilt.rebuild();
        QCOMPARE(rebuilt.entries().size(), 1);
        QCOMPARE(rebuilt.entries().first().contentId, item.contentId);
        QVERIFY(!QJsonDocument(rebuilt.exportedEntries()).toJson().contains("secret"));
        ApplicationService reopened{std::move(rebuilt)};
        QVERIFY(reopened.webDownloadConflict(replacement).contains("已入库"));
    }

    void webEpisodeFallback()
    {
        WebMedia media;
        media.page = kYouTubeUrl;
        media.url = QUrl("https://cdn.test/a.mp4");
        const auto manual = webMediaEntry(media, "手选", 0, {}, {}, {});
        const auto unsafe = webMediaEntry(media, "Cookie: secret", 4, "token=secret",
                                          "https://private.test/?sig=secret", "sid=secret");
        QVERIFY(!unsafe.collection);
        QCOMPARE(unsafe.title, "第 4 集");
        QCOMPARE(unsafe.contentId, manual.contentId);
        MainSeam seam;
        QVERIFY(seam.service.download(manual, {}));
        auto known = webMediaEntry(media, {}, 4, "海边", {}, "ep4");
        QVERIFY(seam.service.webDownloadConflict(known).contains("已入库"));
        QVERIFY(!known.collection);
        QCOMPARE(known.title, "海边 第 4 集");
        media.url = QUrl("https://cdn.test/b.mp4");
        QCOMPARE(webMediaEntry(media, {}, 4, "海边", {}, "ep4").contentId, known.contentId);
        QVERIFY(webMediaEntry(media, {}, 4, "海边", {}, {}).contentId != manual.contentId);
    }

    void webEpisodeArchive()
    {
        WebMedia media;
        media.page = kYouTubeUrl;
        media.url = QUrl("https://cdn.test/movie.mp4?sig=secret");
        auto item = webMediaEntry(media, "重逢", 4, "海边", "show1-s1", {});
        QVERIFY(item.collection);
        QCOMPARE(item.collection->index.value(), 4);
        const auto original = item;
        media.url = QUrl("https://cdn.test/hd.mp4?sig=new");
        media.audioLanguage = "zh";
        media.tier.quality = QualityTier::Resolution720;
        auto other = webMediaEntry(media, "改名", 4, "海边", "show1-s1", {});
        QCOMPARE(dedupeKey(other), dedupeKey(item));
        QCOMPARE(webMediaEntry(media, "新版", 4, "海边", "show1-s1", "ep4").contentId, item.contentId);
        for (const QString season : {"show1-s2", "show2-s1"}) {
            other = webMediaEntry(media, "重逢", 4, "海边", season, {});
            QVERIFY(other.contentId != item.contentId);
            QVERIFY(other.collection->id != item.collection->id);
        }
        media.page = QUrl("https://other.test/watch");
        QVERIFY(dedupeKey(webMediaEntry(media, "重逢", 4, "海边", "show1-s1", {})) != dedupeKey(item));
        QTemporaryDir libraryDir, staging;
        FakeBackendAdapter adapter(BackendId::YtDlp, kYouTubeHost, staging.path());
        MediaLibrary library(libraryDir.path());
        QVERIFY(library.setNamingPattern("{index} - {title}"));
        library.setDirectoryRule(DirectoryRule::Collection);
        ApplicationService service{std::move(library)};
        service.addAdapter(&adapter);
        adapter.holdDownload(true);
        QVERIFY(service.download(item, {}));
        QVERIFY(service.webDownloadConflict(item).contains("进行中"));
        QVERIFY(service.webDownloadConflict(webMediaEntry(media, {}, 0, {}, {}, {})).isEmpty());
        QVERIFY(service.webDownloadConflict(webMediaEntry(*item.web, {}, 0, {}, {}, {})).contains("进行中"));
        adapter.completeNextDownload();
        QVERIFY(service.webDownloadConflict(item).contains("已入库"));
        MediaLibrary rebuilt(libraryDir.path());
        rebuilt.rebuild();
        QCOMPARE(rebuilt.entries().size(), 1);
        const auto &stored = rebuilt.entries().first();
        QCOMPARE(stored.collection, original.collection);
        QCOMPARE(stored.contentId, original.contentId);
        QVERIFY(stored.libraryPath.contains("/海边/4 - 重逢."));
        QVERIFY(!QJsonDocument(rebuilt.exportedEntries()).toJson().contains("secret"));
        ApplicationService reopened{std::move(rebuilt)};
        QVERIFY(reopened.webDownloadConflict(webMediaEntry(*item.web, {}, 0, {}, {}, {})).contains("已入库"));
    }

    void webMediaKeepsSnapshotAndDropsSessionOnIngest()
    {
        QTemporaryDir libraryDir, staging;
        FakeBackendAdapter adapter(BackendId::YtDlp, kYouTubeHost, staging.path());
        ApplicationService service{MediaLibrary{libraryDir.path()}};
        service.addAdapter(&adapter);
        MediaEntry item = candidate();
        WebMedia media;
        media.url = QUrl(QStringLiteral("https://cdn.test/private.m3u8?token=secret"));
        media.cookie = QStringLiteral("session=secret");
        media.tier.quality = QualityTier::Resolution720;
        media.format = {ContainerFormat::Mkv, VideoCodec::H265};
        item.web = media;
        adapter.scriptDownloadFailure("timeout");
        const auto accepted = service.downloadBatch({{item}}, {}, {ContainerFormat::Mp4});
        QCOMPARE(accepted.size(), 1);
        adapter.scriptDownloadFailure({});
        adapter.holdDownload(true);
        const auto retry = service.downloadBatch(accepted, {MediaType::Audio});
        QCOMPARE(retry.size(), 1);
        QCOMPARE(retry.first().options->format.container, ContainerFormat::Mkv);
        QCOMPARE(adapter.lastRequestedTier()->mediaType, MediaType::Video);
        QVERIFY(!service.download(item, TierSelection{}));
        QCOMPARE(adapter.lastRequestedTier()->quality, QualityTier::Resolution720);
        QCOMPARE(adapter.lastRequestedEntry()->web->url, media.url);
        adapter.completeNextDownload();
        QCOMPARE(service.library().entries().size(), 1);
        const auto stored = service.library().entries().first();
        QVERIFY(!stored.web);
        QCOMPARE(stored.sourceUrl, kYouTubeUrl);
        QFile sidecar(sidecarPathFor(stored.libraryPath));
        QVERIFY(sidecar.open(QIODevice::ReadOnly));
        QVERIFY(!sidecar.readAll().contains("secret"));
        QVERIFY(!service.download(item, TierSelection{}));
    }

    void resolvedEntryIsIngestedIntoLibraryWithProvenance();
    void urlNoAdapterAcceptsIsRejected();
    void ingestedFileFollowsUnifiedNamingTemplate();
    void missingAuthorOmitsTheWholeSegment();
    void charactersWindowsRejectsAreSanitized();
    void longFieldsAreTruncatedWithinTheBaseNameBudget();
    void secondVersionOfSameContentGetsItsOwnName();
    void customTemplateWithoutIdNumbersCollidingVideos();
    void customTemplateCollisionChecksAllFourLandingPoints();
    void invalidNamingPatternIsRejectedAndKeepsDefault();
    void duplicateAttemptsAreRejectedUntilCompletion();
    void synchronousFailuresDrainInOrder();
    void sidecarSitsBesideMediaFileWithSameStem();
    void sidecarOmitsFieldsTheBackendDidNotReport();
    void resolvingStateSpansTheRequest();
    void appendWhileResolvingSubmitsOnlyReadyItems();
    void appendAfterPartialSingleSourceSubmissionKeepsOnlyPendingEntries();
    void retryOnlyFailedSourceKeepsOrderAndRejectsStaleResults();
    void clearRejectsOldCallbacksEvenAfterRepastingTheSameUrl();
    void mixedPastePreviewsEachSourceOnceBeforeConfirmation();
    void previewKeepsBusyAndRejectedTasks();
    void groupedConfirmationUsesPresetOrManualChoice();
    void groupedDirectTaskNeverOffersDtkForUrlHash();
    void downloadProgressReachesTheMainSeam();
    void tierSelectionIsHandedToTheAdapter();
    void staleResolutionDoesNotReplaceCurrentEntries();
    void libraryIsRebuiltFromTheDirectoryAlone();
    void mediaFileWithoutSidecarIsNotIndexed();
    void sidecarWhoseMediaFileIsGoneIsNotIndexed();
    void rebuiltEntriesComeMostRecentlyIngestedFirst();
    void removingAnEntryDeletesMediaFileAndSidecar();
    void removingOneVersionKeepsTheOther();
    void subtitleAttachmentsIngestBesideMediaWithSameStem();
    void subtitleLanguageFromFileNameMatrix();
    void subtitleSelectionIntersectsPerEntryCandidates();
    void subtitleLanguagesSurviveARebuild();
    void removingAnEntryDeletesItsSubtitlesToo();

    // v0.6 票 01：库目录递归重建与子目录兼容。
    void rebuildRecursesIntoSubdirectories();
    void rebuildSortsSubdirectoryEntriesGloballyBySidecarTime();
    void rebuildDoesNotFollowDirectorySymlinks();
    void rebuildDoesNotFollowFileSymlinks();
    void removingASubdirectoryEntryDeletesAllCompanions();
    void subdirectoryEntriesExportAndDedupeLikeFlatOnes();
    void flatRebuildOrderMatchesTheOldTimeSort();
    void subdirectorySidecarsKeepTheSkipRules();
    void sameNameSameTimeEntriesInDifferentDirectoriesSortByPath();

    // v0.6 票 04：分目录规则与入库落点。
    void directoryRuleNoneKeepsFlatLanding();
    void directoryRuleAuthorLandsInAuthorSubdirectory();
    void directoryRuleCollectionLandsInCollectionSubdirectory();
    void directoryRulePlatformLandsInPlatformSubdirectory();
    void directoryRuleYearLandsInYearSubdirectory();
    void missingDirectoryFieldFallsBackToLibraryRoot();
    void illegalDirectorySegmentIsSanitized();
    void overlongDirectorySegmentIsTruncated();
    void subdirectoryMkpathFailureFailsIngest();
    void sameAuthorSameTitleCollideInAuthorSubdirectory();
    void interruptedIngestRecoversOriginalLandingAfterSettingsChange();
    void changedLibraryDirectoryDoesNotGuessNewLanding();
    void wholePathOverBudgetCutsTitleSegment();
    void subdirectoryIngestPromotesCoverAndCopiesSubtitle();
    void removingSubdirectoryEntryDeletesAllCompanions();
    void subdirectoryFirstFrameFallbackLandsBesideMedia();

    // 票 05：合集信息进 sidecar（「播放列表」「频道」两个分类 tab 的数据源）。
    void collectionInformationIsWrittenToTheSidecar();
    void rebuiltEntryCarriesItsCollection();
    void oldSidecarWithoutCollectionIdStillIndexes();
    void unreadableCollectionIdOrIndexDropsOnlyThatKey();
    void fractionalCollectionIndexReadsAsUnreported();
    void unknownCollectionKindDropsOnlyThatField();
    void zeroFpsInSidecarReadsAsUnreported();

    // 票 04：路由、抖音默认、回退与出处。
    void douyinLinkIsRoutedToTheSpecializedBackendByDefault();
    void platformNotInTheRouteTableGoesToTheGenericBackend();
    void downloadFailureOnSpecializedBackendFallsBackToGeneric();
    void resolveFailureFallsBackWithoutChangingTheDownloadRoute();

    // 票 17 的直投：抖音链接跳过解析、不跑自动回退、一次 run 的产物逐条入库。
    void douyinLinkIsDirectInjectedWithoutAnyResolveRequest();
    void douyinRouteTableOverrideBringsTheMetadataResolveBack();
    void douyinFailureDoesNotFallBackToTheGenericBackend();
    void douyinOverriddenToGenericStillReachesTheGenericBackend();
    void everyProductBecomesALibraryRowAndTheCarrierRowDisappears();
    void aRunWhoseProductsCannotIngestKeepsTheCarrierRow();
    void carrierRetiresAfterNewResolve();
    void failedSidecarCommitKeepsMedia();
    void reportsPartialIngest();
    void anEmptyRunTheBackendDoesNotCallAFailureSaysSoInstead();

    void failureAfterFallbackIsReportedWithTheLastReason();
    void routeDefaultChangeAppliesToTheNextPaste();
    void routeDefaultForAnUnknownPlatformIsRejected();
    void perEntryBackendOverrideIsUsed();
    void overrideCanPickTheSpecializedBackendBack();

    // 票 06：档位可用性随路由到的后端动态变化。
    void everyTierIsAvailableWhileThereIsNoRouteContext();
    void douyinRouteDisablesTheTiersItsBackendCannotHonour();
    void routeDefaultChangeBringsTheDisabledTierBack();
    void oneBackendInTheBatchThatCannotHonourATierDisablesIt();

    // 票 08：微信代理的产物入库。临时目录当临时区，不起代理进程。
    void weChatProductIsIngestedFromTheStagingDirectory();
    void weChatEntrySurvivesALibraryRebuild();

    // 票 05：批量与去重。
    void entriesAlreadyInTheLibraryAreReportedProcessed();
    void secondVersionOfTheSameContentIsStillProcessed();
    void downloadBatchIngestsEveryEntryWithItsOwnSidecar();
    void batchDownloadsRunThroughABoundedQueue();
    void batchInProgressStillIngestsAfterANewResolve();
    void downloadBatchSkipsEntriesNoAdapterAccepts();
    void rerunningTheSameCollectionIngestsNothingNew();
    // 票 08 交接的决定：哈希命中跳过入库（原 identicalBytesFromTheProxyBecomeTwoEntries）。
    void identicalBytesFromTheProxyAreNotIngestedTwice();
    void differentBytesFromTheProxyBecomeASecondEntry();
    void proxyArtifactIsIngestedAgainAfterTheLibraryEntryIsRemoved();

    // 票 16 / v0.3 票 03：Smart Mode 直下（ADR-0009 修订）。判定是 core 侧纯函数，直接单测；
    // 自动入队走 downloadBatch 同一条路，所以「开关开/关 → 在不在队列里」在主接缝上验
    //（AppSession 不进无 GUI 测试，见票 16 的 G1：判定抽成纯函数，主接缝直接测它）。
    void smartModeRequestsTakesEveryUnprocessedEntry();
    void smartModeOnQueuesTheSingleVideo();
    void smartModeOffLeavesTheSingleVideoPending();
    void smartModeOnQueuesTheWholeCollection();
    void smartModeSkipsProcessedEntries();
    void smartModeDownloadedDouyinSingleVideoRoutesToTheSpecializedBackend();

    // 票 18：解析结果的住所判定。开窗与否是 core 侧纯函数（AppSession 不进无 GUI 测试，
    // 与票 16 的 G1 同一个分工）；直投在解析开始之前就要认得出来——窗口在解析一开始就开，
    // 等结果到达再决定就晚了。载体行的 urlOnly 标记由服务层按承担解析的那个适配器打。
    void resolveOpensWindowOnlyForPickableResults();
    void directInjectionIsKnownBeforeTheResolveStarts();
    void carrierEntriesAreMarkedUrlOnly();

    // 票 20：首帧兜底缩略图（ADR-0012）。存储契约走无 GUI 测试：同主名 jpg 的发现、
    // sidecar 零改动、删除三件一起删；抽帧判定与命令构造是纯函数。
    // 抽帧进程与队列接线由真窗口验收兜（票面分工）。
    void rebuildDiscoversSameStemFirstFrameJpeg();
    void firstFrameJpegLeavesSidecarBytesUntouched();
    void removingAnEntryDeletesTheFirstFrameJpegToo();
    void undeletableJpegDoesNotFailTheRemoval();
    void lockedMediaFileKeepsTheFirstFrameJpegToo();
    void setLocalThumbnailPathUpdatesOnlyTheIndexedEntry();
    void firstFrameIsForIngestedVideoMissingLocalThumbnail();
    void ffmpegCommandGrabsFrameZeroScaledTo320();
    void ingestWithoutFfmpegRegistersTheEntryWithoutAThumbnail();

    // 票 21：解析时下载封面（ADR-0013）。抓取接缝注假件不联网；转正、覆盖、判据翻转、
    // 显示本地优先走无 GUI 测试。抓取队列与真窗口接线由真窗口验收兜（票面分工）。
    void resolveFetchesCoverIntoStagingForResolvedRow();
    void resolveDoesNotFetchWhenNoRemoteCover();
    void ingestPromotesStagedCoverToLibraryJpeg();
    void ingestWithoutStagedCoverQueuesFirstFrameEvenWithRemote();
    void reResolveUpgradesExistingLibraryCover();
    void coverPromotionLeavesSidecarBytesUntouched();
    void firstFrameCriterionNowIgnoresRemoteThumbnail();

    // 票 22：下载后转码/转封装（ADR-0014）。入库接缝注假转换器：转换收尾才入库、
    // 失败保留原文件、音频与保持原样跳过、收下时快照、载体行等转换收尾才退役。
    // 真 ffmpeg 的转换闭环由真窗口验收兜（票面分工，照票 20/21）。
    void keepFormatIngestsWithoutConversion();
    void videoConversionDefersIngestUntilFinished();
    void conversionFailureIngestsOriginalWithNotice();
    void audioEntrySkipsConversion();
    void missingFfmpegIngestsOriginalWithNotice();
    void embedSwitchRidesSubtitlesThroughTheConversionQueue();
    void embedOffLeavesSubtitlesExternalOnly();
    void embedSkipsContainersThatCannotTakeSrt();
    void embedFailureKeepsExternalSubtitlesWithNotice();
    void embedRidesTheSameJobAsFormatConversion();
    void audioEntryNeverEmbedsSubtitles();
    void embedWithoutFfmpegKeepsExternalWithNotice();
    void formatIsSnapshottedAtAcceptance();
    void carrierRowRetiresOnlyAfterConversion();
    void wechatArtifactConvertsBeforeIngest();
    void ffmpegLossCompletesPendingAsFailure();
    void ffmpegLossNoticeSurvivesSynchronousCancel();
    void carrierRowMirrorsConversionStates();
    void conversionProgressIsForwarded();

    // v0.3 票 06：音频输出格式（MP3/M4A/OGG）。派发承诺驱动音频转换，视频路不动。
    void audioFormatPromiseEntersConversionQueue();
    void audioKeepPromiseSkipsVideoFormat();
    void audioTierVideoEntryUsesAudioFormat();
    void audioConversionSuccessIngestsConverted();
    void audioConversionFailureIngestsOriginalWithNotice();
    void missingFfmpegAudioIngestsOriginalWithNotice();
    void wechatAudioUsesGlobalAudioFormat();
    void mixedBatchDispatchesAudioAndVideoFormats();
    void audioFormatPromiseBeatsGlobalOnRetry();

    // 票 23：dtk 作为可选抖音后端（ADR-0015）。真 DtkAdapter 指 loopback 假服务，
    // 验路由分岔（dtk 真解析 / douyin-downloader 直投零回归）、同键吸收、逐条下载不连坐、
    // 不自动回退、档位全灰。真网络闭环由真窗口验收兜（票面分工）。
    void dtkRouteResolvesRealMetadataNotCarrier();
    void douyinRouteStillDirectInjectsWithDtkRegistered();
    void dtkIsADouyinRouteCandidate();
    void dtkDownloadIngestsWithDtkProvenance();
    void dtkAndDouyinDownloaderShareTheDedupKey();
    void dtkDownloadFailureDoesNotFallBack();
    void dtkRouteGraysAllQualityTiers();
    void dtkPerEntryDownloadFailureIsIsolated();
    // v0.3 票 03：Smart Mode 的合集直下覆盖 dtk 主页批——「零回归」指路由分岔不变，
    // 解析之后的自动入队统一受开关管辖（dtk 单条早已如此，ADR-0015）。
    void smartModeOnQueuesTheDtkHomepageBatch();

    // v0.3 票 07：导出/导入下载列表（JSON）。导出聚合 sidecar 形状、导入按去重键吸收，
    // 坏条跳过好条照收、整文件坏才整败。注入主列表待下载行由界面层做（真窗口验收兜）。
    void exportWritesVersionedEnvelopeOfSidecarShapes();
    void exportEmptyLibraryWritesEmptyEntries();
    void exportToUnwritablePathFails();
    void importRoundTripsExportedEntriesAsPendingRows();
    void importAbsorbsKeysAlreadyInLibrary();
    void importSkipsBadEntriesButKeepsGoodOnes();
    void importWholeFileBadFailsMatrix();
    void importEmptyEntriesSucceedsWithZeroCounts();
    void importDedupesSameKeyWithinFile();
    void importWeChatHashKeyEntryHasEmptyRoutes();
    void importCreatesNoLibraryRecordsAndTriggersNoDownload();

    // v0.3 票 08：并发上限进配置（原硬编码 3）。1–8 默认 3，调大即泵队列多起、
    // 调小不取消在飞自然跑完落到新上限（定案 3）。
    void concurrentLimitIsConfigurableDownToOne();
    void raisingTheLimitPumpsQueuedDownloadsImmediately();
    void loweringTheLimitLetsInFlightDownloadsFinish();
    void concurrentLimitIsClampedToTheSupportedRange();
    // v0.3 票 09：行内暂停/恢复/取消（只 yt-dlp 路，杀+重启机制）。
    void pauseFreesTheSlotAndParksTheAttempt();
    void resumeRequeuesBehindTheConcurrencyCapWithCommitments();
    void resumedDownloadIngestsNormally();
    void cancelRunningKillsDiscardsAndFreesTheSlot();
    void cancelPausedDiscardsFilesWithoutAProcess();
    void pauseAndCancelAreRejectedOnUnsupportedBackends();
    void pauseResumeCancelRejectUnknownKeys();
    void queuedDownloadsCanBeManagedWithoutBackendSupport();
    void movingWaitingTasksChangesDispatchOrder();
    void pausedAttemptSurvivesANewResolveBatch();
};

void TstApplicationService::startupSkipsPausedFailedAndDiscardedTasks()
{
    QTemporaryDir data;
    const auto path = data.filePath("queue.jsonl");
    auto item = [](const QString &id) {
        return candidate(id, {}, id, QUrl("https://www.youtube.com/watch?v=" + id));
    };
    {
        MainSeam first;
        first.service.restoreQueue(path);
        first.adapter.scriptDownloadFailure("需要登录。");
        auto accepted = first.service.downloadBatch({item("failed"), item("removed")}, {});
        first.service.downloadBatch({accepted.first()}, {});
        first.service.forgetFailedTasks({item("removed")});
        first.adapter.scriptDownloadFailure({});
        first.adapter.holdDownload(true);
        first.adapter.scriptResolution({item("preview")});
        first.service.resolveUrl(kYouTubeUrl);
        first.service.setMaxConcurrentDownloads(1);
        first.service.setAudioFormat(AudioFormat::Ogg);
        first.service.downloadBatch({item("a"), item("paused"), item("b"), item("cancelled")},
                                    {MediaType::Audio});
        QVERIFY(first.service.pauseDownload(kPlatform, "paused"));
        QVERIFY(first.service.cancelDownload(kPlatform, "cancelled"));
        const auto summary = first.service.queueSummary();
        QCOMPARE(summary.running, 1);
        QCOMPARE(summary.waiting, 1);
        QCOMPARE(summary.paused, 1);
        QCOMPARE(summary.failed, 1);
        QCOMPARE(summary.awaitingConsent, 0);
        QVERIFY(first.service.saveAndShutdown());
    }
    MainSeam next;
    next.adapter.holdDownload(true);
    next.adapter.scriptPauseSupport(true);
    next.service.setMaxConcurrentDownloads(2);
    const auto tasks = next.service.restoreQueue(path);
    QCOMPARE(tasks.size(), 4);
    QCOMPARE(next.service.queueSummary().awaitingConsent, 2);
    next.service.continueRestoredDownloads();
    next.service.continueRestoredDownloads();
    QCOMPARE(next.service.queueSummary().awaitingConsent, 0);
    QCOMPARE(next.adapter.startedDownloads(), 2);
    QCOMPARE(next.adapter.lastRequestedEntry()->contentId, "b");
    QCOMPARE(*next.adapter.lastRequestedEntry()->requestedAudioFormat, AudioFormat::Ogg);
    QCOMPARE(next.service.activeDownloads().value(dedupeKey(item("paused"))), ActiveDownload::Paused);
    QVERIFY(next.service.cancelDownload(kPlatform, "a"));
    QVERIFY(next.service.cancelDownload(kPlatform, "b"));
    MainSeam last;
    const auto remaining = last.service.restoreQueue(path);
    QCOMPARE(remaining.size(), 2);
    QCOMPARE(last.service.queueSummary().running + last.service.queueSummary().waiting, 0);
    QCOMPARE(last.service.queueSummary().awaitingConsent, 0);
    QCOMPARE(remaining.last().state, QueueState::Failed);
    QCOMPARE(remaining.last().request.options->retries, 1);
    last.service.continueRestoredDownloads();
    QCOMPARE(last.adapter.startedDownloads(), 0);
    QVERIFY(last.service.resumeDownload(kPlatform, "paused"));
    QCOMPARE(last.adapter.startedDownloads(), 1);
    last.service.forgetFailedTasks({item("failed")});
    MainSeam empty;
    QVERIFY(empty.service.restoreQueue(path).isEmpty());
}

void TstApplicationService::unverifiedSourceKeepsUserIntentWithoutSavingUnrelatedIdentifiers()
{
    QTemporaryDir data;
    const auto path = data.filePath("queue.jsonl");
    const auto library = data.filePath("library");
    auto item = [](const QString &id) {
        auto entry = candidate(id, {}, id, QUrl("https://example.test/video/private123?id=opaque"));
        entry.platform = "generic";
        return entry;
    };
    {
        FakeBackendAdapter adapter(BackendId::YtDlp, "example.test", data.path());
        ApplicationService first{MediaLibrary{library}};
        first.addAdapter(&adapter);
        first.restoreQueue(path);
        adapter.scriptDownloadFailure("网络超时。Cookie: private123");
        QVERIFY(first.download(item("failed"), {}));
        adapter.scriptDownloadFailure({});
        adapter.holdDownload(true);
        first.setMaxConcurrentDownloads(1);
        first.downloadBatch({item("running"), item("第 1 集")}, {});
        QVERIFY(first.pauseDownload("generic", "第 1 集"));
        auto unusual = item("file (2)+1");
        unusual.title = "特殊标识";
        QVERIFY(first.download(unusual, {}));
    }
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const auto bytes = file.readAll();
    QVERIFY(!bytes.contains("private123"));
    QVERIFY(!bytes.contains("opaque"));
    FakeBackendAdapter adapter(BackendId::YtDlp, "example.test", data.path());
    ApplicationService next{MediaLibrary{library}};
    next.addAdapter(&adapter);
    const auto tasks = next.restoreQueue(path);
    QCOMPARE(tasks.size(), 4);
    QCOMPARE(tasks.at(1).request.entry.title, "特殊标识");
    QVERIFY(tasks.at(1).request.entry.sourceUrl.isEmpty());
    QCOMPARE(tasks.at(2).request.entry.contentId, "第 1 集");
    QCOMPARE(tasks.at(2).state, QueueState::Paused);
    QVERIFY(tasks.last().failure.contains("网络超时"));
    next.continueRestoredDownloads();
    QVERIFY(!next.resumeDownload("generic", "第 1 集"));
    QCOMPARE(adapter.startedDownloads(), 0);
    QVERIFY(next.cancelDownload("generic", "第 1 集"));
}

void TstApplicationService::storedQueueRejectsSecretsAndRequiresANewSource()
{
    QTemporaryDir data;
    const QString path = data.filePath("queue.jsonl");
    MainSeam first;
    first.service.restoreQueue(path);
    auto item = candidate("作品。X-Custom-Header: private123", "Cookie: private123");
    item.thumbnailUrl = QUrl("https://img.test/poster.jpg?sign=private123");
    item.localThumbnailPath = "private123.jpg";
    item.requestedSubtitles = {"en", "Cookie: private123"};
    first.adapter.scriptDownloadFailure("网络超时。X-Session: private123");
    QVERIFY(first.service.download(item, {}));
    first.adapter.scriptDownloadFailure({});
    first.adapter.holdDownload(true);
    auto signedItem = candidate("签名来源", {}, "signed",
        QUrl("https://www.youtube.com/watch?v=signed&signature=private123"));
    QVERIFY(first.service.download(signedItem, {}));
    auto web = candidate("嗅探", {}, "web");
    web.web.emplace();
    web.web->cookie = "session=private123";
    web.web->userAgent = "private123";
    web.web->url = QUrl("https://cdn.test/file?token=private123");
    QVERIFY(first.service.download(web, {}));
    QFile disk(path);
    QVERIFY(disk.open(QIODevice::ReadOnly));
    QVERIFY(!disk.readAll().contains("private123"));
    MainSeam next;
    const auto tasks = next.service.restoreQueue(path);
    QCOMPARE(tasks.size(), 3);
    next.service.continueRestoredDownloads();
    QCOMPARE(next.adapter.startedDownloads(), 0);
    for (const auto &task : tasks) {
        QCOMPARE(task.state, QueueState::Failed);
        if (task.request.entry.contentId == "web") {
            QVERIFY(task.request.entry.web && task.request.entry.missingSource());
            QVERIFY(task.request.entry.web->cookie.isEmpty());
            QVERIFY(task.request.entry.web->userAgent.isEmpty());
            QVERIFY(next.service.downloadBatch({task.request}, {}).isEmpty());
        } else if (task.request.entry.contentId == "signed") {
            QVERIFY(task.request.entry.sourceUrl.isEmpty());
            QVERIFY(next.service.downloadBatch({task.request}, {}).isEmpty());
        } else {
            QVERIFY(task.failure.contains("网络超时"));
            QCOMPARE(task.request.entry.requestedSubtitles, QStringList{"en"});
            QCOMPARE(task.request.entry.sourceUrl, kYouTubeUrl);
            QVERIFY(task.request.entry.thumbnailUrl.isEmpty());
        }
    }
}

void TstApplicationService::damagedQueuePreservesOriginalAndRecoversOnlyIntactRecords()
{
    QTemporaryDir data;
    const QString path = data.filePath("queue.jsonl");
    const QString library = data.filePath("library");
    FakeBackendAdapter yt(BackendId::YtDlp, kYouTubeHost, data.path());
    {
        ApplicationService old{MediaLibrary{library}};
        old.addAdapter(&yt);
        QVERIFY(ingestThroughService(old, yt, candidate()).has_value());
    }
    {
        ApplicationService first{MediaLibrary{library}};
        first.addAdapter(&yt);
        QVERIFY(first.restoreQueue(path).isEmpty());
        QCOMPARE(first.library().entries().size(), 1);
        yt.holdDownload(true);
        for (const QString &id : QStringList{"first", "second", "third"}) {
            QVERIFY(first.download(candidate(id, {}, id, QUrl("https://www.youtube.com/watch?v=" + id)), {}));
        }
    }
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    auto lines = file.readAll().split('\n');
    file.close();
    QCOMPARE(lines.size(), 4);
    lines[1].replace("watch?v=second", "watch?v=other");
    const auto damaged = lines[0] + "\n{bad\n" + lines[1] + "\n" + lines[2] + "\n" + lines[0] + "\n{";
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(damaged), damaged.size());
    file.close();
    ApplicationService next{MediaLibrary{library}};
    next.addAdapter(&yt);
    const auto restored = next.restoreQueue(path);
    QCOMPARE(next.library().entries().size(), 1);
    QCOMPARE(restored.size(), 2);
    QCOMPARE(restored.first().request.entry.contentId, "first");
    QCOMPARE(restored.last().request.entry.contentId, "third");
    QVERIFY(next.cancelDownload(kPlatform, "first"));
    const auto backups = QDir(data.path()).entryList({"queue.jsonl.corrupt-*"}, QDir::Files);
    QCOMPARE(backups.size(), 1);
    QFile backup(data.filePath(backups.first()));
    QVERIFY(backup.open(QIODevice::ReadOnly));
    QCOMPARE(backup.readAll(), damaged);
    ApplicationService last{MediaLibrary{library}};
    last.addAdapter(&yt);
    QCOMPARE(last.restoreQueue(path).size(), 1);
}

// 队列行的合集 ID 与序号（v0.6 票 02）跨重启不丢：任务恢复后入库，sidecar 才有得写。
// 老队列行（只有 kind/title）照常恢复，新键留空——与老 sidecar 同一条兼容政策。
void TstApplicationService::restoredQueueKeepsCollectionIdAndIndex()
{
    QTemporaryDir data;
    const QString path = data.filePath("queue.jsonl");
    const QString library = data.filePath("library");
    FakeBackendAdapter yt(BackendId::YtDlp, kYouTubeHost, data.path());
    {
        ApplicationService first{MediaLibrary{library}};
        first.addAdapter(&yt);
        first.restoreQueue(path);
        yt.holdDownload(true);
        QVERIFY(first.download(collectionCandidate(CollectionKind::Playlist,
                                                   QStringLiteral("排队播放列表"),
                                                   kContentId,
                                                   QStringLiteral("PLqueue1"),
                                                   9),
                               {}));
        QVERIFY(first.download(collectionCandidate(CollectionKind::Channel,
                                                   QStringLiteral("老频道"),
                                                   QStringLiteral("oldChannelEntry")),
                               {}));
    }
    {
        ApplicationService next{MediaLibrary{library}};
        next.addAdapter(&yt);
        const auto restored = next.restoreQueue(path);
        QCOMPARE(restored.size(), qsizetype{2});

        const MediaEntry &withId = restored.at(0).request.entry;
        QVERIFY(withId.collection.has_value());
        QCOMPARE(withId.collection->title, QStringLiteral("排队播放列表"));
        QCOMPARE(withId.collection->id, std::optional{QStringLiteral("PLqueue1")});
        QCOMPARE(withId.collection->index, std::optional{9});

        const MediaEntry &old = restored.at(1).request.entry;
        QVERIFY(old.collection.has_value());
        QVERIFY(old.collection->kind == CollectionKind::Channel);
        QCOMPARE(old.collection->title, QStringLiteral("老频道"));
        QVERIFY(!old.collection->id.has_value());
        QVERIFY(!old.collection->index.has_value());
    }
}

void TstApplicationService::failedFinalSaveDoesNotNotifyADestroyingWindow()
{
    QTemporaryDir data;
    const auto path = data.filePath("queue.jsonl");
    auto seam = std::make_unique<MainSeam>();
    QSignalSpy warnings(&seam->service, &ApplicationService::queueWarning);
    seam->service.restoreQueue(path);
    QVERIFY(QDir().mkdir(path));
    seam->adapter.holdDownload(true);
    QVERIFY(seam->service.download(candidate(), {}));
    QVERIFY(!warnings.isEmpty());
    warnings.clear();
    emit seam->adapter.downloadProgressed({kPlatform, kContentId, 1, 10});
    seam.reset();
    QVERIFY(warnings.isEmpty());
}

void TstApplicationService::progressIsSavedBeforeShutdownAndIngestFailureSurvives()
{
    QTemporaryDir data;
    const auto path = data.filePath("queue.jsonl");
    MainSeam first;
    first.service.restoreQueue(path);
    first.adapter.holdDownload(true);
    QVERIFY(first.service.download(candidate(), {}));
    emit first.adapter.downloadProgressed({kPlatform, kContentId, 10, 100});
    emit first.adapter.downloadProgressed({kPlatform, kContentId, 70, 100});
    const auto savedBytes = [&] {
        MainSeam restart;
        const auto tasks = restart.service.restoreQueue(path);
        return tasks.isEmpty() ? -1LL : tasks.first().downloadedBytes;
    };
    QTRY_COMPARE_WITH_TIMEOUT(savedBytes(), 70, 5000);
    QSignalSpy failed(&first.service, &ApplicationService::downloadFailed);
    emit first.adapter.downloadCompleted({kPlatform, kContentId,
        {{candidate(), data.filePath("missing.mp4")}}, {BackendId::YtDlp}});
    QCOMPARE(failed.size(), 1);
    MainSeam next;
    const auto tasks = next.service.restoreQueue(path);
    QCOMPARE(tasks.size(), 1);
    QVERIFY(tasks.first().failure.contains("入库"));
    next.service.continueRestoredDownloads();
    QCOMPARE(next.adapter.startedDownloads(), 0);
}

void TstApplicationService::interruptedQueueWaitsForConsentAndKeepsDispatchOrder()
{
    QTemporaryDir data;
    const QString path = data.filePath("queue.jsonl");
    auto video = candidate();
    video.requestedSubtitles = {"zh.*", "en"};
    video.pinTierFormats = true;
    const TierSelection tier{MediaType::Video, QualityTier::Resolution720};
    const FormatSelection format{ContainerFormat::Mkv, VideoCodec::H265};
    const auto second = candidate("第二条", {}, "b", QUrl("https://www.youtube.com/watch?v=b"));
    const auto third = candidate("第三条", {}, "c", QUrl("https://www.youtube.com/watch?v=c"));
    QDateTime created;
    {
        MainSeam first;
        first.service.restoreQueue(path);
        first.adapter.holdDownload(true);
        first.service.setMaxConcurrentDownloads(1);
        first.service.setEmbedSubtitles(true);
        auto tasks = first.service.downloadBatch(requestsFor({video, second, third}), tier, format);
        QCOMPARE(tasks.size(), 3);
        created = tasks.first().options->created;
        first.service.moveQueued(dedupeKey(third), "first");
        emit first.adapter.downloadProgressed({kPlatform, kContentId, 42, 100, 5., 12});
        QVERIFY(QFileInfo::exists(path));
    }
    MainSeam next;
    next.adapter.holdDownload(true);
    const auto tasks = next.service.restoreQueue(path);
    QCOMPARE(tasks.size(), 3);
    QCOMPARE(tasks.first().downloadedBytes, 42);
    QCOMPARE(tasks.first().totalBytes.value_or(0), 100);
    const auto options = *tasks.first().request.options;
    QCOMPARE(options.created, created);
    QCOMPARE(options.format, format);
    QVERIFY(options.embedSubtitles);
    QCOMPARE(options.retries, 0);
    next.service.setMaxConcurrentDownloads(1);
    QCOMPARE(next.adapter.startedDownloads(), 0);
    QCOMPARE(next.service.activeDownloads().size(), 3);
    next.service.continueRestoredDownloads();
    QCOMPARE(next.adapter.startedDownloads(), 1);
    QCOMPARE(next.adapter.lastRequestedEntry()->contentId, kContentId);
    QCOMPARE(next.adapter.lastRequestedEntry()->requestedSubtitles, video.requestedSubtitles);
    QVERIFY(!next.adapter.lastRequestedEntry()->pinTierFormats);
    QCOMPARE(*next.adapter.lastRequestedTier(), tier);
    next.adapter.completeNextDownload();
    QCOMPARE(next.adapter.lastRequestedEntry()->contentId, "c");
    next.adapter.completeNextDownload();
    QCOMPARE(next.adapter.lastRequestedEntry()->contentId, "b");
    next.adapter.completeNextDownload();
    MainSeam done;
    QVERIFY(done.service.restoreQueue(path).isEmpty());
}

// 主接缝端到端：假适配器发出解析与完成事件后，媒体库状态与条目记录符合断言。
void TstApplicationService::resolvedEntryIsIngestedIntoLibraryWithProvenance()
{
    MainSeam seam;
    QVERIFY(seam.libraryDir.isValid());
    QVERIFY(seam.stagingDir.isValid());

    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
    QVERIFY(seam.service.library().entries().isEmpty());

    const QSignalSpy libraryChanged{&seam.service, &ApplicationService::libraryChanged};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, TierSelection{}));
    QCOMPARE(libraryChanged.size(), 1);

    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    const MediaEntry ingested = seam.service.library().entries().first();
    QCOMPARE(ingested.platform, kPlatform);
    QCOMPARE(ingested.contentId, kContentId);
    QCOMPARE(ingested.title, kTitle);

    QVERIFY(ingested.provenance.has_value());
    QCOMPARE(ingested.provenance->backend, BackendId::YtDlp);
    QCOMPARE(ingested.provenance->watermarkFree, true);

    const QString stagedFilePath =
        QDir(seam.stagingDir.path()).absoluteFilePath(kContentId + QStringLiteral(".mp4"));
    QVERIFY(QFileInfo::exists(ingested.libraryPath));
    QCOMPARE(QFileInfo(ingested.libraryPath).absolutePath(),
             QDir(seam.libraryDir.path()).absolutePath());
    QVERIFY(!QFileInfo::exists(stagedFilePath));
}

void TstApplicationService::urlNoAdapterAcceptsIsRejected()
{
    QTemporaryDir libraryDir;
    QTemporaryDir stagingDir;
    QVERIFY(libraryDir.isValid());
    QVERIFY(stagingDir.isValid());

    ApplicationService service{MediaLibrary{libraryDir.path()}};
    FakeBackendAdapter douyin{BackendId::DouyinDownloader,
                              QStringLiteral("www.douyin.com"),
                              stagingDir.path()};
    service.addAdapter(&douyin);

    const QUrl weChatUrl{QStringLiteral("https://channels.weixin.qq.com/x/abc123")};
    QCOMPARE(service.resolveUrl(weChatUrl), false);
    QVERIFY(service.resolvedEntries().isEmpty());
    QVERIFY(service.library().entries().isEmpty());
}

void TstApplicationService::ingestedFileFollowsUnifiedNamingTemplate()
{
    MainSeam seam;
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());

    QCOMPARE(QFileInfo(ingested->libraryPath).fileName(),
             QStringLiteral("[youtube] Rick Astley - Never Gonna Give You Up [dQw4w9WgXcQ].mp4"));
}

// 缺字段整段省略：作者没有就连 " - " 一起不写，不留悬空分隔符。
void TstApplicationService::missingAuthorOmitsTheWholeSegment()
{
    MainSeam seam;
    const auto ingested = seam.ingest(candidate(kTitle, QString()));
    QVERIFY(ingested.has_value());

    QCOMPARE(QFileInfo(ingested->libraryPath).fileName(),
             QStringLiteral("[youtube] Never Gonna Give You Up [dQw4w9WgXcQ].mp4"));
}

void TstApplicationService::charactersWindowsRejectsAreSanitized()
{
    MainSeam seam;
    // 中文书名号在 NTFS 上合法，冒号不合法；一起测免得只覆盖了 ASCII。
    const auto ingested = seam.ingest(candidate(QStringLiteral("【4K】Give You Up: Official*Video?")));
    QVERIFY(ingested.has_value());

    QCOMPARE(QFileInfo(ingested->libraryPath).fileName(),
             QStringLiteral("[youtube] Rick Astley - 【4K】Give You Up Official Video [dQw4w9WgXcQ].mp4"));
    QVERIFY(QFileInfo::exists(ingested->libraryPath));
}

void TstApplicationService::longFieldsAreTruncatedWithinTheBaseNameBudget()
{
    MainSeam seam;
    // 内容 ID 取 40 字符：平台与内容 ID 是去重键的两半，不许截，
    // 于是主名总上限只能从标题上砍——这条就是砍的那一段。
    const QString longContentId(40, u'x');
    const MediaEntry scripted = candidate(QString(300, u'a'), QString(200, u'b'), longContentId);

    // expectedTail 分开传：撞名后缀接在内容 ID 之后，第二个版本的主名尾巴是 " (2)"。
    const auto withinBudget = [&](const std::optional<MediaEntry> &ingested,
                                  const QString &expectedTail) {
        QVERIFY(ingested.has_value());
        const QString baseName = QFileInfo(ingested->libraryPath).completeBaseName();
        // 具名 QByteArray 而不是就地 qPrintable：QVERIFY2 的消息指针不能指向临时量。
        const QByteArray why =
            QStringLiteral("%1 字符：%2").arg(baseName.size()).arg(baseName).toUtf8();
        QVERIFY2(baseName.size() <= 150, why.constData());
        QVERIFY(baseName.startsWith(QStringLiteral("[youtube] ")));
        QVERIFY2(baseName.endsWith(expectedTail), why.constData());
    };

    const QString idTail = QStringLiteral(" [%1]").arg(longContentId);
    const auto first = seam.ingest(scripted);
    withinBudget(first, idTail);

    // 撞名后缀是截断之后才接上去的，不预留位置就会把第二个版本顶出上限。
    const auto second = seam.ingest(scripted);
    withinBudget(second, idTail + QStringLiteral(" (2)"));

    QVERIFY(QFileInfo(first->libraryPath).completeBaseName()
            != QFileInfo(second->libraryPath).completeBaseName());
}

// 同一条内容的无水印与带水印版本共存为两条条目（spec 去重节），
// 所以撞名不是错误：第二条顺延，两条都要在库里能被找到。
void TstApplicationService::secondVersionOfSameContentGetsItsOwnName()
{
    MainSeam seam;
    const auto first = seam.ingest(candidate());
    QVERIFY(first.has_value());
    const auto second = seam.ingest(candidate());
    QVERIFY(second.has_value());

    QCOMPARE(QFileInfo(first->libraryPath).fileName(),
             QStringLiteral("[youtube] Rick Astley - Never Gonna Give You Up [dQw4w9WgXcQ].mp4"));
    QCOMPARE(QFileInfo(second->libraryPath).fileName(),
             QStringLiteral("[youtube] Rick Astley - Never Gonna Give You Up [dQw4w9WgXcQ] (2).mp4"));
    QCOMPARE(seam.service.library().entries().size(), qsizetype{2});
    QVERIFY(QFileInfo::exists(first->libraryPath));
    QVERIFY(QFileInfo::exists(second->libraryPath));

    // 两个版本各带自己的 sidecar，不然第二个会把第一个的元数据盖掉。
    QVERIFY(QFileInfo::exists(QDir(seam.libraryDir.path())
                                  .filePath(QStringLiteral("[youtube] Rick Astley - Never Gonna "
                                                           "Give You Up [dQw4w9WgXcQ].json"))));
    QVERIFY(QFileInfo::exists(QDir(seam.libraryDir.path())
                                  .filePath(QStringLiteral("[youtube] Rick Astley - Never Gonna "
                                                           "Give You Up [dQw4w9WgXcQ] (2).json"))));
}

// v0.6 票 03：自定义模板不含 {id} 时，同一作者两条同名视频靠撞名序号共存——
// 引擎只产主名，" (N)" 仍由 MediaLibrary 接上，四落点各自关联不串。
void TstApplicationService::customTemplateWithoutIdNumbersCollidingVideos()
{
    MainSeam seam;
    QVERIFY(seam.library.setNamingPattern(QStringLiteral("{author} - {title}")));

    const Provenance provenance{BackendId::YtDlp, true};
    const QString base = QStringLiteral("Rick Astley - Never Gonna Give You Up");

    const auto first = seam.library.ingest(
        candidate(kTitle, kAuthor, QStringLiteral("idOne")),
        writeStagedFile(seam.stagingDir.path(), QStringLiteral("one.mp4"), "video-one"),
        provenance,
        {writeStagedFile(seam.stagingDir.path(), QStringLiteral("one.en.srt"), "1")});
    QVERIFY(first.has_value());
    QCOMPARE(QFileInfo(first->libraryPath).fileName(), base + QStringLiteral(".mp4"));
    plantFirstFrameJpeg(first->libraryPath);

    const auto second = seam.library.ingest(
        candidate(kTitle, kAuthor, QStringLiteral("idTwo")),
        writeStagedFile(seam.stagingDir.path(), QStringLiteral("two.mp4"), "video-two"),
        provenance,
        {writeStagedFile(seam.stagingDir.path(), QStringLiteral("two.en.srt"), "2")});
    QVERIFY(second.has_value());
    QCOMPARE(QFileInfo(second->libraryPath).fileName(), base + QStringLiteral(" (2).mp4"));
    plantFirstFrameJpeg(second->libraryPath);

    // 四落点（媒体/sidecar/jpg/srt）两条各齐，第一条不被第二条盖掉。
    for (const MediaEntry &entry : {*first, *second}) {
        QVERIFY(QFileInfo::exists(entry.libraryPath));
        QVERIFY(QFileInfo::exists(sidecarPathFor(entry.libraryPath)));
        QVERIFY(QFileInfo::exists(firstFramePathFor(entry.libraryPath)));
        QVERIFY(QFileInfo::exists(librarySubtitlePath(entry.libraryPath, QStringLiteral("en"))));
    }
    QCOMPARE(seam.library.entries().size(), qsizetype{2});
}

// 撞名冲突检测在自定义模板下照常覆盖四个落点：任一槽位被占，本次就顺延 " (2)"。
void TstApplicationService::customTemplateCollisionChecksAllFourLandingPoints()
{
    const QString base = QStringLiteral("Rick Astley - Never Gonna Give You Up");
    const Provenance provenance{BackendId::YtDlp, true};
    const QStringList landingSlots{QStringLiteral("mp4"), QStringLiteral("json"),
                                   QStringLiteral("jpg"), QStringLiteral("en.srt")};
    for (const QString &extension : landingSlots) {
        QTemporaryDir libraryDir;
        QTemporaryDir stagingDir;
        QVERIFY(libraryDir.isValid());
        MediaLibrary library(libraryDir.path());
        QVERIFY(library.setNamingPattern(QStringLiteral("{author} - {title}")));

        QFile occupant(QDir(libraryDir.path()).filePath(base + u'.' + extension));
        QVERIFY(occupant.open(QIODevice::WriteOnly));
        occupant.write("occupant");
        occupant.close();

        const QString staged =
            writeStagedFile(stagingDir.path(), QStringLiteral("src.mp4"), "video");
        QStringList subtitles;
        if (extension == QStringLiteral("en.srt"))
            subtitles.append(writeStagedFile(stagingDir.path(), QStringLiteral("src.en.srt"), "1"));

        const auto ingested = library.ingest(candidate(kTitle, kAuthor, QStringLiteral("idx")),
                                             staged, provenance, subtitles);
        QVERIFY(ingested.has_value());
        const QByteArray why = extension.toUtf8();
        QVERIFY2(QFileInfo(ingested->libraryPath).fileName() == base + QStringLiteral(" (2).mp4"),
                 why.constData());
    }
}

// 非法模板不生效：setNamingPattern 返回 false、保留默认，入库仍按现行命名。
void TstApplicationService::invalidNamingPatternIsRejectedAndKeepsDefault()
{
    MainSeam seam;
    QCOMPARE(seam.library.namingPattern(), defaultNamingPattern());
    QVERIFY(!seam.library.setNamingPattern(QStringLiteral("{unknown}")));
    QVERIFY(!seam.library.setNamingPattern(QString()));
    QCOMPARE(seam.library.namingPattern(), defaultNamingPattern());

    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());
    QCOMPARE(QFileInfo(ingested->libraryPath).fileName(),
             QStringLiteral("[youtube] Rick Astley - Never Gonna Give You Up [dQw4w9WgXcQ].mp4"));
}

// v0.6 票 04：不分目录（默认）落点与平铺时代逐字一致——库根之下直接是媒体文件。
void TstApplicationService::directoryRuleNoneKeepsFlatLanding()
{
    MainSeam seam;
    QCOMPARE(seam.library.directoryRule(), DirectoryRule::None);
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());
    QCOMPARE(QFileInfo(ingested->libraryPath).absolutePath(),
             QDir(seam.libraryDir.path()).absolutePath());
}

void TstApplicationService::directoryRuleAuthorLandsInAuthorSubdirectory()
{
    MainSeam seam;
    seam.service.setDirectoryRule(DirectoryRule::Author);
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());
    QCOMPARE(QFileInfo(ingested->libraryPath).absolutePath(),
             QDir(seam.libraryDir.path()).filePath(QStringLiteral("Rick Astley")));
    QVERIFY(QFileInfo::exists(ingested->libraryPath));
    QVERIFY(QFileInfo::exists(sidecarPathFor(ingested->libraryPath)));
}

void TstApplicationService::directoryRuleCollectionLandsInCollectionSubdirectory()
{
    MainSeam seam;
    seam.service.setDirectoryRule(DirectoryRule::Collection);
    const auto ingested = seam.ingest(collectionCandidate(CollectionKind::Playlist,
                                                          QStringLiteral("My Playlist")));
    QVERIFY(ingested.has_value());
    QCOMPARE(QFileInfo(ingested->libraryPath).absolutePath(),
             QDir(seam.libraryDir.path()).filePath(QStringLiteral("My Playlist")));
}

void TstApplicationService::directoryRulePlatformLandsInPlatformSubdirectory()
{
    MainSeam seam;
    seam.service.setDirectoryRule(DirectoryRule::Platform);
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());
    QCOMPARE(QFileInfo(ingested->libraryPath).absolutePath(),
             QDir(seam.libraryDir.path()).filePath(QStringLiteral("youtube")));
}

void TstApplicationService::directoryRuleYearLandsInYearSubdirectory()
{
    MainSeam seam;
    seam.service.setDirectoryRule(DirectoryRule::Year);
    auto scripted = candidate();
    scripted.uploadDate = QDate{2009, 10, 25};
    const auto ingested = seam.ingest(scripted);
    QVERIFY(ingested.has_value());
    QCOMPARE(QFileInfo(ingested->libraryPath).absolutePath(),
             QDir(seam.libraryDir.path()).filePath(QStringLiteral("2009")));
}

// 缺值回落库根：作者 / 合集 / 年份缺值都不造「未知」目录，落点回到库根。
void TstApplicationService::missingDirectoryFieldFallsBackToLibraryRoot()
{
    {
        MainSeam seam;
        seam.service.setDirectoryRule(DirectoryRule::Author);
        const auto ingested = seam.ingest(candidate(kTitle, QString()));
        QVERIFY(ingested.has_value());
        QCOMPARE(QFileInfo(ingested->libraryPath).absolutePath(),
                 QDir(seam.libraryDir.path()).absolutePath());
    }
    {
        MainSeam seam;
        seam.service.setDirectoryRule(DirectoryRule::Collection);
        const auto ingested = seam.ingest(candidate()); // 无合集
        QVERIFY(ingested.has_value());
        QCOMPARE(QFileInfo(ingested->libraryPath).absolutePath(),
                 QDir(seam.libraryDir.path()).absolutePath());
    }
    {
        MainSeam seam;
        seam.service.setDirectoryRule(DirectoryRule::Year);
        const auto ingested = seam.ingest(candidate()); // 无上传日期
        QVERIFY(ingested.has_value());
        QCOMPARE(QFileInfo(ingested->libraryPath).absolutePath(),
                 QDir(seam.libraryDir.path()).absolutePath());
    }
}

void TstApplicationService::illegalDirectorySegmentIsSanitized()
{
    MainSeam seam;
    seam.service.setDirectoryRule(DirectoryRule::Author);
    const auto ingested = seam.ingest(candidate(kTitle, QStringLiteral("Give:You*Up?")));
    QVERIFY(ingested.has_value());
    QCOMPARE(QFileInfo(ingested->libraryPath).absolutePath(),
             QDir(seam.libraryDir.path()).filePath(QStringLiteral("Give You Up")));
    QVERIFY(QFileInfo::exists(ingested->libraryPath));
}

void TstApplicationService::overlongDirectorySegmentIsTruncated()
{
    MainSeam seam;
    seam.service.setDirectoryRule(DirectoryRule::Author);
    const auto ingested = seam.ingest(candidate(kTitle, QString(200, u'b')));
    QVERIFY(ingested.has_value());
    QCOMPARE(QFileInfo(ingested->libraryPath).absolutePath(),
             QDir(seam.libraryDir.path()).filePath(QString(40, u'b')));
    QVERIFY(QFileInfo::exists(ingested->libraryPath));
}

// 子目录 mkpath 失败按现有入库失败语义：库根下已有一个与目录段同名的文件，
// 子目录建不起来，prepareIngest 失败、整条不入库（与库根不可写同一条路）。
void TstApplicationService::subdirectoryMkpathFailureFailsIngest()
{
    MainSeam seam;
    seam.library.setDirectoryRule(DirectoryRule::Author);
    QFile blocker(QDir(seam.libraryDir.path()).filePath(QStringLiteral("Rick Astley")));
    QVERIFY(blocker.open(QIODevice::WriteOnly));
    blocker.write("not a directory");
    blocker.close();

    const auto ingested = seam.library.ingest(
        candidate(), writeStagedFile(seam.stagingDir.path(), QStringLiteral("src.mp4"), "video"),
        Provenance{BackendId::YtDlp, true});
    QVERIFY(!ingested.has_value());
    QVERIFY(seam.library.entries().isEmpty());
}

// 路线图核心验收：同一作者两条同名视频在「按作者」规则下同目录保存，撞名序号与
// 四落点（媒体/sidecar/jpg/srt）各自关联不串。模板不含 {id}，唯一性靠撞名序号。
void TstApplicationService::sameAuthorSameTitleCollideInAuthorSubdirectory()
{
    MainSeam seam;
    seam.library.setDirectoryRule(DirectoryRule::Author);
    QVERIFY(seam.library.setNamingPattern(QStringLiteral("{author} - {title}")));
    const Provenance provenance{BackendId::YtDlp, true};
    const QString base = QStringLiteral("Rick Astley - Never Gonna Give You Up");
    const QString authorDir = QDir(seam.libraryDir.path()).filePath(QStringLiteral("Rick Astley"));

    const auto first = seam.library.ingest(
        candidate(kTitle, kAuthor, QStringLiteral("idOne")),
        writeStagedFile(seam.stagingDir.path(), QStringLiteral("one.mp4"), "video-one"),
        provenance,
        {writeStagedFile(seam.stagingDir.path(), QStringLiteral("one.en.srt"), "1")});
    QVERIFY(first.has_value());
    QCOMPARE(QFileInfo(first->libraryPath).absolutePath(), authorDir);
    QCOMPARE(QFileInfo(first->libraryPath).fileName(), base + QStringLiteral(".mp4"));
    plantFirstFrameJpeg(first->libraryPath);

    const auto second = seam.library.ingest(
        candidate(kTitle, kAuthor, QStringLiteral("idTwo")),
        writeStagedFile(seam.stagingDir.path(), QStringLiteral("two.mp4"), "video-two"),
        provenance,
        {writeStagedFile(seam.stagingDir.path(), QStringLiteral("two.en.srt"), "2")});
    QVERIFY(second.has_value());
    QCOMPARE(QFileInfo(second->libraryPath).absolutePath(), authorDir);
    QCOMPARE(QFileInfo(second->libraryPath).fileName(), base + QStringLiteral(" (2).mp4"));
    plantFirstFrameJpeg(second->libraryPath);

    for (const MediaEntry &entry : {*first, *second}) {
        QVERIFY(QFileInfo::exists(entry.libraryPath));
        QVERIFY(QFileInfo::exists(sidecarPathFor(entry.libraryPath)));
        QVERIFY(QFileInfo::exists(firstFramePathFor(entry.libraryPath)));
        QVERIFY(QFileInfo::exists(librarySubtitlePath(entry.libraryPath, QStringLiteral("en"))));
    }
    QCOMPARE(seam.library.entries().size(), qsizetype{2});
}

// 入库中断恢复：prepareIngest 落盘 destinationHash 后（媒体已搬、sidecar 未写的中断态），
// 改模板与规则再恢复，任务仍按原落点收尾——递归兜底扫描在子目录里认回原文件。
void TstApplicationService::interruptedIngestRecoversOriginalLandingAfterSettingsChange()
{
    MainSeam seam;
    seam.library.setDirectoryRule(DirectoryRule::Author);
    const QString staged =
        writeStagedFile(seam.stagingDir.path(), QStringLiteral("src.mp4"), "video-bytes");
    IngestProduct product;
    product.entry = candidate();
    product.provenance = Provenance{BackendId::YtDlp, true};
    product.original = IngestFile::capture(staged);
    product.ready = product.original;
    QVERIFY(seam.library.prepareIngest(product));
    QVERIFY(!product.destinationHash.isEmpty());

    // 模拟入库的搬移步已完成、sidecar 尚未写：媒体落在原作者子目录。
    const QString original =
        QDir(seam.libraryDir.path())
            .filePath(QStringLiteral("Rick Astley/[youtube] Rick Astley - Never Gonna Give You "
                                     "Up [dQw4w9WgXcQ].mp4"));
    QVERIFY(QFile::rename(staged, original));
    QVERIFY(!QFileInfo::exists(sidecarPathFor(original)));

    // 改模板与规则：若按当前设置重算落点会漂到库根，恢复必须认回原 destinationHash。
    seam.library.setDirectoryRule(DirectoryRule::None);
    QVERIFY(seam.library.setNamingPattern(QStringLiteral("{title}")));

    const auto ingested = seam.library.ingest(product, true);
    QVERIFY(ingested.has_value());
    QCOMPARE(ingested->libraryPath, original);
    QVERIFY(QFileInfo::exists(original));
    QVERIFY(QFileInfo::exists(sidecarPathFor(original)));
}

// 换库目录沿用 v0.5 政策：不猜新落点。原落点哈希属于旧库，新库里认不出就不入库。
void TstApplicationService::changedLibraryDirectoryDoesNotGuessNewLanding()
{
    MainSeam seam;
    const QString staged =
        writeStagedFile(seam.stagingDir.path(), QStringLiteral("src.mp4"), "video-bytes");
    IngestProduct product;
    product.entry = candidate();
    product.provenance = Provenance{BackendId::YtDlp, true};
    product.original = IngestFile::capture(staged);
    product.ready = product.original;
    QVERIFY(seam.library.prepareIngest(product));

    QTemporaryDir otherLibrary;
    QVERIFY(otherLibrary.isValid());
    seam.library.setDirectory(otherLibrary.path());
    const auto ingested = seam.library.ingest(product, true);
    QVERIFY(!ingested.has_value());
}

// 整路径超长先砍标题段：深库根 + 长合集目录段 + 长标题，落点全路径不超过 255，
// 标题被砍短而合集目录段与内容 ID 保留（平台与 ID 永不截）。
void TstApplicationService::wholePathOverBudgetCutsTitleSegment()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    // 把「库根/合集段」的绝对路径垫到 200 字符：自然主名 94 + 扩展名会让整路径超 255，
    // 但主名预算仍为正（255 − 200 − 分隔与扩展名），标题可砍短落入预算。
    const QString segment(80, u'c');
    const int targetDirLen = 200;
    const int deepRootLen = targetDirLen - 1 - segment.size();
    const QString padding(qMax(0, deepRootLen - QDir(root.path()).absolutePath().size() - 1), u'd');
    const QString deepRoot = QDir(root.path()).filePath(padding);
    QVERIFY(QDir().mkpath(deepRoot));
    MediaLibrary library(deepRoot);
    library.setDirectoryRule(DirectoryRule::Collection);
    auto scripted = candidate(QString(300, u'a'));
    scripted.collection = Collection{CollectionKind::Playlist, segment};
    const auto ingested = library.ingest(
        scripted, writeStagedFile(root.path(), QStringLiteral("src.mp4"), "video"),
        Provenance{BackendId::YtDlp, true});
    QVERIFY(ingested.has_value());
    QVERIFY2(ingested->libraryPath.size() <= 255,
             QByteArray::number(ingested->libraryPath.size()).constData());
    QVERIFY(QFileInfo::exists(ingested->libraryPath));
    // 目录段（80 个 c）完整保留，标题被砍短（主名小于自然的 94）。
    QCOMPARE(QFileInfo(ingested->libraryPath).absolutePath(),
             QDir(deepRoot).filePath(segment));
    QVERIFY(QFileInfo(ingested->libraryPath).completeBaseName().size() < 94);
    QVERIFY(QFileInfo(ingested->libraryPath).completeBaseName().endsWith(
        QStringLiteral(" [dQw4w9WgXcQ]")));
}

// 子目录落点下封面转正与字幕复制全链路（依赖票 01 递归重建）：入库后封面 jpg 与
// 字幕 srt 都落在同一子目录、同主名，重建能发现。
void TstApplicationService::subdirectoryIngestPromotesCoverAndCopiesSubtitle()
{
    CoverSeam seam;
    seam.service.setDirectoryRule(DirectoryRule::Author);
    auto scripted = candidate();
    scripted.thumbnailUrl = QUrl{QStringLiteral("https://i.ytimg.com/vi/dQw4w9WgXcQ/maxres.jpg")};
    seam.transfer.script(scripted.thumbnailUrl, coverJpegBytes());
    const auto ingested = ingestThroughService(seam.service, seam.adapter, scripted);
    QVERIFY(ingested.has_value());
    QCOMPARE(QFileInfo(ingested->libraryPath).absolutePath(),
             QDir(seam.libraryDir.path()).filePath(QStringLiteral("Rick Astley")));
    QVERIFY(QFileInfo::exists(firstFramePathFor(ingested->libraryPath)));
    QCOMPARE(ingested->localThumbnailPath, firstFramePathFor(ingested->libraryPath));
}

// 子目录条目的删除联动：媒体/sidecar/封面/字幕一起删，子目录本身留着（票 01 已钉，
// 这里经「按作者」规则真实入库再删，确认分目录落点下整条链路一致）。
void TstApplicationService::removingSubdirectoryEntryDeletesAllCompanions()
{
    MainSeam seam;
    seam.library.setDirectoryRule(DirectoryRule::Author);
    const Provenance provenance{BackendId::YtDlp, true};
    const auto ingested = seam.library.ingest(
        candidate(), writeStagedFile(seam.stagingDir.path(), QStringLiteral("src.mp4"), "video"),
        provenance,
        {writeStagedFile(seam.stagingDir.path(), QStringLiteral("src.en.srt"), "1")});
    QVERIFY(ingested.has_value());
    plantFirstFrameJpeg(ingested->libraryPath);
    const QString media = ingested->libraryPath;
    const QString sidecar = sidecarPathFor(media);
    const QString jpg = firstFramePathFor(media);
    const QString srt = librarySubtitlePath(media, QStringLiteral("en"));
    QVERIFY(QFileInfo::exists(media) && QFileInfo::exists(sidecar)
            && QFileInfo::exists(jpg) && QFileInfo::exists(srt));

    QVERIFY(seam.library.remove(media));
    QVERIFY(!QFileInfo::exists(media));
    QVERIFY(!QFileInfo::exists(sidecar));
    QVERIFY(!QFileInfo::exists(jpg));
    QVERIFY(!QFileInfo::exists(srt));
    QVERIFY(QFileInfo::exists(QFileInfo(media).absolutePath())); // 子目录留着
    QVERIFY(seam.library.entries().isEmpty());
}

// 子目录落点下首帧兜底全链路（v0.6 票 04）：无封面的视频入库到作者子目录，假 ffmpeg
// 抽帧产出同主名 jpg 落在同一子目录，条目登记本地图（依赖票 01 递归发现）。
void TstApplicationService::subdirectoryFirstFrameFallbackLandsBesideMedia()
{
    QTemporaryDir ffmpegDir;
    QVERIFY(ffmpegDir.isValid());
    const QDir source(QStringLiteral(OCTOGRAB_FAKEFFMPEG_DIR));
    const QString ffmpeg = ffmpegDir.filePath(QStringLiteral("ffmpeg.exe"));
    QVERIFY(QFile::copy(source.filePath(QStringLiteral("fakeffmpeg.exe")), ffmpeg));

    MainSeam seam;
    seam.service.setFfmpegPath(ffmpeg);
    seam.service.setDirectoryRule(DirectoryRule::Author);
    // 无远端封面 → 入库后走首帧兜底（needsFirstFrame）。
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());
    const QString media = ingested->libraryPath;
    const QString authorDir = QDir(seam.libraryDir.path()).filePath(QStringLiteral("Rick Astley"));
    QCOMPARE(QFileInfo(media).absolutePath(), authorDir);
    const QString jpg = firstFramePathFor(media);
    QCOMPARE(QFileInfo(jpg).absolutePath(), authorDir);
    // 假 ffmpeg 异步抽帧：等首帧图落盘并登记到库条目。
    QTRY_VERIFY_WITH_TIMEOUT(QFileInfo::exists(jpg), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(!seam.service.library().entries().first().localThumbnailPath.isEmpty(), 5000);
    QCOMPARE(seam.service.library().entries().first().localThumbnailPath, jpg);
}

void TstApplicationService::sidecarSitsBesideMediaFileWithSameStem()
{
    MainSeam seam;
    auto scripted = candidate();
    scripted.durationSeconds = 213;
    scripted.sizeBytes = 243768398;
    scripted.resolutionHeight = 2160;
    scripted.fps = 25;
    scripted.uploadDate = QDate{2009, 10, 25};
    scripted.thumbnailUrl = QUrl{QStringLiteral("https://i.ytimg.com/vi/dQw4w9WgXcQ/maxres.jpg")};

    const auto ingested = seam.ingest(scripted);
    QVERIFY(ingested.has_value());

    const QFileInfo mediaFile(ingested->libraryPath);
    const QString sidecarPath =
        mediaFile.dir().filePath(mediaFile.completeBaseName() + QStringLiteral(".json"));
    const QByteArray missingSidecar = sidecarPath.toUtf8();
    QVERIFY2(QFileInfo::exists(sidecarPath), missingSidecar.constData());

    const QJsonObject sidecar = readSidecar(*ingested);
    QVERIFY(!sidecar.isEmpty());
    QCOMPARE(sidecar.value(QStringLiteral("platform")).toString(), kPlatform);
    QCOMPARE(sidecar.value(QStringLiteral("contentId")).toString(), kContentId);
    QCOMPARE(sidecar.value(QStringLiteral("title")).toString(), kTitle);
    QCOMPARE(sidecar.value(QStringLiteral("author")).toString(), kAuthor);
    QCOMPARE(sidecar.value(QStringLiteral("sourceUrl")).toString(), kYouTubeUrl.toString());
    QCOMPARE(sidecar.value(QStringLiteral("mediaType")).toString(), QStringLiteral("video"));
    // sidecar 与媒体文件同主名但不同扩展名，光看 sidecar 自己推不出媒体文件叫什么。
    QCOMPARE(sidecar.value(QStringLiteral("fileName")).toString(), mediaFile.fileName());
    QCOMPARE(sidecar.value(QStringLiteral("durationSeconds")).toVariant().toLongLong(), qint64{213});
    QCOMPARE(sidecar.value(QStringLiteral("sizeBytes")).toVariant().toLongLong(),
             qint64{243768398});
    QCOMPARE(sidecar.value(QStringLiteral("resolutionHeight")).toInt(), 2160);
    QCOMPARE(sidecar.value(QStringLiteral("fps")).toInt(), 25);
    QCOMPARE(sidecar.value(QStringLiteral("uploadDate")).toString(),
             QStringLiteral("2009-10-25"));
    // 缩略图地址也要存：票 03 只靠扫描库目录重建索引，不存就重建不出条目行的图。
    QCOMPARE(sidecar.value(QStringLiteral("thumbnailUrl")).toString(),
             scripted.thumbnailUrl.toString());

    const QJsonObject provenance = sidecar.value(QStringLiteral("provenance")).toObject();
    QCOMPARE(provenance.value(QStringLiteral("backend")).toString(), QStringLiteral("yt-dlp"));
    QCOMPARE(provenance.value(QStringLiteral("watermarkFree")).toBool(), true);

    // 库目录里只有媒体文件与它的 sidecar，没别的残留。
    QCOMPARE(QDir(seam.libraryDir.path()).entryList(QDir::Files).size(), 2);
}

// 缺的字段整段省略、不写 null：票 03 读回来时「没有这个键」就是「后端没报」，
// 写成 null 就成了「后端报了一个空值」，两件事在库目录里必须能分开。
void TstApplicationService::sidecarOmitsFieldsTheBackendDidNotReport()
{
    MainSeam seam;
    const auto ingested = seam.ingest(candidate(kTitle, QString()));
    QVERIFY(ingested.has_value());

    const QJsonObject sidecar = readSidecar(*ingested);
    QVERIFY(!sidecar.isEmpty());

    // 认得出这条内容、找得到媒体文件、说得清出处，这四样任何时候都在。
    QVERIFY(sidecar.contains(QStringLiteral("platform")));
    QVERIFY(sidecar.contains(QStringLiteral("contentId")));
    QVERIFY(sidecar.contains(QStringLiteral("fileName")));
    QVERIFY(sidecar.contains(QStringLiteral("provenance")));

    for (const char *key : {"author",
                            "durationSeconds",
                            "sizeBytes",
                            "resolutionHeight",
                            "fps",
                            "uploadDate",
                            "thumbnailUrl",
                            "collection",
                            "subtitleLanguages"}) {
        QVERIFY2(!sidecar.contains(QLatin1StringView{key}), key);
    }
}

// 「有一次解析在飞」是服务层的状态，不是调用方按调用前后推断出来的：
// 真适配器异步、假适配器同步，推断在同步那条路上永远收不了尾（界面卡在骨架行）。
void TstApplicationService::resolvingStateSpansTheRequest()
{
    MainSeam seam;
    seam.adapter.holdResolution(true);

    const QSignalSpy resolving{&seam.service, &ApplicationService::resolvingChanged};
    const QSignalSpy entries{&seam.service, &ApplicationService::resolvedEntriesChanged};

    QCOMPARE(seam.service.isResolving(), false);
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    QCOMPARE(seam.service.isResolving(), true);
    // 新请求一开始，上一次的条目就先从列表里下去。
    QVERIFY(seam.service.resolvedEntries().isEmpty());
    QVERIFY(resolving.size() >= 1);
    QVERIFY(entries.size() >= 1);

    emit seam.adapter.resolved(kYouTubeUrl, {candidate()}, seam.adapter.requestIdAt(0));

    QCOMPARE(seam.service.isResolving(), false);
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
    QCOMPARE(resolving.size(), 2);
}

void TstApplicationService::appendWhileResolvingSubmitsOnlyReadyItems()
{
    MainSeam seam;
    seam.adapter.holdResolution(true);
    seam.adapter.holdDownload(true);
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    QVERIFY(seam.service.appendUrls({kOtherYouTubeUrl, kYouTubeUrl}));
    QCOMPARE(seam.adapter.resolveCalls(), 2);
    auto second = candidate("Second", kAuthor, "second", kOtherYouTubeUrl);
    emit seam.adapter.resolved(kOtherYouTubeUrl, {second}, seam.adapter.requestIdAt(1));
    const auto &entries = seam.service.resolvedEntries();
    QCOMPARE(entries.size(), 1);
    QCOMPARE(entries.first().sourceGroup, 1);
    QVERIFY(seam.service.isResolving());
    QVERIFY(seam.service.download(entries.first().entry, {}));
    QVERIFY(entries.isEmpty());
    emit seam.adapter.resolved(kYouTubeUrl, {candidate(), second}, seam.adapter.requestIdAt(0));
    emit seam.adapter.resolved(kOtherYouTubeUrl, {second}, seam.adapter.requestIdAt(1));
    QVERIFY(!seam.service.isResolving());
    QCOMPARE(entries.size(), 1);
    QCOMPARE(entries.first().sourceGroup, 0);
    QVERIFY(smartModeRequests(entries).isEmpty());
    QCOMPARE(seam.adapter.startedDownloads(), 1);
}

void TstApplicationService::appendAfterPartialSingleSourceSubmissionKeepsOnlyPendingEntries()
{
    MainSeam seam;
    seam.adapter.holdDownload(true);
    auto second = candidate("Second", kAuthor, "second");
    seam.adapter.scriptResolution({candidate(), second});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    QVERIFY(seam.service.download(candidate(), {}));
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.appendUrls({kOtherYouTubeUrl}));
    const auto &entries = seam.service.resolvedEntries();
    QCOMPARE(entries.size(), 1);
    QCOMPARE(entries.first().entry.contentId, second.contentId);
    QCOMPARE(entries.first().sourceGroup, 0);
    QCOMPARE(seam.service.resolveGroups().last().duplicates, 1);
    QCOMPARE(seam.adapter.startedDownloads(), 1);
}

void TstApplicationService::retryOnlyFailedSourceKeepsOrderAndRejectsStaleResults()
{
    MainSeam seam;
    seam.adapter.holdResolution(true);
    QVERIFY(seam.service.resolveUrls({kYouTubeUrl, kOtherYouTubeUrl}));
    const auto failed = seam.adapter.requestIdAt(0);
    emit seam.adapter.resolveFailed({kYouTubeUrl, "failed"}, failed);
    auto second = candidate("Second", kAuthor, "second", kOtherYouTubeUrl);
    emit seam.adapter.resolved(kOtherYouTubeUrl, {second}, seam.adapter.requestIdAt(1));
    QVERIFY(!seam.service.retrySource(1));
    QVERIFY(seam.service.retrySource(0));
    QVERIFY(!seam.service.retrySource(0));
    QCOMPARE(seam.adapter.resolveCalls(), 3);
    emit seam.adapter.resolved(kYouTubeUrl, {}, failed);
    QVERIFY(seam.service.isResolving());
    emit seam.adapter.resolved(kYouTubeUrl, {candidate()}, seam.adapter.requestIdAt(2));
    QVERIFY(!seam.service.isResolving());
    QVERIFY(seam.service.resolveGroups().first().failure.isEmpty());
    const auto &entries = seam.service.resolvedEntries();
    QCOMPARE(entries.size(), 2);
    QCOMPARE(entries.first().sourceGroup, 0);
    QCOMPARE(entries.last().entry.contentId, second.contentId);
    QCOMPARE(seam.adapter.startedDownloads(), 0);
}

void TstApplicationService::clearRejectsOldCallbacksEvenAfterRepastingTheSameUrl()
{
    MainSeam seam;
    seam.adapter.holdResolution(true);
    seam.adapter.holdDownload(true);
    QVERIFY(seam.service.resolveUrls({kYouTubeUrl, kOtherYouTubeUrl}));
    emit seam.adapter.resolved(kYouTubeUrl, {candidate()}, seam.adapter.requestIdAt(0));
    QVERIFY(seam.service.download(candidate(), {}));
    seam.service.clearPreview();
    QCOMPARE(seam.adapter.cancelledResolutions(), QList<quint64>{seam.adapter.requestIdAt(1)});
    QVERIFY(!seam.service.isResolving());
    QVERIFY(seam.service.resolveGroups().isEmpty());
    QVERIFY(seam.service.resolveUrl(kOtherYouTubeUrl));
    emit seam.adapter.resolved(kOtherYouTubeUrl, {candidate()}, seam.adapter.requestIdAt(1));
    emit seam.adapter.resolveFailed({kOtherYouTubeUrl, "old"}, seam.adapter.requestIdAt(1));
    QVERIFY(seam.service.isResolving());
    QVERIFY(seam.service.resolvedEntries().isEmpty());
    auto second = candidate("Second", kAuthor, "second", kOtherYouTubeUrl);
    emit seam.adapter.resolved(kOtherYouTubeUrl, {second}, seam.adapter.requestIdAt(2));
    QCOMPARE(seam.service.resolvedEntries().first().entry.contentId, second.contentId);
    seam.service.clearPreview();
    QVERIFY(seam.service.resolvedEntries().isEmpty());
    QCOMPARE(seam.service.activeDownloads().value(dedupeKey(candidate())), ActiveDownload::Downloading);
}

void TstApplicationService::mixedPastePreviewsEachSourceOnceBeforeConfirmation()
{
    MainSeam seam;
    seam.adapter.holdResolution(true);
    const QUrl empty("https://www.youtube.com/empty");
    const QUrl failed("https://www.youtube.com/broken");
    const auto &groups = seam.service.resolveGroups();
    QVERIFY(seam.service.resolveUrls({kYouTubeUrl, failed, empty, kYouTubeUrl, kOtherYouTubeUrl}));
    QCOMPARE(groups.size(), 4);
    emit seam.adapter.resolved(kYouTubeUrl, {candidate()}, seam.adapter.requestIdAt(0));
    QVERIFY(seam.service.isResolving());
    emit seam.adapter.resolveFailed({failed, QStringLiteral("无法访问")}, seam.adapter.requestIdAt(1));
    emit seam.adapter.resolved(empty, {}, seam.adapter.requestIdAt(2));
    auto other = candidate();
    other.platform = QStringLiteral("another");
    emit seam.adapter.resolved(kOtherYouTubeUrl, {candidate(), other}, seam.adapter.requestIdAt(3));
    QVERIFY(!seam.service.isResolving());
    QCOMPARE(seam.adapter.resolveCalls(), 4);
    QCOMPARE(groups.at(1).failure, QStringLiteral("无法访问"));
    QCOMPARE(groups.at(2).count, 0);
    QCOMPARE(groups.at(3).count, 2);
    QCOMPARE(groups.at(3).duplicates, 1);
    const auto &entries = seam.service.resolvedEntries();
    QCOMPARE(entries.size(), 2);
    QCOMPARE(entries.last().sourceGroup, 3);
    QVERIFY(smartModeRequests(entries).isEmpty());
    QVERIFY(resolveOpensWindow(entries, true));
    QCOMPARE(seam.adapter.startedDownloads(), 0);
}

void TstApplicationService::previewKeepsBusyAndRejectedTasks()
{
    MainSeam seam;
    seam.adapter.holdDownload(true);
    seam.adapter.scriptPauseSupport(true);
    seam.service.setMaxConcurrentDownloads(1);
    auto first = candidate();
    auto second = candidate("Second", kAuthor, "second", kOtherYouTubeUrl);
    auto third = candidate("Third", kAuthor, "third");
    QVERIFY(seam.service.download(first, {}));
    seam.adapter.scriptResolution({first, second, third});
    QVERIFY(seam.service.resolveUrls({kYouTubeUrl, kOtherYouTubeUrl}));
    QCOMPARE(seam.service.activeDownloads().value(dedupeKey(first)), ActiveDownload::Downloading);
    const auto accepted = seam.service.downloadBatch(
        {DownloadRequest{first}, DownloadRequest{second}, DownloadRequest{third, BackendId::DouyinDownloader}}, {});
    QCOMPARE(accepted.size(), 1);
    QCOMPARE(accepted.first().entry.contentId, second.contentId);
    QCOMPARE(seam.service.activeDownloads().value(dedupeKey(second)), ActiveDownload::Queued);
    QCOMPARE(seam.service.resolvedEntries().size(), 2);
    QCOMPARE(seam.service.resolvedEntries().last().entry.contentId, third.contentId);
    QVERIFY(seam.service.pauseDownload(first.platform, first.contentId));
    QCOMPARE(seam.service.activeDownloads().value(dedupeKey(first)), ActiveDownload::Paused);
    QCOMPARE(seam.adapter.startedDownloads(), 2);
}

void TstApplicationService::groupedConfirmationUsesPresetOrManualChoice()
{
    for (bool smart : {true, false}) {
        MainSeam seam;
        DouyinAdapter direct({}, {}, seam.stagingDir.path());
        seam.service.addAdapter(&direct);
        auto item = candidate();
        item.subtitleCandidates = {"de", "en"};
        seam.adapter.scriptResolution({item});
        seam.adapter.holdDownload(true);
        QVERIFY(seam.service.resolveUrls({kDouyinUrl, kYouTubeUrl}));
        const auto &entries = seam.service.resolvedEntries();
        QCOMPARE(entries.size(), 2);
        QVERIFY(entries.first().urlOnly);
        QVERIFY(entries.first().entry.contentId != kDouyinContentId);
        QVERIFY(resolveOpensWindow(entries, smart));
        QVERIFY(smartModeRequests(entries).isEmpty());
        QCOMPARE(seam.adapter.startedDownloads(), 0);
        const TierSelection tier{MediaType::Video, smart ? QualityTier::Resolution1080
                                                        : QualityTier::Resolution720};
        DownloadRequest request{entries.last().entry, BackendId::YtDlp};
        request.entry.requestedSubtitles = previewSubtitles(request.entry, tier, smart,
                                                           ytdlp::SubtitlePreset::ChineseEnglish,
                                                           {"de", "fr"});
        QCOMPARE(seam.service.downloadBatch({request}, tier).size(), 1);
        QCOMPARE(seam.adapter.startedDownloads(), 1);
        QCOMPARE(seam.adapter.lastRequestedTier().value(), tier);
        QCOMPARE(seam.adapter.lastRequestedEntry()->requestedSubtitles,
                 smart ? QStringList({"zh.*", "en.*"}) : QStringList({"de"}));
        QCOMPARE(seam.service.resolvedEntries().size(), 1);
        QVERIFY(seam.service.resolvedEntries().first().urlOnly);
    }
}

void TstApplicationService::downloadProgressReachesTheMainSeam()
{
    MainSeam seam;
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    const QSignalSpy progress{&seam.service, &ApplicationService::downloadProgressed};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, TierSelection{}));
    QVERIFY(progress.size() >= 1);

    const DownloadProgress reported = progress.first().at(0).value<DownloadProgress>();
    QCOMPARE(reported.platform, kPlatform);
    QCOMPARE(reported.contentId, kContentId);
    QVERIFY(reported.totalBytes.has_value());
}

void TstApplicationService::tierSelectionIsHandedToTheAdapter()
{
    MainSeam seam;
    const TierSelection tier{MediaType::Audio, QualityTier::Resolution720};
    QVERIFY(seam.ingest(candidate(), tier).has_value());

    QVERIFY(seam.adapter.lastRequestedTier().has_value());
    QVERIFY(*seam.adapter.lastRequestedTier() == tier);

    // 票 06 验收项 1 在主接缝上的那一半：用户选的 1080p 原样递到适配器手里。
    // 翻译成 yt-dlp 的 [height<=1080] 上限发生在适配器内部，那一段在 tst_ytdlpadapter 里断言。
    const TierSelection capped{MediaType::Video, QualityTier::Resolution1080};
    QVERIFY(seam.ingest(candidate(kTitle, kAuthor, QStringLiteral("capped1080")), capped)
                .has_value());
    QVERIFY(seam.adapter.lastRequestedTier().has_value());
    QVERIFY(*seam.adapter.lastRequestedTier() == capped);
}

// 真实适配器的解析是异步子进程：前一次请求的结果姗姗来迟时，不能覆盖当前请求的条目列表。
void TstApplicationService::staleResolutionDoesNotReplaceCurrentEntries()
{
    MainSeam seam;
    seam.adapter.scriptResolution({candidate(kTitle, kAuthor, kContentId, kOtherYouTubeUrl)});
    QVERIFY(seam.service.resolveUrl(kOtherYouTubeUrl));

    emit seam.adapter.resolved(kYouTubeUrl, {candidate()}, seam.adapter.requestIdAt(0));

    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
    QCOMPARE(seam.service.resolvedEntries().first().entry.sourceUrl, kOtherYouTubeUrl);
}

// 库目录是唯一物理事实来源：重启之后只靠扫描它，就要把库内容原样重建出来。
void TstApplicationService::libraryIsRebuiltFromTheDirectoryAlone()
{
    MainSeam seam;
    const MediaEntry scripted = fullyReportedCandidate();
    const auto ingested = seam.ingest(scripted);
    QVERIFY(ingested.has_value());

    // 第二个服务层建在同一个库目录上，不给适配器：它读得到的只有目录里的东西。
    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};

    QCOMPARE(restarted.library().entries().size(), qsizetype{1});
    const MediaEntry rebuilt = restarted.library().entries().first();

    QCOMPARE(rebuilt.platform, scripted.platform);
    QCOMPARE(rebuilt.contentId, scripted.contentId);
    QCOMPARE(rebuilt.title, scripted.title);
    QCOMPARE(rebuilt.author, scripted.author);
    QCOMPARE(rebuilt.sourceUrl, scripted.sourceUrl);
    QCOMPARE(rebuilt.thumbnailUrl, scripted.thumbnailUrl);
    // 比名字而不是比枚举：QCOMPARE 打不出枚举值，打得出名字。
    QCOMPARE(mediaTypeName(rebuilt.mediaType), mediaTypeName(scripted.mediaType));

    QVERIFY(rebuilt.durationSeconds.has_value());
    QCOMPARE(*rebuilt.durationSeconds, *scripted.durationSeconds);
    QVERIFY(rebuilt.sizeBytes.has_value());
    QCOMPARE(*rebuilt.sizeBytes, *scripted.sizeBytes);
    QVERIFY(rebuilt.resolutionHeight.has_value());
    QCOMPARE(*rebuilt.resolutionHeight, *scripted.resolutionHeight);
    QVERIFY(rebuilt.fps.has_value());
    QCOMPARE(*rebuilt.fps, *scripted.fps);
    QVERIFY(rebuilt.uploadDate.has_value());
    QCOMPARE(rebuilt.uploadDate->toString(Qt::ISODate),
             scripted.uploadDate->toString(Qt::ISODate));

    QVERIFY(rebuilt.provenance.has_value());
    QCOMPARE(backendName(rebuilt.provenance->backend),
             backendName(ingested->provenance->backend));
    QCOMPARE(rebuilt.provenance->watermarkFree, ingested->provenance->watermarkFree);

    // 库路径要指回原来那个文件，界面才打得开位置、删得掉。
    QCOMPARE(QFileInfo(rebuilt.libraryPath).fileName(),
             QFileInfo(ingested->libraryPath).fileName());
    QVERIFY(QFileInfo::exists(rebuilt.libraryPath));
}

// 用户自己往库目录里拷了个文件：没有 sidecar 就不进索引，不报错，也不动它。
void TstApplicationService::mediaFileWithoutSidecarIsNotIndexed()
{
    MainSeam seam;
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());

    const QString strayPath =
        QDir(seam.libraryDir.path()).filePath(QStringLiteral("自己拷进来的.mp4"));
    {
        QFile stray(strayPath);
        QVERIFY(stray.open(QIODevice::WriteOnly));
        stray.write("not a real video");
    }

    WarningCollector warnings;
    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};

    const QByteArray why = warnings.messages().join(QStringLiteral("; ")).toUtf8();
    QVERIFY2(warnings.messages().isEmpty(), why.constData());

    QCOMPARE(restarted.library().entries().size(), qsizetype{1});
    QCOMPARE(restarted.library().entries().first().contentId, kContentId);
    QVERIFY(QFileInfo::exists(strayPath));
}

// 反过来：sidecar 还在、媒体文件被用户在文件管理器里删了。索引里没有这一条，
// 而且重建只读不写——不替用户清理库目录。
void TstApplicationService::sidecarWhoseMediaFileIsGoneIsNotIndexed()
{
    MainSeam seam;
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());
    QVERIFY(QFile::remove(ingested->libraryPath));

    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};

    QVERIFY(restarted.library().entries().isEmpty());
    QVERIFY(QFileInfo::exists(sidecarPathFor(ingested->libraryPath)));
}

// 最近入库在前：排序依据是 sidecar 的修改时间（入库那一刻写下的文件）。
void TstApplicationService::rebuiltEntriesComeMostRecentlyIngestedFirst()
{
    MainSeam seam;
    const auto older = seam.ingest(candidate(kTitle, kAuthor, QStringLiteral("olderId")));
    QVERIFY(older.has_value());
    const auto newer = seam.ingest(candidate(kTitle, kAuthor, QStringLiteral("newerId")));
    QVERIFY(newer.has_value());

    // 顺序不靠两次写入隔了多少毫秒：把先入库那个 sidecar 的修改时间拨回昨天，
    // 这条断言就不受文件系统时间分辨率的影响。
    QFile olderSidecar(sidecarPathFor(older->libraryPath));
    QVERIFY(olderSidecar.open(QIODevice::ReadWrite));
    QVERIFY(olderSidecar.setFileTime(QDateTime::currentDateTime().addDays(-1),
                                     QFile::FileModificationTime));
    olderSidecar.close();

    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};

    QCOMPARE(restarted.library().entries().size(), qsizetype{2});
    QCOMPARE(restarted.library().entries().at(0).contentId, QStringLiteral("newerId"));
    QCOMPARE(restarted.library().entries().at(1).contentId, QStringLiteral("olderId"));
}

void TstApplicationService::removingAnEntryDeletesMediaFileAndSidecar()
{
    MainSeam seam;
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());
    const QString mediaPath = ingested->libraryPath;
    const QString sidecarPath = sidecarPathFor(mediaPath);
    QVERIFY(QFileInfo::exists(sidecarPath));

    // 不在索引里的条目删不动：界面递上来的可能是陈的路径，这时要说「没删成」而不是假装删了。
    QCOMPARE(seam.service.removeFromLibrary(QString()), false);
    QVERIFY(QFileInfo::exists(mediaPath));

    const QSignalSpy libraryChanged{&seam.service, &ApplicationService::libraryChanged};
    QVERIFY(seam.service.removeFromLibrary(ingested->libraryPath));
    QCOMPARE(libraryChanged.size(), 1);

    QVERIFY(seam.service.library().entries().isEmpty());
    QVERIFY(!QFileInfo::exists(mediaPath));
    QVERIFY(!QFileInfo::exists(sidecarPath));
    QCOMPARE(QDir(seam.libraryDir.path()).entryList(QDir::Files).size(), 0);

    // 删掉的东西不能被重建带回来。
    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    QVERIFY(restarted.library().entries().isEmpty());
}

// v0.3 票 05：字幕附件随媒体入库成同主名 .<lang>.srt（第四件+，照票 20 jpg 先例），
// 语言清单进 sidecar；临时区的那份搬走不留孤儿。
void TstApplicationService::subtitleAttachmentsIngestBesideMediaWithSameStem()
{
    MainSeam seam;
    seam.adapter.scriptSubtitles({QStringLiteral("en"), QStringLiteral("zh-CN")});
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());

    const QFileInfo mediaFile(ingested->libraryPath);
    const QDir libraryDir = mediaFile.dir();
    const QString stem = mediaFile.completeBaseName();
    QVERIFY(QFileInfo::exists(libraryDir.filePath(stem + QStringLiteral(".en.srt"))));
    QVERIFY(QFileInfo::exists(libraryDir.filePath(stem + QStringLiteral(".zh-CN.srt"))));
    QCOMPARE(ingested->subtitleLanguages,
             QStringList({QStringLiteral("en"), QStringLiteral("zh-CN")}));

    const QJsonObject sidecar = readSidecar(*ingested);
    const QJsonArray expected{QStringLiteral("en"), QStringLiteral("zh-CN")};
    QCOMPARE(sidecar.value(QStringLiteral("subtitleLanguages")).toArray(), expected);

    // 临时区入库即搬空（媒体与字幕同一个契约）。
    QCOMPARE(QDir(seam.stagingDir.path()).entryList(QDir::Files).size(), 0);
}

// v0.3 票 05：字幕文件名取语言只此一处（临时区与库内同形状）；主名带点带括号都认末段。
void TstApplicationService::subtitleLanguageFromFileNameMatrix()
{
    QCOMPARE(subtitleLanguageFromFileName(QStringLiteral("vid1.en.srt")), QStringLiteral("en"));
    QCOMPARE(subtitleLanguageFromFileName(QStringLiteral("vid1.zh-CN.srt")),
             QStringLiteral("zh-CN"));
    QCOMPARE(subtitleLanguageFromFileName(
                 QStringLiteral("[youtube] Author - Title [id].pt-BR.srt")),
             QStringLiteral("pt-BR"));
    QVERIFY(subtitleLanguageFromFileName(QStringLiteral("vid1.mp4")).isEmpty());
    QVERIFY(subtitleLanguageFromFileName(QStringLiteral("vid1.srt")).isEmpty());
    QVERIFY(subtitleLanguageFromFileName(QStringLiteral("vid1.en.srt.tmp")).isEmpty());
}

// 勾选 ∩ 该条候选（core 纯函数，AppSession 派发点消费）：批量语言不齐缺的静默跳过。
void TstApplicationService::subtitleSelectionIntersectsPerEntryCandidates()
{
    MediaEntry entry = candidate();
    entry.subtitleCandidates = {QStringLiteral("en"), QStringLiteral("zh-CN")};
    QCOMPARE(subtitleRequestsForSelection({QStringLiteral("en"), QStringLiteral("ja")}, entry),
             QStringList({QStringLiteral("en")}));
    QVERIFY(subtitleRequestsForSelection({}, entry).isEmpty());
    QVERIFY(subtitleRequestsForSelection({QStringLiteral("en")}, candidate()).isEmpty());
}

void TstApplicationService::subtitleLanguagesSurviveARebuild()
{
    MainSeam seam;
    seam.adapter.scriptSubtitles({QStringLiteral("ja")});
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());

    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    QCOMPARE(restarted.library().entries().size(), qsizetype{1});
    QCOMPARE(restarted.library().entries().first().subtitleLanguages,
             QStringList({QStringLiteral("ja")}));
}

void TstApplicationService::removingAnEntryDeletesItsSubtitlesToo()
{
    MainSeam seam;
    seam.adapter.scriptSubtitles({QStringLiteral("en"), QStringLiteral("zh-CN")});
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());

    QVERIFY(seam.service.removeFromLibrary(ingested->libraryPath));
    QCOMPARE(QDir(seam.libraryDir.path()).entryList(QDir::Files).size(), 0);
}

// 同一条内容的两个版本共存为两条条目，删除只动被点的那一条。
void TstApplicationService::removingOneVersionKeepsTheOther()
{
    MainSeam seam;
    const auto first = seam.ingest(candidate());
    QVERIFY(first.has_value());
    const auto second = seam.ingest(candidate());
    QVERIFY(second.has_value());

    QVERIFY(seam.service.removeFromLibrary(first->libraryPath));

    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    QCOMPARE(seam.service.library().entries().first().libraryPath, second->libraryPath);
    QVERIFY(!QFileInfo::exists(first->libraryPath));
    QVERIFY(!QFileInfo::exists(sidecarPathFor(first->libraryPath)));
    QVERIFY(QFileInfo::exists(second->libraryPath));
    QVERIFY(QFileInfo::exists(sidecarPathFor(second->libraryPath)));

    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    QCOMPARE(restarted.library().entries().size(), qsizetype{1});
    QCOMPARE(restarted.library().entries().first().libraryPath, second->libraryPath);
}

// 验收项 1：粘贴抖音链接默认由 douyin 适配器处理。
// 两个适配器脚本不同标题的条目，谁的条目出现就是谁处理的——断言的是可观察结果，
// 不是「服务层调了哪个适配器」。
void TstApplicationService::douyinLinkIsRoutedToTheSpecializedBackendByDefault()
{
    DouyinSeam seam;
    QVERIFY(seam.libraryDir.isValid());
    QVERIFY(seam.specializedStaging.isValid());
    QVERIFY(seam.genericStaging.isValid());

    seam.specialized.scriptResolution({douyinCandidate()});
    seam.generic.scriptResolution({douyinCandidate(QStringLiteral("通用后端解析的版本"))});

    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
    const RoutedEntry routed = seam.service.resolvedEntries().first();
    QCOMPARE(routed.entry.title, kDouyinTitle);

    // 出处那一格在还没下载时就能报：第一个是路由表选定的默认，后面是能覆盖成的其余后端。
    // 界面上那个下拉就是照这一列画的，所以顺序与水印标记一起断言。
    QCOMPARE(routed.routes.size(), qsizetype{2});
    QCOMPARE(backendName(routed.routes.at(0).backend), kDouyinBackendName);
    QCOMPARE(routed.routes.at(0).watermarkFree, true);
    QCOMPARE(backendName(routed.routes.at(1).backend), kGenericBackendName);
    QCOMPARE(routed.routes.at(1).watermarkFree, false);

    // 验收项 3 的「未回退」一半：下载由专用后端完成，出处就是它，且无水印。
    QVERIFY(seam.service.download(routed.entry, TierSelection{}));
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});

    const MediaEntry ingested = seam.service.library().entries().first();
    QVERIFY(ingested.provenance.has_value());
    QCOMPARE(backendName(ingested.provenance->backend), kDouyinBackendName);
    QCOMPARE(ingested.provenance->watermarkFree, true);
    QVERIFY(QFileInfo::exists(ingested.libraryPath));
}

// 路由表里没有的平台走通用后端：yt-dlp 覆盖上千个站点，表里只放需要表态的那几个。
void TstApplicationService::platformNotInTheRouteTableGoesToTheGenericBackend()
{
    QTemporaryDir libraryDir;
    QTemporaryDir stagingDir;
    QVERIFY(libraryDir.isValid());
    QVERIFY(stagingDir.isValid());

    ApplicationService service{MediaLibrary{libraryDir.path()}};
    FakeBackendAdapter specialized{BackendId::DouyinDownloader, kDouyinHost, stagingDir.path()};
    FakeBackendAdapter generic{BackendId::YtDlp, QStringLiteral("vimeo.com"), stagingDir.path()};
    service.addAdapter(&specialized);
    service.addAdapter(&generic);

    const QUrl vimeoUrl{QStringLiteral("https://vimeo.com/148751763")};
    const MediaEntry vimeoCandidate = MediaEntry{
        .platform = QStringLiteral("vimeo"),
        .contentId = QStringLiteral("148751763"),
        .title = QStringLiteral("Some Vimeo Video"),
        .sourceUrl = vimeoUrl,
    };
    generic.scriptResolution({vimeoCandidate});

    QVERIFY(service.resolveUrl(vimeoUrl));
    const RoutedEntry routed = service.resolvedEntries().first();
    // 专用后端不接这个链接，所以候选里只有通用后端一个：界面上不出下拉。
    QCOMPARE(routed.routes.size(), qsizetype{1});
    QCOMPARE(backendName(routed.routes.first().backend), kGenericBackendName);

    QVERIFY(service.download(routed.entry, TierSelection{}));
    QCOMPARE(backendName(service.library().entries().first().provenance->backend),
             kGenericBackendName);
}

// 验收项 2 与 3 的「回退」一半：专用后端下载失败时自动改用通用后端，条目照常入库，
// 出处如实改成 yt-dlp 且标注带水印。
//
// 这里的专用后端是假适配器，演的是一个**愿意**回退的专用后端：真的 douyin-downloader 自票 17
// 起答 fallsBackToGeneric() == false（那半边见 douyinFailureDoesNotFallBackToTheGenericBackend），
// 而回退机制本身对将来接进来的其他专用后端仍然成立。
void TstApplicationService::downloadFailureOnSpecializedBackendFallsBackToGeneric()
{
    DouyinSeam seam;
    seam.specialized.scriptResolution({douyinCandidate()});
    seam.specialized.scriptDownloadFailure(
        QStringLiteral("这个后端没能下完这条内容。检查它的目录与依赖是否装齐。"));

    QVERIFY(seam.service.resolveUrl(kDouyinUrl));

    const QSignalSpy failed{&seam.service, &ApplicationService::downloadFailed};
    const QSignalSpy libraryChanged{&seam.service, &ApplicationService::libraryChanged};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, TierSelection{}));

    // 回退是既成事实而不是待办：用户不需要做任何事，界面上也不单独标（ui.md 状态与反馈 1），
    // 所以这里不该有失败事件，只该有一条入库了的条目。
    QCOMPARE(failed.size(), 0);
    QCOMPARE(libraryChanged.size(), 1);
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});

    const MediaEntry ingested = seam.service.library().entries().first();
    QCOMPARE(ingested.title, kDouyinTitle);
    QVERIFY(ingested.provenance.has_value());
    QCOMPARE(backendName(ingested.provenance->backend), kGenericBackendName);
    QCOMPARE(ingested.provenance->watermarkFree, false);
    QVERIFY(QFileInfo::exists(ingested.libraryPath));

    // 产物是从通用后端的临时区移进来的，专用后端那边一个文件都没落。
    QCOMPARE(QDir(seam.genericStaging.path()).entryList(QDir::Files).size(), 0);
}

// 解析回退（专用后端解析失败 → 换通用后端再解析一次）不改下载的路由：路由表说的仍然是
// 专用后端。这一条用假适配器演一个「会解析失败」的专用后端——真的 douyin-downloader
// 自票 17 起解析不发任何请求、也就不会失败（那半边见 DirectInjectSeam 那几条）。
void TstApplicationService::resolveFailureFallsBackWithoutChangingTheDownloadRoute()
{
    DouyinSeam seam;
    seam.specialized.scriptResolveFailure(
        QStringLiteral("这个后端解析不了这条链接。改用通用后端解析。"));
    seam.specialized.scriptResolution({douyinCandidate()});
    seam.generic.scriptResolution({douyinCandidate()});

    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
    QCOMPARE(seam.service.resolvedEntries().first().entry.title, kDouyinTitle);
    // 解析回退成功了就不算失败：失败原因是空的，界面不会拿它去显示什么。
    QVERIFY(seam.service.resolveFailureReason().isEmpty());
    QCOMPARE(seam.service.isResolving(), false);

    // 路由表说的仍然是专用后端，所以这一条由它下载完成，出处也是它。
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, TierSelection{}));
    QCOMPARE(backendName(seam.service.library().entries().first().provenance->backend),
             kDouyinBackendName);
}

// 票 17 的主接缝断言：抖音链接不发任何解析请求，yt-dlp 压根不在解析候选里。
// 解析按钮在这类链接上是直投入口，产出的是一条 URL-only 载体行，不是元数据行。
void TstApplicationService::douyinLinkIsDirectInjectedWithoutAnyResolveRequest()
{
    DirectInjectSeam seam;
    QVERIFY(seam.libraryDir.isValid() && seam.douyinStaging.isValid()
            && seam.genericStaging.isValid());

    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    // 「不发任何解析请求」的证据：那个假通用后端一次都没被问到，
    // 而它一旦被问到就会给出一条标题不同的元数据行。
    QCOMPARE(seam.generic.resolveCalls(), 0);

    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
    const RoutedEntry routed = seam.service.resolvedEntries().first();
    // 标题暂顶链接本身，元数据一律没有——界面按「缺字段整段省略」处理。
    QCOMPARE(routed.entry.title, kDouyinUrl.toString());
    QCOMPARE(routed.entry.platform, kDouyinPlatform);
    QCOMPARE(routed.entry.sourceUrl, kDouyinUrl);
    QVERIFY(!routed.entry.thumbnailUrl.isValid());
    QVERIFY(routed.entry.author.isEmpty());
    QVERIFY(!routed.entry.durationSeconds.has_value());
    QVERIFY(!routed.entry.sizeBytes.has_value());
    QVERIFY(!routed.entry.resolutionHeight.has_value());
    QVERIFY(!routed.entry.uploadDate.has_value());
    QVERIFY(!routed.entry.collection.has_value());
    // 载体行的内容 ID 是链接的哈希，永远不会命中库里的去重键，所以它一律可勾。
    QCOMPARE(routed.processed, false);

    // 出处那一格照旧预告两个候选（票 04 同形状）：第一个是路由表选定的专用后端、无水印，
    // 第二个是能覆盖成的 yt-dlp——逃生门与门禁松动的恢复口都靠它还在。
    QCOMPARE(routed.routes.size(), qsizetype{2});
    QCOMPARE(backendName(routed.routes.at(0).backend), kDouyinBackendName);
    QCOMPARE(routed.routes.at(0).watermarkFree, true);
    QCOMPARE(backendName(routed.routes.at(1).backend), kGenericBackendName);

    // 未处理的载体行，Smart Mode 开着就自动入队直投（v0.3 票 03 判定不看合集与条数）。
    QCOMPARE(smartModeRequests(seam.service.resolvedEntries()).size(), qsizetype{1});
}

// 路由表是门禁松动时的恢复口（ADR-0010）：把抖音改回 yt-dlp，解析就回到「真去问元数据」
// 那条路。直投是路由默认表的结果，不是服务层里写死的一张平台表。
void TstApplicationService::douyinRouteTableOverrideBringsTheMetadataResolveBack()
{
    DirectInjectSeam seam;
    QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::YtDlp));

    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QCOMPARE(seam.generic.resolveCalls(), 1);
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
    // 拿到的是通用后端报的元数据行，不是 URL-only 载体行。
    QCOMPARE(seam.service.resolvedEntries().first().entry.title,
             QStringLiteral("通用后端解析的版本"));
}

// 抖音直投失败时保留专用后端的原因，不让通用后端的错误覆盖它（ADR-0010）。
void TstApplicationService::douyinFailureDoesNotFallBackToTheGenericBackend()
{
    DirectInjectSeam seam;
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));

    const QSignalSpy failed{&seam.service, &ApplicationService::downloadFailed};
    // 目录没配 → 适配器不起进程就报失败。真程序里这就是「用户还没自备上游」那一次。
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, TierSelection{}));

    QCOMPARE(failed.size(), 1);
    // 回退没跑：通用后端一次都没被叫到下载。
    QCOMPARE(seam.generic.startedDownloads(), 0);
    QCOMPARE(seam.service.library().entries().size(), 0);

    const DownloadFailure reported = failed.first().at(0).value<DownloadFailure>();
    QCOMPARE(reported.platform, kDouyinPlatform);
    // 报的是 douyin-downloader 自己的翻译，不是 yt-dlp 那句误导话。
    QVERIFY(reported.reason.contains(QStringLiteral("douyin-downloader")));
    QVERIFY(!reported.reason.contains(QStringLiteral("yt-dlp")));

    // 失败态留在载体行上：条目还在解析结果里，界面上那一行才有地方显示原因与「重试」。
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
}

// 手动覆盖不受「不跑自动回退」影响（GLOSSARY.md：覆盖由人发起，回退由失败处理发起）。
void TstApplicationService::douyinOverriddenToGenericStillReachesTheGenericBackend()
{
    DirectInjectSeam seam;
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    const MediaEntry carrier = seam.service.resolvedEntries().first().entry;

    QVERIFY(seam.service.download(carrier, TierSelection{}, BackendId::YtDlp));
    QCOMPARE(seam.generic.startedDownloads(), 1);

    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    const MediaEntry ingested = seam.service.library().entries().first();
    QCOMPARE(backendName(ingested.provenance->backend), kGenericBackendName);
    // 通用后端在抖音上带水印：出处如实反映，用户才知道拿到的是什么。
    QCOMPARE(ingested.provenance->watermarkFree, false);
}

// 认产物取全部、一条产物一条库行；载体行在 run 结束时消失（票 17，ADR-0010）。
void TstApplicationService::everyProductBecomesALibraryRowAndTheCarrierRowDisappears()
{
    DouyinSeam seam;
    const MediaEntry carrier = douyin::urlOnlyEntry(kDouyinUrl);
    seam.specialized.scriptResolution({carrier});
    // 作者主页链接正是批量形状：一次 run 落下整批，每条产物带它自己的元数据。
    seam.specialized.scriptProducts({
        douyinProduct(QStringLiteral("7400000000000000001"), QStringLiteral("第一条作品")),
        douyinProduct(QStringLiteral("7400000000000000002"), QStringLiteral("第二条作品")),
        douyinProduct(QStringLiteral("7400000000000000003"), QStringLiteral("第三条作品")),
    });

    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, TierSelection{}));

    // 不是「多于一个取最新」：三条产物就是三条库行，少一条都是白下。
    QCOMPARE(seam.service.library().entries().size(), qsizetype{3});
    for (const MediaEntry &row : seam.service.library().entries()) {
        // 标题是产物自己的，不是载体行那个链接——拿载体行入库会把整批标题都写成同一串。
        QVERIFY(row.title != carrier.title);
        QCOMPARE(row.platform, kDouyinPlatform);
        QVERIFY(row.provenance.has_value());
        QCOMPARE(backendName(row.provenance->backend), kDouyinBackendName);
        QVERIFY(QFileInfo::exists(row.libraryPath));
    }

    // 载体行消失：它的内容 ID 与任何一条库行都对不上，票 05 那套「入库后被库行吸收」收不走它，
    // 留着就是一条永远停在「待下载」的僵尸行。
    QCOMPARE(seam.service.resolvedEntries().size(), 0);
}

// 产物一个都没入库时占位行不收（票 17 落地记）：那次 run 对用户来说等于没发生，
// 行留着才能就地重试；收掉的话用户只看到它凭空消失，连一条失败都没有。
void TstApplicationService::aRunWhoseProductsCannotIngestKeepsTheCarrierRow()
{
    QTemporaryDir staging;
    QVERIFY(staging.isValid());
    const QString blockerPath = QDir(staging.path()).filePath(QStringLiteral("blocker"));
    {
        QFile blocker(blockerPath);
        QVERIFY(blocker.open(QIODevice::WriteOnly));
    }
    // 库目录指在这个既存文件底下：mkpath 建不出来，于是每一次 ingest 都失败。
    ApplicationService service{MediaLibrary{QDir(blockerPath).filePath(QStringLiteral("library"))}};
    FakeBackendAdapter douyin{BackendId::DouyinDownloader, kDouyinHost, staging.path()};
    service.addAdapter(&douyin);

    const MediaEntry carrier = douyin::urlOnlyEntry(kDouyinUrl);
    douyin.scriptResolution({carrier});
    douyin.scriptProducts({douyinProduct(QStringLiteral("7400000000000000001"),
                                         QStringLiteral("第一条作品"))});

    QSignalSpy failed(&service, &ApplicationService::downloadFailed);
    QSignalSpy notice(&service, &ApplicationService::ingestFailed);
    QVERIFY(service.resolveUrl(kDouyinUrl));
    QVERIFY(service.download(service.resolvedEntries().first().entry, TierSelection{}));

    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.first().first().value<DownloadFailure>().contentId, carrier.contentId);
    QCOMPARE(notice.size(), 1);
    QCOMPARE(service.library().entries().size(), 0);
    QCOMPARE(service.resolvedEntries().size(), qsizetype{1});
    QCOMPARE(service.resolvedEntries().first().entry.contentId, carrier.contentId);
}

void TstApplicationService::carrierRetiresAfterNewResolve()
{
    DouyinSeam seam;
    const auto carrier = douyin::urlOnlyEntry(kDouyinUrl);
    seam.specialized.scriptResolution({carrier});
    seam.specialized.scriptProducts({douyinProduct("7400000000000000001", "product")});
    seam.specialized.holdDownload(true);
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QVERIFY(seam.service.download(carrier, {}));
    const QUrl next("https://www.douyin.com/user/another");
    const auto other = douyin::urlOnlyEntry(next);
    seam.specialized.scriptResolution({other});
    QVERIFY(seam.service.resolveUrl(next));
    QSignalSpy retired(&seam.service, &ApplicationService::resolvedEntryRetired);
    seam.specialized.completeNextDownload();
    QCOMPARE(retired.size(), 1);
    QCOMPARE(retired.first().at(1).toString(), carrier.contentId);
    QCOMPARE(seam.service.resolvedEntries().size(), 1);
    QCOMPARE(seam.service.resolvedEntries().first().entry.contentId, other.contentId);
    QCOMPARE(seam.service.library().entries().size(), 1);
}

void TstApplicationService::failedSidecarCommitKeepsMedia()
{
    QTemporaryDir root;
    QVERIFY(root.isValid());
    MediaLibrary library(root.filePath("library"));
    QFile media(root.filePath("clip.a"));
    QVERIFY(media.open(QIODevice::WriteOnly));
    media.write("original");
    media.close();
    // Windows 单个文件名上限 255。主名 252，.a 可落盘，.json 无法提交。
    auto item = candidate();
    item.platform = "x";
    item.contentId = QString(245, u'a');
    QVERIFY(!library.ingest(item, media.fileName(), {BackendId::YtDlp}));
    QVERIFY(media.open(QIODevice::ReadOnly));
    QCOMPARE(media.readAll(), QByteArray("original"));
    QVERIFY(library.entries().isEmpty());
    QVERIFY(QDir(library.directory()).entryList(QDir::Files).isEmpty());
}

void TstApplicationService::reportsPartialIngest()
{
    DouyinSeam seam;
    const auto carrier = douyin::urlOnlyEntry(kDouyinUrl);
    seam.specialized.scriptResolution({carrier});
    const auto good = douyinProduct("7400000000000000001", "ok");
    auto bad = douyinProduct("7400000000000000002", "bad");
    bad.contentId = QString(243, u'a');
    seam.specialized.scriptProducts({good, bad});
    QSignalSpy notice(&seam.service, &ApplicationService::ingestFailed);
    QSignalSpy failed(&seam.service, &ApplicationService::downloadFailed);
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QVERIFY(seam.service.download(carrier, {}));
    QCOMPARE(seam.service.library().entries().size(), 1);
    QCOMPARE(notice.size(), 1);
    QVERIFY(notice.first().first().toString().startsWith("1 "));
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.first().first().value<DownloadFailure>().contentId, carrier.contentId);
    QCOMPARE(seam.service.resolvedEntries().size(), 1);
}

// 零产物 + skip 锚点不是失败（票 17，ui.md 状态与反馈 9）：载体行照样收尾消失，
// 界面拿到的是一句 info 级文案，而不是行上一个 danger 色的失败态加「重试」。
void TstApplicationService::anEmptyRunTheBackendDoesNotCallAFailureSaysSoInstead()
{
    DouyinSeam seam;
    const MediaEntry carrier = douyin::urlOnlyEntry(kDouyinUrl);
    const QString notice = douyin::emptyRunNotice();
    seam.specialized.scriptResolution({carrier});
    seam.specialized.scriptEmptyRun(notice);

    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    const QSignalSpy failed{&seam.service, &ApplicationService::downloadFailed};
    const QSignalSpy producedNothing{&seam.service,
                                     &ApplicationService::downloadProducedNothing};
    const QSignalSpy results{&seam.service, &ApplicationService::queueFinished};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, TierSelection{}));

    QCOMPARE(failed.size(), 0);
    QCOMPARE(producedNothing.size(), 1);
    QCOMPARE(producedNothing.first().at(0).toString(), notice);
    QTRY_COMPARE_WITH_TIMEOUT(results.size(), 1, 300);
    QCOMPARE(results.first().first().value<QueueResult>(), (QueueResult{0, 0, 0, 1}));
    // 一条都没入库，而载体行照样消失。
    QCOMPARE(seam.service.library().entries().size(), 0);
    QCOMPARE(seam.service.resolvedEntries().size(), 0);
}

// 两个后端都没完成时才把失败报上来。报的是最后一次的原因：那一次才是「文件为什么没到手」
// 的直接答案。条目留在解析结果里，界面上那一行才有地方显示原因。
void TstApplicationService::failureAfterFallbackIsReportedWithTheLastReason()
{
    DouyinSeam seam;
    seam.specialized.scriptResolution({douyinCandidate()});
    seam.specialized.scriptDownloadFailure(QStringLiteral("抖音的风控挡住了这次下载。"));
    seam.generic.scriptDownloadFailure(QStringLiteral("yt-dlp 没能下完这条内容。"));

    QVERIFY(seam.service.resolveUrl(kDouyinUrl));

    const QSignalSpy failed{&seam.service, &ApplicationService::downloadFailed};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, TierSelection{}));

    QCOMPARE(failed.size(), 1);
    const DownloadFailure reported = failed.first().at(0).value<DownloadFailure>();
    QCOMPARE(reported.platform, kDouyinPlatform);
    QCOMPARE(reported.contentId, kDouyinContentId);
    QCOMPARE(reported.reason, QStringLiteral("yt-dlp 没能下完这条内容。"));

    QVERIFY(seam.service.library().entries().isEmpty());
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
}

// 验收项 4：改了路由默认表，之后新粘贴的按新默认执行；已经解析出来的那一屏也跟着改，
// 否则出处那一格会继续显示一个已经不作数的默认后端。
void TstApplicationService::routeDefaultChangeAppliesToTheNextPaste()
{
    DouyinSeam seam;
    seam.specialized.scriptResolution({douyinCandidate()});
    seam.generic.scriptResolution({douyinCandidate(QStringLiteral("通用后端解析的版本"))});

    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QCOMPARE(backendName(seam.service.resolvedEntries().first().routes.first().backend),
             kDouyinBackendName);

    const QSignalSpy entriesChanged{&seam.service, &ApplicationService::resolvedEntriesChanged};
    QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::YtDlp));
    QCOMPARE(entriesChanged.size(), 1);
    QCOMPARE(backendName(seam.service.resolvedEntries().first().routes.first().backend),
             kGenericBackendName);

    // 新粘贴按新默认执行：解析与下载都落到通用后端上。
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QCOMPARE(seam.service.resolvedEntries().first().entry.title,
             QStringLiteral("通用后端解析的版本"));

    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, TierSelection{}));
    const MediaEntry ingested = seam.service.library().entries().first();
    QCOMPARE(backendName(ingested.provenance->backend), kGenericBackendName);
    QCOMPARE(ingested.provenance->watermarkFree, false);
}

// 表只接受认得出名字的平台：凭空造一个键，设置窗上就会多出一行永远查不到的假平台。
void TstApplicationService::routeDefaultForAnUnknownPlatformIsRejected()
{
    DouyinSeam seam;
    QCOMPARE(seam.service.setRouteDefault(QStringLiteral("不存在的平台"), BackendId::YtDlp), false);

    // 表没被动过：抖音的默认仍然是专用后端。
    seam.specialized.scriptResolution({douyinCandidate()});
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QCOMPARE(backendName(seam.service.resolvedEntries().first().routes.first().backend),
             kDouyinBackendName);
}

// 验收项 5：单条链接的覆盖生效。路由默认是专用后端，用户点名要通用后端。
void TstApplicationService::perEntryBackendOverrideIsUsed()
{
    DouyinSeam seam;
    seam.specialized.scriptResolution({douyinCandidate()});
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));

    const QSignalSpy failed{&seam.service, &ApplicationService::downloadFailed};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry,
                                  TierSelection{},
                                  BackendId::YtDlp));
    QCOMPARE(failed.size(), 0);

    const MediaEntry ingested = seam.service.library().entries().first();
    QCOMPARE(backendName(ingested.provenance->backend), kGenericBackendName);
    QCOMPARE(ingested.provenance->watermarkFree, false);
}

// 反方向：表被改成了通用后端，用户仍然可以点名要专用后端拿无水印的那一版。
void TstApplicationService::overrideCanPickTheSpecializedBackendBack()
{
    DouyinSeam seam;
    QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::YtDlp));
    seam.generic.scriptResolution({douyinCandidate()});
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));

    // 覆盖的下拉里两个后端都在，默认选中的是路由表给的那个。
    const QList<Provenance> routes = seam.service.resolvedEntries().first().routes;
    QCOMPARE(routes.size(), qsizetype{2});
    QCOMPARE(backendName(routes.at(0).backend), kGenericBackendName);
    QCOMPARE(backendName(routes.at(1).backend), kDouyinBackendName);

    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry,
                                  TierSelection{},
                                  BackendId::DouyinDownloader));

    const MediaEntry ingested = seam.service.library().entries().first();
    QCOMPARE(backendName(ingested.provenance->backend), kDouyinBackendName);
    QCOMPARE(ingested.provenance->watermarkFree, true);
}

// 还没粘链接时问「音频档能不能选」，答案不该是"不能"：那时没有路由上下文，
// 说不可用就是凭空造一个限制，界面上表现为一个从开机起就灰着的下拉项。
void TstApplicationService::everyTierIsAvailableWhileThereIsNoRouteContext()
{
    DouyinSeam seam;
    seam.specialized.scriptMediaTypeSupport(
        MediaType::Audio, TierSupport::unsupported(QStringLiteral("只下视频作品")));

    QCOMPARE(seam.service.mediaTypeSupport(MediaType::Audio).supported, true);
    QCOMPARE(seam.service.mediaTypeSupport(MediaType::Video).supported, true);
    QCOMPARE(seam.service.qualitySupport(QualityTier::Resolution2160).supported, true);
}

// 票 06 的验收项「路由到 douyin 时音频档灰掉且给出原因」在主接缝上的那一半：
// 服务层照路由表选定的后端问，原因是适配器翻译好的那一句，界面只消费不加工。
void TstApplicationService::douyinRouteDisablesTheTiersItsBackendCannotHonour()
{
    DouyinSeam seam;
    const TierSupport noAudio =
        TierSupport::unsupported(QStringLiteral("抖音后端只下视频作品"));
    const TierSupport noFourK = TierSupport::unsupported(QStringLiteral("抖音最高到 1440p"));
    seam.specialized.scriptMediaTypeSupport(MediaType::Audio, noAudio);
    seam.specialized.scriptQualitySupport(QualityTier::Resolution2160, noFourK);

    seam.specialized.scriptResolution({douyinCandidate()});
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));

    const TierSupport audio = seam.service.mediaTypeSupport(MediaType::Audio);
    QCOMPARE(audio.supported, false);
    QCOMPARE(audio.reason, noAudio.reason);

    const TierSupport fourK = seam.service.qualitySupport(QualityTier::Resolution2160);
    QCOMPARE(fourK.supported, false);
    QCOMPARE(fourK.reason, noFourK.reason);

    // 灰掉的是那一档，不是整个下拉：其余档位照常可选。
    QCOMPARE(seam.service.mediaTypeSupport(MediaType::Video).supported, true);
    QCOMPARE(seam.service.qualitySupport(QualityTier::Original).supported, true);
    QCOMPARE(seam.service.qualitySupport(QualityTier::Resolution1080).supported, true);
}

// 可用性跟着路由表走，不是跟着「粘过一条抖音链接」走：表改成通用后端，那一档就回来了，
// 而且不必等用户再粘一次——已经解析出来的那批也要重算。
void TstApplicationService::routeDefaultChangeBringsTheDisabledTierBack()
{
    DouyinSeam seam;
    seam.specialized.scriptMediaTypeSupport(
        MediaType::Audio, TierSupport::unsupported(QStringLiteral("只下视频作品")));
    seam.specialized.scriptResolution({douyinCandidate()});
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QCOMPARE(seam.service.mediaTypeSupport(MediaType::Audio).supported, false);

    QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::YtDlp));
    QCOMPARE(seam.service.mediaTypeSupport(MediaType::Audio).supported, true);
}

// 工具条上的选择是用在整批上的：一批里有一个后端兑现不了这一档，这一档就灰掉。
// 不然批量下载里那一条会拿到一个它的后端不认的档位，而界面上看不出哪一条被悄悄改了。
void TstApplicationService::oneBackendInTheBatchThatCannotHonourATierDisablesIt()
{
    QTemporaryDir libraryDir;
    QTemporaryDir douyinStaging;
    QTemporaryDir genericStaging;
    QVERIFY(libraryDir.isValid() && douyinStaging.isValid() && genericStaging.isValid());

    MediaLibrary library{libraryDir.path()};
    ApplicationService service{library};
    FakeBackendAdapter douyin{BackendId::DouyinDownloader, kDouyinHost, douyinStaging.path()};
    FakeBackendAdapter generic{BackendId::YtDlp, kYouTubeHost, genericStaging.path()};
    service.addAdapter(&douyin);
    service.addAdapter(&generic);

    douyin.scriptMediaTypeSupport(MediaType::Audio,
                                  TierSupport::unsupported(QStringLiteral("只下视频作品")));
    // 一次解析里混着两个平台的条目：youtube 那条走通用后端（音频没问题），
    // douyin 那条走专用后端（没有音频档）。
    generic.scriptResolution({candidate(), douyinCandidate()});
    QVERIFY(service.resolveUrl(kYouTubeUrl));
    QCOMPARE(service.resolvedEntries().size(), qsizetype{2});

    QCOMPARE(service.mediaTypeSupport(MediaType::Audio).supported, false);
    QCOMPARE(service.mediaTypeSupport(MediaType::Video).supported, true);
}

// 票 08 的验收项：临时区里出现写完的产物，它就进库——规范命名、同主名 sidecar、
// 去重键是文件哈希（产物没有 URL 与内容 ID）。
void TstApplicationService::weChatProductIsIngestedFromTheStagingDirectory()
{
    WeChatSeam seam;
    QVERIFY(seam.libraryDir.isValid() && seam.stagingDir.isValid());

    // 1761724800 = 2025-10-29T08:00:00Z。文件名是我们给上游的模板渲染出来的：
    // created_at~author~title（见 wechatoutput.h）。
    const QByteArray payload(4096, 'v');
    const auto ingested =
        seam.ingestProduct(QStringLiteral("1761724800~张三~今天的晚霞.mp4"), payload);
    QVERIFY2(ingested.has_value(), "临时区里的产物没入库");

    QCOMPARE(ingested->platform, platforms::kWeChatChannels);
    QCOMPARE(ingested->title, QStringLiteral("今天的晚霞"));
    QCOMPARE(ingested->author, QStringLiteral("张三"));
    QCOMPARE(ingested->uploadDate, std::optional{QDate({2025, 10, 29})});
    QCOMPARE(ingested->sizeBytes, std::optional<qint64>{payload.size()});
    QCOMPARE(ingested->mediaType, MediaType::Video);
    QCOMPARE(ingested->contentId.size(), 16);
    QCOMPARE(backendName(ingested->provenance->backend), QStringLiteral("wx_channels_download"));
    QCOMPARE(ingested->provenance->watermarkFree, true);

    // 规范命名：[平台] 作者 - 标题 [内容ID]，与其它两个后端同一个模板。
    const QFileInfo mediaFile(ingested->libraryPath);
    QCOMPARE(mediaFile.fileName(),
             QStringLiteral("[wxchannels] 张三 - 今天的晚霞 [%1].mp4").arg(ingested->contentId));
    QCOMPARE(mediaFile.dir().absolutePath(), QDir(seam.libraryDir.path()).absolutePath());
    // 是移走不是复制：临时区里不该留下第二份。
    QVERIFY(!QFileInfo::exists(
        QDir(seam.stagingDir.path()).filePath(QStringLiteral("1761724800~张三~今天的晚霞.mp4"))));

    const QJsonObject sidecar = readSidecar(*ingested);
    QCOMPARE(sidecar.value(QStringLiteral("platform")).toString(), platforms::kWeChatChannels);
    QCOMPARE(sidecar.value(QStringLiteral("contentId")).toString(), ingested->contentId);
    QCOMPARE(sidecar.value(QStringLiteral("fileName")).toString(), mediaFile.fileName());
    QCOMPARE(sidecar.value(QStringLiteral("author")).toString(), QStringLiteral("张三"));
    QCOMPARE(sidecar.value(QStringLiteral("uploadDate")).toString(),
             QStringLiteral("2025-10-29"));
    QCOMPARE(sidecar.value(QStringLiteral("provenance"))
                 .toObject()
                 .value(QStringLiteral("backend"))
                 .toString(),
             QStringLiteral("wx_channels_download"));
    // 产物没有平台上的地址与封面：sidecar 里不该凭空多出一个缩略图键
    //（缺字段整段省略，不填零值也不猜）。
    QVERIFY(!sidecar.contains(QStringLiteral("thumbnailUrl")));
}

// 入库的条目要能在重启后从库目录重建出来：视频号产物没有 sourceUrl 与缩略图，
// 但平台、内容 ID 与文件名三样齐全，重建不该把它当成"读不懂的 sidecar"丢掉。
void TstApplicationService::weChatEntrySurvivesALibraryRebuild()
{
    WeChatSeam seam;
    const auto ingested =
        seam.ingestProduct(QStringLiteral("1761724800~张三~今天的晚霞.mp4"), QByteArray(2048, 'v'));
    QVERIFY(ingested.has_value());

    MediaLibrary rebuilt(seam.libraryDir.path());
    rebuilt.rebuild();

    QCOMPARE(rebuilt.entries().size(), 1);
    const MediaEntry &entry = rebuilt.entries().first();
    QCOMPARE(entry.platform, platforms::kWeChatChannels);
    QCOMPARE(entry.contentId, ingested->contentId);
    QCOMPARE(entry.title, QStringLiteral("今天的晚霞"));
    QCOMPARE(entry.author, QStringLiteral("张三"));
    QCOMPARE(entry.uploadDate, std::optional{QDate({2025, 10, 29})});
    QCOMPARE(entry.libraryPath, ingested->libraryPath);
    QCOMPARE(entry.provenance->backend, BackendId::WxChannelsDownload);
}

// 合集信息进 sidecar（票 05 的验收项：两个分类 tab 要等它才有数据源）。
// 种类存名字不存下标，与其它持久化字段同一个理由：下标一改顺序，老 sidecar 就全读错。
void TstApplicationService::collectionInformationIsWrittenToTheSidecar()
{
    MainSeam seam;
    const auto ingested =
        seam.ingest(collectionCandidate(CollectionKind::Playlist, QStringLiteral("我的播放列表")));
    QVERIFY(ingested.has_value());

    const QJsonObject sidecar = readSidecar(*ingested);
    QVERIFY(!sidecar.isEmpty());
    const QJsonObject collection = sidecar.value(QStringLiteral("collection")).toObject();
    QCOMPARE(collection.value(QStringLiteral("kind")).toString(), QStringLiteral("playlist"));
    QCOMPARE(collection.value(QStringLiteral("title")).toString(), QStringLiteral("我的播放列表"));
    // 缺省整段省略（v0.6 票 02）：没有 ID/序号就不写这两个键，更不写 null——
    // 读侧「没有这个键」就是「后端没报」。
    QVERIFY(!collection.contains(QStringLiteral("id")));
    QVERIFY(!collection.contains(QStringLiteral("index")));

    // 有 ID/序号就写全。
    const auto withId = seam.ingest(collectionCandidate(CollectionKind::Playlist,
                                                        QStringLiteral("带 ID 的播放列表"),
                                                        QStringLiteral("idEntryId"),
                                                        QStringLiteral("PL123"),
                                                        7));
    QVERIFY(withId.has_value());
    const QJsonObject idCollection =
        readSidecar(*withId).value(QStringLiteral("collection")).toObject();
    QCOMPARE(idCollection.value(QStringLiteral("id")).toString(), QStringLiteral("PL123"));
    QCOMPARE(idCollection.value(QStringLiteral("index")).toInt(), 7);

    // 频道是同一段的另一个取值。
    const auto channel = seam.ingest(collectionCandidate(CollectionKind::Channel,
                                                         QStringLiteral("某频道"),
                                                         QStringLiteral("channelEntryId")));
    QVERIFY(channel.has_value());
    QCOMPARE(readSidecar(*channel)
                 .value(QStringLiteral("collection"))
                 .toObject()
                 .value(QStringLiteral("kind"))
                 .toString(),
             QStringLiteral("channel"));
}

// 重启只靠扫描库目录：合集信息读不回来，两个分类 tab 就会在重启后空掉。
void TstApplicationService::rebuiltEntryCarriesItsCollection()
{
    MainSeam seam;
    const MediaEntry scripted = fullyReportedCandidate();
    const auto ingested = seam.ingest(scripted);
    QVERIFY(ingested.has_value());

    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    QCOMPARE(restarted.library().entries().size(), qsizetype{1});

    const MediaEntry rebuilt = restarted.library().entries().first();
    QVERIFY(rebuilt.collection.has_value());
    QVERIFY(rebuilt.collection->kind == scripted.collection->kind);
    QCOMPARE(rebuilt.collection->title, scripted.collection->title);
    // ID 与序号（v0.6 票 02）写读往返一致：重启后按合集聚合与命名模板才有依据。
    QCOMPARE(rebuilt.collection->id, scripted.collection->id);
    QCOMPARE(rebuilt.collection->index, scripted.collection->index);
}

// 老 sidecar（v0.6 之前只有 kind/title）照常索引：新键缺席读回 nullopt，不猜、不报错。
void TstApplicationService::oldSidecarWithoutCollectionIdStillIndexes()
{
    MainSeam seam;
    const auto ingested =
        seam.ingest(collectionCandidate(CollectionKind::Playlist, QStringLiteral("老播放列表")));
    QVERIFY(ingested.has_value());

    WarningCollector warnings;
    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    const QByteArray why = warnings.messages().join(QStringLiteral("; ")).toUtf8();
    QVERIFY2(warnings.messages().isEmpty(), why.constData());

    QCOMPARE(restarted.library().entries().size(), qsizetype{1});
    const MediaEntry rebuilt = restarted.library().entries().first();
    QVERIFY(rebuilt.collection.has_value());
    QVERIFY(rebuilt.collection->kind == CollectionKind::Playlist);
    QCOMPARE(rebuilt.collection->title, QStringLiteral("老播放列表"));
    QVERIFY(!rebuilt.collection->id.has_value());
    QVERIFY(!rebuilt.collection->index.has_value());
}

// 新键读不懂只丢该键（v0.6 票 02）：与 kind 同一条政策——合集照旧、条目照索引、零警告。
// id 只认非空字符串，index 只认正整数（0 与 fps 同一条门）；另一个键不受牵连。
void TstApplicationService::unreadableCollectionIdOrIndexDropsOnlyThatKey()
{
    MainSeam seam;
    const auto ingested = seam.ingest(fullyReportedCandidate());
    QVERIFY(ingested.has_value());

    const auto rebuildWith = [&](const std::function<void(QJsonObject &)> &patch) {
        patchSidecar(ingested->libraryPath, [&](QJsonObject &sidecar) {
            QJsonObject collection = sidecar.value(QStringLiteral("collection")).toObject();
            patch(collection);
            sidecar.insert(QStringLiteral("collection"), collection);
        });
        const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
        return restarted.library().entries();
    };

    WarningCollector warnings;
    const auto expectOne = [&](const QList<MediaEntry> &entries,
                               const std::optional<QString> &id,
                               const std::optional<int> &index) {
        QCOMPARE(entries.size(), qsizetype{1});
        QCOMPARE(entries.first().contentId, kContentId);
        QVERIFY(entries.first().collection.has_value());
        QCOMPARE(entries.first().collection->title, QStringLiteral("Never Gonna Give You Up 合集"));
        QCOMPARE(entries.first().collection->id, id);
        QCOMPARE(entries.first().collection->index, index);
    };

    // id 写成数字 / 空串：丢 id，序号照旧。
    expectOne(rebuildWith([](QJsonObject &c) {
                  c.insert(QStringLiteral("id"), 123);
                  c.insert(QStringLiteral("index"), 42);
              }),
              std::nullopt, 42);
    expectOne(rebuildWith([](QJsonObject &c) {
                  c.insert(QStringLiteral("id"), QString());
                  c.insert(QStringLiteral("index"), 42);
              }),
              std::nullopt, 42);

    // index 写成字符串 / 0 / 负数：丢 index，id 照旧。
    for (const QJsonValue bad : {QJsonValue(QStringLiteral("7")), QJsonValue(0), QJsonValue(-3)}) {
        expectOne(rebuildWith([&](QJsonObject &c) {
                      c.insert(QStringLiteral("id"), QStringLiteral("PLnever123"));
                      c.insert(QStringLiteral("index"), bad);
                  }),
                  QStringLiteral("PLnever123"), std::nullopt);
    }

    const QByteArray why = warnings.messages().join(QStringLiteral("; ")).toUtf8();
    QVERIFY2(warnings.messages().isEmpty(), why.constData());
}

// 小数序号按没报（与 fps 同一条门）：QJsonValue::toInt 对非整数给默认值 0（Qt 6.8 文档），
// 手改 sidecar 写 2.9 读不懂只丢该键——钉住它，免得将来误以为会截断收下。
void TstApplicationService::fractionalCollectionIndexReadsAsUnreported()
{
    MainSeam seam;
    const auto ingested = seam.ingest(fullyReportedCandidate());
    QVERIFY(ingested.has_value());

    patchSidecar(ingested->libraryPath, [](QJsonObject &sidecar) {
        QJsonObject collection = sidecar.value(QStringLiteral("collection")).toObject();
        collection.insert(QStringLiteral("index"), 2.9);
        sidecar.insert(QStringLiteral("collection"), collection);
    });

    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    QCOMPARE(restarted.library().entries().size(), qsizetype{1});
    QVERIFY(!restarted.library().entries().first().collection->index.has_value());
}

// 认不出的合集种类只丢那一个字段，整条照索引。
//
// 这与 mediaType / provenance.backend 的待遇不同，是有意的：那两样决定「这条内容是什么、
// 由谁下的」，认不出就等于认不出这条条目；合集只是一个分类标签，为一个读不懂的标签把整条
// 库条目从索引里踢出去，界面上就等于「库目录里有这个文件、应用里找不到」——正是票 03 立的
// 「库目录是唯一事实来源」的反面。将来 kind 多一个取值时，老版本读到它也不该丢条目。
void TstApplicationService::unknownCollectionKindDropsOnlyThatField()
{
    MainSeam seam;
    const auto ingested =
        seam.ingest(collectionCandidate(CollectionKind::Playlist, QStringLiteral("我的播放列表")));
    QVERIFY(ingested.has_value());

    patchSidecar(ingested->libraryPath, [](QJsonObject &sidecar) {
        QJsonObject collection = sidecar.value(QStringLiteral("collection")).toObject();
        collection.insert(QStringLiteral("kind"), QStringLiteral("未来的某种合集"));
        sidecar.insert(QStringLiteral("collection"), collection);
    });

    WarningCollector warnings;
    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    const QByteArray why = warnings.messages().join(QStringLiteral("; ")).toUtf8();
    QVERIFY2(warnings.messages().isEmpty(), why.constData());

    QCOMPARE(restarted.library().entries().size(), qsizetype{1});
    const MediaEntry rebuilt = restarted.library().entries().first();
    QCOMPARE(rebuilt.contentId, kContentId);
    QCOMPARE(rebuilt.title, kTitle);
    QVERIFY(!rebuilt.collection.has_value());
}

// sidecar 里的 fps:0 读回按「没报」：与解析侧同一条门（0 fps 的视频不存在），
// 老版本/手改的 sidecar 写进 0 也不该在界面上显「0fps」。
void TstApplicationService::zeroFpsInSidecarReadsAsUnreported()
{
    MainSeam seam;
    const auto ingested = seam.ingest(fullyReportedCandidate());
    QVERIFY(ingested.has_value());

    patchSidecar(ingested->libraryPath, [](QJsonObject &sidecar) {
        sidecar.insert(QStringLiteral("fps"), 0);
    });

    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    QCOMPARE(restarted.library().entries().size(), qsizetype{1});
    QVERIFY(!restarted.library().entries().first().fps.has_value());
}

// 验收项 3：重跑同一个合集，已经在库里的条目报「已处理」。
// 这一条是「默认不勾选」的输入：勾选状态归界面那一层（与后端覆盖同一个分工——
// 服务层持有事实、模型持有选择），所以主接缝盯的是这个事实本身，
// 「已处理的行不勾」由 tst_entrylist 盯。
void TstApplicationService::entriesAlreadyInTheLibraryAreReportedProcessed()
{
    MainSeam seam;
    const MediaEntry first = candidate(kTitle, kAuthor, QStringLiteral("firstId"));
    const MediaEntry second = candidate(kTitle, kAuthor, QStringLiteral("secondId"));

    seam.adapter.scriptResolution({first, second});
    QVERIFY(seam.service.resolveUrl(first.sourceUrl));
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{2});
    // 一条都没入库时，两条都是新的。
    QCOMPARE(seam.service.resolvedEntries().at(0).processed, false);
    QCOMPARE(seam.service.resolvedEntries().at(1).processed, false);

    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, TierSelection{}));
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});

    // 重跑同一个合集：第一条已处理，第二条仍然是新的。
    QVERIFY(seam.service.resolveUrl(first.sourceUrl));
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{2});
    QCOMPARE(seam.service.resolvedEntries().at(0).processed, true);
    QCOMPARE(seam.service.resolvedEntries().at(1).processed, false);

    // 用户把库里那条删掉之后，它就不再是已处理的：这个标记跟着库走，不是一次性的记录。
    QVERIFY(seam.service.removeFromLibrary(seam.service.library().entries().first().libraryPath));
    QCOMPARE(seam.service.resolvedEntries().at(0).processed, false);
}

// 同一条内容的两个版本在库里各占一条（spec 故事 21），但「已处理」认的是去重键
//（平台 + 内容 ID，GLOSSARY.md）：只要有一个版本在库里，这个键就算已处理。
void TstApplicationService::secondVersionOfTheSameContentIsStillProcessed()
{
    MainSeam seam;
    const auto first = seam.ingest(candidate());
    QVERIFY(first.has_value());
    const auto second = seam.ingest(candidate());
    QVERIFY(second.has_value());
    QCOMPARE(seam.service.library().entries().size(), qsizetype{2});

    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
    QCOMPARE(seam.service.resolvedEntries().first().processed, true);

    // 删掉一个版本，键还在库里，仍然是已处理。
    QVERIFY(seam.service.removeFromLibrary(first->libraryPath));
    QCOMPARE(seam.service.resolvedEntries().first().processed, true);
}

// 验收项 2：一次批量下载，每条都入库、各自带 sidecar。
void TstApplicationService::downloadBatchIngestsEveryEntryWithItsOwnSidecar()
{
    MainSeam seam;
    QList<MediaEntry> batch;
    for (const QString &contentId : {QStringLiteral("one"),
                                     QStringLiteral("two"),
                                     QStringLiteral("three")}) {
        MediaEntry scripted = collectionCandidate(CollectionKind::Playlist,
                                                 QStringLiteral("我的播放列表"),
                                                 contentId);
        scripted.title = QStringLiteral("条目 %1").arg(contentId);
        batch.append(scripted);
    }
    seam.adapter.scriptResolution(batch);
    QVERIFY(seam.service.resolveUrl(batch.first().sourceUrl));

    const QSignalSpy libraryChanged{&seam.service, &ApplicationService::libraryChanged};
    // 勾了两条、留一条没勾：批量下的是用户勾的范围，不是解析出来的全部。
    const QList<DownloadRequest> selected{batch.at(0), batch.at(2)};
    QCOMPARE(seam.service.downloadBatch(selected, TierSelection{}).size(), 2);

    QCOMPARE(libraryChanged.size(), 2);
    QCOMPARE(seam.service.library().entries().size(), qsizetype{2});
    for (const MediaEntry &ingested : seam.service.library().entries()) {
        QVERIFY(QFileInfo::exists(ingested.libraryPath));
        QVERIFY(QFileInfo::exists(sidecarPathFor(ingested.libraryPath)));
        QVERIFY(ingested.collection.has_value());
        QCOMPARE(ingested.collection->title, QStringLiteral("我的播放列表"));
    }
    // 没勾的那一条没被下载：批量下的是用户勾的范围，不是解析出来的全部。
    const QStringList contentIds{seam.service.library().entries().at(0).contentId,
                                 seam.service.library().entries().at(1).contentId};
    QVERIFY(contentIds.contains(QStringLiteral("one")));
    QVERIFY(contentIds.contains(QStringLiteral("three")));
    QVERIFY(!contentIds.contains(QStringLiteral("two")));
}

// 全选一百条不能起一百个子进程：服务层排队，同时在飞的最多 kMaxConcurrentDownloads 条。
// 假适配器默认同步应答，所以要把下载挂住才看得见队列——holdDownload 与 holdResolution
// 是同一个手法。
void TstApplicationService::batchDownloadsRunThroughABoundedQueue()
{
    MainSeam seam;
    QStringList started;
    connect(&seam.service, &ApplicationService::downloadStarted, this,
            [&](const QString &, const QString &id) { started.append(id); });
    QList<MediaEntry> batch;
    for (int index = 0; index < 7; ++index)
        batch.append(candidate(kTitle, kAuthor, QStringLiteral("id%1").arg(index)));
    seam.adapter.scriptResolution(batch);
    QVERIFY(seam.service.resolveUrl(batch.first().sourceUrl));

    seam.adapter.holdDownload(true);
    QCOMPARE(seam.service.downloadBatch(requestsFor(batch), TierSelection{}).size(), 7);
    // 七条全部收下，但同时只有三条真起了进程。
    QCOMPARE(seam.adapter.startedDownloads(), 3);
    QCOMPARE(started, QStringList({"id0", "id1", "id2"}));

    // 完成一条，队列补一条上来；名额始终是三个，不会越补越多。
    seam.adapter.completeNextDownload();
    QCOMPARE(seam.adapter.startedDownloads(), 4);
    QCOMPARE(started.last(), "id3");
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});

    seam.adapter.completeNextDownload();
    QCOMPARE(seam.adapter.startedDownloads(), 5);
    QCOMPARE(seam.service.library().entries().size(), qsizetype{2});

    // 剩下的排队条目在库变动之后仍在队列里：一次入库不该把整批冲掉。
    while (seam.adapter.hasHeldDownloads())
        seam.adapter.completeNextDownload();
    QCOMPARE(seam.service.library().entries().size(), qsizetype{7});
    // 七条都真跑过了，没有哪一条被队列吞掉。
    QCOMPARE(seam.adapter.startedDownloads(), 7);
}

// 接不了的后端不算收下：批量里混进一条没有后端能下的，那一条不进队列，其余照下。
void TstApplicationService::downloadBatchSkipsEntriesNoAdapterAccepts()
{
    MainSeam seam;
    MediaEntry foreign = candidate();
    foreign.platform = QStringLiteral("vimeo");
    foreign.contentId = QStringLiteral("148751763");
    foreign.sourceUrl = QUrl{QStringLiteral("https://vimeo.com/148751763")};

    seam.adapter.scriptResolution({candidate(), foreign});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    QCOMPARE(seam.service.downloadBatch(requestsFor({candidate(), foreign}), TierSelection{})
                     .size(),
             1);
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    QCOMPARE(seam.service.library().entries().first().contentId, kContentId);
}

// 批量在飞的时候用户粘了新链接：解析结果被换掉，但已经在跑与还在排队的那些下载
// 仍然要入库——产物是它们下出来的，不能因为列表换了就丢在临时区里、行还停在下载中。
void TstApplicationService::batchInProgressStillIngestsAfterANewResolve()
{
    MainSeam seam;
    QList<MediaEntry> batch;
    for (const QString &contentId : {QStringLiteral("one"), QStringLiteral("two")})
        batch.append(candidate(kTitle, kAuthor, contentId));
    seam.adapter.scriptResolution(batch);
    QVERIFY(seam.service.resolveUrl(batch.first().sourceUrl));

    seam.adapter.holdDownload(true);
    QCOMPARE(seam.service.downloadBatch(requestsFor(batch), TierSelection{}).size(), 2);
    QVERIFY(seam.service.library().entries().isEmpty());

    // 新链接把解析结果换成另一条内容：老的两条从列表里消失，但下载还在飞。
    const MediaEntry unrelated = candidate(QStringLiteral("别的"), kAuthor, QStringLiteral("other"));
    seam.adapter.scriptResolution({unrelated});
    QVERIFY(seam.service.resolveUrl(unrelated.sourceUrl));
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});

    seam.adapter.completeNextDownload();
    seam.adapter.completeNextDownload();

    // 两条老产物都入库了，而不是躺在临时区里没人认。
    QCOMPARE(seam.service.library().entries().size(), qsizetype{2});
    const QStringList contentIds{seam.service.library().entries().at(0).contentId,
                                 seam.service.library().entries().at(1).contentId};
    QVERIFY(contentIds.contains(QStringLiteral("one")));
    QVERIFY(contentIds.contains(QStringLiteral("two")));
    QCOMPARE(QDir(seam.stagingDir.path()).entryList(QDir::Files).size(), 0);
}

// 验收项 4 的另一半：重跑同一个合集时，界面上的默认勾选是空的（已处理的解析条目被库行
// 吸收，库行不可勾），于是「下载所选」一条都不下，库里不会多出第二个文件。
void TstApplicationService::rerunningTheSameCollectionIngestsNothingNew()
{
    MainSeam seam;
    const QList<MediaEntry> collection{candidate(kTitle, kAuthor, QStringLiteral("one")),
                                       candidate(kTitle, kAuthor, QStringLiteral("two"))};

    seam.adapter.scriptResolution(collection);
    QVERIFY(seam.service.resolveUrl(collection.first().sourceUrl));
    QCOMPARE(seam.service.downloadBatch(requestsFor(collection), TierSelection{}).size(), 2);
    QCOMPARE(seam.service.library().entries().size(), qsizetype{2});
    const qsizetype filesAfterFirstRun = QDir(seam.libraryDir.path()).entryList(QDir::Files).size();
    QCOMPARE(filesAfterFirstRun, qsizetype{4});

    // 重跑：全部已处理 → 默认勾选为空 → 什么都不下。
    QVERIFY(seam.service.resolveUrl(collection.first().sourceUrl));
    QVERIFY(std::ranges::all_of(seam.service.resolvedEntries(),
                                [](const RoutedEntry &routed) { return routed.processed; }));
    QVERIFY(seam.service.downloadBatch({}, TierSelection{}).isEmpty());

    QCOMPARE(seam.service.library().entries().size(), qsizetype{2});
    QCOMPARE(QDir(seam.libraryDir.path()).entryList(QDir::Files).size(), filesAfterFirstRun);
}

// 票 08 留下的决定：哈希命中就跳过入库。同一条视频号内容重复下载（同一批字节）
// 不再产生第二条条目——「去重键命中时不产生第二个文件」这条验收项说的就是它。
// 临时区里那份重复文件要删掉：留着它每次启动重扫都会被再报一次，而它对用户没有任何用处
//（库里已经有一份字节完全相同的）。
void TstApplicationService::identicalBytesFromTheProxyAreNotIngestedTwice()
{
    WeChatSeam seam;
    const QByteArray payload(1024, 'v');
    const QString fileName = QStringLiteral("1761724800~张三~今天的晚霞.mp4");

    const auto first = seam.ingestProduct(fileName, payload);
    QVERIFY(first.has_value());
    QCOMPARE(seam.service.library().entries().size(), 1);

    // 同一条内容再下一次：上一次的文件已经被移走了，所以临时区里又是同一个名字。
    const auto second = seam.ingestProduct(fileName, payload, 500);
    QVERIFY(!second.has_value());

    QCOMPARE(seam.service.library().entries().size(), 1);
    QCOMPARE(seam.service.library().entries().first().libraryPath, first->libraryPath);
    // 库里只有一个媒体文件与它的 sidecar，临时区里那份重复的也收掉了。
    QCOMPARE(QDir(seam.libraryDir.path()).entryList(QDir::Files).size(), 2);
    QCOMPARE(QDir(seam.stagingDir.path()).entryList(QDir::Files).size(), 0);
}

// 字节不同就不是同一条内容（微信的去重键是文件哈希），照入库：
// 在微信里选了另一个清晰度下来的那一份，用户是要的。
void TstApplicationService::differentBytesFromTheProxyBecomeASecondEntry()
{
    WeChatSeam seam;
    const QString fileName = QStringLiteral("1761724800~张三~今天的晚霞.mp4");

    const auto first = seam.ingestProduct(fileName, QByteArray(1024, 'v'));
    QVERIFY(first.has_value());
    const auto second = seam.ingestProduct(fileName, QByteArray(2048, 'w'));
    QVERIFY(second.has_value());

    QCOMPARE(seam.service.library().entries().size(), 2);
    QVERIFY(first->contentId != second->contentId);
    QVERIFY(first->libraryPath != second->libraryPath);
}

// 库条目被删掉之后，同一批字节再进来就该重新入库：跳过是「库里已经有一份」的结果，
// 不是一次性的黑名单。
void TstApplicationService::proxyArtifactIsIngestedAgainAfterTheLibraryEntryIsRemoved()
{
    WeChatSeam seam;
    const QByteArray payload(1024, 'v');
    const QString fileName = QStringLiteral("1761724800~张三~今天的晚霞.mp4");

    const auto first = seam.ingestProduct(fileName, payload);
    QVERIFY(first.has_value());
    QVERIFY(seam.service.removeFromLibrary(first->libraryPath));
    QCOMPARE(seam.service.library().entries().size(), 0);

    const auto again = seam.ingestProduct(fileName, payload);
    QVERIFY(again.has_value());
    QCOMPARE(seam.service.library().entries().size(), 1);
    QCOMPARE(again->contentId, first->contentId);
}

// v0.3 票 03 判定：Smart Mode 领走全部未处理条目——单条、多条、带合集、直投载体行
// 一视同仁；已处理（去重键已在库）不领，与批量勾选「已处理行不可勾」同一口径。零条空表。
void TstApplicationService::smartModeRequestsTakesEveryUnprocessedEntry()
{
    const RoutedEntry single{candidate()};
    const RoutedEntry second{candidate(kTitle, kAuthor, QStringLiteral("b"))};
    const RoutedEntry fromCollection{
        collectionCandidate(CollectionKind::Playlist, QStringLiteral("只有一个视频的播放列表"))};
    RoutedEntry carrier{douyinCandidate()};
    carrier.urlOnly = true;
    RoutedEntry processed{candidate()};
    processed.processed = true;

    QCOMPARE(smartModeRequests({single}).size(), qsizetype{1});
    QCOMPARE(smartModeRequests({single, second}).size(), qsizetype{2});
    QCOMPARE(smartModeRequests({fromCollection}).size(), qsizetype{1});
    QCOMPARE(smartModeRequests({carrier}).size(), qsizetype{1});
    QCOMPARE(smartModeRequests({processed}).size(), qsizetype{0});
    QCOMPARE(smartModeRequests({processed, second}).size(), qsizetype{1});
    QCOMPARE(smartModeRequests({processed, second}).first().entry.contentId, QStringLiteral("b"));
    QVERIFY(smartModeRequests({}).isEmpty());
    // backend 传 nullopt：自动入队时还没有行，也就没有「覆盖」可言，由服务层按路由表决定。
    QVERIFY(!smartModeRequests({single}).first().backend.has_value());
}

// 开关开：解析收尾即自动入队，走 downloadBatch 同一条路——排队、并发上限、专用后端优先与
// 回退、失败态、入库与 sidecar 全部照旧。挂住下载才看得见「在队列里」：起了一个子进程。
void TstApplicationService::smartModeOnQueuesTheSingleVideo()
{
    MainSeam seam;
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    seam.adapter.holdDownload(true);

    const QList<DownloadRequest> requests =
        smartRequests(true, seam.service.resolvedEntries());
    QCOMPARE(requests.size(), 1);
    QCOMPARE(seam.service.downloadBatch(requests, TierSelection{}).size(), 1);

    QCOMPARE(seam.adapter.startedDownloads(), 1);
    QVERIFY(seam.service.library().entries().isEmpty());
}

// 开关关：判定给出空表，一条都不入队，完整回到今天的两步流——那一条还在解析结果里等着
// 用户手动下载，行上「出处」那一格的覆盖入口也还在。
void TstApplicationService::smartModeOffLeavesTheSingleVideoPending()
{
    MainSeam seam;
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    seam.adapter.holdDownload(true);

    QVERIFY(smartRequests(false, seam.service.resolvedEntries()).isEmpty());
    QCOMPARE(seam.adapter.startedDownloads(), 0);
    QVERIFY(seam.service.library().entries().isEmpty());
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
}

// v0.3 票 03 反转「合集永远两步」（ADR-0009 修订）：开关开着时合集解析完去重后全入队，
// 只有一个视频的播放列表也不再豁免——collection 有值照样直下。
void TstApplicationService::smartModeOnQueuesTheWholeCollection()
{
    MainSeam seam;
    seam.adapter.holdDownload(true);

    const QList<MediaEntry> batch{
        collectionCandidate(CollectionKind::Playlist, QStringLiteral("合集"), QStringLiteral("one")),
        collectionCandidate(CollectionKind::Playlist, QStringLiteral("合集"), QStringLiteral("two"))};
    seam.adapter.scriptResolution(batch);
    QVERIFY(seam.service.resolveUrl(batch.first().sourceUrl));

    const QList<DownloadRequest> requests =
        smartRequests(true, seam.service.resolvedEntries());
    QCOMPARE(requests.size(), qsizetype{2});
    QCOMPARE(seam.service.downloadBatch(requests, TierSelection{}).size(), qsizetype{2});
    QCOMPARE(seam.adapter.startedDownloads(), 2);

    seam.adapter.scriptResolution(
        {collectionCandidate(CollectionKind::Playlist, QStringLiteral("单视频播放列表"))});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    QCOMPARE(smartRequests(true, seam.service.resolvedEntries()).size(), qsizetype{1});
}

// 去重口径：去重键已在库的条目不自动入队——重粘已在库的链接不再悄悄重下
//（旧单视频判定不看 processed，v0.3 票 03 统一到批量勾选「已处理行不可勾」的口径）。
void TstApplicationService::smartModeSkipsProcessedEntries()
{
    MainSeam seam;
    const auto ingested = ingestThroughService(seam.service, seam.adapter, candidate());
    QVERIFY(ingested.has_value());

    seam.adapter.holdDownload(true);
    seam.adapter.scriptResolution({candidate(), candidate(kTitle, kAuthor, QStringLiteral("fresh"))});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    const QList<RoutedEntry> &entries = seam.service.resolvedEntries();
    QCOMPARE(entries.size(), qsizetype{2});
    QVERIFY(entries.at(0).processed);
    const QList<DownloadRequest> requests = smartRequests(true, entries);
    QCOMPARE(requests.size(), qsizetype{1});
    QCOMPARE(requests.first().entry.contentId, QStringLiteral("fresh"));
}

// 抖音单条：解析走通用后端，但自动下载按路由表落到专用后端上，出处徽章显示 douyin-downloader
// 而不是 yt-dlp。backend 传 nullopt（此刻没有行、没有覆盖可言），路由由服务层决定。
void TstApplicationService::smartModeDownloadedDouyinSingleVideoRoutesToTheSpecializedBackend()
{
    DouyinSeam seam;
    seam.specialized.scriptResolution({douyinCandidate()});
    seam.generic.scriptResolution({douyinCandidate()});
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));

    const QList<DownloadRequest> requests =
        smartRequests(true, seam.service.resolvedEntries());
    QCOMPARE(requests.size(), 1);
    QVERIFY(!requests.first().backend.has_value());
    QCOMPARE(seam.service.downloadBatch(requests, TierSelection{}).size(), 1);

    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    const MediaEntry ingested = seam.service.library().entries().first();
    QVERIFY(ingested.provenance.has_value());
    QCOMPARE(backendName(ingested.provenance->backend), kDouyinBackendName);
    QCOMPARE(ingested.provenance->watermarkFree, true);
}

// 票 18 / v0.3 票 03 判定：需要挑选的解析结果才开解析窗。开关开着时未处理行全被直下领走
//（单条 / 合集一视同仁），不开窗；关着时全开（一行也是批次）；全已处理（无行可领）开着也开
// ——「都已在库」是用户该看到的信息；直投载体行永不进窗；零条 / 失败也开——空态与失败原因住窗口里。
void TstApplicationService::resolveOpensWindowOnlyForPickableResults()
{
    const RoutedEntry single{candidate()};
    const RoutedEntry fromCollection{
        collectionCandidate(CollectionKind::Playlist, QStringLiteral("合集"))};
    RoutedEntry carrier{douyinCandidate()};
    carrier.urlOnly = true;
    RoutedEntry processed{candidate()};
    processed.processed = true;

    QVERIFY(!resolveOpensWindow({fromCollection}, true));
    QVERIFY(!resolveOpensWindow(
        {single, RoutedEntry{candidate(kTitle, kAuthor, QStringLiteral("b"))}}, true));
    QVERIFY(!resolveOpensWindow({single}, true));

    QVERIFY(resolveOpensWindow({fromCollection}, false));
    QVERIFY(resolveOpensWindow({single}, false));

    QVERIFY(resolveOpensWindow({processed}, true));
    QVERIFY(!resolveOpensWindow({processed, single}, true));

    QVERIFY(!resolveOpensWindow({carrier}, true));
    QVERIFY(!resolveOpensWindow({carrier}, false));

    QVERIFY(resolveOpensWindow({}, true));
    QVERIFY(resolveOpensWindow({}, false));
}

// 直投在解析开始之前就认得出来：承担解析的是路由顺序里第一个 canResolve 的适配器，
// 它自己声明 resolve() 产出的是不是 URL-only 载体行。路由表覆盖回 yt-dlp 就回到元数据解析。
void TstApplicationService::directInjectionIsKnownBeforeTheResolveStarts()
{
    DirectInjectSeam seam;
    QVERIFY(seam.service.resolveIsDirectInjection(kDouyinUrl));
    QVERIFY(!seam.service.resolveIsDirectInjection(kYouTubeUrl));

    seam.service.setRouteDefault(kDouyinPlatform, BackendId::YtDlp);
    QVERIFY(!seam.service.resolveIsDirectInjection(kDouyinUrl));
}

// 载体行的 urlOnly 标记由服务层打：直投解析出来的那一条是 true，元数据解析出来的是 false。
// AppSession 靠它把载体行分进主列表而不是解析窗。
void TstApplicationService::carrierEntriesAreMarkedUrlOnly()
{
    DirectInjectSeam seam;
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
    QVERIFY(seam.service.resolvedEntries().first().urlOnly);

    seam.service.setRouteDefault(kDouyinPlatform, BackendId::YtDlp);
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
    QVERIFY(!seam.service.resolvedEntries().first().urlOnly);
}

// ---- 票 20：首帧兜底缩略图（ADR-0012）----

// 发现靠命名约定：rebuild 扫到 sidecar 时顺手看同主名 .jpg 在不在，在就填本地缩略图字段。
// 没有 jpg 的条目字段留空——不猜、不报错。
void TstApplicationService::rebuildDiscoversSameStemFirstFrameJpeg()
{
    MainSeam seam;
    const auto withJpeg = seam.ingest(candidate());
    QVERIFY(withJpeg.has_value());
    const auto withoutJpeg = seam.ingest(candidate(kTitle, kAuthor, QStringLiteral("otherId")));
    QVERIFY(withoutJpeg.has_value());
    plantFirstFrameJpeg(withJpeg->libraryPath);

    MediaLibrary rebuilt(seam.libraryDir.path());
    rebuilt.rebuild();
    QCOMPARE(rebuilt.entries().size(), qsizetype{2});
    for (const MediaEntry &entry : rebuilt.entries()) {
        if (entry.libraryPath == withJpeg->libraryPath)
            QCOMPARE(entry.localThumbnailPath, firstFramePathFor(withJpeg->libraryPath));
        else
            QVERIFY(entry.localThumbnailPath.isEmpty());
    }

    // 约定是公开契约：抽帧的产出落点与删除都由同一个函数推导。
    QCOMPARE(libraryThumbnailPath(withJpeg->libraryPath),
             firstFramePathFor(withJpeg->libraryPath));
}

// sidecar 零改动：jpg 的出现不改 sidecar 一个字节，sidecar 里也不多出本地路径键——
// 机器特定的绝对路径不进 sidecar（「拷到另一台机器也不会瞎」的既有原则）。
void TstApplicationService::firstFrameJpegLeavesSidecarBytesUntouched()
{
    MainSeam seam;
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());

    QFile sidecarFile(sidecarPathFor(ingested->libraryPath));
    QVERIFY(sidecarFile.open(QIODevice::ReadOnly));
    const QByteArray before = sidecarFile.readAll();
    sidecarFile.close();

    plantFirstFrameJpeg(ingested->libraryPath);
    MediaLibrary rebuilt(seam.libraryDir.path());
    rebuilt.rebuild();

    QVERIFY(sidecarFile.open(QIODevice::ReadOnly));
    QCOMPARE(sidecarFile.readAll(), before);
    sidecarFile.close();

    const QJsonObject sidecar = readSidecar(*ingested);
    QVERIFY(!sidecar.contains(QStringLiteral("localThumbnailPath")));
    QVERIFY(!sidecar.contains(QStringLiteral("thumbnailPath")));
}

// 删除三件一起删：媒体 + sidecar + 首帧图。
void TstApplicationService::removingAnEntryDeletesTheFirstFrameJpegToo()
{
    MainSeam seam;
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());
    plantFirstFrameJpeg(ingested->libraryPath);

    QVERIFY(seam.service.removeFromLibrary(ingested->libraryPath));
    QVERIFY(!QFileInfo::exists(ingested->libraryPath));
    QVERIFY(!QFileInfo::exists(sidecarPathFor(ingested->libraryPath)));
    QVERIFY(!QFileInfo::exists(firstFramePathFor(ingested->libraryPath)));
    QCOMPARE(QDir(seam.libraryDir.path()).entryList(QDir::Files).size(), 0);
}

// jpg 删不掉不算失败：孤儿 jpg 不影响索引，媒体 + sidecar 的既有删除语义一字不改。
// Windows 上开着句柄的文件删不掉，拿它造「删不掉」。
void TstApplicationService::undeletableJpegDoesNotFailTheRemoval()
{
    MainSeam seam;
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());
    plantFirstFrameJpeg(ingested->libraryPath);

    QFile lock(firstFramePathFor(ingested->libraryPath));
    QVERIFY(lock.open(QIODevice::ReadOnly));

    QVERIFY(seam.service.removeFromLibrary(ingested->libraryPath));
    QVERIFY(seam.service.library().entries().isEmpty());
    QVERIFY(!QFileInfo::exists(ingested->libraryPath));
    QVERIFY(!QFileInfo::exists(sidecarPathFor(ingested->libraryPath)));
    QVERIFY(QFileInfo::exists(firstFramePathFor(ingested->libraryPath)));
    lock.close();

    // 孤儿 jpg 不会被重建带回来：没有 sidecar 的文件不进索引。
    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    QVERIFY(restarted.library().entries().isEmpty());
}

// 媒体被占用时整条留着：首帧图也跟着原样不动（三件是一体的）。
void TstApplicationService::lockedMediaFileKeepsTheFirstFrameJpegToo()
{
    MainSeam seam;
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());
    plantFirstFrameJpeg(ingested->libraryPath);

    QFile lock(ingested->libraryPath);
    QVERIFY(lock.open(QIODevice::ReadOnly));
    QVERIFY(!seam.service.removeFromLibrary(ingested->libraryPath));
    lock.close();

    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    QVERIFY(QFileInfo::exists(ingested->libraryPath));
    QVERIFY(QFileInfo::exists(sidecarPathFor(ingested->libraryPath)));
    QVERIFY(QFileInfo::exists(firstFramePathFor(ingested->libraryPath)));
}

// 抽完帧登记到对应条目上：只改内存索引，不写 sidecar。条目已不在索引（抽帧期间被删）
// 时返回 false，调用方据此不发通知。
void TstApplicationService::setLocalThumbnailPathUpdatesOnlyTheIndexedEntry()
{
    MainSeam seam;
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());

    MediaLibrary rebuilt(seam.libraryDir.path());
    rebuilt.rebuild();
    const QString jpgPath = firstFramePathFor(ingested->libraryPath);
    QVERIFY(rebuilt.setLocalThumbnailPath(ingested->libraryPath, jpgPath));
    QCOMPARE(rebuilt.entries().first().localThumbnailPath, jpgPath);
    QVERIFY(!rebuilt.setLocalThumbnailPath(QStringLiteral("C:/gone.mp4"), jpgPath));

    QFile sidecarFile(sidecarPathFor(ingested->libraryPath));
    QVERIFY(sidecarFile.open(QIODevice::ReadOnly));
    QVERIFY(!QJsonDocument::fromJson(sidecarFile.readAll())
                 .object()
                 .contains(QStringLiteral("localThumbnailPath")));
}

// 抽帧判据（票 21 翻转）：视频 + 已入库 + 本地缺图。不再看有没有远端——有远端但封面
// 抓失败的行也要首帧顶上。音频、未入库的、已有本地图的都不抽。
void TstApplicationService::firstFrameIsForIngestedVideoMissingLocalThumbnail()
{
    MediaEntry eligible;
    eligible.libraryPath = QStringLiteral("C:/lib/video.mp4");
    QVERIFY(ThumbnailExtractor::needsFirstFrame(eligible));

    MediaEntry audio = eligible;
    audio.mediaType = MediaType::Audio;
    QVERIFY(!ThumbnailExtractor::needsFirstFrame(audio));

    MediaEntry withRemote = eligible;
    withRemote.thumbnailUrl = QUrl{QStringLiteral("https://cdn.example/cover.jpg")};
    QVERIFY(ThumbnailExtractor::needsFirstFrame(withRemote));

    MediaEntry notIngested;
    QVERIFY(!ThumbnailExtractor::needsFirstFrame(notIngested));

    MediaEntry alreadyHasLocal = eligible;
    alreadyHasLocal.localThumbnailPath = QStringLiteral("C:/lib/video.jpg");
    QVERIFY(!ThumbnailExtractor::needsFirstFrame(alreadyHasLocal));
}

// 一条命令连抽带缩：字面第 0 帧（-frames:v 1）、宽 320px 等比（scale=320:-2）、
// 输出 JPEG 落在同主名路径上，覆盖旧产出（-y）。
void TstApplicationService::ffmpegCommandGrabsFrameZeroScaledTo320()
{
    const QString media = QStringLiteral("C:/lib/video.mp4");
    const QString jpg = QStringLiteral("C:/lib/video.jpg");
    const QStringList args = ThumbnailExtractor::ffmpegArguments(media, jpg);

    QCOMPARE(args.last(), jpg);
    QVERIFY(args.contains(QStringLiteral("-y")));
    const int inputIndex = args.indexOf(QStringLiteral("-i"));
    QVERIFY(inputIndex >= 0);
    QCOMPARE(args.at(inputIndex + 1), media);
    const int framesIndex = args.indexOf(QStringLiteral("-frames:v"));
    QVERIFY(framesIndex >= 0);
    QCOMPARE(args.at(framesIndex + 1), QStringLiteral("1"));
    const int scaleIndex = args.indexOf(QStringLiteral("-vf"));
    QVERIFY(scaleIndex >= 0);
    QCOMPARE(args.at(scaleIndex + 1), QStringLiteral("scale=320:-2"));
}

// ffmpeg 缺失时静默缺席：入库照常（条目先登记、行先出现），不产生 jpg、不标失败。
void TstApplicationService::ingestWithoutFfmpegRegistersTheEntryWithoutAThumbnail()
{
    MainSeam seam;
    seam.service.setFfmpegPath(QString());
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());
    QVERIFY(ingested->localThumbnailPath.isEmpty());
    QCOMPARE(QDir(seam.libraryDir.path()).entryList(QDir::Files).size(), 2);
}

// ---- 票 21：解析时下载封面（ADR-0013）----

namespace {
const QUrl kCoverUrl{QStringLiteral("https://i.ytimg.com/vi/dQw4w9WgXcQ/maxres.jpg")};
} // namespace

// 解析结果一到就抓封面：带远端的条目下载、落进临时区，已解析行随即带上本地封面路径。
void TstApplicationService::resolveFetchesCoverIntoStagingForResolvedRow()
{
    CoverSeam seam;
    MediaEntry scripted = candidate();
    scripted.thumbnailUrl = kCoverUrl;
    seam.transfer.script(kCoverUrl, coverJpegBytes());
    seam.adapter.scriptResolution({scripted});

    QVERIFY(seam.service.resolveUrl(scripted.sourceUrl));

    QCOMPARE(seam.transfer.requested().size(), 1);
    const MediaEntry resolved = seam.service.resolvedEntries().first().entry;
    QVERIFY(!resolved.localThumbnailPath.isEmpty());
    QVERIFY(resolved.localThumbnailPath.startsWith(seam.cacheDir.path()));
    QVERIFY(QFileInfo::exists(resolved.localThumbnailPath));
    QCOMPARE(QImage(resolved.localThumbnailPath).width(), 320);
}

// 后端没报远端封面：不发起任何请求，已解析行也不带本地封面（微信、抖音直投的形状）。
void TstApplicationService::resolveDoesNotFetchWhenNoRemoteCover()
{
    CoverSeam seam;
    seam.adapter.scriptResolution({candidate()});

    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    QVERIFY(seam.transfer.requested().isEmpty());
    QVERIFY(seam.service.resolvedEntries().first().entry.localThumbnailPath.isEmpty());
}

// 入库转正：临时区的封面写成与媒体同主名的 jpg、登记到库条目，临时区那份随之移走。
void TstApplicationService::ingestPromotesStagedCoverToLibraryJpeg()
{
    CoverSeam seam;
    MediaEntry scripted = candidate();
    scripted.thumbnailUrl = kCoverUrl;
    seam.transfer.script(kCoverUrl, coverJpegBytes());
    seam.adapter.scriptResolution({scripted});
    QVERIFY(seam.service.resolveUrl(scripted.sourceUrl));
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));

    const MediaEntry ingested = seam.service.library().entries().first();
    const QString jpg = firstFramePathFor(ingested.libraryPath);
    QCOMPARE(ingested.localThumbnailPath, jpg);
    QVERIFY(QFileInfo::exists(jpg));
    QCOMPARE(QImage(jpg).width(), 320);
    // 临时区那份已转正移走，不留孤儿。
    QCOMPARE(QDir(seam.cacheDir.path()).entryList(QDir::Files).size(), 0);
}

// 封面抓失败也照常入库，且这一行落进首帧兜底的判据（有远端不再是豁免理由）。
void TstApplicationService::ingestWithoutStagedCoverQueuesFirstFrameEvenWithRemote()
{
    CoverSeam seam;
    MediaEntry scripted = candidate();
    scripted.thumbnailUrl = kCoverUrl;
    seam.transfer.scriptError(kCoverUrl, QStringLiteral("HTTP 404"));
    seam.adapter.scriptResolution({scripted});
    QVERIFY(seam.service.resolveUrl(scripted.sourceUrl));
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));

    const MediaEntry ingested = seam.service.library().entries().first();
    QVERIFY(ingested.localThumbnailPath.isEmpty());
    QVERIFY(ThumbnailExtractor::needsFirstFrame(ingested));
}

// 重解析升级：已在库的条目（首帧顶上了）重新解析、封面抓到，库里的同主名 jpg 被覆盖成封面。
void TstApplicationService::reResolveUpgradesExistingLibraryCover()
{
    CoverSeam seam;
    // 第一次：封面失败 → 入库 → 手动种一张首帧 jpg 并登记（模拟抽帧器落盘）。
    MediaEntry scripted = candidate();
    scripted.thumbnailUrl = kCoverUrl;
    seam.transfer.scriptError(kCoverUrl, QStringLiteral("HTTP 404"));
    seam.adapter.scriptResolution({scripted});
    QVERIFY(seam.service.resolveUrl(scripted.sourceUrl));
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));
    const MediaEntry ingested = seam.service.library().entries().first();
    const QString jpg = firstFramePathFor(ingested.libraryPath);
    // 种一张首帧 jpg 在盘上（模拟抽帧器已落盘）：重解析抓到封面后它该被覆盖。
    plantFirstFrameJpeg(ingested.libraryPath);
    const QByteArray firstFrameBytes = [&] {
        QFile f(jpg);
        f.open(QIODevice::ReadOnly);
        return f.readAll();
    }();

    // 第二次：同一条重新解析，这次封面抓到了 → 覆盖库里的首帧 jpg。
    seam.transfer.script(kCoverUrl, coverJpegBytes());
    seam.adapter.scriptResolution({scripted});
    QVERIFY(seam.service.resolveUrl(scripted.sourceUrl));

    QFile upgraded(jpg);
    QVERIFY(upgraded.open(QIODevice::ReadOnly));
    const QByteArray nowBytes = upgraded.readAll();
    QVERIFY(nowBytes != firstFrameBytes);
    QCOMPARE(QImage(jpg).width(), 320);
    QCOMPARE(seam.service.library().entries().first().localThumbnailPath, jpg);
}

// 封面转正不改 sidecar 一个字节（命名约定发现，不靠登记）。
void TstApplicationService::coverPromotionLeavesSidecarBytesUntouched()
{
    CoverSeam seam;
    MediaEntry scripted = candidate();
    scripted.thumbnailUrl = kCoverUrl;
    seam.transfer.script(kCoverUrl, coverJpegBytes());
    seam.adapter.scriptResolution({scripted});
    QVERIFY(seam.service.resolveUrl(scripted.sourceUrl));
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));

    const MediaEntry ingested = seam.service.library().entries().first();
    const QJsonObject sidecar = readSidecar(ingested);
    QVERIFY(!sidecar.contains(QStringLiteral("localThumbnailPath")));
    QCOMPARE(sidecar.value(QStringLiteral("thumbnailUrl")).toString(), kCoverUrl.toString());
}

// 抽帧判据翻转：有远端但本地缺图的已入库视频也要抽首帧（不再看有没有远端）。
void TstApplicationService::firstFrameCriterionNowIgnoresRemoteThumbnail()
{
    MediaEntry withRemote;
    withRemote.libraryPath = QStringLiteral("C:/lib/video.mp4");
    withRemote.thumbnailUrl = QUrl{QStringLiteral("https://cdn.example/cover.jpg")};
    QVERIFY(ThumbnailExtractor::needsFirstFrame(withRemote));

    withRemote.localThumbnailPath = QStringLiteral("C:/lib/video.jpg");
    QVERIFY(!ThumbnailExtractor::needsFirstFrame(withRemote));
}

// ---- 票 22：下载后转码/转封装（ADR-0014）----

// 保持原样（默认）：ffmpeg 在也不进转换队列，现有行为一字不变。
void TstApplicationService::keepFormatIngestsWithoutConversion()
{
    FormatSeam seam;
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    const QSignalSpy queued{&seam.service, &ApplicationService::conversionQueued};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));
    QCOMPARE(queued.size(), 0);
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{0});
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
}

// 选了目标格式：产物先进转换队列（行显等待转换），转换收尾才入库。
void TstApplicationService::videoConversionDefersIngestUntilFinished()
{
    FormatSeam seam;
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    const QSignalSpy queued{&seam.service, &ApplicationService::conversionQueued};
    const QSignalSpy libraryChanged{&seam.service, &ApplicationService::libraryChanged};
    const FormatSelection format{ContainerFormat::Mp4, VideoCodec::H264};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}, std::nullopt, format));

    QCOMPARE(queued.size(), 1);
    QCOMPARE(seam.service.library().entries().size(), qsizetype{0});
    QCOMPARE(libraryChanged.size(), 0);
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{1});
    const ConversionJob job = seam.transcoder.jobs.first();
    QCOMPARE(job.platform, kPlatform);
    QCOMPARE(job.contentId, kContentId);
    QCOMPARE(job.format.container, ContainerFormat::Mp4);
    QCOMPARE(job.format.codec, VideoCodec::H264);
    QCOMPARE(job.inputPath,
             QDir(seam.stagingDir.path()).absoluteFilePath(kContentId + QStringLiteral(".mp4")));

    // 转换成功：入库的是转换产物（扩展名随目标封装），不是原临时文件。
    const QString output =
        QDir(seam.stagingDir.path()).absoluteFilePath(QStringLiteral("converted.mkv"));
    QFile outputFile(output);
    QVERIFY(outputFile.open(QIODevice::WriteOnly));
    outputFile.write("converted bytes");
    outputFile.close();
    seam.transcoder.finishNext(true, output);

    QCOMPARE(libraryChanged.size(), 1);
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    const MediaEntry ingested = seam.service.library().entries().first();
    QCOMPARE(QFileInfo(ingested.libraryPath).suffix(), QStringLiteral("mkv"));
    QVERIFY(QFileInfo::exists(ingested.libraryPath));
}

// 转换失败：原文件照常入库 + conversionFailed(false)，不标下载失败。
void TstApplicationService::conversionFailureIngestsOriginalWithNotice()
{
    FormatSeam seam;
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    const FormatSelection format{ContainerFormat::Mkv, VideoCodec::H265};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}, std::nullopt, format));
    QCOMPARE(seam.service.library().entries().size(), qsizetype{0});

    const QSignalSpy failed{&seam.service, &ApplicationService::conversionFailed};
    const QSignalSpy downloadFailed{&seam.service, &ApplicationService::downloadFailed};
    seam.transcoder.finishNext(false);

    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.at(0).at(0).toBool(), false);
    QCOMPARE(downloadFailed.size(), 0);
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    QCOMPARE(QFileInfo(seam.service.library().entries().first().libraryPath).suffix(),
             QStringLiteral("mp4"));
}

// 音频不参与转换：选了格式也直接入库。
void TstApplicationService::audioEntrySkipsConversion()
{
    FormatSeam seam;
    MediaEntry audio = candidate();
    audio.mediaType = MediaType::Audio;
    seam.adapter.scriptResolution({audio});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    const QSignalSpy queued{&seam.service, &ApplicationService::conversionQueued};
    const FormatSelection format{ContainerFormat::Mp4, VideoCodec::H264};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}, std::nullopt, format));
    QCOMPARE(queued.size(), 0);
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{0});
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
}

// ffmpeg 缺失：走失败路——原文件入库 + conversionFailed(true)，不进队列。
void TstApplicationService::missingFfmpegIngestsOriginalWithNotice()
{
    FormatSeam seam;
    seam.service.setFfmpegPath(QString());
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    const QSignalSpy failed{&seam.service, &ApplicationService::conversionFailed};
    const FormatSelection format{ContainerFormat::Mp4, VideoCodec::H264};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}, std::nullopt, format));
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.at(0).at(0).toBool(), true);
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{0});
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
}

// v0.3 票 05：嵌入开关开着 + 有字幕 + 目标容器收得下 → 即使保持原样也进转换队列，
// 任务带字幕路径（一次 ffmpeg 完成 mux），外挂 srt 入库照留（定案 4）。
void TstApplicationService::embedSwitchRidesSubtitlesThroughTheConversionQueue()
{
    FormatSeam seam;
    seam.service.setEmbedSubtitles(true);
    seam.adapter.scriptSubtitles({QStringLiteral("en")});
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));

    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{1});
    QCOMPARE(seam.transcoder.jobs.first().subtitlePaths.size(), qsizetype{1});
    QCOMPARE(seam.service.library().entries().size(), qsizetype{0});

    const QString output =
        QDir(seam.stagingDir.path()).absoluteFilePath(QStringLiteral("embedded.mp4"));
    QFile outputFile(output);
    QVERIFY(outputFile.open(QIODevice::WriteOnly));
    outputFile.write("embedded bytes");
    outputFile.close();
    seam.transcoder.finishNext(true, output);

    const MediaEntry ingested = seam.service.library().entries().first();
    QCOMPARE(ingested.subtitleLanguages, QStringList({QStringLiteral("en")}));
    const QFileInfo media(ingested.libraryPath);
    QVERIFY(QFileInfo::exists(
        media.dir().filePath(media.completeBaseName() + QStringLiteral(".en.srt"))));
}

// 嵌入关着（默认）：保持原样不进队列，字幕只做外挂。
void TstApplicationService::embedOffLeavesSubtitlesExternalOnly()
{
    FormatSeam seam;
    seam.adapter.scriptSubtitles({QStringLiteral("en")});
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));

    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{0});
    const MediaEntry ingested = seam.service.library().entries().first();
    const QFileInfo media(ingested.libraryPath);
    QVERIFY(QFileInfo::exists(
        media.dir().filePath(media.completeBaseName() + QStringLiteral(".en.srt"))));
}

// 目标容器收不下 srt（保持原样 + webm 源）：不起 ffmpeg、不发 notice——
// 能力缺席不是失败（定案 5），外挂照留。
void TstApplicationService::embedSkipsContainersThatCannotTakeSrt()
{
    FormatSeam seam;
    seam.service.setEmbedSubtitles(true);
    seam.adapter.scriptProductSuffix(QStringLiteral("webm"));
    seam.adapter.scriptSubtitles({QStringLiteral("en")});
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    const QSignalSpy failed{&seam.service, &ApplicationService::conversionFailed};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{0});
    QCOMPARE(failed.size(), 0);
    const MediaEntry ingested = seam.service.library().entries().first();
    QCOMPARE(QFileInfo(ingested.libraryPath).suffix(), QStringLiteral("webm"));
    const QFileInfo media(ingested.libraryPath);
    QVERIFY(QFileInfo::exists(
        media.dir().filePath(media.completeBaseName() + QStringLiteral(".en.srt"))));
}

// 嵌入失败：原文件照常入库 + conversionFailed(false)，外挂字幕照留（照票 22 失败政策）。
void TstApplicationService::embedFailureKeepsExternalSubtitlesWithNotice()
{
    FormatSeam seam;
    seam.service.setEmbedSubtitles(true);
    seam.adapter.scriptSubtitles({QStringLiteral("en")});
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{1});

    const QSignalSpy failed{&seam.service, &ApplicationService::conversionFailed};
    seam.transcoder.finishNext(false);
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.at(0).at(0).toBool(), false);
    const MediaEntry ingested = seam.service.library().entries().first();
    const QFileInfo media(ingested.libraryPath);
    QVERIFY(QFileInfo::exists(
        media.dir().filePath(media.completeBaseName() + QStringLiteral(".en.srt"))));
}

// 嵌入与格式转换同一次 ffmpeg：一个任务，不是两道工序。
void TstApplicationService::embedRidesTheSameJobAsFormatConversion()
{
    FormatSeam seam;
    seam.service.setEmbedSubtitles(true);
    seam.adapter.scriptSubtitles({QStringLiteral("en"), QStringLiteral("zh-CN")});
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    const FormatSelection format{ContainerFormat::Mp4, VideoCodec::H264};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}, std::nullopt, format));
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{1});
    QCOMPARE(seam.transcoder.jobs.first().subtitlePaths.size(), qsizetype{2});
}

// 音频条目不参与嵌入（票面）：开关开着也不进队列。
void TstApplicationService::audioEntryNeverEmbedsSubtitles()
{
    FormatSeam seam;
    seam.service.setEmbedSubtitles(true);
    seam.adapter.scriptSubtitles({QStringLiteral("en")});
    MediaEntry audio = candidate();
    audio.mediaType = MediaType::Audio;
    seam.adapter.scriptResolution({audio});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{0});
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
}

// ffmpeg 缺失 + 嵌入开着：照票 22 失败政策——外挂照留 + conversionFailed(true)。
void TstApplicationService::embedWithoutFfmpegKeepsExternalWithNotice()
{
    FormatSeam seam;
    seam.service.setFfmpegPath(QString());
    seam.service.setEmbedSubtitles(true);
    seam.adapter.scriptSubtitles({QStringLiteral("en")});
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    const QSignalSpy failed{&seam.service, &ApplicationService::conversionFailed};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.at(0).at(0).toBool(), true);
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{0});
    const MediaEntry ingested = seam.service.library().entries().first();
    const QFileInfo media(ingested.libraryPath);
    QVERIFY(QFileInfo::exists(
        media.dir().filePath(media.completeBaseName() + QStringLiteral(".en.srt"))));
}

// 收下时快照：下载挂住期间改全局选择，不影响这一条用的格式。
void TstApplicationService::formatIsSnapshottedAtAcceptance()
{
    FormatSeam seam;
    seam.adapter.holdDownload(true);
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    const FormatSelection atAcceptance{ContainerFormat::Mp4, VideoCodec::H264};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}, std::nullopt, atAcceptance));
    seam.service.setFormatSelection(FormatSelection{ContainerFormat::Mkv, VideoCodec::H265});
    seam.adapter.completeNextDownload();

    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{1});
    QCOMPARE(seam.transcoder.jobs.first().format.container, ContainerFormat::Mp4);
    QCOMPARE(seam.transcoder.jobs.first().format.codec, VideoCodec::H264);
}

// 直投载体行等转换收尾才退役（票 17 的时序在转换路上原样继承）。
void TstApplicationService::carrierRowRetiresOnlyAfterConversion()
{
    FormatSeam seam;
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    MediaEntry product = candidate();
    product.contentId = QStringLiteral("product-id");
    product.title = QStringLiteral("产物自己的标题");
    seam.adapter.scriptProducts({product});

    const QSignalSpy retired{&seam.service, &ApplicationService::resolvedEntryRetired};
    const FormatSelection format{ContainerFormat::Mp4, VideoCodec::Source};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}, std::nullopt, format));
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{1});
    QVERIFY(!seam.service.download(candidate(), {}));
    QCOMPARE(retired.size(), 0);
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});

    const QString output =
        QDir(seam.stagingDir.path()).absoluteFilePath(QStringLiteral("converted.mp4"));
    QFile outputFile(output);
    QVERIFY(outputFile.open(QIODevice::WriteOnly));
    outputFile.write("converted bytes");
    outputFile.close();
    seam.transcoder.finishNext(true, output);

    QCOMPARE(retired.size(), 1);
    QCOMPARE(retired.at(0).at(0).toString(), kPlatform);
    QCOMPARE(retired.at(0).at(1).toString(), kContentId);
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    QCOMPARE(seam.service.library().entries().first().contentId, QStringLiteral("product-id"));
}

// 微信路同规则：产物到达快照当前全局选择，转换收尾才入库。
void TstApplicationService::wechatArtifactConvertsBeforeIngest()
{
    QTemporaryDir libraryDir;
    QTemporaryDir runtimeDir;
    QTemporaryDir stagingDir;
    QVERIFY(libraryDir.isValid());
    FakeTranscoder transcoder;
    ApplicationService service{MediaLibrary{libraryDir.path()}, nullptr, QString(), &transcoder};
    WeChatAdapter adapter(QString(), runtimeDir.path(), stagingDir.path());
    service.addWeChatAdapter(&adapter);
    adapter.setScanInterval(20);
    service.setFfmpegPath(QStringLiteral("C:/fake/ffmpeg.exe"));
    service.setFormatSelection(FormatSelection{ContainerFormat::Mkv, VideoCodec::H264});

    QSignalSpy queued{&service, &ApplicationService::conversionQueued};
    QSignalSpy results(&service, &ApplicationService::queueFinished);
    QFile file(QDir(stagingDir.path()).filePath(QStringLiteral("clip.mp4")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("wechat bytes");
    file.close();
    QVERIFY(queued.wait(2000));
    QCOMPARE(service.queueSummary().running, 1);
    QCOMPARE(service.queueSummary().downloading, 0);
    QCoreApplication::processEvents();
    QVERIFY(results.isEmpty());
    QCOMPARE(service.library().entries().size(), qsizetype{0});
    QCOMPARE(transcoder.jobs.size(), qsizetype{1});
    QCOMPARE(transcoder.jobs.first().format.container, ContainerFormat::Mkv);

    const QString output = QDir(stagingDir.path()).absoluteFilePath(QStringLiteral("clip.mkv"));
    QFile outputFile(output);
    QVERIFY(outputFile.open(QIODevice::WriteOnly));
    outputFile.write("converted bytes");
    outputFile.close();
    const QSignalSpy libraryChanged{&service, &ApplicationService::libraryChanged};
    transcoder.finishNext(true, output);
    QCOMPARE(libraryChanged.size(), 1);
    QCOMPARE(service.queueSummary().running, 0);
    QTRY_COMPARE(results.size(), 1);
    QCOMPARE(results.first().first().value<QueueResult>(), (QueueResult{1, 0, 0}));
    QCOMPARE(service.library().entries().size(), qsizetype{1});
    QCOMPARE(QFileInfo(service.library().entries().first().libraryPath).suffix(),
             QStringLiteral("mkv"));
}

// ---- v0.3 票 06：音频输出格式 ----

// 派发承诺（requestedAudioFormat）驱动音频转换：任务带音频格式、视频格式留 Keep、无字幕。
void TstApplicationService::audioFormatPromiseEntersConversionQueue()
{
    FormatSeam seam;
    seam.adapter.scriptProductSuffix(QStringLiteral("m4a"));
    MediaEntry audio = candidate();
    audio.mediaType = MediaType::Audio;
    audio.requestedAudioFormat = AudioFormat::Mp3;
    seam.adapter.scriptResolution({audio});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    const QSignalSpy queued{&seam.service, &ApplicationService::conversionQueued};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));
    QCOMPARE(queued.size(), 1);
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{1});
    const ConversionJob job = seam.transcoder.jobs.first();
    QVERIFY(job.audioFormat.has_value());
    QCOMPARE(*job.audioFormat, AudioFormat::Mp3);
    QCOMPARE(job.format.container, ContainerFormat::Keep);
    QVERIFY(job.subtitlePaths.isEmpty());
    QCOMPARE(seam.service.library().entries().size(), qsizetype{0});
}

// 音频承诺=保持原样：即使视频格式选了 MP4 也不转换（音频产物不该套视频格式）。
void TstApplicationService::audioKeepPromiseSkipsVideoFormat()
{
    FormatSeam seam;
    seam.service.setFormatSelection(FormatSelection{ContainerFormat::Mp4, VideoCodec::H264});
    seam.adapter.scriptProductSuffix(QStringLiteral("m4a"));
    MediaEntry audio = candidate();
    audio.mediaType = MediaType::Audio;
    audio.requestedAudioFormat = AudioFormat::Keep;
    seam.adapter.scriptResolution({audio});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    const QSignalSpy queued{&seam.service, &ApplicationService::conversionQueued};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}, std::nullopt,
                                  FormatSelection{ContainerFormat::Mp4, VideoCodec::H264}));
    QCOMPARE(queued.size(), 0);
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{0});
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    QCOMPARE(QFileInfo(seam.service.library().entries().first().libraryPath).suffix(),
             QStringLiteral("m4a"));
}

// 类型=音频下载一条视频条目：产物是音频，走音频格式而非视频格式（承诺 engaged 即音频路）。
void TstApplicationService::audioTierVideoEntryUsesAudioFormat()
{
    FormatSeam seam;
    seam.adapter.scriptProductSuffix(QStringLiteral("m4a"));
    MediaEntry video = candidate(); // mediaType 仍是 Video（解析出来的视频）
    video.requestedAudioFormat = AudioFormat::Ogg;
    seam.adapter.scriptResolution({video});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry,
                                  TierSelection{MediaType::Audio, QualityTier::BestAvailable},
                                  std::nullopt,
                                  FormatSelection{ContainerFormat::Mp4, VideoCodec::H264}));
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{1});
    const ConversionJob job = seam.transcoder.jobs.first();
    QVERIFY(job.audioFormat.has_value());
    QCOMPARE(*job.audioFormat, AudioFormat::Ogg);
    QCOMPARE(job.format.container, ContainerFormat::Keep);
}

void TstApplicationService::audioConversionSuccessIngestsConverted()
{
    FormatSeam seam;
    seam.adapter.scriptProductSuffix(QStringLiteral("webm"));
    MediaEntry audio = candidate();
    audio.mediaType = MediaType::Audio;
    audio.requestedAudioFormat = AudioFormat::Mp3;
    seam.adapter.scriptResolution({audio});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));

    const QString output =
        QDir(seam.stagingDir.path()).absoluteFilePath(QStringLiteral("converted.mp3"));
    QFile outputFile(output);
    QVERIFY(outputFile.open(QIODevice::WriteOnly));
    outputFile.write("converted audio");
    outputFile.close();
    seam.transcoder.finishNext(true, output);

    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    QCOMPARE(QFileInfo(seam.service.library().entries().first().libraryPath).suffix(),
             QStringLiteral("mp3"));
}

void TstApplicationService::audioConversionFailureIngestsOriginalWithNotice()
{
    FormatSeam seam;
    seam.adapter.scriptProductSuffix(QStringLiteral("webm"));
    MediaEntry audio = candidate();
    audio.mediaType = MediaType::Audio;
    audio.requestedAudioFormat = AudioFormat::M4a;
    seam.adapter.scriptResolution({audio});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));

    const QSignalSpy failed{&seam.service, &ApplicationService::conversionFailed};
    const QSignalSpy downloadFailed{&seam.service, &ApplicationService::downloadFailed};
    seam.transcoder.finishNext(false);
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.at(0).at(0).toBool(), false);
    QCOMPARE(downloadFailed.size(), 0);
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    QCOMPARE(QFileInfo(seam.service.library().entries().first().libraryPath).suffix(),
             QStringLiteral("webm"));
}

void TstApplicationService::missingFfmpegAudioIngestsOriginalWithNotice()
{
    FormatSeam seam;
    seam.service.setFfmpegPath(QString());
    seam.adapter.scriptProductSuffix(QStringLiteral("m4a"));
    MediaEntry audio = candidate();
    audio.mediaType = MediaType::Audio;
    audio.requestedAudioFormat = AudioFormat::Mp3;
    seam.adapter.scriptResolution({audio});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    const QSignalSpy failed{&seam.service, &ApplicationService::conversionFailed};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));
    QCOMPARE(failed.size(), 1);
    QCOMPARE(failed.at(0).at(0).toBool(), true);
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{0});
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
}

// 微信音频产物按全局音频格式选择转换（后端无关，照票 22 三条后端路统一先例）。
void TstApplicationService::wechatAudioUsesGlobalAudioFormat()
{
    QTemporaryDir libraryDir;
    QTemporaryDir runtimeDir;
    QTemporaryDir stagingDir;
    FakeTranscoder transcoder;
    ApplicationService service{MediaLibrary{libraryDir.path()}, nullptr, QString(), &transcoder};
    WeChatAdapter adapter(QString(), runtimeDir.path(), stagingDir.path());
    service.addWeChatAdapter(&adapter);
    adapter.setScanInterval(20);
    service.setFfmpegPath(QStringLiteral("C:/fake/ffmpeg.exe"));
    service.setAudioFormat(AudioFormat::Mp3);

    QSignalSpy queued{&service, &ApplicationService::conversionQueued};
    QFile file(QDir(stagingDir.path()).filePath(QStringLiteral("clip.m4a")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("wechat audio bytes");
    file.close();
    QVERIFY(queued.wait(2000));
    QCOMPARE(transcoder.jobs.size(), qsizetype{1});
    QVERIFY(transcoder.jobs.first().audioFormat.has_value());
    QCOMPARE(*transcoder.jobs.first().audioFormat, AudioFormat::Mp3);
    QCOMPARE(service.library().entries().size(), qsizetype{0});

    const QString output = QDir(stagingDir.path()).absoluteFilePath(QStringLiteral("clip.mp3"));
    QFile outputFile(output);
    QVERIFY(outputFile.open(QIODevice::WriteOnly));
    outputFile.write("converted bytes");
    outputFile.close();
    transcoder.finishNext(true, output);
    QCOMPARE(service.library().entries().size(), qsizetype{1});
    QCOMPARE(QFileInfo(service.library().entries().first().libraryPath).suffix(),
             QStringLiteral("mp3"));
}

// 混批各管各：音频条目用音频格式、视频条目用视频格式，同批两选择并存派发。
void TstApplicationService::mixedBatchDispatchesAudioAndVideoFormats()
{
    FormatSeam seam;
    MediaEntry video = candidate(QStringLiteral("视频"), QStringLiteral("作者"), QStringLiteral("vid"));
    MediaEntry audio = candidate(QStringLiteral("音频"), QStringLiteral("作者"), QStringLiteral("aud"));
    audio.mediaType = MediaType::Audio;
    audio.requestedAudioFormat = AudioFormat::Mp3;
    seam.adapter.scriptResolution({video, audio});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));

    const QList<DownloadRequest> requests{DownloadRequest{video, std::nullopt},
                                          DownloadRequest{audio, std::nullopt}};
    const QList<DownloadRequest> accepted =
        seam.service.downloadBatch(requests, {}, FormatSelection{ContainerFormat::Mp4, VideoCodec::H264});
    QCOMPARE(accepted.size(), qsizetype{2});
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{2});
    for (const ConversionJob &job : seam.transcoder.jobs) {
        if (job.contentId == QLatin1StringView{"aud"}) {
            QVERIFY(job.audioFormat.has_value());
            QCOMPARE(*job.audioFormat, AudioFormat::Mp3);
            QCOMPARE(job.format.container, ContainerFormat::Keep);
        } else {
            QVERIFY(!job.audioFormat.has_value());
            QCOMPARE(job.format.container, ContainerFormat::Mp4);
        }
    }
}

// 重试继承派发承诺：全局音频格式后改不影响已记下的那一份（照票 22/04/05 快照先例）。
void TstApplicationService::audioFormatPromiseBeatsGlobalOnRetry()
{
    FormatSeam seam;
    seam.service.setAudioFormat(AudioFormat::Ogg); // 派发之后全局被改
    seam.adapter.scriptProductSuffix(QStringLiteral("m4a"));
    MediaEntry audio = candidate();
    audio.mediaType = MediaType::Audio;
    audio.requestedAudioFormat = AudioFormat::Mp3; // 领走时记下的承诺
    seam.adapter.scriptResolution({audio});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{1});
    QCOMPARE(*seam.transcoder.jobs.first().audioFormat, AudioFormat::Mp3);
}

// ffmpeg 中途缺失：排队中的任务都走失败路（原文件入库 + notice），不卡死不僵尸。
void TstApplicationService::ffmpegLossCompletesPendingAsFailure()
{
    FormatSeam seam;
    seam.adapter.holdDownload(true);
    const FormatSelection format{ContainerFormat::Mp4, VideoCodec::H264};
    QVERIFY(seam.service.download(candidate(), {}, std::nullopt, format));
    QVERIFY(seam.service.download(candidate(kTitle, kAuthor, QStringLiteral("second-id")),
                                  {}, std::nullopt, format));
    seam.adapter.completeNextDownload();
    seam.adapter.completeNextDownload();
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{2});
    QCOMPARE(seam.service.library().entries().size(), qsizetype{0});

    const QSignalSpy failed{&seam.service, &ApplicationService::conversionFailed};
    seam.service.setFfmpegPath(QString());
    QCOMPARE(failed.size(), 2);
    QCOMPARE(failed.at(0).at(0).toBool(), true);
    QCOMPARE(seam.service.library().entries().size(), qsizetype{2});
}

// 真转换器的 cancelAll 是同步发 finished(失败) 的：服务层必须先摘账再递空路径，
// 不然这些收尾会被认成「转换失败」，「ffmpeg 缺失」那句 notice 永远出不来（code-review 抓到）。
void TstApplicationService::ffmpegLossNoticeSurvivesSynchronousCancel()
{
    FormatSeam seam;
    seam.transcoder.synchronousCancel = true;
    seam.adapter.holdDownload(true);
    const FormatSelection format{ContainerFormat::Mp4, VideoCodec::H264};
    QVERIFY(seam.service.download(candidate(), {}, std::nullopt, format));
    QVERIFY(seam.service.download(candidate(kTitle, kAuthor, QStringLiteral("second-id")),
                                  {}, std::nullopt, format));
    seam.adapter.completeNextDownload();
    seam.adapter.completeNextDownload();
    QCOMPARE(seam.transcoder.jobs.size(), qsizetype{2});

    const QSignalSpy failed{&seam.service, &ApplicationService::conversionFailed};
    seam.service.setFfmpegPath(QString());
    QCOMPARE(failed.size(), 2);
    QCOMPARE(failed.at(0).at(0).toBool(), true);
    QCOMPARE(failed.at(1).at(0).toBool(), true);
    // 同步收尾认不到账 → 不会二次入库。
    QCOMPARE(seam.service.library().entries().size(), qsizetype{2});
}

// 直投载体行镜像转换两态：产物键与载体键不同，转换期间唯一可见的行是载体行，
// 排队与进度都要镜像一份给它（不然整段转换期冻在「下载中」旧进度上）。
void TstApplicationService::carrierRowMirrorsConversionStates()
{
    FormatSeam seam;
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    MediaEntry product = candidate();
    product.contentId = QStringLiteral("product-id");
    seam.adapter.scriptProducts({product});

    const QSignalSpy queued{&seam.service, &ApplicationService::conversionQueued};
    const QSignalSpy progressed{&seam.service, &ApplicationService::conversionProgressed};
    const FormatSelection format{ContainerFormat::Mp4, VideoCodec::Source};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}, std::nullopt, format));

    QCOMPARE(queued.size(), 2);
    QCOMPARE(queued.at(0).at(1).toString(), QStringLiteral("product-id"));
    QCOMPARE(queued.at(1).at(0).toString(), kPlatform);
    QCOMPARE(queued.at(1).at(1).toString(), kContentId);

    emit seam.transcoder.progressed(kPlatform, QStringLiteral("product-id"), 42);
    QCOMPARE(progressed.size(), 2);
    QCOMPARE(progressed.at(0).at(1).toString(), QStringLiteral("product-id"));
    QCOMPARE(progressed.at(1).at(1).toString(), kContentId);
    QCOMPARE(progressed.at(1).at(2).toInt(), 42);
}

// 转换进度原样转发给界面（行显「转换中 x%」）。
void TstApplicationService::conversionProgressIsForwarded()
{
    FormatSeam seam;
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    const FormatSelection format{ContainerFormat::Mp4, VideoCodec::H264};
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}, std::nullopt, format));

    const QSignalSpy progressed{&seam.service, &ApplicationService::conversionProgressed};
    emit seam.transcoder.progressed(kPlatform, kContentId, 42);
    QCOMPARE(progressed.size(), 1);
    QCOMPARE(progressed.at(0).at(0).toString(), kPlatform);
    QCOMPARE(progressed.at(0).at(1).toString(), kContentId);
    QCOMPARE(progressed.at(0).at(2).toInt(), 42);
}

// ---- 票 23：dtk 作为可选抖音后端（ADR-0015）----

// 路由到 dtk 时抖音翻回真解析：出带元数据的条目，不是 URL-only 载体行。
void TstApplicationService::dtkRouteResolvesRealMetadataNotCarrier()
{
    DtkSeam seam;
    QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::Dtk));
    QVERIFY(!seam.service.resolveIsDirectInjection(kDouyinUrl));

    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QTRY_VERIFY_WITH_TIMEOUT(!seam.service.isResolving(), 5000);
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
    const RoutedEntry &routed = seam.service.resolvedEntries().first();
    QVERIFY(!routed.urlOnly);
    QCOMPARE(routed.entry.contentId, kDouyinContentId);
    QCOMPARE(routed.entry.title, QStringLiteral("抖音作品"));
    QCOMPARE(routed.entry.author, QStringLiteral("抖音作者"));
    // 真解析不动用直投后端，也不问通用后端。
    QCOMPARE(seam.generic.resolveCalls(), 0);
}

// 路由仍是 douyin-downloader 时直投形状一字不动（dtk 注册了也不影响）。
void TstApplicationService::douyinRouteStillDirectInjectsWithDtkRegistered()
{
    DtkSeam seam;
    QCOMPARE(seam.service.routeDefault(kDouyinPlatform), BackendId::DouyinDownloader);
    QVERIFY(seam.service.resolveIsDirectInjection(kDouyinUrl));
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
    QVERIFY(seam.service.resolvedEntries().first().urlOnly);
    QCOMPARE(seam.generic.resolveCalls(), 0);
}

void TstApplicationService::groupedDirectTaskNeverOffersDtkForUrlHash()
{
    DtkSeam seam;
    QVERIFY(seam.service.resolveUrls({kDouyinUrl, QUrl("https://www.douyin.com/user/abc")}));
    const auto &entries = seam.service.resolvedEntries();
    QCOMPARE(entries.size(), 2);
    auto hasDtk = [&] {
        return std::ranges::any_of(entries.first().routes, [](const Provenance &route) {
            return route.backend == BackendId::Dtk;
        });
    };
    QVERIFY(!hasDtk());
    QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::Dtk));
    QVERIFY(!hasDtk());
    QVERIFY(!seam.service.download(entries.first().entry, {}, BackendId::Dtk));
    QCOMPARE(entries.size(), 2);
}

void TstApplicationService::dtkIsADouyinRouteCandidate()
{
    DtkSeam seam;
    const QList<BackendId> candidates =
        seam.service.candidateBackends(sampleUrlForPlatform(kDouyinPlatform));
    QVERIFY(candidates.contains(BackendId::Dtk));
    QVERIFY(candidates.contains(BackendId::DouyinDownloader));
    // 默认不变：dtk 只是多出来的一个候选。
    QCOMPARE(seam.service.routeDefault(kDouyinPlatform), BackendId::DouyinDownloader);
}

void TstApplicationService::dtkDownloadIngestsWithDtkProvenance()
{
    DtkSeam seam;
    QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::Dtk));
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QTRY_VERIFY_WITH_TIMEOUT(!seam.service.isResolving(), 5000);
    const MediaEntry entry = seam.service.resolvedEntries().first().entry;

    QSignalSpy libraryChanged(&seam.service, &ApplicationService::libraryChanged);
    QVERIFY(seam.service.download(entry, {}));
    QVERIFY(libraryChanged.wait(5000));
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    const MediaEntry ingested = seam.service.library().entries().first();
    QCOMPARE(ingested.contentId, kDouyinContentId);
    QVERIFY(ingested.provenance.has_value());
    QCOMPARE(ingested.provenance->backend, BackendId::Dtk);
    // sidecar 里出处持久化为后端名 dtk（跨重启读得回）。
    const QJsonObject sidecar = readSidecar(ingested);
    QCOMPARE(sidecar.value(QStringLiteral("provenance")).toObject()
                 .value(QStringLiteral("backend")).toString(),
             QStringLiteral("dtk"));
}

// dtk 的 content_id 就是 aweme_id，与 douyin-downloader 同键：跨后端同键吸收成立。
void TstApplicationService::dtkAndDouyinDownloaderShareTheDedupKey()
{
    DtkSeam seam;
    // 先经通用后端入库一条同键内容（假后端产物即请求条目）。
    QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::YtDlp));
    seam.generic.scriptResolution({douyinCandidate()});
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    QCOMPARE(seam.service.library().entries().first().contentId, kDouyinContentId);

    // 再路由到 dtk 解析同一条链接：同键 → 已处理。
    QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::Dtk));
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QTRY_VERIFY_WITH_TIMEOUT(!seam.service.isResolving(), 5000);
    QCOMPARE(seam.service.resolvedEntries().size(), qsizetype{1});
    QVERIFY(seam.service.resolvedEntries().first().processed);
}

// dtk 下载失败不自动回退到通用后端（fallsBackToGeneric 假）。
void TstApplicationService::dtkDownloadFailureDoesNotFallBack()
{
    DtkSeam seam;
    QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::Dtk));
    seam.serveResolveOnly(kDouyinContentId); // 下载一律 404
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QTRY_VERIFY_WITH_TIMEOUT(!seam.service.isResolving(), 5000);

    QSignalSpy failed(&seam.service, &ApplicationService::downloadFailed);
    QVERIFY(seam.service.download(seam.service.resolvedEntries().first().entry, {}));
    QVERIFY(failed.wait(5000));
    QCOMPARE(seam.generic.startedDownloads(), 0); // 没回退
    QVERIFY(seam.service.library().entries().isEmpty());
    QCOMPARE(failed.first().at(0).value<DownloadFailure>().contentId, kDouyinContentId);
}

// 路由到 dtk 时质量阶梯全灰、音频灰、视频可选。
void TstApplicationService::dtkRouteGraysAllQualityTiers()
{
    DtkSeam seam;
    QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::Dtk));
    QVERIFY(seam.service.resolveUrl(kDouyinUrl));
    QTRY_VERIFY_WITH_TIMEOUT(!seam.service.isResolving(), 5000);
    for (const QualityTier quality : {QualityTier::Original, QualityTier::BestAvailable,
                                      QualityTier::Resolution2160, QualityTier::Resolution1080,
                                      QualityTier::Resolution720})
        QVERIFY(!seam.service.qualitySupport(quality).supported);
    QVERIFY(seam.service.mediaTypeSupport(MediaType::Video).supported);
    QVERIFY(!seam.service.mediaTypeSupport(MediaType::Audio).supported);
}

// 主页批次逐条下载，一条败不连坐其他条（票 23 定案⑪）。
void TstApplicationService::dtkPerEntryDownloadFailureIsIsolated()
{
    DtkSeam seam;
    QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::Dtk));
    const QByteArray bytes = QByteArrayLiteral("good-video-bytes");
    seam.server.setHandler([&bytes](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/downloads")
            && request.method == QByteArrayLiteral("POST")) {
            const QJsonObject body = QJsonDocument::fromJson(request.body).object();
            const QString id = body.value(QStringLiteral("content_id")).toString();
            if (id == QLatin1StringView{"bad"})
                return {502, dtkErrorEnvelope(QStringLiteral("RISK_CONTROL"))};
            QJsonObject data;
            data.insert(QStringLiteral("download_id"), QStringLiteral("dl-") + id);
            return {202, dtkSuccessEnvelope(data)};
        }
        if (request.path.contains(QStringLiteral("/files/")))
            return {200, bytes, QByteArrayLiteral("video/mp4")};
        if (request.path.startsWith(QStringLiteral("/api/v1/downloads/"))) {
            QJsonObject file;
            file.insert(QStringLiteral("kind"), QStringLiteral("video"));
            file.insert(QStringLiteral("name"), QStringLiteral("video.mp4"));
            file.insert(QStringLiteral("state"), QStringLiteral("done"));
            QJsonObject record;
            record.insert(QStringLiteral("state"), QStringLiteral("done"));
            record.insert(QStringLiteral("on_disk"), true);
            record.insert(QStringLiteral("files"), QJsonArray{file});
            return {200, dtkSuccessEnvelope(record)};
        }
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });

    MediaEntry good;
    good.platform = kDouyinPlatform;
    good.contentId = QStringLiteral("good");
    good.sourceUrl = QUrl(QStringLiteral("https://www.douyin.com/video/good"));
    MediaEntry bad = good;
    bad.contentId = QStringLiteral("bad");
    bad.sourceUrl = QUrl(QStringLiteral("https://www.douyin.com/video/bad"));

    QSignalSpy failed(&seam.service, &ApplicationService::downloadFailed);
    QSignalSpy libraryChanged(&seam.service, &ApplicationService::libraryChanged);
    QVERIFY(seam.service.download(good, {}));
    QVERIFY(seam.service.download(bad, {}));
    QVERIFY(failed.wait(5000));
    QVERIFY(libraryChanged.wait(5000));
    // 坏的那条失败，好的那条照常入库。
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
    QCOMPARE(seam.service.library().entries().first().contentId, QStringLiteral("good"));
    QCOMPARE(failed.first().at(0).value<DownloadFailure>().contentId, QStringLiteral("bad"));
}

// v0.3 票 03：Smart Mode 的合集直下覆盖 dtk 主页批——「零回归」指路由分岔不变（dtk 仍真解析），
// 解析之后的自动入队统一受开关管辖（dtk 单条早已如此，ADR-0015）。整批走 dtk 下载入库。
void TstApplicationService::smartModeOnQueuesTheDtkHomepageBatch()
{
    DtkSeam seam;
    QVERIFY(seam.service.setRouteDefault(kDouyinPlatform, BackendId::Dtk));
    const QByteArray bytes = QByteArrayLiteral("dtk-batch-video-bytes");
    seam.server.setHandler([&bytes](const FakeDtkServer::Request &request) -> FakeDtkServer::Response {
        if (request.path == QStringLiteral("/api/v1/tools/parse-url")) {
            QJsonObject data;
            data.insert(QStringLiteral("allowed"), true);
            data.insert(QStringLiteral("resource"), QStringLiteral("user"));
            data.insert(QStringLiteral("resource_id"), QStringLiteral("MS4wLjABAAAAsec"));
            return {200, dtkSuccessEnvelope(data)};
        }
        if (request.path == QStringLiteral("/api/v1/douyin/user/posts")) {
            QJsonArray items;
            for (const QString &id : {QStringLiteral("one"), QStringLiteral("two")}) {
                QJsonObject author;
                author.insert(QStringLiteral("nickname"), QStringLiteral("抖音作者"));
                QJsonObject content;
                content.insert(QStringLiteral("kind"), QStringLiteral("video"));
                content.insert(QStringLiteral("content_id"), id);
                content.insert(QStringLiteral("title"), QStringLiteral("抖音作品"));
                content.insert(QStringLiteral("author"), author);
                content.insert(QStringLiteral("platform"), QStringLiteral("douyin"));
                content.insert(QStringLiteral("web_url"),
                               QStringLiteral("https://www.douyin.com/video/") + id);
                items.append(content);
            }
            QJsonObject page;
            page.insert(QStringLiteral("items"), items);
            page.insert(QStringLiteral("has_more"), false);
            return {200, dtkSuccessEnvelope(page)};
        }
        if (request.path == QStringLiteral("/api/v1/downloads")
            && request.method == QByteArrayLiteral("POST")) {
            const QJsonObject body = QJsonDocument::fromJson(request.body).object();
            QJsonObject data;
            data.insert(QStringLiteral("download_id"),
                        QStringLiteral("dl-") + body.value(QStringLiteral("content_id")).toString());
            return {202, dtkSuccessEnvelope(data)};
        }
        if (request.path.contains(QStringLiteral("/files/")))
            return {200, bytes, QByteArrayLiteral("video/mp4")};
        if (request.path.startsWith(QStringLiteral("/api/v1/downloads/"))) {
            QJsonObject file;
            file.insert(QStringLiteral("kind"), QStringLiteral("video"));
            file.insert(QStringLiteral("name"), QStringLiteral("video.mp4"));
            file.insert(QStringLiteral("state"), QStringLiteral("done"));
            QJsonObject record;
            record.insert(QStringLiteral("state"), QStringLiteral("done"));
            record.insert(QStringLiteral("on_disk"), true);
            record.insert(QStringLiteral("files"), QJsonArray{file});
            return {200, dtkSuccessEnvelope(record)};
        }
        return {404, dtkErrorEnvelope(QStringLiteral("NOT_FOUND"))};
    });

    QVERIFY(seam.service.resolveUrl(
        QUrl(QStringLiteral("https://www.douyin.com/user/MS4wLjABAAAAsec"))));
    QTRY_VERIFY_WITH_TIMEOUT(!seam.service.isResolving(), 5000);
    const QList<RoutedEntry> &entries = seam.service.resolvedEntries();
    QCOMPARE(entries.size(), qsizetype{2});
    QVERIFY(entries.at(0).entry.collection.has_value());

    const QList<DownloadRequest> requests = smartRequests(true, entries);
    QCOMPARE(requests.size(), qsizetype{2});
    QCOMPARE(seam.service.downloadBatch(requests, TierSelection{}).size(), qsizetype{2});
    QTRY_VERIFY_WITH_TIMEOUT(seam.service.library().entries().size() == 2, 5000);
    for (const MediaEntry &ingested : seam.service.library().entries()) {
        QVERIFY(ingested.provenance.has_value());
        QCOMPARE(backendName(ingested.provenance->backend), QStringLiteral("dtk"));
    }
}

// ---- 导出/导入下载列表（v0.3 票 07）----

// 手写一条 sidecar 形状条目：硬门槛齐全（platform/contentId/fileName/mediaType/backend）。
QJsonObject listEntryObject(const QString &contentId,
                            const QString &title = kTitle,
                            const QString &sourceUrl = kYouTubeUrl.toString())
{
    QJsonObject provenance;
    provenance.insert(QStringLiteral("backend"), kGenericBackendName);
    provenance.insert(QStringLiteral("watermarkFree"), true);
    QJsonObject entry;
    entry.insert(QStringLiteral("platform"), kPlatform);
    entry.insert(QStringLiteral("contentId"), contentId);
    entry.insert(QStringLiteral("title"), title);
    entry.insert(QStringLiteral("sourceUrl"), sourceUrl);
    entry.insert(QStringLiteral("mediaType"), QStringLiteral("video"));
    entry.insert(QStringLiteral("fileName"), contentId + QStringLiteral(".mp4"));
    entry.insert(QStringLiteral("provenance"), provenance);
    return entry;
}

// 把顶层信封写进临时文件，返回路径；version 可配来造「认不出」的情况。
QString writeListFile(const QString &directory, const QJsonArray &entries, int version = 1)
{
    QJsonObject envelope;
    envelope.insert(QStringLiteral("version"), version);
    envelope.insert(QStringLiteral("entries"), entries);
    const QString path = QDir(directory).filePath(QStringLiteral("list.json"));
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return {};
    file.write(QJsonDocument(envelope).toJson(QJsonDocument::Indented));
    return path;
}

// 写原始字节（造「不是 JSON / 顶层形状不对」这类整文件坏的情况），返回路径。
QString writeRawFile(const QString &directory, const QString &name, const QByteArray &bytes)
{
    const QString path = QDir(directory).filePath(name);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return {};
    file.write(bytes);
    return path;
}

void TstApplicationService::exportWritesVersionedEnvelopeOfSidecarShapes()
{
    MainSeam seam;
    QVERIFY(seam.libraryDir.isValid());
    QTemporaryDir exportDir;
    QVERIFY(exportDir.isValid());

    // 两条入库条目：一条带字幕与可选字段，一条最小。库序 = 最近入库在前。
    seam.adapter.scriptSubtitles({QStringLiteral("en"), QStringLiteral("zh-CN")});
    MediaEntry rich = candidate();
    rich.durationSeconds = 212;
    rich.sizeBytes = 12345678;
    rich.resolutionHeight = 1080;
    rich.fps = 30;
    rich.uploadDate = QDate(2009, 10, 25);
    rich.collection = Collection{CollectionKind::Playlist, QStringLiteral("我的播放列表"),
                                 QStringLiteral("PLexport1"), 3};
    const auto first = seam.ingest(rich);
    QVERIFY(first.has_value());

    seam.adapter.scriptSubtitles({});
    const auto second = seam.ingest(
        candidate(QStringLiteral("第二条"), kAuthor, kContentId + QStringLiteral("2")));
    QVERIFY(second.has_value());

    const QString path = QDir(exportDir.path()).filePath(QStringLiteral("export.json"));
    QVERIFY(seam.service.exportLibrary(path));

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QJsonObject envelope = QJsonDocument::fromJson(file.readAll()).object();
    QCOMPARE(envelope.value(QStringLiteral("version")).toInt(), 1);
    const QJsonArray entries = envelope.value(QStringLiteral("entries")).toArray();
    QCOMPARE(entries.size(), qsizetype{2});

    // 库序：最近入库的 second 在前。每条与盘上 sidecar 字节形状一致（零新序列化逻辑）。
    QCOMPARE(entries.at(0).toObject(), readSidecar(*second));
    QCOMPARE(entries.at(1).toObject(), readSidecar(*first));

    // 富条目的可选字段与字幕清单都在；绝对路径从不进产物。
    const QJsonObject richObject = entries.at(1).toObject();
    QCOMPARE(richObject.value(QStringLiteral("fileName")).toString(),
             QFileInfo(first->libraryPath).fileName());
    QCOMPARE(richObject.value(QStringLiteral("subtitleLanguages")).toArray().size(), qsizetype{2});
    QCOMPARE(richObject.value(QStringLiteral("fps")).toInt(), 30);
    // 合集新键（v0.6 票 02）复用写侧序列化自然带出。
    const QJsonObject exportedCollection = richObject.value(QStringLiteral("collection")).toObject();
    QCOMPARE(exportedCollection.value(QStringLiteral("id")).toString(), QStringLiteral("PLexport1"));
    QCOMPARE(exportedCollection.value(QStringLiteral("index")).toInt(), 3);
    QVERIFY(!richObject.contains(QStringLiteral("libraryPath")));
    QVERIFY(!richObject.contains(QStringLiteral("localThumbnailPath")));
}

void TstApplicationService::exportEmptyLibraryWritesEmptyEntries()
{
    MainSeam seam;
    QVERIFY(seam.libraryDir.isValid());
    QTemporaryDir exportDir;
    QVERIFY(exportDir.isValid());

    const QString path = QDir(exportDir.path()).filePath(QStringLiteral("export.json"));
    QVERIFY(seam.service.exportLibrary(path));

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QJsonObject envelope = QJsonDocument::fromJson(file.readAll()).object();
    QCOMPARE(envelope.value(QStringLiteral("version")).toInt(), 1);
    QVERIFY(envelope.value(QStringLiteral("entries")).isArray());
    QCOMPARE(envelope.value(QStringLiteral("entries")).toArray().size(), qsizetype{0});
}

void TstApplicationService::exportToUnwritablePathFails()
{
    MainSeam seam;
    QVERIFY(seam.libraryDir.isValid());
    // 父目录不存在：QSaveFile 打不开，导出如实报失败。
    const QString path =
        QDir(seam.libraryDir.path()).filePath(QStringLiteral("no-such-dir/export.json"));
    QVERIFY(!seam.service.exportLibrary(path));
}

void TstApplicationService::importRoundTripsExportedEntriesAsPendingRows()
{
    MainSeam source;
    QVERIFY(source.libraryDir.isValid());
    QTemporaryDir exportDir;
    QVERIFY(exportDir.isValid());

    MediaEntry rich = candidate();
    rich.durationSeconds = 212;
    rich.resolutionHeight = 1080;
    rich.fps = 30;
    rich.uploadDate = QDate(2009, 10, 25);
    rich.collection = Collection{CollectionKind::Channel, QStringLiteral("我的频道"),
                                 QStringLiteral("UCimport1"), 5};
    source.adapter.scriptSubtitles({QStringLiteral("en")});
    const auto ingested = source.ingest(rich);
    QVERIFY(ingested.has_value());

    const QString path = QDir(exportDir.path()).filePath(QStringLiteral("export.json"));
    QVERIFY(source.service.exportLibrary(path));

    // 导入到一个全新的空库：全是新条目，无吸收、无跳过。
    MainSeam target;
    QVERIFY(target.libraryDir.isValid());
    const auto imported = target.service.importLibrary(path);
    QVERIFY(imported.ok);
    QVERIFY(imported.failureReason.isEmpty());
    QCOMPARE(imported.entries.size(), qsizetype{1});
    QCOMPARE(imported.absorbed, 0);
    QCOMPARE(imported.skipped, 0);

    const RoutedEntry &routed = imported.entries.first();
    QCOMPARE(routed.entry.platform, kPlatform);
    QCOMPARE(routed.entry.contentId, kContentId);
    QCOMPARE(routed.entry.title, kTitle);
    QCOMPARE(routed.entry.sourceUrl, kYouTubeUrl);
    QCOMPARE(routed.entry.mediaType, MediaType::Video);
    QCOMPARE(routed.entry.durationSeconds, rich.durationSeconds);
    QCOMPARE(routed.entry.resolutionHeight, rich.resolutionHeight);
    QCOMPARE(routed.entry.fps, rich.fps);
    QCOMPARE(routed.entry.uploadDate, rich.uploadDate);
    QVERIFY(routed.entry.collection.has_value());
    QCOMPARE(routed.entry.collection->title, QStringLiteral("我的频道"));
    // 合集 ID 与序号（v0.6 票 02）随导出导入往返；吸收与去重键行为另有测试盯着。
    QCOMPARE(routed.entry.collection->id, std::optional{QStringLiteral("UCimport1")});
    QCOMPARE(routed.entry.collection->index, std::optional{5});
    QCOMPARE(routed.entry.subtitleLanguages, QStringList{QStringLiteral("en")});
    // 与解析结果同待遇：待下载行，provenance 清掉、routes 按路由表算好、未处理、非载体。
    QVERIFY(!routed.entry.provenance.has_value());
    QVERIFY(routed.entry.libraryPath.isEmpty());
    QVERIFY(!routed.processed);
    QVERIFY(!routed.urlOnly);
    QVERIFY(!routed.routes.isEmpty());
    QCOMPARE(routed.routes.first().backend, BackendId::YtDlp);
}

void TstApplicationService::importAbsorbsKeysAlreadyInLibrary()
{
    MainSeam seam;
    QVERIFY(seam.libraryDir.isValid());
    QTemporaryDir listDir;
    QVERIFY(listDir.isValid());

    // 库里已有一条（去重键 kContentId）。
    QVERIFY(seam.ingest(candidate()).has_value());

    // 文件里含那条键（吸收）+ 一条新键（新条目）。
    const QJsonArray entries{listEntryObject(kContentId),
                             listEntryObject(QStringLiteral("new-id"), QStringLiteral("新条目"))};
    const QString path = writeListFile(listDir.path(), entries);
    QVERIFY(!path.isEmpty());

    const auto imported = seam.service.importLibrary(path);
    QVERIFY(imported.ok);
    QCOMPARE(imported.absorbed, 1);
    QCOMPARE(imported.skipped, 0);
    QCOMPARE(imported.entries.size(), qsizetype{1});
    QCOMPARE(imported.entries.first().entry.contentId, QStringLiteral("new-id"));
    // 导入不建库记录：库还是原来那一条。
    QCOMPARE(seam.service.library().entries().size(), qsizetype{1});
}

void TstApplicationService::importSkipsBadEntriesButKeepsGoodOnes()
{
    MainSeam seam;
    QTemporaryDir listDir;
    QVERIFY(listDir.isValid());

    QJsonObject missingContentId = listEntryObject(kContentId);
    missingContentId.remove(QStringLiteral("contentId"));
    QJsonObject missingFileName = listEntryObject(QStringLiteral("a"));
    missingFileName.remove(QStringLiteral("fileName"));
    QJsonObject badMediaType = listEntryObject(QStringLiteral("b"));
    badMediaType.insert(QStringLiteral("mediaType"), QStringLiteral("hologram"));
    QJsonObject badBackend = listEntryObject(QStringLiteral("c"));
    QJsonObject provenance;
    provenance.insert(QStringLiteral("backend"), QStringLiteral("no-such-backend"));
    badBackend.insert(QStringLiteral("provenance"), provenance);

    const QJsonArray entries{
        listEntryObject(QStringLiteral("good")),
        missingContentId,
        missingFileName,
        badMediaType,
        badBackend,
        QJsonValue(QStringLiteral("not-an-object")),
    };
    const QString path = writeListFile(listDir.path(), entries);
    QVERIFY(!path.isEmpty());

    const auto imported = seam.service.importLibrary(path);
    QVERIFY(imported.ok);
    QCOMPARE(imported.skipped, 5);
    QCOMPARE(imported.absorbed, 0);
    QCOMPARE(imported.entries.size(), qsizetype{1});
    QCOMPARE(imported.entries.first().entry.contentId, QStringLiteral("good"));
}

void TstApplicationService::importWholeFileBadFailsMatrix()
{
    MainSeam seam;
    QTemporaryDir listDir;
    QVERIFY(listDir.isValid());
    const QString dir = listDir.path();

    // 读不出（文件不存在）。
    const auto missing = seam.service.importLibrary(QDir(dir).filePath(QStringLiteral("nope.json")));
    QVERIFY(!missing.ok);
    QVERIFY(!missing.failureReason.isEmpty());

    // 不是 JSON / 顶层是数组 / 缺 version / entries 不是数组：整文件坏才整败。
    QVERIFY(!seam.service.importLibrary(writeRawFile(dir, QStringLiteral("notjson.json"),
                                                     QByteArrayLiteral("this is not json {{{"))).ok);
    QVERIFY(!seam.service.importLibrary(writeRawFile(dir, QStringLiteral("array.json"),
                                                     QByteArrayLiteral("[1,2,3]"))).ok);
    QVERIFY(!seam.service.importLibrary(writeRawFile(dir, QStringLiteral("noversion.json"),
                                                     QByteArrayLiteral("{\"entries\":[]}"))).ok);
    QVERIFY(!seam.service.importLibrary(
                writeRawFile(dir, QStringLiteral("badentries.json"),
                             QByteArrayLiteral("{\"version\":1,\"entries\":\"not-an-array\"}"))).ok);

    // version 不是 1。
    const QString wrongVersionPath = writeListFile(dir, QJsonArray{}, 2);
    QVERIFY(!seam.service.importLibrary(wrongVersionPath).ok);
}

void TstApplicationService::importEmptyEntriesSucceedsWithZeroCounts()
{
    MainSeam seam;
    QTemporaryDir listDir;
    QVERIFY(listDir.isValid());
    const QString path = writeListFile(listDir.path(), QJsonArray{});
    QVERIFY(!path.isEmpty());
    const auto imported = seam.service.importLibrary(path);
    QVERIFY(imported.ok);
    QCOMPARE(imported.entries.size(), qsizetype{0});
    QCOMPARE(imported.absorbed, 0);
    QCOMPARE(imported.skipped, 0);
}

void TstApplicationService::importDedupesSameKeyWithinFile()
{
    MainSeam seam;
    QTemporaryDir listDir;
    QVERIFY(listDir.isValid());
    const QJsonArray entries{
        listEntryObject(kContentId, QStringLiteral("第一条")),
        listEntryObject(kContentId, QStringLiteral("第二条")),
    };
    const QString path = writeListFile(listDir.path(), entries);
    QVERIFY(!path.isEmpty());
    const auto imported = seam.service.importLibrary(path);
    QVERIFY(imported.ok);
    QCOMPARE(imported.entries.size(), qsizetype{1});
    QCOMPARE(imported.entries.first().entry.title, QStringLiteral("第一条"));
    QCOMPARE(imported.skipped, 0);
    QCOMPARE(imported.absorbed, 0);
}

void TstApplicationService::importWeChatHashKeyEntryHasEmptyRoutes()
{
    MainSeam seam;
    QTemporaryDir listDir;
    QVERIFY(listDir.isValid());
    QJsonObject provenance;
    provenance.insert(QStringLiteral("backend"), QStringLiteral("wx_channels_download"));
    provenance.insert(QStringLiteral("watermarkFree"), true);
    QJsonObject entry;
    entry.insert(QStringLiteral("platform"), platforms::kWeChatChannels);
    entry.insert(QStringLiteral("contentId"), QStringLiteral("hash-key"));
    entry.insert(QStringLiteral("title"), QStringLiteral("视频号视频"));
    entry.insert(QStringLiteral("sourceUrl"), QString());
    entry.insert(QStringLiteral("mediaType"), QStringLiteral("video"));
    entry.insert(QStringLiteral("fileName"), QStringLiteral("hash-key.mp4"));
    entry.insert(QStringLiteral("provenance"), provenance);
    const QString path = writeListFile(listDir.path(), QJsonArray{entry});
    QVERIFY(!path.isEmpty());

    const auto imported = seam.service.importLibrary(path);
    QVERIFY(imported.ok);
    QCOMPARE(imported.entries.size(), qsizetype{1});
    QCOMPARE(imported.skipped, 0);
    const RoutedEntry &routed = imported.entries.first();
    QCOMPARE(routed.entry.platform, platforms::kWeChatChannels);
    QVERIFY(routed.entry.sourceUrl.isEmpty());
    // sourceUrl 空 → 没有后端接 → routes 空：点下载走不通如实报失败，不发明预检。
    QVERIFY(routed.routes.isEmpty());
}

void TstApplicationService::importCreatesNoLibraryRecordsAndTriggersNoDownload()
{
    MainSeam seam;
    QTemporaryDir listDir;
    QVERIFY(listDir.isValid());
    const QString path = writeListFile(listDir.path(), QJsonArray{listEntryObject(kContentId)});
    QVERIFY(!path.isEmpty());

    const auto imported = seam.service.importLibrary(path);
    QVERIFY(imported.ok);
    QCOMPARE(imported.entries.size(), qsizetype{1});
    // 导入只产出待下载行：不建库记录、不触发下载、不动解析批次。
    QVERIFY(seam.service.library().entries().isEmpty());
    QCOMPARE(seam.adapter.startedDownloads(), 0);
    QVERIFY(seam.service.resolvedEntries().isEmpty());
}

// 上限调到 1：七条照收，但同一时刻只有一条真起了进程；完成一条补一条。
void TstApplicationService::concurrentLimitIsConfigurableDownToOne()
{
    MainSeam seam;
    seam.service.setMaxConcurrentDownloads(1);
    QList<MediaEntry> batch;
    for (int index = 0; index < 7; ++index)
        batch.append(candidate(kTitle, kAuthor, QStringLiteral("id%1").arg(index)));
    seam.adapter.scriptResolution(batch);
    QVERIFY(seam.service.resolveUrl(batch.first().sourceUrl));

    seam.adapter.holdDownload(true);
    QCOMPARE(seam.service.downloadBatch(requestsFor(batch), TierSelection{}).size(), 7);
    QCOMPARE(seam.adapter.startedDownloads(), 1);

    seam.adapter.completeNextDownload();
    QCOMPARE(seam.adapter.startedDownloads(), 2);
    while (seam.adapter.hasHeldDownloads())
        seam.adapter.completeNextDownload();
    QCOMPARE(seam.service.library().entries().size(), qsizetype{7});
}

// 调大即生效：三条在飞、四条排队时把上限调到 5，排队的立刻补两条上来，不等谁完成。
void TstApplicationService::raisingTheLimitPumpsQueuedDownloadsImmediately()
{
    MainSeam seam;
    QList<MediaEntry> batch;
    for (int index = 0; index < 7; ++index)
        batch.append(candidate(kTitle, kAuthor, QStringLiteral("id%1").arg(index)));
    seam.adapter.scriptResolution(batch);
    QVERIFY(seam.service.resolveUrl(batch.first().sourceUrl));

    seam.adapter.holdDownload(true);
    QCOMPARE(seam.service.downloadBatch(requestsFor(batch), TierSelection{}).size(), 7);
    QCOMPARE(seam.adapter.startedDownloads(), 3);

    seam.service.setMaxConcurrentDownloads(5);
    QCOMPARE(seam.adapter.startedDownloads(), 5);
}

// 调小不取消在飞：五条在飞时把上限调到 2，一条都不打断；完成三条之后队列才继续，
// 且补到两条为止——在飞的自然跑完落到新上限。
void TstApplicationService::loweringTheLimitLetsInFlightDownloadsFinish()
{
    MainSeam seam;
    seam.service.setMaxConcurrentDownloads(5);
    QList<MediaEntry> batch;
    for (int index = 0; index < 8; ++index)
        batch.append(candidate(kTitle, kAuthor, QStringLiteral("id%1").arg(index)));
    seam.adapter.scriptResolution(batch);
    QVERIFY(seam.service.resolveUrl(batch.first().sourceUrl));

    seam.adapter.holdDownload(true);
    QCOMPARE(seam.service.downloadBatch(requestsFor(batch), TierSelection{}).size(), 8);
    QCOMPARE(seam.adapter.startedDownloads(), 5);

    seam.service.setMaxConcurrentDownloads(2);
    QCOMPARE(seam.adapter.startedDownloads(), 5); // 没有取消，也没有新起。

    seam.adapter.completeNextDownload(); // 在飞 4，仍高于新上限：不补。
    QCOMPARE(seam.adapter.startedDownloads(), 5);
    seam.adapter.completeNextDownload(); // 在飞 3：不补。
    QCOMPARE(seam.adapter.startedDownloads(), 5);
    seam.adapter.completeNextDownload(); // 在飞 2：不补。
    QCOMPARE(seam.adapter.startedDownloads(), 5);
    seam.adapter.completeNextDownload(); // 在飞 1：补一条到 2。
    QCOMPARE(seam.adapter.startedDownloads(), 6);

    while (seam.adapter.hasHeldDownloads())
        seam.adapter.completeNextDownload();
    QCOMPARE(seam.service.library().entries().size(), qsizetype{8});
    QCOMPARE(seam.adapter.startedDownloads(), 8);
}

// 界面上只有 1–8 的选项，但服务层不假设界面递对了：越界值收到边界上。
void TstApplicationService::concurrentLimitIsClampedToTheSupportedRange()
{
    MainSeam seam;
    QList<MediaEntry> batch;
    for (int index = 0; index < 10; ++index)
        batch.append(candidate(kTitle, kAuthor, QStringLiteral("id%1").arg(index)));
    seam.adapter.scriptResolution(batch);
    QVERIFY(seam.service.resolveUrl(batch.first().sourceUrl));
    seam.adapter.holdDownload(true);

    seam.service.setMaxConcurrentDownloads(0);
    QCOMPARE(seam.service.downloadBatch(requestsFor(batch), TierSelection{}).size(), 10);
    QCOMPARE(seam.adapter.startedDownloads(), 1);

    seam.service.setMaxConcurrentDownloads(99);
    QCOMPARE(seam.adapter.startedDownloads(), 8);
}

// ---- v0.3 票 09：行内暂停/恢复/取消 ----
//
// 机制 = 杀+重启（定案 2）：暂停 = 杀进程留 .part + 让出并发名额 + 尝试停进暂停账；
// 恢复 = 同参重新入队等名额（定案 7，不立即起进程）；取消 = 杀进程 + 删半截产物 +
// 行回未下载（定案 5，取消不是失败）。只有声明了 canPauseDownloads 的后端成立（定案 1/6）。

void TstApplicationService::pauseFreesTheSlotAndParksTheAttempt()
{
    MainSeam seam;
    seam.adapter.scriptPauseSupport(true);
    seam.service.setMaxConcurrentDownloads(1);
    const MediaEntry first = candidate(kTitle, kAuthor, QStringLiteral("idA"));
    const MediaEntry second = candidate(kTitle, kAuthor, QStringLiteral("idB"));
    seam.adapter.scriptResolution({first, second});
    QVERIFY(seam.service.resolveUrl(first.sourceUrl));
    seam.adapter.holdDownload(true);
    QCOMPARE(seam.service.downloadBatch(requestsFor({first, second}), TierSelection{}).size(), 2);
    QCOMPARE(seam.adapter.startedDownloads(), 1);

    QSignalSpy paused(&seam.service, &ApplicationService::downloadPaused);
    QSignalSpy failed(&seam.service, &ApplicationService::downloadFailed);
    QVERIFY(seam.service.pauseDownload(kPlatform, QStringLiteral("idA")));
    QCOMPARE(paused.count(), 1);
    QCOMPARE(paused.first().at(0).toString(), kPlatform);
    QCOMPARE(paused.first().at(1).toString(), QStringLiteral("idA"));
    // 让出名额：排队的那条立刻起（定案 2 的核心理由）。
    QCOMPARE(seam.adapter.startedDownloads(), 2);
    // 暂停不是失败：不发失败事件，适配器被要求杀进程但留半截产物。
    QCOMPARE(failed.count(), 0);
    QCOMPARE(seam.adapter.cancelCalls().size(), qsizetype{1});
    QVERIFY(!seam.adapter.cancelCalls().first().discard);
    QVERIFY(!seam.service.library().contains(kPlatform, QStringLiteral("idA")));
}

void TstApplicationService::resumeRequeuesBehindTheConcurrencyCapWithCommitments()
{
    MainSeam seam;
    seam.adapter.scriptPauseSupport(true);
    seam.service.setMaxConcurrentDownloads(1);
    MediaEntry first = candidate(kTitle, kAuthor, QStringLiteral("idA"));
    // 派发承诺（票 04/05/06）：恢复重下必须原样继承，不事后反推。
    first.pinTierFormats = true;
    first.requestedSubtitles = {QStringLiteral("en")};
    first.requestedAudioFormat = AudioFormat::Mp3;
    const MediaEntry second = candidate(kTitle, kAuthor, QStringLiteral("idB"));
    seam.adapter.scriptResolution({first, second});
    QVERIFY(seam.service.resolveUrl(first.sourceUrl));
    seam.adapter.holdDownload(true);
    const TierSelection tier{MediaType::Video, QualityTier::Resolution1080};
    QCOMPARE(seam.service.downloadBatch(requestsFor({first, second}), tier).size(), 2);
    QVERIFY(seam.service.pauseDownload(kPlatform, QStringLiteral("idA")));

    QSignalSpy resumed(&seam.service, &ApplicationService::downloadResumed);
    QVERIFY(seam.service.resumeDownload(kPlatform, QStringLiteral("idA")));
    QCOMPARE(resumed.count(), 1);
    // 恢复 = 重新入队等名额（定案 7）：上限 1 被 idB 占着，idA 不许立即起进程。
    QCOMPARE(seam.adapter.startedDownloads(), 2);

    seam.adapter.completeNextDownload(); // idB 走完，名额腾出来才轮到 idA。
    QCOMPARE(seam.adapter.startedDownloads(), 3);
    QVERIFY(seam.adapter.lastRequestedTier().has_value());
    QCOMPARE(seam.adapter.lastRequestedTier()->quality, QualityTier::Resolution1080);
    QVERIFY(seam.adapter.lastRequestedEntry().has_value());
    QCOMPARE(seam.adapter.lastRequestedEntry()->contentId, QStringLiteral("idA"));
    QVERIFY(seam.adapter.lastRequestedEntry()->pinTierFormats);
    QCOMPARE(seam.adapter.lastRequestedEntry()->requestedSubtitles,
             QStringList({QStringLiteral("en")}));
    QVERIFY(seam.adapter.lastRequestedEntry()->requestedAudioFormat.has_value());
    QVERIFY(*seam.adapter.lastRequestedEntry()->requestedAudioFormat == AudioFormat::Mp3);
}

void TstApplicationService::resumedDownloadIngestsNormally()
{
    MainSeam seam;
    seam.adapter.scriptPauseSupport(true);
    const MediaEntry scripted = candidate();
    seam.adapter.scriptResolution({scripted});
    QVERIFY(seam.service.resolveUrl(scripted.sourceUrl));
    seam.adapter.holdDownload(true);
    QVERIFY(seam.service.download(scripted, TierSelection{}));
    QVERIFY(seam.service.pauseDownload(kPlatform, kContentId));
    QVERIFY(seam.service.resumeDownload(kPlatform, kContentId));
    seam.adapter.completeNextDownload();
    QVERIFY(seam.service.library().contains(kPlatform, kContentId));
}

void TstApplicationService::cancelRunningKillsDiscardsAndFreesTheSlot()
{
    MainSeam seam;
    seam.adapter.scriptPauseSupport(true);
    seam.service.setMaxConcurrentDownloads(1);
    const MediaEntry first = candidate(kTitle, kAuthor, QStringLiteral("idA"));
    const MediaEntry second = candidate(kTitle, kAuthor, QStringLiteral("idB"));
    seam.adapter.scriptResolution({first, second});
    QVERIFY(seam.service.resolveUrl(first.sourceUrl));
    seam.adapter.holdDownload(true);
    QCOMPARE(seam.service.downloadBatch(requestsFor({first, second}), TierSelection{}).size(), 2);

    QSignalSpy cancelled(&seam.service, &ApplicationService::downloadCancelled);
    QSignalSpy failed(&seam.service, &ApplicationService::downloadFailed);
    QVERIFY(seam.service.cancelDownload(kPlatform, QStringLiteral("idA")));
    QCOMPARE(cancelled.count(), 1);
    QCOMPARE(cancelled.first().at(1).toString(), QStringLiteral("idA"));
    // 取消不是失败（ui.md 状态与反馈 5）：不标红、不发失败事件。
    QCOMPARE(failed.count(), 0);
    QCOMPARE(seam.adapter.cancelCalls().size(), qsizetype{1});
    QVERIFY(seam.adapter.cancelCalls().first().discard);
    QCOMPARE(seam.adapter.startedDownloads(), 2);
    // 取消掉的尝试不留在暂停账上：恢复无从谈起。
    QVERIFY(!seam.service.resumeDownload(kPlatform, QStringLiteral("idA")));
    // 迟到的进度不能把取消项重新放回进行中。
    QSignalSpy progress(&seam.service, &ApplicationService::downloadProgressed);
    emit seam.adapter.downloadProgressed({kPlatform, "idA", 42, 100});
    QCOMPARE(progress.size(), 0);
}

void TstApplicationService::cancelPausedDiscardsFilesWithoutAProcess()
{
    MainSeam seam;
    seam.adapter.scriptPauseSupport(true);
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    seam.adapter.holdDownload(true);
    QVERIFY(seam.service.download(candidate(), TierSelection{}));
    QVERIFY(seam.service.pauseDownload(kPlatform, kContentId));

    QSignalSpy cancelled(&seam.service, &ApplicationService::downloadCancelled);
    QVERIFY(seam.service.cancelDownload(kPlatform, kContentId));
    QCOMPARE(cancelled.count(), 1);
    // 第二次进适配器：没有在飞进程，只为删净半截产物（discard=true）。
    QCOMPARE(seam.adapter.cancelCalls().size(), qsizetype{2});
    QVERIFY(seam.adapter.cancelCalls().at(1).discard);
    QVERIFY(!seam.service.resumeDownload(kPlatform, kContentId));
    QVERIFY(!seam.service.library().contains(kPlatform, kContentId));
}

void TstApplicationService::pauseAndCancelAreRejectedOnUnsupportedBackends()
{
    MainSeam seam; // 假适配器默认不支持暂停（douyin/微信/dtk 三路的矩阵）。
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    seam.adapter.holdDownload(true);
    QVERIFY(seam.service.download(candidate(), TierSelection{}));

    QSignalSpy paused(&seam.service, &ApplicationService::downloadPaused);
    QSignalSpy cancelled(&seam.service, &ApplicationService::downloadCancelled);
    QVERIFY(!seam.service.pauseDownload(kPlatform, kContentId));
    QVERIFY(!seam.service.cancelDownload(kPlatform, kContentId));
    QCOMPARE(paused.count(), 0);
    QCOMPARE(cancelled.count(), 0);
    QCOMPARE(seam.adapter.cancelCalls().size(), qsizetype{0});
    // 下载不受影响：照旧能走完入库。
    seam.adapter.completeNextDownload();
    QVERIFY(seam.service.library().contains(kPlatform, kContentId));
}

void TstApplicationService::pauseResumeCancelRejectUnknownKeys()
{
    MainSeam seam;
    seam.adapter.scriptPauseSupport(true);
    QSignalSpy paused(&seam.service, &ApplicationService::downloadPaused);
    QSignalSpy resumed(&seam.service, &ApplicationService::downloadResumed);
    QSignalSpy cancelled(&seam.service, &ApplicationService::downloadCancelled);
    QVERIFY(!seam.service.pauseDownload(kPlatform, QStringLiteral("ghost")));
    QVERIFY(!seam.service.resumeDownload(kPlatform, QStringLiteral("ghost")));
    QVERIFY(!seam.service.cancelDownload(kPlatform, QStringLiteral("ghost")));
    QCOMPARE(paused.count(), 0);
    QCOMPARE(resumed.count(), 0);
    QCOMPARE(cancelled.count(), 0);
}

void TstApplicationService::movingWaitingTasksChangesDispatchOrder()
{
    MainSeam seam;
    seam.service.setMaxConcurrentDownloads(1);
    seam.adapter.holdDownload(true);
    const auto a = candidate(kTitle, kAuthor, "a");
    const auto b = candidate(kTitle, kAuthor, "b");
    const auto c = candidate(kTitle, kAuthor, "c");
    const auto d = candidate(kTitle, kAuthor, "d");
    const auto e = candidate(kTitle, kAuthor, "e");
    QCOMPARE(seam.service.downloadBatch(requestsFor({a,b,c,d,e}), {}).size(), 5);
    QVERIFY(seam.service.moveQueued(dedupeKey(a), "last").isEmpty());
    QVERIFY(seam.service.moveQueued(dedupeKey(d), "first").size() == 4);
    QVERIFY(!seam.service.moveQueued(dedupeKey(b), "last").isEmpty());
    QCOMPARE(seam.service.moveQueued(dedupeKey(e), dedupeKey(c)),
             QStringList({dedupeKey(d), dedupeKey(e), dedupeKey(c), dedupeKey(b)}));
    QCOMPARE(seam.adapter.startedDownloads(), 1);
    QCOMPARE(seam.adapter.lastRequestedEntry()->contentId, "a");
    for (const auto &expected : {d, e, c, b}) {
        seam.adapter.completeNextDownload();
        QCOMPARE(seam.adapter.lastRequestedEntry()->contentId, expected.contentId);
    }
    QVERIFY(seam.adapter.cancelCalls().isEmpty());
}

void TstApplicationService::queuedDownloadsCanBeManagedWithoutBackendSupport()
{
    MainSeam seam;
    seam.service.setMaxConcurrentDownloads(1);
    const MediaEntry first = candidate(kTitle, kAuthor, QStringLiteral("idA"));
    const MediaEntry second = candidate(kTitle, kAuthor, QStringLiteral("idB"));
    seam.adapter.scriptResolution({first, second});
    QVERIFY(seam.service.resolveUrl(first.sourceUrl));
    seam.adapter.holdDownload(true);
    QCOMPARE(seam.service.downloadBatch(requestsFor({first, second}), TierSelection{}).size(), 2);
    QSignalSpy failures(&seam.service, &ApplicationService::downloadFailed);
    QVERIFY(seam.service.pauseDownload(kPlatform, second.contentId));
    QCOMPARE(seam.service.activeDownloads().value(dedupeKey(second)), ActiveDownload::Paused);
    QVERIFY(seam.service.resumeDownload(kPlatform, second.contentId));
    QCOMPARE(seam.service.activeDownloads().value(dedupeKey(second)), ActiveDownload::Queued);
    QVERIFY(seam.service.cancelDownload(kPlatform, second.contentId));
    QVERIFY(!seam.service.activeDownloads().contains(dedupeKey(second)));
    QVERIFY(seam.service.download(second, {}));
    QVERIFY(seam.service.pauseDownload(kPlatform, second.contentId));
    QVERIFY(seam.service.cancelDownload(kPlatform, second.contentId));
    QCOMPARE(failures.count(), 0);
    QCOMPARE(seam.adapter.startedDownloads(), 1);
    QCOMPARE(seam.adapter.cancelCalls().size(), qsizetype{0});
}

void TstApplicationService::pausedAttemptSurvivesANewResolveBatch()
{
    MainSeam seam;
    seam.adapter.scriptPauseSupport(true);
    seam.adapter.scriptResolution({candidate()});
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    seam.adapter.holdDownload(true);
    QVERIFY(seam.service.download(candidate(), TierSelection{}));
    QVERIFY(seam.service.pauseDownload(kPlatform, kContentId));

    // 用户中途粘了新链接：解析结果整个换掉，但暂停账上的尝试不受影响（会话态）。
    seam.adapter.scriptResolution({candidate(kTitle, kAuthor, QStringLiteral("idC"))});
    QVERIFY(seam.service.resolveUrl(kOtherYouTubeUrl));
    QVERIFY(seam.service.resumeDownload(kPlatform, kContentId));
    seam.adapter.completeNextDownload();
    QVERIFY(seam.service.library().contains(kPlatform, kContentId));
}

void TstApplicationService::duplicateAttemptsAreRejectedUntilCompletion()
{
    MainSeam seam;
    seam.adapter.scriptPauseSupport(true);
    seam.adapter.holdDownload(true);
    seam.service.setMaxConcurrentDownloads(1);
    const auto first = candidate();
    const auto second = candidate(kTitle, kAuthor, QStringLiteral("second"));
    seam.adapter.scriptResolution({first});
    const auto batch = requestsFor({first, first, second});
    QCOMPARE(seam.service.downloadBatch(batch, {}).size(), 2);
    QVERIFY(seam.service.resolveUrl(kYouTubeUrl));
    QVERIFY(seam.service.downloadBatch(smartModeRequests(seam.service.resolvedEntries()), {}).isEmpty());
    QVERIFY(!seam.service.download(second, {}));
    QCOMPARE(seam.adapter.startedDownloads(), 1);
    QVERIFY(seam.service.pauseDownload(first.platform, first.contentId));
    QVERIFY(!seam.service.download(first, {}));
    QVERIFY(seam.service.cancelDownload(first.platform, first.contentId));
    QVERIFY(seam.service.download(first, {}));
    seam.adapter.completeNextDownload();
    seam.adapter.completeNextDownload();
    QVERIFY(seam.service.download(first, {}));
}

void TstApplicationService::synchronousFailuresDrainInOrder()
{
    MainSeam seam;
    seam.adapter.scriptDownloadFailure(QStringLiteral("failed"));
    seam.service.setMaxConcurrentDownloads(1);
    QList<MediaEntry> batch;
    for (int i = 0; i < 256; ++i)
        batch.append(candidate(kTitle, kAuthor, QString::number(i)));

    // 若在前一次失败回调内递归泵队列，后面接入的观察者会先看到末项。
    QSignalSpy results(&seam.service, &ApplicationService::queueFinished);
    QStringList failures;
    connect(&seam.adapter, &BackendAdapter::downloadFailed, this,
            [&](const DownloadFailure &failure) { failures.append(failure.contentId); });
    QCOMPARE(seam.service.downloadBatch(requestsFor(batch), {}).size(), batch.size());
    QCOMPARE(failures.size(), batch.size());
    for (qsizetype i = 0; i < batch.size(); ++i)
        QCOMPARE(failures.at(i), batch.at(i).contentId);
    QTRY_COMPARE(results.size(), 1);
    QCOMPARE(results.first().first().value<QueueResult>(), (QueueResult{0, 256, 0}));
}

// ---- v0.6 票 01：库目录递归重建与子目录兼容 ----

// 分层库：子目录里的条目必须与平铺时代一样被发现。两条入库条目连同同主名附件
// 整体搬进两级与一级子目录，重启重建后条目齐全、路径指向子目录、封面与字幕
// 照同主名约定发现。重建只读不写——搬进去的文件原样还在。
void TstApplicationService::rebuildRecursesIntoSubdirectories()
{
    MainSeam seam;
    seam.adapter.scriptSubtitles({QStringLiteral("en")});
    const auto nested = seam.ingest(candidate(kTitle, kAuthor, QStringLiteral("nestedId")));
    QVERIFY(nested.has_value());
    const auto shallow = seam.ingest(candidate(kTitle, kAuthor, QStringLiteral("shallowId")));
    QVERIFY(shallow.has_value());
    plantFirstFrameJpeg(nested->libraryPath);

    const QString nestedPath =
        moveEntrySet(seam.libraryDir.path(), *nested, QStringLiteral("作者/合集"));
    const QString shallowPath =
        moveEntrySet(seam.libraryDir.path(), *shallow, QStringLiteral("平台"));

    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    const auto &entries = restarted.library().entries();
    QCOMPARE(entries.size(), qsizetype{2});

    const auto nestedIt = std::ranges::find_if(entries, [](const MediaEntry &entry) {
        return entry.contentId == QStringLiteral("nestedId");
    });
    QVERIFY(nestedIt != entries.end());
    const MediaEntry nestedEntry = *nestedIt;
    QCOMPARE(nestedEntry.libraryPath, nestedPath);
    QCOMPARE(nestedEntry.localThumbnailPath, firstFramePathFor(nestedPath));
    QCOMPARE(nestedEntry.subtitleLanguages, QStringList({QStringLiteral("en")}));
    QVERIFY(QFileInfo::exists(
        QFileInfo(nestedPath).dir().filePath(QFileInfo(nestedPath).completeBaseName()
                                             + QStringLiteral(".en.srt"))));

    const auto shallowIt = std::ranges::find_if(entries, [](const MediaEntry &entry) {
        return entry.contentId == QStringLiteral("shallowId");
    });
    QVERIFY(shallowIt != entries.end());
    const MediaEntry shallowEntry = *shallowIt;
    QCOMPARE(shallowEntry.libraryPath, shallowPath);
    QVERIFY(shallowEntry.localThumbnailPath.isEmpty());
}

// 排序全局生效：依据是 sidecar 修改时间，与条目在哪个目录无关。
// 最新入库的埋在两级子目录里也要排最前，根目录的旧条目不能压住它。
void TstApplicationService::rebuildSortsSubdirectoryEntriesGloballyBySidecarTime()
{
    MainSeam seam;
    const auto root = seam.ingest(candidate(kTitle, kAuthor, QStringLiteral("rootId")));
    const auto nested = seam.ingest(candidate(kTitle, kAuthor, QStringLiteral("nestedId")));
    const auto shallow = seam.ingest(candidate(kTitle, kAuthor, QStringLiteral("shallowId")));
    QVERIFY(root.has_value() && nested.has_value() && shallow.has_value());

    const QString nestedPath =
        moveEntrySet(seam.libraryDir.path(), *nested, QStringLiteral("作者/合集"));
    const QString shallowPath =
        moveEntrySet(seam.libraryDir.path(), *shallow, QStringLiteral("平台"));

    // 三个 sidecar 拨成三个不同的修改时间：nested 最新、root 居中、shallow 最旧。
    const auto setSidecarTime = [](const QString &mediaPath, const QDateTime &when) {
        QFile sidecar(sidecarPathFor(mediaPath));
        QVERIFY(sidecar.open(QIODevice::ReadWrite));
        QVERIFY(sidecar.setFileTime(when, QFile::FileModificationTime));
    };
    const QDateTime now = QDateTime::currentDateTime();
    setSidecarTime(nestedPath, now);
    setSidecarTime(root->libraryPath, now.addDays(-1));
    setSidecarTime(shallowPath, now.addDays(-2));

    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    QCOMPARE(restarted.library().entries().size(), qsizetype{3});
    QCOMPARE(restarted.library().entries().at(0).contentId, QStringLiteral("nestedId"));
    QCOMPARE(restarted.library().entries().at(1).contentId, QStringLiteral("rootId"));
    QCOMPARE(restarted.library().entries().at(2).contentId, QStringLiteral("shallowId"));
}

// 符号链接不跟随：指向库外的目录 junction 不把外面的条目带进索引。
// junction 不需要管理员权限就能造（mklink /J）；Qt 不认它为符号链接，
// 重建靠 isJunction 显式跳过（见 collectSidecars）。
void TstApplicationService::rebuildDoesNotFollowDirectorySymlinks()
{
    MainSeam seam;
    const auto inside = seam.ingest(candidate());
    QVERIFY(inside.has_value());

    // 另一个合法库（里面有条目），用 junction 挂进本库。跟随时会多索引一条。
    MainSeam outside;
    const auto external = outside.ingest(candidate(kTitle, kAuthor, QStringLiteral("externalId")));
    QVERIFY(external.has_value());

    const QString junction = QDir(seam.libraryDir.path()).filePath(QStringLiteral("linked"));
    QCOMPARE(QProcess::execute(QStringLiteral("cmd"),
                               {QStringLiteral("/c"), QStringLiteral("mklink"), QStringLiteral("/J"),
                                QDir::toNativeSeparators(junction),
                                QDir::toNativeSeparators(outside.libraryDir.path())}),
             0);

    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    QCOMPARE(restarted.library().entries().size(), qsizetype{1});
    QCOMPARE(restarted.library().entries().first().contentId, kContentId);
}

// 文件符号链接同样不扫：指向库外合法 sidecar 的链接不进索引。媒体文件特意拷到
// 链接旁边——若链接被当成真 sidecar 扫到，媒体存在就会索引出一条，断言才分得清。
// Windows 造文件符号链接需要权限（或开发者模式），造不出就跳过本例。
void TstApplicationService::rebuildDoesNotFollowFileSymlinks()
{
    MainSeam seam;
    MainSeam outside;
    const auto external = outside.ingest(candidate(kTitle, kAuthor, QStringLiteral("externalId")));
    QVERIFY(external.has_value());

    const QString mediaName = QFileInfo(external->libraryPath).fileName();
    QVERIFY(QFile::copy(external->libraryPath,
                        QDir(seam.libraryDir.path()).filePath(mediaName)));
    const QString link = QDir(seam.libraryDir.path()).filePath(QStringLiteral("linked.json"));
    if (!QFile::link(sidecarPathFor(external->libraryPath), link))
        QSKIP("造文件符号链接需要权限，本机造不出该场景");

    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    QVERIFY(restarted.library().entries().isEmpty());
}

// 子目录条目的删除联动与平铺时代一致：媒体 + sidecar + 首帧图 + 外挂字幕一起删。
// 索引里是重启重建出来的子目录路径，删除按它走；子目录本身留着（删除只动文件）。
void TstApplicationService::removingASubdirectoryEntryDeletesAllCompanions()
{
    MainSeam seam;
    seam.adapter.scriptSubtitles({QStringLiteral("en")});
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());
    plantFirstFrameJpeg(ingested->libraryPath);
    const QString newPath =
        moveEntrySet(seam.libraryDir.path(), *ingested, QStringLiteral("作者/合集"));
    const QString subtitlePath =
        QFileInfo(newPath).dir().filePath(QFileInfo(newPath).completeBaseName()
                                          + QStringLiteral(".en.srt"));

    ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    QCOMPARE(restarted.library().entries().size(), qsizetype{1});
    QCOMPARE(restarted.library().entries().first().libraryPath, newPath);

    QVERIFY(restarted.removeFromLibrary(newPath));
    QVERIFY(!QFileInfo::exists(newPath));
    QVERIFY(!QFileInfo::exists(sidecarPathFor(newPath)));
    QVERIFY(!QFileInfo::exists(firstFramePathFor(newPath)));
    QVERIFY(!QFileInfo::exists(subtitlePath));
    QVERIFY(restarted.library().entries().isEmpty());
    QVERIFY(QDir(QFileInfo(newPath).absolutePath()).exists());

    // 删掉的东西不能被重建带回来。
    const ApplicationService again{MediaLibrary{seam.libraryDir.path()}};
    QVERIFY(again.library().entries().isEmpty());
}

// 导出清单与去重键不认识目录段：子目录条目照导（fileName 只取文件名、绝对路径不进
// 产物），contains 照命中——「已处理」标记与微信跳入库两条消费链不因分目录断掉。
void TstApplicationService::subdirectoryEntriesExportAndDedupeLikeFlatOnes()
{
    MainSeam seam;
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());
    moveEntrySet(seam.libraryDir.path(), *ingested, QStringLiteral("子目录"));

    ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    QVERIFY(restarted.library().contains(kPlatform, kContentId));
    QVERIFY(!restarted.library().contains(kPlatform, QStringLiteral("notInLibrary")));

    const QJsonArray exported = restarted.library().exportedEntries();
    QCOMPARE(exported.size(), qsizetype{1});
    const QJsonObject shape = exported.first().toObject();
    const QString mediaName = QFileInfo(ingested->libraryPath).fileName();
    QCOMPARE(shape.value(QStringLiteral("fileName")).toString(), mediaName);
    QCOMPARE(shape.value(QStringLiteral("contentId")).toString(), kContentId);
    QCOMPARE(shape.value(QStringLiteral("platform")).toString(), kPlatform);
    QVERIFY(!shape.value(QStringLiteral("fileName")).toString().contains(u'/'));
}

// 平铺库结果一字不变：修改时间全同时，次序与旧 QDir::Time 扫描一致（含仅大小写
// 不同的名字打平）。期望次序取 QDir 的公开行为，不手抄排序逻辑。
void TstApplicationService::flatRebuildOrderMatchesTheOldTimeSort()
{
    MainSeam seam;
    const QStringList ids{QStringLiteral("alpha"), QStringLiteral("Beta"),
                          QStringLiteral("beta"), QStringLiteral("gamma")};
    for (const QString &id : ids) {
        const auto ingested = seam.ingest(candidate(kTitle, kAuthor, id));
        QVERIFY(ingested.has_value());
    }

    // 全部 sidecar 拨到同一修改时间，逼出打平分支。
    const QDateTime sameTime = QDateTime::currentDateTime().addDays(-1);
    const QFileInfoList sidecars =
        QDir(seam.libraryDir.path()).entryInfoList({QStringLiteral("*.json")}, QDir::Files);
    QCOMPARE(sidecars.size(), qsizetype{4});
    for (const QFileInfo &info : sidecars) {
        QFile file(info.absoluteFilePath());
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.setFileTime(sameTime, QFile::FileModificationTime));
    }

    const QFileInfoList expected = QDir(seam.libraryDir.path()).entryInfoList(
        {QStringLiteral("*.json")}, QDir::Files, QDir::Time);
    QStringList expectedNames;
    for (const QFileInfo &info : expected)
        expectedNames.append(info.fileName());

    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    QStringList actualNames;
    for (const MediaEntry &entry : restarted.library().entries())
        actualNames.append(QFileInfo(sidecarPathFor(entry.libraryPath)).fileName());
    QCOMPARE(actualNames, expectedNames);
}

// 三种「不索引」待遇在子目录里不变：没有 sidecar、sidecar 读不懂、媒体文件不在——
// 都不报错、不猜测，重建只读不写，坏 sidecar 与孤儿媒体原样留着。
void TstApplicationService::subdirectorySidecarsKeepTheSkipRules()
{
    MainSeam seam;
    const auto good = seam.ingest(candidate(kTitle, kAuthor, QStringLiteral("goodId")));
    const auto broken = seam.ingest(candidate(kTitle, kAuthor, QStringLiteral("brokenId")));
    const auto gone = seam.ingest(candidate(kTitle, kAuthor, QStringLiteral("goneId")));
    QVERIFY(good.has_value() && broken.has_value() && gone.has_value());
    moveEntrySet(seam.libraryDir.path(), *good, QStringLiteral("好"));
    const QString brokenPath =
        moveEntrySet(seam.libraryDir.path(), *broken, QStringLiteral("坏"));
    const QString gonePath =
        moveEntrySet(seam.libraryDir.path(), *gone, QStringLiteral("丢"));

    QFile brokenSidecar(sidecarPathFor(brokenPath));
    QVERIFY(brokenSidecar.open(QIODevice::WriteOnly | QIODevice::Truncate));
    brokenSidecar.write("not json at all");
    brokenSidecar.close();

    QVERIFY(QFile::remove(gonePath));

    const QString stray =
        QDir(seam.libraryDir.path()).filePath(QStringLiteral("好/自己拷进来的.mp4"));
    QFile strayFile(stray);
    QVERIFY(strayFile.open(QIODevice::WriteOnly));
    strayFile.write("stray");
    strayFile.close();

    WarningCollector warnings;
    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    const QByteArray why = warnings.messages().join(QStringLiteral("; ")).toUtf8();
    QVERIFY2(warnings.messages().isEmpty(), why.constData());
    QCOMPARE(restarted.library().entries().size(), qsizetype{1});
    QCOMPARE(restarted.library().entries().first().contentId, QStringLiteral("goodId"));
    QVERIFY(QFileInfo::exists(sidecarPathFor(brokenPath)));
    QVERIFY(QFileInfo::exists(stray));
    QVERIFY(QFileInfo::exists(sidecarPathFor(gonePath)));
}

// 用户把同一条目复制进两个目录：同名 + 同修改时间，次序由完整路径打平决定，
// 不落入 std::sort 对等价元素的未定义次序。
void TstApplicationService::sameNameSameTimeEntriesInDifferentDirectoriesSortByPath()
{
    MainSeam seam;
    const auto ingested = seam.ingest(candidate());
    QVERIFY(ingested.has_value());
    const QString firstPath = moveEntrySet(seam.libraryDir.path(), *ingested, QStringLiteral("A"));

    const QFileInfo firstMedia(firstPath);
    const QDir secondDir(QDir(seam.libraryDir.path()).filePath(QStringLiteral("B")));
    QVERIFY(secondDir.mkpath(QStringLiteral(".")));
    const QStringList names{firstMedia.fileName(),
                            QFileInfo(sidecarPathFor(firstPath)).fileName(),
                            QFileInfo(firstFramePathFor(firstPath)).fileName()};
    for (const QString &name : names) {
        const QString from = firstMedia.dir().filePath(name);
        if (QFileInfo::exists(from))
            QVERIFY(QFile::copy(from, secondDir.filePath(name)));
    }
    const QString secondPath = secondDir.filePath(firstMedia.fileName());

    const QDateTime sameTime = QDateTime::currentDateTime().addDays(-1);
    for (const QString &path : {firstPath, secondPath}) {
        QFile sidecar(sidecarPathFor(path));
        QVERIFY(sidecar.open(QIODevice::ReadWrite));
        QVERIFY(sidecar.setFileTime(sameTime, QFile::FileModificationTime));
    }

    const ApplicationService restarted{MediaLibrary{seam.libraryDir.path()}};
    QCOMPARE(restarted.library().entries().size(), qsizetype{2});
    QCOMPARE(restarted.library().entries().at(0).libraryPath, firstPath);
    QCOMPARE(restarted.library().entries().at(1).libraryPath, secondPath);
}

QTEST_GUILESS_MAIN(TstApplicationService)

#include "tst_applicationservice.moc"
