#include "../../src/app/webvideoview.h"
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickStyle>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtQuickTest>

class Site : public QTcpServer
{
    Q_OBJECT
    Q_PROPERTY(QString url READ url CONSTANT)
    Q_PROPERTY(QString loaded MEMBER loaded NOTIFY changed)
    Q_PROPERTY(int actions MEMBER actions NOTIFY changed)
    QString loaded;
    int actions = 0;

    void serve(QTcpSocket *socket)
    {
        if (!socket->canReadLine())
            return;
        disconnect(socket, &QTcpSocket::readyRead, this, nullptr);
        const auto path = socket->readLine().split(' ').value(1);
        QByteArray body;
        if (path == "/linked" || path == "/same") {
            body = R"(<meta charset="utf-8"><h1>海边的一天</h1>
                <nav aria-label="分页"><a href="/action">第 20 集</a></nav>
                <aside><a href="/action">第 21 集</a></aside>
                <nav aria-label="选集"><a href="/action">第 11 集 预告</a>
                <a href="/action">12</a>)";
            for (int i = 10; i > 0; --i) {
                const auto n = QByteArray::number(i);
                body += path == "/linked" ? "<a href='/action/" + n + "'>第 " + n + " 集</a>"
                    : "<button type='button' onclick='fetch(\"/action\")'>第 " + n + " 集</button>";
            }
            body += R"(</nav><nav aria-label="选集 · 第二季 · 线路 B">
                <button type="button">第 1 集 重逢</button></nav>)";
            body += "<script>fetch('/ready" + path + "')</script>";
        } else if (path == "/empty") {
            body = "<script>fetch('/ready/empty')</script>";
        } else if (path.startsWith("/ready/")) {
            loaded = QString::fromLatin1(path.mid(7));
        } else if (path.startsWith("/action")) {
            ++actions;
        }
        emit changed();
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\n\r\n" + body);
        socket->disconnectFromHost();
    }

public:
    QString url() const { return QStringLiteral("http://127.0.0.1:%1/").arg(serverPort()); }

signals:
    void changed();

public slots:
    void applicationAvailable()
    {
        QQuickStyle::setStyle("Basic");
        QCoreApplication::setOrganizationName("OctoGrabTests");
        qmlRegisterType<WebVideoView>("OctoGrab.TestBrowser", 1, 0, "WebVideoView");
        qmlRegisterModuleImport("QtQuick", QQmlModuleImportModuleAny, "OctoGrab.TestBrowser");
        if (!listen(QHostAddress::LocalHost))
            qFatal("Cannot start test site");
        connect(this, &QTcpServer::newConnection, this, [this] {
            auto socket = nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, this, [this, socket] { serve(socket); });
        });
    }

    void qmlEngineAvailable(QQmlEngine *engine)
    {
        engine->rootContext()->setContextProperty("site", this);
    }
};

QUICK_TEST_MAIN_WITH_SETUP(webselection, Site)
#include "main.moc"
