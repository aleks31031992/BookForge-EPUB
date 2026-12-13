#include "epub_archive.h"
#include "book_tools.h"

#include <QFileInfo>
#include <QFile>
#include <QDir>
#include <QHash>
#include <QSet>
#include <QXmlStreamReader>
#include <QRegularExpression>
#include <QUrl>
#include <QSaveFile>
#include <QStringDecoder>
#include <QTemporaryDir>
#include <algorithm>
#include <array>
#include <cstring>

#include <zip.h>

#include <memory>
#include <stdexcept>

namespace {
constexpr zip_uint64_t kMaxXmlBytes = 16 * 1024 * 1024;
constexpr zip_uint64_t kMaxResourceBytes = 128 * 1024 * 1024;
using ZipPtr = std::unique_ptr<zip_t, decltype(&zip_discard)>;

ZipPtr openZip(const QString &path, int flags) {
#ifdef Q_OS_WIN
    zip_error_t error;
    zip_error_init(&error);
    const auto wide = path.toStdWString();
    auto *source = zip_source_win32w_create(wide.c_str(), 0, -1, &error);
    auto *raw = source ? zip_open_from_source(source, flags, &error) : nullptr;
    if (source && !raw) zip_source_free(source);
    zip_error_fini(&error);
#else
    int error = 0;
    auto *raw = zip_open(QFile::encodeName(path).constData(), flags, &error);
#endif
    if (!raw) throw std::runtime_error("Cannot open EPUB ZIP archive");
    return ZipPtr(raw, &zip_discard);
}

QByteArray readEntry(zip_t *archive, const QString &path, zip_uint64_t limit = kMaxXmlBytes) {
    const QByteArray utf8 = path.toUtf8();
    zip_int64_t index = zip_name_locate(archive, utf8.constData(), ZIP_FL_ENC_GUESS);
    if (index < 0) throw std::runtime_error("EPUB entry not found");

    zip_stat_t stat;
    zip_stat_init(&stat);
    if (zip_stat_index(archive, static_cast<zip_uint64_t>(index), 0, &stat) != 0 ||
        stat.size > limit) {
        throw std::runtime_error("EPUB resource is too large or unreadable");
    }

    zip_file_t *raw = zip_fopen_index(archive, static_cast<zip_uint64_t>(index), 0);
    if (!raw) throw std::runtime_error("Cannot read EPUB resource");
    std::unique_ptr<zip_file_t, decltype(&zip_fclose)> file(raw, &zip_fclose);
    QByteArray data;
    data.resize(static_cast<qsizetype>(stat.size));
    zip_int64_t total = 0;
    while (total < static_cast<zip_int64_t>(stat.size)) {
        const zip_int64_t n = zip_fread(file.get(), data.data() + total,
                                        stat.size - static_cast<zip_uint64_t>(total));
        if (n <= 0) throw std::runtime_error("Truncated EPUB resource");
        total += n;
    }
    char extra;
    if (zip_fread(file.get(), &extra, 1) != 0)
        throw std::runtime_error("EPUB resource failed integrity check");
    return data;
}

QString resolvePackagePath(QString path) {
    path = QDir::cleanPath(path);
    if (path.isEmpty() || path == "." || path == ".." || path.startsWith("../") || path.startsWith('/') || path.contains(':') || path.contains('\\'))
        throw std::runtime_error("Unsafe OPF path in EPUB container");
    return path;
}
}

EpubBook EpubArchive::inspect(const QString &filePath) {
    auto archive = openZip(filePath, ZIP_RDONLY);

    const QByteArray container = readEntry(archive.get(), "META-INF/container.xml");
    QXmlStreamReader containerXml(container);
    QString packagePath;
    while (!containerXml.atEnd()) {
        containerXml.readNext();
        if (packagePath.isEmpty() && containerXml.isStartElement() && containerXml.name() == "rootfile") {
            packagePath = resolvePackagePath(containerXml.attributes().value("full-path").toString());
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
            resource.properties = attrs.value("properties").toString();
            const QUrl href(resource.href, QUrl::StrictMode);
            if (href.isValid() && href.isRelative() && href.authority().isEmpty() &&
                !href.path().startsWith('/') && !href.hasQuery()) {
                const QString dir = QFileInfo(packagePath).path();
                try {
                    resource.archivePath = resolvePackagePath(dir + "/" + href.path(QUrl::FullyDecoded));
                } catch (const std::exception &) {
                    // Invalid/external manifest references remain visible but cannot be loaded.
                }
            }
            if (!resource.id.isEmpty() && !resource.href.isEmpty()) {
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

QByteArray EpubArchive::read(const QString &filePath, const QString &entry) {
    auto archive = openZip(filePath, ZIP_RDONLY);
    return readEntry(archive.get(), resolvePackagePath(entry), kMaxResourceBytes);
}

void EpubArchive::validateXhtml(const QByteArray &data) {
    if (data.isEmpty() || static_cast<zip_uint64_t>(data.size()) > kMaxXmlBytes)
        throw std::runtime_error("XHTML chapter exceeds 16 MiB or is empty");
    QXmlStreamReader xml(data);
    bool root = false, body = false, head = false;
    int depth = 0;
    constexpr auto xhtml = "http://www.w3.org/1999/xhtml";
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement()) {
            ++depth;
            if (depth == 1) {
                root = xml.name() == "html" && xml.namespaceUri() == xhtml;
                if (!root) throw std::runtime_error("Expected XHTML html root");
            }
            if (depth == 2 && xml.name() == "body" && xml.namespaceUri() == xhtml) body = true;
            if (depth == 2 && xml.name() == "head" && xml.namespaceUri() == xhtml) head = true;
        } else if (xml.isEndElement()) {
            --depth;
        }
    }
    if (xml.hasError() || !root || !body || !head)
        throw std::runtime_error("Invalid XHTML chapter; no changes written");
}

namespace {
// Compare raw compressed entry contents, not merely filenames or CRC values.
void verifyUnchanged(zip_t *before, zip_t *after, zip_uint64_t i, zip_uint64_t j) {
    zip_stat_t a{}, b{};
    if (zip_stat_index(before, i, 0, &a) || zip_stat_index(after, j, 0, &b) ||
        std::strcmp(a.name, b.name) || a.size != b.size || a.crc != b.crc ||
        a.comp_method != b.comp_method || a.comp_size != b.comp_size ||
        a.encryption_method != b.encryption_method)
        throw std::runtime_error("An untouched EPUB resource did not survive unchanged");

    using File = std::unique_ptr<zip_file_t, decltype(&zip_fclose)>;
    const zip_flags_t flags = ZIP_FL_COMPRESSED | (a.encryption_method == ZIP_EM_NONE ? 0 : ZIP_FL_ENCRYPTED);
    File left(zip_fopen_index(before, i, flags), &zip_fclose);
    File right(zip_fopen_index(after, j, flags), &zip_fclose);
    if (!left || !right) throw std::runtime_error("Cannot verify original ZIP resource");
    std::array<char, 64 * 1024> x{}, y{};
    zip_uint64_t total = 0;
    while (true) {
        const auto n = zip_fread(left.get(), x.data(), x.size());
        const auto m = zip_fread(right.get(), y.data(), y.size());
        if (n < 0 || n != m || std::memcmp(x.data(), y.data(), static_cast<size_t>(n)))
            throw std::runtime_error("Untouched compressed ZIP resource changed");
        if (!n) break;
        total += static_cast<zip_uint64_t>(n);
    }
    if (total != a.comp_size)
        throw std::runtime_error("Could not verify the complete compressed ZIP resource");
}
}


QByteArray normalizeExportXhtml(QByteArray data) {
    QString text = QString::fromUtf8(data);
    if (!text.left(512).contains("<!DOCTYPE", Qt::CaseInsensitive)) {
        const QString doctype = "<!DOCTYPE html PUBLIC \\\"-//W3C//DTD XHTML 1.1//EN\\\" \\\"http://www.w3.org/TR/xhtml11/DTD/xhtml11.dtd\\\">\\n";
        text.replace("<?xml version=\\\"1.0\\\" encoding=\\\"UTF-8\\\"?>", "<?xml version=\\\"1.0\\\" encoding=\\\"UTF-8\\\"?>\\n" + doctype);
    }
    text.replace(QRegularExpression("<p\\\\b[^>]*>\\\\s*<ul\\\\b", QRegularExpression::CaseInsensitiveOption), "<ul");
    text.replace(QRegularExpression("</ul>\\\\s*</p>", QRegularExpression::CaseInsensitiveOption), "</ul>");
    text.replace(QRegularExpression("(<meta\\\\b[^>]*name=\\\"viewport\\\"[^>]*content=\\\"[^\\\"]*width=)-\\\\d+", QRegularExpression::CaseInsensitiveOption), "\\\\1device-width");
    text.replace(QRegularExpression("(<meta\\\\b[^>]*content=\\\"[^\\\"]*width=)-\\\\d+([^\\\"]*\\\"[^>]*name=\\\"viewport\\\")", QRegularExpression::CaseInsensitiveOption), "\\\\1device-width\\\\2");
    return text.toUtf8();
}

void EpubArchive::save(const QString &source, const QString &destination,
                       const QHash<QString, QByteArray> &changes) {
    const QString sourceName = QFileInfo(source).absoluteFilePath();
    if (sourceName == QFileInfo(destination).absoluteFilePath())
        throw std::runtime_error("Destination must not be the private source snapshot");
    auto original = openZip(source, ZIP_RDONLY);
    if (!changes.isEmpty() && zip_name_locate(original.get(), "META-INF/signatures.xml", 0) >= 0)
        throw std::runtime_error("Editing signed EPUBs is not supported");
    // libzip updates a private copy; it never writes to the opened book.
    QTemporaryDir work;
    if (!work.isValid()) throw std::runtime_error("Cannot create a temporary directory");
    const QString staging = work.filePath("book.epub");
    if (!QFile::copy(source, staging)) throw std::runtime_error("Cannot stage EPUB");
    if (!changes.isEmpty()) {
        const auto book = inspect(source);
        auto archive = openZip(staging, 0);
        QHash<QString, QByteArray> normalizedChanges = changes;
        for (auto it = normalizedChanges.begin(); it != normalizedChanges.end(); ++it) {
            if (it.key().endsWith(".xhtml", Qt::CaseInsensitive) || it.key().endsWith(".html", Qt::CaseInsensitive))
                it.value() = normalizeExportXhtml(it.value());
            const auto allowed = std::find_if(book.resources.cbegin(), book.resources.cend(),
                [&](const EpubResource &r) { return r.sourceEditable() && r.archivePath == it.key(); });
            if (it.key() == book.packagePath) BookTools::validateMetadataChange(readEntry(original.get(),book.packagePath),it.value());
            else if (allowed == book.resources.cend()) throw std::runtime_error("Only XHTML, CSS and OPF metadata can be written");
            else if (allowed->editable()) validateXhtml(it.value());
            else {
                QStringDecoder decoder(QStringDecoder::Utf8);
                const QString decoded = decoder.decode(it.value());
                if (it.value().size() > kMaxXmlBytes || decoder.hasError() || decoded.contains(QChar(0)))
                    throw std::runtime_error("CSS must be valid UTF-8 and at most 16 MiB");
            }
            auto name = it.key().toUtf8();
            const auto index = zip_name_locate(archive.get(), name.constData(), 0);
            if (index < 0) throw std::runtime_error("Changed chapter is missing from archive");
            zip_stat_t stat{};
            if (zip_stat_index(archive.get(), index, 0, &stat) ||
                stat.encryption_method != ZIP_EM_NONE)
                throw std::runtime_error("Cannot edit an encrypted chapter");
            auto *data = zip_source_buffer(archive.get(), it.value().constData(), it.value().size(), 0);
            if (!data) throw std::runtime_error("Cannot stage changed chapter");
            if (zip_file_replace(archive.get(), index, data, 0)) {
                zip_source_free(data);
                throw std::runtime_error("Cannot replace EPUB chapter");
            }
        }
        auto *raw = archive.release();
        if (zip_close(raw)) {
            zip_discard(raw);
            throw std::runtime_error("Cannot finalize temporary EPUB");
        }
    }
    auto result = openZip(staging, ZIP_RDONLY | ZIP_CHECKCONS);
    zip_stat_t mime{};
    if (zip_stat_index(result.get(), 0, 0, &mime) || QString::fromUtf8(mime.name) != "mimetype" ||
        mime.comp_method != ZIP_CM_STORE || readEntry(result.get(), "mimetype") != "application/epub+zip")
        throw std::runtime_error("EPUB must have an uncompressed first mimetype entry");
    if (zip_get_num_entries(original.get(), 0) != zip_get_num_entries(result.get(), 0))
        throw std::runtime_error("EPUB member count changed unexpectedly");
    for (zip_int64_t i = 0, count = zip_get_num_entries(original.get(), 0); i < count; ++i) {
        const QString name = QString::fromUtf8(zip_get_name(original.get(), i, 0));
        if (!normalizedChanges.contains(name)) verifyUnchanged(original.get(), result.get(), i, i);
        else if (readEntry(result.get(), name) != normalizedChanges.value(name))
            throw std::runtime_error("Edited chapter failed verification");
    }
    inspect(staging);
    result.reset();
    QFile input(staging);
    QSaveFile output(destination);
    output.setDirectWriteFallback(false);
    if (!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly))
        throw std::runtime_error("Cannot open destination for atomic saving");
    while (!input.atEnd()) {
        const QByteArray chunk = input.read(256 * 1024);
        if (chunk.isEmpty() || output.write(chunk) != chunk.size())
            throw std::runtime_error("Failed to write EPUB; original left unchanged");
    }
    if (input.error() != QFileDevice::NoError || !output.commit())
        throw std::runtime_error("Cannot commit EPUB; original left unchanged");
}


bool EpubArchive::validMimetype(const QString &filePath){
    auto zip=openZip(filePath,ZIP_RDONLY);zip_stat_t stat{};
    return !zip_stat_index(zip.get(),0,0,&stat)&&stat.name&&QByteArray(stat.name)=="mimetype"&&stat.comp_method==ZIP_CM_STORE&&readEntry(zip.get(),"mimetype")=="application/epub+zip";
}
QStringList EpubArchive::entryPaths(const QString &filePath) {
    auto archive=openZip(filePath,ZIP_RDONLY);QStringList out;
    for(zip_int64_t i=0,n=zip_get_num_entries(archive.get(),0);i<n;++i){
        const auto *name=zip_get_name(archive.get(),i,0);if(!name)throw std::runtime_error("Cannot enumerate EPUB");out.append(QString::fromUtf8(name));
    }return out;
}
void EpubArchive::saveStructure(const QString &source,const QString &destination,
    const QHash<QString,QByteArray> &changes,const QHash<QString,QByteArray> &additions,const QStringList &removals) {
    if(QFileInfo(source).absoluteFilePath()==QFileInfo(destination).absoluteFilePath()||QFileInfo::exists(destination))
        throw std::runtime_error("Structural edit requires a new private snapshot");
    auto original=openZip(source,ZIP_RDONLY);const auto oldBook=inspect(source);
    if(zip_name_locate(original.get(),"META-INF/signatures.xml",0)>=0)
        throw std::runtime_error("Signed EPUBs cannot be structurally edited");
    if(!changes.contains(oldBook.packagePath))throw std::runtime_error("Structural edit requires an updated OPF");
    QSet<QString> authorized;for(const auto &r:oldBook.resources)if(!r.archivePath.isEmpty())authorized.insert(r.archivePath);
    QTemporaryDir staging;if(!staging.isValid())throw std::runtime_error("Cannot stage structural edit");
    const auto target=staging.filePath("next.epub");
    if(!QFile::copy(source,target))throw std::runtime_error("Cannot copy EPUB snapshot");
    auto archive=openZip(target,0);
    auto replace=[&](const QString &name,const QByteArray &bytes,bool add){
        if(resolvePackagePath(name)!=name||bytes.size()>kMaxResourceBytes||name=="mimetype"||name.startsWith("META-INF/"))
            throw std::runtime_error("Invalid structural resource");
        if(!add&&name!=oldBook.packagePath&&!authorized.contains(name))throw std::runtime_error("Cannot replace non-manifest resource");
        if(name.endsWith(".xhtml",Qt::CaseInsensitive)||name.endsWith(".html",Qt::CaseInsensitive))validateXhtml(bytes);
        auto key=name.toUtf8();auto index=zip_name_locate(archive.get(),key.constData(),0);
        if(add?index>=0:index<0)throw std::runtime_error("Structural resource collision or missing file");
        if(!add){zip_stat_t stat{};if(zip_stat_index(archive.get(),index,0,&stat)||stat.encryption_method!=ZIP_EM_NONE)throw std::runtime_error("Cannot edit encrypted resource");}
        auto *data=zip_source_buffer(archive.get(),bytes.constData(),bytes.size(),0);if(!data)throw std::runtime_error("Cannot stage structural resource");
        const auto rc=add?zip_file_add(archive.get(),key.constData(),data,ZIP_FL_ENC_UTF_8):zip_file_replace(archive.get(),index,data,0);
        if(rc<0){zip_source_free(data);throw std::runtime_error("Cannot write structural resource");}
    };
    for(auto it=changes.cbegin();it!=changes.cend();++it)replace(it.key(),it.value(),false);
    for(auto it=additions.cbegin();it!=additions.cend();++it)replace(it.key(),it.value(),true);
    for(const auto &name:removals){
        if(!authorized.contains(name)||changes.contains(name)||additions.contains(name)||name==oldBook.packagePath)throw std::runtime_error("Invalid resource removal");
        auto index=zip_name_locate(archive.get(),name.toUtf8().constData(),0);zip_stat_t stat{};
        if(index<0||zip_stat_index(archive.get(),index,0,&stat)||stat.encryption_method!=ZIP_EM_NONE||zip_delete(archive.get(),index))throw std::runtime_error("Cannot delete structural resource");
    }
    auto raw=archive.release();if(zip_close(raw)){zip_discard(raw);throw std::runtime_error("Cannot finalize structural edit");}
    auto result=openZip(target,ZIP_RDONLY|ZIP_CHECKCONS);auto model=inspect(target);QSet<QString> ids,paths;
    for(const auto &r:model.resources){
        if(ids.contains(r.id))throw std::runtime_error("Duplicate manifest ID");
        ids.insert(r.id);if(r.archivePath.isEmpty())continue;
        if(paths.contains(r.archivePath)||zip_name_locate(result.get(),r.archivePath.toUtf8().constData(),0)<0)
            throw std::runtime_error("Invalid manifest resource after structural edit");
        paths.insert(r.archivePath);
    }
    for(const auto &id:model.readingOrder)if(!ids.contains(id))throw std::runtime_error("Spine refers to missing manifest item");
    for(const auto &name:additions.keys())if(!paths.contains(name))throw std::runtime_error("Added resource not in manifest");
    for(const auto &name:removals)if(paths.contains(name))throw std::runtime_error("Removed resource still in manifest");
    for(zip_int64_t i=0,n=zip_get_num_entries(original.get(),0);i<n;++i){
        QString name=QString::fromUtf8(zip_get_name(original.get(),i,0));
        auto j=zip_name_locate(result.get(),name.toUtf8().constData(),0);
        if(removals.contains(name)){if(j>=0)throw std::runtime_error("Removed resource remains");continue;}
        if(j<0)throw std::runtime_error("Untouched resource missing");
        if(changes.contains(name)){if(readEntry(result.get(),name,kMaxResourceBytes)!=changes.value(name))throw std::runtime_error("Structural resource verification failed");}
        else verifyUnchanged(original.get(),result.get(),i,j);
    }
    for(auto it=additions.cbegin();it!=additions.cend();++it)if(readEntry(result.get(),it.key(),kMaxResourceBytes)!=it.value())throw std::runtime_error("New resource verification failed");
    if(readEntry(result.get(),"mimetype")!="application/epub+zip"||QString::fromUtf8(zip_get_name(result.get(),0,0))!="mimetype")throw std::runtime_error("Bad EPUB mimetype");
    result.reset();if(!QFile::copy(target,destination))throw std::runtime_error("Cannot retain validated structural snapshot");
}
