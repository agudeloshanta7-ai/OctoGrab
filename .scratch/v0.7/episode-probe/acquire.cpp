#include "acquire.h"

#include <QDeadlineTimer>
#include <QJsonArray>
#include <QTest>

Acquisition::Acquisition(WebVideoView *view, EpisodePage page)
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
    previousSrc = page.readState()["src"].toString();
    view->discardPending({}, {});
    seen.clear();
    const auto action = page.select(number);
    const bool same = action["same"].toBool();
    target = same ? from : QUrl(action["href"].toString(), QUrl::StrictMode);
    if (!target.isValid() || !target.userInfo().isEmpty() || target.scheme() != from.scheme()
        || target.host() != from.host() || target.port() != from.port())
        return {{"episode", number}, {"status", "takeover"}};
    if (!same)
        view->navigate(target.toString(QUrl::FullyEncoded));
    return confirm();
}

// 样例的主清单没有时长。控件从关联的点播子清单回填时长后，才算实际加载。
// 新 blob 也可能装着旧集。如果有两个完整来源，页面声明无法消除歧义。
bool Acquisition::onlyLoadedMaster(const QString &url) const
{
    bool found = false;
    for (const auto &item : seen) {
        if (item["protocol"] != "HLS" || item["heights"].toList().isEmpty()
            || item["duration"].toDouble() <= 0 || QUrl(item["source"].toString()) != target)
            continue;
        if (item["url"] != url)
            return false;
        found = true;
    }
    return found;
}

QJsonObject Acquisition::confirm()
{
    QJsonObject result{{"episode", number}, {"status", "takeover"}};
    QDeadlineTimer deadline(4000);
    QString lastPlayer, lastMedia;
    while (!deadline.hasExpired()) {
        const auto state = page.readState();
        const auto src = state["src"].toString();
        const auto url = state["declared"].toString();
        if (QUrl(state["page"].toString()) == target && state["active"].toInt() == number
            && state["episode"].toInt() == number) {
            if (result["status"] == "takeover")
                emit switched(number);
            result["status"] = "review";
            const auto item = seen.value(url);
            const bool hls = item["protocol"] == "HLS";
            const bool agrees = hls ? src.startsWith("blob:") && onlyLoadedMaster(url) : src == url;
            const bool verified = agrees && src != previousSrc && state["ready"].toInt() >= 2 && !item.isEmpty()
                && item["restricted"].toString().isEmpty() && QUrl(item["source"].toString()) == target;
            if (verified && src == lastPlayer && url == lastMedia) {
                result["status"] = "matched";
                result["candidate"] = url;
                result["protocol"] = item["protocol"].toString();
                result["duration"] = item["duration"].toDouble();
                result["heights"] = QJsonArray::fromVariantList(item["heights"].toList());
                return result;
            }
            lastPlayer = verified ? src : QString();
            lastMedia = verified ? url : QString();
        } else if (result["status"] == "review") {
            return {{"episode", number}, {"status", "takeover"}};
        }
        QTest::qWait(50);
    }
    return result;
}
