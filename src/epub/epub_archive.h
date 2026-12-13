#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

struct EpubResource {
    QString id;
    QString href;
    QString mediaType;
    QString archivePath;
    bool inSpine = false;
    QString properties;
    bool editable() const { return mediaType == "application/xhtml+xml" && !archivePath.isEmpty(); }
    bool sourceEditable() const { return editable() || (mediaType == "text/css" && !archivePath.isEmpty()); }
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
    static bool validMimetype(const QString &filePath);
    static QStringList entryPaths(const QString &filePath);
    static void saveStructure(const QString &source,const QString &destination,const QHash<QString,QByteArray> &changes,const QHash<QString,QByteArray> &additions,const QStringList &removals);
    static QByteArray read(const QString &filePath, const QString &entry);
    static void validateXhtml(const QByteArray &data);
    // Source must be an immutable snapshot. Destination is replaced only after validation.
    static void save(const QString &source, const QString &destination,
                     const QHash<QString, QByteArray> &changes);
};
