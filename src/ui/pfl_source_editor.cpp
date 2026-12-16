#include "pfl_source_editor.h"
#include <QPlainTextEdit>
#include <QTreeWidget>
#include <QPushButton>
#include <QLabel>
#include <QVBoxLayout>
#include <QScrollBar>
#include <QFontDatabase>
#include <QTextBlock>
#include <QThread>
#include <QCoreApplication>
#include <QMessageBox>

namespace pf::ui {
SourceEditor::SourceEditor(text::ProjectDocument &document,QWidget *parent):QWidget(parent),doc(document){
    auto layout=new QVBoxLayout(this);
    auto bar=new QHBoxLayout;
    layout->addLayout(bar);
    auto button=[bar](QString label,QString name){
        auto b=new QPushButton(label);
        b->setObjectName(name);
        b->setAutoDefault(false);
        bar->addWidget(b);
        return b;
    };
    check=button("校验","sourceValidate");
    submit=button("应用修改","sourceApply");
    resetButton=button("放弃草稿","sourceDiscard");
    status=new QLabel;
    status->setObjectName("sourceState");
    bar->addWidget(status,1);
    editor=new QPlainTextEdit;
    editor->setObjectName("pflSource");
    auto font=QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setFamilies({"Consolas","Menlo","DejaVu Sans Mono",font.family(),"Microsoft YaHei","PingFang SC","Noto Sans CJK SC"});
    editor->setFont(font);
    editor->setTabStopDistance(editor->fontMetrics().horizontalAdvance(' ')*4);
    editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    editor->installEventFilter(this);
    layout->addWidget(editor,4);
    issues=new QTreeWidget;
    issues->setObjectName("sourceDiagnostics");
    issues->setRootIsDecorated(false);
    issues->setHeaderLabels({"代码","级别","说明","行","列","长度","分区","实体 ID"});
    issues->setColumnWidth(2,390);
    layout->addWidget(issues,1);
    connect(issues,&QTreeWidget::itemClicked,this,[this](QTreeWidgetItem *item){
        auto ranges=editor->extraSelections();
        int i=item->data(0,Qt::UserRole).toInt();
        if(i<0 || i>=ranges.size())return;
        editor->setTextCursor(ranges[i].cursor);
        editor->centerCursor();
        editor->setFocus();
    });
    connect(submit,&QPushButton::clicked,this,[this]{commit();});
    connect(resetButton,&QPushButton::clicked,this,[this]{discard();});
    delay.setSingleShot(true);
    delay.setInterval(300);
    connect(&delay,&QTimer::timeout,this,&SourceEditor::validate);
    connect(check,&QPushButton::clicked,this,&SourceEditor::validate);
    connect(editor->document(),&QTextDocument::contentsChange,this,[this](int pos,int removed,int added){
        if(loading)return;
        auto document=editor->document();
        // QTextDocument includes a final synthetic paragraph separator.
        QTextCursor span(document);
        int last=document->characterCount()-1;
        span.setPosition(qMin(pos,last));
        int line=span.blockNumber();
        span.setPosition(qMin(pos+added,last),QTextCursor::KeepAnchor);
        auto inserted=span.selectedText().replace(QChar::ParagraphSeparator,'\n');
        auto count=inserted.count('\n');
        auto lost=QStringView(shadow).mid(pos,removed).count(u'\n');
        char style=endings.isEmpty()?'L':endings.at(qMin<qsizetype>(line,endings.size()-1));
        endings.replace(line,lost,endings.mid(line,qMin(count,lost))+QByteArray(qMax<qsizetype>(0,count-lost),style));
        shadow.replace(pos,removed,inserted);
        ++serial;
        queued=false;
        delay.stop();
        issues->clear();
        editor->setExtraSelections({});
        if(shadow==originalText)endings=originalEndings;
        if(stale())updateState(Conflict);
        else if(!repairing && shadow==originalText)updateState(Clean);
        else {updateState(Pending);delay.start();}
    });
    setEnabled(false);
}
bool SourceEditor::eventFilter(QObject *obj,QEvent *event){
    if(obj==editor && (event->type()==QEvent::ShortcutOverride || event->type()==QEvent::KeyPress)){
        auto key=static_cast<QKeyEvent *>(event);
        if(key->matches(QKeySequence::Undo) || key->matches(QKeySequence::Redo)){
            event->accept();
            if(event->type()==QEvent::KeyPress){
                bool undo=key->matches(QKeySequence::Undo);
                if(dirty()){if(undo)editor->undo();else editor->redo();}
                else if(history)history(undo);
            }
            return true;
        }
    }
    return QWidget::eventFilter(obj,event);
}
void SourceEditor::updateState(State next){
    state=next;
    static const QStringList labels={"与工程同步","等待校验","校验通过，尚未应用","校验失败","工程已变化，请复制或放弃草稿"};
    status->setText((repairing?QString("修复 · "):QString())+labels[state]);
    submit->setEnabled(state==Valid);
    check->setEnabled(dirty() && state!=Conflict);
    resetButton->setEnabled(dirty());
    if(changed)changed();
}
bool SourceEditor::stale() const {
    return !repairing && (revision!=doc.revision() || path!=doc.filePath());
}
void SourceEditor::sync(bool reset){
    if(!reset && dirty()){
        if(stale())updateState(Conflict);
        return;
    }
    if(!reset && !stale())return;
    revision=doc.revision();
    path=doc.filePath();
    base=doc.bytes();
    load();
}
void SourceEditor::startRepair(QString file,QByteArray original){
    repairing=true;
    path=file;
    base=original;
    load();
    validate();
}
void SourceEditor::load(){
    ++serial;
    delay.stop();
    queued=false;
    setEnabled(!path.isEmpty());
    loading=true;
    auto cursor=editor->textCursor();
    int start=cursor.anchor(),end=cursor.position(),scroll=editor->verticalScrollBar()->value();
    endings.clear();
    for(qsizetype i=base.indexOf('\n');i>=0;i=base.indexOf('\n',i+1))
        endings.append(i && base[i-1]=='\r'?'C':'L');
    originalEndings=endings;
    editor->setPlainText(QString::fromUtf8(base));
    shadow=originalText=editor->document()->toRawText().replace(QChar::ParagraphSeparator,'\n');
    cursor=editor->textCursor();
    cursor.setPosition(qMin<int>(start,shadow.size()));
    cursor.setPosition(qMin<int>(end,shadow.size()),QTextCursor::KeepAnchor);
    editor->setTextCursor(cursor);
    editor->verticalScrollBar()->setValue(scroll);
    editor->setExtraSelections({});
    issues->clear();
    loading=false;
    updateState(repairing?Pending:Clean);
}
QByteArray SourceEditor::candidate() const {
    QByteArray bytes;
    if(base.startsWith("\xef\xbb\xbf"))bytes.append("\xef\xbb\xbf");
    qsizetype line=0;
    for(auto part:QStringView(shadow).tokenize(u'\n')){
        if(line)bytes.append(line<=endings.size() && endings.at(line-1)=='C'?"\r\n":"\n");
        bytes.append(part.toUtf8());
        ++line;
    }
    return bytes;
}
void SourceEditor::validate(){
    delay.stop();
    if(!dirty() || stale())return;
    if(busy){queued=true;return;}
    busy=true;
    updateState(Pending);
    auto errors=std::make_shared<QVector<text::Diagnostic>>();
    auto worker=QThread::create([snapshot=repairing?text::ProjectDocument{}:doc,bytes=candidate(),rev=revision,file=path,repair=repairing,errors]{
        *errors=repair?text::parse(bytes,file).diagnostics:snapshot.validateText(rev,bytes);
    });
    worker->setParent(QCoreApplication::instance());
    connect(worker,&QThread::finished,worker,&QObject::deleteLater);
    connect(worker,&QThread::finished,this,[this,id=serial,errors]{
        busy=false;
        if(id==serial && !stale())report(*errors);
        if(queued){queued=false;validate();}
    });
    worker->start();
}
bool SourceEditor::apply(){
    if(!dirty())return true;
    if(stale()){updateState(Conflict);return false;}
    ++serial;
    delay.stop();
    queued=false;
    if(shadow!=editor->document()->toRawText().replace(QChar::ParagraphSeparator,'\n') || !shadow.isValidUtf16()){
        updateState(Conflict);
        return false;
    }
    auto bytes=candidate();
    auto normalized=QString::fromUtf8(base).replace("\r\n","\n");
    if(normalized!=originalText && QMessageBox::question(this,"特殊换行","编辑器会转换特殊换行符，确认应用？",
        QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes)return false;
    auto errors=repairing?doc.repair(path,base,bytes):doc.replaceText(revision,bytes);
    if(!errors.empty()){report(errors);return false;}
    repairing=false;
    sync(true);
    return true;
}
void SourceEditor::report(const QVector<text::Diagnostic> &errors){
    issues->clear();
    QList<QTextEdit::ExtraSelection> ranges;
    for(const auto &d:errors){
        auto a=d.at;
        bool global=a.global || a.line<=0;
        auto item=new QTreeWidgetItem(issues,{d.code,d.severity,d.message,global?"全局":QString::number(a.line),
            global?"":QString::number(a.column),global?"":QString::number(a.length),a.section,a.entity});
        item->setToolTip(2,d.message);
        item->setData(0,Qt::UserRole,-1);
        if(global)continue;
        auto block=editor->document()->findBlockByNumber(a.line-1);
        if(!block.isValid())continue;
        auto line=block.text();
        int first=qBound(0,a.column-1,int(line.size()));
        int last=qMin(int(line.size()),first+qMax(1,a.length));
        if(first<line.size() && first && line[first].isLowSurrogate())--first;
        if(last<line.size() && line[last].isLowSurrogate())++last;
        QTextEdit::ExtraSelection range;
        range.cursor=QTextCursor(block);
        range.cursor.setPosition(block.position()+first);
        range.cursor.setPosition(block.position()+last,QTextCursor::KeepAnchor);
        range.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
        range.format.setUnderlineColor(Qt::red);
        item->setData(0,Qt::UserRole,int(ranges.size()));
        ranges.append(range);
    }
    editor->setExtraSelections(ranges);
    updateState(errors.empty()?Valid:Invalid);
}
}
