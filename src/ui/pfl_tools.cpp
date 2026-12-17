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
            else if(v.front()=='['){
                f.setForeground(view->palette().link());
                if(v.endsWith(']') && text::sectionArguments().contains(v.mid(1,v.size()-2).toString()))
                    f.setFontWeight(QFont::Bold);
            }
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
        query->setFocus();query->selectAll();invalidateSearch(0);
    };
    button("查找",[find]{find(false);})->setObjectName("sourceSearch");
    button("替换",[find]{find(true);});
    button("补全",[this]{complete();})->setToolTip("Ctrl+Space · 仅显式记录，草稿索引可能不完整");
    button("定位图形界面",[this]{if(locate)locate(edit->textCursor().blockNumber()+1);});
    button("草稿差异",[this]{if(draft)draft();});
    button("最近事务",[this]{if(transaction)transaction();});
    button("格式化文档",[this]{if(format)format();})->setObjectName("sourceFormat");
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
        if(!item)return;
        int i=tree->indexOfTopLevelItem(item->parent()?item->parent():item);
        if(i<0 || i>=sections.size())return;
        if(debounce.isActive()){
            // Rebuilding replaces tree items and syncs selection to the cursor.
            const auto selected=sections[i];
            rebuild();
            if(!selected.block.isValid())return;
            for(i=0;i<sections.size();++i)
                if(sections[i].block==selected.block && sections[i].name==selected.name)break;
            if(i==sections.size())return;
        }
        fold(i,!sections[i].folded);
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
    connect(query,&QLineEdit::textChanged,this,[this]{invalidateSearch(160);});
    connect(query,&QLineEdit::returnPressed,this,[this]{step(false);});
    for(auto box:{exact,word,regex})connect(box,&QCheckBox::toggled,this,[this]{invalidateSearch(0);});
    connect(replacement,&QLineEdit::textChanged,this,[this]{++replacementId;});
    connect(edit,&QPlainTextEdit::cursorPositionChanged,this,&SourceTools::sync);
    connect(edit->document(),&QTextDocument::contentsChange,this,[this,bar](int,int lost,int added){
        if(!lost && !added)return;
        unfold();
        debounce.start(220);related->hide();
        invalidateSearch(bar->isVisible()?180:-1);
    });
}

void SourceTools::resetIndex(){
    invalidateSearch(-1);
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
    if(s.folded==hide)return;
    if(!s.block.isValid()){s.folded=false;return;}
    auto end=i+1<sections.size()?sections[i+1].block:QTextBlock();
    s.folded=hide;
    auto item=tree->topLevelItem(i);
    int hidden=(end.isValid()?end.blockNumber():edit->blockCount())-s.block.blockNumber()-1;
    item->setText(0,item->text(0).section("  ▶",0,0)+(hide?QString("  ▶ 隐藏 %1 行").arg(hidden):QString()));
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

void SourceTools::complete(){
    auto c=edit->textCursor();
    auto line=c.block().text();
    auto rows=records();
    QString section;
    for(const auto &s:std::as_const(sections))if(s.block.blockNumber()<=c.blockNumber())section=s.name;
    auto result=text::completions(rows,section,line,c.positionInBlock(),c.blockNumber()+1);
    QMenu menu(this);
    menu.setObjectName("sourceSuggestions");
    for(auto [value,hint]:result.values.asKeyValueRange())
        menu.addAction((value+(hint.isEmpty()?QString():"   ·   "+hint)).replace("&","&&"))->setData(value);
    if(menu.isEmpty())return;
    if(menu.actions().size()==120)menu.addAction("仅显示前 120 项，请继续输入")->setEnabled(false);
    int revision=edit->document()->revision();
    auto request=searchId;
    auto action=menu.exec(edit->viewport()->mapToGlobal(edit->cursorRect().bottomLeft()));
    if(!action || request!=searchId || revision!=edit->document()->revision())return;
    auto insert=action->data().toString();
    unfold();
    int offset=c.block().position();
    c.setPosition(offset+result.start);
    c.setPosition(offset+result.end,QTextCursor::KeepAnchor);
    c.insertText(insert);
    if(insert.endsWith("\"\""))c.movePosition(QTextCursor::Left);
    edit->setTextCursor(c);edit->setFocus();
}

}
