#include "pfl_tools.h"
#include <QPlainTextEdit>
#include <QTreeWidget>
#include <QLineEdit>
#include <QCheckBox>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QBoxLayout>
#include <QSplitter>
#include <QMessageBox>
#include <QPainter>
#include <QSyntaxHighlighter>
#include <QRegularExpression>
#include <QShortcut>
#include <QAbstractTextDocumentLayout>
#include <QMenu>
#include <QScrollBar>

namespace pf::ui {
namespace {
class Highlight final:public QSyntaxHighlighter {
    QPlainTextEdit *view;
public:
    Highlight(QPlainTextEdit *v):QSyntaxHighlighter(v->document()),view(v){}
    void highlightBlock(const QString &s) override {
        static const QRegularExpression token(R"pfl(#[^\n]*|\[[^\]#]*\]?|"(?:\\.|[^"\\])*"?|[^\s="#]+)pfl");
        static const QRegularExpression escape(R"(\\.)"),ref("^(?:EV|[TCESRM])[0-9]+$");
        bool dark=view->palette().base().color().lightness()<128;
        auto color=[dark](const char *light,const char *night){return QColor(dark?night:light);};
        auto it=token.globalMatch(s);
        while(it.hasNext()){
            auto m=it.next();
            auto v=m.capturedView();
            int i=m.capturedStart(),n=m.capturedLength();
            QTextCharFormat f;
            if(v.front()=='#')f.setForeground(view->palette().placeholderText());
            else if(v.front()=='['){f.setForeground(view->palette().link());f.setFontWeight(QFont::Bold);}
            else if(v.front()=='"')f.setForeground(color("#227044","#98dba2"));
            else if(i+n<s.size() && s[i+n]=='=')f.setForeground(color("#165a99","#87cfff"));
            else if(v==u"->"){f.setFontWeight(QFont::Bold);f.setForeground(view->palette().link());}
            else if(v==u"true" || v==u"false")f.setForeground(color("#9b3184","#ed9edf"));
            else if(ref.matchView(v).hasMatch())f.setForeground(color("#7542ad","#cda9ff"));
            else if(v.front().isDigit() || v.front()=='-')f.setForeground(color("#a44b10","#ffc27d"));
            else f.setForeground(view->palette().text());
            setFormat(i,n,f);
            if(v.front()=='"'){
                auto escapes=escape.globalMatchView(v);
                while(escapes.hasNext())setFormat(i+escapes.next().capturedStart(),2,color("#b42e51","#ff8d98"));
            }
        }
    }
};

class CodeView final:public QPlainTextEdit {
    QWidget *margin=new QWidget(this);
    Highlight *syntax=new Highlight(this);
    void sizeMargin(){
        int w=fontMetrics().horizontalAdvance('9')*QString::number(blockCount()).size()+16;
        setViewportMargins(w,0,0,0);
        margin->setGeometry(contentsRect().left(),contentsRect().top(),w,viewport()->height());
        setTabStopDistance(fontMetrics().horizontalAdvance(' ')*4);
        margin->update();
    }
    void resizeEvent(QResizeEvent *e) override {QPlainTextEdit::resizeEvent(e);sizeMargin();}
    void changeEvent(QEvent *e) override {
        QPlainTextEdit::changeEvent(e);
        if(e->type()==QEvent::FontChange)sizeMargin();
        if(e->type()==QEvent::PaletteChange)syntax->rehighlight();
    }
    bool eventFilter(QObject *o,QEvent *e) override {
        if(o!=margin || e->type()!=QEvent::Paint)return QPlainTextEdit::eventFilter(o,e);
        QPainter p(margin);
        p.fillRect(margin->rect(),palette().alternateBase());
        for(auto b=firstVisibleBlock();b.isValid();b=b.next()){
            if(!b.isVisible())continue;
            auto r=blockBoundingGeometry(b).translated(contentOffset());
            if(r.top()>margin->height())break;
            bool active=b==textCursor().block();
            QRect row(0,qRound(r.top()),margin->width(),qRound(r.height()));
            if(active)p.fillRect(row,palette().highlight());
            p.setPen(active?palette().highlightedText().color():palette().text().color());
            p.drawText(row.adjusted(0,0,-6,0),Qt::AlignRight|Qt::AlignVCenter,QString::number(b.blockNumber()+1));
        }
        return true;
    }
public:
    CodeView(){
        margin->installEventFilter(this);
        connect(this,&QPlainTextEdit::blockCountChanged,this,[this]{sizeMargin();});
        connect(this,&QPlainTextEdit::updateRequest,margin,[this]{margin->update();});
        connect(this,&QPlainTextEdit::cursorPositionChanged,margin,[this]{margin->update();});
        sizeMargin();
    }
};
}

SourceTools::SourceTools(QWidget *parent):QWidget(parent){
    auto layout=new QVBoxLayout(this);
    layout->setContentsMargins(0,0,0,0);
    auto row=new QHBoxLayout;
    layout->addLayout(row);
    auto button=[this,&row](QString title,auto fn){
        auto b=new QPushButton(title);
        b->setAutoDefault(false);
        row->addWidget(b);
        connect(b,&QPushButton::clicked,this,fn);
        return b;
    };
    auto shortcut=[this](QKeySequence key,auto fn){
        auto s=new QShortcut(key,this);
        s->setContext(Qt::WidgetWithChildrenShortcut);
        connect(s,&QShortcut::activated,this,fn);
    };
    auto bar=new QWidget;
    auto find=[this,bar](bool replace){
        bar->show();
        replacement->setVisible(replace);
        if(edit->textCursor().hasSelection())query->setText(edit->textCursor().selectedText().replace(QChar::ParagraphSeparator,'\n'));
        query->setFocus();query->selectAll();search();
    };
    button("查找",[find]{find(false);});
    button("替换",[find]{find(true);});
    button("补全",[this]{complete();})->setToolTip("Ctrl+Space · 仅显式记录，草稿索引可能不完整");
    button("定位图形界面",[this]{if(locate)locate(edit->textCursor().blockNumber()+1);});
    button("草稿差异",[this]{if(draft)draft();});
    button("最近事务",[this]{if(transaction)transaction();});
    button("格式化文档",[this]{if(format)format();});
    row->addStretch();
    shortcut(QKeySequence::Find,[find]{find(false);});
    shortcut(QKeySequence("Ctrl+H"),[find]{find(true);});

    shortcut(QKeySequence("F3"),[this]{step(false);});
    shortcut(QKeySequence("Shift+F3"),[this]{step(true);});
    shortcut(QKeySequence("Esc"),[this,bar]{bar->hide();edit->setFocus();});
    layout->addWidget(bar);
    row=new QHBoxLayout(bar);
    row->setContentsMargins(0,0,0,0);
    row->addWidget(query=new QLineEdit,1);
    query->setObjectName("sourceFind");
    row->addWidget(replacement=new QLineEdit,1);
    replacement->setObjectName("sourceReplace");
    replacement->setPlaceholderText("替换为（纯文本）");
    row->addWidget(exact=new QCheckBox("区分大小写"));
    row->addWidget(word=new QCheckBox("整词"));
    row->addWidget(regex=new QCheckBox("正则"));
    row->addWidget(count=new QLabel);
    count->setObjectName("sourceCount");
    regex->setObjectName("sourceRegex");
    button("上一个",[this]{step(true);});
    button("下一个",[this]{step(false);});
    button("替换当前",[this]{if(replacement->isVisible())replace(false);else replacement->show();});
    button("全部替换",[this]{if(replacement->isVisible())replace(true);else replacement->show();})->setObjectName("replaceAll");
    button("×",[bar]{bar->hide();});
    bar->hide();
    auto split=new QSplitter;
    layout->addWidget(split);
    auto left=new QWidget;
    auto side=new QVBoxLayout(left);
    side->setContentsMargins(0,0,0,0);
    side->addWidget(filter=new QLineEdit);
    filter->setPlaceholderText("筛选分区或实体");
    side->addWidget(tree=new QTreeWidget,3);
    tree->setObjectName("sourceOutline");
    tree->setHeaderLabel("分区 · 草稿索引可能不完整");
    side->addWidget(related=new QListWidget,1);
    related->hide();
    row=new QHBoxLayout;
    side->addLayout(row);
    button("折叠 / 展开",[this]{
        auto item=tree->currentItem();
        if(item && !debounce.isActive()){
            int i=tree->indexOfTopLevelItem(item->parent()?item->parent():item);
            if(i>=0)fold(i,!sections[i].folded);
        }
    })->setObjectName("sourceFold");
    button("全部展开",[this]{unfold();});
    split->addWidget(left);
    split->addWidget(edit=new CodeView);
    split->setStretchFactor(1,1);
    split->setSizes({220,850});
    connect(tree,&QTreeWidget::itemClicked,this,[this](auto item){
        if(!debounce.isActive())jump(item->data(0,Qt::UserRole).toInt());
    });
    connect(related,&QListWidget::itemClicked,this,[this](auto item){jump(item->data(Qt::UserRole).toInt());});
    connect(filter,&QLineEdit::textChanged,this,[this](QString q){
        for(int i=0;i<tree->topLevelItemCount();++i){
            auto item=tree->topLevelItem(i);
            bool match=item->text(0).contains(q,Qt::CaseInsensitive),show=match;
            for(int j=0;j<item->childCount();++j){
                auto child=item->child(j);
                bool ok=match || child->text(0).contains(q,Qt::CaseInsensitive);
                child->setHidden(!ok);show|=ok;
            }
            item->setHidden(!show);
            if(!q.isEmpty() && show)item->setExpanded(true);
        }
    });
    debounce.setSingleShot(true);
    searchDelay.setSingleShot(true);
    connect(&debounce,&QTimer::timeout,this,&SourceTools::rebuild);
    connect(&searchDelay,&QTimer::timeout,this,&SourceTools::search);
    connect(query,&QLineEdit::textChanged,this,[this]{searchDelay.start(160);});
    connect(query,&QLineEdit::returnPressed,this,[this]{step(false);});
    for(auto box:{exact,word,regex})connect(box,&QCheckBox::toggled,this,&SourceTools::search);
    connect(edit,&QPlainTextEdit::cursorPositionChanged,this,&SourceTools::sync);
    connect(edit->document(),&QTextDocument::contentsChange,this,[this,bar](int,int lost,int added){
        if(!lost && !added)return;
        debounce.start(220);related->hide();hits.clear();
        if(bar->isVisible())searchDelay.start(180);
    });
}

void SourceTools::resetIndex(){
    unfold();sections.clear();index.clear();links.clear();children.clear();
    tree->clear();related->hide();
    debounce.start(0);
}
text::Document SourceTools::records(){
    if(debounce.isActive())rebuild();
    return index;
}
void SourceTools::rebuild(){
    debounce.stop();
    QMap<int,QString> folded;
    for(const auto &s:sections)if(s.folded && s.block.isValid())folded[s.block.blockNumber()]=s.name;
    tree->clear();index.clear();sections.clear();links.clear();children.clear();
    const auto *valid=validRows?validRows():nullptr;
    int row=0;
    auto record=[&](QStringView line,const QString &section,int number)->std::optional<text::Record>{
        if(!valid)return text::scanRecord(line,{{},section,{},number});
        if(row<valid->size() && valid->at(row).at.line==number)return valid->at(row++);
        return {};
    };
    QTreeWidgetItem *item=nullptr;
    QString name;
    int n=0;
    auto finish=[&]{if(item)item->setText(0,QString("[%1]  %2").arg(name).arg(n));};
    bool changed=false;
    for(auto b=edit->document()->begin();b.isValid();b=b.next()){
        auto line=b.text();
        auto t=line.trimmed();
        if(t.startsWith('[')){
            finish();n=0;
            auto header=t.section('#',0,0).trimmed();
            name=header.endsWith(']')?header.mid(1,header.size()-2):QString("?");
            item=new QTreeWidgetItem(tree);
            item->setData(0,Qt::UserRole,b.blockNumber()+1);
            sections.append({b,name,folded.value(b.blockNumber())==name});
        }else if(auto r=record(line,name,b.blockNumber()+1)){
            index.append(*r);++n;
            if(name!="TASKS" && name!="EVENTS" && !r->at.entity.isEmpty()){
                links[r->at.entity]<<int(index.size()-1);
                if(name=="DEPENDENCIES")links[r->fields.value("@to").value]<<int(index.size()-1);
            }
            if(name=="TASKS" || name=="RESOURCES" || name=="EVENTS"){
                auto child=new QTreeWidgetItem(item,{r->at.entity+" "+r->fields.value("name").value});
                child->setData(0,Qt::UserRole,r->at.line);
                children.insert(r->at.line,child);
            }
        }
        bool visible=sections.isEmpty() || !sections.last().folded || sections.last().block==b;
        if(visible!=b.isVisible()){b.setVisible(visible);b.setLineCount(visible?1:0);changed=true;}
    }
    if(changed)edit->document()->markContentsDirty(0,edit->document()->characterCount());
    finish();
    filter->textChanged(filter->text());
    sync();
}
void SourceTools::sync(){
    if(debounce.isActive())return;
    int line=edit->textCursor().blockNumber()+1;
    int i=sections.size()-1;
    while(i>=0 && sections[i].block.blockNumber()>=line)--i;
    related->hide();
    if(i<0)return;
    auto item=tree->topLevelItem(i);
    tree->setCurrentItem(children.value(line,item));
    if(sections[i].name!="TASKS" && sections[i].name!="EVENTS")return;
    auto it=std::lower_bound(index.cbegin(),index.cend(),line,[](const auto &r,int l){return r.at.line<l;});
    if(it==index.cend() || it->at.line!=line)return;
    related->clear();
    for(int pos:links.value(it->at.entity)){
        const auto &r=index.at(pos);
        auto link=new QListWidgetItem(QString("%1  %2").arg(r.at.line).arg(r.at.section),related);
        link->setData(Qt::UserRole,r.at.line);
    }
    related->setVisible(related->count()>0);
}
void SourceTools::fold(int i,bool hide){
    auto &s=sections[i];
    if(s.folded==hide || !s.block.isValid())return;
    auto end=i+1<sections.size()?sections[i+1].block:QTextBlock();
    s.folded=hide;
    if(hide)edit->setTextCursor(QTextCursor(s.block));
    for(auto b=s.block.next();b.isValid() && b!=end;b=b.next()){
        b.setVisible(!hide);b.setLineCount(hide?0:1);
    }
    edit->document()->markContentsDirty(s.block.position(),(end.isValid()?end.position():edit->document()->characterCount())-s.block.position());
    edit->viewport()->update();
}
void SourceTools::unfold(){
    for(int i=0;i<sections.size();++i)fold(i,false);
}
void SourceTools::reveal(int line){
    if(debounce.isActive())rebuild();
    for(int i=sections.size()-1;i>=0;--i)if(sections[i].block.blockNumber()<line){fold(i,false);break;}
}
void SourceTools::jump(int line,int column){
    reveal(line);
    auto b=edit->document()->findBlockByNumber(line-1);
    if(!b.isValid())return;
    QTextCursor c(b);
    c.setPosition(b.position()+qBound(0,column-1,b.length()-1));
    edit->setTextCursor(c);edit->centerCursor();edit->setFocus();
}

void SourceTools::search(){
    searchDelay.stop();hits.clear();
    auto pattern=query->text();
    count->clear();count->setToolTip({});
    if(pattern.isEmpty())return;
    if(!regex->isChecked())pattern=QRegularExpression::escape(pattern);
    if(word->isChecked())pattern="\\b(?:"+pattern+")\\b";
    QRegularExpression re(pattern,QRegularExpression::UseUnicodePropertiesOption |
        (exact->isChecked()?QRegularExpression::NoPatternOption:QRegularExpression::CaseInsensitiveOption));
    if(!re.isValid()){count->setText("正则错误");count->setToolTip(re.errorString());return;}
    auto s=edit->document()->toRawText().replace(QChar::ParagraphSeparator,'\n');
    auto it=re.globalMatch(s);
    int total=0;
    while(it.hasNext()){
        auto m=it.next();
        if(!m.capturedLength()){hits.clear();count->setText("不支持零宽");return;}
        if(++total<=50000)hits.append({int(m.capturedStart()),int(m.capturedEnd())});
        else {count->setText(">50000 · 请缩小范围");hits.clear();return;}
    }
    count->setText(QString::number(total)+" 处");
}
void SourceTools::step(bool reverse){
    if(searchDelay.isActive() || hits.empty())search();
    if(hits.empty())return;
    auto c=edit->textCursor();
    auto it=std::lower_bound(hits.cbegin(),hits.cend(),reverse?c.selectionStart():c.selectionEnd(),
        [](auto pair,int pos){return pair.first<pos;});
    if(reverse){if(it==hits.cbegin())it=hits.cend();--it;}
    else if(it==hits.cend())it=hits.cbegin();
    c.setPosition(it->first);reveal(c.blockNumber()+1);
    c.setPosition(it->second,QTextCursor::KeepAnchor);reveal(c.blockNumber()+1);
    edit->setTextCursor(c);edit->centerCursor();
}
void SourceTools::replace(bool all){
    search();
    if(hits.empty())return;
    auto c=edit->textCursor();
    auto spans=hits;
    auto value=replacement->text();
    if(!all){
        QPair<int,int> pair{c.selectionStart(),c.selectionEnd()};
        if(!hits.contains(pair)){step(false);return;}
        spans={pair};
    }else{
        int rev=edit->document()->revision();
        if(QMessageBox::question(this,"替换草稿",QString("替换全部 %1 处？").arg(spans.size()),
            QMessageBox::Ok|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Ok || rev!=edit->document()->revision())return;
    }
    if(qint64(value.size())*spans.size()>text::maxBytes){count->setText("替换过大");return;}
    unfold();
    // Replace one contiguous range for dense matches. Avoid thousands of
    // layout passes and a separate undo command for each substitution.
    if(spans.size()>512){
        auto raw=edit->document()->toRawText().replace(QChar::ParagraphSeparator,'\n');
        QString result;
        int pos=spans.first().first;
        for(auto [start,end]:std::as_const(spans)){
            result+=QStringView(raw).mid(pos,start-pos);
            result+=value;
            pos=end;
        }
        c.setPosition(spans.first().first);
        c.setPosition(pos,QTextCursor::KeepAnchor);
        c.insertText(result);
    }else{
        c.beginEditBlock();
        for(auto i=spans.crbegin();i!=spans.crend();++i){
            c.setPosition(i->first);c.setPosition(i->second,QTextCursor::KeepAnchor);c.insertText(value);
        }
        c.endEditBlock();
    }
    edit->setTextCursor(c);edit->setFocus();
}

void SourceTools::complete(){
    auto c=edit->textCursor();
    auto line=c.block().text();
    auto left=line.left(c.positionInBlock());
    static const QRegularExpression parts(R"pfl(#[^\n]*|"(?:\\.|[^"\\])*"?|[^\s="#]+|=)pfl");
    QString section;
    records();
    for(const auto &s:std::as_const(sections))if(s.block.blockNumber()<=c.blockNumber())section=s.name;
    int start=left.size();
    while(start && !left[start-1].isSpace() && left[start-1]!='=')--start;
    auto prefix=left.mid(start);
    QMenu menu(this);
    menu.setObjectName("sourceSuggestions");
    auto offer=[&](QString value,QString hint={}){
        if(!value.startsWith(prefix,Qt::CaseInsensitive) || menu.actions().size()>=120)return;
        menu.addAction(value+(hint.isEmpty()?QString():"   ·   "+hint))->setData(value);
    };
    if(left.trimmed().isEmpty() || left.trimmed().startsWith('['))
        for(auto key:text::sectionArguments().keys())offer("["+key+"]");
    auto hints=text::fieldHints(section);
    auto args=text::sectionArguments().value(section);
    int position=0;
    QString key;
    auto it=parts.globalMatch(line);
    while(it.hasNext()){
        auto m=it.next();
        int i=m.capturedStart();
        auto v=m.captured();
        if(v.startsWith('#')){if(i<left.size())return;break;}
        if(v.startsWith('"') && i<left.size() && (m.capturedEnd()>left.size() || !v.endsWith('"')))return;
        if(m.capturedEnd()<line.size() && line[m.capturedEnd()]=='='){
            if(m.capturedEnd()+1==start)key=v;
            else hints.remove(v);
        }
        if(i<start && position<args.size())++position;
    }
    if(section=="PROJECT" || section=="FORMAT" || section=="CALENDAR")
        for(const auto &r:std::as_const(index))if(r.at.section==section && r.at.line!=c.blockNumber()+1)
            for(auto k:r.fields.keys())hints.remove(k);
    if(section=="RESOURCES" && line.trimmed().startsWith('C') && !line.contains("crew_demand="))hints["crew_demand"]="number";
    if(section=="TASKS" && line.contains("mode=quantity"))
        for(auto k:{"quantity","unit","productivity","efficiency"})if(!line.contains(QString(k)+"="))hints[k]=QString(k)=="unit"?"string":"number";
    QString type=hints.value(key);
    if(key.isEmpty() && position<args.size()){
        key=args[position];
        if(key=="@arrow")offer("->");
        else if(key=="@material" || section=="DELIVERIES")type="MATERIALS";
        else if(key=="@resource" || (key=="@id" && section.startsWith("RESOURCE_")) || section=="SPACE_STATE")type="RESOURCES";
        else if(section=="DEPENDENCIES" || section=="PREVIOUS_PLAN")type="activity";
        else if(section.startsWith("ACTUAL") || section=="REQUIREMENTS" || section=="MATERIAL_DEMANDS" || section.startsWith("SPACE_"))type="TASKS";
    }
    if(key.isEmpty()){
        static const QMap<QString,QString> descriptions{
            {"name","名称 · 双引号字符串"},{"notes","备注 · 双引号字符串"},{"parent","父任务 · T 编号"},
            {"priority","优先级 · 整数，默认 50"},{"duration","工期 · 默认 480min"},{"lag_days","间隔天数 · 默认 0"},
            {"ignore_noise","忽略噪声限制 · 默认 false"},{"enabled","启用 · 默认 true"},
            {"capacity","容量 · 默认 1"},{"start","开始时刻"},{"sort_order","顺序 · 整数，默认 0"}
        };
        for(auto [field,kind]:hints.asKeyValueRange())
            offer(field+"="+(kind=="string"?"\"\"":""),descriptions.value(field,kind));
    }else if(type=="bool"){offer("true");offer("false");}
    else if(type=="string")offer("\"\"");
    else if(type=="days"){offer("Mon,Tue,Wed,Thu,Fri");offer("Mon,Tue,Wed,Thu,Fri,Sat,Sun");}
    else if(type=="intervals")offer("08:00-12:00,13:00-17:00");
    else if(type.contains('/') || type=="1"){
        for(auto option:type.split('/')){
            if(key=="type" && section=="RESOURCES"){
                auto id=line.trimmed().left(1);
                if(id!=(option=="crew"?"C":option=="equipment"?"E":option=="workface"?"S":"R"))continue;
            }
            offer(option);
        }
    }else if(!type.isEmpty()){
        auto self=line.simplified().section(' ',0,0);
        for(const auto &r:std::as_const(index)){
            auto s=r.at.section,id=r.at.entity,name=r.fields.value("name").value;
            if(type!=s && !(type=="activity" && (s=="TASKS" || s=="EVENTS")) &&
               !(type=="crew" && s=="RESOURCES" && id.startsWith('C')))continue;
            if((key=="parent" || key=="@to" || key=="alternative") && self==id)continue;
            if(section.startsWith("SPACE_") && s=="RESOURCES" && !id.startsWith('S') &&
                r.fields.value("type").value!="access" && r.fields.value("is_workface").value!="true")continue;
            if(s=="TRADES"){
                if(name.isEmpty() || name.contains(QChar::Null) || name.contains('\r'))continue;
                id=text::quote(name);
            }
            if(!id.isEmpty())offer(id,name+"  L"+QString::number(r.at.line));
        }
    }
    if(menu.isEmpty())return;
    if(menu.actions().size()==120)menu.addAction("仅显示前 120 项，请继续输入")->setEnabled(false);
    int revision=edit->document()->revision();
    auto action=menu.exec(edit->viewport()->mapToGlobal(edit->cursorRect().bottomLeft()));
    if(!action || revision!=edit->document()->revision())return;
    auto insert=action->data().toString();
    if(left.size()<line.size() && !line[left.size()].isSpace() && line[left.size()]!='#'){
        if(line[left.size()]==']' && insert.endsWith(']'))insert.chop(1);
        else if(line[left.size()]=='=' && insert.contains('='))insert=insert.section('=',0,0);
        else return;
    }
    c.setPosition(c.block().position()+start,QTextCursor::KeepAnchor);
    c.insertText(insert);
    if(insert.endsWith("\"\""))c.movePosition(QTextCursor::Left);
    edit->setTextCursor(c);edit->setFocus();
}

QString sourceDiff(const QByteArray &before,const QByteArray &after,int limit){
    if(before==after)return "无变更";
    if(before.count('\n')>300000 || after.count('\n')>300000)
        return QString("超过 30 万行，仅显示大小变化 %1 → %2 字节").arg(before.size()).arg(after.size());
    auto a=before.split('\n'),b=after.split('\n');
    QStringList output;
    QString oldSection,newSection;
    int i=0,j=0;
    auto section=[](QString &name,const QByteArray &line){
        auto s=QString::fromUtf8(line).trimmed();
        if(s.startsWith('['))name=s.section('#',0,0).trimmed();
    };
    auto show=[&](const QByteArray &line){
        return (line.startsWith("\xef\xbb\xbf")?QString("⟨BOM⟩"):QString())+QString::fromUtf8(line).replace('\r',"␍");
    };
    while(i<a.size() || j<b.size()){
        if(i<a.size())section(oldSection,a[i]);
        if(j<b.size())section(newSection,b[j]);
        if(i<a.size() && j<b.size() && a[i]==b[j]){++i;++j;continue;}
        if(output.size()>=limit){
            output<<QString("… 已截断，原文 %1 行，现文 %2 行").arg(a.size()).arg(b.size());break;
        }
        bool add=i==a.size(),del=j==b.size();
        for(int k=1;k<=32 && !add && !del;++k){
            if(i+k<a.size() && a[i+k]==b[j])del=true;
            else if(j+k<b.size() && b[j+k]==a[i])add=true;
        }
        if(!add){output<<QString::number(j+1)+"  − "+oldSection+"  "+show(a[i]);++i;}
        if(!del){output<<QString::number(j+1)+"  + "+newSection+"  "+show(b[j]);++j;}
    }
    return output.join('\n');
}
void SourceTools::showDiff(QString title,const QByteArray &a,const QByteArray &b,bool navigable){
    QDialog dialog(this);
    dialog.setWindowTitle(title);
    auto layout=new QVBoxLayout(&dialog);
    auto list=new QListWidget;
    layout->addWidget(list);
    list->addItems(sourceDiff(a,b).split('\n'));
    auto full=new QPushButton("查看全部差异");
    layout->addWidget(full);
    connect(full,&QPushButton::clicked,&dialog,[&]{list->clear();list->addItems(sourceDiff(a,b,INT_MAX).split('\n'));full->hide();});
    int rev=edit->document()->revision();
    if(navigable)connect(list,&QListWidget::itemActivated,&dialog,[&](QListWidgetItem *item){
        int line=item->text().section(' ',0,0).toInt();
        if(line && rev==edit->document()->revision()){dialog.accept();jump(qMin(line,edit->blockCount()));}
    });
    dialog.resize(840,500);
    dialog.exec();
}
}
