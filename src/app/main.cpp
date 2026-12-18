#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQuickStyle>

#include "fontsetup.h"

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);
    // 托盘期间所有窗口均可隐藏。真正退出由主窗口保存后显式触发。
    app.setQuitOnLastWindowClosed(false);
    app.setApplicationName(QStringLiteral("OctoGrab"));
    app.setOrganizationName(QStringLiteral("OctoGrab"));

    QIcon appIcon;
    appIcon.addFile(QStringLiteral(":/OctoGrab/resources/octograb-16.png"), QSize(16, 16));
    appIcon.addFile(QStringLiteral(":/OctoGrab/resources/octograb-24.png"), QSize(24, 24));
    appIcon.addFile(QStringLiteral(":/OctoGrab/resources/octograb-32.png"), QSize(32, 32));
    appIcon.addFile(QStringLiteral(":/OctoGrab/resources/octograb-48.png"), QSize(48, 48));
    appIcon.addFile(QStringLiteral(":/OctoGrab/resources/octograb-256.png"), QSize(256, 256));
    app.setWindowIcon(appIcon);

    // 中英混排的多族列表只能在 C++ 侧给（QML 的 font 只有单值 family）：应用默认字体带
    // [UI 族, 中文族]，QML 靠继承拿。不设的话 Qt 对 Han 的回退是 SimSun，中文掉宋体。
    octograb::applyUiFont();

    // 控件基线钉死 Basic，不跟平台默认走（ADR-0007）：外观一律由 OctoGrab.UI 自己出，
    // 主题入口只能有一个。必须在 QQmlApplicationEngine 之前设。
    QQuickStyle::setStyle(QStringLiteral("Basic"));

    QQmlApplicationEngine engine;
    QObject::connect(
        &engine,
        &QQmlApplicationEngine::objectCreationFailed,
        &app,
        [] { QCoreApplication::exit(-1); },
        Qt::QueuedConnection);

    engine.loadFromModule("OctoGrab", "Main");

    return app.exec();
}
