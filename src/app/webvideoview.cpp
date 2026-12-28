#define NOMINMAX
#include <windows.h>
#include <wrl.h>
#include <WebView2.h>
#include <WebView2EnvironmentOptions.h>

#include "webvideoview.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QTimer>

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {
QString take(LPWSTR text)
{
    const QString value = QString::fromWCharArray(text);
    CoTaskMemFree(text);
    return value;
}

bool webUrl(const QUrl &url)
{
    return url.isValid() && (url.scheme() == "https" || url.scheme() == "http")
        && !url.host().isEmpty() && url.userInfo().isEmpty();
}

template<class Headers>
QString header(Headers *headers, LPCWSTR name)
{
    LPWSTR text = nullptr;
    if (headers)
        headers->GetHeader(name, &text);
    return take(text);
}

QString key(const QString &source, const QString &url, int attempt)
{
    return source + '\n' + url + '\n' + QString::number(attempt);
}
}

// 每次开窗、切换代理均新建会话。COM 回调只持 QPointer，关窗后到达的响应直接丢弃。
struct WebVideoView::Session : QObject
{
    WebVideoView *view;
    std::shared_ptr<QTemporaryDir> profile = std::make_shared<QTemporaryDir>();
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2_4> web;
    // 同一 URL 在跨页并发时无法区分响应，宁可忽略这一组。
    struct Origin { QString source; int count = 0; int attempt = 0; };
    QHash<QString, Origin> requests;
    QHash<QString, quint64> revisions;
    quint64 epoch = 0;
    quint64 episodeRead = 0;
    int attempt = 0;
    QString expected;
    bool samePage = false;
    bool opening = false;
    bool arrived = false;
    bool watching = false;
    UINT64 navigation = 0;
    bool documentReady = false;
    quint64 serial = 0;
    QSet<QString> children;
    QSet<QString> pending;
    QHash<QString, QString> masters;
    QHash<QString, QVariantMap> waiting;
    QRect lastBounds;
    bool shown = false;
    QString target;

    explicit Session(WebVideoView *owner) : view(owner) {}

    ~Session() override
    {
        if (controller)
            controller->Close();
        // WebView2 进程异步释放用户目录，等待文件锁释放。浏览数据始终使用 InPrivate。
        QTimer::singleShot(3000, qApp, [dir = profile] {});
    }

    void bounds()
    {
        auto *window = view->window();
        if (!controller || !window)
            return;
        const bool visible = view->isVisible() && window->isVisible() && !view->boundingRect().isEmpty();
        if (visible) {
            const auto rect = view->mapRectToScene(view->boundingRect());
            const auto scale = window->devicePixelRatio();
            const auto pixels = QRectF(rect.topLeft() * scale, rect.size() * scale).toRect();
            if (pixels != lastBounds) {
                controller->put_Bounds({pixels.x(), pixels.y(), pixels.x() + pixels.width(),
                                        pixels.y() + pixels.height()});
                lastBounds = pixels;
            }
        }
        if (shown != visible) {
            controller->put_IsVisible(visible);
            shown = visible;
        }
    }

    HRESULT fail()
    {
        view->setError("无法启动网页，请安装或更新 Microsoft Edge WebView2 Runtime 后重试。");
        return S_OK;
    }

    void start()
    {
        if (!view->window() || !profile->isValid()) {
            view->setError("无法创建网页会话，请重新打开窗口。");
            return;
        }
        auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
        if (!view->m_proxy.isEmpty()) {
            const QUrl proxy(view->m_proxy);
            if (!proxy.isValid() || proxy.host().isEmpty() || proxy.port() <= 0
                || !QStringList{"http", "https", "socks5"}.contains(proxy.scheme())) {
                view->setError("网页代理配置无效，请检查连接设置。");
                return;
            }
            if (proxy.scheme() == "socks5" && !proxy.userInfo().isEmpty()) {
                view->setError("网页不支持带认证的 SOCKS5 代理，请更换代理。");
                return;
            }
            // 认证交给浏览器弹窗，避免把代理凭据传入命令行或发给网页。
            const auto arg = "--proxy-server=" + proxy.toString(QUrl::RemoveUserInfo | QUrl::RemovePath
                                                                 | QUrl::RemoveQuery | QUrl::RemoveFragment);
            if (FAILED(options->put_AdditionalBrowserArguments(arg.toStdWString().c_str()))) {
                view->setError("网页代理设置失败。");
                return;
            }
        }
        QPointer<Session> self(this);
        auto ready = Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
            [self](HRESULT hr, ICoreWebView2Controller *c) -> HRESULT {
                if (!self) {
                    if (c)
                        c->Close();
                    return S_OK;
                }
                if (FAILED(hr) || !c)
                    return self->fail();
                self->controller = c;
                ComPtr<ICoreWebView2> base;
                if (FAILED(c->get_CoreWebView2(&base)) || FAILED(base.As(&self->web)))
                    return self->fail();
                self->bind();
                return S_OK;
            });
        auto created = Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
            [self, ready](HRESULT hr, ICoreWebView2Environment *env) -> HRESULT {
                if (!self)
                    return S_OK;
                ComPtr<ICoreWebView2Environment10> env10;
                ComPtr<ICoreWebView2ControllerOptions> opts;
                if (FAILED(hr) || !env || !self->view->window()
                    || FAILED(env->QueryInterface(IID_PPV_ARGS(&env10)))
                    || FAILED(env10->CreateCoreWebView2ControllerOptions(&opts))
                    || FAILED(opts->put_IsInPrivateModeEnabled(TRUE))
                    || FAILED(env10->CreateCoreWebView2ControllerWithOptions(
                        reinterpret_cast<HWND>(self->view->window()->winId()), opts.Get(), ready.Get())))
                    return self->fail();
                return S_OK;
            });
        const auto path = QDir::toNativeSeparators(profile->path()).toStdWString();
        if (FAILED(CreateCoreWebView2EnvironmentWithOptions(nullptr, path.c_str(), options.Get(), created.Get())))
            fail();
    }

    void bind()
    {
        // 原生子窗口不随 QML 的 Translate 移动。用每帧的最终场景坐标对齐，
        // 避免定时轮询让网页滞后；首次绑定时控制器默认可见。
        shown = true;
        bounds();
        connect(view, &QQuickItem::visibleChanged, this, &Session::bounds);
        connect(view->window(), &QWindow::visibleChanged, this, &Session::bounds);
        connect(view->window(), &QQuickWindow::afterAnimating, this, &Session::bounds);
        EventRegistrationToken token{};
        QPointer<Session> self(this);
        watching = SUCCEEDED(web->add_NavigationStarting(Callback<ICoreWebView2NavigationStartingEventHandler>(
            [self](ICoreWebView2 *, ICoreWebView2NavigationStartingEventArgs *args) -> HRESULT {
                if (!self || !self->attempt)
                    return S_OK;
                LPWSTR text = nullptr;
                args->get_Uri(&text);
                const auto uri = take(text);
                UINT64 id = 0;
                BOOL redirect = FALSE;
                if (FAILED(args->get_NavigationId(&id)) || FAILED(args->get_IsRedirected(&redirect)))
                    return E_FAIL;
                if (redirect && id != self->navigation)
                    return S_OK;
                const bool planned = self->opening && uri == self->expected && !redirect;
                self->navigation = id;
                self->documentReady = false;
                self->opening = false;
                self->arrived = false;
                ++self->episodeRead;
                if (!planned)
                    emit self->view->interrupted(self->attempt);
                return S_OK;
            }).Get(), &token));
        watching = watching && SUCCEEDED(web->add_ContentLoading(Callback<ICoreWebView2ContentLoadingEventHandler>(
            [self](ICoreWebView2 *, ICoreWebView2ContentLoadingEventArgs *args) -> HRESULT {
                UINT64 id = 0;
                BOOL error = FALSE;
                if (self && self->attempt && SUCCEEDED(args->get_NavigationId(&id))
                    && id == self->navigation && SUCCEEDED(args->get_IsErrorPage(&error))) {
                    self->documentReady = !error;
                    if (error)
                        emit self->view->interrupted(self->attempt);
                }
                return S_OK;
            }).Get(), &token));
        web->add_SourceChanged(Callback<ICoreWebView2SourceChangedEventHandler>(
            [self](ICoreWebView2 *w, auto *) -> HRESULT {
                if (self) {
                    LPWSTR text = nullptr;
                    w->get_Source(&text);
                    self->view->m_address = take(text);
                    const bool originalPage = self->samePage
                        && self->view->m_address.section('#', 0, 0) == self->expected.section('#', 0, 0);
                    if (!originalPage || !self->arrived)
                        ++self->episodeRead;
                    if (self->attempt) {
                        self->arrived = originalPage || self->view->m_address == self->expected;
                        if (!self->arrived)
                            emit self->view->interrupted(self->attempt);
                    }
                    emit self->view->addressChanged();
                }
                return S_OK;
            }).Get(), &token);
        web->add_ContainsFullScreenElementChanged(Callback<ICoreWebView2ContainsFullScreenElementChangedEventHandler>(
            [self](ICoreWebView2 *w, IUnknown *) -> HRESULT {
                BOOL active = FALSE;
                if (self && SUCCEEDED(w->get_ContainsFullScreenElement(&active))) {
                    self->view->m_fullScreen = active;
                    emit self->view->fullScreenChanged();
                }
                return S_OK;
            }).Get(), &token);
        web->add_NewWindowRequested(Callback<ICoreWebView2NewWindowRequestedEventHandler>(
            [self](ICoreWebView2 *, ICoreWebView2NewWindowRequestedEventArgs *args) -> HRESULT {
                args->put_Handled(TRUE);
                BOOL user = FALSE;
                if (self && SUCCEEDED(args->get_IsUserInitiated(&user)) && user) {
                    LPWSTR text = nullptr;
                    args->get_Uri(&text);
                    const auto url = take(text);
                    if (webUrl(url))
                        self->view->navigate(url);
                }
                return S_OK;
            }).Get(), &token);
        web->add_DownloadStarting(Callback<ICoreWebView2DownloadStartingEventHandler>(
            [](ICoreWebView2 *, ICoreWebView2DownloadStartingEventArgs *args) -> HRESULT {
                return args->put_Cancel(TRUE);
            }).Get(), &token);
        web->AddWebResourceRequestedFilter(L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
        web->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
            [self](ICoreWebView2 *, ICoreWebView2WebResourceRequestedEventArgs *args) -> HRESULT {
                ComPtr<ICoreWebView2WebResourceRequest> req;
                if (!self || FAILED(args->get_Request(&req)) || !req)
                    return S_OK;
                LPWSTR text = nullptr;
                req->get_Uri(&text);
                auto &origin = self->requests[take(text)];
                const auto page = self->samePage && self->arrived ? self->expected : self->view->m_address;
                const int attempt = self->arrived ? self->attempt : 0;
                if (!origin.count++) {
                    origin.source = page;
                    origin.attempt = attempt;
                } else if (origin.source != page || origin.attempt != attempt)
                    origin.source.clear();
                return S_OK;
            }).Get(), &token);
        web->add_WebResourceResponseReceived(Callback<ICoreWebView2WebResourceResponseReceivedEventHandler>(
            [self](ICoreWebView2 *, ICoreWebView2WebResourceResponseReceivedEventArgs *args) -> HRESULT {
                if (self)
                    self->inspect(args);
                return S_OK;
            }).Get(), &token);
        web->Navigate(target.toStdWString().c_str());
    }

    void inspect(ICoreWebView2WebResourceResponseReceivedEventArgs *args)
    {
        ComPtr<ICoreWebView2WebResourceRequest> req;
        ComPtr<ICoreWebView2WebResourceResponseView> response;
        args->get_Request(&req);
        args->get_Response(&response);
        if (!req)
            return;
        LPWSTR text = nullptr;
        req->get_Uri(&text);
        const auto url = take(text);
        const QUrl media(url);
        auto request = requests.find(url);
        if (request == requests.end())
            return;
        const auto source = request->source;
        const int requestAttempt = request->attempt;
        if (!--request->count)
            requests.erase(request);
        // 已知子清单只能更新原轮次的主清单。切到下一集后仍需接收迟到的直播或保护提示。
        const auto id = key(source, url, requestAttempt);
        const bool knownChild = masters.contains(id);
        int code = 0;
        if (!response || FAILED(response->get_StatusCode(&code)) || code / 100 != 2
            || (!knownChild && requestAttempt && requestAttempt != attempt)
            || (!knownChild && source != view->m_address && !(samePage && arrived && source == expected))
            || !webUrl(media) || !webUrl(source))
            return;
        ComPtr<ICoreWebView2HttpResponseHeaders> headers;
        response->get_Headers(&headers);
        const auto mime = header(headers.Get(), L"Content-Type").toLower();
        const auto path = media.path().toLower();
        const bool hls = mime.contains("mpegurl") || path.endsWith(".m3u8");
        if (path.endsWith(".m4s") || path.endsWith(".ts")
            || (!hls && !path.endsWith(".mp4") && !mime.startsWith("video/mp4")))
            return;
        // 同一集停止后立即继续，新请求不能被前一轮尚未发布的候选去重。
        if (pending.contains(id) || (!hls && children.contains(id)))
            return;
        pending.insert(id);
        ComPtr<ICoreWebView2HttpRequestHeaders> sent;
        req->get_Headers(&sent);
        web->get_DocumentTitle(&text);
        const auto title = take(text).trimmed();
        QVariantMap candidate{
            {"attempt", requestAttempt},
            {"source", source}, {"url", url}, {"domain", QUrl(source).host()},
            {"title", title.isEmpty() ? media.fileName() : title}, {"duration", 0},
            {"protocol", hls ? "HLS" : "MP4"}, {"heights", QVariantList{}},
            {"audioLanguages", QStringList{}}, {"thumbnail", ""}, {"restricted", ""},
            {"cookie", header(sent.Get(), L"Cookie")}, {"userAgent", header(sent.Get(), L"User-Agent")}
        };
        if (!hls) {
            publish(candidate);
            return;
        }
        auto content = Callback<ICoreWebView2WebResourceResponseViewGetContentCompletedHandler>(
            [self = QPointer<Session>(this), candidate, id, revision = revisions.value(id, epoch)](HRESULT hr, IStream *stream) -> HRESULT {
                if (!self || self->revisions.value(id, self->epoch) != revision)
                    return S_OK;
                QByteArray bytes;
                char buffer[16384];
                ULONG n = 0;
                while (SUCCEEDED(hr) && stream && bytes.size() < 4 * 1024 * 1024
                       && SUCCEEDED(stream->Read(buffer, sizeof(buffer), &n)) && n)
                    bytes.append(buffer, n);
                self->manifest(candidate, QString::fromUtf8(bytes));
                return S_OK;
            });
        if (FAILED(response->GetContent(content.Get())))
            manifest(candidate, {});
    }

    static void mergeVariant(QVariantMap &master, const QVariantMap &variant)
    {
        if (variant.value("duration").toDouble() > 0)
            master["duration"] = variant.value("duration");
        if (!variant.value("restricted").toString().isEmpty())
            master["restricted"] = variant.value("restricted");
    }

    void manifest(QVariantMap c, const QString &body)
    {
        const auto source = c["source"].toString();
        const QUrl url(c["url"].toString());
        const auto id = key(source, c["url"].toString(), c["attempt"].toInt());
        pending.remove(id);
        QVariantList heights;
        QStringList languages;
        double duration = 0;
        bool master = false;
        const QRegularExpression resolution("RESOLUTION=\\d+x(\\d+)");
        const QRegularExpression language("LANGUAGE=\"([^\"]+)\"");
        const QRegularExpression uri("URI=\"([^\"]+)\"");
        bool variant = false;
        auto child = [&](const QString &ref, bool playlist = false) {
            if (ref.isEmpty())
                return;
            const auto sub = key(source, url.resolved(QUrl(ref)).toString(QUrl::FullyEncoded), c["attempt"].toInt());
            children.insert(sub);
            if (playlist && sub != id) {
                masters.insert(sub, id);
                // WebView2 异步读取正文，子清单可能先于主清单完成。只合并同一来源和轮次的待发布项。
                if (const auto it = waiting.constFind(sub); it != waiting.cend())
                    mergeVariant(c, it.value());
            }
        };
        for (const auto &raw : body.split('\n')) {
            const auto line = raw.trimmed();
            if (line.startsWith("#EXT-X-STREAM-INF:")) {
                master = true;
                variant = true;
                const int height = resolution.match(line).captured(1).toInt();
                if (height > 0 && !heights.contains(height))
                    heights.append(height);
            } else if (line.startsWith("#EXT-X-MEDIA:")) {
                child(uri.match(line).captured(1));
                const auto lang = language.match(line).captured(1);
                if (line.contains("TYPE=AUDIO") && !lang.isEmpty() && !languages.contains(lang))
                    languages.append(lang);
            } else if (line.startsWith("#EXTINF:")) {
                duration += line.mid(8).section(',', 0, 0).toDouble();
            } else if (line.startsWith("#EXT-X-MAP:")) {
                child(uri.match(line).captured(1));
            } else if (!line.isEmpty() && !line.startsWith('#')) {
                if (variant || !QUrl(line).path().endsWith(".ts", Qt::CaseInsensitive))
                    child(line, variant);
                variant = false;
            }
        }
        c["heights"] = heights;
        c["audioLanguages"] = languages;
        if (!master)
            c["duration"] = duration;
        if (body.contains("METHOD=SAMPLE-AES") || body.contains("KEYFORMAT=\"com.apple"))
            c["restricted"] = "暂不支持受保护的视频";
        else if (!master && body.startsWith("#EXTM3U") && !body.contains("#EXT-X-ENDLIST"))
            c["restricted"] = "暂不支持直播";
        if (masters.contains(id)) {
            const auto parent = masters.value(id);
            if (waiting.contains(parent)) {
                mergeVariant(waiting[parent], c);
            } else {
                emit view->metadataChanged(source, parent.section('\n', 1, 1), duration,
                                           c["restricted"].toString(), c["attempt"].toInt());
            }
            return;
        }
        publish(c);
    }

    void publish(QVariantMap c)
    {
        const auto id = key(c["source"].toString(), c["url"].toString(), c["attempt"].toInt());
        if (waiting.contains(id))
            return;
        waiting.insert(id, c);
        QTimer::singleShot(400, this, [this, id, revision = revisions.value(id, epoch)] {
            if (revisions.value(id, epoch) != revision)
                return;
            pending.remove(id);
            auto item = waiting.take(id);
            if (children.contains(id))
                return;
            if ((item["protocol"] == "MP4" || view->m_recovering) && item["source"] == view->m_address) {
                const auto done = Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                    [self = QPointer<Session>(this), item, id, revision](HRESULT, LPCWSTR json) mutable -> HRESULT {
                        if (!self || self->revisions.value(id, self->epoch) != revision)
                            return S_OK;
                        const auto video = json ? QJsonDocument::fromJson(QString::fromWCharArray(json).toUtf8()).object()
                                                : QJsonObject{};
                        if (self->view->m_address == item["source"].toString()) {
                            const auto episode = video["episode"].toObject();
                            for (const auto &field : {"episodeNumber", "show", "seasonId", "episodeId"})
                                if (episode.contains(field))
                                    item.insert(field, episode[field].toVariant());
                        }
                        if (video["src"].toString() == item["url"].toString()) {
                            item["duration"] = video["duration"].toDouble();
                            item["currentPlaying"] = video["playing"].toBool();
                            const auto poster = video["poster"].toString();
                            if (webUrl(poster))
                                item["thumbnail"] = poster;
                        }
                        emit self->view->discovered(item);
                        return S_OK;
                    });
                QByteArray episode = "null";
                QFile script(":/episodes.js");
                if (view->m_recovering && script.open(QIODevice::ReadOnly)) {
                    const QJsonObject action{{"candidate", item["url"].toString()}};
                    episode = script.readAll() + "(" + QJsonDocument(action).toJson(QJsonDocument::Compact) + ")";
                }
                const auto source = QString::fromUtf8(R"JS((() => {
                    const v = document.querySelector('video');
                    return {src:v?.currentSrc, duration:v?.duration, playing:v && !v.paused, poster:v?.poster,
                            episode:)JS" + episode + "};})()").toStdWString();
                if (SUCCEEDED(web->ExecuteScript(source.c_str(), done.Get())))
                    return;
            }
            emit view->discovered(item);
        });
    }
};

WebVideoView::WebVideoView(QQuickItem *parent) : QQuickItem(parent)
{
    m_comReady = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    connect(this, &WebVideoView::proxyUrlChanged, this, &WebVideoView::shutdown);
}

WebVideoView::~WebVideoView()
{
    shutdown();
    if (m_comReady)
        CoUninitialize();
}

void WebVideoView::setError(const QString &message)
{
    m_error = message;
    emit errorTextChanged();
}

void WebVideoView::navigate(const QString &address)
{
    const auto url = QUrl::fromUserInput(address.trimmed());
    if (!webUrl(url)) {
        setError("请输入有效的 HTTP 或 HTTPS 网页地址。");
        return;
    }
    if (!m_error.isEmpty() && m_session && !m_session->web)
        shutdown();
    setError({});
    const auto target = url.toString(QUrl::FullyEncoded);
    if (!m_session) {
        m_session = new Session(this);
        m_session->target = target;
        m_session->start();
    } else {
        m_session->target = target;
        if (m_session->web)
            m_session->web->Navigate(target.toStdWString().c_str());
    }
}

void WebVideoView::readEpisodes()
{
    readPage(0);
}

void WebVideoView::openEpisode(int attempt, const QString &page, const QString &href)
{
    auto *s = m_session;
    const QUrl origin(page, QUrl::StrictMode), url(href, QUrl::StrictMode);
    if (!s || !s->web || !s->watching || !webUrl(origin) || !webUrl(url)
        || url.scheme() != origin.scheme() || url.host() != origin.host()
        || url.port() != origin.port() || href.contains('\\') || href.size() > 4096) {
        emit interrupted(attempt);
        return;
    }
    ++s->episodeRead;
    s->attempt = attempt;
    s->samePage = false;
    s->expected = href;
    s->opening = true;
    s->navigation = 0;
    s->documentReady = false;
    s->arrived = false;
    if (FAILED(s->web->Navigate(href.toStdWString().c_str())))
        emit interrupted(attempt);
}

void WebVideoView::switchEpisode(int attempt, const QString &page, const QString &label,
                                 const QVariantMap &row, const QString &show)
{
    auto *s = m_session;
    if (!s || !s->web || !s->watching || !webUrl(page)) {
        emit interrupted(attempt);
        return;
    }
    s->attempt = attempt;
    s->expected = page;
    // 离页时也登记本次尝试，用户返回原页面后只采样，不补点。
    ++s->episodeRead;
    s->samePage = true;
    s->opening = s->documentReady = false;
    s->arrived = page.section('#', 0, 0) == m_address.section('#', 0, 0);
    if (!s->arrived) {
        emit interrupted(attempt);
        return;
    }
    readPage(attempt, {{"page", page.section('#', 0, 0)}, {"label", label},
                       {"number", row.value("number").toInt()}, {"show", show},
                       {"seasonId", row.value("seasonId").toString()},
                       {"episodeId", row.value("episodeId").toString()}});
}

void WebVideoView::releaseEpisode()
{
    if (auto *s = m_session) {
        ++s->episodeRead;
        s->attempt = 0;
        s->samePage = s->opening = s->arrived = false;
        s->expected.clear();
    }
}

void WebVideoView::sampleEpisode(int attempt)
{
    if (m_session && m_session->attempt == attempt && m_session->arrived && m_session->documentReady)
        readPage(attempt);
}

void WebVideoView::readPage(int attempt, const QJsonObject &action)
{
    auto *s = m_session;
    const QUrl page(m_address);
    QFile script(":/episodes.js");
    if (s && s->web && webUrl(page) && script.open(QIODevice::ReadOnly)) {
        const auto done = Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
            [self = QPointer<Session>(s), revision = ++s->episodeRead, page, attempt, switching = !action.isEmpty()](HRESULT hr, LPCWSTR json) -> HRESULT {
                if (!self || revision != self->episodeRead)
                    return S_OK;
                QJsonObject data;
                if (SUCCEEDED(hr) && json && wcsnlen(json, 6000000) < 6000000)
                    data = QJsonDocument::fromJson(QString::fromWCharArray(json).toUtf8()).object();
                const auto groups = data.value("groups").toArray().toVariantList();
                if (attempt) {
                    if (switching) {
                        self->documentReady = true;
                        if (!data.contains("playback"))
                            emit self->view->interrupted(attempt);
                    }
                    if (data.contains("playback"))
                        emit self->view->playbackRead(attempt, data["playback"].toObject().toVariantMap(), groups);
                } else {
                    emit self->view->episodesRead(page.toString(QUrl::FullyEncoded), page.host(),
                        data.value("show").toString(), groups);
                }
                return S_OK;
            });
        const auto argument = QJsonDocument(action).toJson(QJsonDocument::Compact);
        const auto source = QString::fromUtf8(script.readAll() + "(" + argument + ")").toStdWString();
        if (SUCCEEDED(s->web->ExecuteScript(source.c_str(), done.Get())))
            return;
    }
    if (!attempt)
        emit episodesRead({}, {}, {}, {});
}

void WebVideoView::discardPending(const QString &source, const QString &url)
{
    auto *s = m_session;
    if (!s)
        return;
    if (source.isEmpty()) {
        s->epoch = ++s->serial;
        s->revisions.clear();
        for (auto &request : s->requests)
            request.source.clear();
        s->pending.clear();
        s->waiting.clear();
    } else {
        for (int attempt : {0, s->attempt}) {
            const auto id = key(source, url, attempt);
            s->revisions[id] = ++s->serial;
            s->pending.remove(id);
            s->waiting.remove(id);
        }
        if (auto it = s->requests.find(url); it != s->requests.end() && it->source == source)
            it->source.clear();
    }
}

void WebVideoView::back()
{
    if (m_session && m_session->web)
        m_session->web->GoBack();
}

void WebVideoView::forward()
{
    if (m_session && m_session->web)
        m_session->web->GoForward();
}

void WebVideoView::reload()
{
    if (m_session && m_session->web)
        m_session->web->Reload();
}

void WebVideoView::shutdown()
{
    delete m_session;
    m_session = nullptr;
    if (m_fullScreen) {
        m_fullScreen = false;
        emit fullScreenChanged();
    }
}
