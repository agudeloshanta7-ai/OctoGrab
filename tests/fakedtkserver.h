#pragma once

#include <functional>

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QString>
#include <QUrl>
#include <QUrlQuery>

class QTcpServer;
class QTcpSocket;

namespace octograb {

// 假 dtk 服务（票 23）：loopback 上的最小 HTTP/1.1 服务，按脚本应答 dtk 的端点。
// 测试把 DtkAdapter 指向它的 baseUrl()，于是 QNAM → 解析信封 → 轮询 → 取回这条链
// 真跑一遍，但不碰外网（照 fakeffmpeg / 假 run.py 的「真起一个假后端」先例）。
//
// 每个请求记进 requests()，好断言 wait=30、X-API-Key、skip_existing、cursor 序列这些
// 「适配器究竟发了什么」的形状。handler 由测试按端点脚本；默认一律 404。
class FakeDtkServer : public QObject
{
    Q_OBJECT
public:
    struct Request {
        QByteArray method;
        QString path;                 // 不含 query
        QUrlQuery query;
        QByteArray body;
        QHash<QByteArray, QByteArray> headers;
    };
    struct Response {
        int status = 200;
        QByteArray body;
        QByteArray contentType = QByteArrayLiteral("application/json");
        int declaredLength = -1;
    };

    explicit FakeDtkServer(QObject *parent = nullptr);
    ~FakeDtkServer() override;

    // 起在 127.0.0.1 的随机端口。成功返回 true，baseUrl() 随之可用。
    bool listen();
    QUrl baseUrl() const;

    void setHandler(std::function<Response(const Request &)> handler);
    const QList<Request> &requests() const;

private:
    void onNewConnection();
    void onReadyRead(QTcpSocket *socket);
    void respond(QTcpSocket *socket, const Response &response);

    QTcpServer *m_server;
    quint16 m_port = 0;
    std::function<Response(const Request &)> m_handler;
    QList<Request> m_requests;
    QHash<QTcpSocket *, QByteArray> m_buffers;
};

// dtk 信封（所有响应同一形状：success/data/error/meta）。测试造应答用。
QByteArray dtkSuccessEnvelope(const QJsonObject &data);
QByteArray dtkErrorEnvelope(const QString &code, const QString &message = QString());

} // namespace octograb
