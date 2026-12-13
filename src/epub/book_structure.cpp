#include "book_structure.h"
#include "book_tools.h"
#include <QDomDocument>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <QMap>
#include <QCryptographicHash>
#include <stdexcept>
#include <functional>
#include <algorithm>

namespace BookStructure {
namespace {
const QString opfNs="http://www.idpf.org/2007/opf",xhtmlNs="http://www.w3.org/1999/xhtml";
void fail(const char *message){throw std::runtime_error(message);}
QDomDocument parse(const QByteArray &bytes){
    if(bytes.size()>16*1024*1024)fail("XML resource too large");
    QDomDocument doc;QDomDocument::ParseOptions options(QDomDocument::ParseOption::UseNamespaceProcessing);
    options.setFlag(QDomDocument::ParseOption::PreserveSpacingOnlyNodes);
    if(!doc.setContent(bytes,options))fail("Cannot parse XML resource; structural edit aborted");
    return doc;
}
QByteArray xml(QDomDocument doc){return BookTools::compactNamespaces(BookTools::encodeText(doc.toString(-1),true));}
QDomElement child(QDomElement parent,const QString &name){
    for(auto e=parent.firstChildElement();!e.isNull();e=e.nextSiblingElement())if(e.localName()==name)return e;
    return {};
}
QList<QDomElement> elements(QDomElement root){
    QList<QDomElement> out;auto visit=[&](auto &&self,QDomElement e)->void{
        out.append(e);for(auto n=e.firstChildElement();!n.isNull();n=n.nextSiblingElement())self(self,n);
    };visit(visit,root);return out;
}
QDomElement body(QDomDocument &d){auto e=child(d.documentElement(),"body");if(e.isNull())fail("XHTML body missing");return e;}
QDomElement manifest(QDomDocument &d){auto e=child(d.documentElement(),"manifest");if(e.isNull())fail("Manifest missing");return e;}
QDomElement spine(QDomDocument &d){auto e=child(d.documentElement(),"spine");if(e.isNull())fail("Spine missing");return e;}
QDomElement byId(QDomElement parent,const QString &attribute,const QString &id){
    for(auto e=parent.firstChildElement();!e.isNull();e=e.nextSiblingElement())if(e.attribute(attribute)==id)return e;
    return {};
}
const EpubResource &resource(const EpubBook &book,const QString &entry){
    for(const auto &r:book.resources)if(r.archivePath==entry)return r;
    fail("Resource not found in manifest");throw std::runtime_error("Resource missing");
}
bool nav(const EpubResource &r){return r.properties.split(QRegularExpression("\\s+"),Qt::SkipEmptyParts).contains("nav");}
QString uniquePath(const QString &snapshot,const QString &requested){
    QSet<QString> used;for(const auto &p:EpubArchive::entryPaths(snapshot))used.insert(p.toCaseFolded());
    QFileInfo file(requested);QString path=requested;int n=2;
    while(used.contains(path.toCaseFolded()))path=file.path()+"/"+file.completeBaseName()+"-"+QString::number(n++)+(file.suffix().isEmpty()?"":"."+file.suffix());return QDir::cleanPath(path);
}
QString uniqueId(const EpubBook &book,const QString &base){
    QSet<QString> ids;for(const auto &r:book.resources)ids.insert(r.id);
    QString id=base;int n=2;while(ids.contains(id))id=base+"-"+QString::number(n++);return id;
}
QDomElement addManifest(QDomDocument &d,const EpubBook &book,const QString &path,const QString &mime,const QString &id){
    auto m=manifest(d);auto item=d.createElementNS(opfNs,m.prefix().isEmpty()?"item":m.prefix()+":item");
    item.setAttribute("id",id);item.setAttribute("href",relativeUrl(book.packagePath,path));item.setAttribute("media-type",mime);m.appendChild(item);return item;
}
QSet<QString> ids(const QDomElement &root){
    QSet<QString> out;for(const auto &e:elements(root)){if(!e.attribute("id").isEmpty())out.insert(e.attribute("id"));if(!e.attribute("name").isEmpty()&&e.localName()=="a")out.insert(e.attribute("name"));}return out;
}
void rejectBase(const QDomDocument &doc){
    for(const auto &e:elements(doc.documentElement()))
        if(e.hasAttribute("xml:base")||e.hasAttributeNS("http://www.w3.org/XML/1998/namespace","base")||e.localName()=="base")
            fail("xml:base / HTML base is not supported for safe structural edits");
}
struct Link{QString path,fragment;bool local=false;QString query;};
Link resolve(const QString &origin,const QString &value){
    QUrl href(value,QUrl::StrictMode);if(!href.isValid()||!href.isRelative()||!href.authority().isEmpty()||value.startsWith('/'))return {};
    QUrl base("https://bookforge.invalid");base.setPath("/"+origin,QUrl::DecodedMode);
    const auto u=base.resolved(href);if(u.host()!="bookforge.invalid"||u.scheme()!="https")return {};
    QString path=u.path(QUrl::FullyDecoded).mid(1);if(path.isEmpty())return {};
    return {path,u.fragment(QUrl::FullyDecoded),true,u.query(QUrl::FullyEncoded)};
}
using MapLink=std::function<Link(Link)>;
QString mappedUrl(const QString &oldOrigin,const QString &newOrigin,const QString &value,const MapLink &map){
    auto l=resolve(oldOrigin,value);if(!l.local)return value;
    auto t=map(l);if(!t.local)return value;
    if(oldOrigin==newOrigin&&t.path==l.path&&t.fragment==l.fragment)return value;
    auto next=relativeUrl(newOrigin,t.path,t.fragment);
    if(!t.query.isEmpty()){const auto position=next.indexOf('#');if(position<0)next+="?"+t.query;else next.insert(position,"?"+t.query);}
    return next;
}
QString rewriteCssUrls(QString css,const QString &oldOrigin,const QString &newOrigin,const MapLink &map){
    // Match comments first so references in comments are never rewritten.
    const QRegularExpression rx(R"RX(/\*[\s\S]*?\*/|url\(\s*(?:"([^"]*)"|'([^']*)'|([^\s)"']+))\s*\)|@import\s+(?:"([^"]*)"|'([^']*)'))RX",QRegularExpression::CaseInsensitiveOption);
    auto matches=rx.globalMatch(css);QList<QPair<QPair<int,int>,QString>> edits;
    while(matches.hasNext()){
        const auto m=matches.next();for(int group=1;group<=5;++group)if(m.capturedStart(group)>=0){
            const auto value=m.captured(group);
            // CSS escaped URLs require a parser that understands escape
            // sequences. Refuse rather than leave an unnoticed stale path.
            if(value.contains('\\')&&!value.startsWith("data:",Qt::CaseInsensitive))fail("CSS содержит экранированный URL; проверьте его перед изменением ресурсов.");
            const auto next=mappedUrl(oldOrigin,newOrigin,value,map);if(next!=value)edits.append({{int(m.capturedStart(group)),int(m.capturedLength(group))},next});break;
        }
    }
    for(auto it=edits.crbegin();it!=edits.crend();++it)css.replace(it->first.first,it->first.second,it->second);
    return css;
}
bool rewrite(QDomDocument &doc,const QString &oldOrigin,const QString &newOrigin,const MapLink &map,bool resources=false){
    bool changed=false;rejectBase(doc);
    for(auto e:elements(doc.documentElement())){
        auto attrs=e.attributes();for(int i=0;i<attrs.count();++i){
            auto a=attrs.item(i).toAttr();const auto key=a.localName().isEmpty()?a.name():a.localName();
            if(key!="href"&&key!="src"&&key!="poster"&&key!="data"&&key!="longdesc")continue;
            if(a.value().isEmpty())continue;
            const auto next=mappedUrl(oldOrigin,newOrigin,a.value(),map);
            if(next!=a.value()){a.setValue(next);changed=true;}
        }
        if(resources){
            if(e.hasAttribute("style")){const auto before=e.attribute("style"),after=rewriteCssUrls(before,oldOrigin,newOrigin,map);if(after!=before){e.setAttribute("style",after);changed=true;}}
            if(e.localName()=="style"){const auto before=e.text(),after=rewriteCssUrls(before,oldOrigin,newOrigin,map);if(after!=before){while(!e.firstChild().isNull())e.removeChild(e.firstChild());e.appendChild(doc.createTextNode(after));changed=true;}}
            if(e.hasAttribute("srcset")){
                const auto before=e.attribute("srcset");if(before.contains("data:",Qt::CaseInsensitive))fail("Набор srcset с data: требует ручной проверки.");
                auto parts=before.split(',');for(auto &part:parts){const auto m=QRegularExpression(R"(^\s*(\S+))").match(part);if(m.hasMatch())part.replace(m.capturedStart(1),m.capturedLength(1),mappedUrl(oldOrigin,newOrigin,m.captured(1),map));}
                const auto after=parts.join(',');if(after!=before){e.setAttribute("srcset",after);changed=true;}
            }
        }
        if(QFileInfo(oldOrigin).path()!=QFileInfo(newOrigin).path()&&
            (e.hasAttribute("srcset")||e.attribute("style").contains("url(",Qt::CaseInsensitive)||(e.localName()=="style"&&e.text().contains("url(",Qt::CaseInsensitive))))
            fail("Relative URLs in inline CSS/srcset across directories need manual review before merging");
    }return changed;
}
void rewriteOther(Edit &edit,const QString &snapshot,const EpubBook &book,const QSet<QString> &exclude,const MapLink &map){
    for(const auto &r:book.resources){
        if(exclude.contains(r.archivePath)||r.archivePath.isEmpty())continue;
        if(r.mediaType!="application/xhtml+xml"&&r.mediaType!="application/x-dtbncx+xml"&&r.mediaType!="image/svg+xml")continue;
        auto data=EpubArchive::read(snapshot,r.archivePath);auto doc=parse(data);
        if(rewrite(doc,r.archivePath,r.archivePath,map))edit.changes.insert(r.archivePath,xml(doc));
    }
}
void rewriteGuide(QDomDocument &package,const QString &path,const MapLink &map){
    auto guide=child(package.documentElement(),"guide");if(guide.isNull())return;
    for(auto e:elements(guide))if(e.hasAttribute("href")){
        auto l=resolve(path,e.attribute("href"));if(!l.local)continue;auto t=map(l);
        if(t.path!=l.path||t.fragment!=l.fragment)e.setAttribute("href",relativeUrl(path,t.path,t.fragment));
    }
}
QDomElement locate(QDomElement b,const QVariantList &path){
    for(const auto &v:path){int i=v.toInt();if(i<0)fail("Invalid split position");auto n=b.firstChildElement();while(i--&& !n.isNull())n=n.nextSiblingElement();if(n.isNull())fail("Split position is no longer valid");b=n;}
    return b;
}
void trimAt(QDomElement selected,QDomElement b,bool right){
    // Left excludes the selected block; right includes it. Keep surrounding
    // section wrappers and prune siblings along the complete ancestor chain.
    auto node=selected;
    while(node!=b){
        auto p=node.parentNode().toElement();if(p.isNull())fail("Invalid split ancestor");
        if(right){for(auto n=node.previousSibling();!n.isNull();){auto prev=n.previousSibling();p.removeChild(n);n=prev;}}
        else{for(auto n=node.nextSibling();!n.isNull();){auto next=n.nextSibling();p.removeChild(n);n=next;}if(node==selected)p.removeChild(node);}
        node=p;
    }
}
bool content(const QDomElement &b){
    if(!b.text().trimmed().isEmpty())return true;
    for(const auto &e:elements(b))if(e.localName()=="img"||e.localName()=="svg"||e.localName()=="table"||e.localName()=="hr")return true;return false;
}
void guardChapter(const EpubResource &r){
    if(!r.editable()||!r.inSpine||nav(r))fail("Select an ordinary XHTML chapter in the reading order, not the navigation document");
}
}
QString relativeUrl(const QString &from,const QString &to,const QString &fragment){
    if(from==to&&!fragment.isEmpty()){QUrl url;url.setFragment(fragment,QUrl::DecodedMode);return url.toString(QUrl::FullyEncoded);}
    QString relative=QDir(QFileInfo(from).path()).relativeFilePath(to);
    // QDir relativeFilePath expects absolute paths for reliable cross-directory calculation.
    relative=QDir("/"+QFileInfo(from).path()).relativeFilePath("/"+to);
    QUrl u;u.setPath(relative,QUrl::DecodedMode);if(!fragment.isEmpty())u.setFragment(fragment,QUrl::DecodedMode);return u.toString(QUrl::FullyEncoded);
}
Edit split(const QString &snapshot,const QString &entry,const QVariantList &path,const QString &tag){
    auto book=EpubArchive::inspect(snapshot);const auto &r=resource(book,entry);guardChapter(r);
    if(path.isEmpty())fail("Select the paragraph that should begin the new chapter");
    auto original=parse(EpubArchive::read(snapshot,entry));rejectBase(original);
    auto left=original.cloneNode(true).toDocument(),right=original.cloneNode(true).toDocument();
    auto lb=body(left),rb=body(right),ln=locate(lb,path),rn=locate(rb,path);
    if(ln.localName()!=tag||rn.localName()!=tag)fail("Split position changed; select the paragraph again");
    trimAt(ln,lb,false);trimAt(rn,rb,true);
    if(!content(lb)||!content(rb))fail("Split would create an empty chapter; choose another paragraph");
    auto leftIds=ids(lb);for(auto e:elements(rb)){if(leftIds.contains(e.attribute("id")))e.removeAttribute("id");if(e.localName()=="a"&&leftIds.contains(e.attribute("name")))e.removeAttribute("name");}
    auto moved=ids(rb);QFileInfo info(entry);auto next=uniquePath(snapshot,info.path()+"/"+info.completeBaseName()+"-part.xhtml");
    auto newId=uniqueId(book,r.id+"-part");
    auto package=parse(EpubArchive::read(snapshot,book.packagePath));auto oldItem=byId(manifest(package),"id",r.id);
    if(oldItem.isNull()||oldItem.hasAttribute("media-overlay")||oldItem.hasAttribute("fallback"))fail("Chapters with media overlays/fallbacks require manual restructuring");
    auto item=addManifest(package,book,next,r.mediaType,newId);
    if(oldItem.hasAttribute("properties"))item.setAttribute("properties",oldItem.attribute("properties"));
    auto sp=spine(package);auto ref=byId(sp,"idref",r.id);if(ref.isNull())fail("Spine chapter missing");
    auto nextRef=ref.cloneNode(true).toElement();nextRef.setAttribute("idref",newId);nextRef.removeAttribute("id");sp.insertAfter(nextRef,ref);
    MapLink map=[&](Link l){if(l.path==entry&&!l.fragment.isEmpty()&&moved.contains(l.fragment))l.path=next;return l;};
    rewrite(left,entry,entry,map);rewrite(right,entry,next,map);rewriteGuide(package,book.packagePath,map);
    Edit edit;edit.target=next;edit.resource=next;edit.changes.insert(entry,xml(left));edit.additions.insert(next,xml(right));
    rewriteOther(edit,snapshot,book,{entry},map);edit.changes.insert(book.packagePath,xml(package));
    EpubArchive::validateXhtml(edit.changes.value(entry));EpubArchive::validateXhtml(edit.additions.value(next));return edit;
}
Edit merge(const QString &snapshot,const QString &first,const QString &second){
    auto book=EpubArchive::inspect(snapshot);const auto &a=resource(book,first),&b=resource(book,second);guardChapter(a);guardChapter(b);
    int index=book.readingOrder.indexOf(a.id);if(index<0||index+1>=book.readingOrder.size()||book.readingOrder[index+1]!=b.id)fail("Only adjacent chapters can be merged in reading order");
    auto l=parse(EpubArchive::read(snapshot,first)),r=parse(EpubArchive::read(snapshot,second));rejectBase(l);rejectBase(r);
    auto lb=body(l),rb=body(r);auto leftIds=ids(lb),rightIds=ids(rb);
    for(const auto &id:rightIds)if(leftIds.contains(id))fail("Duplicate anchor IDs; rename duplicate anchors before merging");
    auto package=parse(EpubArchive::read(snapshot,book.packagePath));auto m=manifest(package),sp=spine(package);
    auto oldA=byId(m,"id",a.id),oldB=byId(m,"id",b.id);
    if(oldA.isNull()||oldB.isNull()||oldA.hasAttribute("media-overlay")||oldB.hasAttribute("media-overlay")||oldB.hasAttribute("fallback")||oldA.hasAttribute("fallback"))fail("Media-overlay/fallback chapters require manual merging");
    for(auto e:elements(package.documentElement()))if(e!=oldB&&e.attribute("fallback")==b.id)fail("Chapter is referenced as fallback");
    auto secondRef=byId(sp,"idref",b.id);if(secondRef.isNull())fail("Second spine chapter missing");
    const auto itemId=oldB.attribute("id"),refId=secondRef.attribute("id");
    for(auto e:elements(package.documentElement()))if(e.attribute("refines")=="#"+itemId||(!refId.isEmpty()&&e.attribute("refines")=="#"+refId))fail("Chapter has OPF refinements; merge manually");
    QString anchor="bf-merged-"+b.id;int n=2;while(leftIds.contains(anchor)||rightIds.contains(anchor))anchor="bf-merged-"+b.id+"-"+QString::number(n++);
    MapLink map=[&](Link x){if(x.path==second){x.path=first;if(x.fragment.isEmpty())x.fragment=anchor;}return x;};
    rewrite(l,first,first,map);rewrite(r,second,first,map);
    auto lh=child(l.documentElement(),"head"),rh=child(r.documentElement(),"head");
    // Preserve the second chapter's styles; deduplicate exact linked sheets.
    for(auto e=rh.firstChildElement();!e.isNull();e=e.nextSiblingElement()){
        if(e.localName()!="style"&&!(e.localName()=="link"&&e.attribute("rel").contains("stylesheet",Qt::CaseInsensitive)))continue;
        bool duplicate=false;for(auto x=lh.firstChildElement();!x.isNull();x=x.nextSiblingElement()){
            if(e.localName()==x.localName()&&((e.localName()=="style"&&e.text()==x.text())||(e.localName()=="link"&&e.attribute("href")==x.attribute("href")))){duplicate=true;break;}
        }
        if(!duplicate)lh.appendChild(l.importNode(e,true));
    }
    auto marker=l.createElementNS(xhtmlNs,"span");marker.setAttribute("id",anchor);lb.appendChild(marker);
    auto section=l.createElementNS(xhtmlNs,"div");
    for(int i=0;i<rb.attributes().count();++i){auto at=rb.attributes().item(i).toAttr();if(!at.name().startsWith("xmlns"))section.setAttributeNS(at.namespaceURI(),at.name(),at.value());}
    for(auto n=rb.firstChild();!n.isNull();n=n.nextSibling())section.appendChild(l.importNode(n,true));lb.appendChild(section);
    m.removeChild(oldB);sp.removeChild(secondRef);rewriteGuide(package,book.packagePath,map);
    auto props=oldA.attribute("properties").split(' ',Qt::SkipEmptyParts);
    for(const auto &p:oldB.attribute("properties").split(' ',Qt::SkipEmptyParts))if(!props.contains(p))props.append(p);
    if(!props.isEmpty())oldA.setAttribute("properties",props.join(' '));
    Edit edit;edit.target=first;edit.removals={second};edit.changes.insert(first,xml(l));
    rewriteOther(edit,snapshot,book,{first,second},map);edit.changes.insert(book.packagePath,xml(package));
    EpubArchive::validateXhtml(edit.changes.value(first));return edit;
}
Edit renameResources(const QString &snapshot,const QString &entry,const QHash<QString,QString> &newNames){
    const auto book=EpubArchive::inspect(snapshot);QHash<QString,QString> paths;QSet<QString> occupied;
    for(const auto &p:EpubArchive::entryPaths(snapshot))occupied.insert(p.toCaseFolded());
    for(auto it=newNames.cbegin();it!=newNames.cend();++it){
        const auto &r=resource(book,it.key());const auto name=it.value().trimmed();
        if(r.archivePath.isEmpty()||name.isEmpty()||name=="."||name==".."||name.contains(QRegularExpression(R"([/\\:*?"<>|#%\x00-\x1f])"))||
           QFileInfo(name).suffix().compare(QFileInfo(it.key()).suffix(),Qt::CaseInsensitive)!=0)fail("Укажите имя без пути с исходным расширением.");
        const auto next=QDir::cleanPath(QFileInfo(it.key()).path()+"/"+name);if(next==it.key())continue;
        if(occupied.contains(next.toCaseFolded()))fail("Имя ресурса уже занято. Выберите уникальные имена.");
        occupied.insert(next.toCaseFolded());paths[it.key()]=next;
    }
    Edit edit;edit.target=paths.value(entry,entry);if(paths.isEmpty())return edit;
    // Embedded font obfuscation and DRM use path-dependent metadata outside
    // the manifest. Do not move encrypted entries without rewriting it.
    if(EpubArchive::entryPaths(snapshot).contains("META-INF/encryption.xml")){
        for(auto it=paths.cbegin();it!=paths.cend();++it){const auto &r=resource(book,it.key());if(!r.editable()&&r.mediaType!="text/css")fail("EPUB содержит encryption.xml: переименование бинарных ресурсов небезопасно.");}
    }
    auto package=parse(EpubArchive::read(snapshot,book.packagePath));
    MapLink map=[&](Link l){if(paths.contains(l.path))l.path=paths.value(l.path);return l;};
    rewrite(package,book.packagePath,book.packagePath,map,true);edit.changes[book.packagePath]=xml(package);
    for(const auto &r:book.resources){
        if(r.archivePath.isEmpty())continue;const auto old=r.archivePath,next=paths.value(old,old);
        if(old==next&&r.mediaType!="text/css"&&!r.editable()&&r.mediaType!="application/x-dtbncx+xml"&&r.mediaType!="image/svg+xml"&&r.mediaType!="application/smil+xml")continue;
        auto bytes=EpubArchive::read(snapshot,old);bool changed=false;
        if(r.mediaType=="text/css"){
            const auto before=BookTools::decodeText(bytes),after=rewriteCssUrls(before,old,next,map);
            if(before!=after){bytes=BookTools::encodeText(after,false);changed=true;}
        }else if(r.editable()||r.mediaType=="application/x-dtbncx+xml"||r.mediaType=="image/svg+xml"||r.mediaType=="application/smil+xml"){
            auto doc=parse(bytes);if(rewrite(doc,old,next,map,true)){bytes=xml(doc);changed=true;}
        }
        if(old!=next){edit.removals.append(old);edit.additions[next]=bytes;}else if(changed)edit.changes[old]=bytes;
    }
    edit.resource=edit.target;return edit;
}
Edit renameResource(const QString &snapshot,const QString &entry,const QString &newName){return renameResources(snapshot,entry,{{entry,newName}});}
Edit removeResources(const QString &snapshot,const QString &entry,const QStringList &paths){
    const auto book=EpubArchive::inspect(snapshot);QSet<QString> removed(paths.begin(),paths.end()),removedIds;
    Edit edit;edit.target=removed.contains(entry)?QString():entry;if(removed.isEmpty())return edit;
    if(EpubArchive::entryPaths(snapshot).contains("META-INF/encryption.xml"))for(const auto &p:removed){
        const auto &r=resource(book,p);if(!r.editable()&&r.mediaType!="text/css")fail("EPUB содержит encryption.xml: удаление бинарных ресурсов небезопасно.");
    }
    for(const auto &p:removed){
        const auto &r=resource(book,p);if(nav(r)||r.mediaType=="application/x-dtbncx+xml"||r.properties.split(' ').contains("cover-image"))fail("Нельзя удалять обязательное оглавление или обложку.");
        removedIds.insert(r.id);
    }
    auto package=parse(EpubArchive::read(snapshot,book.packagePath));auto m=manifest(package),sp=spine(package);
    for(auto e=m.firstChildElement();!e.isNull();){auto next=e.nextSiblingElement();if(removedIds.contains(e.attribute("id")))m.removeChild(e);e=next;}
    for(auto e=sp.firstChildElement();!e.isNull();){auto next=e.nextSiblingElement();if(removedIds.contains(e.attribute("idref")))sp.removeChild(e);e=next;}
    bool hasChapter=false;for(const auto &r:book.resources)if(r.inSpine&&r.editable()&&!removed.contains(r.archivePath)){hasChapter=true;break;}
    if(!hasChapter)fail("В книге должен остаться хотя бы один XHTML в порядке чтения.");
    for(auto e:elements(package.documentElement())){
        for(const auto &attribute:QStringList{"fallback","media-overlay","content"})
            if(removedIds.contains(e.attribute(attribute)))fail("Ресурс используется в метаданных или манифесте.");
        if(removedIds.contains(e.attribute("refines").mid(1)))fail("Ресурс используется в метаданных.");
    }
    QString origin=book.packagePath;
    MapLink check=[&](Link l){if(removed.contains(l.path))throw std::runtime_error(QString("Ресурс %1 используется в %2. Сначала удалите ссылку или включите ссылающийся ресурс в выделение.").arg(l.path,origin).toStdString());return l;};
    rewrite(package,origin,origin,check,true);
    for(const auto &r:book.resources){
        if(r.archivePath.isEmpty()||removed.contains(r.archivePath))continue;origin=r.archivePath;
        if(r.mediaType=="text/css"){rewriteCssUrls(BookTools::decodeText(EpubArchive::read(snapshot,origin)),origin,origin,check);}
        else if(r.editable()||r.mediaType=="application/x-dtbncx+xml"||r.mediaType=="image/svg+xml"||r.mediaType=="application/smil+xml"){
            auto doc=parse(EpubArchive::read(snapshot,origin));rewrite(doc,origin,origin,check,true);
        }
    }
    edit.changes[book.packagePath]=xml(package);edit.removals=paths;return edit;
}
Edit elementProperties(const QString &snapshot,const QString &entry,const QVariantList &path,const QString &tag,const QVariantMap &properties){
    const auto book=EpubArchive::inspect(snapshot);resource(book,entry);
    auto doc=parse(EpubArchive::read(snapshot,entry));auto e=locate(body(doc),path);
    if(path.isEmpty()||e.localName()!=tag)fail("Элемент изменился. Выберите его ещё раз.");
    const auto old=e.attribute("id"),id=properties.value("id").toString().trimmed();
    if(id!=old&&!id.isEmpty()&&(ids(doc.documentElement()).contains(id)||id.contains(QRegularExpression(R"(\s|#|[\x00-\x1f])"))))fail("ID уже используется или содержит недопустимые символы.");
    if(!old.isEmpty()&&old!=id&&id.isEmpty())fail("Чтобы не потерять ссылки, существующий ID можно переименовать, но нельзя удалить этим инструментом.");
    Edit edit;edit.target=entry;
    if(!old.isEmpty()&&old!=id){
        MapLink map=[&](Link l){if(l.path==entry&&l.fragment==old)l.fragment=id;return l;};
        rewrite(doc,entry,entry,map);rewriteOther(edit,snapshot,book,{entry},map);
        auto package=parse(EpubArchive::read(snapshot,book.packagePath));if(rewrite(package,book.packagePath,book.packagePath,map))edit.changes[book.packagePath]=xml(package);
        for(auto n:elements(doc.documentElement()))for(const auto &key:QStringList{"headers","aria-labelledby","aria-describedby","aria-controls","for"}){
            if(!n.hasAttribute(key))continue;auto values=n.attribute(key).split(QRegularExpression("\\s+"),Qt::SkipEmptyParts);
            if(values.contains(old)){values.replaceInStrings(QRegularExpression("^"+QRegularExpression::escape(old)+"$"),id);n.setAttribute(key,values.join(' '));}
        }
    }
    for(const auto &key:QStringList{"id","className","title","style"})if(properties.contains(key)){
        const auto attr=key=="className"?QString("class"):key;
        const auto v=key=="id"?id:properties.value(key).toString();if(v.isEmpty())e.removeAttribute(attr);else e.setAttribute(attr,v);
    }
    edit.changes[entry]=xml(doc);if(!edit.changes.contains(book.packagePath))edit.changes[book.packagePath]=EpubArchive::read(snapshot,book.packagePath);return edit;
}
Edit addImage(const QString &snapshot,const QString &entry,const QString &name,const QByteArray &bytes,const QString &mime){
    if(bytes.isEmpty()||bytes.size()>64*1024*1024||!(mime=="image/png"||mime=="image/jpeg"||mime=="image/gif"))fail("Unsupported or oversized image");
    auto book=EpubArchive::inspect(snapshot);resource(book,entry);
    auto package=parse(EpubArchive::read(snapshot,book.packagePath));QString stem=QFileInfo(name).completeBaseName();
    stem.replace(QRegularExpression("[^a-zA-Z0-9_-]+"),"-");if(stem.isEmpty())stem="image";
    QString ext=mime=="image/png"?".png":mime=="image/jpeg"?".jpg":".gif";
    auto path=uniquePath(snapshot,QFileInfo(book.packagePath).path()+"/Images/"+stem+ext);
    addManifest(package,book,path,mime,uniqueId(book,"bf-image"));
    Edit edit;edit.target=entry;edit.resource=path;edit.additions.insert(path,bytes);edit.changes.insert(book.packagePath,xml(package));return edit;
}
Edit globalStyles(const QString &snapshot,const QString &entry){
    auto book=EpubArchive::inspect(snapshot);auto package=parse(EpubArchive::read(snapshot,book.packagePath));
    QString path;
    for(const auto &r:book.resources)if(r.mediaType=="text/css"&&QFileInfo(r.archivePath).fileName().startsWith("bookforge-global")&&EpubArchive::read(snapshot,r.archivePath).contains("BookForge: common element styles")){path=r.archivePath;break;}
    Edit edit;edit.target=entry;
    if(path.isEmpty()){
        path=uniquePath(snapshot,QDir::cleanPath(QFileInfo(book.packagePath).path()+"/Styles/bookforge-global.css"));
        addManifest(package,book,path,"text/css",uniqueId(book,"bf-global-styles"));
        edit.changes.insert(book.packagePath,xml(package));
        QByteArray css="/* BookForge: common element styles */\n";
        for(const auto &selector:QStringList{"body","p","h1","h2","h3","h4","h5","h6","blockquote","li","a","img","figcaption","caption","table","td","th",".bf-image-caption",".bf-table-title",".bf-navigation"})css+=selector.toUtf8()+" {\n}\n";
        css.replace(".bf-navigation {\n}"," .bf-navigation {\n  background-color: #e7f2ff;\n  border: 1px solid #9abfdf;\n  border-radius: 10px;\n  font-family: 'Google Sans', Arial, sans-serif;\n  padding: 0.7em 1em;\n}");
        edit.additions.insert(path,css);
    }
    if(!edit.additions.contains(path)){
        auto css=BookTools::decodeText(EpubArchive::read(snapshot,path));const auto previous=css;
        auto rules=BookTools::cssRules(css);QSet<QString> selectors;for(const auto &r:rules)selectors.insert(r.selector.trimmed());
        for(const auto &selector:QStringList{"caption","figcaption","table","td","th","a",".bf-image-caption",".bf-table-title",".bf-navigation"})
            if(!selectors.contains(selector))css=BookTools::newCssRule(css,selector,{});
        if(css!=previous)edit.changes[path]=BookTools::encodeText(css,false);
    }
    edit.resource=path;
    for(const auto &r:book.resources)if(r.editable()){
        auto doc=parse(EpubArchive::read(snapshot,r.archivePath));rejectBase(doc);auto head=child(doc.documentElement(),"head");if(head.isNull())fail("XHTML head missing");
        QDomElement link;bool changed=false;
        for(auto e=head.firstChildElement();!e.isNull();){auto next=e.nextSiblingElement();
            if(e.localName()=="link"&&e.attribute("rel").contains("stylesheet",Qt::CaseInsensitive)&&resolve(r.archivePath,e.attribute("href")).path==path){
                if(link.isNull())link=e;else{head.removeChild(e);changed=true;}}
            e=next;
        }
        if(link.isNull()){link=doc.createElementNS(xhtmlNs,"link");link.setAttribute("rel","stylesheet");link.setAttribute("type","text/css");link.setAttribute("href",relativeUrl(r.archivePath,path));head.appendChild(link);changed=true;}
        else if(!link.nextSiblingElement().isNull()){head.appendChild(link);changed=true;}
        if(changed)edit.changes.insert(r.archivePath,xml(doc));
    }
    if(!edit.changes.isEmpty()&&!edit.changes.contains(book.packagePath))edit.changes.insert(book.packagePath,EpubArchive::read(snapshot,book.packagePath));
    return edit;
}
Edit globalRule(const QString &snapshot,const QString &entry,const QString &from,const QString &selector,QList<BookTools::CssProperty> props,bool remove){
    auto edit=globalStyles(snapshot,entry);const auto book=EpubArchive::inspect(snapshot);
    auto text=BookTools::decodeText(edit.additions.contains(edit.resource)?edit.additions.value(edit.resource):edit.changes.contains(edit.resource)?edit.changes.value(edit.resource):EpubArchive::read(snapshot,edit.resource));
    for(auto &p:props){
        if(from!=edit.resource&&p.value.contains("url(",Qt::CaseInsensitive))fail("Для общего правила с url() укажите путь относительно общей таблицы CSS");
        if(p.name!="/* */"&&!p.value.contains("!important",Qt::CaseInsensitive))p.value+=" !important";
    }
    auto upsert=[&](const QString &name,const QList<BookTools::CssProperty> &values,bool del){
        const auto rules=BookTools::cssRules(text);
        for(const auto &r:rules)if(r.selector.trimmed()==name.trimmed()&&r.editable){
            if(del)text.remove(r.start,r.close-r.start+1);else text=BookTools::rewriteCssRule(text,r,name,values);return;
        }
        if(!del)text=BookTools::newCssRule(text,name,values);
    };
    upsert(selector,props,remove);
    // Imported EPUBs often pin fonts on links and spans. Override that legacy
    // inline typography as well, while keeping explicitly assigned new classes.
    if(QRegularExpression("^(?:p|h[1-6]|li|caption|figcaption|blockquote|\\.[\\p{L}_][\\p{L}\\p{N}_-]*)$").match(selector.trimmed()).hasMatch()){
        QList<BookTools::CssProperty> font;for(const auto &p:props)if(p.name=="font-family"||p.name=="font-size")font.append(p);
        upsert(selector.trimmed()+" :where(a, span, font):not([data-bf-style])",font,remove||font.isEmpty());
        if(selector.trimmed()=="p"){
            upsert(":where(ol, ul) > li",font,remove||font.isEmpty());
            upsert(":where(ol, ul) > li :where(a, span, font):not([data-bf-style])",font,remove||font.isEmpty());
        }
    }
    const auto bytes=BookTools::encodeText(text,false);
    if(edit.additions.contains(edit.resource))edit.additions[edit.resource]=bytes;else edit.changes[edit.resource]=bytes;
    if(!edit.changes.contains(book.packagePath))edit.changes.insert(book.packagePath,EpubArchive::read(snapshot,book.packagePath));
    return edit;
}
QList<Target> linkTargets(const QByteArray &xhtml){
    auto d=parse(xhtml);auto b=body(d);QList<Target> out;
    for(auto e:elements(b)){
        const QString tag=e.localName();if(!QRegularExpression("^(h[1-6]|img|figure|table|figcaption|caption)$").match(tag).hasMatch()&&e.attribute("id").isEmpty())continue;
        QString title=e.text().simplified();if(tag=="img")title=e.attribute("alt").isEmpty()?e.attribute("src"):e.attribute("alt");
        if(tag=="table"){auto c=child(e,"caption");if(!c.isNull())title=c.text().simplified();}
        if(title.isEmpty())title=e.attribute("id");
        if(title.isEmpty())title="(пустой "+tag.toUpper()+")";
        if(!e.attribute("id").isEmpty()&&title!=e.attribute("id"))title+="  [#"+e.attribute("id")+"]";
        QVariantList path;for(auto n=e;n!=b;n=n.parentNode().toElement()){int i=0;for(auto prev=n.previousSiblingElement();!prev.isNull();prev=prev.previousSiblingElement())++i;path.prepend(i);}
        out.append({tag,title.left(140),e.attribute("id"),path});
    }return out;
}
QByteArray ensureAnchor(const QByteArray &xhtml,const Target &target,const QString &id){
    auto d=parse(xhtml);auto e=locate(body(d),target.path);if(e.localName()!=target.tag||ids(d.documentElement()).contains(id))fail("Target changed or anchor already exists");
    e.setAttribute("id",id);return xml(d);
}
QHash<QString,QByteArray> navigation(const EpubBook &book,const std::function<QByteArray(const QString &)> &read,bool enabled){
    struct Head{QString path,id,text;int level,parent;QDomElement element;QList<int> children;};
    QHash<QString,QDomDocument> docs;QHash<QString,QByteArray> originals;QStringList order;QSet<QString> changed;
    for(const auto &id:book.readingOrder)for(const auto &r:book.resources)if(r.id==id&&r.editable()&&!nav(r)&&!order.contains(r.archivePath)){order.append(r.archivePath);break;}
    QString navPath;for(const auto &r:book.resources)if(r.editable()&&nav(r)){navPath=r.archivePath;break;}
    QStringList all=order;if(!navPath.isEmpty()&&!all.contains(navPath))all.append(navPath);
    for(const auto &path:all){auto data=read(path);originals[path]=data;auto d=parse(data);auto b=body(d);
        for(auto e:elements(b))if(e.attribute("data-bf-navigation")=="1"){e.parentNode().removeChild(e);changed.insert(path);}
        docs.insert(path,d);
    }
    QHash<QString,QByteArray> result;
    if(!enabled){
        for(const auto &path:all){auto &d=docs[path];auto head=child(d.documentElement(),"head");
            for(auto e=head.firstChildElement();!e.isNull();){auto next=e.nextSiblingElement();if(e.localName()=="style"&&e.attribute("id")=="bf-navigation-defaults"){head.removeChild(e);changed.insert(path);}e=next;}
        }
        for(const auto &path:changed)result[path]=xml(docs[path]);return result;
    }
    if(order.isEmpty())return result;
    QList<Head> headings;QList<int> stack;
    auto uniqueAnchor=[](QDomElement root,const QString &stem){auto used=ids(root);auto id=stem;int i=2;while(used.contains(id))id=stem+"-"+QString::number(i++);return id;};
    for(const auto &path:order){auto &d=docs[path];auto b=body(d);
        int n=0;for(auto e:elements(b)){const auto tag=e.localName();if(!QRegularExpression("^h[1-6]$").match(tag).hasMatch()||e.text().simplified().isEmpty())continue;
            ++n;QString id=e.attribute("id");if(id.isEmpty()){id=uniqueAnchor(d.documentElement(),"bf-heading-"+QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(),QCryptographicHash::Sha1).toHex().left(10))+"-"+QString::number(n));e.setAttribute("id",id);changed.insert(path);}
            const int level=tag[1].digitValue();while(!stack.isEmpty()&&headings[stack.last()].level>=level)stack.removeLast();
            const int parent=stack.isEmpty()?-1:stack.last();const int index=headings.size();
            headings.append({path,id,e.text().simplified(),level,parent,e,{}});if(parent>=0)headings[parent].children.append(index);stack.append(index);
        }
    }
    if(headings.isEmpty()){for(const auto &path:changed)result[path]=xml(docs[path]);return result;}
    QString rootPath=navPath,rootId;
    if(!rootPath.isEmpty()){
        auto &d=docs[rootPath];for(auto e:elements(body(d)))if(e.localName()=="nav"&&(e.attributeNS("http://www.idpf.org/2007/ops","type").split(' ').contains("toc")||rootId.isEmpty())){
            rootId=e.attribute("id");if(rootId.isEmpty()){rootId=uniqueAnchor(d.documentElement(),"navigation");e.setAttribute("id",rootId);changed.insert(rootPath);}if(e.attributeNS("http://www.idpf.org/2007/ops","type").split(' ').contains("toc"))break;
        }
    }
    const QString navigationCss=QString::fromUtf8(R"CSS(
/* BookForge navigation defaults — override with .bf-navigation in the CSS editor */
.bf-navigation { margin: 0.8em 0 1.4em; padding: 0.7em 1em; background-color: #e7f2ff; color: #123d66; border: 1px solid #9abfdf; border-radius: 10px; font-family: 'Google Sans', Arial, sans-serif !important; font-size: 0.95em; }
.bf-navigation p, .bf-navigation ul, .bf-navigation li { margin: 0.3em 0; padding: 0; text-align: left !important; font-family: inherit !important; font-size: inherit; }
.bf-navigation ul { list-style: none; }
.bf-navigation a { color: #123d66; font-family: inherit !important; text-decoration: none; }
.bf-navigation a:hover { text-decoration: underline; }
)CSS");
    for(const auto &path:order){
        auto &d=docs[path];auto head=child(d.documentElement(),"head");bool found=false;
        for(auto e=head.firstChildElement();!e.isNull();e=e.nextSiblingElement())if(e.localName()=="style"&&e.attribute("id")=="bf-navigation-defaults"){found=true;break;}
        if(!found){auto style=d.createElementNS(xhtmlNs,"style");style.setAttribute("id","bf-navigation-defaults");style.setAttribute("type","text/css");style.appendChild(d.createTextNode(navigationCss));head.insertBefore(style,head.firstChild());changed.insert(path);}
    }
    auto makeLink=[](QDomDocument &d,QDomElement parent,const QString &href,const QString &text){auto a=d.createElementNS(xhtmlNs,"a");a.setAttribute("href",href);a.appendChild(d.createTextNode(text));parent.appendChild(a);};
    auto block=[](QDomDocument &d){auto div=d.createElementNS(xhtmlNs,"div");div.setAttribute("class","bf-navigation");div.setAttribute("data-bf-navigation","1");return div;};
    if(rootId.isEmpty()){
        rootPath=order.first();auto &d=docs[rootPath];rootId=uniqueAnchor(d.documentElement(),"navigation");auto div=block(d);div.setAttribute("id",rootId);
        auto ul=d.createElementNS(xhtmlNs,"ul");for(const auto &h:headings)if(h.parent<0){auto li=d.createElementNS(xhtmlNs,"li");makeLink(d,li,relativeUrl(rootPath,h.path,h.id),QString::fromUtf8("→ ")+h.text);ul.appendChild(li);}
        div.appendChild(ul);auto b=body(d);b.insertBefore(div,b.firstChild());changed.insert(rootPath);
    }
    for(const auto &h:headings){
        auto &d=docs[h.path];auto div=block(d),p=d.createElementNS(xhtmlNs,"p");
        const QString up=h.parent<0?relativeUrl(h.path,rootPath,rootId):relativeUrl(h.path,headings[h.parent].path,headings[h.parent].id);
        makeLink(d,p,up,QString::fromUtf8("↑ Наверх"));div.appendChild(p);
        if(!h.children.isEmpty()){auto ul=d.createElementNS(xhtmlNs,"ul");for(int i:h.children){const auto &child=headings[i];auto li=d.createElementNS(xhtmlNs,"li");makeLink(d,li,relativeUrl(h.path,child.path,child.id),QString::fromUtf8("→ ")+child.text);ul.appendChild(li);}div.appendChild(ul);}
        h.element.parentNode().insertAfter(div,h.element);changed.insert(h.path);
    }
    for(const auto &path:changed){const auto bytes=xml(docs[path]);if(bytes!=originals[path])result[path]=bytes;}
    return result;
}
QList<QPair<int,QString>> headings(const QByteArray &xhtml){
    auto d=parse(xhtml);QList<QPair<int,QString>> out;for(auto e:elements(body(d))){
        auto n=e.localName();if(n.size()==2&&n[0]=='h'&&n[1]>='1'&&n[1]<='6'&&(!e.text().trimmed().isEmpty()||!e.elementsByTagNameNS(xhtmlNs,"img").isEmpty()))out.append({n[1].digitValue(),e.text().simplified()});
    }return out;
}
QList<Issue> validate(const QString &snapshot){
    QList<Issue> out;auto issue=[&](bool error,const QString &path,const QString &message){if(out.size()<10000)out.append({error,path,message});};
    try{
        if(!EpubArchive::validMimetype(snapshot))issue(true,"mimetype","mimetype должен быть первым несжатым файлом application/epub+zip.");
        const auto book=EpubArchive::inspect(snapshot);const auto paths=EpubArchive::entryPaths(snapshot);
        QSet<QString> files;for(const auto &p:paths){if(files.contains(p))issue(true,p,"Повторяющийся путь в ZIP.");files.insert(p);}
        auto package=parse(EpubArchive::read(snapshot,book.packagePath));auto root=package.documentElement();
        auto m=manifest(package),sp=spine(package);const bool epub3=root.attribute("version").startsWith("3");QSet<QString> idsSeen,resources;bool hasNav=false,hasNcx=false;
        if(book.title.trimmed().isEmpty())issue(true,book.packagePath,"Отсутствует название книги (dc:title).");
        if(child(root,"metadata").elementsByTagNameNS("http://purl.org/dc/elements/1.1/","language").isEmpty())issue(true,book.packagePath,"Отсутствует язык книги (dc:language).");
        const auto unique=root.attribute("unique-identifier");if(unique.isEmpty()||!ids(root).contains(unique))issue(true,book.packagePath,"Не найден основной идентификатор книги.");
        for(auto e=m.firstChildElement();!e.isNull();e=e.nextSiblingElement()){
            if(e.localName()!="item")continue;const auto id=e.attribute("id"),href=e.attribute("href"),mime=e.attribute("media-type");
            if(id.isEmpty()||href.isEmpty()||mime.isEmpty())issue(true,book.packagePath,"У элемента manifest отсутствует id, href или media-type.");
            if(idsSeen.contains(id))issue(true,book.packagePath,"Повторяющийся ID манифеста: "+id);idsSeen.insert(id);
            const auto link=resolve(book.packagePath,href);
            if(link.local){if(!files.contains(link.path))issue(true,link.path,"Ресурс манифеста отсутствует в EPUB.");if(resources.contains(link.path))issue(true,link.path,"Один ресурс указан в манифесте несколько раз.");resources.insert(link.path);}
            if(e.attribute("properties").split(QRegularExpression("\\s+"),Qt::SkipEmptyParts).contains("nav"))hasNav=true;
            if(mime=="application/x-dtbncx+xml")hasNcx=true;
        }
        if(epub3&&!hasNav)issue(true,book.packagePath,"EPUB 3: отсутствует навигационный документ nav.");
        if(!epub3&&!hasNcx)issue(true,book.packagePath,"EPUB 2: отсутствует оглавление NCX.");
        if(book.readingOrder.isEmpty())issue(true,book.packagePath,"Порядок чтения (spine) пуст.");
        for(const auto &id:book.readingOrder)if(!idsSeen.contains(id))issue(true,book.packagePath,"spine ссылается на отсутствующий ID: "+id);
        QHash<QString,QSet<QString>> anchors;QStringList documents;
        for(const auto &r:book.resources){
            if(r.archivePath.isEmpty()||!files.contains(r.archivePath))continue;
            if(r.mediaType!="application/xhtml+xml"&&r.mediaType!="application/x-dtbncx+xml"&&r.mediaType!="image/svg+xml")continue;
            try{
                const auto bytes=EpubArchive::read(snapshot,r.archivePath);if(r.editable())EpubArchive::validateXhtml(bytes);
                auto doc=parse(bytes);QSet<QString> keys;
                for(const auto &e:elements(doc.documentElement())){
                    const auto id=e.attribute("id");if(!id.isEmpty()){if(keys.contains(id))issue(true,r.archivePath,"Повторяющийся ID: "+id);keys.insert(id);}
                    if(e.localName()=="a"&&!e.attribute("name").isEmpty())keys.insert(e.attribute("name"));
                    if(e.localName()=="img"&&!e.hasAttribute("alt"))issue(false,r.archivePath,"Изображение без атрибута alt.");
                }
                anchors[r.archivePath]=keys;documents.append(r.archivePath);
            }catch(const std::exception &e){issue(true,r.archivePath,"Некорректный XML/XHTML: "+QString::fromUtf8(e.what()));}
        }
        for(const auto &path:documents){
            auto doc=parse(EpubArchive::read(snapshot,path));
            for(const auto &e:elements(doc.documentElement())){
                auto attributes=e.attributes();for(int i=0;i<attributes.count();++i){
                    auto a=attributes.item(i).toAttr();const auto key=a.localName();
                    if(key!="href"&&key!="src"&&key!="poster"&&key!="data"&&key!="longdesc")continue;
                    const auto l=resolve(path,a.value());if(!l.local||a.value().isEmpty())continue;
                    if(!files.contains(l.path))issue(true,path,"Ссылка на отсутствующий файл: "+a.value());
                    else if(!l.fragment.isEmpty()&&anchors.contains(l.path)&&!anchors.value(l.path).contains(l.fragment)&&!l.fragment.startsWith("epubcfi("))issue(true,path,"Не найден якорь: "+a.value());
                    else if(!resources.contains(l.path)&&l.path!=book.packagePath)issue(false,path,"Ресурс по ссылке не указан в манифесте: "+a.value());
                }
            }
        }
    }catch(const std::exception &e){issue(true,{},QString::fromUtf8(e.what()));}return out;
}
}
