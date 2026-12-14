#include <core/coverfetcher.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>

namespace octograb {

namespace {

// 同时在飞的封面请求上限。封面是几十 KB 的小图，网络-bound 而非 CPU-bound，比下载的 3 宽一点；
// 几百条的频道也不一次起几百个请求，免得被平台限流。
constexpr int kMaxConcurrentCovers = 4;
// 单条封面的超时。一张小图几秒就该回来，30 秒还没完多半是连接卡了——丢掉跳下一条，
// 迟到的 finished 认不出在飞记录就自然被忽略。装饰性兜底不值得让队列陪一条坏连接等下去。
constexpr int kTimeoutMs = 30000;
// 封面与首帧同规格（ADR-0012/0013）：宽 320px 等比、JPEG 高质量档。
constexpr int kCoverWidth = 320;
constexpr int kJpegQuality = 90;

} // namespace

QString defaultCoverCacheDirectory()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation))
        .filePath(QStringLiteral("covers"));
}

CoverFetcher::CoverFetcher(QString cacheDirectory, HttpTransfer *transfer, QObject *parent)
    : QObject(parent), m_cacheDirectory(std::move(cacheDirectory)), m_transfer(transfer)
{
    if (!m_transfer)
        return;
    // 空路径会被 QDir 当作当前目录。只清理由 stagedCoverPath 生成的封面。
    const QDir dir(m_cacheDirectory);
    if (!dir.isAbsolute() || dir.isRoot() || !dir.mkpath(QStringLiteral("."))) {
        m_transfer = nullptr;
        m_cacheDirectory.clear();
        return;
    }
    const QRegularExpression coverName(QStringLiteral("^[0-9a-f]{40}\\.jpg$"));
    for (const QString &name : dir.entryList(QDir::Files | QDir::NoSymLinks)) {
        if (coverName.match(name).hasMatch())
            QFile::remove(dir.filePath(name));
    }

    connect(m_transfer, &HttpTransfer::finished, this, &CoverFetcher::onFinished);
}

const QString &CoverFetcher::cacheDirectory() const
{
    return m_cacheDirectory;
}

QString CoverFetcher::stagedCoverPath(const QString &platform, const QString &contentId) const
{
    if (m_cacheDirectory.isEmpty())
        return {};
    // 内容 ID 可能含文件系统不安全的字符，用键的 sha1 十六进制做文件名：确定、安全、可推导。
    const QByteArray key = (platform + QLatin1Char(':') + contentId).toUtf8();
    const QString name = QString::fromLatin1(
        QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex());
    return QDir(m_cacheDirectory).filePath(name + QStringLiteral(".jpg"));
}

void CoverFetcher::fetch(const MediaEntry &entry)
{
    if (!m_transfer || !entry.thumbnailUrl.isValid())
        return;
    const Key key{entry.platform, entry.contentId};
    if (isPending(key))
        return;
    // 临时区已有现成封面（本会话早先解析过同一条）：不重下，直接报。
    const QString path = stagedCoverPath(key.platform, key.contentId);
    if (QFileInfo::exists(path)) {
        emit coverReady(key.platform, key.contentId, path);
        return;
    }
    m_queue.append(Request{entry.thumbnailUrl, key});
    pump();
}

void CoverFetcher::fetchAll(const QList<MediaEntry> &entries)
{
    for (const MediaEntry &entry : entries)
        fetch(entry);
}

bool CoverFetcher::isPending(const Key &key) const
{
    for (const Request &request : m_queue) {
        if (request.key == key)
            return true;
    }
    for (const InFlight &flight : m_inFlight) {
        if (flight.keys.contains(key))
            return true;
    }
    return false;
}

void CoverFetcher::pump()
{
    while (m_inFlight.size() < kMaxConcurrentCovers && !m_queue.isEmpty()) {
        const Request request = m_queue.takeFirst();
        if (m_inFlight.contains(request.url)) {
            // 同 URL 已在飞（NetworkTransfer 对同 URL 只起一次请求）：挂到那一次上等结果。
            m_inFlight[request.url].keys.append(request.key);
            continue;
        }
        auto *timeout = new QTimer(this);
        timeout->setSingleShot(true);
        timeout->setInterval(kTimeoutMs);
        const QUrl url = request.url;
        connect(timeout, &QTimer::timeout, this, [this, url] { finishFlight(url); });
        m_inFlight.insert(url, InFlight{{request.key}, timeout});
        timeout->start();
        m_transfer->get(url);
    }
}

void CoverFetcher::onFinished(const QUrl &url, const QByteArray &payload, const QString &error)
{
    if (!m_inFlight.contains(url))
        return; // 超时已丢掉的请求，迟到的结果忽略。
    if (error.isEmpty())
        deliver(url, payload);
    // 失败静默：不写盘、不发信号，首帧兜底顶上。
    finishFlight(url);
}

void CoverFetcher::finishFlight(const QUrl &url)
{
    const auto flight = m_inFlight.find(url);
    if (flight == m_inFlight.end())
        return;
    flight->timeout->stop();
    flight->timeout->deleteLater();
    m_inFlight.erase(flight);
    pump();
}

void CoverFetcher::deliver(const QUrl &url, const QByteArray &payload)
{
    QImage image = QImage::fromData(payload);
    if (image.isNull())
        return; // 解不了码（webp 等）：不写一张本机显示不了的图，让首帧顶上。
    if (image.width() > kCoverWidth)
        image = image.scaledToWidth(kCoverWidth, Qt::SmoothTransformation);

    const QList<Key> keys = m_inFlight.value(url).keys;
    for (const Key &key : keys) {
        const QString path = stagedCoverPath(key.platform, key.contentId);
        if (image.save(path, "JPG", kJpegQuality))
            emit coverReady(key.platform, key.contentId, path);
    }
}

} // namespace octograb