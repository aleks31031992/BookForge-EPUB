#include "app/main_window.h"
#include "editor/book_page.h"

#include <QApplication>

int main(int argc, char *argv[]) {
    BookSchemeHandler::registerScheme();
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
