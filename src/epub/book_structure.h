#pragma once
#include "epub_archive.h"
#include <QHash>
#include <QVariantList>

namespace BookStructure {
struct Edit {
    QHash<QString,QByteArray> changes, additions;
    QStringList removals;
    QString target; // open this chapter after committing the private snapshot
    QString resource; // newly created resource, if applicable
};
struct Issue { bool error; QString path,message; };
QList<Issue> validate(const QString &snapshot);
QString relativeUrl(const QString &from,const QString &to,const QString &fragment={});
Edit split(const QString &snapshot,const QString &entry,const QVariantList &elementPath,const QString &tag);
Edit merge(const QString &snapshot,const QString &first,const QString &second);
Edit addImage(const QString &snapshot,const QString &entry,const QString &name,const QByteArray &bytes,const QString &mime);
Edit globalStyles(const QString &snapshot,const QString &entry);
QList<QPair<int,QString>> headings(const QByteArray &xhtml);
}
