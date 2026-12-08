#include "../src/app/command_line.h"
#include "../src/epub/epub_archive.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include <zip.h>

namespace {
bool addEntry(zip_t *archive, const char *name, const QByteArray &contents) {
    zip_source_t *source = zip_source_buffer(archive, contents.constData(),
                                             static_cast<zip_uint64_t>(contents.size()), 0);
    if (!source) return false;
    if (zip_file_add(archive, name, source, ZIP_FL_ENC_UTF_8) < 0) {
        zip_source_free(source);
        return false;
    }
    return true;
}
}

class CommandLineTest : public QObject {
    Q_OBJECT

private slots:
    void noInputFiles() {
        QCOMPARE(inputFileArguments({QStringLiteral("BookForgeEPUB.exe")}), QStringList{});
    }

    void preservesQuotedUnicodePath() {
        const QString path = QString::fromUtf8("C:/Books/Книга с пробелами.epub");
        QCOMPARE(inputFileArguments({QStringLiteral("BookForgeEPUB.exe"), path}), QStringList{path});
    }

    void acceptsMultipleFiles() {
        const QStringList paths{
            QStringLiteral("C:/Books/one.epub"),
            QString::fromUtf8("D:/Книги/two book.epub")
        };
        QCOMPARE(inputFileArguments(QStringList{QStringLiteral("BookForgeEPUB.exe")} + paths), paths);
    }

    void opensArchiveAtUnicodePath() {
        QTemporaryDir temporaryDir(QDir::currentPath() + QStringLiteral("/epub-test-XXXXXX"));
        QVERIFY(temporaryDir.isValid());

        const QString sourcePath = temporaryDir.filePath(QStringLiteral("source.epub"));
        int zipError = 0;
        zip_t *archive = zip_open(QFile::encodeName(sourcePath).constData(),
                                  ZIP_CREATE | ZIP_TRUNCATE, &zipError);
        QVERIFY2(archive, "Could not create test EPUB archive");

        const QByteArray mimetype("application/epub+zip");
        const QByteArray container(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<container><rootfiles><rootfile full-path=\"content.opf\"/>"
            "</rootfiles></container>");
        const QByteArray package(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<package><metadata><title>Test book</title><creator>Author</creator></metadata>"
            "<manifest><item id=\"chapter\" href=\"chapter.xhtml\" "
            "media-type=\"application/xhtml+xml\"/></manifest>"
            "<spine><itemref idref=\"chapter\"/></spine></package>");
        const QByteArray chapter(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body><p>Chapter text</p>"
            "</body></html>");

        const bool entriesAdded =
            addEntry(archive, "mimetype", mimetype) &&
            addEntry(archive, "META-INF/container.xml", container) &&
            addEntry(archive, "content.opf", package) &&
            addEntry(archive, "chapter.xhtml", chapter);
        if (!entriesAdded) {
            zip_discard(archive);
            QFAIL("Could not write test EPUB entries");
        }
        if (zip_set_file_compression(archive, 0, ZIP_CM_STORE, 0) != 0) {
            zip_discard(archive);
            QFAIL("Could not store the EPUB mimetype entry");
        }
        if (zip_close(archive) != 0) {
            zip_discard(archive);
            QFAIL("Could not finish test EPUB archive");
        }

        const QString unicodeDirectory = temporaryDir.filePath(QString::fromUtf8("Книги"));
        QVERIFY(QDir().mkpath(unicodeDirectory));
        const QString unicodePath = QDir(unicodeDirectory).filePath(QString::fromUtf8("книга.epub"));
        QVERIFY(QFile::rename(sourcePath, unicodePath));

        const EpubBook book = EpubArchive::inspect(unicodePath);
        QCOMPARE(book.title, QStringLiteral("Test book"));
        QCOMPARE(book.creator, QStringLiteral("Author"));
        QCOMPARE(book.readingOrder, QStringList{QStringLiteral("chapter")});
        QCOMPARE(EpubArchive::readResource(unicodePath, book.resources.first().archivePath), chapter);
        const QByteArray editedChapter(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body><p>Edited chapter</p>"
            "</body></html>");
        EpubArchive::writeResource(unicodePath, book.resources.first().archivePath, editedChapter);
        QCOMPARE(EpubArchive::readResource(unicodePath, book.resources.first().archivePath),
                 editedChapter);
        QCOMPARE(EpubArchive::inspect(unicodePath).title, QStringLiteral("Test book"));
    }
};

QTEST_APPLESS_MAIN(CommandLineTest)
#include "command_line_test.moc"
