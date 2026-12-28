#include "../../src/app/webvideoview.h"
#include "../../src/app/candidatepreview.h"
#include <QDir>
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
    Q_PROPERTY(int sampling MEMBER sampling NOTIFY changed)
    int sampling = 0;
    QString loaded;
    QString mode;
    int actions = 0;
    QPointer<QTcpSocket> expansion;
    QPointer<QTcpSocket> latePlaylist;

    void serve(QTcpSocket *socket)
    {
        if (!socket->canReadLine())
            return;
        disconnect(socket, &QTcpSocket::readyRead, this, nullptr);
        const auto path = socket->readLine().split(' ').value(1);
        QByteArray body;
        if (path == "/slow.mp4") {
            ++sampling;
            connect(socket, &QTcpSocket::disconnected, this, [this] {
                --sampling;
                emit changed();
            });
            socket->write("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 0-2097151/4000000\r\n"
                          "Content-Length: 2097152\r\n\r\nsample");
            emit changed();
            return;
        }
        if (path == "/linked" || path == "/same") {
            mode = QString::fromLatin1(path.mid(1));
            body = R"(<meta charset="utf-8"><h1>海边的一天</h1>
                <nav aria-label="分页"><a href="/action">第 20 集</a></nav>
                <aside><a href="/action">第 21 集</a></aside>
                <section aria-label="选集">
                <nav aria-label="选集"><a href="/action">第 11 集 预告</a>
                <section aria-label="预告"><button>第 13 集</button></section>
                <a href="/action">12</a>)";
            for (int i = 10; i > 0; --i) {
                const auto n = QByteArray::number(i);
                body += path == "/linked" ? "<a href='/action/" + n + "'>第 " + n + " 集</a>"
                    : "<button type='button' onclick='fetch(\"/action\")'>第 " + n + " 集</button>";
            }
            body += R"(</nav><nav aria-label="选集 · 第二季 · 线路 B">
                <button type="button">第 1 集 重逢</button></nav></section>)";
            body += R"(<script>
                const list = document.querySelector('nav[aria-label="选集"]');
                const more = Array.from(list.children).slice(-10, -5);
                more.forEach(node => node.remove());
                fetch('/expand').then(() => {
                    list.prepend(...more.reverse());
                    fetch('/ready/expanded');
                });
                </script>)";
        } else if (path == "/expand") {
            expansion = socket;
            loaded = mode;
            emit changed();
            return;
        } else if (path == "/buttons") {
            body = R"html(<meta charset="utf-8"><h1>示例剧</h1><nav aria-label="选集" data-season-id="s2">
                <button data-episode-id="new">第 1 集</button><button>第 2 集</button>
                <button>第 4 集</button><button>第 5 集</button></nav>
                <nav aria-label="选集 另一季"><button>第 1 集</button></nav>
                <article hidden itemtype="https:&#47;&#47;schema.org/TVEpisode"><h2 itemprop="episodeNumber">1</h2></article>
                <script>
                const [one,two,four,five] = document.querySelectorAll("button")
                document.addEventListener("click", e => {
                    if (e.target !== one) return fetch("/action")
                    two.hidden = true
                    four.setAttribute("aria-disabled", "true")
                    five.after(five.cloneNode(true))
                    fetch("/ready/changed")
                })
                if (location.hash) {
                    if (location.hash.slice(1) === "other") document.querySelector("h1").innerText = "另一部剧"
                    one.setAttribute("aria-current", "true")
                    document.querySelector("article").hidden = false
                }
                fetch("/ready/" + (location.hash.slice(1) || "buttons"))
                </script>)html";
        } else if (path == "/late") {
            body = R"html(<meta charset="utf-8"><nav aria-label="选集"><button>第 4 集</button></nav>
                <article itemtype="https:&#47;&#47;schema.org/TVEpisode"><h2 itemprop="episodeNumber"></h2>
                <div itemprop="video"><video></video><link itemprop="contentUrl" href="/master.m3u8"></div>
                <div itemprop="video"><video></video><link itemprop="contentUrl" href="/other.mp4"></div></article>
                <script>
                document.querySelector("button").onclick = event => {
                    event.target.setAttribute("aria-current", "true")
                    document.querySelector("h2").innerText = "4"
                    fetch("/other.mp4")
                    fetch("/master.m3u8").then(() => fetch("/late.m3u8"))
                }
                fetch("/ready/late")
                </script>)html";
        } else if (path == "/master.m3u8") {
            body = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=100000\nlate.m3u8\n";
        } else if (path == "/late.m3u8") {
            latePlaylist = socket;
            loaded = "held";
            emit changed();
            return;
        } else if (path == "/recovery") {
            body = R"(<meta charset="utf-8"><h1>海边</h1>
                <nav aria-label="选集" data-season-id="sea-s1"><button aria-current="true">第 5 集</button></nav>
                <article itemtype="https:&#47;&#47;schema.org/TVEpisode"><h2 itemprop="episodeNumber">5</h2>
                <div itemprop="video"><video src="/fifth.mp4" preload="auto"></video>
                <link itemprop="contentUrl" href="/fifth.mp4"></div></article>)";
        } else if (path == "/guard") {
            body = R"(<meta charset="utf-8"><nav aria-label="选集">
                <a href="/redirect">第 1 集</a><a href="/login">第 2 集</a>
                <a href="/empty">第 4 集</a><a href="/action">第 5 集</a>
                </nav><script>fetch('/ready/guard')</script>)";
        } else if (path == "/redirect") {
            socket->write("HTTP/1.1 302 Found\r\nLocation: /empty\r\nConnection: close\r\n\r\n");
            socket->disconnectFromHost();
            return;
        } else if (path == "/login") {
            body = "<input type=password><script>fetch('/ready/login')</script>";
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
    Q_INVOKABLE QColor stripe(const QImage &frame) const
    {
        return frame.pixelColor(frame.width() / 2, frame.height() / 6);
    }

    // WebView2 异步释放 InPrivate 目录。测试进程需保持事件循环到清理完成。
    Q_INVOKABLE bool profilesReleased() const
    {
        return QDir::temp().entryList({QCoreApplication::applicationName() + "-*"}, QDir::Dirs).isEmpty();
    }

    QString url() const { return QStringLiteral("http://127.0.0.1:%1/").arg(serverPort()); }

signals:
    void changed();

public slots:
    void finishLivePlaylist()
    {
        if (latePlaylist) {
            latePlaylist->write("HTTP/1.1 200 OK\r\nContent-Type: application/vnd.apple.mpegurl\r\n"
                                "Connection: close\r\n\r\n#EXTM3U\n#EXTINF:10,\nclip.ts\n");
            latePlaylist->disconnectFromHost();
        }
    }

    void expand()
    {
        if (expansion) {
            expansion->write("HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n");
            expansion->disconnectFromHost();
        }
    }

    void applicationAvailable()
    {
        QQuickStyle::setStyle("Basic");
        QCoreApplication::setOrganizationName("OctoGrabTests");
        QCoreApplication::setApplicationName("WebSelection-" + QString::number(QCoreApplication::applicationPid()));
        qmlRegisterType<WebVideoView>("OctoGrab.TestBrowser", 1, 0, "WebVideoView");
        qmlRegisterType<CandidatePreview>("OctoGrab.TestBrowser", 1, 0, "CandidatePreview");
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
        engine->rootContext()->setContextProperty("testExecutable", QCoreApplication::applicationFilePath());
        engine->rootContext()->setContextProperty("linkedSite", qEnvironmentVariable("OCTOGRAB_TEST_SITE"));
    }
};

QUICK_TEST_MAIN_WITH_SETUP(webselection, Site)
#include "main.moc"
