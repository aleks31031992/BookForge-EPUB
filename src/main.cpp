#include "app/main_window.h"
#include "editor/book_page.h"

#include <QApplication>
#include <QFile>
#include <QIcon>
#include <QPixmap>
#include <QStandardPaths>
#include <QDir>
#include <QDateTime>
#include <QMutex>
#include <QMutexLocker>
#include <QTextStream>
#include <cstdio>
#include <cstdlib>
#include <QStringConverter>

namespace {
QString logPath;
QMutex logMutex;
void logMessage(QtMsgType type,const QMessageLogContext &,const QString &message){
    QMutexLocker lock(&logMutex);QFile f(logPath);
    if(f.size()>4*1024*1024){QFile::remove(logPath+".old");QFile::rename(logPath,logPath+".old");}
    if(f.open(QIODevice::WriteOnly|QIODevice::Append)){
        QTextStream out(&f);out.setEncoding(QStringConverter::Utf8);
        out<<QDateTime::currentDateTime().toString(Qt::ISODateWithMs)<<" ["<<int(type)<<"] "<<message<<Qt::endl;
    }
    if(type==QtFatalMsg)std::abort();
}
}
int main(int argc, char *argv[]) {
    BookSchemeHandler::registerScheme();
    QApplication app(argc, argv);
    QApplication::setApplicationName("BookForge EPUB");
    QApplication::setOrganizationName("BookForge");
    QApplication::setApplicationVersion(BOOKFORGE_VERSION);
    const auto logs=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/logs";
    if(QDir().mkpath(logs)){logPath=logs+"/bookforge.log";qInstallMessageHandler(logMessage);qInfo("BookForge started");}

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
