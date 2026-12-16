#include "pfl_tools.h"
#include <QThreadPool>
#include <QFutureWatcher>
#include <QPromise>
#include <QRegularExpression>
#include <QElapsedTimer>
#include <QPlainTextEdit>
#include <QLineEdit>
#include <QCheckBox>
#include <QLabel>
#include <QMessageBox>

namespace pf::ui {
namespace {
QThreadPool &searchPool(){
    static QThreadPool pool;
    static const bool configured=[](){pool.setMaxThreadCount(1);return true;}();
    Q_UNUSED(configured);
    return pool;
}
struct Matches {
    QList<QPair<int,int>> spans;
    QString message,detail;
};
Matches matchSnapshot(const QString &s,QString pattern,bool regex,bool exact,bool word,const std::atomic_bool &stop){
    if(regex && (pattern.size()>512 || s.size()>4*1024*1024))
        return {{},"正则超限","最多 512 个模式码元、4194304 个文本码元"};
    if(!s.isValidUtf16() || (regex && pattern.contains("\\C")))return {{},"不支持拆分 UTF-16 码元",{}};
    if(!regex)pattern=QRegularExpression::escape(pattern);
    if(word)pattern="\\b(?:"+pattern+")\\b";
    if(regex)pattern="(*LIMIT_MATCH=100000)(*LIMIT_DEPTH=500)"+pattern;
    QRegularExpression re(pattern,QRegularExpression::UseUnicodePropertiesOption |
        (exact?QRegularExpression::NoPatternOption:QRegularExpression::CaseInsensitiveOption));
    if(!re.isValid())return {{},"正则错误",re.errorString()};
    Matches result;
    QElapsedTimer elapsed;elapsed.start();
    int pos=0;
    while(pos<=s.size()){
        if(stop.load())return {};
        // Validate the immutable UTF-16 subject once, not once per match.
        auto m=re.matchView(s,pos,QRegularExpression::NormalMatch,QRegularExpression::DontCheckSubjectStringMatchOption);
        if(!m.isValid() || elapsed.elapsed()>1500)return {{},"匹配超限","请简化查询或缩小文本"};
        if(!m.hasMatch())break;
        if(m.capturedLength()<=0 || m.capturedStart()<pos)return {{},"不支持零宽",{}};
        if(result.spans.size()==50000)return {{},">50000 · 请缩小范围",{}};
        pos=m.capturedEnd();
        if(pos<s.size() && s[pos].isLowSurrogate())return {{},"匹配边界无效",{}};
        result.spans.append({int(m.capturedStart()),pos});
    }
    result.message=result.spans.empty()?QString("无结果"):QString::number(result.spans.size())+" 处";
    return result;
}
}
SourceTools::~SourceTools(){if(active)active->store(true);}
void SourceTools::invalidateSearch(int delay){
    ++searchId;ready=false;requestedStep=0;
    if(active)active->store(true);
    searchDelay.stop();hits.clear();count->clear();count->setToolTip({});
    if(delay>=0 && !query->text().isEmpty()){count->setText("搜索中…");searchDelay.start(delay);}
}
void SourceTools::search(){
    searchDelay.stop();
    if(query->text().isEmpty() || ready)return;
    count->setText("搜索中…");
    if(active || searchPool().activeThreadCount()){
        searchDelay.start(25);
        return;
    }
    auto id=searchId;
    auto accept=[this,id](Matches result){
        if(id!=searchId)return;
        hits=std::move(result.spans);ready=true;
        count->setText(result.message);count->setToolTip(result.detail);
        int direction=std::exchange(requestedStep,0);
        if(direction)step(direction<0);
    };
    auto s=edit->document()->toRawText().replace(QChar::ParagraphSeparator,'\n');
    auto pattern=query->text();
    bool regular=regex->isChecked(),sensitive=exact->isChecked(),whole=word->isChecked();
    if(!regular && s.size()<65536){
        accept(matchSnapshot(s,pattern,false,sensitive,whole,std::atomic_bool(false)));
        return;
    }
    auto promise=std::make_shared<QPromise<Matches>>();
    auto watcher=new QFutureWatcher<Matches>(this);
    active=std::make_shared<std::atomic_bool>(false);
    connect(watcher,&QFutureWatcher<Matches>::finished,this,[this,watcher,accept]{
        watcher->deleteLater();active.reset();
        accept(watcher->result());
    });
    watcher->setFuture(promise->future());
    // A busy pool retains no queued snapshots. The timer retries only the latest query.
    if(!searchPool().tryStart([promise,stop=active,s,pattern,regular,sensitive,whole]{
        promise->start();
        promise->addResult(matchSnapshot(s,pattern,regular,sensitive,whole,*stop));
        promise->finish();
    })){
        delete watcher;active.reset();searchDelay.start(25);
    }
}
void SourceTools::step(bool reverse){
    if(!ready){requestedStep=reverse?-1:1;search();return;}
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
    if(!ready){search();return;}
    if(hits.empty())return;
    auto c=edit->textCursor();
    auto spans=hits;
    auto value=replacement->text();
    if(!all){
        QPair<int,int> pair{c.selectionStart(),c.selectionEnd()};
        if(!hits.contains(pair)){step(false);return;}
        spans={pair};
    }
    auto original=rawDraft();
    if(!original || !value.isValidUtf16() || value.contains(QChar::ParagraphSeparator) || value.contains('\r') ||
       value.contains('\n') || value.contains(QChar::Null)){count->setText("无法无损替换");return;}
    auto raw=edit->document()->toRawText().replace(QChar::ParagraphSeparator,'\n');
    qint64 size=original->size()+qint64(value.toUtf8().size())*spans.size();
    for(auto [start,end]:std::as_const(spans)){
        auto part=QStringView(raw).mid(start,end-start);
        if(part.contains(u'\n') || (!start && value.startsWith(QChar::ByteOrderMark))){
            count->setText("不支持跨行或 BOM 替换");return;
        }
        size-=part.toUtf8().size();
    }
    if(size>text::maxBytes){count->setText("替换后超过 16 MiB");return;}
    if(all){
        auto id=searchId,change=replacementId;
        int rev=edit->document()->revision();
        if(QMessageBox::question(this,"替换草稿",QString("替换全部 %1 处？").arg(spans.size()),
            QMessageBox::Ok|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Ok || rev!=edit->document()->revision() ||
            id!=searchId || change!=replacementId || rawDraft()!=original)return;
    }
    unfold();
    // Replace one contiguous range for dense matches. Avoid thousands of
    // layout passes and a separate undo command for each substitution.
    if(spans.size()>512){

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

}
