#pragma once

#include <QWindow>

namespace octograb {

class ApplicationService;

// 独立的隐藏窗口接收 Windows 托盘消息，主窗口隐藏或重建时回调地址不变。
class SystemTray : public QWindow
{
    Q_OBJECT
public:
    explicit SystemTray(ApplicationService &service);
    ~SystemTray() override;
    bool ensureIcon();
    void notify(int succeeded, int failed, int needsAttention);

signals:
    void openRequested(bool showQueue);
    void pauseRequested();
    void resumeRequested();
    void exitRequested();

private:
    bool nativeEvent(const QByteArray &type, void *message, qintptr *result) override;
    void showMenu();
    QString status() const;

    ApplicationService &m_service;
    bool m_registered = false;
};

} // namespace octograb
