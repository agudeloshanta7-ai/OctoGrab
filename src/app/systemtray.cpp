#include "systemtray.h"

#include "entrylistmodel.h"
#include <core/applicationservice.h>

#include <qt_windows.h>
#include <shellapi.h>

namespace octograb {
namespace {

constexpr UINT trayMessage = WM_APP + 1;

NOTIFYICONDATAW iconData(QWindow &window)
{
    NOTIFYICONDATAW data{};
    data.cbSize = sizeof(data);
    data.hWnd = reinterpret_cast<HWND>(window.winId());
    data.uID = 1;
    return data;
}

} // namespace

SystemTray::SystemTray(ApplicationService &service) : m_service(service)
{
    setFlags(Qt::Tool | Qt::FramelessWindowHint);
    ensureIcon();
}

SystemTray::~SystemTray()
{
    if (m_registered) {
        auto data = iconData(*this);
        Shell_NotifyIconW(NIM_DELETE, &data);
    }
}

bool SystemTray::ensureIcon()
{
    auto data = iconData(*this);
    data.uFlags = NIF_TIP | NIF_SHOWTIP | NIF_ICON | NIF_MESSAGE;
    data.uCallbackMessage = trayMessage;
    data.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1));
    wcscpy_s(data.szTip, L"OctoGrab");
    if (m_registered && Shell_NotifyIconW(NIM_MODIFY, &data))
        return true;
    m_registered = Shell_NotifyIconW(NIM_ADD, &data);
    if (m_registered) {
        data.uVersion = NOTIFYICON_VERSION_4;
        // 只有 v4 才按下方的 NIN_SELECT / WM_CONTEXTMENU 约定回调。
        if (!Shell_NotifyIconW(NIM_SETVERSION, &data)) {
            Shell_NotifyIconW(NIM_DELETE, &data);
            m_registered = false;
        }
    }
    return m_registered;
}

void SystemTray::notify(QueueResult result)
{
    if (!ensureIcon())
        return;
    auto data = iconData(*this);
    data.uFlags = NIF_INFO;
    data.dwInfoFlags = NIIF_INFO;
    wcscpy_s(data.szInfoTitle, L"OctoGrab · 下载队列");
    auto text = tr("成功 %1 · 失败 %2 · 需处理 %3")
                    .arg(result.succeeded).arg(result.failed).arg(result.needsAttention);
    if (result.skipped)
        text += tr(" · 跳过 %1").arg(result.skipped);
    text += tr("\n点击查看下载队列");
    wcscpy_s(data.szInfo, text.toStdWString().c_str());
    Shell_NotifyIconW(NIM_MODIFY, &data);
}

QString SystemTray::status() const
{
    const auto summary = m_service.queueSummary();
    auto text = tr("下载中 %1 · 等待中 %2").arg(summary.downloading).arg(summary.waiting);
    if (summary.bytesPerSecond)
        text += tr(" · 总速度 %1/s").arg(formatBytes(qint64(*summary.bytesPerSecond)));
    return text;
}

void SystemTray::showMenu()
{
    enum { Open = 1, Pause, Resume, Exit };
    HMENU menu = CreatePopupMenu();
    if (!menu)
        return;
    AppendMenuW(menu, MF_STRING | MF_DISABLED, 0, status().toStdWString().c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, Open, L"打开 OctoGrab");
    AppendMenuW(menu, MF_STRING, Pause, L"全部暂停");
    AppendMenuW(menu, MF_STRING, Resume, L"全部继续");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, Exit, L"退出 OctoGrab");
    POINT pos{};
    GetCursorPos(&pos);
    const auto hwnd = reinterpret_cast<HWND>(winId());
    SetForegroundWindow(hwnd);
    const auto command = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON,
                                        pos.x, pos.y, 0, hwnd, nullptr);
    DestroyMenu(menu);
    PostMessageW(hwnd, WM_NULL, 0, 0);
    switch (command) {
    case Open: emit openRequested(false); break;
    case Pause: emit pauseRequested(); break;
    case Resume: emit resumeRequested(); break;
    case Exit: emit exitRequested(); break;
    }
}

bool SystemTray::nativeEvent(const QByteArray &type, void *message, qintptr *result)
{
    static const auto taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    const auto *msg = static_cast<const MSG *>(message);
    if (msg->message == taskbarCreated && !ensureIcon())
        emit openRequested(false);
    if (msg->message != trayMessage)
        return QWindow::nativeEvent(type, message, result);

    switch (LOWORD(msg->lParam)) {
    case NIN_SELECT:
    case NIN_KEYSELECT:
        emit openRequested(false);
        break;
    case NIN_BALLOONUSERCLICK:
        emit openRequested(true);
        break;
    case WM_CONTEXTMENU:
        showMenu();
        break;
    }
    *result = 0;
    return true;
}

} // namespace octograb
