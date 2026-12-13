#pragma once
#include "epub_archive.h"
#include "book_tools.h"
#include <QHash>
#include <QVariantList>
#include <QVariantMap>
#include <functional>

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
Edit renameResource(const QString &snapshot,const QString &entry,const QString &newName);
Edit renameResources(const QString &snapshot,const QString &entry,const QHash<QString,QString> &newNames);
Edit removeResources(const QString &snapshot,const QString &entry,const QStringList &paths);
Edit elementProperties(const QString &snapshot,const QString &entry,const QVariantList &path,const QString &tag,const QVariantMap &properties);
Edit addImage(const QString &snapshot,const QString &entry,const QString &name,const QByteArray &bytes,const QString &mime);
Edit globalStyles(const QString &snapshot,const QString &entry);
Edit globalRule(const QString &snapshot,const QString &entry,const QString &from,const QString &selector,QList<BookTools::CssProperty> props,bool remove);
struct Target {QString tag,title,id;QVariantList path;};
QList<Target> linkTargets(const QByteArray &xhtml);
QByteArray ensureAnchor(const QByteArray &xhtml,const Target &target,const QString &id);
QHash<QString,QByteArray> navigation(const EpubBook &book,const std::function<QByteArray(const QString &)> &read,bool enabled);
QList<QPair<int,QString>> headings(const QByteArray &xhtml);
}
