#include "fakedtkserver.h"

#include <QJsonDocument>
#include <QTcpServer>
#include <QTcpSocket>

namespace octograb {

FakeDtkServer::FakeDtkServer(QObject *parent)
    : QObject(parent), m_server(new QTcpServer(this))
{
    connect(m_server, &QTcpServer::newConnection, this, &FakeDtkServer::onNewConnection);
}

FakeDtkServer::~FakeDtkServer() = default;

bool FakeDtkServer::listen()
{
    if (!m_server->listen(QHostAddress::LocalHost, 0))
        return false;
    m_port = m_server->serverPort();
    return true;
}

QUrl FakeDtkServer::baseUrl() const
{
    return QUrl(QStringLiteral("http://127.0.0.1:%1").arg(m_port));
}

void FakeDtkServer::setHandler(std::function<Response(const Request &)> handler)
{
    m_handler = std::move(handler);
}

const QList<FakeDtkServer::Request> &FakeDtkServer::requests() const
{
    return m_requests;
}

void FakeDtkServer::onNewConnection()
{
    while (QTcpSocket *socket = m_server->nextPendingConnection()) {
        m_buffers.insert(socket, QByteArray());
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] { onReadyRead(socket); });
        connect(socket, &QTcpSocket::disconnected, this, [this, socket] {
            m_buffers.remove(socket);
            socket->deleteLater();
        });
    }
}

void FakeDtkServer::onReadyRead(QTcpSocket *socket)
{
    QByteArray &buffer = m_buffers[socket];
    buffer.append(socket->readAll());

    // 一个连接只处理一个请求（应答带 Connection: close），所以读到完整头部 + body 就够。
    const int headerEnd = buffer.indexOf("\r\n\r\n");
    if (headerEnd < 0)
        return;

    const QByteArray headerBlock = buffer.left(headerEnd);
    const QList<QByteArray> lines = headerBlock.split('\n');
    if (lines.isEmpty())
        return;
    const QList<QByteArray> requestLine = lines.first().trimmed().split(' ');
    if (requestLine.size() < 2)
        return;

    Request request;
    request.method = requestLine.at(0);
    const QUrl target{QString::fromUtf8(requestLine.at(1))};
    request.path = target.path();
    request.query = QUrlQuery(target.query());

    int contentLength = 0;
    for (int index = 1; index < lines.size(); ++index) {
        const QByteArray line = lines.at(index).trimmed();
        const int colon = line.indexOf(':');
        if (colon <= 0)
            continue;
        const QByteArray name = line.left(colon).trimmed().toLower();
        const QByteArray value = line.mid(colon + 1).trimmed();
        request.headers.insert(name, value);
        if (name == QByteArrayLiteral("content-length"))
            contentLength = value.toInt();
    }

    const int bodyStart = headerEnd + 4;
    if (buffer.size() - bodyStart < contentLength)
        return; // body 还没到齐，等下一次 readyRead。
    request.body = buffer.mid(bodyStart, contentLength);

    m_requests.append(request);

    Response response;
    if (m_handler)
        response = m_handler(request);
    else
        response.status = 404;
    if (response.status != 0) // 0 模拟请求已到达，客户端在响应前退出。
        respond(socket, response);
}

void FakeDtkServer::respond(QTcpSocket *socket, const Response &response)
{
    QByteArray head = QByteArrayLiteral("HTTP/1.1 ") + QByteArray::number(response.status)
                      + QByteArrayLiteral(" OK\r\nContent-Type: ") + response.contentType
                      + QByteArrayLiteral("\r\nContent-Length: ")
                      + QByteArray::number(response.declaredLength < 0 ? response.body.size() : response.declaredLength)
                      + QByteArrayLiteral("\r\nConnection: close\r\n\r\n");
    socket->write(head);
    socket->write(response.body);
    socket->flush();
    socket->disconnectFromHost();
}

QByteArray dtkSuccessEnvelope(const QJsonObject &data)
{
    QJsonObject envelope;
    envelope.insert(QStringLiteral("success"), true);
    envelope.insert(QStringLiteral("data"), data);
    envelope.insert(QStringLiteral("error"), QJsonValue::Null);
    envelope.insert(QStringLiteral("meta"), QJsonObject{});
    return QJsonDocument(envelope).toJson(QJsonDocument::Compact);
}

QByteArray dtkErrorEnvelope(const QString &code, const QString &message)
{
    QJsonObject error;
    error.insert(QStringLiteral("code"), code);
    error.insert(QStringLiteral("message"), message.isEmpty() ? code : message);
    QJsonObject envelope;
    envelope.insert(QStringLiteral("success"), false);
    envelope.insert(QStringLiteral("data"), QJsonValue::Null);
    envelope.insert(QStringLiteral("error"), error);
    envelope.insert(QStringLiteral("meta"), QJsonObject{});
    return QJsonDocument(envelope).toJson(QJsonDocument::Compact);
}

} // namespace octograb
