#pragma once
#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QRegularExpression>
#include <QDomDocument>

namespace BookTools {
struct MetadataField {
    QString name;
    QString value;
    QString details;
    bool editable = true;
    int index = -1;
};
QList<MetadataField> metadata(const QByteArray &opf);
QByteArray editMetadata(const QByteArray &opf, const QList<MetadataField> &fields);
void validateMetadataChange(const QByteArray &original, const QByteArray &edited);

QByteArray compactNamespaces(const QByteArray &raw);
QString decodeText(const QByteArray &data);
QByteArray encodeText(QString text, bool xhtml);
struct Match {
    int segment = 0;
    int offset = 0;
    int length = 0;
    QString matched;
    QString excerpt;
    QString replacement;
};
QRegularExpression expression(const QString &pattern, bool regex, bool matchCase, bool wholeWord);
QList<Match> find(const QStringList &segments, const QRegularExpression &re, const QString &replacement, bool regex, int limit = 20000);
// Text segments run across inline formatting but stop at block boundaries.
QStringList visualSegments(const QByteArray &xhtml);
QByteArray replaceVisual(const QByteArray &xhtml, const QList<Match> &matches);
QString replaceSource(QString text, const QList<Match> &matches);
struct CssRule {
    QString selector;
    int start = 0;
    int open = 0;
    int close = 0;
    bool editable = false;
};
struct CssProperty { QString name; QString value; };
QList<CssRule> cssRules(const QString &css);
QList<CssProperty> cssProperties(const QString &body);
QString rewriteCssRule(const QString &css, const CssRule &rule, const QString &selector, const QList<CssProperty> &properties);
QString newCssRule(const QString &css, const QString &selector, const QList<CssProperty> &properties);
}
