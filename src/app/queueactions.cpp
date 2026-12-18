#include "queueactions.h"

#include <core/applicationservice.h>

namespace octograb {

using QueueAction = EntryListModel::QueueAction;

QueueActions::QueueActions(EntryListModel &model, ApplicationService &service)
    : m_model(model), m_service(service)
{
}

void QueueActions::pauseAll()
{
    execute(m_model.queuePlan("pause", {}, EntryListModel::QueueScope::All));
}

void QueueActions::resumeAll()
{
    execute(m_model.queuePlan("resume", {}, EntryListModel::QueueScope::All));
}

void QueueActions::move(const QString &key, const QString &destination)
{
    m_model.setWaitingOrder(m_service.moveQueued(key, destination));
}

void QueueActions::request(const QString &action, const QString &singleKey)
{
    auto plan = m_model.queuePlan(action, singleKey);
    if ((plan.action == QueueAction::Resume || plan.action == QueueAction::Retry)
        && !singleKey.isEmpty() && plan.targets.size() == 1) {
        const auto &target = plan.targets.first();
        if (target.request.options && target.request.options->confirmDirect) {
            m_action = action;
            m_singleKey = singleKey;
            m_confirming = {{singleKey, {target.order, target.state}}};
            auto source = target.request.entry;
            source.sourceUrl = source.sourceUrl.adjusted(QUrl::RemoveQuery | QUrl::RemoveFragment);
            const auto link = safeTaskSource(source);
            emit confirmationRequested("direct",
                tr("重新执行抖音直投可能会下载整批作品。请先核对已下载的文件和来源链接。\n%1")
                    .arg(link.isEmpty() ? source.sourceUrl.host() : link));
            return;
        }
    }
    if ((plan.action == QueueAction::Cancel || plan.action == QueueAction::Remove) && !plan.targets.isEmpty()) {
        qint64 bytes = 0;
        bool progress = false;
        for (const auto &target : std::as_const(plan.targets)) {
            progress |= target.started;
            bytes += m_service.discardableBytes(target.request.entry);
        }
        if (progress || bytes > 0) {
            m_action = action;
            m_singleKey = singleKey;
            m_confirming.clear();
            for (const auto &target : std::as_const(plan.targets))
                m_confirming.insert(dedupeKey(target.request.entry), {target.order, target.state});
            const QString estimate = bytes ? tr("预计释放 %1。").arg(formatBytes(bytes))
                                           : tr("暂无可估算的释放空间。");
            emit confirmationRequested(action,
                tr("将%1 %2 项任务，已有下载进度可能丢失。只清理可确认归属的临时文件。%3")
                    .arg(plan.action == QueueAction::Cancel ? tr("取消") : tr("移除"))
                    .arg(plan.targets.size()).arg(estimate));
            return;
        }
    }
    execute(std::move(plan));
}

void QueueActions::confirm(bool accepted)
{
    const auto pending = std::exchange(m_confirming, {});
    if (!accepted || pending.isEmpty())
        return;
    auto plan = m_model.queuePlan(m_action, m_singleKey);
    plan.targets.removeIf([&](const auto &target) {
        return pending.value(dedupeKey(target.request.entry)) != qMakePair(target.order, target.state);
    });
    if (plan.targets.size() != pending.size()) {
        emit reported(tr("任务状态已变化，本次未执行，请重新确认。"));
        return;
    }
    if (plan.action == QueueAction::Resume || plan.action == QueueAction::Retry) {
        if (!m_service.confirmDirectDownload(m_singleKey, *plan.targets.first().request.backend))
            emit reported(tr("任务状态已变化，请重新核对。"));
        return;
    }
    execute(std::move(plan));
}

void QueueActions::execute(EntryListModel::QueuePlan plan)
{
    int processed = 0;
    QList<DownloadRequest> retries;
    QList<MediaEntry> removed;
    QSet<QString> keys;
    bool restart = false;
    for (const auto &target : std::as_const(plan.targets)) {
        const auto &entry = target.request.entry;
        switch (plan.action) {
        case QueueAction::Retry:
            retries.append(target.request);
            break;
        case QueueAction::Remove:
            removed.append(entry);
            keys.insert(dedupeKey(entry));
            break;
        case QueueAction::Pause:
            processed += m_service.pauseDownload(entry.platform, entry.contentId);
            break;
        case QueueAction::Resume:
            restart |= target.started && entry.web.has_value();
            processed += m_service.resumeDownload(entry.platform, entry.contentId);
            break;
        case QueueAction::Cancel:
            processed += m_service.cancelDownload(entry.platform, entry.contentId);
            break;
        }
    }
    if (!retries.isEmpty())
        processed = m_service.downloadBatch(retries, {}).size();
    if (!removed.isEmpty()) {
        emit failedTasksRemoved(keys);
        m_model.removeFailedTasks(keys);
        m_service.forgetFailedTasks(removed);
        processed = removed.size();
    }
    if (processed < plan.targets.size())
        plan.skipped[tr("任务状态已变化或后端不可用")] += plan.targets.size() - processed;
    int skipped = 0;
    QStringList reasons;
    for (auto it = plan.skipped.cbegin(); it != plan.skipped.cend(); ++it) {
        skipped += it.value();
        reasons.append(tr("%1 %2 项").arg(it.key()).arg(it.value()));
    }
    QString summary = tr("已处理 %1 项，跳过 %2 项").arg(processed).arg(skipped);
    if (!reasons.isEmpty())
        summary += tr("（%1）").arg(reasons.join(tr("、")));
    if (restart)
        summary += tr("。网页视频将从头下载。");
    emit reported(summary);
}

} // namespace octograb
