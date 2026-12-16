#include "pfl_tools.h"
#include <QMessageBox>
#include <QCheckBox>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QBoxLayout>
#include <QLabel>
#include <QSpinBox>

namespace pf::ui {
namespace {
struct ChangeLine {
    text::DiffLine line;
    QString section;
    QString display() const {
        auto bytes=line.bytes;
        QString end;
        if(bytes.endsWith("\r\n")){end=" ⟨CRLF⟩";bytes.chop(2);}
        else if(bytes.endsWith('\n'))bytes.chop(1);
        else end=" ⟨EOF⟩";
        QString bom=bytes.startsWith("\xef\xbb\xbf")?"⟨BOM⟩":"";
        return QString::number(line.newLine?line.newLine:line.oldLine)+(line.newLine?"  + ":"  − ")+section+"  "+bom+QString::fromUtf8(bytes)+end;
    }
};
// Only label a replacement when the two adjacent rows have the same
// explicit identity. Keep both complete source lines in the comparison.
QString changedFields(const ChangeLine &a,const ChangeLine &b){
    if(a.line.newLine || !b.line.newLine || a.section!=b.section ||
       a.line.bytes.size()+b.line.bytes.size()>8192)return {};
    auto section=a.section.mid(1,a.section.size()-2);
    if(text::sectionArguments().value(section).isEmpty())return {};
    auto read=[&](const auto &c){
        auto line=QString::fromUtf8(c.line.bytes).trimmed();
        return text::scanRecord(line,{{},section,{},1});
    };
    auto left=read(a),right=read(b);
    if(!left || !right)return {};
    for(auto k:text::sectionArguments().value(section))
        if(left->fields.value(k).value!=right->fields.value(k).value)return {};
    QStringList keys;
    for(auto [k,v]:left->fields.asKeyValueRange())
        if(!right->fields.contains(k) || v.value!=right->fields.value(k).value)keys<<k;
    for(auto k:right->fields.keys())if(!left->fields.contains(k))keys<<k;
    return keys.join(", ");
}
struct Comparison {
    QList<ChangeLine> changes;
    bool fallback=false;
    Comparison(const QByteArray &a,const QByteArray &b){
        if(a==b)return;
        auto result=text::lineDiff(a,b);
        fallback=result.fallback;
        QString oldName,newName;
        for(const auto &line:std::as_const(result.lines)){
            auto t=line.bytes.trimmed();
            if(t.startsWith('[') || t.startsWith("\xef\xbb\xbf[")){
                auto header=QString::fromUtf8(t).section('#',0,0).trimmed();
                if(line.oldLine)oldName=header;
                if(line.newLine)newName=header;
            }
            if(!line.newLine || !line.oldLine)changes.append({line,line.newLine?newName:oldName});
        }
    }
    QString summary(int limit) const {
        if(fallback)return "超出行级比较预算，请打开完整原文对照。";
        if(changes.empty())return "无变更";
        QStringList rows;
        int size=0;
        for(const auto &c:changes){
            if(rows.size()>=limit || size>128*1024)break;
            rows<<c.display();size+=rows.last().size();
        }
        return QString("显示 %1 / %2 行差异\n").arg(rows.size()).arg(changes.size())+rows.join('\n');
    }
};
void browse(QWidget *owner,QString title,const QByteArray &a,const QByteArray &b,const Comparison &data,
            std::function<void(int)> jump={}){
    QDialog dialog(owner);
    dialog.setWindowTitle(title);
    auto layout=new QVBoxLayout(&dialog);
    auto label=new QLabel;
    auto page=new QSpinBox;
    layout->addWidget(label);layout->addWidget(page);
    auto list=new QListWidget;
    auto raw=new QPlainTextEdit;
    raw->setReadOnly(true);
    layout->addWidget(list);layout->addWidget(raw);
    list->setVisible(!data.fallback);raw->setVisible(data.fallback);
    constexpr int chunk=4096,perPage=250;
    int pages=data.fallback?int((qMax(a.size(),b.size())+chunk-1)/chunk):int((data.changes.size()+perPage-1)/perPage);
    page->setRange(1,qMax(1,pages));page->setSuffix(QString(" / %1 页").arg(page->maximum()));
    auto render=[&](int p){
        if(data.fallback){
            auto start=(p-1)*chunk;
            label->setText(QString("超过预算 · 原文 %1 → %2 字节 · 偏移 %3，逐字节对照").arg(a.size()).arg(b.size()).arg(start));
            auto show=[&](const QByteArray &bytes){
                auto piece=bytes.mid(start,chunk);
                return QString::fromUtf8(piece)+"\n"+QString::fromLatin1(piece.toHex(' '));
            };
            raw->setPlainText("原文\n"+show(a)+"\n\n候选\n"+show(b));return;
        }
        list->clear();
        int first=(p-1)*perPage,end=qMin(int(data.changes.size()),p*perPage);
        label->setText(QString("变更行 %1–%2，共 %3 行").arg(end?first+1:0).arg(end).arg(data.changes.size()));
        for(int i=first;i<end;++i){
            const auto &c=data.changes[i];
            auto item=new QListWidgetItem(c.display(),list);
            item->setData(Qt::UserRole,c.line.newLine);
            if(!c.line.newLine)item->setForeground(list->palette().placeholderText());
            else if(i){
                auto fields=changedFields(data.changes[i-1],c);
                if(!fields.isEmpty())item->setText("【"+fields+"】 "+item->text());
            }
        }
    };
    QObject::connect(page,&QSpinBox::valueChanged,&dialog,render);
    int target=0;
    if(jump)QObject::connect(list,&QListWidget::itemActivated,&dialog,[&](auto item){
        target=item->data(Qt::UserRole).toInt();
        if(target)dialog.accept();
    });
    render(1);dialog.resize(900,540);dialog.exec();
    if(target)jump(target);
}
}
QString sourceDiff(const QByteArray &a,const QByteArray &b,int limit){return Comparison(a,b).summary(limit);}
void acceptPreview(QWidget *owner,text::ProjectDocument &doc,text::ProjectDocument &&candidate){
    if(!doc.commitPreview(std::move(candidate)))QMessageBox::warning(owner,"候选已失效","工程已改变，请重新预览。");
}
void previewDiff(QMessageBox &box,const QByteArray &a,const QByteArray &b,QStringList details){
    auto data=std::make_shared<Comparison>(a,b);
    details<<data->summary(500);
    box.setDetailedText(details.join('\n'));
    auto inspect=new QCheckBox("查看完整差异…");
    box.setCheckBox(inspect);
    QObject::connect(inspect,&QCheckBox::clicked,&box,[&box,inspect,data,a,b]{
        inspect->setChecked(false);
        browse(&box,"候选变更",a,b,*data);
    });
}
void SourceTools::showDiff(QString title,const QByteArray &a,const QByteArray &b,bool navigable){
    const auto id=searchId;
    auto target=[this,id](int line){if(id==searchId && line<=edit->blockCount())jump(line);};
    browse(this,title,a,b,Comparison(a,b),navigable?std::function<void(int)>(target):nullptr);
}
}
