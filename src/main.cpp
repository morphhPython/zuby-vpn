#include "appcontroller.h"

#include <QDir>
#include <QGuiApplication>
#include <QIcon>
#include <QImage>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QTimer>
#include <QFont>
#include <QSocketNotifier>

#ifdef Q_OS_WIN
#include <windows.h>
#else
#include <csignal>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {
#ifndef Q_OS_WIN
int g_sigFd[2] = {-1, -1};
void quitSignalHandler(int)
{
    const char c = 1;
    if (g_sigFd[0] >= 0)
        (void)::write(g_sigFd[0], &c, 1);
}
#else
BOOL WINAPI consoleHandler(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_CLOSE_EVENT || type == CTRL_BREAK_EVENT)
        QCoreApplication::quit();
    return TRUE;
}
#endif
} // namespace

int main(int argc, char *argv[])
{
    QGuiApplication app(argc, argv);

    // Route termination signals through the event loop so AppController's
    // destructor runs and tears down the elevated TUN process.
#ifndef Q_OS_WIN
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, g_sigFd) == 0) {
        auto *notifier = new QSocketNotifier(g_sigFd[1], QSocketNotifier::Read, &app);
        QObject::connect(notifier, &QSocketNotifier::activated, &app, []() {
            char c;
            (void)::read(g_sigFd[1], &c, 1);
            QCoreApplication::quit();
        });
        struct sigaction sa {};
        sa.sa_handler = quitSignalHandler;
        sigemptyset(&sa.sa_mask);
        sa.sa_flags = SA_RESTART;
        sigaction(SIGINT, &sa, nullptr);
        sigaction(SIGTERM, &sa, nullptr);
        sigaction(SIGHUP, &sa, nullptr);
    }
#else
    SetConsoleCtrlHandler(consoleHandler, TRUE);
#endif
    app.setOrganizationName(QStringLiteral("zuby"));
    app.setApplicationName(QStringLiteral("zuby-vpn"));
    app.setApplicationDisplayName(QStringLiteral("Зубы VPN"));
    QQuickStyle::setStyle(QStringLiteral("Basic"));
    QFont uiFont(QStringLiteral("Noto Sans"));
    uiFont.setPixelSize(14);
    app.setFont(uiFont);

    const QString configDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    AppController controller(configDir);

    const QStringList bootArgs = app.arguments();
    int startPage = 0;
    const int pageIdx = bootArgs.indexOf(QStringLiteral("--page"));
    if (pageIdx >= 0 && pageIdx + 1 < bootArgs.size())
        startPage = bootArgs.at(pageIdx + 1).toInt();
    const bool autoConnect = bootArgs.contains(QStringLiteral("--auto-connect"));

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("app"), &controller);
    engine.rootContext()->setContextProperty(QStringLiteral("startPage"), startPage);
    engine.rootContext()->setContextProperty(QStringLiteral("serverModel"), controller.model());
    engine.rootContext()->setContextProperty(QStringLiteral("serverProxy"), controller.filterModel());
    engine.load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;

    if (autoConnect) {
        QTimer::singleShot(4500, &controller, [&controller]() {
            if (controller.engineReady() && controller.state() == 0)
                controller.toggleConnection();
        });
    }

    const QStringList args = app.arguments();
    const int shotIdx = args.indexOf(QStringLiteral("--shot"));
    if (shotIdx >= 0 && shotIdx + 1 < args.size()) {
        const QString path = args.at(shotIdx + 1);
        int delay = 2600;
        const int dIdx = args.indexOf(QStringLiteral("--shot-delay"));
        if (dIdx >= 0 && dIdx + 1 < args.size())
            delay = args.at(dIdx + 1).toInt();
        QTimer::singleShot(delay, &app, [&engine, &app, path]() {
            if (auto *w = qobject_cast<QQuickWindow *>(engine.rootObjects().first())) {
                const QImage img = w->grabWindow();
                img.save(path);
            }
            QCoreApplication::quit();
        });
    }
    return app.exec();
}
