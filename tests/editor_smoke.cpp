#include "../src/editor/book_page.h"
#include "../src/app/main_window.h"
#include "../src/epub/epub_archive.h"

#include <QApplication>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTimer>
#include <QDockWidget>
#include <QPlainTextEdit>
#include <QTextDocument>
#include <QPushButton>
#include <QAction>
#include <QElapsedTimer>
#include <QThread>
#include <functional>
#include <QVariant>
#include <QWebEngineProfile>
#include <QWebEngineScript>
#include <QWebEngineView>
#include <zip.h>

#include <memory>
#include <stdexcept>

namespace {
void require(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}
QVariant eval(BookPage &page, const QString &js) {
    QEventLoop loop;
    QVariant answer;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, [] { qFatal("JavaScript evaluation timed out"); });
    timeout.start(20000);
    page.runJavaScript(js, QWebEngineScript::ApplicationWorld, [&](const QVariant &v) {
        answer = v; loop.quit();
    });
    loop.exec();
    return answer;
}
void load(BookPage &page, const QString &entry) {
    QEventLoop loop;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &loop, [] { qFatal("Chapter load timed out"); });
    bool loaded = false;
    const auto conn = QObject::connect(&page, &QWebEnginePage::loadFinished, &loop,
        [&](bool ok) { loaded = ok; loop.quit(); });
    timeout.start(20000);
    page.loadChapter(BookSchemeHandler::urlFor(entry));
    loop.exec();
    QObject::disconnect(conn);
    require(loaded, "Chapter failed to load");
}
void run(BookPage &page, const QString &cmd) {
    const auto response = eval(page, cmd).toMap();
    if (!response.value("ok").toBool())
        throw std::runtime_error(response.value("error", "Editor command did not respond").toString().toStdString());
}
void waitFor(const std::function<bool()> &predicate,const char *message) {
    QElapsedTimer time;time.start();
    while(time.elapsed()<25000) {
        QCoreApplication::processEvents();
        if(predicate())return;
        QThread::msleep(25);
    }
    require(false,message);
}
void fixture(const QString &path) {
    const QList<QPair<QByteArray, QByteArray>> entries{
        {"mimetype", "application/epub+zip"},
        {"META-INF/container.xml", R"(<container xmlns="urn:oasis:names:tc:opendocument:xmlns:container" version="1.0"><rootfiles><rootfile full-path="OPS/package.opf" media-type="application/oebps-package+xml"/></rootfiles></container>)"},
        {"OPS/package.opf", R"(<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:title>Test</dc:title><dc:identifier id="id">test</dc:identifier><dc:language>ru</dc:language></metadata><manifest><item id="c1" href="text/chapter%201.xhtml" media-type="application/xhtml+xml"/><item id="c2" href="text/chapter2.xhtml" media-type="application/xhtml+xml"/><item id="css" href="styles/style.css" media-type="text/css"/></manifest><spine><itemref idref="c1"/><itemref idref="c2"/></spine></package>)"},
        {"OPS/text/chapter 1.xhtml", R"(<?xml version="1.0" encoding="UTF-8"?>
<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><head><title>Chapter</title><link rel="stylesheet" href="../styles/style.css"/><script>document.documentElement.setAttribute('data-executed','yes');</script></head><body><section epub:type="chapter"><p id="formula" class="formula">H2O and NAD+</p><p id="anchor">A <a href="chapter2.xhtml#target">link</a>.</p><table id="t"><tbody><tr><td>A</td><td>B</td></tr><tr><td>C</td><td>D</td></tr></tbody></table><p id="last">End</p></section></body></html>)"},
        {"OPS/text/chapter2.xhtml", R"(<html xmlns="http://www.w3.org/1999/xhtml"><head><title>Untouched</title></head><body><p id="target">Second chapter</p></body></html>)"},
        {"OPS/styles/style.css", ".formula { color: rgb(10, 20, 30); }"}
    };
    // The temporary path created by Qt is ASCII on CI.
    int err = 0;
    auto *archive = zip_open(QFile::encodeName(path).constData(), ZIP_CREATE | ZIP_TRUNCATE, &err);
    require(archive != nullptr, "Cannot create EPUB fixture");
    for (const auto &entry : entries) {
        auto *source = zip_source_buffer(archive, entry.second.constData(), entry.second.size(), 0);
        require(source != nullptr, "Cannot create fixture member");
        const auto index = zip_file_add(archive, entry.first.constData(), source, ZIP_FL_ENC_UTF_8);
        require(index >= 0, "Cannot append fixture member");
        if (entry.first == "mimetype") require(zip_set_file_compression(archive,index,ZIP_CM_STORE,0)==0, "Cannot store mimetype");
    }
    require(zip_close(archive) == 0, "Cannot close fixture");
}
}

int main(int argc, char **argv) {
    BookSchemeHandler::registerScheme();
    QApplication app(argc, argv);
    try {
        QTemporaryDir dir;
        require(dir.isValid(), "No temporary directory");
        const auto source = dir.filePath("fixture.epub"), target = dir.filePath("edited.epub");
        fixture(source);
        const auto book = EpubArchive::inspect(source);
        require(book.resources.size() == 3 && book.readingOrder.size() == 2, "Incorrect OPF model");
        const auto entry = book.resources[0].archivePath;
        require(entry == "OPS/text/chapter 1.xhtml", "Incorrect href decoding");
        const auto firstOriginal = EpubArchive::read(source, entry);
        EpubArchive::validateXhtml(firstOriginal);
        const auto untouched = EpubArchive::read(source, book.resources[1].archivePath);

        std::unique_ptr<QWebEngineProfile> profile(createBookProfile(nullptr));
        auto *handler = new BookSchemeHandler(profile.get());
        handler->setBook(source, book);
        profile->installUrlSchemeHandler("bookforge", handler);
        QWebEngineView view;
        auto *page = new BookPage(profile.get(), &view);
        view.setPage(page);
        view.resize(800,600);
        view.show();
        load(*page, entry);
        require(eval(*page, "document.contentType").toString() == "application/xhtml+xml", "Not XHTML");
        require(eval(*page, "getComputedStyle(document.getElementById('formula')).color").toString() == "rgb(10, 20, 30)", "CSS did not load");
        require(!eval(*page, "document.documentElement.hasAttribute('data-executed')").toBool(), "Book script executed");
        QFile js(":/editor/visual_editor.js");
        require(js.open(QIODevice::ReadOnly), "Missing editor script");
        const auto editor = QString::fromUtf8(js.readAll());
        require(eval(*page, editor).toBool(), "Editor initialization failed");
        require(!eval(*page, "BookForge.capture().changed").toBool(), "Unedited document marked dirty");
        require(eval(*page, R"JS((()=>{const n=document.getElementById("formula").firstChild; getSelection().setBaseAndExtent(n,1,n,2); document.dispatchEvent(new Event("selectionchange")); return true})())JS").toBool(), "Selection failed");
        run(*page, "BookForge.command('subscript')");
        require(eval(*page, "document.querySelector('#formula sub').textContent").toString() == "2", "Subscript markup missing");
        run(*page, "BookForge.command('undo')");
        require(!eval(*page, "!!document.querySelector('#formula sub')").toBool(), "Undo failed");
        run(*page, "BookForge.command('redo')");
        require(eval(*page, "document.querySelector('#formula sub').textContent").toString() == "2", "Redo failed");
        require(eval(*page, R"JS((()=>{const n=document.querySelector('#t td').firstChild; getSelection().setBaseAndExtent(n,0,n,1); document.dispatchEvent(new Event("selectionchange")); return true})())JS").toBool(), "Table cell selection failed");
        run(*page, "BookForge.command('table:mergeRight')");
        require(eval(*page, "document.querySelector('#t td').colSpan").toInt() == 2, "Merge failed");
        run(*page, "BookForge.command('table:split')");
        run(*page, "BookForge.command('table:rowAfter')");
        run(*page, "BookForge.command('table:colAfter')");
        require(eval(*page, "document.getElementById('t').rows.length").toInt() == 3, "Row insert failed");
        require(eval(*page, "document.getElementById('t').rows[0].cells.length").toInt() == 3, "Column insert failed");
        // A mouse drag down the third column must select only that column.
        require(eval(*page,R"JS((()=>{const t=document.getElementById('t');
            const first=t.rows[0].cells[2],last=t.rows[2].cells[2];
            first.dispatchEvent(new MouseEvent('mousedown',{bubbles:true,button:0,buttons:1}));
            last.dispatchEvent(new MouseEvent('mousemove',{bubbles:true,buttons:1}));
            last.dispatchEvent(new MouseEvent('mouseup',{bubbles:true,button:0}));
            return BookForge.state().selectedCells===3 && getSelection().isCollapsed})())JS").toBool(),"Rectangular drag selection failed");
        run(*page,"BookForge.command('table:cellColor','#112233')");
        require(eval(*page,R"JS(Array.from(document.getElementById('t').rows).every(r=>r.cells[2].style.backgroundColor==='rgb(17, 34, 51)' && r.cells[0].style.backgroundColor!=='rgb(17, 34, 51)' && r.cells[1].style.backgroundColor!=='rgb(17, 34, 51)'))JS").toBool(),"Column format spilled outside selected cells");
        require(eval(*page,"BookForge.jumpTo('last')").toBool(),"Anchor jump failed");
        // Explicit click on an internal hyperlink emits a relative EPUB target, not external navigation.
        require(eval(*page,R"JS((()=>{const a=document.querySelector('#anchor a');
            getSelection().collapse(a.firstChild,0);
            a.dispatchEvent(new MouseEvent('mousedown',{bubbles:true,button:0,buttons:1}));
            a.dispatchEvent(new MouseEvent('click',{bubbles:true,button:0}));
            return BookForge.takeLink()})())JS").toString()=="chapter2.xhtml#target","Internal link target was not emitted");
        require(eval(*page,"BookForge.jumpTo('last')").toBool(),"Anchor reopen failed");
        run(*page,"BookForge.command('insertHorizontalRule')");
        require(eval(*page,"!!document.querySelector('hr')").toBool(),"Horizontal rule was not inserted");
        require(eval(*page,R"JS((()=>{document.querySelector('hr').dispatchEvent(new MouseEvent('click',{bubbles:true,button:0}));return BookForge.state().rule})())JS").toBool(),"Horizontal rule selection failed");
        run(*page,"BookForge.command('removeHorizontalRule')");
        require(!eval(*page,"!!document.querySelector('hr')").toBool(),"Horizontal rule was not removed");
        require(eval(*page,"BookForge.setDark(true)").toBool(),"Dark preview failed");
        require(eval(*page,"BookForge.jumpTo('formula')").toBool(),"Return to formula failed");
        run(*page,"BookForge.command('justifyCenter')");
        run(*page, "BookForge.command('pageColor','#f5f1e9')");
        const auto captured = eval(*page, "BookForge.capture()").toMap();
        require(captured.value("ok").toBool() && captured.value("changed").toBool(), "Capture failed");
        const auto edited = captured.value("xml").toString().toUtf8();
        EpubArchive::validateXhtml(edited);
        require(edited.contains("epub:type=\"chapter\"") && edited.contains("chapter2.xhtml#target"), "Semantics lost");
        require(!edited.contains("contenteditable=\"true\"") && !edited.contains("outline: 1px dashed") && !edited.contains("__bookforge_assets__") && !edited.contains("color-scheme: dark"), "Editor hints leaked");
        const QByteArray css=".formula { color: rgb(10, 20, 31); }";
        const QString cssPath=book.resources[2].archivePath;
        EpubArchive::save(source, target, {{entry, edited},{cssPath,css}});
        require(EpubArchive::read(target,cssPath)==css,"CSS source did not round-trip");
        require(EpubArchive::read(source, entry) == firstOriginal, "Original file was modified");
        require(EpubArchive::read(target, book.resources[1].archivePath) == untouched, "Untouched chapter changed");
        require(EpubArchive::read(target, entry) == edited, "Edited chapter did not round-trip");
        handler->setBook(target, EpubArchive::inspect(target));
        load(*page, book.resources[1].archivePath);
        load(*page, entry);
        require(eval(*page, "document.querySelector('#formula sub').textContent").toString() == "2", "Saved edit did not render");
        // Failed validation must not overwrite the already saved file.
        bool rejected = false;
        try { EpubArchive::save(source, target, {{entry,"<bad>"}}); }
        catch (const std::exception &) { rejected = true; }
        require(rejected && EpubArchive::read(target,entry)==edited, "Invalid XHTML damaged destination");
        // Test the actual workspace dock and navigation, not only isolated editor JS.
        {
            MainWindow window; window.show(); window.openEpub(source);
            auto *web=window.findChild<QWebEngineView*>();
            auto *dock=window.findChild<QDockWidget*>("sourceDock");
            auto *code=window.findChild<QPlainTextEdit*>("sourceEditor");
            auto *edit=window.findChild<QPushButton*>("editSource");
            auto *apply=window.findChild<QPushButton*>("applySource");
            require(web&&dock&&code&&edit&&apply,"Workspace source controls missing");
            auto *workspacePage=static_cast<BookPage*>(web->page());
            waitFor([&]{return eval(*workspacePage,"typeof BookForge!=='undefined'").toBool()&&edit->isEnabled();},"Workspace chapter not ready");
            dock->show();
            waitFor([&]{return code->toPlainText().contains("NAD+");},"Source dock did not show current XHTML");
            edit->click();
            waitFor([&]{return !code->isReadOnly();},"Source editor not enabled");
            auto newCode=code->toPlainText();newCode.replace("NAD+","NAD edited");
            code->setPlainText(newCode);code->document()->setModified(true);
            apply->click();
            waitFor([&]{return eval(*workspacePage,"typeof BookForge!=='undefined' && document.body.textContent.includes('NAD edited')").toBool()&&edit->isEnabled();},"Source edit did not update visual document");
            require(eval(*workspacePage,R"JS((()=>{const a=document.querySelector('#anchor a');getSelection().collapse(a.firstChild,0);a.dispatchEvent(new MouseEvent('mousedown',{bubbles:true,button:0,buttons:1}));a.dispatchEvent(new MouseEvent('click',{bubbles:true,button:0}));return true})())JS").toBool(),"Unable to click link");
            waitFor([&]{return workspacePage->url().path().endsWith("chapter2.xhtml")&&eval(*workspacePage,"typeof BookForge!=='undefined' && !!document.getElementById('target')").toBool();},"Internal chapter link did not navigate");
            auto *back=window.findChild<QAction*>("backLink");
            require(back&&back->isEnabled(),"Missing navigation back action");back->trigger();
            waitFor([&]{return workspacePage->url().path().endsWith("chapter 1.xhtml")&&eval(*workspacePage,"typeof BookForge!=='undefined' && document.body.textContent.includes('NAD edited')").toBool();},"Navigation lost source draft");
            // Destroy directly: this test intentionally does not save the workspace draft.
        }
        qInfo("EPUB visual editing, workspace and preservation smoke test passed");
        return 0;
    } catch (const std::exception &e) {
        qCritical("%s", e.what());
        return 1;
    }
}
