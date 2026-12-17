#include <QLineEdit>
#include <QJsonDocument>
#include <QInputDialog>
#include <QComboBox>
#include "pfl_source_editor.h"
#include "pfl_tools.h"
#include <QPlainTextEdit>
#include <QTreeWidget>
#include <QPushButton>
#include <QLabel>
#include <QVBoxLayout>
#include <QScrollBar>
#include <QFontDatabase>
#include <QTextBlock>
#include <QFileDialog>
#include <QFileInfo>
#include <QDir>
#include <QFutureWatcher>
#include <QPromise>
#include <QElapsedTimer>
#include <QCoreApplication>
#include <QMessageBox>
#include <QKeyEvent>
#include <QInputMethodEvent>

namespace pf::ui {
// QTextDocument counts the underlying undo steps, including those in an edit
// block. Only commands changing line separators need a reversible patch.
void SourceEditor::LineMap::change(int steps,int line,int lost,int count){
    if(line<0 || line>styles.size() || lost>styles.size()-line){ok=false;return;}
    if(fresh)patches.erase(patches.upperBound(depth),patches.end());
    auto patch=patches.constFind(qMax(depth,steps));
    if(!fresh && steps!=depth && patch!=patches.cend()){
        const bool undo=steps<depth;
        const auto &before=undo?patch->after:patch->before;
        const auto &after=undo?patch->before:patch->after;
        if(line!=patch->line || lost!=before.size() || count!=after.size() ||
           styles.mid(line,lost)!=before){ok=false;return;}
        styles.replace(line,lost,after);
    }else if(lost || count){
        char adjacent=styles.isEmpty()?'L':styles.at(qMin<qsizetype>(line,styles.size()-1));
        auto before=styles.mid(line,lost);
        auto after=before.left(count)+QByteArray(qMax(0,count-lost),adjacent);
        if(before!=after){
            if(steps<=depth || !fresh){ok=false;return;}
            patches.insert(steps,{line,before,after});
            styles.replace(line,lost,after);
        }
    }
    fresh=false;
    depth=steps;
}

QThreadPool &SourceEditor::validationPool(){
    // No queued jobs. Editors retain just their latest request until a slot opens.
    static auto pool=[]{
        auto p=new QThreadPool(QCoreApplication::instance());
        p->setMaxThreadCount(1);
        QObject::connect(QCoreApplication::instance(),&QCoreApplication::aboutToQuit,p,[p]{p->waitForDone();});
        return p;
    }();
    return *pool;
}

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
    exportButton=button("导出源码草稿…","sourceExport");
    connect(button("查找引用","sourceReferences"),&QPushButton::clicked,this,&SourceEditor::findReferences);
    connect(button("语言帮助","sourceHelp"),&QPushButton::clicked,this,&SourceEditor::showHelp);
    connect(exportButton,&QPushButton::clicked,this,&SourceEditor::exportDraft);
    status=new QLabel;
    status->setObjectName("sourceState");
    bar->addWidget(status,1);
    tools=new SourceTools(this);
    editor=tools->edit;
    tools->validRows=[this]{
        return !dirty() && !repairing && !stale() && !converted?&doc.records():nullptr;
    };
    tools->rawDraft=[this]()->std::optional<QByteArray>{
        if(converted || state==Conflict || stale())return {};
        return candidate();
    };
    tools->format=[this]{formatDocument();};
    tools->locate=[this](int line){navigateLine(line);};
    tools->draft=[this]{
        if(auto bytes=candidate())tools->showDiff("未应用草稿",base,*bytes,true);
    };
    tools->transaction=[this]{
        if(repairing)return;
        if(auto old=doc.previousBytes())tools->showDiff(QString("%1 · %2 · r%3 · %4").arg(doc.lastOperation(),path).arg(doc.revision()).arg(doc.changeSummary()),*old,doc.bytes(),!dirty());
        else status->setText("当前工程没有事务记录");
    };
    editor->setObjectName("pflSource");
    auto font=QFontDatabase::systemFont(QFontDatabase::FixedFont);
    font.setFamilies({"Consolas","Menlo","DejaVu Sans Mono",font.family(),"Microsoft YaHei","PingFang SC","Noto Sans CJK SC"});
    editor->setFont(font);
    editor->setTabStopDistance(editor->fontMetrics().horizontalAdvance(' ')*4);
    editor->setLineWrapMode(QPlainTextEdit::NoWrap);
    editor->installEventFilter(this);
    editor->viewport()->installEventFilter(this);
    layout->addWidget(tools,4);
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
        tools->reveal(ranges[i].cursor.blockNumber()+1);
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
    connect(editor->document(),&QTextDocument::undoCommandAdded,this,[this]{if(!loading)lines.fresh=true;});
    connect(editor->document(),&QTextDocument::contentsChange,this,[this](int pos,int removed,int added){
        if(loading || (!removed && !added))return;
        local=true;
        ++serial;
        validated.reset();
        checkedBytes.clear();
        delay.stop();
        auto document=editor->document();
        // QTextDocument includes a final synthetic paragraph separator.
        QTextCursor span(document);
        int last=document->characterCount()-1;
        if(pos<0 || pos>shadow.size() || last<0 || removed<0 || added<0 || pos>last){
            lines.ok=false;
            updateState(Conflict);
            return;
        }
        span.setPosition(pos);
        int line=span.blockNumber();
        span.setPosition(pos+qMin(added,last-pos),QTextCursor::KeepAnchor);
        auto inserted=span.selectedText().replace(QChar::ParagraphSeparator,'\n');
        auto count=inserted.count('\n');
        auto lost=QStringView(shadow).mid(pos,removed).count(u'\n');
        lines.change(document->availableUndoSteps(),line,int(lost),int(count));
        shadow.replace(pos,removed,inserted);
        issues->clear();
        editor->setExtraSelections({});
        if(stale() || !lines.ok || state==Conflict)updateState(Conflict);
        else if(!repairing && shadow==originalText)updateState(Clean);
        else {updateState(Pending);delay.start(300);}
    });
    setEnabled(false);
}
namespace {
bool sameIdentity(const text::Record &a,const text::Record &b){
    if(a.at.section!=b.at.section || a.at.entity!=b.at.entity)return false;
    for(auto key:text::sectionArguments().value(a.at.section))
        if(a.fields.value(key).value!=b.fields.value(key).value)return false;
    return true;
}
const text::Record *uniqueMatch(const text::Document &rows,const text::Record &ref){
    const text::Record *match=nullptr;
    for(const auto &r:rows)if(sameIdentity(r,ref)){
        if(match || r.fields.value("name").value!=ref.fields.value("name").value)return nullptr;
        match=&r;
    }
    return match;
}
const text::Record *mapRecord(const text::Record &r,const text::Document &from,const text::Document &to){
    if(r.at.entity.isEmpty() || !uniqueMatch(from,r))return nullptr;
    auto match=uniqueMatch(to,r);
    if(!match)return nullptr;
    for(auto key:text::sectionArguments().value(r.at.section)){
        auto id=r.fields.value(key).value;
        if(id.isEmpty() || !id.front().isLetter())continue;
        QString section=id.startsWith("EV")?"EVENTS":id.startsWith("T")?"TASKS":id.startsWith("M")?"MATERIALS":"RESOURCES";
        if(section==r.at.section)continue;
        const text::Record *definition=nullptr;
        for(const auto &entry:from)if(entry.at.section==section && entry.at.entity==id){
            if(definition)return nullptr;
            definition=&entry;
        }
        if(!definition || !uniqueMatch(to,*definition))return nullptr;
    }
    return match;
}
}
bool SourceEditor::locate(const NavigationTarget &t){
    if(repairing || stale() || epoch!=t.epoch || revision!=t.revision)return false;
    const auto &valid=doc.records();
    auto row=std::lower_bound(valid.cbegin(),valid.cend(),t.row.at.line,[](const auto &r,int line){return r.at.line<line;});
    if(row==valid.cend() || row->at.line!=t.row.at.line || !sameIdentity(*row,t.row) ||
       row->fields.value("name").value!=t.row.fields.value("name").value)return false;
    auto draft=tools->records();
    auto match=dirty()?mapRecord(*row,valid,draft):&*row;
    if(!match)return false;
    tools->jump(match->at.line,match->at.column);return true;
}
void SourceEditor::navigateLine(int line){
    if(!navigate || repairing || stale())return;
    auto rows=tools->records();
    for(const auto &row:std::as_const(rows))if(row.at.line==line){
        auto match=dirty()?mapRecord(row,rows,doc.records()):&row;
        if(!match)break;
        auto copy=*match;
        navigate(copy);return;
    }
    status->setText("尚未应用、记录或引用端点缺失、改名或不唯一");
}
void SourceEditor::formatDocument(){
    auto bytes=candidate();
    if(!bytes || stale() || converted || (dirty() && !canApply())){
        QMessageBox::information(this,"格式化","请先通过校验并确认源码可无损转换。");return;
    }
    auto before=ticket();
    try{
        auto parsed=text::parse(*bytes,path);
        if(!parsed.input)return;
        auto formatted=text::encode(*parsed.input);
        auto after=text::parse(formatted,path);
        if(!after.input || text::encode(*after.input)!=formatted || text::fingerprint(*parsed.input)!=text::fingerprint(*after.input))
            throw std::invalid_argument("无法确认格式化前后语义一致");
        // Keep the original BOM and line endings via the normal draft path.
        auto normalized=QString::fromUtf8(formatted);
        if(normalized==shadow){status->setText("已是规范格式");return;}
        QByteArray preview=base.startsWith("\xef\xbb\xbf")?QByteArray("\xef\xbb\xbf"):QByteArray();
        int i=0;
        for(auto part:QStringView(normalized).tokenize(u'\n')){
            if(i)preview+=!lines.styles.isEmpty() && lines.styles.at(i<=lines.styles.size()?i-1:0)=='C'?"\r\n":"\n";
            preview+=part.toUtf8();++i;
        }
        if(preview.size()>text::maxBytes)throw std::invalid_argument("包含原始换行的规范输出超过 16 MiB");
        QMessageBox box(QMessageBox::Question,"格式化文档",
            "规范输出会重排记录、补齐默认值并将注释移到文件开头。展开详细信息查看差异。生成草稿？",
            QMessageBox::Ok|QMessageBox::Cancel,this);
        box.setDefaultButton(QMessageBox::Cancel);
        previewDiff(box,*bytes,preview);
        if(box.exec()!=QMessageBox::Ok || before!=ticket() || stale())return;
        auto c=editor->textCursor();
        tools->unfold();
        c.select(QTextCursor::Document);c.insertText(normalized);
        if(candidate()!=preview){
            editor->undo();
            QMessageBox::warning(this,"格式化","换行映射与预览不一致，已撤回。");
        }
    }catch(const std::exception &e){QMessageBox::warning(this,"无法格式化",QString::fromUtf8(e.what()));}
}

bool SourceEditor::eventFilter(QObject *obj,QEvent *event){
    // Never let a destructive gesture silently operate on hidden lines.
    if(event->type()==QEvent::ContextMenu || event->type()==QEvent::DragEnter ||
       event->type()==QEvent::Drop || event->type()==QEvent::InputMethod)tools->unfold();
    if(obj==editor && event->type()==QEvent::KeyPress){
        auto k=static_cast<QKeyEvent *>(event);
        if(k->key()==Qt::Key_Delete || k->key()==Qt::Key_Backspace ||
           k->matches(QKeySequence::Cut) || k->matches(QKeySequence::Paste) ||
           k->matches(QKeySequence::Undo) || k->matches(QKeySequence::Redo) ||
           (!k->text().isEmpty() && !(k->modifiers() & (Qt::ControlModifier|Qt::MetaModifier))))
            tools->unfold();
    }
    if(obj==editor && (event->type()==QEvent::ShortcutOverride || event->type()==QEvent::KeyPress)){
        auto key=static_cast<QKeyEvent *>(event);
        if(key->key()==Qt::Key_Space && key->modifiers()==Qt::ControlModifier){
            event->accept();
            if(event->type()==QEvent::KeyPress)tools->complete();
            return true;
        }
        if(key->matches(QKeySequence::Undo) || key->matches(QKeySequence::Redo)){
            event->accept();
            if(event->type()==QEvent::KeyPress){
                bool undo=key->matches(QKeySequence::Undo);
                if(localSession()){
                    if(undo && editor->document()->isUndoAvailable())editor->undo();
                    if(!undo && editor->document()->isRedoAvailable())editor->redo();
                }
                else if(history)history(undo);
            }
            return true;
        }
    }
    return QWidget::eventFilter(obj,event);
}
void SourceEditor::updateState(State next){
    state=next;
    static const QStringList labels={"与工程同步","等待校验","校验通过，尚未应用","校验失败","工程或换行映射冲突，请导出或放弃草稿"};
    status->setText((repairing?QString("修复 · "):QString())+labels[state]);
    submit->setEnabled(canApply());
    check->setEnabled(dirty() && state!=Conflict);
    resetButton->setEnabled(dirty() || localSession());
    exportButton->setEnabled(dirty());
    if(changed)changed();
}
bool SourceEditor::stale() const {
    return revision!=doc.revision() || (!repairing && path!=doc.filePath());
}
void SourceEditor::bind(quint64 next){
    tools->resetIndex();
    epoch=next;
    sync(true);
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
void SourceEditor::startRepair(QString file,QByteArray original,quint64 session){
    tools->resetIndex();
    epoch=session;
    revision=doc.revision();
    repairing=true;
    path=file;
    base=original;
    load();
    validate();
}
void SourceEditor::load(){
    ++serial;
    delay.stop();
    validated.reset();
    checkedBytes.clear();
    local=false;
    setEnabled(!path.isEmpty());
    loading=true;
    auto cursor=editor->textCursor();
    int start=cursor.anchor(),end=cursor.position(),scroll=editor->verticalScrollBar()->value();
    lines={};
    for(qsizetype i=base.indexOf('\n');i>=0;i=base.indexOf('\n',i+1))
        lines.styles.append(i && base[i-1]=='\r'?'C':'L');
    auto normalized=QString::fromUtf8(base).replace("\r\n","\n");
    if(editor->document()->toRawText().replace(QChar::ParagraphSeparator,'\n')!=normalized){
        tools->unfold();
        editor->setPlainText(normalized);
    }
    else editor->document()->clearUndoRedoStacks();
    shadow=originalText=editor->document()->toRawText().replace(QChar::ParagraphSeparator,'\n');
    converted=normalized!=originalText;
    if(converted){
        auto originalStyles=lines.styles;
        qsizetype line=0;
        lines.styles.clear();
        for(qsizetype i=0;i<normalized.size();++i){
            auto c=normalized[i];
            if(c=='\n')lines.styles.append(originalStyles.at(line++));
            else if(c=='\r' || c==QChar::ParagraphSeparator)lines.styles.append('L');
        }
    }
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
std::optional<QByteArray> SourceEditor::candidate() const {
    if(!lines.ok || !shadow.isValidUtf16() || lines.styles.size()!=shadow.count('\n') ||
       shadow!=editor->document()->toRawText().replace(QChar::ParagraphSeparator,'\n'))return {};
    if(shadow==originalText)return base;
    QByteArray bytes;
    if(base.startsWith("\xef\xbb\xbf"))bytes.append("\xef\xbb\xbf");
    qsizetype line=0;
    for(auto part:QStringView(shadow).tokenize(u'\n')){
        if(line)bytes.append(lines.styles.at(line-1)=='C'?"\r\n":"\n");
        bytes.append(part.toUtf8());
        ++line;
    }
    return bytes;
}

void SourceEditor::validate(){
    delay.stop();
    if(!dirty() || state==Conflict)return;
    if(stale()){updateState(Conflict);return;}
    if(state!=Pending)updateState(Pending);
    auto &pool=validationPool();
    if(pool.activeThreadCount()){delay.start(25);return;}

    QElapsedTimer timer;
    timer.start();
    auto bytes=candidate();
    if(!bytes){updateState(Conflict);return;}
    auto buildMs=timer.elapsed();
    auto id=ticket();
    struct Result { QVector<text::Diagnostic> errors; qint64 parseMs; };
    auto promise=std::make_shared<QPromise<Result>>();
    auto watcher=new QFutureWatcher<Result>(this);
    connect(watcher,&QFutureWatcher<Result>::finished,this,[this,id,bytes=*bytes,watcher,buildMs]{
        watcher->deleteLater();
        if(id!=ticket() || state!=Pending)return;
        if(stale()){updateState(Conflict);return;}
        QElapsedTimer ui;
        ui.start();
        auto result=watcher->result();
        delay.stop();
        validated=id;
        checkedBytes=bytes;
        report(result.errors);
        if(qEnvironmentVariableIsSet("PF_SOURCE_TIMING"))
            qInfo()<<"source bytes/build/parse/ui ms"<<bytes.size()<<buildMs<<result.parseMs<<ui.elapsed();
    });
    watcher->setFuture(promise->future());
    auto job=[snapshot=repairing?text::ProjectDocument{}:doc.validationSnapshot(),bytes=*bytes,id,promise]{
        promise->start();
        QElapsedTimer parse;
        parse.start();
        auto errors=id.repair?text::parse(bytes,id.path).diagnostics:snapshot.validateText(id.revision,bytes);
        promise->addResult(Result{std::move(errors),parse.elapsed()});
        promise->finish();
    };
    if(!pool.tryStart(std::move(job))){
        delete watcher;
        delay.start(25);
    }
}

bool SourceEditor::canApply() const {
    return state==Valid && validated==ticket() && !stale();
}
bool SourceEditor::confirmConversion(bool fallback){
    if(!fallback && !converted)return true;
    auto message=fallback?"换行映射异常。仅导出显示文本（UTF-8、LF，可能丢失 BOM 或替换异常字符）？":
        "原文含裸 CR 或特殊段落分隔符。继续将转换为 LF，可能改变混合换行。确认继续？";
    return QMessageBox::question(this,"特殊换行",message,QMessageBox::Yes|QMessageBox::Cancel,
                                 QMessageBox::Cancel)==QMessageBox::Yes;
}
bool SourceEditor::apply(){
    if(!dirty())return true;
    if(stale()){updateState(Conflict);return false;}
    if(!canApply()){
        if(state==Pending && delay.isActive())validate();
        return false;
    }
    auto id=ticket();
    auto bytes=checkedBytes;
    if(!confirmConversion() || ticket()!=id || !canApply() || bytes!=checkedBytes)return false;
    auto errors=repairing?doc.repair(path,base,bytes):doc.replaceText(revision,bytes);
    if(!errors.empty()){report(errors);return false;}
    repairing=false;
    sync(true);
    return true;
}
void SourceEditor::exportDraft(){
    auto id=ticket();
    auto target=QFileDialog::getSaveFileName(this,"导出草稿（可能无效，仅限新文件）",
        QFileInfo(path).completeBaseName()+".draft.pfl","PFL (*.pfl *.pf);;所有文件 (*)",nullptr,
        QFileDialog::DontConfirmOverwrite);
    if(target.isEmpty() || ticket()!=id)return;
    if(!exportTo(target))QMessageBox::warning(this,"未导出","请选择可写的新文件，不能覆盖工程或已有文件。");
    else QMessageBox::information(this,"已导出草稿","未应用或保存工程。草稿可能含错误。");
}
bool SourceEditor::exportTo(const QString &target){
    if(!dirty() || target.isEmpty())return false;
    QFileInfo out(target);
    // Compare parent identity as well, including when the original was deleted.
    auto sameTarget=[&](const QString &file){
        if(file.isEmpty())return false;
        QFileInfo original(file);
        return out.absoluteDir().canonicalPath().compare(original.absoluteDir().canonicalPath(),Qt::CaseInsensitive)==0 &&
               out.fileName().compare(original.fileName(),Qt::CaseInsensitive)==0;
    };
    if(out.exists() || out.isSymLink() || sameTarget(path) || sameTarget(doc.filePath()))return false;
    auto id=ticket();
    auto bytes=candidate();
    if((!bytes || *bytes!=base) && !confirmConversion(!bytes))return false;
    if(id!=ticket())return false;
    if(!bytes)bytes=editor->document()->toRawText().replace(QChar::ParagraphSeparator,'\n').toUtf8();
    return text::ProjectDocument::writeNewFile(target,*bytes).empty();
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

namespace pf::ui {
void SourceEditor::showHelp(){
    QDialog dialog(this);
    dialog.setWindowTitle("PFL v1 · 离线帮助与只读示例");
    auto layout=new QVBoxLayout(&dialog);
    auto topic=new QComboBox;
    auto search=new QLineEdit;
    search->setPlaceholderText("输入字段、规则或诊断代码，回车查找下一处");
    auto view=new QPlainTextEdit;
    view->setReadOnly(true);
    layout->addWidget(topic);layout->addWidget(search);layout->addWidget(view);
    auto read=[](QString path){QFile file(":/pfl/"+path);if(!file.open(QIODevice::ReadOnly))return file.errorString();return QString::fromUtf8(file.readAll());};
    auto schema=text::languageSchema()["sections"].toObject();
    QString help=read("docs/LANGUAGE_SPEC.md");
    help+="\nPFL100 检查分区、字段和引号\nPFL200 检查重复定义和单例键\nPFL300 核对前缀与定义\nPFL400 核对类型、范围和单位\nPFL500 按诊断检查跨记录约束\nPFL700 检查 UTF-8、大小和文件权限\n";
    for(auto s:schema.keys())help+="\n["+s+"]\n"+QString::fromUtf8(QJsonDocument(schema[s].toObject()).toJson());
    topic->addItem("语言规范与字段");
    topic->addItems({"README.md","minimal.pf","02-dependencies.pfl","03-crew-leveling.pfl",
                     "04-site-constraints.pfl","construction.pf","native.pfl","coverage.pf"});
    connect(topic,&QComboBox::currentIndexChanged,&dialog,[&](int i){
        view->setPlainText(i?read("examples/"+topic->currentText()):help);
    });
    view->setPlainText(help);
    auto find=[&]{
        if(!view->find(search->text())){view->moveCursor(QTextCursor::Start);view->find(search->text());}
    };
    connect(search,&QLineEdit::returnPressed,&dialog,find);
    for(auto b=editor->textCursor().block();b.isValid();b=b.previous()){
        auto line=b.text().section('#',0,0).trimmed();
        if(line.startsWith('[')){
            search->setText(line);
            view->moveCursor(QTextCursor::End);
            view->find(line,QTextDocument::FindBackward);
            break;
        }
    }
    if(auto issue=issues->currentItem()){
        search->setText(issue->text(0));
        view->moveCursor(QTextCursor::Start);find();
    }
    dialog.resize(850,620);dialog.exec();
}

void SourceEditor::findReferences(){
    auto stamp=ticket();
    if(indexed!=stamp){symbols=text::references(tools->records(),&outgoing);indexed=stamp;}
    QDialog dialog(this);
    dialog.setWindowTitle("查找引用 · 双击定位");
    auto layout=new QVBoxLayout(&dialog);
    bool writable=!dirty() && !repairing && !stale() && !converted;
    layout->addWidget(new QLabel(writable?"显式源码与派生关系 · 归档结果为历史快照，不参与改名":"草稿索引可能不完整，请先应用有效源码再改名"));
    auto picker=new QComboBox;
    auto tree=new QTreeWidget;
    tree->setHeaderLabels({"位置","分区","实体","用途"});
    auto rename=new QPushButton("重命名实体编号…");
    layout->addWidget(picker);layout->addWidget(tree);layout->addWidget(rename);
    auto keys=symbols.keys();
    int selected=0;
    auto cursor=editor->textCursor();
    for(int i=0;i<keys.size();++i){
        auto key=keys[i];
        picker->addItem(key.first+" · "+key.second);
        for(auto &hit:symbols[key])if(hit.at.line==cursor.blockNumber()+1 &&
            hit.at.column<=cursor.positionInBlock()+1 && hit.at.column+hit.at.length>cursor.positionInBlock())selected=i;
    }
    auto render=[&](int i){
        tree->clear();
        rename->setEnabled(writable && i>=0 && keys[i].first!="TRADES");
        if(i<0)return;
        const auto key=keys[i];
        rename->setText(key.first=="TRADES"?"工种请使用工种管理器":"重命名实体编号…");
        for(auto &hit:symbols[key]){
            if(hit.definition)for(const auto &[target,ref]:outgoing.value(hit.at.line)){
                auto item=new QTreeWidgetItem(tree,{QString("%1:%2").arg(ref.at.line).arg(ref.at.column),
                    ref.at.section,ref.at.entity,ref.field+" → "+target.first+" "+target.second});
                item->setData(0,Qt::UserRole,ref.at.line);item->setData(1,Qt::UserRole,ref.at.column);
            }
            const auto &at=hit.at;
            QString kind=hit.definition?"定义":at.section=="PREVIOUS_PLAN"?"历史基准":"显式";
            auto item=new QTreeWidgetItem(tree,{QString("%1:%2").arg(at.line).arg(at.column),at.section,at.entity,kind+" "+hit.field});
            item->setData(0,Qt::UserRole,at.line);item->setData(1,Qt::UserRole,at.column);
        }
        if(writable && (key.first=="TASKS" || key.first=="EVENTS")){
            auto input=doc.snapshot();
            int id=key.second.mid(key.first=="TASKS"?1:2).toInt();
            for(auto &edge:input->model.dependencies)if((edge.predecessor==id || edge.successor==id) &&
                (edge.templateRelationId || edge.workTemplateStepRelationId)){
                auto rule=edge.templateRelationId?"PROCESS_LINKS":"STEP_LINKS";
                auto num=edge.templateRelationId.value_or(edge.workTemplateStepRelationId.value_or(0));
                auto hits=symbols.value({rule,QString::number(num)});
                if(hits.size()!=1)continue;
                auto at=hits.first().at;
                auto item=new QTreeWidgetItem(tree,{QString("%1:%2").arg(at.line).arg(at.column),rule,at.entity,
                    QString("派生 %1 → %2").arg(edge.predecessor).arg(edge.successor)});
                item->setData(0,Qt::UserRole,at.line);item->setData(1,Qt::UserRole,at.column);
            }
        }
        for(int j=0;j<3;++j)tree->resizeColumnToContents(j);
    };
    picker->setCurrentIndex(selected);render(picker->currentIndex());
    connect(picker,&QComboBox::currentIndexChanged,&dialog,render);
    connect(tree,&QTreeWidget::itemDoubleClicked,&dialog,[&](auto item,int){
        if(stamp==ticket() && !stale())tools->jump(item->data(0,Qt::UserRole).toInt(),item->data(1,Qt::UserRole).toInt());
        dialog.accept();
    });
    connect(rename,&QPushButton::clicked,&dialog,[&]{
        auto key=keys[picker->currentIndex()];
        auto next=QInputDialog::getText(&dialog,"重命名","新编号（保留前缀）",QLineEdit::Normal,key.second);
        if(next.isEmpty() || stamp!=ticket() || stale())return;
        auto copy=doc;
        auto errors=copy.renameSymbol(revision,key,next);
        if(!errors.empty()){QMessageBox::warning(&dialog,"无法改名",errors.first().message);return;}
        QMessageBox box(QMessageBox::Question,"重命名预览",
            QString("%1 → %2，定义及 %3 处显式引用。同步修改工程内基准，归档不变。v1 编号无法保证历史身份，排序和排程可能改变。")
            .arg(key.second,next).arg(symbols[key].size()-1),QMessageBox::Ok|QMessageBox::Cancel,&dialog);
        previewDiff(box,doc.bytes(),copy.bytes());
        if(box.exec()!=QMessageBox::Ok || stamp!=ticket() || stale())return;
        acceptPreview(&dialog,doc,std::move(copy));
        dialog.accept();sync();if(renamed)renamed();
    });
    dialog.resize(740,480);dialog.exec();
}
}
