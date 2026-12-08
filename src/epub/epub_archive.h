#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

struct EpubResource {
    QString id;
    QString href;
    QString archivePath;
    QString mediaType;
    bool inSpine = false;
};

struct EpubBook {
    QString title;
    QString creator;
    QString packagePath;
    QVector<EpubResource> resources;
    QStringList readingOrder;
};

class EpubArchive {
public:
    static EpubBook inspect(const QString &filePath);
    static QByteArray readResource(const QString &filePath, const QString &archivePath);
    static void writeResource(const QString &filePath, const QString &archivePath,
                              const QByteArray &contents);
};
