#include "book_tools.h"
#include "epub_archive.h"
#include <QSet>
#include <QStringDecoder>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <QMap>
#include <algorithm>
#include <stdexcept>

namespace BookTools {
namespace {
const QString opfNs = "http://www.idpf.org/2007/opf";
const QString dcNs = "http://purl.org/dc/elements/1.1/";
const QString xhtmlNs = "http://www.w3.org/1999/xhtml";
const QStringList dcNames{"title","creator","language","subject","description","publisher","contributor","date","type","format","identifier","source","relation","coverage","rights"};
void fail(const char *message) { throw std::runtime_error(message); }
QDomDocument parse(const QByteArray &bytes) {
    if(bytes.isEmpty() || bytes.size()>16*1024*1024) fail("XML is empty or exceeds 16 MiB");
    QDomDocument doc;
    QDomDocument::ParseOptions options(QDomDocument::ParseOption::UseNamespaceProcessing);
    options.setFlag(QDomDocument::ParseOption::PreserveSpacingOnlyNodes);
    auto result=doc.setContent(bytes,options);
    if(!result) throw std::runtime_error(result.errorMessage.toStdString());
    return doc;
}
QDomElement metadataElement(QDomDocument &doc){
    auto root=doc.documentElement();
    if(root.localName()!="package"||root.namespaceURI()!=opfNs)fail("Invalid OPF package");
    QDomElement found;
    for(auto n=root.firstChild();!n.isNull();n=n.nextSibling()){
        auto e=n.toElement();
        if(!e.isNull()&&e.localName()=="metadata"&&e.namespaceURI()==opfNs){
            if(!found.isNull())fail("More than one OPF metadata section");
            found=e;
        }
    }
    if(found.isNull())fail("OPF metadata section not found");
    return found;
}
QList<QDomElement> children(const QDomElement &element){
    QList<QDomElement> out;
    for(auto n=element.firstChild();!n.isNull();n=n.nextSibling())if(n.isElement())out.append(n.toElement());
    return out;
}
bool plain(const QDomElement &e){
    for(auto n=e.firstChild();!n.isNull();n=n.nextSibling())if(!n.isText()&&!n.isCDATASection())return false;
    return true;
}
bool dcEditable(const QDomElement &e,const QString &unique){
    // The package identifier can be tied to font obfuscation. Never change it.
    return e.namespaceURI()==dcNs&&dcNames.contains(e.localName())&&plain(e)&&!(e.localName()=="identifier"&&e.attribute("id")==unique);
}
QString namespaceName(const QDomElement &e) {
    if(e.namespaceURI()==dcNs)return "dc:"+e.localName();
    if(e.namespaceURI()==opfNs&&e.localName()=="meta")return "meta: "+e.attribute("property",e.attribute("name"));
    return e.tagName();
}
void validateRequired(QDomDocument &doc){
    auto meta=metadataElement(doc);
    QSet<QString> required{"title","language","identifier"};
    const auto unique=doc.documentElement().attribute("unique-identifier");
    bool uniqueFound=false;
    for(auto e:children(meta)){
        if(e.namespaceURI()!=dcNs||e.text().trimmed().isEmpty())continue;
        required.remove(e.localName());
        if(e.localName()=="identifier"&&e.attribute("id")==unique)uniqueFound=true;
    }
    if(!required.isEmpty()||unique.isEmpty()||!uniqueFound)fail("EPUB requires a title, language and valid unique identifier");
}
QByteArray serialize(QDomDocument &doc) {
    return compactNamespaces(encodeText(doc.toString(-1),true));
}
// Record direct metadata element ranges in the existing character stream.
struct XmlRange {int start=-1,openEnd=-1,closeStart=-1,end=-1;QString name;};
struct MetadataRanges {XmlRange root;QList<XmlRange> children;};
MetadataRanges metadataRanges(const QString &text){
    QXmlStreamReader xml(text);MetadataRanges ranges;int depth=0;bool inside=false;
    auto open=[&](){
        const int end=int(xml.characterOffset());
        const int start=text.lastIndexOf('<',end-1);
        if(start<0||end<=start||text[end-1]!='>')fail("Cannot locate OPF metadata");
        return XmlRange{start,end,-1,-1,xml.qualifiedName().toString()};
    };
    auto close=[&](XmlRange &range){
        range.end=int(xml.characterOffset());
        range.closeStart=(text.mid(range.openEnd-2,2)=="/>")?range.openEnd:text.lastIndexOf('<',range.end-1);
        if(range.end<range.openEnd||range.closeStart<range.openEnd)fail("Cannot locate OPF metadata closing tag");
    };
    while(!xml.atEnd()){
        xml.readNext();
        if(xml.isStartElement()){
            ++depth;
            if(depth==2&&xml.name()=="metadata"&&xml.namespaceUri()==opfNs){
                if(ranges.root.start>=0)fail("More than one metadata section");ranges.root=open();inside=true;
            }else if(inside&&depth==3)ranges.children.append(open());
        }else if(xml.isEndElement()){
            if(inside&&depth==3)close(ranges.children.last());
            if(inside&&depth==2){close(ranges.root);inside=false;}
            --depth;
        }
    }
    if(xml.hasError()||ranges.root.end<0)fail("Invalid OPF metadata");
    return ranges;
}
QString outsideMetadata(QString text){
    const auto ranges=metadataRanges(text);text.remove(ranges.root.start,ranges.root.end-ranges.root.start);return QString::fromUtf8(encodeText(text,true));
}
QString escapeXml(QString text){text.replace("&","&amp;");text.replace("<","&lt;");text.replace(">","&gt;");return text;}
struct Segment { QString text; QList<QDomCharacterData> nodes; };
QList<Segment> segments(QDomDocument &doc){
    const auto root=doc.documentElement();
    QDomElement body;
    for(auto e:children(root))if(e.namespaceURI()==xhtmlNs&&e.localName()=="body")body=e;
    if(body.isNull())fail("XHTML body not found");
    static const QSet<QString> block{"address","article","aside","blockquote","dd","div","dl","dt","fieldset","figcaption","figure","footer","form","h1","h2","h3","h4","h5","h6","header","hgroup","hr","li","main","nav","ol","p","pre","section","table","tbody","td","tfoot","th","thead","tr","ul","br"};
    static const QSet<QString> skip{"script","style","textarea","template"};
    QList<Segment> out;Segment current;
    auto flush=[&]{if(!current.text.isEmpty())out.append(current);current={};};
    auto walk=[&](auto &&self,QDomNode n)->void{
        if(n.isText()||n.isCDATASection()){
            auto data=n.toCharacterData();if(!data.data().isEmpty()){current.text+=data.data();current.nodes.append(data);}return;
        }
        if(!n.isElement())return;
        const auto e=n.toElement();const auto name=e.localName();
        if(e.namespaceURI()!=xhtmlNs||skip.contains(name)){flush();return;}
        const bool boundary=block.contains(name);
        if(boundary)flush();
        for(auto child=n.firstChild();!child.isNull();child=child.nextSibling())self(self,child);
        if(boundary)flush();
    };
    walk(walk,body);flush();
    return out;
}
QString expand(const QString &replacement,const QRegularExpressionMatch &m){
    QString out;
    for(int i=0;i<replacement.size();++i){
        QChar c=replacement[i];
        if((c=='$'||c=='\\')&&i+1<replacement.size()){
            const QChar next=replacement[i+1];
            if(next==c){out+=c;++i;continue;}
            if(c=='\\'&&next=='n'){out+='\n';++i;continue;}
            if(c=='\\'&&next=='t'){out+='\t';++i;continue;}
            if(next.isDigit()){
                int j=i+1;while(j<replacement.size()&&replacement[j].isDigit()&&j<i+3)++j;
                int n=replacement.mid(i+1,j-i-1).toInt();
                if(n<=m.lastCapturedIndex()){out+=m.captured(n);i=j-1;continue;}
                fail("Replacement refers to an unknown capture group");
            }
            if(c=='$'&&next=='{'){
                int end=replacement.indexOf('}',i+2);
                if(end<0)fail("Unclosed named capture in replacement");
                const QString name=replacement.mid(i+2,end-i-2);
                if(!m.regularExpression().namedCaptureGroups().contains(name))fail("Unknown named capture group");
                out+=m.captured(name);i=end;continue;
            }
        }
        out+=c;
    }
    return out;
}
// CSS scanner: skip comments, quoted strings and balanced parentheses/brackets.
// Nested at-rules are traversed separately; opaque constructs remain untouched.
struct Scan { int paren=0,bracket=0; QChar quote; bool comment=false; };
bool special(const QString &s,int &i,Scan &st){
    const QChar c=s[i],n=i+1<s.size()?s[i+1]:QChar();
    if(st.comment){if(c=='*'&&n=='/'){st.comment=false;++i;}return true;}
    if(!st.quote.isNull()){if(c=='\\'&&i+1<s.size())++i;else if(c==st.quote)st.quote=QChar();return true;}
    if(c=='/'&&n=='*'){st.comment=true;++i;return true;}
    if(c=='"'||c=='\''){st.quote=c;return true;}
    if(c=='\\'&&i+1<s.size()){++i;return true;}
    if(c=='('){++st.paren;return true;}if(c==')'){if(--st.paren<0)fail("Unmatched CSS parenthesis");return true;}
    if(c=='['){++st.bracket;return true;}if(c==']'){if(--st.bracket<0)fail("Unmatched CSS bracket");return true;}
    return st.paren>0||st.bracket>0;
}
bool balanced(const Scan &s){return s.paren==0&&s.bracket==0&&s.quote.isNull()&&!s.comment;}
int closeBrace(const QString &s,int open,int end){
    Scan st;int depth=1;
    for(int i=open+1;i<end;++i){if(special(s,i,st))continue;if(s[i]=='{')++depth;else if(s[i]=='}'&&!--depth)return i;}
    return -1;
}
int skipTrivia(const QString &s,int at,int end){
    while(at<end){if(s[at].isSpace()){++at;continue;}
        if(s.mid(at,2)=="/*"){const int finish=s.indexOf("*/",at+2);if(finish<0)return end;at=finish+2;continue;}break;}
    return at;
}
void extractRules(const QString &css,int begin,int end,QList<CssRule> &out,int depth){
    if(depth>24)fail("CSS nesting exceeds supported depth");
    int start=skipTrivia(css,begin,end);Scan st;
    for(int i=start;i<end;++i){
        if(special(css,i,st))continue;
        if(css[i]==';'){start=skipTrivia(css,i+1,end);i=start-1;continue;}
        if(css[i]!='{')continue;
        const int close=closeBrace(css,i,end);if(close<0)fail("Unclosed CSS rule");
        const QString selector=css.mid(start,i-start).trimmed();
        const bool group=selector.startsWith("@media",Qt::CaseInsensitive)||selector.startsWith("@supports",Qt::CaseInsensitive)||selector.startsWith("@layer",Qt::CaseInsensitive)||selector.startsWith("@container",Qt::CaseInsensitive);
        if(group)extractRules(css,i+1,close,out,depth+1);
        else{
            bool editable=!selector.isEmpty();
            try{cssProperties(css.mid(i+1,close-i-1));}catch(...){editable=false;}
            out.append({selector,start,i,close,editable});
        }
        start=skipTrivia(css,close+1,end);i=start-1;st={};
    }
    if(!balanced(st))fail("Unbalanced CSS syntax");
}
void validateSelector(const QString &s){
    if(s.trimmed().isEmpty()||s.contains(QChar(0)))fail("CSS selector is empty");
    Scan st;
    for(int i=0;i<s.size();++i){if(special(s,i,st))continue;if(s[i]=='{'||s[i]=='}'||s[i]==';')fail("Invalid CSS selector");}
    if(!balanced(st))fail("Unbalanced CSS selector");
}
QString ruleText(const QString &selector,const QList<CssProperty> &properties){
    validateSelector(selector);QString out=selector.trimmed()+" {\n";
    for(const auto &p:properties){
        if(p.name=="/* */"){
            const auto comment=p.value.trimmed();
            if(!comment.startsWith("/*")||comment.indexOf("*/",2)!=comment.size()-2)fail("Invalid CSS comment");
            out+="  "+comment+"\n";continue;
        }
        static const QRegularExpression name(R"(^(-{1,2})?[a-zA-Z_][a-zA-Z0-9_-]*$)");
        if(!name.match(p.name.trimmed()).hasMatch()||p.value.trimmed().isEmpty())fail("Invalid CSS property or empty value");
        Scan st;
        for(int i=0;i<p.value.size();++i)if(!special(p.value,i,st)&&(p.value[i]=='{'||p.value[i]=='}'||p.value[i]==';'))fail("Invalid CSS property value");
        if(!balanced(st)||p.value.contains(QChar(0)))fail("Unbalanced CSS property value");
        out+="  "+p.name.trimmed()+": "+p.value.trimmed()+";\n";
    }
    return out+"}";
}
}
QByteArray compactNamespaces(const QByteArray &raw){
    QXmlStreamReader reader(raw);QByteArray output;QXmlStreamWriter writer(&output);
    QList<QMap<QString,QString>> scopes{{}};
    while(!reader.atEnd()){
        switch(reader.readNext()){
        case QXmlStreamReader::StartDocument: writer.writeStartDocument();break;
        case QXmlStreamReader::EndDocument:writer.writeEndDocument();break;
        case QXmlStreamReader::StartElement:{
            writer.writeStartElement(reader.qualifiedName().toString());
            auto scope=scopes.last();
            for(const auto &ns:reader.namespaceDeclarations()){
                auto prefix=ns.prefix().toString(),uri=ns.namespaceUri().toString();
                if(scope.value(prefix)!=uri){if(prefix.isEmpty())writer.writeDefaultNamespace(uri);else writer.writeNamespace(uri,prefix);scope[prefix]=uri;}
            }
            scopes.append(scope);
            for(const auto &a:reader.attributes())writer.writeAttribute(a.qualifiedName().toString(),a.value().toString());
            break;}
        case QXmlStreamReader::EndElement:writer.writeEndElement();scopes.removeLast();break;
        case QXmlStreamReader::Characters:if(reader.isCDATA())writer.writeCDATA(reader.text().toString());else writer.writeCharacters(reader.text().toString());break;
        case QXmlStreamReader::Comment:writer.writeComment(reader.text().toString());break;
        case QXmlStreamReader::ProcessingInstruction:writer.writeProcessingInstruction(reader.processingInstructionTarget().toString(),reader.processingInstructionData().toString());break;
        case QXmlStreamReader::DTD:writer.writeDTD(reader.text().toString());break;
        case QXmlStreamReader::EntityReference:writer.writeEntityReference(reader.name().toString());break;
        default:break;
        }
    }
    if(reader.hasError()||writer.hasError())return raw;
    return output;
}
QList<MetadataField> metadata(const QByteArray &opf){
    auto doc=parse(opf);auto meta=metadataElement(doc);QList<MetadataField> out;
    const auto unique=doc.documentElement().attribute("unique-identifier");
    int i=0;
    for(auto e:children(meta)){
        QStringList details;const auto attrs=e.attributes();
        for(int j=0;j<attrs.count();++j){auto a=attrs.item(j);details<<a.nodeName()+"="+a.nodeValue();}
        const auto value=e.localName()=="meta"&&e.hasAttribute("content")?e.attribute("content"):e.text();
        out.append({namespaceName(e),value,details.join("; "),dcEditable(e,unique),i++});
    }
    return out;
}
QByteArray editMetadata(const QByteArray &opf,const QList<MetadataField> &fields){
    auto doc=parse(opf);auto meta=metadataElement(doc);const auto elements=children(meta);
    const auto unique=doc.documentElement().attribute("unique-identifier");
    QString text=decodeText(opf);const auto ranges=metadataRanges(text);
    if(ranges.children.size()!=elements.size())fail("Metadata layout could not be mapped safely");
    struct Patch {int at;int length;QString text;};QList<Patch> patches;
    QSet<int> seen;QString added;
    for(const auto &field:fields){
        if(field.index>=0){
            if(field.index>=elements.size()||seen.contains(field.index))fail("Invalid metadata edit");
            seen.insert(field.index);auto e=elements[field.index];const auto range=ranges.children[field.index];
            if(!dcEditable(e,unique)||e.text()==field.value)continue;
            if(field.value.trimmed().isEmpty()){
                if(e.hasAttributes())fail("Metadata with attributes cannot be cleared; edit its value instead");
                patches.append({range.start,range.end-range.start,{}});continue;
            }
            if(range.openEnd==range.closeStart&&text.mid(range.openEnd-2,2)=="/>"){
                patches.append({range.openEnd-2,2,">"+escapeXml(field.value)+"</"+range.name+">"});
            }else patches.append({range.openEnd,range.closeStart-range.openEnd,escapeXml(field.value)});
        }else{
            const auto name=field.name.startsWith("dc:")?field.name.mid(3):field.name;
            if(!dcNames.contains(name)||field.value.trimmed().isEmpty())continue;
            added+="<dc:"+name+" xmlns:dc=\""+dcNs+"\">"+escapeXml(field.value)+"</dc:"+name+">";
        }
    }
    if(!added.isEmpty())patches.append({ranges.root.closeStart,0,added});
    if(patches.isEmpty())return opf;
    std::sort(patches.begin(),patches.end(),[](const Patch &a,const Patch &b){return a.at>b.at;});
    for(const auto &p:patches)text.replace(p.at,p.length,p.text);
    auto bytes=encodeText(text,true);auto edited=parse(bytes);validateRequired(edited);
    return bytes;
}
void validateMetadataChange(const QByteArray &original,const QByteArray &edited){
    auto a=parse(original),b=parse(edited);
    validateRequired(b);
    auto ma=metadataElement(a),mb=metadataElement(b);
    const QString unique=a.documentElement().attribute("unique-identifier");
    auto identifier=[&](const QDomElement &m){for(auto e:children(m))if(e.namespaceURI()==dcNs&&e.localName()=="identifier"&&e.attribute("id")==unique)return e.text();return QString();};
    if(identifier(ma)!=identifier(mb))fail("Unique EPUB identifier must not change");
    if(outsideMetadata(decodeText(original))!=outsideMetadata(decodeText(edited)))fail("Only the OPF metadata section may change");
}
QString decodeText(const QByteArray &data){
    if(data.size()>16*1024*1024)fail("Text exceeds 16 MiB");
    const auto enc=QStringConverter::encodingForData(data).value_or(QStringConverter::Utf8);
    QStringDecoder decoder(enc);QString text=decoder.decode(data);
    if(decoder.hasError()||text.contains(QChar(0)))fail("Unsupported text encoding");
    text.replace("\r\n","\n");text.replace('\r','\n');
    return text;
}
QByteArray encodeText(QString text,bool xhtml){
    if(xhtml){
        static const QRegularExpression decl(R"(^\s*<\?xml\s+[^?]*\?>)",QRegularExpression::CaseInsensitiveOption);
        const auto m=decl.match(text);if(m.hasMatch()){
            auto d=m.captured();d.replace(QRegularExpression(R"(encoding\s*=\s*(['"])[^'"]+\1)",QRegularExpression::CaseInsensitiveOption),"encoding=\"UTF-8\"");
            text.replace(m.capturedStart(),m.capturedLength(),d);
        }
    }else text.replace(QRegularExpression(R"(^\s*@charset\s+['"][^'"]+['"]\s*;)",QRegularExpression::CaseInsensitiveOption),"@charset \"UTF-8\";");
    const auto data=text.toUtf8();if(data.size()>16*1024*1024||text.contains(QChar(0)))fail("Text exceeds 16 MiB or contains NUL");
    return data;
}
QRegularExpression expression(const QString &pattern,bool regex,bool matchCase,bool wholeWord){
    if(pattern.isEmpty())fail("Enter a search term");
    if(pattern.size()>4096)fail("Search pattern is too long");
    QString p=regex?pattern:QRegularExpression::escape(pattern);
    if(wholeWord)p="(?<![\\p{L}\\p{N}_])(?:"+p+")(?![\\p{L}\\p{N}_])";
    auto options=QRegularExpression::UseUnicodePropertiesOption|QRegularExpression::MultilineOption;
    if(!matchCase)options|=QRegularExpression::CaseInsensitiveOption;
    QRegularExpression re(p,options);if(!re.isValid())throw std::runtime_error(re.errorString().toStdString());
    return re;
}
QList<Match> find(const QStringList &segments,const QRegularExpression &re,const QString &replacement,bool regex,int limit){
    QList<Match> out;
    for(int i=0;i<segments.size();++i){
        const auto &s=segments[i];auto it=re.globalMatch(s);
        while(it.hasNext()){
            const auto m=it.next();if(!m.isValid())fail("Regular expression matching failed");
            if(out.size()>=limit)fail("Too many matches; narrow your search");
            const int start=int(m.capturedStart()),length=int(m.capturedLength());
            QString excerpt=s.mid(qMax(0,start-28),qMin(110,length+56));excerpt.replace('\n',' ');
            out.append({i,start,length,m.captured(),excerpt,regex?expand(replacement,m):replacement});
        }
    }
    return out;
}
QStringList visualSegments(const QByteArray &xhtml){
    auto doc=parse(xhtml);QStringList out;for(const auto &s:segments(doc))out.append(s.text);return out;
}
QByteArray replaceVisual(const QByteArray &xhtml,const QList<Match> &matches){
    auto doc=parse(xhtml);auto groups=segments(doc);
    auto edits=matches;std::stable_sort(edits.begin(),edits.end(),[](const Match &a,const Match &b){return a.segment>b.segment||(a.segment==b.segment&&a.offset>b.offset);});
    for(const auto &m:edits){
        if(m.segment<0||m.segment>=groups.size())fail("Search result is stale");
        auto &group=groups[m.segment];
        if(m.offset<0||m.length<0||m.offset+m.length>group.text.size()||group.text.mid(m.offset,m.length)!=m.matched)fail("Search result is stale");
        // Work backwards: earlier offsets are unaffected. Insert into the first matching text node.
        int pos=0;bool inserted=false;
        for(auto node:group.nodes){
            const int end=pos+int(node.data().size());
            const int lo=qMax(m.offset,pos),hi=qMin(m.offset+m.length,end);
            if(!inserted&&m.offset>=pos&&(m.offset<end||(m.length==0&&m.offset==end&&node==group.nodes.last()))){
                QString value=node.data();value.replace(m.offset-pos,qMax(0,hi-(m.offset)),m.replacement);node.setData(value);inserted=true;
            }else if(hi>lo){QString value=node.data();value.remove(lo-pos,hi-lo);node.setData(value);}
            pos=end;
            if(pos>=m.offset+m.length&&inserted)break;
        }
        if(!inserted)fail("Unable to locate text replacement");
    }
    auto bytes=serialize(doc);EpubArchive::validateXhtml(bytes);return bytes;
}
QString replaceSource(QString text,const QList<Match> &matches){
    auto edits=matches;std::stable_sort(edits.begin(),edits.end(),[](const Match &a,const Match &b){return a.offset>b.offset;});
    for(const auto &m:edits){if(m.segment!=0||m.offset<0||m.offset+m.length>text.size()||text.mid(m.offset,m.length)!=m.matched)fail("Search result is stale");text.replace(m.offset,m.length,m.replacement);}
    return text;
}
QList<CssRule> cssRules(const QString &css){QList<CssRule> out;extractRules(css,0,int(css.size()),out,0);return out;}
QList<CssProperty> cssProperties(const QString &body){
    QList<CssProperty> out;Scan st;int start=0,colon=-1;
    auto append=[&](int end){
        int at=start;
        while(at<end){
            while(at<end&&body[at].isSpace())++at;
            if(body.mid(at,2)!="/*")break;
            const int finish=body.indexOf("*/",at+2);
            if(finish<0||finish+2>end)fail("Unclosed CSS comment");
            out.append({"/* */",body.mid(at,finish+2-at)});at=finish+2;
        }
        if(body.mid(at,end-at).trimmed().isEmpty())return;
        if(colon<at)fail("Complex CSS declaration; edit in code");
        auto name=body.mid(at,colon-at).trimmed(),value=body.mid(colon+1,end-colon-1).trimmed();
        if(name.contains("/*"))fail("Complex CSS property; edit in code");
        if(name.isEmpty()||value.isEmpty())fail("Invalid CSS declaration");
        out.append({name,value});
    };
    for(int i=0;i<body.size();++i){if(special(body,i,st))continue;
        if(body[i]=='{'||body[i]=='}')fail("Nested CSS declaration; edit in code");
        if(body[i]==':'&&colon<start)colon=i;
        if(body[i]==';'){append(i);start=i+1;colon=-1;}
    }
    if(!balanced(st))fail("Unbalanced CSS declaration");
    append(int(body.size()));return out;
}
QString rewriteCssRule(const QString &css,const CssRule &r,const QString &selector,const QList<CssProperty> &properties){
    if(!r.editable||r.start<0||r.close>=css.size()||r.start>=r.open||r.open>=r.close)fail("Rule is not graphically editable");
    QString out=css;out.replace(r.start,r.close-r.start+1,ruleText(selector,properties));cssRules(out);return out;
}
QString newCssRule(const QString &css,const QString &selector,const QList<CssProperty> &properties){
    QString out=css;if(!out.endsWith('\n'))out+='\n';out+="\n"+ruleText(selector,properties)+"\n";cssRules(out);return out;
}
}
