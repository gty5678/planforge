#include "planforge/text/project_document.h"
#include "common.h"
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace pf::text {
namespace {
QVector<Diagnostic> fileError(const QString &path,const QString &message){
    return {{{path,{},{}}, "PFL700",message}};
}
}
QVector<Diagnostic> ProjectDocument::accept(QByteArray candidate,const QString &path){
    Document syntax;
    auto parsed=parse(candidate,path,&syntax);
    if(!parsed.input)return parsed.diagnostics;
    input_=std::move(parsed.input);
    syntax_=std::move(syntax);
    bytes_=std::move(candidate);
    ++revision_;
    return {};
}
QVector<Diagnostic> ProjectDocument::open(const QString &path){
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly))return fileError(path,file.errorString());
    auto data=file.read(maxBytes+1);
    if(file.error()!=QFile::NoError)return fileError(path,file.errorString());
    auto canonical=QFileInfo(file).canonicalFilePath();
    auto errors=accept(std::move(data),canonical);
    if(errors.isEmpty()){
        path_=canonical;
        saved_=bytes_;
        edits_.clear();
        cursor_=0;
    }
    return errors;
}
QVector<Diagnostic> ProjectDocument::setDuration(int taskId,int minutes){
    const auto id="T"+QString::number(taskId);
    for(const auto &row:std::as_const(syntax_)){
        if(row.at.section!="TASKS" || row.at.entity!=id)continue;
        const bool insert=!row.fields.contains("duration");
        const auto loc=row.fields.value(insert?"@id":"duration").at;
        qsizetype lineStart=0;
        for(int i=1;i<loc.line;++i)lineStart=bytes_.indexOf('\n',lineStart)+1;
        const auto end=bytes_.indexOf('\n',lineStart);
        const auto line=QString::fromUtf8(bytes_.mid(lineStart,end<0?-1:end-lineStart));
        const auto start=loc.column-1+(insert?loc.length:0);
        const auto prefix=QStringView(line).first(start);
        Edit edit{lineStart+prefix.toUtf8().size(),
                  insert?QByteArray():line.mid(start,loc.length).toUtf8(),
                  (insert?QByteArray(" duration="):QByteArray())+QByteArray::number(minutes)+"min"};
        return apply(std::move(edit));
    }
    return {{{path_,"TASKS",id},"PFL300","找不到任务"}};
}
QVector<Diagnostic> ProjectDocument::apply(Edit edit){
    if(edit.before==edit.after)return {};
    auto candidate=bytes_;
    candidate.replace(edit.offset,edit.before.size(),edit.after);
    auto errors=accept(std::move(candidate),path_);
    if(errors.isEmpty()){
        edits_.resize(cursor_);
        edits_.append(std::move(edit));
        ++cursor_;
    }
    return errors;
}
QVector<Diagnostic> ProjectDocument::create(const QString &path){
    QFile file(path);
    if(!file.open(QIODevice::WriteOnly|QIODevice::NewOnly))return fileError(path,file.errorString());
    const QByteArray data="[FORMAT]\nversion=1\n[PROJECT]\nstart="+QDate::currentDate().toString(Qt::ISODate).toLatin1()+"T08:00\n";
    if(file.write(data)!=data.size() || !file.flush()){
        auto error=file.errorString();
        file.remove();
        return fileError(path,error);
    }
    file.close();
    return open(path);
}
QVector<Diagnostic> ProjectDocument::append(const QString &section,const QString &record){
    const QByteArray newline=bytes_.contains("\r\n")?"\r\n":"\n";
    QByteArray addition=bytes_.endsWith('\n')?QByteArray():newline;
    addition+='['+section.toLatin1()+']'+newline+record.toUtf8()+newline;
    return apply({bytes_.size(),{},addition});
}
QVector<Diagnostic> ProjectDocument::addTask(int id,const QString &name){
    return append("TASKS","T"+QString::number(id)+" name="+quote(name));
}
QVector<Diagnostic> ProjectDocument::addEquipment(int id,const QString &name){
    return append("RESOURCES","E"+QString::number(id)+" type=equipment name="+quote(name));
}
bool ProjectDocument::replay(const Edit &edit,bool forward){
    auto candidate=bytes_;
    candidate.replace(edit.offset,(forward?edit.before:edit.after).size(),forward?edit.after:edit.before);
    return accept(std::move(candidate),path_).isEmpty();
}
bool ProjectDocument::undo(){
    if(!cursor_ || !replay(edits_[cursor_-1],false))return false;
    --cursor_;
    return true;
}
bool ProjectDocument::redo(){
    if(cursor_==edits_.size() || !replay(edits_[cursor_],true))return false;
    ++cursor_;
    return true;
}
QVector<Diagnostic> ProjectDocument::save(){
    QFile existing(path_);
    if(!existing.open(QIODevice::ReadOnly))return fileError(path_,existing.errorString());
    const auto disk=existing.read(maxBytes+1);
    if(existing.error()!=QFile::NoError)return fileError(path_,existing.errorString());
    if(disk!=saved_)return fileError(path_,"文件已被外部修改，请重新加载");
    existing.close();
    if(!dirty())return {};
    QSaveFile file(path_);
    if(!file.open(QIODevice::WriteOnly) || file.write(bytes_)!=bytes_.size() || !file.commit())
        return fileError(path_,file.errorString());
    saved_=bytes_;
    return {};
}
}
