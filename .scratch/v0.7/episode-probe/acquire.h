#pragma once

#include "webvideoview.h"
#include <QJsonObject>
#include <functional>

struct EpisodePage
{
    std::function<QJsonObject()> readState;
    std::function<QJsonObject(int)> select;
};

// 只消费网页语义和真实嗅探信号。输出一集的状态和候选，不接下载。
class Acquisition : public QObject
{
    Q_OBJECT
public:
    Acquisition(WebVideoView *view, EpisodePage page);
    QJsonObject acquire(int number);
    QJsonObject confirm();

signals:
    void switched(int number);

private:
    bool onlyLoadedMaster(const QString &url) const;

    WebVideoView *view;
    EpisodePage page;
    QHash<QString, QVariantMap> seen;
    int number = 0;
    QUrl target;
    QString previousSrc;
};
