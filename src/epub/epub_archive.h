#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

struct EpubResource {
    QString id;
    QString href;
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
};

