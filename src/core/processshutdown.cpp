#include <core/processshutdown.h>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <memory>
#endif

namespace octograb {

QProcess *newBackendProcess(QObject *owner)
{
    auto *process = new QProcess(owner);
#ifdef Q_OS_WIN
    // 启动器可能把下载或合并交给另一个进程。每次运行独占一个作业，
    // 限定在该启动器及其后代内，不能按名称结束用户的 Python 或 ffmpeg。
    QObject::connect(process, &QProcess::started, process, [process] {
        using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
        Handle child(OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE,
                                 static_cast<DWORD>(process->processId())), CloseHandle);
        Handle job(CreateJobObjectW(nullptr, nullptr), CloseHandle);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (!child || !job
            || !SetInformationJobObject(job.get(), JobObjectExtendedLimitInformation,
                                        &limits, sizeof(limits))
            || !AssignProcessToJobObject(job.get(), child.get())) {
            qWarning("无法管理后端的辅助进程，退出时仅停止主进程。");
            return;
        }
        // 进程完成或 QProcess 销毁时释放作业。退出时即使断开适配器回调也能执行。
        QObject::connect(process, &QProcess::finished, process,
                         [job = std::move(job)]() mutable { job.reset(); });
    });
#endif
    return process;
}

} // namespace octograb
