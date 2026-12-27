#pragma once

#include <optional>

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QString>

#include <core/mediaentry.h>
#include <core/namingtemplate.h>

namespace octograb {

// 首帧图的盘上契约（票 20，ADR-0012）：与媒体文件同目录、同主名的 .jpg。
// 全项目只有这一处推导它：rebuild 的发现、抽帧的产出落点、删除时的第三件都走这里。
QString libraryThumbnailPath(const QString &libraryPath);

// 外挂字幕的盘上契约（v0.3 票 05）：同目录、同主名的 .<lang>.srt。
// 入库落点与删除联动都走这里；语言清单本身住 sidecar（重建可发现）。
QString librarySubtitlePath(const QString &libraryPath, const QString &language);

// 字幕文件名 → 语言代码（v0.3 票 05）：<主名>.<lang>.srt，语言取主名末段（语言代码
// 不含点）；不是 .srt 或主名没有语言段返回空串。临时区（yt-dlp %(id)s.<lang>.srt）
// 与库内名字同形状，取语言只此一处——改命名约定不用散着改三文件。
QString subtitleLanguageFromFileName(const QString &fileName);

// sidecar 对象 → 条目（v0.3 票 07）：库重建与导入清单共用的硬门槛与字段读法。
// platform / contentId / fileName / mediaType / backend 缺一即弃，认不出返回 std::nullopt。
// 只认对象形状，不查媒体文件存在、不填 libraryPath / localThumbnailPath——那两件事归
// 库重建的按文件外壳做，导入清单免查文件存在（它产出的是待下载行，不是库记录）。
std::optional<MediaEntry> entryFromSidecarObject(const QJsonObject &sidecar);
QJsonObject sidecarObjectFor(const MediaEntry &entry, const Provenance &provenance,
                             const QString &mediaFileName);

struct IngestFile {
    QString path;
    QByteArray sha256;

    static IngestFile capture(const QString &path);
    bool matches(const QString &location) const;
};

struct IngestProduct {
    MediaEntry entry;
    Provenance provenance;
    IngestFile original;
    QList<IngestFile> subtitles;
    // 只有转换器已明确收尾（包括按原件入库）才有值。磁盘上同名文件不代表完成。
    std::optional<IngestFile> ready;
    // 先保存实际选定的撞名序号和路径摘要，再移动。换库或改名时不猜新落点。
    int copyNumber = 1;
    QByteArray destinationHash;

    QStringList subtitlePaths() const;
};

// 媒体库。库目录是唯一物理事实来源，后端自己的输出目录一律视为临时区。
// entries() 一律按最近入库在前。
class MediaLibrary
{
public:
    explicit MediaLibrary(QString libraryDirectory);

    const QString &directory() const;
    const QList<MediaEntry> &entries() const;

    // 导出清单的条目数组（v0.3 票 07）：全部库条目按库序（最近入库在前），每条与盘上
    // sidecar 字节形状一致（复用写侧序列化，缺值整段省略、绝对路径不进）。无视过滤与排序。
    QJsonArray exportedEntries() const;

    // 去重键（平台 + 内容 ID，GLOSSARY.md）在不在库里。
    // 两个调用方问的是同一件事：批量解析要据此标「已处理」（spec 故事 9），
    // 微信那条路要据此跳过入库——它的键是文件内容的哈希，命中就是字节完全相同的那一份。
    // 同一条内容有多个版本时（无水印 / 带水印）算命中：键认的是内容，不是文件。
    bool contains(const QString &platform, const QString &contentId) const;

    // 换库目录。只改指向、清空索引：文件一个都不动，新目录里有什么要靠 rebuild() 去读。
    void setDirectory(const QString &libraryDirectory);

    // 命名模板（v0.6 票 03）。入库时按当前模板渲染主名；默认 = 现行命名，升级零感知。
    // 设置入口归票 05。非法模板不生效（返回 false、保留原模板）。
    // 已 prepareIngest 落盘 destinationHash 的任务按原落点恢复，不随模板漂移（ADR-0017）。
    bool setNamingPattern(const QString &pattern);
    QString namingPattern() const;

    // 分目录规则（v0.6 票 04）。入库时按当前规则在库根之下组装目录段；默认不分目录。
    // 设置入口归票 05。缺值目录段回落库根，不造「未知」目录。
    // 已 prepareIngest 落盘 destinationHash 的任务按原落点恢复，不随规则漂移（ADR-0017）。
    void setDirectoryRule(DirectoryRule rule);
    DirectoryRule directoryRule() const;

    // 递归扫描库目录（不跟随符号链接）、读同主名 sidecar，重建内存索引（启动时由服务层调用）。
    // 全局按 sidecar 修改时间排序，最近入库在前。
    // 没有 sidecar 的文件不进索引；sidecar 读不懂、或它指的媒体文件已经不在了，同样不进索引。
    // 三种情况都不报错、不猜测，库目录里的文件一律原样不动——重建只读不写。
    void rebuild();

    // 持久队列在这两步之间保存落点。重复执行时只认同一落点、媒体和整组字幕。
    bool prepareIngest(IngestProduct &product) const;
    std::optional<MediaEntry> ingest(IngestProduct &product, bool restoring = false);

    // 不带持久队列的单文件入口。
    std::optional<MediaEntry> ingest(const MediaEntry &candidate,
                                     const QString &stagedFilePath,
                                     const Provenance &provenance,
                                     const QStringList &subtitleFiles = {});

    // 删除条目：媒体文件、sidecar、首帧图与外挂字幕一起移除，然后从索引里去掉。
    // 媒体文件先删：它被占用（播放器开着）是最常见的失败，这时所有文件都不动、整条留着，
    // 界面上还能再试一次。万一媒体删掉了而 sidecar 删不掉，索引里这条会暂时指着一个
    // 不存在的文件——再点一次删除就能收尾（媒体已不在会直接跳过），重启后的重建也会跳过它。
    // 首帧图与字幕删不掉不算失败（ADR-0012 / 票 05）：孤儿 jpg/srt 不影响索引。
    bool remove(const QString &libraryPath);

    // 抽完帧把首帧图登记到对应条目上（票 20）：只改内存索引，不写 sidecar。
    // 条目已不在索引里（抽帧期间被删了）返回 false。
    bool setLocalThumbnailPath(const QString &libraryPath, const QString &thumbnailPath);

private:
    QString m_libraryDirectory;
    QString m_namingPattern;
    DirectoryRule m_directoryRule = defaultDirectoryRule();
    QList<MediaEntry> m_entries;
};

} // namespace octograb
