#pragma once

#include <core/routedentry.h>
#include <core/medialibrary.h>
#include <core/dtkoutput.h>

namespace octograb {

QString safeFailureReason(const QString &reason);
QString safeTaskSource(const MediaEntry &entry);
QString webAddressId(const QUrl &url);
MediaEntry webMediaEntry(const WebMedia &media, const QString &title, int number,
                         const QString &show, const QString &seasonId, const QString &episodeId);

enum class QueueState { Queued, Running, Paused, Failed };

inline constexpr int retryDelaysSeconds[] = {10, 30, 90};

struct QueueRecord {
    DownloadRequest request;
    QueueState state;
    qint64 downloadedBytes = 0;
    std::optional<qint64> totalBytes;
    QString failure;
    bool started = false;
    QString stagingToken;
    std::optional<dtk::RemoteDownload> remote;
    QList<IngestProduct> products;
    bool loginRequired = false;

    void markLocalProcessing();
};

struct QueueLoad {
    QList<QueueRecord> tasks;
    bool damaged = false;
    bool writable = true;
};

QueueLoad readQueue(const QString &path, const QString &stagingRoot = {});
bool writeQueue(const QString &path, const QList<QueueRecord> &tasks);

} // namespace octograb
