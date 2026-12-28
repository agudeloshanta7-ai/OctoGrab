#include <core/medialibrary.h>

#include <algorithm>

#include <QDir>
#include <QCryptographicHash>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QUrl>

#include <core/backendid.h>
#include <core/namingtemplate.h>

namespace octograb {

IngestFile IngestFile::capture(const QString &path)
{
    QFile file(path);
    const QFileInfo info(path);
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!info.isFile() || info.isSymLink() || info.size() <= 0
        || !file.open(QIODevice::ReadOnly) || !hash.addData(&file)
        || file.error() != QFile::NoError || file.pos() != info.size())
        return {path, {}};
    return {path, hash.result()};
}

bool IngestFile::matches(const QString &location) const
{
    return !sha256.isEmpty() && capture(location).sha256 == sha256;
}

QStringList IngestProduct::subtitlePaths() const
{
    QStringList paths;
    for (const auto &subtitle : subtitles)
        paths.append(subtitle.path);
    return paths;
}

QString libraryThumbnailPath(const QString &libraryPath)
{
    const QFileInfo mediaFile(libraryPath);
    return mediaFile.dir().filePath(mediaFile.completeBaseName() + QStringLiteral(".jpg"));
}

QString librarySubtitlePath(const QString &libraryPath, const QString &language)
{
    const QFileInfo mediaFile(libraryPath);
    return mediaFile.dir().filePath(mediaFile.completeBaseName() + QLatin1Char('.') + language
                                    + QStringLiteral(".srt"));
}

QString subtitleLanguageFromFileName(const QString &fileName)
{
    if (!fileName.endsWith(QStringLiteral(".srt")))
        return {};
    const QString base = QFileInfo(fileName).completeBaseName();
    if (!base.contains(QLatin1Char('.')))
        return {};
    return base.section(QLatin1Char('.'), -1);
}

namespace {

// 首帧图靠命名约定发现（票 20，ADR-0012）：同主名 .jpg 在就填，不在就留空。
// 入库与重建都走这里——两条路读出来的条目不该长得不一样。
// sidecar 不加键、不改字节，本地路径只活在这个内存字段上。
void discoverLocalThumbnail(MediaEntry &entry)
{
    const QString thumbnailPath = libraryThumbnailPath(entry.libraryPath);
    if (QFileInfo::exists(thumbnailPath))
        entry.localThumbnailPath = thumbnailPath;
}

const QString kSidecarSuffix = QStringLiteral("json");

// sidecar 的键名，写与读共用这一组常量。两边各抄一遍字面量的话，对不上时重建不报错，
// 只是静默丢掉那个字段——比报错更难查。
const QString kKeyPlatform = QStringLiteral("platform");
const QString kKeyContentId = QStringLiteral("contentId");
const QString kKeyTitle = QStringLiteral("title");
const QString kKeySourceUrl = QStringLiteral("sourceUrl");
const QString kKeyThumbnailUrl = QStringLiteral("thumbnailUrl");
const QString kKeyMediaType = QStringLiteral("mediaType");
const QString kKeyFileName = QStringLiteral("fileName");
const QString kKeyAuthor = QStringLiteral("author");
const QString kKeyDurationSeconds = QStringLiteral("durationSeconds");
const QString kKeySizeBytes = QStringLiteral("sizeBytes");
const QString kKeyResolutionHeight = QStringLiteral("resolutionHeight");
const QString kKeyFps = QStringLiteral("fps");
const QString kKeyUploadDate = QStringLiteral("uploadDate");
const QString kKeyProvenance = QStringLiteral("provenance");
const QString kKeyBackend = QStringLiteral("backend");
const QString kKeyWatermarkFree = QStringLiteral("watermarkFree");
const QString kKeyCollection = QStringLiteral("collection");
const QString kKeyCollectionKind = QStringLiteral("kind");
const QString kKeyCollectionTitle = QStringLiteral("title");
const QString kKeyCollectionId = QStringLiteral("id");
const QString kKeyCollectionIndex = QStringLiteral("index");
const QString kKeySubtitleLanguages = QStringLiteral("subtitleLanguages");

QString fileNameFor(const QString &stem, const QString &suffix)
{
    return suffix.isEmpty() ? stem : stem + u'.' + suffix;
}

// 库目录可能在另一块盘上（用户要把素材放到大容量盘），而 QFile::rename 跨卷会失败。
bool moveFile(const QString &from, const QString &to)
{
    if (QFile::rename(from, to))
        return true;
    if (!QFile::copy(from, to))
        return false;
    return QFile::remove(from);
}

} // namespace

// sidecar 的键形状（v0.3 票 07 起写 sidecar 与导出清单共用）：缺的字段整段省略，
// 不写 null——读回来的时候「没有这个键」就是「后端没报」。
QJsonObject sidecarObjectFor(const MediaEntry &entry,
                             const Provenance &provenance,
                             const QString &mediaFileName)
{
    QJsonObject sidecar;
    sidecar.insert(kKeyPlatform, entry.platform);
    sidecar.insert(kKeyContentId, entry.contentId);
    if (!entry.webAddressKey.isEmpty())
        sidecar.insert("webAddressKey", entry.webAddressKey);
    sidecar.insert(kKeyTitle, entry.title);
    sidecar.insert(kKeySourceUrl, entry.sourceUrl.toString());
    // 缩略图地址跟着一起存：票 03 只靠扫描库目录重建索引，不存就重建不出条目行的图。
    if (entry.thumbnailUrl.isValid())
        sidecar.insert(kKeyThumbnailUrl, entry.thumbnailUrl.toString());
    sidecar.insert(kKeyMediaType, mediaTypeName(entry.mediaType));
    // 媒体文件名单独存一份：sidecar 与媒体文件同主名但不同扩展名，
    // 只靠 sidecar 自己的名字推不出媒体文件叫什么。
    sidecar.insert(kKeyFileName, mediaFileName);
    if (!entry.author.isEmpty())
        sidecar.insert(kKeyAuthor, entry.author);
    if (entry.durationSeconds.has_value())
        sidecar.insert(kKeyDurationSeconds, *entry.durationSeconds);
    if (entry.sizeBytes.has_value())
        sidecar.insert(kKeySizeBytes, *entry.sizeBytes);
    if (entry.resolutionHeight.has_value())
        sidecar.insert(kKeyResolutionHeight, *entry.resolutionHeight);
    if (entry.fps.has_value())
        sidecar.insert(kKeyFps, *entry.fps);
    if (entry.uploadDate.has_value())
        sidecar.insert(kKeyUploadDate, entry.uploadDate->toString(Qt::ISODate));

    QJsonObject provenanceObject;
    provenanceObject.insert(kKeyBackend, backendName(provenance.backend));
    provenanceObject.insert(kKeyWatermarkFree, provenance.watermarkFree);
    sidecar.insert(kKeyProvenance, provenanceObject);

    // 合集信息（票 05）：媒体库的「播放列表」「频道」两个分类全靠它，不存就重启后空掉。
    // ID 与序号（v0.6 票 02）缺省不写键——老 sidecar 与无 ID 来源读回来就是 nullopt。
    if (entry.collection.has_value()) {
        QJsonObject collectionObject;
        collectionObject.insert(kKeyCollectionKind, collectionKindName(entry.collection->kind));
        collectionObject.insert(kKeyCollectionTitle, entry.collection->title);
        if (entry.collection->id.has_value())
            collectionObject.insert(kKeyCollectionId, *entry.collection->id);
        if (entry.collection->index.has_value())
            collectionObject.insert(kKeyCollectionIndex, *entry.collection->index);
        sidecar.insert(kKeyCollection, collectionObject);
    }

    // 外挂字幕语言清单（v0.3 票 05）：重建靠它发现同主名 .<lang>.srt。空清单整段省略。
    if (!entry.subtitleLanguages.isEmpty())
        sidecar.insert(kKeySubtitleLanguages, QJsonArray::fromStringList(entry.subtitleLanguages));

    return sidecar;
}

namespace {

bool writeSidecar(const QString &sidecarPath,
                  const MediaEntry &entry,
                  const Provenance &provenance,
                  const QString &mediaFileName)
{
    const QJsonObject sidecar = sidecarObjectFor(entry, provenance, mediaFileName);
    QSaveFile file(sidecarPath);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    const QByteArray data = QJsonDocument(sidecar).toJson(QJsonDocument::Indented);
    return file.write(data) == data.size() && file.commit();
}

} // namespace

// sidecar 对象 → 条目（v0.3 票 07 起库重建与导入清单共用）。键名与 sidecarObjectFor 共用
// 上面那一组常量。硬门槛：platform / contentId / fileName / mediaType / backend 缺一即弃。
// 定义在匿名命名空间之外，导入清单（applicationservice.cpp）才调得到。
//
// 读不出条目就返回 std::nullopt。「缺 sidecar」与「sidecar 读不懂」是同一种待遇：
// 不索引、不报错、不猜——猜出来的字段会变成一个界面上看得见、库里其实没有的东西。
// 这里只认对象形状，不查媒体文件在不在、不填 libraryPath / localThumbnailPath：
// 那两件事是「库目录是事实来源」的产物，归下面那个按文件读的外壳做，导入清单免查文件存在。
std::optional<MediaEntry> entryFromSidecarObject(const QJsonObject &sidecar)
{
    const QString platform = sidecar.value(kKeyPlatform).toString();
    const QString contentId = sidecar.value(kKeyContentId).toString();
    const QString fileName = sidecar.value(kKeyFileName).toString();
    // 平台与内容 ID 是去重键的两半，fileName 是找到媒体文件的唯一线索：缺一个就认不出
    // 这是哪条内容，索引里留着只会和别的条目撞键。
    if (platform.isEmpty() || contentId.isEmpty() || fileName.isEmpty())
        return std::nullopt;

    const auto mediaType = mediaTypeForName(sidecar.value(kKeyMediaType).toString());
    if (!mediaType)
        return std::nullopt;

    const QJsonObject provenanceObject = sidecar.value(kKeyProvenance).toObject();
    const auto backend = backendIdForName(provenanceObject.value(kKeyBackend).toString());
    if (!backend)
        return std::nullopt;

    MediaEntry entry;
    entry.platform = platform;
    entry.contentId = contentId;
    entry.readWebAddressKey(sidecar.value("webAddressKey").toString());
    entry.title = sidecar.value(kKeyTitle).toString();
    entry.sourceUrl = QUrl{sidecar.value(kKeySourceUrl).toString()};
    entry.thumbnailUrl = QUrl{sidecar.value(kKeyThumbnailUrl).toString()};
    entry.mediaType = *mediaType;

    // 存在的键才读：没有这个键就是「后端没报」，字段留在 nullopt 上，不填零值。
    if (sidecar.contains(kKeyAuthor))
        entry.author = sidecar.value(kKeyAuthor).toString();
    if (sidecar.contains(kKeyDurationSeconds))
        entry.durationSeconds = sidecar.value(kKeyDurationSeconds).toVariant().toLongLong();
    if (sidecar.contains(kKeySizeBytes))
        entry.sizeBytes = sidecar.value(kKeySizeBytes).toVariant().toLongLong();
    if (sidecar.contains(kKeyResolutionHeight))
        entry.resolutionHeight = sidecar.value(kKeyResolutionHeight).toInt();
    if (sidecar.contains(kKeyFps)) {
        // 与解析侧同一条门：0 按没报，手改/老 sidecar 写 0 也不显「0fps」。
        const int fps = sidecar.value(kKeyFps).toInt();
        if (fps > 0)
            entry.fps = fps;
    }
    // 解析不出来的日期当成没有：存一个无效的 QDate 进去，界面就得多判一种「有值但没意义」。
    if (const QDate uploadDate =
            QDate::fromString(sidecar.value(kKeyUploadDate).toString(), Qt::ISODate);
        uploadDate.isValid())
        entry.uploadDate = uploadDate;

    entry.provenance = Provenance{*backend,
                                  provenanceObject.value(kKeyWatermarkFree).toBool()};

    // 合集与上面几个字段不同待遇：认不出的种类只丢这一个字段，整条照索引。
    // 平台 / 内容 ID / 文件名 / 类型 / 后端决定的是「这条内容是什么、由谁下的」，
    // 认不出就等于认不出这条条目；合集只是一个分类标签，为一个读不懂的标签把整条库条目
    // 从索引里踢出去，界面上就成了「库目录里有这个文件、应用里找不到」——正是票 03 立的
    // 「库目录是唯一事实来源」的反面。将来种类多一个取值时，老版本读到它也不该丢条目。
    const QJsonObject collectionObject = sidecar.value(kKeyCollection).toObject();
    const QString collectionTitle = collectionObject.value(kKeyCollectionTitle).toString();
    if (const auto kind =
            collectionKindForName(collectionObject.value(kKeyCollectionKind).toString());
        kind && !collectionTitle.isEmpty()) {
        Collection collection{*kind, collectionTitle};
        // 新键（v0.6 票 02）读不懂只丢该键，不丢合集更不丢条目——与 kind 同一条政策。
        // id 只认非空字符串（toString 对非字符串给空串）；index 只认正整数
        //（toInt 对小数给默认值 0，与 fps 同一条门），0/负数/非数字按没报。
        // 老 sidecar 无这两个键，留在 nullopt。
        const QString collectionId = collectionObject.value(kKeyCollectionId).toString();
        if (!collectionId.isEmpty())
            collection.id = collectionId;
        const QJsonValue indexValue = collectionObject.value(kKeyCollectionIndex);
        if (indexValue.isDouble() && indexValue.toInt() > 0)
            collection.index = indexValue.toInt();
        entry.collection = collection;
    }

    // 外挂字幕语言清单（v0.3 票 05）：没有这个键就是没有字幕，字段留空。
    const QJsonArray subtitleArray = sidecar.value(kKeySubtitleLanguages).toArray();
    for (const QJsonValue &value : subtitleArray) {
        if (!value.toString().isEmpty())
            entry.subtitleLanguages.append(value.toString());
    }
    return entry;
}

namespace {

// 按文件读 sidecar 的外壳（库重建专用）：在对象形状之上再叠「库目录是事实来源」那两件事——
// 媒体文件不在了就不索引，libraryPath 与本地首帧图按盘上事实填。导入清单不走这一层。
std::optional<MediaEntry> entryFromSidecar(const QFileInfo &sidecarFile)
{
    QFile file(sidecarFile.absoluteFilePath());
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    const QJsonObject sidecar = QJsonDocument::fromJson(file.readAll()).object();

    auto entry = entryFromSidecarObject(sidecar);
    if (!entry)
        return std::nullopt;

    const QString libraryPath =
        sidecarFile.dir().absoluteFilePath(sidecar.value(kKeyFileName).toString());
    // 媒体文件不在了（用户在文件管理器里删掉了）：库目录是事实来源，索引跟着它走。
    if (!QFileInfo::exists(libraryPath))
        return std::nullopt;

    entry->libraryPath = libraryPath;
    discoverLocalThumbnail(*entry);
    return entry;
}

} // namespace

MediaLibrary::MediaLibrary(QString libraryDirectory)
    : m_libraryDirectory(std::move(libraryDirectory))
    , m_namingPattern(defaultNamingPattern())
{
}

const QString &MediaLibrary::directory() const
{
    return m_libraryDirectory;
}

void MediaLibrary::setDirectory(const QString &libraryDirectory)
{
    m_libraryDirectory = libraryDirectory;
    // 索引是旧目录的，留着就成了"库里有其实不在库里的条目"。
    m_entries.clear();
}

bool MediaLibrary::setNamingPattern(const QString &pattern)
{
    if (validateNamingPattern(pattern))
        return false; // 非法不生效，保留原模板
    m_namingPattern = pattern;
    return true;
}

QString MediaLibrary::namingPattern() const
{
    return m_namingPattern;
}

void MediaLibrary::setDirectoryRule(DirectoryRule rule)
{
    m_directoryRule = rule;
}

DirectoryRule MediaLibrary::directoryRule() const
{
    return m_directoryRule;
}

const QList<MediaEntry> &MediaLibrary::entries() const
{
    return m_entries;
}

QJsonArray MediaLibrary::exportedEntries() const
{
    // 导出 = 聚合 sidecar（v0.3 票 07）：逐条复用写侧那一份键形状，零新序列化逻辑。
    // 库序（最近入库在前）原样写，无视 tab/搜索/排序。库条目的 provenance 必有值
    //（入库与重建的硬门槛），fileName 从库路径派生——绝对路径不进产物，只取文件名。
    QJsonArray entries;
    for (const MediaEntry &entry : m_entries) {
        entries.append(sidecarObjectFor(entry,
                                        *entry.provenance,
                                        QFileInfo(entry.libraryPath).fileName()));
    }
    return entries;
}

bool MediaLibrary::contains(const QString &platform, const QString &contentId) const
{
    return std::ranges::any_of(m_entries,
                               [&](const MediaEntry &candidate) {
                                   return candidate.platform == platform
                                          && candidate.contentId == contentId;
                               });
}

namespace {

// 递归收集文件（v0.6 票 01 / 04）。NoSymLinks 挡住文件与目录的真符号链接；
// Windows junction 不被 Qt 认作符号链接（isSymLink 为 false），NoSymLinks 挡不住，
// 要再按 isJunction 显式跳过——QDirIterator::Subdirectories 会跟进 junction，
// 所以这里不用它，显式递归。名字过滤器照旧交给 QDir，大小写语义与平铺时代一致。
// 空名字过滤器收全部文件（落点兜底扫描用）；sidecar 重建传 "*.json"。
void collectFiles(const QDir &directory, const QStringList &nameFilters, QList<QFileInfo> &files)
{
    files.append(directory.entryInfoList(nameFilters, QDir::Files | QDir::NoSymLinks));
    const QFileInfoList subdirs =
        directory.entryInfoList(QDir::Dirs | QDir::NoSymLinks | QDir::NoDotAndDotDot);
    for (const QFileInfo &subdir : subdirs) {
        if (subdir.isJunction())
            continue;
        collectFiles(QDir(subdir.absoluteFilePath()), nameFilters, files);
    }
}

void collectSidecars(const QDir &directory, QList<QFileInfo> &sidecars)
{
    collectFiles(directory, {QStringLiteral("*.") + kSidecarSuffix}, sidecars);
}

} // namespace

void MediaLibrary::rebuild()
{
    // 递归扫描（v0.6 票 01）：子目录里的条目与平铺时代一样被发现。不跟随符号链接。
    // 全局按 sidecar 修改时间排序，新的在前：sidecar 是入库那一刻写下的新文件，
    // 媒体文件的时间会被移动、复制与用户改动带偏。
    QList<QFileInfo> sidecars;
    collectSidecars(QDir(m_libraryDirectory), sidecars);
    // 同时间按文件名排，与平铺时代 QDir::Time 的次序一致（平铺库结果一字不变；
    // QDateTime 是毫秒精度，与 QDir 内部的 msecsTo 比较等价）。跨目录可能同名同时间
    //（用户复制了条目），再按完整路径打平，保证次序确定。
    std::sort(sidecars.begin(), sidecars.end(), [](const QFileInfo &a, const QFileInfo &b) {
        const QDateTime timeA = a.lastModified();
        const QDateTime timeB = b.lastModified();
        if (timeA != timeB)
            return timeA > timeB;
        if (a.fileName() != b.fileName())
            return a.fileName() < b.fileName();
        return a.absoluteFilePath() < b.absoluteFilePath();
    });

    QList<MediaEntry> rebuilt;
    rebuilt.reserve(sidecars.size());
    for (const QFileInfo &sidecarFile : sidecars) {
        if (auto entry = entryFromSidecar(sidecarFile))
            rebuilt.append(std::move(*entry));
    }
    m_entries = std::move(rebuilt);
}

namespace {

QByteArray pathHash(const QString &path)
{
    return QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha256);
}

// 整路径上限（v0.6 票 04）：Windows MAX_PATH 260 之下留余量。超长按「先砍标题段」
// 政策收紧主名预算（引擎在更小预算里重组装），不得产出无法落盘的路径。
constexpr int kMaxLibraryPathLength = 255;

QString destinationFor(const QDir &library, const IngestProduct &product, const QString &pattern,
                       DirectoryRule rule)
{
    const QString tail = product.copyNumber == 1 ? QString() : QStringLiteral(" (%1)").arg(product.copyNumber);
    // 目录段（v0.6 票 04）：缺值空串回落库根，不造「未知」目录。
    const QString segment = directorySegmentFor(product.entry, rule);
    const QDir targetDir = segment.isEmpty() ? library : QDir(library.filePath(segment));
    const QString extension = QFileInfo(product.ready->path).suffix();
    // 整路径预算：库根/目录段与扩展名占去的长度之外，主名（含撞名后缀）还能用多少。
    const int overhead =
        targetDir.absolutePath().size() + 1 + (extension.isEmpty() ? 0 : extension.size() + 1);
    const QString stem =
        renderNamingPattern(product.entry, pattern, tail.size(), kMaxLibraryPathLength - overhead)
        + tail;
    const auto path = targetDir.absoluteFilePath(fileNameFor(stem, extension));
    if (product.destinationHash.isEmpty() || pathHash(path) == product.destinationHash)
        return path;
    // 队列中的标题和作者可能已脱敏，不能依赖它们还原原文件名。递归扫描（含子目录）
    // 按落点哈希认回已搬移的文件——子目录落点的中断恢复也走这里（v0.6 票 04）。
    QList<QFileInfo> files;
    collectFiles(library, {}, files);
    for (const auto &file : files) {
        if (pathHash(file.absoluteFilePath()) == product.destinationHash)
            return file.absoluteFilePath();
    }
    return {};
}

QString metadataPath(const QString &destination)
{
    const QFileInfo file(destination);
    return file.dir().filePath(fileNameFor(file.completeBaseName(), kSidecarSuffix));
}

QString languageOf(const IngestFile &subtitle)
{
    return subtitleLanguageFromFileName(QFileInfo(subtitle.path).fileName());
}

} // namespace

bool MediaLibrary::prepareIngest(IngestProduct &product) const
{
    if (m_libraryDirectory.isEmpty() || !product.ready || product.ready->sha256.isEmpty())
        return false;
    const QDir library(m_libraryDirectory);
    if (!product.destinationHash.isEmpty())
        return pathHash(destinationFor(library, product, m_namingPattern, m_directoryRule))
               == product.destinationHash;
    if (!library.mkpath("."))
        return false;
    // 不占用无主附件，也不把同一个内容 ID 的另一个版本认作本次结果。
    for (;; ++product.copyNumber) {
        const auto path = destinationFor(library, product, m_namingPattern, m_directoryRule);
        if (QFileInfo::exists(path) || QFileInfo::exists(metadataPath(path))
            || QFileInfo::exists(libraryThumbnailPath(path)))
            continue;
        if (std::ranges::any_of(product.subtitles, [&](const auto &s) {
                return QFileInfo::exists(librarySubtitlePath(path, languageOf(s)));
            }))
            continue;
        // 子目录建起来（v0.6 票 04）：建失败按现有入库失败语义，整条不入库。
        if (!QDir(QFileInfo(path).absolutePath()).mkpath("."))
            return false;
        product.destinationHash = pathHash(path);
        return true;
    }
}

std::optional<MediaEntry> MediaLibrary::ingest(const MediaEntry &candidate,
                                               const QString &stagedFilePath,
                                               const Provenance &provenance,
                                               const QStringList &subtitleFiles)
{
    IngestProduct product{candidate, provenance, IngestFile::capture(stagedFilePath)};
    product.ready = product.original;
    for (const auto &path : subtitleFiles)
        product.subtitles.append(IngestFile::capture(path));
    return prepareIngest(product) ? ingest(product) : std::nullopt;
}

std::optional<MediaEntry> MediaLibrary::ingest(IngestProduct &product, bool restoring)
{
    if (!product.ready)
        return std::nullopt;
    const auto destination =
        destinationFor(QDir(m_libraryDirectory), product, m_namingPattern, m_directoryRule);
    if (destination.isEmpty() || pathHash(destination) != product.destinationHash)
        return std::nullopt;
    const auto &media = *product.ready;
    const auto sidecarPath = metadataPath(destination);
    const auto fileName = QFileInfo(destination).fileName();
    const bool moved = QFileInfo::exists(destination);
    const bool committed = QFileInfo::exists(sidecarPath);
    if (!media.matches(moved ? destination : media.path))
        return std::nullopt;

    // 移动前核对全部文件。上次已复制的附件只校验，不覆盖。缺失时必须还有可核验的原件。
    MediaEntry entry = product.entry;
    entry.web.reset();
    entry.subtitleLanguages.clear();
    entry.libraryPath = destination;
    entry.provenance = product.provenance;
    QList<IngestFile> available;
    for (const auto &subtitle : product.subtitles) {
        const QString language = languageOf(subtitle);
        const auto path = librarySubtitlePath(destination, language);
        // 首次入库沿用字幕尽力附带的约定。恢复时必须核对已登记的整组附件。
        if (!restoring && (language.isEmpty() || !subtitle.matches(subtitle.path)))
            continue;
        if (language.isEmpty() || entry.subtitleLanguages.contains(language, Qt::CaseInsensitive)
            || (restoring && !subtitle.matches(QFileInfo::exists(path) ? path : subtitle.path)))
            return std::nullopt;
        entry.subtitleLanguages.append(language);
        available.append(subtitle);
    }

    if (committed) {
        QFile file(sidecarPath);
        if (!moved || QFileInfo(file).isSymLink() || !file.open(QIODevice::ReadOnly))
            return std::nullopt;
        const auto metadata = QJsonDocument::fromJson(file.readAll()).object();
        const auto existing = entryFromSidecarObject(metadata);
        if (!existing || metadata[kKeyFileName] != fileName || dedupeKey(*existing) != dedupeKey(entry)
            || existing->provenance != entry.provenance || existing->mediaType != entry.mediaType
            || existing->subtitleLanguages != entry.subtitleLanguages)
            return std::nullopt;
        entry = *existing;
        entry.libraryPath = destination;
    }

    if (!moved) {
        // 恢复路（prepareIngest 校验分支不 mkpath）也要保证子目录在，再搬移。
        if (!QDir(QFileInfo(destination).absolutePath()).mkpath("."))
            return std::nullopt;
        if (!moveFile(media.path, destination))
            return std::nullopt;
    }
    QList<IngestFile> copied;
    for (const auto &subtitle : std::as_const(available)) {
        const auto path = librarySubtitlePath(destination, languageOf(subtitle));
        if (restoring && QFileInfo::exists(path))
            continue;
        if (QFile::copy(subtitle.path, path))
            copied.append(subtitle);
        else if (restoring)
            return std::nullopt;
        else
            entry.subtitleLanguages.removeOne(languageOf(subtitle));
    }
    if (!committed && !writeSidecar(sidecarPath, entry, product.provenance, fileName)) {
        // 只回滚本次移动的媒体。不动已存在的文件，重试会再次核对两端。
        if (!moved && !QFileInfo::exists(media.path))
            moveFile(destination, media.path);
        for (const auto &subtitle : std::as_const(copied)) {
            if (subtitle.matches(subtitle.path))
                QFile::remove(librarySubtitlePath(destination, languageOf(subtitle)));
        }
        return std::nullopt;
    }

    if (!restoring)
        product.subtitles = copied;
    for (const auto &subtitle : product.subtitles) {
        if (QFileInfo(subtitle.path) != QFileInfo(librarySubtitlePath(destination, languageOf(subtitle)))
            && subtitle.matches(subtitle.path))
            QFile::remove(subtitle.path);
    }
    discoverLocalThumbnail(entry);
    const auto known = std::ranges::find(m_entries, destination, &MediaEntry::libraryPath);
    if (known == m_entries.end())
        m_entries.prepend(entry);
    else
        *known = entry;
    return entry;
}

bool MediaLibrary::remove(const QString &libraryPath)
{
    const auto entry = std::ranges::find_if(m_entries,
                                           [&libraryPath](const MediaEntry &candidate) {
                                               return candidate.libraryPath == libraryPath;
                                           });
    if (entry == m_entries.end())
        return false;

    const QFileInfo mediaFile(libraryPath);
    const QString sidecarPath =
        mediaFile.dir().filePath(fileNameFor(mediaFile.completeBaseName(), kSidecarSuffix));

    // 已经不在了的文件算删掉了：目标是索引与库目录一致，不是「必须亲手删掉两个文件」。
    // 顺序是媒体先、sidecar 后，理由见头文件：被占用的媒体文件是最常见的失败，
    // 那种失败下两个文件都要原样留着。
    if (mediaFile.exists() && !QFile::remove(mediaFile.absoluteFilePath()))
        return false;
    if (QFileInfo::exists(sidecarPath) && !QFile::remove(sidecarPath))
        return false;
    // 首帧图是第三件（ADR-0012）：删不掉不算失败——孤儿 jpg 不影响索引，
    // 媒体与 sidecar 的既有删除语义一字不改。外挂字幕同理（票 05）。
    QFile::remove(libraryThumbnailPath(libraryPath));
    for (const QString &language : entry->subtitleLanguages)
        QFile::remove(librarySubtitlePath(libraryPath, language));

    m_entries.erase(entry);
    return true;
}

bool MediaLibrary::setLocalThumbnailPath(const QString &libraryPath, const QString &thumbnailPath)
{
    const auto entry = std::ranges::find_if(m_entries,
                                           [&libraryPath](const MediaEntry &candidate) {
                                               return candidate.libraryPath == libraryPath;
                                           });
    if (entry == m_entries.end())
        return false;
    entry->localThumbnailPath = thumbnailPath;
    return true;
}

} // namespace octograb
