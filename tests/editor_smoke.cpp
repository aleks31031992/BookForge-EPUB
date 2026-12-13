#include "../src/editor/book_page.h"
#include "../src/app/main_window.h"
#include "../src/epub/epub_archive.h"
#include "../src/epub/book_tools.h"
#include "../src/epub/book_structure.h"
#include <QTabBar>
#include <QTableWidget>
#include <QDir>
#include <QDomDocument>

#include <QApplication>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTimer>
#include <QDockWidget>
#include <QDialog>
#include <QPlainTextEdit>
#include <QTextDocument>
#include <QPushButton>
#include <QAction>
#include <QComboBox>
#include <QCheckBox>
#include <QLineEdit>
#include <QListWidget>
#include <QLabel>
#include <QMenu>
#include <QSettings>
#include <QElapsedTimer>
#include <QThread>
#include <functional>
#include <algorithm>
#include <QVariant>
#include <QWebEngineProfile>
#include <QWebEngineScript>
#include <QWebEngineView>
#include <zip.h>

#include <memory>
#include <cstdio>
#include <stdexcept>

namespace {
void require(bool ok, const char *message) {
    if (!ok) { std::fprintf(stderr,"TEST FAILURE: %s\n",message);std::fflush(stderr);throw std::runtime_error(message); }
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
    std::fprintf(stderr,"Waiting: %s\n",message);std::fflush(stderr);QElapsedTimer time;time.start();
    while(time.elapsed()<25000) {
        QCoreApplication::processEvents();
        if(predicate()){std::fprintf(stderr,"OK\n");std::fflush(stderr);return;}
        QThread::msleep(25);
    }
    require(false,message);
}
void fixture(const QString &path) {
    const QList<QPair<QByteArray, QByteArray>> entries{
        {"mimetype", "application/epub+zip"},
        {"META-INF/container.xml", R"(<container xmlns="urn:oasis:names:tc:opendocument:xmlns:container" version="1.0"><rootfiles><rootfile full-path="OPS/package.opf" media-type="application/oebps-package+xml"/></rootfiles></container>)"},
        {"OPS/package.opf", R"(<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:title>Test</dc:title><dc:identifier id="id">test</dc:identifier><dc:language>ru</dc:language><dc:creator id="author">Original</dc:creator><meta refines="#author" property="role">aut</meta></metadata><manifest><item id="c1" href="text/chapter%201.xhtml" media-type="application/xhtml+xml"/><item id="c2" href="text/chapter2.xhtml" media-type="application/xhtml+xml"/><item id="css" href="styles/style.css" media-type="text/css"/></manifest><spine><itemref idref="c1"/><itemref idref="c2"/></spine></package>)"},
        {"OPS/text/chapter 1.xhtml", R"(<?xml version="1.0" encoding="UTF-8"?>
<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><head><title>Chapter</title><link rel="stylesheet" href="../styles/style.css"/><script>document.documentElement.setAttribute('data-executed','yes');</script></head><body><section epub:type="chapter"><p id="formula" class="formula">H2O and NAD+</p><p id="cross">A <em>bold</em> word 42</p><p id="anchor">A <a href="chapter2.xhtml#target">link</a>.</p><table id="t"><tbody><tr><td>A</td><td>B</td></tr><tr><td>C</td><td>D</td></tr></tbody></table><p id="last">End</p></section></body></html>)"},
        {"OPS/text/chapter2.xhtml", R"(<html xmlns="http://www.w3.org/1999/xhtml"><head><title>Untouched</title></head><body><p id="target">Second chapter</p><p><a href="chapter%201.xhtml#anchor">Back</a></p><div style="height: 3600px"></div><p id="undo-target">Undo viewport test</p><div style="height: 2000px"></div><p id="undo-second">Second undo location</p><div style="height: 1000px"></div></body></html>)"},
        {"OPS/styles/style.css", "p { line-height: 1.2; }\n.formula { color: rgb(10, 20, 30); }\n@media not all { .formula { color: black; } }\n.unused { color: red; }"}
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
    QApplication::setOrganizationName("BookForge-tests");
    QApplication::setApplicationName("BookForge-smoke");
    QSettings().clear();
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
        // Metadata patches preserve the manifest/spine and advanced OPF metadata verbatim.
        const auto opf=EpubArchive::read(source,book.packagePath);
        auto fields=BookTools::metadata(opf);
        for(auto &f:fields)if(f.name=="dc:title")f.value="New & title";else if(f.name=="dc:creator")f.value="New author";
        fields.append({"dc:publisher","Publisher",{},true,-1});
        const auto newOpf=BookTools::editMetadata(opf,fields);
        BookTools::validateMetadataChange(opf,newOpf);
        require(newOpf.contains("New &amp; title")&&newOpf.contains("New author")&&newOpf.contains("Publisher"),"OPF metadata change missing");
        require(newOpf.contains("<meta refines=\"#author\" property=\"role\">aut</meta>"),"Metadata refinement lost");
        require(newOpf.mid(newOpf.indexOf("<manifest>"))==opf.mid(opf.indexOf("<manifest>")),"OPF outside metadata changed");
        bool badOpf=false;auto tampered=newOpf;tampered.replace("idref=\"c1\"","idref=\"c2\"");
        try{BookTools::validateMetadataChange(opf,tampered);}catch(...){badOpf=true;}
        require(badOpf,"Unsafe OPF spine change accepted");
        const auto expr=BookTools::expression(R"(bold\s+word\s+(\d+))",true,true,false);
        const auto segments=BookTools::visualSegments(firstOriginal);
        const auto matches=BookTools::find(segments,expr,"text $1",true);
        require(matches.size()==1&&matches[0].matched=="bold word 42"&&matches[0].replacement=="text 42","Search across inline tag or regex captures failed");
        const auto replaced=BookTools::replaceVisual(firstOriginal,matches);
        require(BookTools::visualSegments(replaced).join("|").contains("A text 42")&&replaced.contains("<em"),"Visual replacement lost inline formatting");
        const auto codeMatches=BookTools::find({"A1 A2"},BookTools::expression("A(\\d)",true,true,false),"B\\1",true);
        require(BookTools::replaceSource("A1 A2",codeMatches)=="B1 B2","Source regex replacement failed");
        const QString cssSource="/* header */ p.note { /* keep */ color: red; font-size: 1em; } @media screen { h1 { text-align: center; } } .untouched { padding: 1em; }";
        auto rules=BookTools::cssRules(cssSource);require(rules.size()==3&&rules[0].editable&&rules[1].selector=="h1","CSS rule parsing failed");
        auto props=BookTools::cssProperties(cssSource.mid(rules[0].open+1,rules[0].close-rules[0].open-1));
        for(auto &p:props)if(p.name=="color")p.value="#112233";
        const auto styled=BookTools::rewriteCssRule(cssSource,rules[0],rules[0].selector,props);
        require(styled.contains("color: #112233;")&&styled.contains("/* keep */")&&styled.endsWith(".untouched { padding: 1em; }"),"CSS graphical change damaged another rule");
        const auto metaTarget=dir.filePath("metadata.epub");EpubArchive::save(source,metaTarget,{{book.packagePath,newOpf}});
        require(EpubArchive::inspect(metaTarget).title=="New & title"&&EpubArchive::read(metaTarget,entry)==firstOriginal,"Metadata EPUB round trip failed");


        const auto validation=BookStructure::validate(source);
        require(std::any_of(validation.cbegin(),validation.cend(),[](const BookStructure::Issue &i){return i.error&&i.message.contains("nav");}),"Validator missed missing navigation");
        // Structural edits are validated in a fresh snapshot, not in the opened original.
        const auto split=BookStructure::split(source,entry,{0,2},"p");
        const auto splitTarget=dir.filePath("split.epub");
        EpubArchive::saveStructure(source,splitTarget,split.changes,split.additions,split.removals);
        require(EpubArchive::inspect(splitTarget).readingOrder.size()==3,"Split did not update spine");
        require(!EpubArchive::read(splitTarget,entry).contains("id=\"anchor\"")&&EpubArchive::read(splitTarget,split.target).contains("id=\"anchor\""),"Split did not move selected block");
        require(EpubArchive::read(splitTarget,book.resources[1].archivePath).contains("chapter%201-part.xhtml#anchor"),"Link to moved anchor was not rewritten");
        const auto merge=BookStructure::merge(splitTarget,entry,split.target);
        const auto mergedTarget=dir.filePath("merged.epub");
        EpubArchive::saveStructure(splitTarget,mergedTarget,merge.changes,merge.additions,merge.removals);
        require(EpubArchive::inspect(mergedTarget).readingOrder.size()==2&&!EpubArchive::entryPaths(mergedTarget).contains(split.target),"Merge left stale resource");
        require(EpubArchive::read(mergedTarget,entry).contains("id=\"anchor\"")&&EpubArchive::read(mergedTarget,book.resources[1].archivePath).contains("chapter%201.xhtml#anchor"),"Merge lost anchor link");
        const auto global=BookStructure::globalStyles(mergedTarget,entry);const auto stylesTarget=dir.filePath("common-styles.epub");
        EpubArchive::saveStructure(mergedTarget,stylesTarget,global.changes,global.additions,global.removals);
        require(EpubArchive::read(stylesTarget,global.resource).contains("h6")&&EpubArchive::read(stylesTarget,entry).contains("bookforge-global.css")&&EpubArchive::read(stylesTarget,book.resources[1].archivePath).contains("bookforge-global.css"),"Common styles were not linked to every chapter");
        require(EpubArchive::read(source,entry)==firstOriginal,"Structural operations changed source");
        require(EpubArchive::read(stylesTarget,entry).count("xmlns=\"http://www.w3.org/1999/xhtml\"")==1,"Redundant default namespace declarations remain");
        const auto overrideRule=BookStructure::globalRule(stylesTarget,entry,global.resource,"p",{{"font-family","serif"}},false);
        require(overrideRule.changes.value(global.resource).contains("font-family: serif !important"),"Global paragraph override missing");
        require(overrideRule.changes.value(global.resource).contains(":where(ol, ul) > li"),"List font inheritance missing");
        const auto rename=BookStructure::renameResource(source,book.resources[1].archivePath,"renamed chapter.xhtml");
        const auto renamedTarget=dir.filePath("renamed.epub");
        EpubArchive::saveStructure(source,renamedTarget,rename.changes,rename.additions,rename.removals);
        require(EpubArchive::read(renamedTarget,entry).contains("renamed%20chapter.xhtml#target"),"File rename broke incoming link");
        const auto renameId=BookStructure::elementProperties(renamedTarget,rename.target,{0},"p",{{"id","new-anchor"}});
        require(renameId.changes.value(entry).contains("renamed%20chapter.xhtml#new-anchor"),"ID rename did not update incoming link");
        const auto multi=BookStructure::renameResources(source,entry,{{book.resources[1].archivePath,"section.xhtml"},{"OPS/styles/style.css","common.css"}});
        require(multi.changes.value(entry).contains("section.xhtml#target")&&multi.changes.value(entry).contains("../styles/common.css"),"Batch rename missed resource links");
        bool protectedRemoval=false;try{BookStructure::removeResources(source,entry,{"OPS/styles/style.css"});}catch(...){protectedRemoval=true;}
        require(protectedRemoval,"Deletion allowed linked stylesheet");
        const auto added=BookStructure::addImage(source,entry,"unused.png",QByteArray("fixture-image"),"image/png");
        const auto withUnused=dir.filePath("with-unused.epub");EpubArchive::saveStructure(source,withUnused,added.changes,added.additions,added.removals);
        const auto removed=BookStructure::removeResources(withUnused,entry,{added.resource});
        const auto cleaned=dir.filePath("cleaned.epub");EpubArchive::saveStructure(withUnused,cleaned,removed.changes,removed.additions,removed.removals);
        require(!EpubArchive::entryPaths(cleaned).contains(added.resource),"Unused resource removal failed");

        auto navFirst=firstOriginal;navFirst.replace("<p id=\"formula\" class=\"formula\">H2O and NAD+</p>","<h1 id=\"formula\">H2O and NAD+</h1>");
        // Existing linked CSS and author-created lists must not be mistaken for generated navigation.
        navFirst.replace("</section>", "<ul id=\"ordinary-list\"><li>Existing list item</li></ul></section>");
        const auto secondPath=book.resources[1].archivePath;
        auto navSecond=EpubArchive::read(source,secondPath);navSecond.replace("<p id=\"target\">Second chapter</p>","<h2 id=\"target\">Second chapter</h2>");
        QHash<QString,QByteArray> navDocs{{entry,navFirst},{secondPath,navSecond}};
        const auto nav=BookStructure::navigation(book,[&](const QString &path){return navDocs.value(path);},true);
        require(nav.value(entry).contains("bf-navigation-defaults")&&nav.value(entry).contains("#e7f2ff"),"Navigation defaults missing");
        require(nav.value(entry).contains("chapter2.xhtml#target")&&nav.value(secondPath).contains("chapter%201.xhtml#formula"),"Cross-chapter hierarchical navigation missing");
        // Scope the assertion to actual generated XHTML nodes. A byte search for
        // "<li" also matches "<link" and legitimate lists elsewhere in the chapter.
        const QString xhtmlNamespace="http://www.w3.org/1999/xhtml";
        for(const auto &path : {entry,secondPath}){
            QDomDocument document;
            require(bool(document.setContent(nav.value(path),QDomDocument::ParseOption::UseNamespaceProcessing)),
                    "Generated navigation document is not valid XML");
            const auto blocks=document.elementsByTagNameNS(xhtmlNamespace,"div");
            int generated=0;
            for(int i=0;i<blocks.size();++i){
                const auto block=blocks.at(i).toElement();
                if(block.attribute("data-bf-navigation")!="1")continue;
                ++generated;
                int paragraphs=0;
                for(auto p=block.firstChildElement();!p.isNull();p=p.nextSiblingElement()){
                    require(p.namespaceURI()==xhtmlNamespace&&p.localName()=="p",
                            "Generated navigation should consist of real paragraphs");
                    require(p.elementsByTagNameNS(xhtmlNamespace,"ul").isEmpty()&&
                            p.elementsByTagNameNS(xhtmlNamespace,"li").isEmpty(),
                            "Generated navigation must not contain list elements");
                    const auto a=p.firstChildElement();
                    require(a.namespaceURI()==xhtmlNamespace&&a.localName()=="a"&&
                            !a.attribute("href").isEmpty()&&a.nextSiblingElement().isNull(),
                            "Navigation paragraph should contain one real link");
                    ++paragraphs;
                }
                require(paragraphs>0,"Generated navigation block is empty");
            }
            require(generated==(path==entry?2:1),"Expected hierarchy navigation blocks missing");
            if(path==entry){
                const auto sheets=document.elementsByTagNameNS(xhtmlNamespace,"link");
                require(sheets.size()==1&&sheets.at(0).toElement().attribute("href")=="../styles/style.css",
                        "Navigation generation damaged the original stylesheet link");
                const auto lists=document.elementsByTagNameNS(xhtmlNamespace,"ul");
                require(lists.size()==1&&lists.at(0).toElement().attribute("id")=="ordinary-list"&&
                        lists.at(0).toElement().text()=="Existing list item",
                        "Navigation generation damaged an existing author list");
            }
        }
        for(auto it=nav.cbegin();it!=nav.cend();++it){EpubArchive::validateXhtml(it.value());navDocs[it.key()]=it.value();}
        const auto removedNav=BookStructure::navigation(book,[&](const QString &path){return navDocs.value(path);},false);
        require(!removedNav.value(entry).contains("data-bf-navigation")&&!removedNav.value(secondPath).contains("data-bf-navigation"),"Generated navigation not removed");
        const auto targets=BookStructure::linkTargets(firstOriginal);
        require(std::any_of(targets.cbegin(),targets.cend(),[](const BookStructure::Target &t){return t.tag=="table"&&t.id=="t";}),"Table missing from link picker");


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
        require(eval(*page,"BookForge.jumpTo('formula')").toBool(),"Cannot select paragraph for formatting");
        require(eval(*page,R"JS((()=>{
            const rules=BookForge.currentStyleRules({"OPS/styles/style.css":["p",".formula",".formula",".unused"],"OPS/styles/unused.css":[".formula"]});
            return rules.length===2&&rules.some(r=>r.index===1&&r.named&&r.distance===0)&&rules.some(r=>r.index===0&&!r.named)&&!rules.some(r=>r.index===2||r.path.includes("unused"));
        })())JS").toBool(),"Current style did not resolve active rules or confused repeated/inactive selectors");
        require(!eval(*page,"BookForge.capture().changed").toBool(),"Opening styles changed the XHTML");
        run(*page,"BookForge.command('paragraphBorder',{style:'solid',width:1.5,radius:5,padding:4,color:'#123456'})");
        require(eval(*page,"document.getElementById('formula').style.borderRadius==='5pt'").toBool(),"Paragraph radius missing");
        run(*page,"BookForge.command('undo')");
        require(eval(*page,"BookForge.jumpTo('formula')").toBool(),"Cannot select heading candidate");
        run(*page,"BookForge.command('formatBlock','h2')");
        run(*page,"BookForge.command('formatBlock','h1')");
        require(eval(*page,"document.getElementById('formula').localName==='h1'&&!document.querySelector('h1 h2')").toBool(),"Heading change created nesting");
        run(*page,"BookForge.command('undo')");
        run(*page,"BookForge.command('undo')");
        require(eval(*page,"BookForge.selectSourceTarget({path:[0,1],tag:'p'})&&getSelection().toString()==='A bold word 42'").toBool(),"Source to visual path mapping failed");
        require(eval(*page,"BookForge.sourceTarget().path.join(',')==='0,1'").toBool(),"Visual to source path mapping failed");
        const auto hit=matches.first();
        require(eval(*page,QString("BookForge.selectSearch(%1,%2,%3,'bold word 42')").arg(hit.segment).arg(hit.offset).arg(hit.length)).toBool(),"Visual search selection mapping failed");
        require(eval(*page,"getSelection().toString()").toString()=="bold word 42","Visual regex selection does not span inline formatting");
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
        run(*page,"BookForge.command('table:makeHeader')");
        require(eval(*page,R"JS(Array.from(document.getElementById('t').rows).every(r=>r.cells[2].localName==='th'&&r.cells[0].localName==='td'&&r.cells[1].localName==='td')&&BookForge.state().selectedCells===3)JS").toBool(),"Header conversion did not preserve selected column");
        run(*page,"BookForge.command('table:makeData')");
        require(eval(*page,R"JS(Array.from(document.getElementById('t').rows).every(r=>r.cells[2].localName==='td')&&BookForge.state().selectedCells===3)JS").toBool(),"TD conversion did not preserve selected column");
        run(*page,"BookForge.command('table:tableWidth','75%')");
        require(eval(*page,"document.getElementById('t').style.width==='75%'").toBool(),"Table width failed");
        require(eval(*page,R"JS((()=>{const t=document.getElementById('t');return BookForge.selectCells(t.rows[0].cells[2],t.rows[2].cells[2])})())JS").toBool(),"Cannot restore column selection");
        run(*page,"BookForge.command('table:alignBottom')");
        require(eval(*page,R"JS(Array.from(document.getElementById('t').rows).every(r=>r.cells[2].style.verticalAlign==='bottom'&&r.cells[0].style.verticalAlign!=='bottom'))JS").toBool(),"Vertical alignment spilled outside selection");
        require(eval(*page,R"JS((()=>{const style=document.createElementNS(document.body.namespaceURI,"style");style.textContent="td { text-align:left !important; vertical-align:top !important }";document.head.prepend(style);return true})())JS").toBool(),"Add cell CSS test");
        run(*page,"BookForge.command('table:alignCenter')");
        require(eval(*page,R"JS(Array.from(document.getElementById('t').rows).every(r=>r.cells[2].style.textAlign==='center'&&getComputedStyle(r.cells[2]).textAlign==='center'))JS").toBool(),"Horizontal cell alignment failed");
        run(*page,"BookForge.command('table:cellColor','#112233')");
        require(eval(*page,R"JS(Array.from(document.getElementById('t').rows).every(r=>r.cells[2].style.backgroundColor==='rgb(17, 34, 51)' && r.cells[0].style.backgroundColor!=='rgb(17, 34, 51)' && r.cells[1].style.backgroundColor!=='rgb(17, 34, 51)'))JS").toBool(),"Column format spilled outside selected cells");
        // A second compatible table is inserted into the fixture DOM, then merged visually.
        require(eval(*page,R"JS((()=>{const t=document.getElementById('t'),n=t.cloneNode(true);n.id='second-table';for(const c of n.querySelectorAll('td,th'))c.textContent='extra';t.after(n);BookForge.jumpTo('second-table');const c=t.rows[0].cells[0];getSelection().collapse(c,0);document.dispatchEvent(new Event('selectionchange'));return true})())JS").toBool(),"Cannot prepare adjacent table");
        run(*page,"BookForge.command('table:joinNext')");
        require(eval(*page,"document.querySelectorAll('table').length===1&&document.getElementById('t').rows.length===6&&document.getElementById('second-table').localName==='span'").toBool(),"Join tables failed");
        require(eval(*page,R"JS((()=>{const t=document.getElementById('t');return BookForge.selectCells(t.rows[0].cells[0],t.rows[0].cells[1])})())JS").toBool(),"Select cells for lists failed");
        run(*page,"BookForge.command('insertOrderedList')");
        require(eval(*page,R"JS((()=>{const r=document.getElementById('t').rows[0];return !!r.cells[0].querySelector(':scope > ol > li')&&!!r.cells[1].querySelector(':scope > ol > li')&&!r.cells[2].querySelector('ol')&&r.cells[0].querySelector('ol').start===1&&r.cells[1].querySelector('ol').start===1})())JS").toBool(),"Independent ordered lists failed");
        run(*page,"BookForge.command('listMarker','square')");
        require(eval(*page,"document.querySelectorAll('#t td > ul').length===2").toBool(),"Independent unordered lists failed");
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
        require(edited.contains("<tbody>\n")&&edited.contains("<tr>\n"),"Structural table indentation missing");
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
        // Regression: the first native typing edit after scrolling a long chapter
        // used to remember a caret down the page but a scroll offset of zero.
        load(*page, book.resources[1].archivePath);
        require(eval(*page,editor).toBool(),"Long chapter editor initialization failed");
        require(eval(*page,R"JS((()=>{
            globalThis.typeAtLocation=(id,offset,value)=>{
                const el=document.getElementById(id),n=el.firstChild;
                BookForge.jumpTo(id);
                getSelection().setBaseAndExtent(n,offset,n,offset);
                document.dispatchEvent(new Event("selectionchange"));
                window.scrollTo({top:window.scrollY+el.getBoundingClientRect().top-innerHeight/2,behavior:"instant"});
                globalThis.editViewport=window.scrollY;
                document.body.dispatchEvent(new InputEvent("beforeinput",{inputType:"insertText",data:value,bubbles:true,cancelable:true}));
                n.insertData(offset,value);
                getSelection().setBaseAndExtent(n,offset+value.length,n,offset+value.length);
                document.body.dispatchEvent(new InputEvent("input",{inputType:"insertText",data:value,bubbles:true}));
                return editViewport>1000;
            };
            return typeAtLocation("undo-target",4,"!");
        })())JS").toBool(),"Could not prepare scrolled input");
        require(eval(*page,R"JS((()=>{document.body.dispatchEvent(new KeyboardEvent("keydown",{key:"z",ctrlKey:true,bubbles:true,cancelable:true}));return document.getElementById("undo-target").textContent==="Undo viewport test"})())JS").toBool(),"Ctrl+Z did not restore typed text");
        QThread::msleep(100);QCoreApplication::processEvents();
        require(eval(*page,R"JS(Math.abs(scrollY-editViewport)<4&&getSelection().anchorNode.parentElement.id==="undo-target"&&getSelection().anchorOffset===4)JS").toBool(),"Ctrl+Z jumped away from the edited text");
        require(eval(*page,R"JS((()=>{document.body.dispatchEvent(new KeyboardEvent("keydown",{key:"y",ctrlKey:true,bubbles:true,cancelable:true}));return document.getElementById("undo-target").textContent==="Undo! viewport test"})())JS").toBool(),"Ctrl+Y did not restore typed text");
        QThread::msleep(100);QCoreApplication::processEvents();
        require(eval(*page,R"JS(Math.abs(scrollY-editViewport)<4&&getSelection().anchorNode.parentElement.id==="undo-target"&&getSelection().anchorOffset===5)JS").toBool(),"Ctrl+Y jumped away from the edited text");
        require(eval(*page,"typeAtLocation('undo-second',6,'!')").toBool(),"Second scrolled edit failed");
        run(*page,"BookForge.command('undo')");
        QThread::msleep(100);QCoreApplication::processEvents();
        require(eval(*page,R"JS(document.getElementById("undo-second").textContent==="Second undo location"&&Math.abs(scrollY-editViewport)<4&&getSelection().anchorNode.parentElement.id==="undo-second"&&getSelection().anchorOffset===6)JS").toBool(),"Toolbar undo did not stay at second edit");
        run(*page,"BookForge.command('redo')");
        QThread::msleep(100);QCoreApplication::processEvents();
        require(eval(*page,R"JS(document.getElementById("undo-second").textContent==="Second! undo location"&&Math.abs(scrollY-editViewport)<4&&getSelection().anchorNode.parentElement.id==="undo-second"&&getSelection().anchorOffset===7)JS").toBool(),"Toolbar redo did not stay at second edit");
        require(EpubArchive::read(target,book.resources[1].archivePath)==untouched,"Undo viewport test unexpectedly edited the archive");
        load(*page, entry);
        require(eval(*page, "document.querySelector('#formula sub').textContent").toString() == "2", "Saved edit did not render");
        require(eval(*page,editor).toBool(),"Regression editor initialization failed");
        require(eval(*page,R"JS((()=>{const ns=document.body.namespaceURI,wrap=document.createElementNS(ns,'section');
            wrap.innerHTML='<p xmlns="'+ns+'" id="bullet-a"><span>- </span>первый</p><p xmlns="'+ns+'" id="bullet-b">− второй</p><p xmlns="'+ns+'" id="case-a">ПЕРВЫЙ АБЗАЦ. ТЕСТ</p><p xmlns="'+ns+'" id="case-b">ВТОРОЙ АБЗАЦ</p>';
            document.body.appendChild(wrap);globalThis.chooseBlocks=(a,b)=>{const r=document.createRange(),first=document.getElementById(a),last=document.getElementById(b);r.setStart(first,0);r.setEnd(last,last.childNodes.length);getSelection().removeAllRanges();getSelection().addRange(r);document.dispatchEvent(new Event("selectionchange"));};
            chooseBlocks("bullet-a","bullet-b");return true})())JS").toBool(),"Could not prepare list regression");
        run(*page,"BookForge.command('listMarker','square')");
        require(eval(*page,R"JS((()=>{const p=document.getElementById('case-a').parentElement;return Array.from(p.querySelectorAll('ul li'),e=>e.textContent.trim()).join('|')==='первый|второй'})())JS").toBool(),"Typed bullet prefixes were not removed");
        run(*page,"BookForge.command('insertUnorderedList')");
        require(eval(*page,R"JS(document.getElementById('bullet-a').parentElement.localName==='section'&&document.getElementById('bullet-b').parentElement.localName==='section')JS").toBool(),"Removing bullets must leave real paragraphs");
        require(eval(*page,R"JS((()=>{const ns=document.body.namespaceURI,div=document.createElementNS(ns,'div');div.id="nav-paragraph-test";div.innerHTML='<p xmlns="'+ns+'"><a href="#formula">Up</a></p><a xmlns="'+ns+'" id="nav-a" href="#formula">First</a><br xmlns="'+ns+'"/><a xmlns="'+ns+'" id="nav-b" href="#anchor">Second</a><br xmlns="'+ns+'"/><a xmlns="'+ns+'" id="nav-c" href="#last">Third</a>';document.body.appendChild(div);
            chooseBlocks("nav-a","nav-c");return true})())JS").toBool(),"Create navigation line break fixture");
        run(*page,"BookForge.command('paragraphize')");
        require(eval(*page,R"JS((()=>{const div=document.getElementById('nav-paragraph-test');return div.children.length===4&&Array.from(div.children).every(p=>p.localName==='p')&&div.querySelector('#nav-b').getAttribute('href')==='#anchor'&&!div.querySelector('br')})())JS").toBool(),"Paragraph conversion lost links or left br tags");
        require(eval(*page,R"JS((()=>{const ns=document.body.namespaceURI,wrap=document.createElementNS(ns,'section');wrap.id="partial-list";wrap.innerHTML='<ol xmlns="'+ns+'" start="4"><li>Four</li><li id="middle"><a href="#formula">Five</a></li><li>Six</li></ol>';document.body.appendChild(wrap);chooseBlocks("middle","middle");return true})())JS").toBool(),"Create partial list fixture");
        run(*page,"BookForge.command('paragraphize')");
        require(eval(*page,R"JS((()=>{const el=document.getElementById('partial-list');return el.children.length===3&&el.children[0].start===4&&el.children[1].localName==='p'&&el.children[1].id==='middle'&&el.children[2].start===6&&el.children[1].querySelector('a').getAttribute('href')==='#formula'})())JS").toBool(),"Unlisting a single numbered item lost numbering or anchor");
        require(eval(*page,"chooseBlocks('case-a','case-b');true").toBool(),"Could not select sentence case paragraphs");
        run(*page,"BookForge.command('textCase','sentence')");
        require(eval(*page,R"JS(document.getElementById('case-a').textContent==='Первый абзац. Тест'&&document.getElementById('case-b').textContent==='Второй абзац')JS").toBool(),"Sentence case did not capitalize each paragraph");
        require(eval(*page,R"JS((()=>{const ns=document.body.namespaceURI,wrap=document.createElementNS(ns,'section');wrap.innerHTML='<ol xmlns="'+ns+'" start="4"><li>Four</li></ol><ul xmlns="'+ns+'"><li>Bullet</li></ul><ol xmlns="'+ns+'"><li id="next-number">Five</li></ol><h2 xmlns="'+ns+'" id="heading-a">One</h2><h3 xmlns="'+ns+'" id="heading-b">Two</h3><p xmlns="'+ns+'" id="styled"><span style="font-family:serif">Example</span></p>';document.body.appendChild(wrap);chooseBlocks("next-number","next-number");return true})())JS").toBool(),"Create list continuation fixture");
        run(*page,"BookForge.command('continueNumbering')");
        require(eval(*page,"document.getElementById('next-number').parentElement.start===5").toBool(),"Continuation numbering incorrect");
        require(eval(*page,"chooseBlocks('heading-a','heading-b');true").toBool(),"Select headings for paragraph conversion");
        run(*page,"BookForge.command('formatBlock','p')");
        require(eval(*page,"document.getElementById('heading-a').localName==='p' && document.getElementById('heading-b').localName==='p'").toBool(),"Multi paragraph format failed");
        require(eval(*page,"chooseBlocks('styled','styled');true").toBool(),"Select styled paragraph");
        run(*page,"BookForge.command('inlineClass','')");
        require(eval(*page,"!document.querySelector('#styled span[style]') && document.getElementById('styled').textContent==='Example'").toBool(),"Clear inline presentation failed");
        require(eval(*page,R"JS((()=>{const ns=document.body.namespaceURI,wrap=document.createElementNS(ns,'section');wrap.innerHTML='<p xmlns="'+ns+'" id="review-a">Это начало</p><p xmlns="'+ns+'" id="review-b">продолжение.</p>';document.body.appendChild(wrap);chooseBlocks("review-a","review-b");return true})())JS").toBool(),"Create interactive review fixture");
        require(eval(*page,R"JS((()=>{const s=BookForge.reviewParagraphs("start");return s.ok&&!s.done&&s.first==="Это начало"&&s.second==="продолжение."})())JS").toBool(),"Interactive paragraph review failed to find candidate");
        require(eval(*page,R"JS((()=>{const s=BookForge.reviewParagraphs("join");return s.ok&&s.done&&s.count===1&&document.getElementById("review-a").textContent==="Это начало продолжение."&&document.getElementById("review-b")?.localName==="span"})())JS").toBool(),"Interactive join lost text or ID");
        run(*page,"BookForge.command('undo')");
        require(eval(*page,"document.getElementById('review-b').localName==='p'").toBool(),"Interactive join did not undo");
        require(eval(*page,R"JS(BookForge.runScript('function Run(){var p=document.createElement("p");p.id="legacy-script-test";p.textContent="Тест";window.external.BeginUndoUnit(document,"test");document.getElementById("fbw_body").appendChild(p);window.external.EndUndoUnit(document); }').ok)JS").toBool(),"FBE Run/DOM/undo adapter did not run");
        require(eval(*page,"document.getElementById('legacy-script-test').namespaceURI===document.body.namespaceURI").toBool(),"Legacy script created invalid namespace");
        run(*page,"BookForge.command('undo')");
        require(eval(*page,"!document.getElementById('legacy-script-test')").toBool(),"Script undo did not restore document");
        require(eval(*page,R"JS((()=>{const s=BookForge.runScript('function Run(){var p=document.createElement("p");p.id="script-error";document.getElementById("fbw_body").appendChild(p);document.selection.createRange();}');return !s.ok&&!document.getElementById("script-error")})())JS").toBool(),"Unsupported FBE API did not roll back partial edits");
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
            waitFor([&]{return web->isEnabled()&&eval(*workspacePage,"typeof BookForge!=='undefined'").toBool()&&!code->isReadOnly();},"Workspace chapter not ready");
            QCoreApplication::processEvents();require(web->isEnabled()&&!code->document()->isModified(),"Syntax highlighting incorrectly entered source editing mode");
            auto *recent=window.findChild<QMenu*>("recentBooks");
            require(recent&&QSettings().value("files/recent").toStringList().contains(QFileInfo(source).canonicalFilePath()),"Recent book not recorded");
            auto *search=window.findChild<QAction*>("searchAction");auto *styles=window.findChild<QDockWidget*>("stylesDock");
            auto *pattern=window.findChild<QLineEdit*>("searchPattern");auto *scope=window.findChild<QComboBox*>("searchScope");
            auto *regex=window.findChild<QCheckBox*>("searchRegex");auto *results=window.findChild<QListWidget*>("searchResults");
            auto *findAll=window.findChild<QPushButton*>("findAll");auto *findNext=window.findChild<QPushButton*>("findNext");
            require(search&&styles&&pattern&&scope&&regex&&results&&findAll&&findNext,"Workspace tools missing");
            const auto scripts=dir.filePath("Scripts");require(QDir().mkpath(scripts+"/06_Чистка"),"Cannot create script library fixture");
            QFile scriptFile(scripts+"/06_Чистка/01_Test.js");require(scriptFile.open(QIODevice::WriteOnly)&&scriptFile.write("function Run() {}")>0,"Cannot write library fixture");scriptFile.close();
            QSettings().setValue("scripts/folder",scripts);
            auto *library=window.findChild<QMenu*>("scriptLibrary");
            require(library&&QMetaObject::invokeMethod(library,"aboutToShow",Qt::DirectConnection),"Script library menu missing");
            require(library->actions().size()==1&&library->actions().first()->menu()&&library->actions().first()->menu()->actions().size()==1&&library->actions().first()->menu()->actions().first()->text()=="01_Test","Script folder hierarchy did not load");
            QSettings().remove("scripts/folder");
            auto *currentStyle=window.findChild<QPushButton*>("editCurrentStyle");
            auto *cssSelector=window.findChild<QLineEdit*>("cssSelector");
            auto *cssRuleBox=window.findChild<QComboBox*>("cssRulesBox");
            auto *cssProps=window.findChild<QTableWidget*>("cssProperties");
            auto *applyCss=window.findChild<QPushButton*>("applyCssRule");
            require(currentStyle&&cssSelector&&cssRuleBox&&cssProps&&applyCss,"Current-style controls missing");
            require(eval(*workspacePage,"BookForge.jumpTo('formula')").toBool(),"Cannot select styled paragraph");
            currentStyle->click();
            waitFor([&]{return styles->isVisible()&&cssSelector->text()==".formula"&&cssRuleBox->currentIndex()==1;},"Current style did not open the correct CSS rule");
            require(cssProps->rowCount()==1&&cssProps->item(0,1),"Wrong CSS properties opened");
            cssProps->item(0,1)->setText("rgb(40, 50, 60)");applyCss->click();
            waitFor([&]{return web->isEnabled()&&eval(*workspacePage,"getComputedStyle(document.getElementById('formula')).color").toString()=="rgb(40, 50, 60)";},"Current style did not update the selected rule");
            styles->hide();
            window.activateWindow();web->setFocus();search->trigger();
            auto *mode=window.findChild<QComboBox*>("searchMode");require(mode,"Search mode missing");
            mode->setCurrentIndex(0);pattern->setText("bold\\s+word\\s+\\d+");regex->setChecked(true);findNext->click();
            try{waitFor([&]{return results->count()==1;},"Visual workspace regex results missing");waitFor([&]{return eval(*workspacePage,"getSelection().toString()").toString()=="bold word 42";},"Visual workspace regex selection missing");}
            catch(...){std::fprintf(stderr,"Search diagnostics: pattern=%s mode=%d results=%d, selection=%s\n",qPrintable(pattern->text()),mode->currentIndex(),results->count(),qPrintable(eval(*workspacePage,"getSelection().toString()").toString()));if(auto *status=window.findChild<QLabel*>("searchStatus"))std::fprintf(stderr,"Search status: %s\n",qPrintable(status->text()));std::fflush(stderr);throw;}

            scope->setCurrentIndex(1);pattern->setText("Second chapter");findAll->click();
            waitFor([&]{return results->count()==1;},"All-book search failed");
            scope->setCurrentIndex(0);
            if(auto *searchWindow=window.findChild<QDialog*>("searchDialog"))searchWindow->hide();
            window.activateWindow();dock->show();
            waitFor([&]{return code->toPlainText().contains("NAD+");},"Source dock did not show current XHTML");
            web->setFocus();
            require(eval(*workspacePage,"BookForge.jumpTo('cross')").toBool(),"Workspace selection for source sync failed");
            waitFor([&]{return code->textCursor().selectedText().contains("id=\"cross\"");},"Visual selection did not highlight source element");
            waitFor([&]{return !code->isReadOnly();},"Source editor not enabled");
            auto *replacement=window.findChild<QLineEdit*>("searchReplacement");
            auto *replaceOne=window.findChild<QPushButton*>("replaceOne");
            mode->setCurrentIndex(1);pattern->setText("NAD\\+");replacement->setText("NAD edited");findNext->click();
            waitFor([&]{return code->textCursor().selectedText()=="NAD+";},"Source regex selection failed");
            replaceOne->click();waitFor([&]{return code->toPlainText().contains("NAD edited");},"Source regex replacement failed");
            waitFor([&]{return web->isEnabled()&&!code->isReadOnly()&&eval(*workspacePage,"typeof BookForge!=='undefined' && document.body.textContent.includes('NAD edited')").toBool();},"Source search replacement did not update visual document");
            auto newCode=code->toPlainText();newCode.replace("NAD edited","NAD edited directly");
            code->setPlainText(newCode);
            try{waitFor([&]{return web->isEnabled()&&!code->isReadOnly()&&eval(*workspacePage,"typeof BookForge!=='undefined' && document.body.textContent.includes('NAD edited directly')").toBool();},"Automatic direct source edit did not update visual document");}
            catch(...){std::fprintf(stderr,"Direct source diagnostic: enabled=%d readonly=%d modified=%d codeMatches=%d visualMatches=%d\n",int(web->isEnabled()),int(code->isReadOnly()),int(code->document()->isModified()),int(code->toPlainText().contains("NAD edited directly")),int(eval(*workspacePage,"document.body.textContent.includes('NAD edited directly')").toBool()));std::fflush(stderr);throw;}
            const auto validCode=code->toPlainText();code->setPlainText("<bad>");
            QThread::msleep(900);QCoreApplication::processEvents();QThread::msleep(100);QCoreApplication::processEvents();
            require(code->toPlainText()=="<bad>"&&eval(*workspacePage,"document.body.textContent.includes('NAD edited')").toBool(),"Invalid source replaced last valid visual chapter");
            code->setPlainText(validCode);
            waitFor([&]{return web->isEnabled()&&!code->isReadOnly()&&eval(*workspacePage,"typeof BookForge!=='undefined'&&document.body.textContent.includes('NAD edited')").toBool();},"Corrected source did not recover");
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
        std::fprintf(stderr,"TEST EXCEPTION: %s\n",e.what());std::fflush(stderr);qCritical("%s", e.what());
        return 1;
    }
}
