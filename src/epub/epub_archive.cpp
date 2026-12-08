#include "epub_archive.h"

#include <QFileInfo>
#include <QFile>
#include <QDir>
#include <QHash>
#include <QSet>
#include <QXmlStreamReader>
#include <QUrl>

#include <zip.h>

#include <memory>
#include <stdexcept>
#include <string>

namespace {
constexpr zip_uint64_t kMaxXmlBytes = 16 * 1024 * 1024;
constexpr zip_uint64_t kMaxResourceBytes = 64 * 1024 * 1024;
using ZipPtr = std::unique_ptr<zip_t, decltype(&zip_discard)>;

QByteArray readEntry(zip_t *archive, const QString &path, zip_uint64_t maxBytes = kMaxXmlBytes) {
    const QByteArray utf8 = path.toUtf8();
    zip_int64_t index = zip_name_locate(archive, utf8.constData(), ZIP_FL_ENC_GUESS);
    if (index < 0) throw std::runtime_error("EPUB entry not found");

    zip_stat_t stat;
    zip_stat_init(&stat);
    if (zip_stat_index(archive, static_cast<zip_uint64_t>(index), 0, &stat) != 0 ||
        stat.size > maxBytes) {
        throw std::runtime_error("EPUB metadata entry is too large or unreadable");
    }

    zip_file_t *raw = zip_fopen_index(archive, static_cast<zip_uint64_t>(index), 0);
    if (!raw) throw std::runtime_error("Cannot read EPUB metadata entry");
    std::unique_ptr<zip_file_t, decltype(&zip_fclose)> file(raw, &zip_fclose);
    QByteArray data;
    data.resize(static_cast<qsizetype>(stat.size));
    zip_int64_t total = 0;
    while (total < static_cast<zip_int64_t>(stat.size)) {
        const zip_int64_t n = zip_fread(file.get(), data.data() + total,
                                        stat.size - static_cast<zip_uint64_t>(total));
        if (n <= 0) throw std::runtime_error("Truncated EPUB metadata entry");
        total += n;
    }
    return data;
}

ZipPtr openArchive(const QString &filePath) {
#ifdef _WIN32
    // The narrow zip_open() path is not reliable for Unicode Windows paths.
    // Open the file through libzip's native UTF-16 source API instead.
    const std::wstring widePath = filePath.toStdWString();
    zip_error_t error;
    zip_error_init(&error);
    zip_source_t *source = zip_source_win32w_create(widePath.c_str(), 0, -1, &error);
    if (!source) {
        const char *details = zip_error_strerror(&error);
        const std::string message = details ? details : "unknown libzip error";
        zip_error_fini(&error);
        throw std::runtime_error("Cannot access EPUB file: " + message);
    }

    zip_t *raw = zip_open_from_source(source, ZIP_RDONLY, &error);
    if (!raw) {
        const char *details = zip_error_strerror(&error);
        const std::string message = details ? details : "unknown libzip error";
        zip_source_free(source);
        zip_error_fini(&error);
        throw std::runtime_error("Cannot open EPUB ZIP archive: " + message);
    }
    zip_error_fini(&error);
    return ZipPtr(raw, &zip_discard);
#else
    int error = 0;
    const QByteArray nativePath = QFile::encodeName(filePath);
    zip_t *raw = zip_open(nativePath.constData(), ZIP_RDONLY, &error);
    if (!raw) {
        throw std::runtime_error("Cannot open EPUB ZIP archive (libzip error " +
                                 std::to_string(error) + ")");
    }
    return ZipPtr(raw, &zip_discard);
#endif
}

QString resolvePackagePath(QString path) {
    path = QDir::cleanPath(path);
    if (path == "." || path.startsWith("../") || path == ".." ||
        path.startsWith('/') || path.contains(':'))
        throw std::runtime_error("Unsafe path in EPUB package");
    return path;
}

QString resolveManifestHref(const QString &packagePath, const QString &href) {
    const QString encodedPath = href.section('#', 0, 0).section('?', 0, 0);
    const QString path = QUrl::fromPercentEncoding(encodedPath.toUtf8());
    if (path.startsWith('/') || path.contains(':'))
        throw std::runtime_error("Unsafe resource path in EPUB package");
    const QString packageDirectory = QFileInfo(packagePath).path();
    return resolvePackagePath(QDir(packageDirectory == "." ? QString() : packageDirectory)
                                  .filePath(path));
}
}

EpubBook EpubArchive::inspect(const QString &filePath) {
    ZipPtr archive = openArchive(filePath);

    const QByteArray container = readEntry(archive.get(), "META-INF/container.xml");
    QXmlStreamReader containerXml(container);
    QString packagePath;
    while (!containerXml.atEnd()) {
        containerXml.readNext();
        if (containerXml.isStartElement() && containerXml.name() == "rootfile") {
            packagePath = resolvePackagePath(containerXml.attributes().value("full-path").toString());
            break;
        }
    }
    if (containerXml.hasError() || packagePath.isEmpty())
        throw std::runtime_error("Invalid EPUB container.xml");

    const QByteArray opf = readEntry(archive.get(), packagePath);
    QXmlStreamReader xml(opf);
    EpubBook book;
    book.packagePath = packagePath;
    QSet<QString> spineIds;
    enum class Section { None, Metadata, Manifest, Spine } section = Section::None;

    while (!xml.atEnd()) {
        xml.readNext();
        const QString name = xml.name().toString();
        if (xml.isEndElement() && (name == "metadata" || name == "manifest" || name == "spine")) {
            section = Section::None;
            continue;
        }
        if (!xml.isStartElement()) continue;
        if (name == "metadata") { section = Section::Metadata; continue; }
        if (name == "manifest") { section = Section::Manifest; continue; }
        if (name == "spine") { section = Section::Spine; continue; }
        const auto attrs = xml.attributes();
        if (section == Section::Metadata && name == "title") book.title = xml.readElementText();
        else if (section == Section::Metadata && name == "creator") book.creator = xml.readElementText();
        else if (section == Section::Manifest && name == "item") {
            EpubResource resource;
            resource.id = attrs.value("id").toString();
            resource.href = attrs.value("href").toString();
            resource.mediaType = attrs.value("media-type").toString();
            if (!resource.id.isEmpty() && !resource.href.isEmpty()) {
                resource.archivePath = resolveManifestHref(packagePath, resource.href);
                book.resources.push_back(resource);
            }
        } else if (section == Section::Spine && name == "itemref") {
            const QString id = attrs.value("idref").toString();
            spineIds.insert(id);
            book.readingOrder.push_back(id);
        }
    }
    if (xml.hasError()) throw std::runtime_error("Invalid OPF package document");
    for (auto &resource : book.resources) resource.inSpine = spineIds.contains(resource.id);
    return book;
}
QByteArray EpubArchive::readResource(const QString &filePath, const QString &archivePath) {
    const QString safePath = resolvePackagePath(archivePath);
    ZipPtr archive = openArchive(filePath);
    return readEntry(archive.get(), safePath, kMaxResourceBytes);
}

void EpubArchive::writeResource(const QString &filePath, const QString &archivePath,
                                const QByteArray &contents) {
    if (static_cast<quint64>(contents.size()) > kMaxResourceBytes)
        throw std::runtime_error("EPUB resource is too large to edit");
    const QString safePath = resolvePackagePath(archivePath);

    // libzip expects host file names in UTF-8 on Windows.
    int error = 0;
#ifdef _WIN32
    const QByteArray nativePath = filePath.toUtf8();
#else
    const QByteArray nativePath = QFile::encodeName(filePath);
#endif
    zip_t *raw = zip_open(nativePath.constData(), 0, &error);
    if (!raw) {
        throw std::runtime_error("Cannot open EPUB for editing (libzip error " +
                                 std::to_string(error) + ")");
    }
    ZipPtr archive(raw, &zip_discard);

    const QByteArray utf8Name = safePath.toUtf8();
    const zip_int64_t index = zip_name_locate(archive.get(), utf8Name.constData(),
                                               ZIP_FL_ENC_GUESS);
    if (index < 0)
        throw std::runtime_error("EPUB chapter to edit was not found");

    zip_source_t *source = zip_source_buffer(archive.get(), contents.constData(),
                                              static_cast<zip_uint64_t>(contents.size()), 0);
    if (!source)
        throw std::runtime_error("Cannot prepare the edited EPUB chapter");
    if (zip_file_replace(archive.get(), static_cast<zip_uint64_t>(index), source, 0) != 0) {
        zip_source_free(source);
        throw std::runtime_error("Cannot replace the EPUB chapter");
    }

    zip_t *toClose = archive.release();
    if (zip_close(toClose) != 0) {
        const char *details = zip_strerror(toClose);
        const std::string message = details ? details : "unknown libzip error";
        zip_discard(toClose);
        throw std::runtime_error("Cannot save EPUB archive: " + message);
    }
}
