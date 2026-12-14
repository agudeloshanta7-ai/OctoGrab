#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <QUrl>

#include <core/mediaentry.h>
#include <core/provisioning.h>

class QTimer;

namespace octograb {

// 封面临时区的默认落点：应用缓存目录下的 covers/ 子目录（票 21，ADR-0013）。
// 全项目唯一一处推导它。每次启动只清理生成的封面——解析了但没下载的条目封面不留孤儿账。
QString defaultCoverCacheDirectory();

// 封面抓取器（票 21，ADR-0013）：解析结果一到就异步下载带远端 thumbnailUrl 的条目的封面，
// 解码后缩到宽 320px 等比 JPEG，先住临时区（按 platform+contentId 认），入库那一刻由服务层
// 转正成与媒体同主名的 jpg。复用 HttpTransfer 接缝（测试注假件不走网络）。
//
// 并发上限 + 单条超时 + 失败/超时静默：装饰性兜底不配失败 UI，也不配重试。解不了码的
// （webp 等本机 Qt 没有插件的格式）按失败处理——不写盘，让首帧兜底顶上，不存一张本机
// 永远显示不了的图还挡住兜底。transfer 为空 = 功能缺席（测试默认路不触发任何网络）。
class CoverFetcher : public QObject
{
    Q_OBJECT
public:
    CoverFetcher(QString cacheDirectory, HttpTransfer *transfer, QObject *parent = nullptr);

    const QString &cacheDirectory() const;
    // 临时区里这一条的封面路径。全项目唯一推导处：服务层入库转正时照它找现成的封面。
    QString stagedCoverPath(const QString &platform, const QString &contentId) const;

    // 抓一条 / 一批。只收带远端 thumbnailUrl 的；已在队列或正在抓的静默丢弃；
    // 临时区已有现成封面的不重下，直接发 coverReady。transfer 为空时什么都不做。
    void fetch(const MediaEntry &entry);
    void fetchAll(const QList<MediaEntry> &entries);

signals:
    // 一张封面真的落进临时区了才发；失败、超时、解不了码都静默。
    void coverReady(const QString &platform, const QString &contentId, const QString &coverPath);

private:
    struct Key {
        QString platform;
        QString contentId;

        friend bool operator==(const Key &, const Key &) = default;
    };
    struct Request {
        QUrl url;
        Key key;
    };
    // 同一个 URL 可能被多条条目共用：NetworkTransfer 对同 URL 只起一次请求，
    // 所以一个在飞请求记着等它的所有键，回来时一并交付。
    struct InFlight {
        QList<Key> keys;
        QTimer *timeout = nullptr;
    };

    bool isPending(const Key &key) const;
    void pump();
    void onFinished(const QUrl &url, const QByteArray &payload, const QString &error);
    // 收尾一个在飞请求（成功交付后、失败、超时都走它）：停表、清记录、泵下一条。
    void finishFlight(const QUrl &url);
    void deliver(const QUrl &url, const QByteArray &payload);

    QString m_cacheDirectory;
    HttpTransfer *m_transfer;
    QList<Request> m_queue;
    QHash<QUrl, InFlight> m_inFlight;
};

} // namespace octograb