#pragma once

#include <QProcess>

namespace octograb {

QProcess *newBackendProcess(QObject *owner);

// 只停本对象直接启动并持有的进程，不触碰外部服务、登录终端或其他实例。
// waitForFinished 会同步投递 finished，退出时不能再让它触发收件、清理或派发。
inline void stopOwnedProcesses(QObject &owner)
{
    const auto processes = owner.findChildren<QProcess *>(Qt::FindDirectChildrenOnly);
    for (auto *process : processes) {
        QObject::disconnect(process, nullptr, &owner, nullptr);
        if (process->state() != QProcess::NotRunning)
            process->kill();
    }
    for (auto *process : processes) {
        if (process->state() != QProcess::NotRunning)
            process->waitForFinished(3000);
    }
}

} // namespace octograb
