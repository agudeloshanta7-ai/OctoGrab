#include "acquire.h"

#include <QDeadlineTimer>
#include <QJsonArray>
#include <QTest>

Acquisition::Acquisition(WebVideoView *view, std::function<QJsonObject(int)> page)
    : view(view), page(std::move(page))
{
    connect(view, &WebVideoView::discovered, this, [this](const QVariantMap &item) {
        seen.insert(item["url"].toString(), item);
    });
    connect(view, &WebVideoView::metadataChanged, this,
            [this](const QString &source, const QString &url, double duration, const QString &restricted) {
        auto it = seen.find(url);
        if (it != seen.end() && (*it)["source"] == source) {
            (*it)["duration"] = duration;
            if (!restricted.isEmpty())
                (*it)["restricted"] = restricted;
        }
    });
}

QJsonObject Acquisition::acquire(int selected)
{
    number = selected;
    const QUrl from(view->property("address").toString());
    previousSrc = page(0)["src"].toString();
    view->discardPending({}, {});
    seen.clear();
    const auto action = page(number);
    const bool same = action["same"].toBool();
    target = same ? from : QUrl(action["href"].toString(), QUrl::StrictMode);
    if (!target.isValid() || !target.userInfo().isEmpty() || target.scheme() != from.scheme()
        || target.host() != from.host() || target.port() != from.port())
        return {{"episode", number}, {"status", "takeover"}};
    if (!same)
        view->navigate(target.toString(QUrl::FullyEncoded));
    return confirm();
}

QJsonObject Acquisition::confirm()
{
    QJsonObject result{{"episode", number}, {"status", "takeover"}};
    QDeadlineTimer deadline(4000);
    while (!deadline.hasExpired()) {
        const auto state = page(0);
        if (QUrl(state["page"].toString()) == target && state["active"].toInt() == number
            && state["episode"].toInt() == number) {
            if (result["status"] == "takeover")
                emit switched(number);
            result["status"] = "review";
            const QString url = state["declared"].toString();
            const auto item = seen.value(url);
            const auto src = state["src"].toString();
            const bool hls = item["protocol"] == "HLS";
            const bool agrees = hls ? src.startsWith("blob:") && !item["heights"].toList().isEmpty()
                                    : src == url;
            // A new master and matching episode metadata can both precede the
            // actual MediaSource switch. A reused blob alone proves nothing.
            if (agrees && src != previousSrc && state["ready"].toInt() >= 2 && !item.isEmpty()
                && item["restricted"].toString().isEmpty() && QUrl(item["source"].toString()) == target) {
                result["status"] = "matched";
                result["candidate"] = url;
                result["protocol"] = item["protocol"].toString();
                result["heights"] = QJsonArray::fromVariantList(item["heights"].toList());
                return result;
            }
        }
        QTest::qWait(50);
    }
    return result;
}
