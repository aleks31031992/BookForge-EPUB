#include "../src/app/main_window.h"
#include "../src/epub/epub_archive.h"

#include <QAction>
#include <QDockWidget>
#include <QPlainTextEdit>
#include <QDir>
#include <QFile>
#include <QTextBrowser>
#include <QTreeWidget>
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

class ReaderUiTest : public QObject {
    Q_OBJECT

private slots:
    void opensAndDisplaysFirstChapter() {
        QTemporaryDir temporaryDir;
        QVERIFY(temporaryDir.isValid());
        const QString path = temporaryDir.filePath(QStringLiteral("reader-test.epub"));
        int zipError = 0;
        zip_t *archive = zip_open(QFile::encodeName(path).constData(),
                                  ZIP_CREATE | ZIP_TRUNCATE, &zipError);
        QVERIFY2(archive, "Could not create fixture EPUB");

        const QByteArray container(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<container><rootfiles><rootfile full-path=\"OPS/book.opf\"/>"
            "</rootfiles></container>");
        const QByteArray package(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<package><metadata><title>Fixture</title><creator>Author</creator></metadata>"
            "<manifest><item id=\"chapter\" href=\"chapter.xhtml\" "
            "media-type=\"application/xhtml+xml\"/></manifest>"
            "<spine><itemref idref=\"chapter\"/></spine></package>");
        const QByteArray chapter(
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>"
            "<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>Fixture chapter</title></head>"
            "<body><h1>Test chapter heading</h1><p>Reader body content.</p></body></html>");
        QVERIFY(addEntry(archive, "META-INF/container.xml", container));
        QVERIFY(addEntry(archive, "OPS/book.opf", package));
        QVERIFY(addEntry(archive, "OPS/chapter.xhtml", chapter));
        if (zip_close(archive) != 0) {
            zip_discard(archive);
            QFAIL("Could not finalize fixture EPUB");
        }

        MainWindow window;
        window.openEpub(path);
        auto *reader = window.findChild<QTextBrowser *>();
        QVERIFY(reader);
        QVERIFY(reader->toPlainText().contains(QStringLiteral("Reader body content.")));
        QCOMPARE(window.findChildren<QDockWidget *>().size(), 1);
        QVERIFY(window.findChild<QTreeWidget *>()->topLevelItemCount() == 1);

        auto *sourceEditor = window.findChild<QPlainTextEdit *>(QStringLiteral("xhtmlSourceEditor"));
        QVERIFY(sourceEditor);
        sourceEditor->setPlainText(sourceEditor->toPlainText().replace(
            QStringLiteral("Reader body content."), QStringLiteral("Edited from the application.")));
        sourceEditor->document()->setModified(true);
        auto *saveAction = window.findChild<QAction *>(QStringLiteral("saveChapterAction"));
        QVERIFY(saveAction);
        QVERIFY(saveAction->isEnabled());
        saveAction->trigger();
        QCOMPARE(EpubArchive::readResource(path, QStringLiteral("OPS/chapter.xhtml")),
                 sourceEditor->toPlainText().toUtf8());
        QVERIFY(!saveAction->isEnabled());
    }
};

QTEST_MAIN(ReaderUiTest)
#include "reader_ui_test.moc"
