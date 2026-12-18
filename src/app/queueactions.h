#pragma once

#include "entrylistmodel.h"

namespace octograb {

class ApplicationService;

// 操作前固定任务身份。确认期间允许下载完成、切换后端或重排，不能改用旧行号。
class QueueActions : public QObject
{
    Q_OBJECT
public:
    QueueActions(EntryListModel &model, ApplicationService &service);
    void pauseAll();
    void resumeAll();
    Q_INVOKABLE void request(const QString &action, const QString &singleKey);
    Q_INVOKABLE void confirm(bool accepted);
    Q_INVOKABLE void move(const QString &key, const QString &destination);

signals:
    void confirmationRequested(const QString &action, const QString &message);
    void reported(const QString &summary);
    void failedTasksRemoved(const QSet<QString> &keys);

private:
    void execute(EntryListModel::QueuePlan plan);
    EntryListModel &m_model;
    ApplicationService &m_service;
    QString m_action;
    QString m_singleKey;
    QHash<QString, QPair<qint64, QString>> m_confirming;
};

} // namespace octograb
