#pragma once

#include <QByteArray>
#include <QHash>
#include <QUrl>
#include <QWebEnginePage>
#include <QWebEngineUrlSchemeHandler>

#include "../epub/epub_archive.h"

class QWebEngineProfile;
class QWebEngineUrlRequestJob;

class BookSchemeHandler final : public QWebEngineUrlSchemeHandler {
public:
    explicit BookSchemeHandler(QObject *parent = nullptr);
    static void registerScheme();
    static QUrl urlFor(const QString &archivePath);
    void setBook(const QString &snapshot, const EpubBook &book);
    void setDraft(const QString &entry, const QByteArray &bytes);
    void requestStarted(QWebEngineUrlRequestJob *job) override;

private:
    QString snapshot_;
    QHash<QString, QByteArray> types_;
    QHash<QString, QByteArray> drafts_;
};

class BookPage final : public QWebEnginePage {
public:
    BookPage(QWebEngineProfile *profile, QObject *parent = nullptr);
    void loadChapter(const QUrl &url);

protected:
    bool acceptNavigationRequest(const QUrl &url, NavigationType type, bool isMainFrame) override;
    QWebEnginePage *createWindow(WebWindowType) override { return nullptr; }
    QStringList chooseFiles(FileSelectionMode, const QStringList &, const QStringList &) override { return {}; }

private:
    QUrl next_;
    bool allowNext_ = false;
};

QWebEngineProfile *createBookProfile(QObject *parent);
