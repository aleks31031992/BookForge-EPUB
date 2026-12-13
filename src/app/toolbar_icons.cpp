#include "toolbar_icons.h"
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QPolygonF>
#include <QFont>
#include <QPen>

namespace {
void draw(QPainter &p,const QString &id,QColor ink) {
    QPen pen(ink,1.65,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin);
    p.setPen(pen); p.setBrush(Qt::NoBrush);
    auto line=[&](qreal a,qreal b,qreal c,qreal d){p.drawLine(QPointF(a,b),QPointF(c,d));};
    auto rect=[&](qreal a,qreal b,qreal w,qreal h){p.drawRoundedRect(QRectF(a,b,w,h),1.1,1.1);};
    auto path=[&](std::initializer_list<QPointF> pts){ QPolygonF poly; for(const auto &pt:pts) poly<<pt; p.drawPolyline(poly); };
    auto text=[&](const QString &t,int sz=15,bool bold=false,bool italic=false){
        QFont f("Arial"); f.setPixelSize(sz); f.setBold(bold); f.setItalic(italic); p.setFont(f);
        p.drawText(QRectF(0,0,24,24),Qt::AlignCenter,t);
    };
    auto arrow=[&](qreal x,qreal y,qreal dx,qreal dy){
        line(x,y,x+dx,y+dy);
        const qreal ex=x+dx,ey=y+dy;
        if(dx>0)path({{ex-3,ey-3},{ex,ey},{ex-3,ey+3}});
        else if(dx<0)path({{ex+3,ey-3},{ex,ey},{ex+3,ey+3}});
        else if(dy>0)path({{ex-3,ey-3},{ex,ey},{ex+3,ey-3}});
        else path({{ex-3,ey+3},{ex,ey},{ex+3,ey+3}});
    };
    auto plus=[&](qreal x,qreal y){line(x-2.5,y,x+2.5,y);line(x,y-2.5,x,y+2.5);};
    auto grid=[&](){rect(3,5,18,14);line(3,12,21,12);line(12,5,12,19);};
    if(id=="undo"||id=="redo"){
        if(id=="redo"){p.translate(24,0);p.scale(-1,1);}
        path({{9,5},{4,10},{9,15}}); QPainterPath curve;curve.moveTo(4,10);curve.lineTo(14,10);curve.cubicTo(21,10,21,19,15,19);p.drawPath(curve);
    } else if(id=="paragraphize")text(QString::fromUtf8("¶"),18,true);
    else if(id=="bold")text("B",16,true);
    else if(id=="italic")text("I",17,false,true);
    else if(id=="underline"){text("U");line(7,20,17,20);}
    else if(id=="strikeThrough"){text("S");line(5,12,19,12);}
    else if(id=="subscript"||id=="superscript"){QFont f("Arial");f.setPixelSize(15);p.setFont(f);p.drawText(QRectF(2,3,13,18),Qt::AlignCenter,"x");f.setPixelSize(10);p.setFont(f);p.drawText(QRectF(13,id=="subscript"?12:1,8,10),Qt::AlignCenter,"2");}
    else if(id.startsWith("justify")){
        for(int i=0;i<4;i++){int w=(id=="justifyFull"||i%2==0)?16:10;int x=id=="justifyRight"?20-w:id=="justifyCenter"?(24-w)/2:4;line(x,5+i*4,x+w,5+i*4);}
    } else if(id=="insertUnorderedList"||id=="insertOrderedList"){
        for(int i=0;i<3;i++){int y=6+i*6;line(10,y,20,y);if(id=="insertUnorderedList"){p.setBrush(ink);p.drawEllipse(QPointF(5,y),1,1);p.setBrush(Qt::NoBrush);}else{QFont f("Arial");f.setPixelSize(7);p.setFont(f);p.drawText(QRectF(1,y-4,7,8),Qt::AlignCenter,QString::number(i+1));}}
    } else if(id=="indent"||id=="outdent"){
        line(4,5,20,5);line(11,10,20,10);line(11,14,20,14);line(4,19,20,19);
        arrow(id=="indent"?3:9,12,id=="indent"?5:-5,0);
    } else if(id=="foreColor"||id=="hiliteColor"||id=="pageColor"){
        if(id=="foreColor"){text("A",14,true);p.setPen(QPen(QColor("#3793f4"),2.6));line(5,20,19,20);}
        else if(id=="hiliteColor"){path({{5,15},{14,5},{19,10},{9,20},{5,20},{5,15}});p.setPen(QPen(QColor("#eebd42"),2.5));line(5,21,19,21);}
        else {rect(5,3,14,18);p.fillRect(QRectF(7,11,10,8),QColor("#8bbbb8"));line(8,7,16,7);}
    } else if(id=="link"||id=="unlink"){
        p.save();p.translate(12,12);p.rotate(-35);rect(-10,-4,11,8);rect(-1,-4,11,8);p.restore();
        if(id=="unlink")line(5,4,19,20);
    } else if(id=="removeFormat"){text("T",15);line(15,5,7,19);line(5,19,18,19);}
    else if(id=="insertHorizontalRule"||id=="removeHorizontalRule"){
        line(3,12,21,12);if(id=="insertHorizontalRule")plus(12,5);else{line(10,4,14,8);line(14,4,10,8);}
    } else if(id=="table:insert"){grid();plus(19,3);}
    else if(id.startsWith("table:row")){
        grid();if(id.endsWith("Delete")){line(16,15,20,19);line(20,15,16,19);}
        else arrow(12,id.endsWith("Before")?11:13,0,id.endsWith("Before")?-8:8);
    } else if(id.startsWith("table:col")){
        grid();if(id.endsWith("Delete")){line(16,15,20,19);line(20,15,16,19);}else arrow(id.endsWith("Before")?12:12,12,id.endsWith("Before")?-8:8,0);
    } else if(id=="table:mergeRight"||id=="table:mergeDown"||id=="table:split"){
        rect(3,5,18,14);
        if(id=="table:mergeRight")arrow(5,12,12,0);
        else if(id=="table:mergeDown")arrow(12,7,0,10);
        else{line(12,5,12,19);arrow(11,12,-5,0);arrow(13,12,5,0);}
    } else if(id=="table:joinPrevious"||id=="table:joinNext"){rect(3,3,18,7);rect(3,14,18,7);line(12,3,12,10);line(12,14,12,21);arrow(17,id=="table:joinPrevious"?16:7,0,id=="table:joinPrevious"?-5:5);}
    else if(id=="table:header"){grid();p.fillRect(QRectF(4,6,16,5),ink);}
    else if(id=="table:makeHeader"||id=="table:makeData"){rect(2,5,20,14);text(id=="table:makeHeader"?"TH":"TD",10,true);}
    else if(id.startsWith("table:align")){rect(3,3,18,18);int y=id.endsWith("Top")?6:id.endsWith("Bottom")?14:10;int x=id.endsWith("Left")?6:id.endsWith("Right")?11:8;line(x,y,x+7,y);line(x,y+3,x+7,y+3);}
    else if(id=="table:tableWidth"){rect(3,6,18,12);arrow(12,12,-7,0);arrow(12,12,7,0);}
    else if(id=="table:cellColor"){grid();p.fillRect(QRectF(4,13,7,5),QColor("#4ca3d8"));}
    else if(id=="table:delete"){grid();line(5,4,19,20);line(19,4,5,20);}
    else if(id=="source"){path({{8,7},{3,12},{8,17}});path({{16,7},{21,12},{16,17}});line(14,5,10,19);}
    else if(id=="settings"){p.drawEllipse(QPointF(12,12),7,7);p.drawEllipse(QPointF(12,12),2.7,2.7);for(int i=0;i<8;i++){p.save();p.translate(12,12);p.rotate(i*45);line(0,-7,0,-10);p.restore();}}
    else if(id=="open"){path({{3,7},{10,7},{12,9},{21,9},{18,19},{3,19},{3,7}});line(6,5,11,5);}
    else if(id=="save"||id=="saveAs"){rect(4,3,16,18);rect(8,3,8,7);rect(8,14,8,7);if(id=="saveAs")plus(20,4);}
    else if(id=="metadata"){rect(5,3,14,18);line(8,7,16,7);line(8,11,16,11);line(8,15,13,15);p.drawEllipse(QPointF(17,17),3,3);}
    else if(id=="styles"){line(5,4,5,20);line(12,4,12,20);line(19,4,19,20);p.setBrush(ink);p.drawEllipse(QPointF(5,9),2.2,2.2);p.drawEllipse(QPointF(12,15),2.2,2.2);p.drawEllipse(QPointF(19,7),2.2,2.2);}
    else if(id=="paragraphBorder"){p.drawRoundedRect(QRectF(3,4,18,16),3,3);line(7,9,17,9);line(7,13,15,13);}
    else if(id=="image"){rect(3,4,18,16);p.drawEllipse(QPointF(8,9),2,2);path({{4,18},{11,11},{15,15},{18,12},{20,17}});}
    else if(id=="splitChapter"){rect(3,3,18,18);line(5,12,19,12);arrow(12,9,0,-5);arrow(12,15,0,5);}
    else if(id=="globalStyles"){rect(3,4,18,16);text("Aa",11,true);}
    else if(id=="validate"){rect(4,3,16,18);path({{7,12},{10,15},{17,8}});}
    else if(id=="find"){p.drawEllipse(QPointF(10,10),6,6);line(14,14,20,20);}
    else if(id=="back"){arrow(20,12,-15,0);}
    else if(id=="outline"){rect(4,3,16,18);line(8,7,16,7);line(8,12,16,12);line(8,17,16,17);}
    else text("•");
}
}
QIcon toolbarIcon(const QString &id,const QColor &ink) {
    QIcon icon;
    for(int scale:{1,2,3}) {
        QPixmap pm(24*scale,24*scale);pm.fill(Qt::transparent);
        QPainter p(&pm);p.setRenderHint(QPainter::Antialiasing);p.scale(scale,scale);draw(p,id,ink);p.end();
        pm.setDevicePixelRatio(scale);icon.addPixmap(pm,QIcon::Normal,QIcon::Off);
    }
    return icon;
}
