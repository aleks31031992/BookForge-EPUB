#include "app/main_window.h"
#include "app/command_line.h"

#include <QApplication>

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("BookForge EPUB");
    QApplication::setOrganizationName("BookForge");

    MainWindow window;
    window.show();
    const QStringList inputFiles = inputFileArguments(QApplication::arguments());
    for (const QString &path : inputFiles) {
        window.openEpub(path);
    }
    return app.exec();
}
