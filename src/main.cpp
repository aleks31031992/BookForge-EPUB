#include "app/main_window.h"

#include <QApplication>

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    QApplication::setApplicationName("BookForge EPUB");
    QApplication::setOrganizationName("BookForge");

    MainWindow window;
    window.show();
    if (argc > 1) {
        window.openEpub(QString::fromLocal8Bit(argv[1]));
    }
    return app.exec();
}

