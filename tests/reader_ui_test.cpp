#include "../src/app/main_window.h"
#include "../src/epub/epub_archive.h"

#include <QAction>
#include <QCoreApplication>
#include <QFileInfo>
#include <QDockWidget>
#include <QPlainTextEdit>
#include <QMenu>
#include <QSettings>
#include <QTextCursor>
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

        QCoreApplication::setOrganizationName(QStringLiteral("BookForge"));
        QCoreApplication::setApplicationName(QStringLiteral("BookForge EPUB UI Test"));
        QSettings settings;
        settings.remove(QStringLiteral("recentBooks"));

        MainWindow window;
        window.openEpub(path);
        auto *reader = window.findChild<QTextBrowser *>();
        QVERIFY(reader);
        QVERIFY(reader->toPlainText().contains(QStringLiteral("Reader body content.")));
        QCOMPARE(window.findChildren<QDockWidget *>().size(), 1);
        QVERIFY(window.findChild<QTreeWidget *>()->topLevelItemCount() == 1);

        auto *recentMenu = window.findChild<QMenu *>(QStringLiteral("recentBooksMenu"));
        QVERIFY(recentMenu);
        const auto recentActions = recentMenu->actions();
        QVERIFY(!recentActions.isEmpty());
        QCOMPARE(recentActions.first()->data().toString(), QFileInfo(path).absoluteFilePath());

        auto *sourceEditor = window.findChild<QPlainTextEdit *>(QStringLiteral("xhtmlSourceEditor"));
        QVERIFY(sourceEditor);
        QCOMPARE(sourceEditor->lineWrapMode(), QPlainTextEdit::WidgetWidth);
        const int textStart = sourceEditor->toPlainText().indexOf(QStringLiteral("Reader body content."));
        QVERIFY(textStart >= 0);
        QTextCursor selection(sourceEditor->document());
        selection.setPosition(textStart);
        selection.setPosition(textStart + QStringLiteral("Reader body content.").size(),
                              QTextCursor::KeepAnchor);
        sourceEditor->setTextCursor(selection);
        auto *boldAction = window.findChild<QAction *>(QStringLiteral("formatBoldAction"));
        QVERIFY(boldAction);
        boldAction->trigger();
        QVERIFY(sourceEditor->toPlainText().contains(QStringLiteral("<strong>Reader body content.</strong>")));
        auto *saveAction = window.findChild<QAction *>(QStringLiteral("saveChapterAction"));
        QVERIFY(saveAction);
        QVERIFY(saveAction->isEnabled());
        saveAction->trigger();
        QCOMPARE(EpubArchive::readResource(path, QStringLiteral("OPS/chapter.xhtml")),
                 sourceEditor->toPlainText().toUtf8());
        QVERIFY(!saveAction->isEnabled());
        settings.remove(QStringLiteral("recentBooks"));
    }
};

QTEST_MAIN(ReaderUiTest)
#include "reader_ui_test.moc"
