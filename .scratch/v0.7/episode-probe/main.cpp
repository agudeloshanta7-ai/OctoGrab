#define NOMINMAX
#include <windows.h>
#include <wrl.h>
#include <WebView2.h>

#include "acquire.h"
#include "fontsetup.h"
#include "webvideoview.h"
#include <core/applicationservice.h>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQuickStyle>
#include <QTemporaryDir>
#include <QTest>

using namespace octograb;
using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Callback;

static ComPtr<ICoreWebView2Controller> controller;
static ComPtr<ICoreWebView2_4> web;
static QJsonArray events;
static int during = 0;
static bool focusWhileHidden = false;
static bool observersReady = false;

static QString mediaId(const QString &url)
{
    return QString::fromLatin1(QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha256).toHex());
}

// The server and the observer can correlate opaque URLs. No page data is sent
// back into Acquisition and neither addresses nor credentials go in the report.
static void record(const QString &kind, const QString &url)
{
    events.append(QJsonObject{{"during", during}, {"kind", kind}, {"id", mediaId(url)}});
}

static HRESULT recordRequest(const QString &kind, auto *args)
{
    ComPtr<ICoreWebView2WebResourceRequest> request;
    LPWSTR url = nullptr;
    if (SUCCEEDED(args->get_Request(&request)) && request && SUCCEEDED(request->get_Uri(&url)))
        record(kind, QString::fromWCharArray(url));
    CoTaskMemFree(url);
    return S_OK;
}

void observe(WebVideoView *view, ICoreWebView2Controller *control, ICoreWebView2_4 *browser)
{
    controller = control;
    web = browser;
    EventRegistrationToken token{};
    const HRESULT focus = controller->add_GotFocus(Callback<ICoreWebView2FocusChangedEventHandler>(
        [](ICoreWebView2Controller *sender, IUnknown *) -> HRESULT {
            BOOL visible = FALSE;
            if (FAILED(sender->get_IsVisible(&visible)) || !visible)
                focusWhileHidden = true;
            return S_OK;
        }).Get(), &token);
    const HRESULT requests = web->add_WebResourceRequested(Callback<ICoreWebView2WebResourceRequestedEventHandler>(
        [](ICoreWebView2 *, ICoreWebView2WebResourceRequestedEventArgs *args) {
            return recordRequest("request", args);
        }).Get(), &token);
    const HRESULT responses = web->add_WebResourceResponseReceived(Callback<ICoreWebView2WebResourceResponseReceivedEventHandler>(
        [](ICoreWebView2 *, ICoreWebView2WebResourceResponseReceivedEventArgs *args) {
            ComPtr<ICoreWebView2WebResourceResponseView> response;
            int status = 0;
            if (SUCCEEDED(args->get_Response(&response)) && response)
                response->get_StatusCode(&status);
            return recordRequest(status / 100 == 2 ? "response" : "error", args);
        }).Get(), &token);
    observersReady = SUCCEEDED(focus) && SUCCEEDED(requests) && SUCCEEDED(responses);
    QObject::connect(view, &WebVideoView::discovered, [](const auto &item) {
        record("candidate", item["url"].toString());
    });
}

static QJsonObject evaluate(const QString &script)
{
    struct Response { bool done = false; QJsonObject object; };
    auto response = std::make_shared<Response>();
    auto handler = Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
        [response](HRESULT hr, LPCWSTR json) -> HRESULT {
            if (SUCCEEDED(hr) && json)
                response->object = QJsonDocument::fromJson(QString::fromWCharArray(json).toUtf8()).object();
            response->done = true;
            return S_OK;
        });
    if (FAILED(web->ExecuteScript(script.toStdWString().c_str(), handler.Get()))
        || !QTest::qWaitFor([&] { return response->done; }, 2000))
        return {};
    return response->object;
}

// Independent of the matcher. Sample the displayed frame after each decision.
static QJsonObject measure(WebVideoView *view, QObject *toggle)
{
    auto data = evaluate(R"JS((() => {
        const v = document.querySelector("main video");
        const result = {visibility: document.visibilityState, focus: document.hasFocus(), src:v?.currentSrc,
            time:v?.currentTime, playing:v && !v.paused, muted:v?.muted,
            titleNumber:Number(document.title.match(/第\s*(\d+)\s*集/)?.[1])};
        if (v && v.readyState >= 2) {
            const canvas = document.createElement("canvas");
            canvas.width = 320;
            canvas.height = 180;
            const ctx = canvas.getContext("2d");
            ctx.drawImage(v, 0, 0, 320, 180);
            result.frame = 0;
            for (let i = 0; i < 8; i++)
                if (ctx.getImageData(20 + 40*i, 20, 1, 1).data[0] > 128)
                    result.frame |= 1 << i;
        }
        return result;
    })())JS");
    static QString previous;
    const auto current = data.take("src").toString();
    data["sourceChanged"] = !current.isEmpty() && current != previous;
    previous = current;
    BOOL visible;
    if (SUCCEEDED(controller->get_IsVisible(&visible)))
        data["controller"] = bool(visible);
    data["shown"] = view->isVisible();
    data["toggleFocus"] = toggle->property("activeFocus").toBool();
    return data;
}

// Test driver only. The batch is stopped. Expand and simulate the user playing
// the requested episode on the local page, then confirm without selecting media.
static bool intervene(QObject *window, QObject *toggle, WebVideoView *view)
{
    QMetaObject::invokeMethod(toggle, "click");
    auto *resume = window->findChild<QObject *>("resume");
    if (!resume || !QTest::qWaitFor([&] {
            return view->isVisible() && resume->property("visible").toBool()
                   && evaluate("({shown: !document.hidden})")["shown"].toBool();
        }, 3000))
        return false;
    auto result = evaluate(R"JS((() => {
        const buttons = [...document.querySelectorAll('main button[type=button]')];
        if (buttons.length !== 1 || buttons[0].textContent !== "继续播放") return {};
        buttons[0].click();
        return {clicked:true};
    })())JS");
    if (!result["clicked"].toBool() || !QTest::qWaitFor([&] {
            return evaluate("({ready:!document.querySelector('main button') && "
                            "document.querySelector('main video')?.readyState >= 2})")["ready"].toBool();
        }, 3000))
        return false;
    return QMetaObject::invokeMethod(resume, "click") && !window->property("takeover").toBool();
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    const auto args = app.arguments();
    if (args.size() < 4 || QUrl(args[1]).host() != "127.0.0.1")
        return 2;
    QTemporaryDir temp;
    if (!temp.isValid())
        return 3;
    ApplicationService service{MediaLibrary(temp.filePath("library"))};
    service.restoreQueue(temp.filePath("queue.json"), temp.filePath("staging"));
    int accepted = 0;
    QObject::connect(&service, &ApplicationService::downloadsAccepted,
                     [&](const auto &tasks) { accepted += tasks.size(); });
    const auto count = [&] {
        auto q = service.queueSummary();
        return q.running + q.waiting + q.paused + q.failed;
    };
    QJsonObject report{{"before", count()}};
    applyUiFont();
    QQuickStyle::setStyle("Basic");
    qmlRegisterType<WebVideoView>("EpisodeProbe", 1, 0, "WebVideoView");
    QQmlApplicationEngine engine(QUrl("qrc:/Window.qml"));
    if (engine.rootObjects().isEmpty())
        return 4;
    auto *window = engine.rootObjects().first();
    auto *view = window->findChild<WebVideoView *>("browser");
    if (!view)
        return 5;
    const auto profiles = [] { return QDir::temp().entryList({"episode_probe-*"}, QDir::Dirs); };
    const auto initial = profiles();
    view->navigate(args[1]);
    if (!QTest::qWaitFor([&] { return web && view->property("address") == args[1]; }, 15000))
        return 6;
    QFile file(":/page.js");
    if (!file.open(QIODevice::ReadOnly))
        return 7;
    const auto script = QString::fromUtf8(file.readAll());
    const EpisodePage page{[&] { return evaluate(script.arg(0)); },
                           [&](int number) { return evaluate(script.arg(number)); }};
    if (!QTest::qWaitFor([&] { return !page.readState().isEmpty(); }, 5000))
        return 8;
    Acquisition acquisition(view, page);
    QJsonArray visibilityChanges;
    QObject::connect(view, &QQuickItem::visibleChanged, &acquisition, [&] {
        visibilityChanges.append(view->isVisible());
    });
    auto *toggle = window->findChild<QObject *>("webToggle");
    auto *start = window->findChild<QObject *>("start");
    if (!toggle || !start || !QMetaObject::invokeMethod(start, "click")
        || window->property("starts").toInt() != 1)
        return 9;
    QObject::connect(&acquisition, &Acquisition::switched, [&](int number) {
        if (number == 2 && args.contains("--fold"))
            QMetaObject::invokeMethod(toggle, "click");
    });
    QJsonArray results, pauses, done;
    const auto range = args[2].split('-');
    QList<int> selected;
    for (int n = range.first().toInt(); n <= range.last().toInt(); ++n)
        if (n != args[3].toInt())
            selected.append(n);
    for (int n : selected) {
        during = n;
        window->setProperty("status", QString("正在获取第 %1 集").arg(n));
        auto row = acquisition.acquire(n);
        if (row["status"] == "takeover") {
            window->setProperty("takeover", true);
            const auto prompt = QString("第 %1 集待接管").arg(n);
            window->setProperty("status", prompt);
            auto *summary = window->findChild<QObject *>("summary");
            auto pause = measure(view, toggle);
            pause["episode"] = n;
            pause["done"] = done;
            pause["active"] = page.readState()["active"];
            pause["eventCount"] = events.size();
            pause["prompt"] = summary && summary->property("visible").toBool()
                && summary->property("text").toString() == prompt;
            pauses.append(pause);
            if (!args.contains("--intervene") || !intervene(window, toggle, view))
                break;
            row = acquisition.confirm();
        }
        const auto metrics = measure(view, toggle);
        for (auto it = metrics.begin(); it != metrics.end(); ++it)
            row.insert(it.key(), it.value());
        if (row.contains("candidate"))
            row["candidate"] = mediaId(row["candidate"].toString());
        results.append(row);
        if (row["status"] == "takeover")
            break;
        done.append(n);
    }
    if (done.size() == selected.size())
        window->setProperty("status", QString("获取完成，待确认"));
    report["finished"] = window->property("status").toString() == "获取完成，待确认";
    report["entries"] = service.library().entries().size();
    report["observersReady"] = observersReady;
    report["visibilityChanges"] = visibilityChanges;
    report["focusWhileHidden"] = focusWhileHidden;
    report["results"] = results;
    report["events"] = events;
    report["pauses"] = pauses;
    report["starts"] = window->property("starts").toInt();
    report["after"] = count();
    report["accepted"] = accepted;
    web.Reset();
    controller.Reset();
    view->shutdown();
    // Session releases its InPrivate profile asynchronously after the browser closes.
    if (!QTest::qWaitFor([&] { return profiles() == initial; }, 8000))
        return 10;
    puts(QJsonDocument(report).toJson(QJsonDocument::Compact).constData());
    return 0;
}
