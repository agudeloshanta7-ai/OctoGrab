#include "fakebackendadapter.h"

#include <QDir>
#include <QFile>

namespace octograb {

FakeBackendAdapter::FakeBackendAdapter(BackendId id,
                                       QString acceptedHost,
                                       QString stagingDirectory,
                                       QObject *parent)
    : BackendAdapter(parent),
      m_id(id),
      m_acceptedHost(std::move(acceptedHost)),
      m_stagingDirectory(std::move(stagingDirectory)),
      m_provenance(id, true)
{
}

BackendId FakeBackendAdapter::id() const
{
    return m_id;
}

bool FakeBackendAdapter::accepts(const QUrl &url) const
{
    return url.host() == m_acceptedHost;
}

Provenance FakeBackendAdapter::provenanceFor(const QString &platform) const
{
    Q_UNUSED(platform);
    return m_provenance;
}

void FakeBackendAdapter::scriptResolution(QList<MediaEntry> entries)
{
    m_scriptedResolution = std::move(entries);
}

void FakeBackendAdapter::holdResolution(bool hold)
{
    m_holdResolution = hold;
}

void FakeBackendAdapter::scriptProducts(QList<MediaEntry> products)
{
    m_scriptedProducts = std::move(products);
}

void FakeBackendAdapter::scriptEmptyRun(QString notice)
{
    m_emptyRunNotice = std::move(notice);
}

void FakeBackendAdapter::scriptSubtitles(QStringList languages)
{
    m_scriptedSubtitles = std::move(languages);
}

void FakeBackendAdapter::scriptProductSuffix(QString suffix)
{
    m_productSuffix = std::move(suffix);
}

void FakeBackendAdapter::scriptResolveFailure(QString reason)
{
    m_resolveFailureReason = std::move(reason);
}

void FakeBackendAdapter::scriptDownloadFailure(QString reason)
{
    m_downloadFailureReason = std::move(reason);
}

void FakeBackendAdapter::scriptProvenance(Provenance provenance)
{
    m_provenance = provenance;
}

void FakeBackendAdapter::scriptMediaTypeSupport(MediaType mediaType, TierSupport support)
{
    m_mediaTypeSupport.append({mediaType, std::move(support)});
}

void FakeBackendAdapter::scriptQualitySupport(QualityTier quality, TierSupport support)
{
    m_qualitySupport.append({quality, std::move(support)});
}

TierSupport FakeBackendAdapter::supportsMediaType(MediaType mediaType) const
{
    for (const auto &[scripted, support] : m_mediaTypeSupport) {
        if (scripted == mediaType)
            return support;
    }
    return {};
}

TierSupport FakeBackendAdapter::supportsQuality(QualityTier quality) const
{
    for (const auto &[scripted, support] : m_qualitySupport) {
        if (scripted == quality)
            return support;
    }
    return {};
}

const std::optional<TierSelection> &FakeBackendAdapter::lastRequestedTier() const
{
    return m_lastRequestedTier;
}

const std::optional<MediaEntry> &FakeBackendAdapter::lastRequestedEntry() const
{
    return m_lastRequestedEntry;
}

void FakeBackendAdapter::scriptPauseSupport(bool supported)
{
    m_pauseSupported = supported;
}

bool FakeBackendAdapter::canPauseDownloads() const
{
    return m_pauseSupported;
}

void FakeBackendAdapter::cancelDownload(const QString &platform,
                                        const QString &contentId,
                                        bool discardStagedFiles)
{
    m_cancelCalls.append(CancelCall{platform, contentId, discardStagedFiles});
    // 被杀的进程不发任何事件：挂住的那条直接收掉，completeNextDownload 不会再走到它。
    m_heldDownloads.removeIf([&](const MediaEntry &held) {
        return held.platform == platform && held.contentId == contentId;
    });
}

const QList<FakeBackendAdapter::CancelCall> &FakeBackendAdapter::cancelCalls() const
{
    return m_cancelCalls;
}

void FakeBackendAdapter::resolve(const QUrl &url, quint64 requestId)
{
    m_requestIds.append(requestId);
    if (m_holdResolution)
        return;
    if (!m_resolveFailureReason.isEmpty()) {
        emit resolveFailed(ResolveFailure{url, m_resolveFailureReason}, requestId);
        return;
    }
    emit resolved(url, m_scriptedResolution, requestId);
}

void FakeBackendAdapter::download(const MediaEntry &entry, const TierSelection &tier)
{
    m_lastRequestedTier = tier;
    m_lastRequestedEntry = entry;
    ++m_startedDownloads;

    if (!m_downloadFailureReason.isEmpty()) {
        emit downloadFailed(
            DownloadFailure{entry.platform, entry.contentId, m_downloadFailureReason});
        return;
    }

    if (m_holdDownload) {
        m_heldDownloads.append(entry);
        return;
    }

    completeDownload(entry);
}

void FakeBackendAdapter::holdDownload(bool hold)
{
    m_holdDownload = hold;
}

int FakeBackendAdapter::resolveCalls() const
{
    return m_requestIds.size();
}

int FakeBackendAdapter::startedDownloads() const
{
    return m_startedDownloads;
}

bool FakeBackendAdapter::hasHeldDownloads() const
{
    return !m_heldDownloads.isEmpty();
}

void FakeBackendAdapter::completeNextDownload()
{
    if (m_heldDownloads.isEmpty())
        return;
    completeDownload(m_heldDownloads.takeFirst());
}

// 产物是在「下载完成」那一刻出现的，不是在 download() 被叫到的时候：
// 真后端就是这么工作的，挂住的那几条在走完之前不该在临时区里留下文件。
void FakeBackendAdapter::completeDownload(const MediaEntry &entry)
{
    QDir staging(m_stagingDirectory);
    if (!staging.mkpath(QStringLiteral(".")))
        return;

    emit downloadProgressed(DownloadProgress{
        entry.platform,
        entry.contentId,
        8,
        qint64{16},
        1024.0,
        1,
    });

    // 脚本了「一个产物都没有、而这不算失败」就照那个形状报：空列表加一句 info 级文案。
    // 临时区里连文件都不落——真上游跳过时就是这样。
    if (!m_emptyRunNotice.isEmpty()) {
        emit downloadCompleted(DownloadOutcome{
            entry.platform,
            entry.contentId,
            {},
            m_provenance,
            m_emptyRunNotice,
        });
        return;
    }

    // 产物就是请求那条条目本身，除非测试脚本了一批（票 17 直投的形状：一次 run 落下整批，
    // 每条产物带它自己的元数据，内容 ID 与请求里那条载体行对不上）。
    const QList<MediaEntry> products =
        m_scriptedProducts.isEmpty() ? QList<MediaEntry>{entry} : m_scriptedProducts;

    QList<DownloadArtifact> artifacts;
    artifacts.reserve(products.size());
    for (const MediaEntry &product : products) {
        const QString stagedFilePath =
            staging.absoluteFilePath(product.contentId + QLatin1Char('.') + m_productSuffix);

        QFile staged(stagedFilePath);
        if (!staged.open(QIODevice::WriteOnly))
            return;
        staged.write("fake media bytes");
        staged.close();

        QStringList subtitleFiles;
        for (const QString &language : m_scriptedSubtitles) {
            const QString srtPath = staging.absoluteFilePath(
                product.contentId + QLatin1Char('.') + language + QStringLiteral(".srt"));
            QFile srt(srtPath);
            if (!srt.open(QIODevice::WriteOnly))
                return;
            srt.write("fake srt bytes");
            srt.close();
            subtitleFiles.append(srtPath);
        }

        artifacts.append(DownloadArtifact{product, stagedFilePath, subtitleFiles});
    }

    emit downloadCompleted(DownloadOutcome{
        entry.platform,
        entry.contentId,
        std::move(artifacts),
        m_provenance,
        QString(),
    });
}

} // namespace octograb
