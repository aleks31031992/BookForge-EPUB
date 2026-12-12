#include "book_page.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QFile>
#include <QMultiMap>
#include <QWebEnginePermission>
#include <QWebEngineProfile>
#include <QWebEngineSettings>
#include <QWebEngineUrlRequestInterceptor>
#include <QWebEngineUrlRequestInfo>
#include <QWebEngineUrlRequestJob>
#include <QWebEngineUrlScheme>
#include <QWebEngineDownloadRequest>

#include <exception>

namespace {
constexpr auto schemeName = "bookforge";
constexpr auto hostName = "book";

class OfflineInterceptor final : public QWebEngineUrlRequestInterceptor {
public:
    explicit OfflineInterceptor(QObject *parent) : QWebEngineUrlRequestInterceptor(parent) {}
    void interceptRequest(QWebEngineUrlRequestInfo &info) override {
        const auto url = info.requestUrl();
        const bool internal = url.scheme() == schemeName && url.host() == hostName;
        using Info = QWebEngineUrlRequestInfo;
        const auto type = info.resourceType();
        const bool dataImage = url.scheme() == "data" && type == Info::ResourceTypeImage;
        const bool passive = type == Info::ResourceTypeMainFrame ||
            type == Info::ResourceTypeStylesheet || type == Info::ResourceTypeImage ||
            type == Info::ResourceTypeFontResource || type == Info::ResourceTypeMedia ||
            type == Info::ResourceTypeFavicon;
        info.block(!(dataImage || (internal && passive)));
    }
};
}

void BookSchemeHandler::registerScheme() {
    QWebEngineUrlScheme scheme(schemeName);
    scheme.setSyntax(QWebEngineUrlScheme::Syntax::Host);
    scheme.setFlags(QWebEngineUrlScheme::SecureScheme);
    QWebEngineUrlScheme::registerScheme(scheme);
}

BookSchemeHandler::BookSchemeHandler(QObject *parent) : QWebEngineUrlSchemeHandler(parent) {}

QUrl BookSchemeHandler::urlFor(const QString &path) {
    QUrl url;
    url.setScheme(schemeName);
    url.setHost(hostName);
    url.setPath("/" + path, QUrl::DecodedMode);
    return url;
}

void BookSchemeHandler::setBook(const QString &snapshot, const EpubBook &book) {
    snapshot_ = snapshot;
    types_.clear();
    drafts_.clear();
    for (const auto &r : book.resources) {
        if (r.archivePath.isEmpty()) continue;
        const auto type = r.mediaType.toLatin1();
        // Do not serve executable or arbitrary data as browser content.
        if (type == "application/xhtml+xml" || type == "text/css" ||
            type.startsWith("image/") || type.startsWith("font/") ||
            type == "application/font-sfnt" || type == "application/vnd.ms-opentype" ||
            type == "application/font-woff" || type.startsWith("audio/") ||
            type.startsWith("video/"))
            types_.insert(r.archivePath, type);
    }
}

void BookSchemeHandler::setDraft(const QString &entry, const QByteArray &bytes) {
    drafts_.insert(entry, bytes);
}

void BookSchemeHandler::requestStarted(QWebEngineUrlRequestJob *job) {
    const auto url = job->requestUrl();
    const auto path = url.path(QUrl::FullyDecoded).mid(1);
    const bool fontAsset = !types_.contains(path) &&
        (path == "__bookforge_assets__/GoogleSans.ttf" || path == "__bookforge_assets__/GoogleSans-Italic.ttf");
    if (url.scheme() != schemeName || url.host() != hostName || job->requestMethod() != "GET" ||
        (!types_.contains(path) && !fontAsset)) {
        job->fail(QWebEngineUrlRequestJob::RequestDenied);
        return;
    }
    try {
        QByteArray bytes;
        if(fontAsset) {
            QFile font(QCoreApplication::applicationDirPath()+"/fonts/"+path.section('/',-1));
            if(!font.open(QIODevice::ReadOnly) || font.size()>8*1024*1024) {
                job->fail(QWebEngineUrlRequestJob::UrlNotFound);return;
            }
            bytes=font.readAll();
        } else bytes = drafts_.contains(path) ? drafts_.value(path) : EpubArchive::read(snapshot_, path);
        auto *buffer = new QBuffer(job);
        buffer->setData(bytes);
        buffer->open(QIODevice::ReadOnly);
        QMultiMap<QByteArray, QByteArray> headers;
        headers.insert("Content-Security-Policy",
            "default-src 'none'; script-src 'none'; style-src bookforge: 'unsafe-inline'; "
            "img-src bookforge: data:; font-src bookforge:; media-src bookforge:; "
            "connect-src 'none'; frame-src 'none'; object-src 'none'; form-action 'none'; "
            "base-uri 'none'; worker-src 'none'");
        headers.insert("X-Content-Type-Options", "nosniff");
        headers.insert("Cache-Control", "no-store");
        job->setAdditionalResponseHeaders(headers);
        job->reply(fontAsset?QByteArray("font/ttf"):types_.value(path), buffer);
    } catch (const std::exception &) {
        job->fail(QWebEngineUrlRequestJob::UrlNotFound);
    }
}

QWebEngineProfile *createBookProfile(QObject *parent) {
    // Unnamed profiles are off-the-record; do not share browsing cookies/history.
    auto *profile = new QWebEngineProfile(parent);
    profile->setHttpCacheType(QWebEngineProfile::NoCache);
    profile->setPersistentCookiesPolicy(QWebEngineProfile::NoPersistentCookies);
    profile->setUrlRequestInterceptor(new OfflineInterceptor(profile));
    QObject::connect(profile, &QWebEngineProfile::downloadRequested, profile,
                     [](QWebEngineDownloadRequest *request) { request->cancel(); });
    auto *s = profile->settings();
    // Disable the book's MainWorld; our trusted editor runs in ApplicationWorld.
    s->setAttribute(QWebEngineSettings::JavascriptEnabled, false);
    s->setAttribute(QWebEngineSettings::JavascriptCanOpenWindows, false);
    s->setAttribute(QWebEngineSettings::NavigateOnDropEnabled, false);
    s->setAttribute(QWebEngineSettings::PdfViewerEnabled, false);
    s->setAttribute(QWebEngineSettings::JavascriptCanAccessClipboard, false);
    s->setAttribute(QWebEngineSettings::LocalContentCanAccessRemoteUrls, false);
    s->setAttribute(QWebEngineSettings::LocalContentCanAccessFileUrls, false);
    s->setAttribute(QWebEngineSettings::LocalStorageEnabled, false);
    s->setAttribute(QWebEngineSettings::HyperlinkAuditingEnabled, false);
    s->setAttribute(QWebEngineSettings::PluginsEnabled, false);
    s->setAttribute(QWebEngineSettings::WebGLEnabled, false);
    s->setAttribute(QWebEngineSettings::DnsPrefetchEnabled, false);
    s->setUnknownUrlSchemePolicy(QWebEngineSettings::DisallowUnknownUrlSchemes);
    return profile;
}

BookPage::BookPage(QWebEngineProfile *profile, QObject *parent)
    : QWebEnginePage(profile, parent) {
    connect(this, &QWebEnginePage::permissionRequested, this, [](QWebEnginePermission p) { p.deny(); });
}

void BookPage::loadChapter(const QUrl &url) {
    next_ = url;
    allowNext_ = true;
    load(url);
}

bool BookPage::acceptNavigationRequest(const QUrl &url, NavigationType, bool mainFrame) {
    if (mainFrame && allowNext_ && url == next_) {
        allowNext_ = false;
        return true;
    }
    return false;
}
