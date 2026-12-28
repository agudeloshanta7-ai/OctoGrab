#pragma once

#include "webvideoview.h"
#include <QJsonObject>
#include <functional>

// 只消费网页语义和真实嗅探信号。输出一集的状态和候选，不接下载。
class Acquisition : public QObject
{
    Q_OBJECT
public:
    Acquisition(WebVideoView *view, std::function<QJsonObject(int)> page);
    QJsonObject acquire(int number);
    QJsonObject confirm();

signals:
    void switched(int number);

private:
    WebVideoView *view;
    std::function<QJsonObject(int)> page;
    QHash<QString, QVariantMap> seen;
    int number = 0;
    QUrl target;
    QString previousSrc;
};
