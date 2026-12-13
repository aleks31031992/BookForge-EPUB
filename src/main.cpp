#include "app/main_window.h"
#include "editor/book_page.h"

#include <QApplication>
#include <QFile>
#include <QIcon>
#include <QPixmap>

int main(int argc, char *argv[]) {
    BookSchemeHandler::registerScheme();
    QApplication app(argc, argv);
    QApplication::setApplicationName("BookForge EPUB");
    QApplication::setOrganizationName("BookForge");
    QApplication::setApplicationVersion(BOOKFORGE_VERSION);

    QFile iconData(":/branding/bookforge.png.b64");
    if (iconData.open(QIODevice::ReadOnly)) {
        QPixmap logo;
        if (logo.loadFromData(QByteArray::fromBase64(iconData.readAll()),"PNG"))
            app.setWindowIcon(QIcon(logo));
    }
    MainWindow window;
    window.show();
    if (argc > 1) {
        window.openEpub(QString::fromLocal8Bit(argv[1]));
    }
    return app.exec();
}
