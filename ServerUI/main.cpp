#include "MainWindow.h"

#include <QApplication>

int main(int argc, char* argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("LabRemoteConsole"));
    app.setOrganizationName(QStringLiteral("MySocketLab"));

    MainWindow window;
    window.show();
    return app.exec();
}
