#include "icons.h"
#include <QPainter>
#include <QPixmap>
#include <QPolygonF>

QIcon applicationIcon() {
    static const bool initialized=[] {Q_INIT_RESOURCE(planforge_assets);return true;}();
    Q_UNUSED(initialized);
    return QIcon(":/planforge/planforge_icon.png");
}

// Preserve the Python application's vector icon geometry across platforms.
QIcon actionIcon(const QString &name,const QString &color) {
    QPixmap pixmap(48,48);pixmap.fill(Qt::transparent);QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);p.setPen(QPen(QColor(color),3.2,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin));p.setBrush(Qt::NoBrush);
    auto line=[&](double a,double b,double c,double d){p.drawLine(QPointF(a,b),QPointF(c,d));};
    auto rect=[&](double x,double y,double w,double h,double r=2){p.drawRoundedRect(QRectF(x,y,w,h),r,r);};
    auto circle=[&](double x,double y,double r=4){p.drawEllipse(QPointF(x,y),r,r);};
    auto plus=[&](double x,double y,double s=6){line(x-s,y,x+s,y);line(x,y-s,x,y+s);};
    if(name=="refresh"){p.drawArc(QRectF(9,9,30,30),35*16,275*16);p.setBrush(QColor(color));p.drawPolygon(QPolygonF{QPointF(36,7),QPointF(41,16),QPointF(31,15)});}
    else if(name=="hammer"){
        p.translate(30,18);
        p.rotate(45);
        p.setBrush(QColor(color));
        rect(-2.5,4,5,26);
        p.drawPolygon(QPolygonF{{-14,4},{-9,-2},{-4,-5},{5,-5},{7,-3},{10,-3},
                                {10,-5},{14,-5},{14,5},{10,5},{10,3},{7,3},{5,5},{-4,5},{-5,1}});
    }
    else if(name=="task_add"){rect(8,8,25,32,3);line(14,17,27,17);line(14,24,25,24);plus(36,34,7);}
    else if(name=="subtask_add"){circle(11,12,3);line(11,15,11,34);line(11,23,23,23);line(11,34,23,34);plus(31,28,7);}
    else if(name=="split"){rect(6,13,36,22,3);line(18,14,18,34);line(30,14,30,34);}
    else if(name=="delete"){line(11,14,37,14);line(18,9,30,9);rect(14,14,20,26);line(21,20,21,34);line(27,20,27,34);}
    else if(name=="relations"){circle(10,14);circle(38,14);circle(24,36);line(14,14,34,14);line(36,18,27,32);line(21,32,12,18);}
    else if(name=="templates"){rect(7,8,27,22,3);rect(13,16,27,22,3);line(20,23,33,23);line(20,29,31,29);}
    else if(name=="template_add"){rect(7,8,24,29,3);line(13,17,25,17);line(13,24,23,24);plus(36,34,7);}
    else if(name=="overview"){rect(8,7,32,34,3);for(int y:{16,24,32}){circle(15,y,2);line(21,y,34,y);}}
    else if(name=="workface"){rect(7,8,34,32);line(24,8,24,40);line(7,24,41,24);circle(15,16,2);circle(33,32,2);}
    else if(name=="resources"){circle(17,15,6);circle(32,17,5);p.drawArc(QRectF(7,22,22,18),0,180*16);p.drawArc(QRectF(23,24,18,15),0,180*16);}
    else if(name=="palette"){p.drawEllipse(QRectF(7,8,34,31));circle(17,17,2.5);circle(27,14,2.5);circle(35,21,2.5);circle(16,29,2.5);p.setBrush(QColor("#d3d0bd"));p.drawEllipse(QRectF(27,27,13,12));}
    else if(name=="calendar"){rect(7,9,34,32,3);line(7,18,41,18);line(15,6,15,13);line(33,6,33,13);for(int x:{15,24,33})for(int y:{25,33})circle(x,y,1.5);}
    else if(name=="settings"){line(9,14,39,14);line(9,24,39,24);line(9,34,39,34);circle(18,14);circle(31,24);circle(22,34);}
    else if(name=="expand"){line(10,17,24,31);line(24,31,38,17);}
    else if(name=="collapse"){line(10,31,24,17);line(24,17,38,31);}
    else if(name=="export"){rect(7,8,25,27,3);line(11,30,18,23);line(18,23,24,29);line(31,20,31,41);line(24,34,31,41);line(38,34,31,41);}
    else circle(24,24,14);
    p.end();return QIcon(pixmap);
}
