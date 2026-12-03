#include "mainwindow.h"
#include "LoadingScreens.h"
#include <QApplication>
#include <QStyleHints>
#include <QIcon>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    QApplication a(argc, argv);
    a.setWindowIcon(QIcon(":/icon.png"));
    app.setApplicationName("UsbExpressScanner");
    app.setApplicationVersion("1.0");

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
#endif

    auto* window = new MainWindow();
    auto* splash = new StartupSplashScreen();

    splash->startSequence([window]() {
        window->showMaximized();
    });

    return app.exec();
}