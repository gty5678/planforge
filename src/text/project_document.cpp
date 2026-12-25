#include "planforge/text/project_document.h"
#include "common.h"
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QLockFile>
#include <QThread>
#include <QTemporaryFile>
#include <QDateTime>
#include <QUuid>
#include <QDir>
#include <filesystem>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <io.h>
#else
#include <sys/stat.h>
#endif

namespace pf::text {
namespace {
struct FileIdentity {
    bool valid=false;
    quint64 device=0,inode=0;
    bool operator==(const FileIdentity &) const=default;
};
// Platform file identity for conservative replacement detection. Returns an
// invalid identity when the platform or filesystem cannot provide one; callers
// then fall back to content comparison and document the degraded guarantee.
FileIdentity identityOfFile(const QFile &file){
    if(!file.isOpen())return {};
#ifdef Q_OS_WIN
    const HANDLE handle=reinterpret_cast<HANDLE>(_get_osfhandle(static_cast<int>(file.handle())));
    if(handle==INVALID_HANDLE_VALUE || handle==nullptr)return {};
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(handle,&info))return {};
    FileIdentity id;
    id.valid=true;
    id.device=quint64(info.dwVolumeSerialNumber);
    id.inode=(quint64(info.nFileIndexHigh)<<32)|quint64(info.nFileIndexLow);
    return id;
#else
    struct stat info{};
    if(::fstat(static_cast<int>(file.handle()),&info)!=0)return {};
    FileIdentity id;
    id.valid=true;
    id.device=quint64(info.st_dev);
    id.inode=quint64(info.st_ino);
    return id;
#endif
}
struct TargetCheck {bool ok=false;QString message;};
// Re-read the target path as close to commit as practical. Deleted, replaced,
// recreated, unreadable or oversized targets abort conservatively.
TargetCheck verifyTargetFile(const QString &path,const QByteArray &expected,const FileIdentity &expectedIdentity){
    QFile current(path);
    if(!current.open(QIODevice::ReadOnly))
        return {false,"保存前目标文件已被删除、替换或无法读取（外部修改）："+current.errorString()+"；本地修改仍在窗口中，可另存或重新加载"};
    const auto actualIdentity=identityOfFile(current);
    const auto data=current.read(maxBytes+1);
    if(current.error()!=QFile::NoError || data.size()>maxBytes)
        return {false,"保存前读取目标文件失败（外部修改或文件过大）："+current.errorString()+"；本地修改仍在窗口中"};
    if(data!=expected)
        return {false,"保存前检测到外部修改，请重新加载或另存本地修改"};
    if(expectedIdentity.valid && actualIdentity.valid && !(actualIdentity==expectedIdentity))
        return {false,"保存前检测到目标文件已被外部替换（文件身份已变化），请重新加载或另存本地修改"};
    return {true,{}};
}
// Write a uniquely named, non-overwriting recovery copy next to the project.
// Existing paths are never replaced; temp file + hard link provides exclusive
// publication and every failure is reported to the caller.
bool createRecoveryCopy(const QByteArray &bytes,const QString &originalPath,QString &where,QString &error){
    const QFileInfo info(originalPath);
    const QString directory=info.absolutePath();
    const QString base=info.fileName();
    QString lastError;
    for(int attempt=0;attempt<8;++attempt){
        const QString name=QString("%1.external-%2-%3.pfl").arg(base)
            .arg(QDateTime::currentDateTimeUtc().toString("yyyyMMdd-HHmmss"))
            .arg(QUuid::createUuid().toString(QUuid::Id128).left(12));
        const QString candidate=QDir(directory).filePath(name);
        if(QFileInfo::exists(candidate))continue;
        const auto errors=ProjectDocument::writeNewFile(candidate,bytes);
        if(errors.isEmpty()){where=candidate;return true;}
        lastError=errors.first().message;
    }
    error=lastError.isEmpty()?"无法生成唯一的恢复文件名":lastError;
    return false;
}
// Imported route drafts may contain gaps. Block new gaps and refuse to generate
// transport across an old gap without preventing unrelated repairs or undo.
QMap<int,QSet<QPair<int,int>>> routeGaps(const Catalog &catalog){
    QMap<int,QMap<int,RouteStep>> ordered;
    for(const auto &step:catalog.routeSteps)ordered[step.routeId][step.sortOrder]=step;
    QMap<int,QSet<QPair<int,int>>> gaps;
    for(auto [route,steps]:ordered.asKeyValueRange()){
        int last=0;
        for(const auto &step:steps){
            const auto segment=catalog.segments.value(step.segmentId);
            auto from=step.reverse?segment.toNodeId:segment.fromNodeId;
            if(last && last!=from)gaps[route].insert({last,from});
            last=step.reverse?segment.fromNodeId:segment.toNodeId;
        }
    }
    return gaps;
}

// Generated additions contain only section headers and complete records.
// Insert before independent trailing comments and whitespace, never between
// an introductory comment and its record. Keep the old order as a fallback.
QByteArray insertSections(const QByteArray &base,const QByteArray &tail,const QByteArray &nl){
    if(tail.isEmpty())return base;
    QMap<QByteArray,QByteArray> groups;
    QList<QByteArray> order;
    QByteArray section;
    for(auto row:tail.split('\n')){
        if(row.endsWith('\r'))row.chop(1);
        if(row.isEmpty())continue;
        if(row.startsWith('[')){
            section=row;
            if(!groups.contains(section))order<<section;
        }else groups[section]+=row+nl;
    }
    auto lines=base.split('\n');
    QMap<QByteArray,int> ends;
    for(int i=0;i<lines.size();++i){
        auto row=lines[i];
        if(!i && row.startsWith("\xef\xbb\xbf"))row.remove(0,3);
        row=row.trimmed();
        if(row.isEmpty() || row.startsWith('#'))continue;
        if(row.startsWith('['))section=row.split('#').first().trimmed();
        ends[section]=i;
    }
    QByteArray missing;
    for(auto key:order){
        if(!ends.contains(key)){missing+=key+nl+groups[key];continue;}
        int i=ends[key];
        auto ending=lines[i].endsWith('\r')?QByteArray("\r\n"):i+1<lines.size()?QByteArray("\n"):nl;
        auto rows=groups[key];
        rows.replace(nl,ending);
        if(i+1<lines.size())lines[i]+='\n'+rows.chopped(1);
        else lines[i]+=ending+rows;
    }
    auto result=lines.join('\n');
    if(!missing.isEmpty()){
        if(!result.endsWith('\n'))result+=nl;
        result+=missing;
    }
    auto legacy=base+(base.endsWith('\n')?QByteArray():nl)+tail;
    if(result==legacy)return result;
    auto old=parse(legacy),next=parse(result);
    try{
        if(old.input && next.input && encode(*old.input)==encode(*next.input))return result;
    }catch(const std::exception &){}
    return legacy;
}
}
QVector<Diagnostic> ProjectDocument::fileError(const QString &path,const QString &message){
    return {{{path,{},{},1,1,0,true}, "PFL700",message}};
}
namespace {
// Compare the complete candidate, including any related edits in the same transaction.
QString bindingConflicts(const ScheduleModel &before,const ScheduleModel &after){
    QSet<int> flowing;
    for(const auto &d:before.dependencies)if(d.sourceType=="workface_flow")
        flowing<<d.predecessor<<d.successor;
    QMap<int,QString> flow;
    for(const auto &d:after.dependencies)if(d.sourceType=="workface_flow"){
        const auto edge=QString("workface_flow T%1 → T%2").arg(d.predecessor).arg(d.successor);
        flow[d.predecessor]=flow[d.successor]=edge;
    }
    QMap<int,const Activity *> previous;
    for(const auto &a:before.tasks)if(flowing.contains(a.id) || !a.execution.actualOccupancy.empty())
        previous[a.id]=&a;
    if(previous.empty())return {};
    QMap<int,Resource> pool;
    if(before.availableResources)for(const auto &r:*before.availableResources)pool.insert(r.id,r);
    if(after.availableResources)for(const auto &r:*after.availableResources)pool.insert(r.id,r);
    auto bindings=[&](const Activity &task){
        QSet<int> ids;
        for(const auto &q:task.requirements)ids.insert(q.resourceId);
        for(const auto &r:task.resources){pool.insert(r.id,r);ids.insert(r.id);}
        return ids;
    };
    QStringList issues;
    for(const auto &a:after.tasks){
        auto old=previous.value(a.id);
        if(!old)continue;
        const auto prior=bindings(*old),next=bindings(a);
        if(prior==next)continue;
        for(int rid:(prior-next)|(next-prior)){
            const auto r=pool.value(rid);
            const auto label=activityId(a)+" "+resourceId(r)+" · ";
            if(flowing.contains(a.id) && flow.contains(a.id) && r.servesAsWorkface())
                issues<<label+flow.value(a.id)+"，请先在任务关系中处理流水关系";
            if(!next.contains(rid) && old->execution.actualOccupancy.contains(rid) && a.execution.actualOccupancy.contains(rid))
                issues<<label+"ACTUAL_OCCUPANCY，请先在施工实绩中核对历史占用";
        }
    }
    return issues.join("\n");
}
}
QVector<Diagnostic> ProjectDocument::accept(QByteArray candidate,const QString &path,const Edit *edit){
    Document syntax;
    auto parsed=parse(candidate,path,&syntax);
    if(!parsed.input)return parsed.diagnostics;
    if(edit && input_){
        QMap<int,const Activity *> next;
        for(const auto &a:parsed.input->model.tasks)next[a.id]=&a;
        QSet<int> consumed;
        for(const auto &e:input_->model.site.stock)if(e.kind==StockKind::Consumed)consumed.insert(e.taskId);
        for(const auto &old:input_->model.tasks){
            auto current=next.value(old.id);
            if(old.methods.isEmpty() && (!current || current->methods.isEmpty()))continue;
            if(!old.execution.actualStart.isValid() && old.execution.actualOccupancy.isEmpty() && !consumed.contains(old.id))continue;
            const auto message=activityId(old)+" 已有实绩或消耗，不能切换、删除或改变已执行方式的工期、工种和设备";
            if(!current || old.actualMethod!=current->actualMethod || old.methods.keys()!=current->methods.keys())
                return fileError(path,message);
            auto signature=[](const Activity &a){
                QStringList values;
                auto add=[&](const ResourceRequirement &q){
                    values<<QString("%1/%2/%3/%4/%5").arg(q.resourceId).arg(q.demand,0,'g',17)
                        .arg(int(q.occupancy)).arg(q.phaseMinutes).arg(q.releaseEventId.value_or(0));
                };
                for(const auto &q:a.requirements)add(q);
                for(const auto &r:a.resources)add(r.requirement());
                values.sort();
                return std::tuple(a.production.mode,a.production.quantity,a.production.unit,a.production.efficiency,
                    a.production.unitsPerCrewHour,a.durationMinutes,a.trade,a.crewPolicy(),a.crewOccupancy,a.calendar,values);
            };
            auto fixed=[&](const Activity &a,const ScheduleModel &model,int method){
                QMap<int,Resource> pool;
                if(model.availableResources)for(const auto &r:*model.availableResources)pool[r.id]=r;
                return signature(effectiveActivity(a,method,pool));
            };
            for(int id:old.methods.keys())if(!old.actualMethod || id==old.actualMethod)
                if(fixed(old,input_->model,id)!=fixed(*current,parsed.input->model,id))return fileError(path,message);
        }
    }
    if(edit && !edit->renumberResources && input_){
        const auto issues=bindingConflicts(input_->model,parsed.input->model);
        if(!issues.isEmpty())return fileError(path,issues);
    }
    if(edit && input_ && !parsed.input->catalog.routeSteps.empty()){
        auto gaps=routeGaps(parsed.input->catalog);
        if(!gaps.empty()){
            auto old=routeGaps(input_->catalog);
            for(auto [route,pairs]:gaps.asKeyValueRange()){
                pairs.subtract(old.value(route));
                if(!pairs.empty()){
                    auto gap=*pairs.begin();
                    return fileError(path,QString("路线 %1 不连通：节点 %2 无法接续节点 %3").arg(route).arg(gap.first).arg(gap.second));
                }
            }
        }
    }
    input_=std::move(parsed.input);
    syntax_=std::move(syntax);
    bytes_=std::move(candidate);
    ++revision_;
    return {};
}
QVector<Diagnostic> ProjectDocument::replaceText(quint64 expected,const QByteArray &candidate){
    if(!input_ || expected!=revision_)return fileError(path_,"工程未打开或版本已变化");
    if(candidate.size()>maxBytes)return fileError(path_,"文件超过 16 MiB");
    return apply({0,bytes_,candidate,"应用源码"});
}
ProjectDocument ProjectDocument::validationSnapshot() const {
    ProjectDocument snapshot;
    snapshot.path_=path_;
    snapshot.bytes_=bytes_;
    snapshot.input_=input_;
    snapshot.revision_=revision_;
    return snapshot;
}
QVector<Diagnostic> ProjectDocument::validateText(quint64 expected,const QByteArray &candidate) const {
    auto copy=*this;
    return copy.replaceText(expected,candidate);
}
QVector<Diagnostic> ProjectDocument::repair(const QString &path,const QByteArray &original,const QByteArray &candidate){
    ProjectDocument fresh;
    fresh.path_=path;
    fresh.saved_=original;
    fresh.revision_=revision_;
    auto errors=fresh.accept(candidate,path);
    if(!errors.isEmpty())return errors;
    if(fresh.changedOnDisk())return fileError(path,"磁盘文件已变化，请复制修复内容后重新打开");
    *this=std::move(fresh);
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
        session_=std::make_shared<const int>(0);
        edits_.clear();
        cursor_=0;
    }
    return errors;
}
namespace {
QByteArray renderRecord(const Record &record){
    QStringList parts;
    for(const auto &key:sectionArguments().value(record.at.section)){
        QString value=record.fields.value(key).value;
        if(value.isEmpty() || value.contains('#') || value.contains(' ') || value.contains('\t') || value.contains('\n'))
            throw std::invalid_argument("位置参数无效");
        parts.append(value);
    }
    for(auto [key,field]:record.fields.asKeyValueRange()){
        if(key.startsWith('@'))continue;
        if(!field.quoted && (field.value.contains(' ') || field.value.contains('\t') ||
            field.value.contains('#') || field.value.contains('\n') || field.value.contains('"')))
            throw std::invalid_argument("此值须使用引号");
        parts.append(key+"="+(field.quoted?quote(field.value):field.value));
    }
    return parts.join(' ').toUtf8();
}
void patchFields(QString &line,const Record *row,const Record *after,int end,int offset=0){
    QMap<int,QPair<int,QString>> edits;
    QString extra;
    for(auto [k,f]:after->fields.asKeyValueRange()){
        auto value=f.quoted?quote(f.value):f.value;
        if(!row->fields.contains(k))extra+=" "+k+"="+value;
        else{
            const auto old=row->fields.value(k);
            if(old.value!=f.value || old.quoted!=f.quoted)
                edits[old.at.column-1]={old.at.length,value};
        }
    }
    for(auto [k,f]:row->fields.asKeyValueRange())if(!after->fields.contains(k)){
        int prefix=int(k.size())+1;
        edits[f.at.column-1-prefix]={prefix+f.at.length,{}};
    }
    line.insert(end,extra);
    for(auto it=edits.end();it!=edits.begin();){
        --it;
        line.replace(it.key()-offset,it->first,it->second);
    }
}
QPair<qsizetype,qsizetype> bounds(const QByteArray &data,const Record &row){
    qsizetype offset=data.startsWith("\xef\xbb\xbf")?3:0;
    for(int i=1;i<row.at.line;++i)offset=data.indexOf('\n',offset)+1;
    auto end=data.indexOf('\n',offset);
    auto line=QString::fromUtf8(data.mid(offset,end<0?-1:end-offset));
    int last=row.at.column;
    for(const auto &field:row.fields)last=std::max(last,field.at.column+field.at.length);
    return {offset+line.left(row.at.column-1).toUtf8().size(),line.mid(row.at.column-1,last-row.at.column).toUtf8().size()};
}
}

namespace {
QStringList identity(const Record &row){
    QStringList key{row.at.section};
    for(const auto &k:sectionArguments().value(row.at.section))key<<row.fields.value(k).value;
    if(row.at.section=="TRADES")key<<row.fields.value("name").value;
    if(row.at.section=="PROJECT" || row.at.section=="CALENDAR")key<<row.fields.keys();
    if(row.at.section.startsWith("SPACE_") || row.at.section=="DELIVERIES" ||
       row.at.section=="MATERIAL_DEMANDS" || row.at.section=="ACTUAL_WORK" || row.at.section=="ACTUAL_OCCUPANCY" ||
       row.at.section=="ACTUAL_CONSUMPTION")
        for(auto [k,f]:row.fields.asKeyValueRange())key<<k<<f.value;
    return key;
}
}
int ProjectDocument::nextId(const QString &section) const {
    QSet<int> used;
    for(const auto &r:syntax_){
        if(r.at.section!=section && !((section=="TASKS" || section=="EVENTS") &&
           (r.at.section=="TASKS" || r.at.section=="EVENTS")))continue;
        auto id=r.fields.value("@id").value;
        while(!id.isEmpty() && id.front().isLetter())id.remove(0,1);
        used.insert(id.toInt());
    }
    int id=1;
    while(used.contains(id))++id;
    return id;
}
QVector<Diagnostic> ProjectDocument::applyChanges(quint64 expected,const QVector<Change> &changes,QString operation){
    if(expected!=revision_ || !input_)return fileError(path_,"工程已改变，请重新打开编辑窗口");
    QMap<QStringList,const Record *> index;
    for(const auto &r:syntax_){
        auto k=identity(r);
        index[k]=index.contains(k)?nullptr:&r;
    }
    auto lines=bytes_.split('\n');
    const QByteArray nl=bytes_.contains("\r\n")?"\r\n":"\n";
    QByteArray tail;
    try{
        for(const auto &change:changes){
            const auto &after=change.after;
            if(after){
                if(!sectionArguments().contains(after->at.section))return fileError(path_,"未知分区");
                for(auto [k,f]:after->fields.asKeyValueRange())
                    if(f.value.contains('\r') || k.contains('\n') || k.contains('\r'))
                        return fileError(path_,"非法换行");
                renderRecord(*after);
            }
            if(!change.before){
                if(!after)return fileError(path_,"空操作");
                tail+='['+after->at.section.toLatin1()+']'+nl+renderRecord(*after)+nl;
                continue;
            }
            auto row=index.take(identity(*change.before));
            if(!row || (after && row->at.section!=after->at.section))
                return fileError(path_,"记录缺失、重复或不唯一");
            auto &bytes=lines[row->at.line-1];
            auto line=QString::fromUtf8(bytes);
            int end=row->at.column-1;
            for(const auto &f:row->fields)end=std::max(end,f.at.column-1+f.at.length);
            if(!after)line.remove(row->at.column-1,end-row->at.column+1);
            else{
                patchFields(line,row,&*after,end);
            }
            bytes=line.toUtf8();
        }
    }catch(const std::exception &e){return fileError(path_,QString::fromUtf8(e.what()));}
    auto candidate=lines.join('\n');
    candidate=insertSections(candidate,tail,nl);
    if(operation.isEmpty() && !changes.empty()){
        const auto &c=changes.first();
        auto section=c.after?c.after->at.section:c.before->at.section;
        QString verb=!c.before?"新增":!c.after?"删除":"修改";
        if(changes.size()>1)verb="批量编辑";
        operation=verb+(section=="RESOURCES"?QString("资源"):section=="DEPENDENCIES"?QString("依赖关系"):
                        section=="TASKS"?QString("任务"):section)+QString("（%1 条）").arg(changes.size());
    }
    return apply({0,bytes_,candidate,operation});
}
QVector<Diagnostic> ProjectDocument::changeTrade(quint64 expected,const QString &oldName,
                                                const QString &name,const QString &color,int order){
    QVector<Change> changes;
    Record trade;
    trade.at.section="TRADES";
    trade.fields={{"name",{{},name,true}},{"color",{{},color,true}},{"sort_order",{{},QString::number(order)}}};
    bool found=false;
    if(name.contains(',') || name=="[]")return fileError(path_,"工种名无法用于技能列表");
    for(const auto &r:syntax_){
        if(r.at.section=="TRADES"){
            auto key=r.fields.value("name").value;
            if(key==oldName){
                found=true;
                if(name.isEmpty())changes.append(Change{r,{}});
                else{
                    auto updated=trade;
                    if(!order && !r.fields.contains("sort_order"))updated.fields.remove("sort_order");
                    changes.append(Change{r,updated});
                }
            }else if(key==name)return fileError(path_,"工种重名");
        }
        if(oldName.isEmpty() || oldName==name)continue;
        auto next=r;
        static const QSet<QString> owners{"TASKS","EVENTS","PROCESSES","WORK_STEPS","ROUTES"};
        if(owners.contains(r.at.section) &&
           (r.fields.contains("trade")?r.fields.value("trade").value:QString("杂工"))==oldName)
            next.fields["trade"]={{},name,true};
        else if(r.at.section=="RESOURCES" && r.fields.contains("skills")){
            auto skills=r.fields.value("skills").value.split(',');
            if(!skills.contains(oldName))continue;
            skills[skills.indexOf(oldName)]=name;
            next.fields["skills"]={{},skills.join(','),true};
        }else continue;
        if(name.isEmpty())return fileError(path_,"工种仍在使用："+r.at.section+" "+r.at.entity);
        changes.append(Change{r,next});
    }
    if(oldName.isEmpty() && !name.isEmpty())changes.append(Change{{},trade});
    else if(!found)return fileError(path_,"工种不存在");
    return applyChanges(expected,changes);
}

QVector<Diagnostic> ProjectDocument::insertRecord(const Record &record){
    if(!sectionArguments().contains(record.at.section))return {{record.at,"PFL100","未知分区"}};
    try{return append(record.at.section,QString::fromUtf8(renderRecord(record)));}
    catch(const std::invalid_argument &e){return {{record.at,"PFL100",QString::fromUtf8(e.what())}};}
}
QVector<Diagnostic> ProjectDocument::updateRecord(int index,const Record &record){
    if(index<0 || index>=syntax_.size() || syntax_[index].at.section!=record.at.section)
        return {{record.at,"PFL300","记录不存在"}};
    return applyChanges(revision_,{{syntax_[index],record}});
}
QVector<Diagnostic> ProjectDocument::removeRecord(int index){
    if(index<0 || index>=syntax_.size())return fileError(path_,"记录不存在");
    auto [start,size]=bounds(bytes_,syntax_[index]);
    return apply({start,bytes_.mid(start,size),{},"删除 "+syntax_[index].at.section});
}
namespace {
QMap<int,QString> workfaceIds(const Input &input){
    QMap<int,QString> result;
    if(input.model.availableResources)for(const auto &r:*input.model.availableResources){
        if(r.enabled && (r.type==ResourceType::Workface || (r.type==ResourceType::Access && r.isWorkface)))
            result[r.id]=resourceId(r);
    }
    return result;
}
}
QVector<int> ProjectDocument::taskDescendants(int taskId) const {
    QVector<int> result;
    if(!input_ || !taskId)return result;
    QMultiMap<int,int> children;
    for(const auto &task:input_->model.tasks)
        if(task.parentId)children.insert(*task.parentId,task.id);
    result=children.values(taskId);
    for(qsizetype i=0;i<result.size();++i)result.append(children.values(result[i]));
    return result;
}

ProjectDocument::SummaryInfo ProjectDocument::summaryInfo(int id) const {
    SummaryInfo info;
    const auto children=taskDescendants(id);
    if(children.empty())return info;
    QSet<int> descendants(children.begin(),children.end()),parents;
    for(const auto &a:input_->model.tasks)if(a.parentId)parents.insert(*a.parentId);
    info.canDistribute=true;
    for(const auto &a:input_->model.tasks){
        if(!descendants.contains(a.id) || parents.contains(a.id) || a.type==ActivityType::Milestone)continue;
        info.leaves<<a.id;
        info.minutes+=a.durationMinutes;
        if(a.production.mode!=DurationMode::Fixed || a.execution.status!=ExecutionStatus::Unknown ||
           a.previousDates || a.previousCrewId || a.previousProductiveIntervals ||
           !a.methods.isEmpty() || a.previousMethod)info.canDistribute=false;
    }
    info.canDistribute &= !info.leaves.empty() && info.minutes<=INT_MAX;
    return info;
}
namespace {
QMap<QString,Field> taskFields(const Activity &a){
    QMap<QString,Field> fields;
    auto set=[&](const QString &key,const QString &value,bool quoted=false){
        fields[key]={{},value,quoted};
    };
    set("name",a.name,true);
    set("trade",a.trade,true);
    set("notes",a.notes,true);
    set("calendar",token(a.calendar));
    set("priority",QString::number(a.priority));
    if(a.parentId)set("parent","T"+QString::number(*a.parentId));
    if(a.processTemplateId)set("process",QString::number(*a.processTemplateId));
    if(a.earliestStart.isValid())set("earliest",timestamp(a.earliestStart));
    if(a.type==ActivityType::Milestone){
        set("status",token(a.eventStatus));
        if(a.eventTime.isValid())set("time",timestamp(a.eventTime));
    }else{
        set("type",token(a.type));
        set("duration",QString::number(a.durationMinutes)+"min");
        set("noisy",a.noisy?"true":"false");
        set("crew_required",a.crewRequired?"true":"false");
        set("independent_crew",a.independentCrew?"true":"false");
        set("spatial",token(a.spatialOccupancy));
        set("traffic_reduction",QString::number(a.trafficReduction,'g',17));
        const auto &production=a.production;
        if(production.mode!=DurationMode::Fixed){
            const bool quantity=usesProduction(production.mode);
            set("mode",modes.at(int(production.mode)));
            if(quantity){
                set("quantity",QString::number(production.quantity,'g',17));
                set("unit",production.unit,true);
                set("productivity",QString::number(production.unitsPerCrewHour,'g',17));
                set("efficiency",QString::number(production.efficiency,'g',17));
            }
        }
        if(a.crewOccupancy==OccupancyMode::FullActivitySpan)set("crew_occupancy","full");
    }
    return fields;
}
}

QVector<Diagnostic> ProjectDocument::editTask(const Activity &task,const QVector<int> &resources,
                                              bool syncTrade,bool splitTotal,bool syncProcess,RelatedPlan related,bool syncCrew,bool syncResources){
    if(!input_ || task.id<=0)return fileError(path_,"缺少有效任务编号");
    QMap<int,Activity> tasks;
    QMap<int,QString> resourceKeys;
    QSet<QString> workfaces;
    auto registerResource=[&](const Resource &resource){
        auto key=resourceId(resource);
        resourceKeys[resource.id]=key;
        if(resource.servesAsWorkface())workfaces.insert(key);
    };
    const auto &model=input_->model;
    if(model.availableResources)
        for(const auto &r:*model.availableResources)registerResource(r);
    for(const auto &a:model.tasks){
        tasks[a.id]=a;
        for(const auto &r:a.resources)registerResource(r);
    }
    const bool exists=tasks.contains(task.id);
    const auto before=tasks.value(task.id);
    if(!before.methods.isEmpty() && (syncProcess || task.processTemplateId!=before.processTemplateId ||
       task.workTemplateStepId!=before.workTemplateStepId || task.routeTemplateId!=before.routeTemplateId))
        return fileError(path_,"请先转为普通任务，再套用或切换模板");
    const auto oldKey=exists?activityId(before):QString();
    const auto newKey=activityId(task);
    const bool event=task.type==ActivityType::Milestone;
    const bool convert=exists && oldKey!=newKey;
    const auto descendants=taskDescendants(task.id);
    if(convert && !descendants.isEmpty())return fileError(path_,"汇总任务不能改为事件");
    if(event && !resources.isEmpty())return fileError(path_,"请先取消勾选占用资源，再将任务改为事件");
    auto fields=taskFields(task);
    const auto originalFields=exists?taskFields(before):QMap<QString,Field>{};
    if(exists && !convert && task.type!=before.type && usesProduction(before.production.mode) &&
       task.type!=ActivityType::Construction && task.type!=ActivityType::Logistics)
        return fileError(path_,"请先在工程记录中调整生产模式，再更改活动类型");
    auto changed=[&](const QString &key){
        return fields.contains(key)!=originalFields.contains(key) || fields.value(key).value!=originalFields.value(key).value;
    };
    const QSet<int> descendantIds(descendants.begin(),descendants.end());
    const auto summary=summaryInfo(task.id);
    const QSet<int> leavesToEdit(summary.leaves.begin(),summary.leaves.end());
    QMap<int,int> durations;
    if(splitTotal){
        if(!summary.canDistribute)return fileError(path_,"均分要求末级任务均为无实绩、无基线、无施工方式的固定工期活动");
        auto leaves=summary.leaves;
        if(task.durationMinutes<5*leaves.size())
            return fileError(path_,"每项下级执行任务的工期至少为五分钟");
        std::sort(leaves.begin(),leaves.end(),[&](int a,int b){
            return std::tie(tasks[a].sortOrder,a)<std::tie(tasks[b].sortOrder,b);
        });
        for(qsizetype i=0;i<leaves.size();++i)
            durations[leaves[i]]=task.durationMinutes/leaves.size()+(i<task.durationMinutes%leaves.size()?1:0);
    }
    QSet<QString> wanted;
    for(int id:resources){
        if(!resourceKeys.contains(id))return fileError(path_,"所选资源不存在");
        wanted.insert(resourceKeys[id]);
    }
    QSet<QString> existing;
    for(const auto &r:before.requirements)existing.insert(resourceKeys[r.resourceId]);
    for(const auto &r:before.resources)existing.insert(resourceKeys[r.id]);
    const auto addShared=syncResources?(wanted-existing)-workfaces:QSet<QString>{};
    const auto removeShared=syncResources?(existing-wanted)-workfaces:QSet<QString>{};
    QMap<QString,QSet<QString>> addBindings;
    if(!addShared.isEmpty())
        for(int id:summary.leaves)
            addBindings[activityId(tasks[id])]=addShared;
    const QByteArray newline=bytes_.contains("\r\n")?"\r\n":"\n";
    auto candidate=bytes_;
    QByteArray additional;
    auto appendRow=[&](const Record &row){
        additional+="["+row.at.section.toUtf8()+"]"+newline+renderRecord(row)+newline;
    };
    try{
        for(auto it=syntax_.crbegin();it!=syntax_.crend();++it){
            const auto &section=it->at.section;
            auto row=*it;
            QByteArray replacement;
            if((section=="TASKS" || section=="EVENTS") && it->at.entity==oldKey){
                if(convert){
                    for(const auto &key:originalFields.keys())row.fields.remove(key);
                    if(event)for(const QString &key:{"crew_required","crew_occupancy","mode","quantity","unit","productivity","efficiency"})
                        row.fields.remove(key);
                    for(auto [key,field]:fields.asKeyValueRange())row.fields[key]=field;
                    row.at.section=event?"EVENTS":"TASKS";
                    row.fields["@id"].value=newKey;
                    appendRow(row);
                }else{
                    auto keys=originalFields.keys();
                    for(const auto &key:fields.keys())if(!originalFields.contains(key))keys.append(key);
                    bool touched=false;
                    for(const auto &key:keys){
                        const bool replaceNaturalDuration=key=="duration" && before.calendar!=task.calendar &&
                            row.fields.value(key).value.endsWith('d') && !row.fields.value(key).value.endsWith("wd");
                        if((!changed(key) && !replaceNaturalDuration) || (key=="duration" && !descendants.isEmpty()))continue;
                        if(fields.contains(key))row.fields[key]=fields[key];
                        else row.fields.remove(key);
                        touched=true;
                    }
                    if(task.type!=before.type || (task.production.mode==DurationMode::QuantityDriven && before.production.mode!=task.production.mode)){
                        row.fields["crew_required"]=fields["crew_required"];
                        touched=true;
                    }
                    if(!touched)continue;
                    auto [offset,length]=bounds(bytes_,*it);
                    auto line=QString::fromUtf8(bytes_.mid(offset,length));
                    patchFields(line,&*it,&row,int(line.size()),it->at.column-1);
                    replacement=line.toUtf8();
                }
            }else if(section=="REQUIREMENTS"){
                const QString resource=row.fields.value("@resource").value;
                if(it->at.entity==oldKey){
                    if(wanted.remove(resource))continue;
                }else{
                    if(auto binding=addBindings.find(it->at.entity);binding!=addBindings.end())
                        binding->remove(resource);
                    if(!removeShared.contains(resource) || !leavesToEdit.contains(it->at.entity.mid(1).toInt()))
                        continue;
                }
            }else if(section=="TASKS" || section=="EVENTS"){
                const int id=it->at.entity.mid(section=="TASKS"?1:2).toInt();
                if(!descendantIds.contains(id))continue;
                bool touched=false;
                for(const QString &key:{"trade","crew_required","independent_crew"}){
                    if(key=="trade" && !syncTrade)continue;
                    if(key!="trade" && (!syncCrew || !leavesToEdit.contains(id)))continue;
                    if(fields.contains(key))row.fields[key]=fields[key];
                    else row.fields.remove(key);
                    touched=true;
                }
                if(durations.contains(id)){
                    row.fields["duration"].value=QString::number(durations[id])+"min";
                    touched=true;
                }
                if(!touched)continue;
                replacement=renderRecord(row);
            }else if(convert && (section=="DEPENDENCIES" || section=="PREVIOUS_PLAN" ||
                                section=="SPACE_EFFECTS" || section=="SPACE_CONDITIONS")){
                bool touched=false;
                for(const QString &key:{"@id","@to"})if(row.fields.value(key).value==oldKey){
                    row.fields[key].value=newKey;
                    touched=true;
                }
                if(!touched)continue;
                replacement=renderRecord(row);
            }else if(section=="PROCESSES" && syncProcess && task.processTemplateId &&
                     task.production.mode==DurationMode::QuantityDriven &&
                     it->at.entity==QString::number(*task.processTemplateId)){
                bool touched=false;
                auto sync=[&](const QString &key,const QString &v,bool quoted=false){
                    const auto current=row.fields.value(key);
                    if(current.value==v && current.quoted==quoted)return;
                    row.fields[key]={{},v,quoted};
                    touched=true;
                };
                sync("productivity",QString::number(task.production.unitsPerCrewHour,'g',17));
                sync("unit",task.production.unit,true);
                sync("efficiency",QString::number(task.production.efficiency,'g',17));
                if(!touched)continue;
                replacement=renderRecord(row);
            }else continue;
            auto [start,size]=bounds(bytes_,*it);
            candidate.replace(start,size,replacement);
        }
        if(!exists){
            Record row;
            row.at.section=event?"EVENTS":"TASKS";
            row.fields=fields;
            row.fields["@id"].value=newKey;
            appendRow(row);
        }
        addBindings[newKey]=wanted;
        QByteArray bindings;
        for(auto [id,selected]:addBindings.asKeyValueRange()){
            auto keys=selected.values();
            keys.sort();
            for(const auto &key:keys)bindings+=id.toUtf8()+" "+key.toUtf8()+newline;
        }
        if(!bindings.isEmpty())additional+="[REQUIREMENTS]"+newline+bindings;
        candidate=insertSections(candidate,additional,newline);
        if(related){
            // Re-index local patches without validating an incomplete execution history.
            auto scratch=*this;
            scratch.bytes_=candidate;
            auto errors=scanRecords(candidate,path_,scratch.syntax_);
            if(!errors.empty())return errors;
            auto changes=related(scratch.syntax_);
            if(!changes.empty()){
                errors=scratch.applyChanges(revision_,changes);
                if(!errors.empty())return errors;
                candidate=scratch.bytes_;
            }
        }
        return apply({0,bytes_,candidate,(exists?"编辑任务 ":"新增任务 ")+newKey});
    }catch(const std::invalid_argument &e){
        return fileError(path_,QString::fromUtf8(e.what()));
    }
}
Document ProjectDocument::subtreeRecords(int root) const {
    Document result;
    if(!input_)return result;
    auto children=taskDescendants(root);
    QSet<int> ids(children.begin(),children.end());
    ids.insert(root);
    QSet<QString> keys;
    for(const auto &a:input_->model.tasks)if(ids.contains(a.id))keys.insert(activityId(a));
    for(const auto &r:syntax_)if(keys.contains(r.at.entity) ||
        (r.at.section=="DEPENDENCIES" && keys.contains(r.fields.value("@to").value)))result.append(r);
    return result;
}
QVector<Diagnostic> ProjectDocument::moveTask(int id,std::optional<int> parent,std::optional<int> before){
    if(!input_ || parent==id || (parent && taskDescendants(id).contains(*parent)))
        return fileError(path_,"任务不能移到自身或后代下");
    QMap<int,Record> rows;
    for(const auto &r:syntax_)if(r.at.section=="TASKS" || r.at.section=="EVENTS")
        rows[r.at.entity.mid(r.at.section=="TASKS"?1:2).toInt()]=r;
    if(!rows.contains(id) || (parent && rows.value(*parent).at.section!="TASKS"))
        return fileError(path_,"父任务无效");
    QVector<QPair<int,int>> sorted;
    for(const auto &a:input_->model.tasks)if(a.parentId==parent && a.id!=id)
        sorted.append({a.sortOrder,a.id});
    std::sort(sorted.begin(),sorted.end());
    QVector<int> siblings;
    for(auto pair:sorted)siblings<<pair.second;
    if(before && !siblings.contains(*before))return fileError(path_,"插入位置无效");
    if(before)siblings.insert(siblings.indexOf(*before),id);else siblings<<id;
    QVector<Change> changes;
    int order=0;
    for(int sibling:siblings){
        auto r=rows[sibling];
        if(sibling==id){
            if(parent)r.fields["parent"].value="T"+QString::number(*parent);
            else r.fields.remove("parent");
        }
        r.fields["sort_order"].value=QString::number(++order);
        r.fields["manual_order"].value="true";
        changes.append(Change{rows[sibling],r});
    }
    return applyChanges(revision_,changes,"移动任务");
}
namespace {
struct SplitEdgeSpec {
    QString predecessor,successor;
    double lagDays=0;
    LagCalendar calendar=LagCalendar::CalendarDay;
    QString category="process",source="manual";
};
QString normalizedExplicitSource(QString source){
    if(source.isEmpty())return "manual";
    if(source=="process_template" || source=="work_template")return "manual";
    return source;
}
Record dependencyRecord(const SplitEdgeSpec &e){
    return dependencyEdgeRecord(e.predecessor,e.successor,e.lagDays,e.calendar,e.category,normalizedExplicitSource(e.source));
}
void normalizeDependencySource(Record &row){
    auto it=row.fields.find("source");
    if(it!=row.fields.end() && (it->value=="process_template" || it->value=="work_template")){
        it->value="manual";
        it->quoted=false;
    }
}
}
QVector<Diagnostic> ProjectDocument::split(int parent,const QMap<int,int> &minutes,SplitPolicy policy){
    return splitImpl(parent,minutes,policy,{},false);
}
QVector<Diagnostic> ProjectDocument::refine(int parent,const QVector<Part> &parts,bool serial){
    if(parts.size()<2)return fileError(path_,"请填写至少两个子任务");
    QMap<int,int> durations;
    for(int i=0;i<parts.size();++i){
        if(parts[i].name.trimmed().isEmpty() || parts[i].minutes<5)return fileError(path_,"每个子任务需填写名称和至少五分钟工期");
        durations[i]=parts[i].minutes;
    }
    return splitImpl(parent,durations,SplitPolicy::Whole,parts,serial);
}
QVector<Diagnostic> ProjectDocument::splitImpl(int parent,const QMap<int,int> &minutes,SplitPolicy policy,
                                               const QVector<Part> &parts,bool serial){
    const bool ordinary=!parts.empty();
    if(!input_ || minutes.empty())return fileError(path_,"请选择作业面");
    const QString task="T"+QString::number(parent);
    const auto &model=input_->model;
    QMap<int,Resource> resources;
    if(model.availableResources)for(const auto &r:*model.availableResources)resources[r.id]=r;
    for(const auto &a:model.tasks)for(const auto &r:a.resources)resources[r.id]=r;
    QSet<QString> workfaceKeys;
    for(const auto &r:resources)
        if(r.type==ResourceType::Workface || (r.type==ResourceType::Access && r.isWorkface))
            workfaceKeys.insert(resourceId(r));
    const auto faces=workfaceIds(*input_);
    const Activity *parentTask=nullptr;
    for(const auto &a:model.tasks)if(a.id==parent){parentTask=&a;break;}
    if(parentTask && !parentTask->methods.isEmpty())return fileError(path_,"请先将施工方式转为普通任务后再拆分");
    if(!parentTask || parentTask->type==ActivityType::Milestone)return fileError(path_,"只能拆分施工任务");
    if(ordinary){
        if(parentTask->type!=ActivityType::Construction || parentTask->production.mode!=DurationMode::Fixed)
            return fileError(path_,task+" 仅支持固定工期施工任务");
        for(const auto &r:syntax_){
            if(r.at.section=="TASKS" && r.fields.value("parent").value==task)return fileError(path_,task+" 已有子项");
            if(r.at.entity!=task || r.at.section=="DEPENDENCIES" || r.at.section=="TASKS")continue;
            if(r.at.section!="REQUIREMENTS" || r.fields.contains("release"))
                return fileError(path_,task+" 无法迁移 "+r.at.section+" "+r.fields.value("@resource").value+" "+r.fields.value("@material").value+" "+r.fields.value("release").value);
        }
        for(const auto &d:model.dependencies){
            if(d.predecessor!=parent && d.successor!=parent)continue;
            if(d.templateRelationId || d.workTemplateStepRelationId)
                return fileError(path_,task+" 请先在模板管理中处理 "+d.sourceType+" 规则 "+
                    QString::number(d.templateRelationId.value_or(d.workTemplateStepRelationId.value_or(0))));
        }
        for(const auto &[section,id]:QList<QPair<QString,std::optional<int>>>{
                {"PROCESSES",parentTask->processTemplateId},{"WORK_STEPS",parentTask->workTemplateStepId},
                {"instance",parentTask->templateInstanceId},{"ROUTES",parentTask->routeTemplateId}})
            if(id)return fileError(path_,task+" "+section+" "+QString::number(*id)+" 请先在模板管理中核对引用");
    }
    if(parentTask->processTemplateId || parentTask->workTemplateStepId || parentTask->templateInstanceId ||
       parentTask->routeTemplateId || parentTask->execution.status!=ExecutionStatus::Unknown ||
       parentTask->production.mode!=DurationMode::Fixed || parentTask->previousDates ||
       parentTask->previousCrewId || parentTask->previousProductiveIntervals)
        return fileError(path_,"已有实绩、基准、模板、路线或非固定工期的任务不能拆分");
    for(const auto &d:model.dependencies){
        if(d.predecessor!=parent && d.successor!=parent)continue;
        if(d.templateRelationId || d.workTemplateStepRelationId)
            return fileError(path_,"请先调整模板生成关系，再按作业面拆分");
    }
    QMap<int,int> existingFaces;
    QVector<int> existingChildren;
    int lastOrder=0;
    for(const auto &a:model.tasks){
        if(a.parentId!=parent)continue;
        if(a.type==ActivityType::Milestone)return fileError(path_,"已有子任务事件无法唯一匹配作业面");
        int face=0;
        for(const auto &q:a.requirements)if(faces.contains(q.resourceId)){
            if(face)return fileError(path_,"已有子任务对应多个作业面");
            face=q.resourceId;
        }
        if(!face || existingFaces.contains(face))return fileError(path_,"已有子任务无法唯一匹配作业面，请先补齐绑定");
        existingFaces[face]=a.id;
        existingChildren.append(a.id);
        lastOrder=std::max(lastOrder,a.sortOrder);
        if(a.processTemplateId || a.workTemplateStepId || a.templateInstanceId || a.routeTemplateId)
            return fileError(path_,"补建作业面前请先处理已有子任务的模板或路线引用");
    }
    if(!existingChildren.isEmpty())for(const auto &d:model.dependencies){
        if((d.templateRelationId || d.workTemplateStepRelationId) &&
           (existingChildren.contains(d.predecessor) || existingChildren.contains(d.successor)))
            return fileError(path_,"补建作业面前请先处理已有子任务的模板生成关系");
    }
    QMap<int,int> newFaces;
    for(auto [face,duration]:minutes.asKeyValueRange()){
        if(ordinary){newFaces[face]=duration;continue;}
        if(!faces.contains(face) || duration<5)return fileError(path_,"需要启用的作业面和至少五分钟工期");
        if(existingFaces.contains(face))continue;
        newFaces[face]=duration;
    }
    if(newFaces.isEmpty())return {};
    Record original;
    QVector<Record> sharedRequirements,dependencyRows;
    for(const auto &row:syntax_){
        if(row.at.section=="DEPENDENCIES"){
            if(row.at.entity==task || row.fields.value("@to").value==task)dependencyRows.append(row);
            continue;
        }
        if(row.at.entity!=task)continue;
        if(row.at.section=="TASKS")original=row;
        else if(row.at.section=="REQUIREMENTS"){
            const auto rid=row.fields.value("@resource").value;
            if(!ordinary && workfaceKeys.contains(rid))
                return fileError(path_,"任务已绑定作业面，无法确定拆分后的继承关系，请先解除该资源需求");
            sharedRequirements.append(row);
        }else return fileError(path_,"请先处理关联的现场或基准记录");
    }
    if(original.fields.isEmpty())return fileError(path_,"缺少可拆分任务");
    if(!existingChildren.isEmpty() && !dependencyRows.isEmpty())
        return fileError(path_,"汇总任务不应作为关系端点，请重新打开工程");
    QVector<Change> changes;
    if(ordinary){
        QSet<QString> assigned,required;
        for(const auto &part:parts)assigned.unite(part.resources);
        for(const auto &r:sharedRequirements){
            required.insert(r.fields.value("@resource").value);
            changes.append(Change{r,{}});
        }
        if(assigned!=required)return fileError(path_,task+" 请明确分配所有原资源 "+QStringList(required.values()).join(","));
        for(const auto &r:dependencyRows){
            const auto source=r.fields.value("source").value;
            if(source=="process_template" || source=="work_template" || source=="workface_flow" || source=="route_template")
                return fileError(path_,task+" 请先处理派生关系 "+source);
        }
    }
    qint64 next=input_->locations.isEmpty()?0:input_->locations.lastKey();
    QVector<QString> newChildKeys;
    QMap<int,QString> childKeyById;
    for(auto [face,duration]:newFaces.asKeyValueRange()){
        if(next>=INT_MAX || lastOrder>=INT_MAX)return fileError(path_,"编号或顺序超出范围");
        ++next;
        ++lastOrder;
        const int childId=int(next);
        const QString child="T"+QString::number(childId);
        newChildKeys.append(child);
        childKeyById[childId]=child;
        Record row=original;
        if(ordinary)row.fields["name"].value=parts[face].name.trimmed();
        row.at.section="TASKS";
        row.fields["@id"].value=child;
        row.fields["@id"].quoted=false;
        row.fields["parent"].value=task;
        row.fields["parent"].quoted=false;
        row.fields["duration"].value=QString::number(duration)+"min";
        row.fields["duration"].quoted=false;
        row.fields["sort_order"].value=QString::number(lastOrder);
        row.fields["sort_order"].quoted=false;
        changes.append(Change{{},row});
        Record requirement;
        requirement.at.section="REQUIREMENTS";
        requirement.at.entity=child;
        requirement.fields["@id"].value=child;
        requirement.fields["@resource"].value=faces.value(face);
        if(!ordinary)changes.append(Change{{},requirement});
        for(auto inherited:sharedRequirements){
            if(ordinary && !parts[face].resources.contains(inherited.fields.value("@resource").value))continue;
            inherited.at.entity=child;
            inherited.fields["@id"].value=child;
            changes.append(Change{{},inherited});
        }
    }
    if(existingChildren.isEmpty()){
        for(auto row:dependencyRows){
            const bool outgoing=row.at.entity==task;
            const bool incoming=row.fields.value("@to").value==task;
            if(outgoing==incoming)continue;
            bool firstTarget=true;
            for(const auto &child:newChildKeys){
                if(serial && child!=(outgoing?newChildKeys.last():newChildKeys.first()))continue;
                Record updated=row;
                normalizeDependencySource(updated);
                if(outgoing){
                    updated.at.entity=child;
                    updated.fields["@id"].value=child;
                }else updated.fields["@to"].value=child;
                if(firstTarget){
                    changes.append(Change{row,updated});
                    firstTarget=false;
                }else changes.append(Change{{},updated});
            }
        }
    }else if(policy!=SplitPolicy::AddOnly){
        QMap<int,QString> activityKeys;
        for(const auto &a:model.tasks)activityKeys[a.id]=activityId(a);
        struct EdgeAttributes {
            double lagDays=0;
            LagCalendar calendar=LagCalendar::CalendarDay;
            QString category,source;
            bool operator==(const EdgeAttributes &other)const{
                return lagDays==other.lagDays && calendar==other.calendar &&
                       category==other.category && source==other.source;
            }
        };
        struct ExternalGroup {
            int external=0;
            bool outgoing=false;
            QMap<int,EdgeAttributes> byChild;
        };
        QMap<QPair<int,int>,ExternalGroup> groups;
        for(int child:existingChildren){
            for(const auto &d:model.dependencies){
                if(d.predecessor!=child && d.successor!=child)continue;
                // Workface-flow links are matched per workface; they are not whole-task inheritance.
                if(d.sourceType=="workface_flow")continue;
                const bool outgoing=d.predecessor==child;
                const int external=outgoing?d.successor:d.predecessor;
                if(existingChildren.contains(external))continue;
                auto &group=groups[qMakePair(external,outgoing?1:0)];
                group.external=external;
                group.outgoing=outgoing;
                group.byChild[child]=EdgeAttributes{d.lagDays,d.calendar,d.category,
                    normalizedExplicitSource(d.sourceType)};
            }
        }
        if(!groups.isEmpty() && policy!=SplitPolicy::CopyCommon)
            return fileError(path_,"无法区分整体继承与手工关系，请明确选择复制共同关系或仅新增作业面");
        QVector<SplitEdgeSpec> inherited;
        for(const auto &group:groups){
            if(group.byChild.isEmpty())continue;
            if(group.byChild.size()!=existingChildren.size())continue; // local subset edge: never guess or propagate
            const auto first=group.byChild.first();
            bool uniform=true;
            for(const auto &attrs:group.byChild)if(!(attrs==first)){uniform=false;break;}
            if(!uniform){
                return fileError(path_,QString("已有子任务对关系 %1 %2 %3 设置了不同的间隔、日历或类别，无法判断整体继承；请统一该关系或明确选择仅新增作业面")
                    .arg(activityKeys.value(group.outgoing?existingChildren.first():group.external))
                    .arg(group.outgoing?"→":"←")
                    .arg(activityKeys.value(group.outgoing?group.external:existingChildren.first())));
            }
            for(const auto &newChild:newChildKeys){
                SplitEdgeSpec edge;
                edge.lagDays=first.lagDays;
                edge.calendar=first.calendar;
                edge.category=first.category;
                edge.source=first.source;
                const auto externalKey=activityKeys.value(group.external);
                if(group.outgoing){edge.predecessor=newChild;edge.successor=externalKey;}
                else{edge.predecessor=externalKey;edge.successor=newChild;}
                inherited.append(edge);
            }
        }
        for(const auto &edge:inherited)changes.append(Change{{},dependencyRecord(edge)});
    }
    if(serial)for(int i=1;i<newChildKeys.size();++i)
        changes.append(Change{{},dependencyRecord({newChildKeys[i-1],newChildKeys[i]})});
    return applyChanges(revision_,changes,"拆分任务 T"+QString::number(parent));
}
QVector<Diagnostic> ProjectDocument::flow(int from,int to,int lagDays){
    if(!input_ || from==to || lagDays<0)return fileError(path_,"请选择两个不同汇总任务和非负间隔");
    const auto faces=workfaceIds(*input_);
    QMap<QPair<int,int>,int> tasks;
    for(const auto &a:input_->model.tasks){
        if(a.parentId!=from && a.parentId!=to)continue;
        int count=0;
        for(const auto &q:a.requirements)if(faces.contains(q.resourceId)){
            auto key=qMakePair(*a.parentId,q.resourceId);
            if(++count>1 || tasks.contains(key))return fileError(path_,"作业面与子任务对应不唯一");
            tasks[key]=a.id;
        }
    }
    bool matched=false;
    QStringList links;
    for(int id:faces.keys()){
        int left=tasks.value({from,id}),right=tasks.value({to,id});
        if(!left || !right)continue;
        matched=true;
        bool duplicate=false;
        for(const auto &d:input_->model.dependencies)if(d.predecessor==left && d.successor==right){
            if(d.lagDays!=lagDays || d.calendar!=LagCalendar::CalendarDay)
                return fileError(path_,"已有关系间隔或日历冲突");
            duplicate=true;
        }
        if(!duplicate)links<<QString("T%1 -> T%2 source=workface_flow lag_days=%3").arg(left).arg(right).arg(lagDays);
    }
    if(!matched)return fileError(path_,"没有共同作业面");
    if(links.isEmpty())return {};
    return append("DEPENDENCIES",links.join(bytes_.contains("\r\n")?"\r\n":"\n"));
}
QVector<Diagnostic> ProjectDocument::instantiate(int templateId,bool route,const QString &name,
                                                    std::optional<int> parent,QDateTime earliest,bool singleTask){
    if(!input_ || name.trimmed().isEmpty())return fileError(path_,"需要实例名称");
    const auto &c=input_->catalog;
    const auto &model=input_->model;
    if(parent && std::none_of(model.tasks.cbegin(),model.tasks.cend(),[&](const Activity &a){return a.parentId==parent;}))
        return fileError(path_,"只能在已有汇总下创建实例，原施工任务必须保留");
    const qint64 root=input_->locations.empty()?1:qint64(input_->locations.lastKey())+1;
    auto id=[](qint64 value){return QString::number(value);};
    QStringList records;
    auto appendTask=[&](QString section,QString task){records<<"["+section+"]"<<task;};
    qint64 total=0;
    QString placement;
    if(parent)placement+=" parent=T"+QString::number(*parent);
    if(earliest.isValid())placement+=" earliest="+timestamp(earliest);
    qint64 next=root;
    if(!route){
        if(!c.processes.contains(templateId))return fileError(path_,"工序不存在");
        auto steps=c.steps.values();
        std::sort(steps.begin(),steps.end(),[](const auto &a,const auto &b){
            return std::tie(a.sortOrder,a.id)<std::tie(b.sortOrder,b.id);
        });
        auto origin=" process="+id(templateId)+" instance=T"+id(root);
        for(const auto &step:steps){
            if(singleTask || step.templateId!=templateId)continue;
            const bool event=step.type==ActivityType::Milestone;
            auto row=(event?"EV":"T")+id(++next)+" parent=T"+id(root)+origin+" step="+id(step.id)
                +" name="+quote(step.name)+" trade="+quote(step.defaultTrade)+" notes="+quote(step.notes)
                +" calendar="+token(step.calendar)+" sort_order="+id(step.sortOrder);
            if(event)row+=" status="+token(step.eventStatus);
            else {
                row+=" type="+token(step.type)+" duration="+id(step.durationMinutes)+"min noisy="+(step.noisy?"true":"false");
                total+=step.durationMinutes;
            }
            appendTask(event?"EVENTS":"TASKS",row);
        }
        if(next==root){
            total=480;
            origin=" process="+id(templateId);
        }
        appendTask("TASKS","T"+id(root)+" name="+quote(name)+placement+origin+" trade="+quote(c.processes[templateId].defaultTrade)
            +" duration="+id(total)+"min");
    }else{
        QMap<int,Resource> resources;
        if(model.availableResources)for(const auto &v:*model.availableResources)resources[v.id]=v;
        QMap<int,QDate> events;
        for(const auto &a:model.tasks)if(a.eventTime.isValid())events[a.id]=a.eventTime.date();
        const auto date=std::max(model.projectStart.date(),earliest.date());
        QSet<int> visited;
        QMap<int,RouteStep> steps;
        while(true){
            if(visited.contains(templateId) || !c.routes.contains(templateId))return fileError(path_,"路线无效或备用路线循环");
            visited.insert(templateId);
            steps.clear();
            for(const auto &step:c.routeSteps){
                if(step.routeId!=templateId)continue;
                auto resource=c.segments[step.segmentId].resourceId;
                const auto r=resources.value(resource);
                const auto activation=events.value(r.activationEventId.value_or(0));
                const auto closing=events.value(r.deactivationEventId.value_or(0));
                if(!resources.contains(resource) || !r.enabled || date<r.availableFrom ||
                   (r.availableUntil.isValid() && date>r.availableUntil) ||
                   (r.activationEventId && (!activation.isValid() || activation>date)) ||
                   (closing.isValid() && closing<=date)){
                    steps.clear();
                    break;
                }
                steps[step.sortOrder]=step;
            }
            if(!steps.empty())break;
            auto alternative=c.routes[templateId].alternativeRouteId;
            if(!alternative)return fileError(path_,"工程开始日无可用路线");
            templateId=*alternative;
        }
        if(routeGaps(c).contains(templateId))return fileError(path_,"所选路线不连通，请先修正路段顺序或方向");
        auto origin=" type=logistics route="+id(templateId)+" trade="+quote(c.routes[templateId].defaultTrade);
        for(const auto &step:steps){
            auto edge=c.segments[step.segmentId];
            ++next;
            total+=step.durationMinutes;
            appendTask("TASKS","T"+id(next)+" parent=T"+id(root)+" name="+quote(edge.name)+origin
                +" duration="+id(step.durationMinutes)+"min sort_order="+id(step.sortOrder));
            appendTask("REQUIREMENTS","T"+id(next)+" R"+id(edge.resourceId)+" demand="+QString::number(step.demand,'g',17));
            if(next>root+1)appendTask("DEPENDENCIES","T"+id(next-1)+" -> T"+id(next)+" category=logistics source=route_template");
        }
        appendTask("TASKS","T"+id(root)+" name="+quote(name)+placement+origin+" duration="+id(total)+"min");
    }
    const QString newline=bytes_.contains("\r\n")?"\r\n":"\n";
    return apply({0,bytes_,insertSections(bytes_,(records.join(newline)+newline).toUtf8(),newline.toUtf8()),"模板实例化 "+name});
}
QVector<Diagnostic> ProjectDocument::writeBaseline(const Input &baseline){
    auto candidate=bytes_;
    for(auto it=syntax_.crbegin();it!=syntax_.crend();++it)if(it->at.section=="PREVIOUS_PLAN"){
        auto [start,size]=bounds(bytes_,*it);
        candidate.remove(start,size);
    }
    auto canonical=encode(baseline);
    auto offset=canonical.indexOf("\n[PREVIOUS_PLAN]\n");
    if(offset>=0){
        auto suffix=canonical.mid(offset);
        if(bytes_.contains("\r\n"))suffix.replace("\n","\r\n");
        candidate=insertSections(candidate,suffix,bytes_.contains("\r\n")?"\r\n":"\n");
    }
    return apply({0,bytes_,candidate,"导入计划基准"});
}
QVector<Diagnostic> ProjectDocument::apply(Edit edit){
    if(edit.before==edit.after)return {};
    // Keep history proportional to the changed region for large documents.
    qsizetype prefix=0,end=0;
    auto common=std::min(edit.before.size(),edit.after.size());
    while(prefix<common && edit.before[prefix]==edit.after[prefix])++prefix;
    while(end<common-prefix && edit.before[edit.before.size()-end-1]==edit.after[edit.after.size()-end-1])++end;
    if(prefix || end){
        edit.offset+=prefix;
        edit.before=edit.before.mid(prefix,edit.before.size()-prefix-end);
        edit.after=edit.after.mid(prefix,edit.after.size()-prefix-end);
    }
    auto candidate=bytes_;
    candidate.replace(edit.offset,edit.before.size(),edit.after);
    auto errors=accept(std::move(candidate),path_,&edit);
    if(errors.isEmpty()){
        edits_.resize(cursor_);
        edits_.append(std::move(edit));
        redone_=reversed_=false;
        ++cursor_;
    }
    return errors;
}
QVector<Diagnostic> ProjectDocument::create(const QString &path){
    ProjectDocument fresh;
    auto errors=fresh.accept("[FORMAT]\nversion=1\n[PROJECT]\nstart="+QDate::currentDate().toString(Qt::ISODate).toLatin1()+"T08:00\n",path);
    if(!errors.empty())return errors;
    errors=fresh.saveAs(path);
    if(!errors.empty())return errors;
    return open(path);
}
QVector<Diagnostic> ProjectDocument::append(const QString &section,const QString &record){
    const QByteArray newline=bytes_.contains("\r\n")?"\r\n":"\n";
    auto addition='['+section.toLatin1()+']'+newline+record.toUtf8()+newline;
    QString name=section=="TASKS"?"新增任务":section=="RESOURCES"?"新增资源":section=="DEPENDENCIES"?"新增依赖关系":"新增 "+section;
    return apply({0,bytes_,insertSections(bytes_,addition,newline),name});
}
QVector<Diagnostic> ProjectDocument::chainTasks(quint64 expected,const QVector<int> &ordered){
    if(!input_ || revision_!=expected)return fileError(path_,"工程已更改，请重新选择任务");
    QMap<int,QString> keys;
    for(const auto &task:input_->model.tasks)keys[task.id]=activityId(task);
    for(const auto &task:input_->model.tasks)if(task.parentId)keys.remove(*task.parentId);
    QMap<int,QSet<int>> graph;
    for(const auto &edge:input_->model.dependencies)graph[edge.predecessor].insert(edge.successor);
    QVector<Change> changes;
    for(int i=1;i<ordered.size();++i){
        const int from=ordered[i-1],to=ordered[i];
        if(!keys.contains(from) || !keys.contains(to))return fileError(path_,"请选择末级任务");
        if(graph.value(from).contains(to))continue;
        // Include inherited edges and earlier additions in this preview.
        QVector<int> pending{to};
        QMap<int,int> previous{{to,0}};
        while(!pending.empty()){
            const int node=pending.takeLast();
            if(node==from){
                QStringList cycle{keys[to]};
                for(int id=from;id;id=previous.value(id))cycle.prepend(keys[id]);
                return fileError(path_,"FS 关系循环："+cycle.join(" → "));
            }
            for(int next:graph.value(node))if(!previous.contains(next)){
                previous[next]=node;
                pending.append(next);
            }
        }
        graph[from].insert(to);
        Record r;
        r.at.section="DEPENDENCIES";
        r.fields["@id"].value=keys[from];
        r.fields["@arrow"].value="->";
        r.fields["@to"].value=keys[to];
        r.fields["source"].value="manual";
        changes.append(Change{{},r});
    }
    if(changes.empty())return {};
    return applyChanges(expected,changes,"按顺序串联");
}
QVector<Diagnostic> ProjectDocument::addTask(int id,const QString &name){
    Activity task;
    task.setCrewPolicy(Activity::CrewPolicy::None);
    const auto fields=taskFields(task);
    return append("TASKS","T"+QString::number(id)+" name="+quote(name)
                  +" crew_required="+fields["crew_required"].value+" independent_crew="+fields["independent_crew"].value);
}
QVector<Diagnostic> ProjectDocument::addEquipment(int id,const QString &name){
    return append("RESOURCES","E"+QString::number(id)+" type=equipment name="+quote(name));
}
bool ProjectDocument::commitPreview(ProjectDocument &&candidate){
    if(session_!=candidate.session_ || revision_+1!=candidate.revision_ ||
       saved_!=candidate.saved_ || candidate.previousBytes()!=bytes_)return false;
    *this=std::move(candidate);
    return true;
}
ProjectDocument ProjectDocument::candidate() const {
    auto draft=*this;
    draft.base_=Base{session_,revision_,bytes_};
    return draft;
}
QVector<Diagnostic> ProjectDocument::commitCandidate(quint64 expected,const ProjectDocument &candidate,const QString &operation){
    if(expected!=revision_ || !input_)return fileError(path_,"工程已改变，请重新打开编辑窗口");
    if(!candidate.base_ || candidate.base_->session!=session_ ||
       candidate.base_->revision!=revision_ || candidate.base_->bytes!=bytes_)
        return fileError(path_,"候选工程基准已变化，暂存修改冲突，请重新打开任务");
    if(candidate.session_!=session_)return fileError(path_,"候选工程不属于当前会话");
    return apply({0,bytes_,candidate.bytes_,operation.isEmpty()?QStringLiteral("编辑任务"):operation});
}
QString ProjectDocument::lastOperation() const {
    auto i=reversed_?cursor_:cursor_-1;
    if(i<0 || i>=edits_.size())return {};
    return QString(reversed_?"撤销 · ":redone_?"重做 · ":"提交 · ")+edits_[i].name;
}
QString ProjectDocument::changeSummary() const {
    auto old=previousBytes();
    if(!old)return {};
    auto plain=[&]{return QString("文本 %1 → %2 字节").arg(old->size()).arg(bytes_.size());};
    if(syntax_.size()>20000 || old->size()+bytes_.size()>4*1024*1024)return plain();
    Document before;
    if(!parse(*old,path_,&before).input)return plain();
    QMap<QStringList,const Record *> seen;
    for(const auto &r:std::as_const(before)){
        auto key=identity(r);
        if(seen.contains(key))return plain();
        seen[key]=&r;
    }
    int added=0,changed=0;
    QSet<QStringList> unique;
    for(const auto &r:syntax_){
        auto key=identity(r);
        if(unique.contains(key))return plain();
        unique.insert(key);
        auto prev=seen.take(key);
        if(!prev){++added;continue;}
        bool differs=prev->fields.keys()!=r.fields.keys();
        for(auto [k,v]:r.fields.asKeyValueRange())if(prev->fields.value(k).value!=v.value)differs=true;
        if(differs)++changed;
    }
    return QString("记录新增 %1，删除 %2，修改 %3").arg(added).arg(seen.size()).arg(changed);
}
std::optional<QByteArray> ProjectDocument::previousBytes() const {
    auto index=reversed_?cursor_:cursor_-1;
    if(index<0 || index>=edits_.size())return {};
    const auto &edit=edits_[index];
    auto result=bytes_;
    result.replace(edit.offset,(reversed_?edit.before:edit.after).size(),reversed_?edit.after:edit.before);
    return result;
}
bool ProjectDocument::replay(const Edit &edit,bool forward){
    auto candidate=bytes_;
    candidate.replace(edit.offset,(forward?edit.before:edit.after).size(),forward?edit.after:edit.before);
    return accept(std::move(candidate),path_).isEmpty();
}
bool ProjectDocument::undo(){
    if(!cursor_ || !replay(edits_[cursor_-1],false))return false;
    redone_=false;
    reversed_=true;
    --cursor_;
    return true;
}
bool ProjectDocument::redo(){
    if(cursor_==edits_.size() || !replay(edits_[cursor_],true))return false;
    redone_=true;
    reversed_=false;
    ++cursor_;
    return true;
}
bool ProjectDocument::changedOnDisk() const {
    QFile file(path_);
    return !file.open(QIODevice::ReadOnly) || file.read(maxBytes+1)!=saved_ || file.error()!=QFile::NoError;
}
QVector<Diagnostic> ProjectDocument::saveAs(const QString &path){
    if(!input_)return fileError(path,"无有效工程");
    auto errors=writeNewFile(path,bytes_);
    if(!errors.empty())return errors;
    path_=QFileInfo(path).canonicalFilePath();
    session_=std::make_shared<const int>(0);
    saved_=bytes_;
    return {};
}
QVector<Diagnostic> ProjectDocument::writeNewFile(const QString &path,const QByteArray &bytes){
    QTemporaryFile file(path+".XXXXXX");
    if(!file.open() || file.write(bytes)!=bytes.size() || !file.flush())return fileError(path,file.errorString());
    file.close();
    std::error_code error;
    std::filesystem::create_hard_link(QFileInfo(file.fileName()).filesystemFilePath(),QFileInfo(path).filesystemFilePath(),error);
    if(error)return fileError(path,"无法创建工程，请选择支持硬链接的新文件路径");
    return {};
}
QVector<Diagnostic> ProjectDocument::save(){
    if(!input_)return fileError(path_,"无有效工程");
    QLockFile lock(path_+".lock");
    if(!lock.tryLock())return fileError(path_,"工程正在保存，请稍后重试");
    // Windows readers can briefly deny replacement. Keep the project lock,
    // recheck the saved bytes on every attempt and never truncate in place.
    auto retryAccess=[](int attempt){
#ifdef Q_OS_WIN
        if(attempt<6){
            QThread::msleep(5u<<attempt);
            return true;
        }
#else
        Q_UNUSED(attempt);
#endif
        return false;
    };
    for(int attempt=0;;++attempt){
        QFile existing(path_);
        if(!existing.open(QIODevice::ReadOnly)){
            if(retryAccess(attempt))continue;
            return fileError(path_,"读取工程失败："+existing.errorString());
        }
        const auto baseIdentity=identityOfFile(existing);
        const auto disk=existing.read(maxBytes+1);
        if(existing.error()!=QFile::NoError){existing.close();return fileError(path_,existing.errorString());}
        if(disk!=saved_){existing.close();return fileError(path_,"文件已被外部修改，请重新加载");}
        existing.close();
        if(!dirty())return {};
        QSaveFile file(path_);
        file.setDirectWriteFallback(false);
        if(!file.open(QIODevice::WriteOnly) || file.write(bytes_)!=bytes_.size())
            return fileError(path_,"写入临时文件失败："+file.errorString());
#ifndef Q_OS_WIN
        // Keep the old inode readable across the final window so a detected
        // in-place external write can be captured as a separate version. This
        // handle is supplementary evidence, never proof that the path is
        // unchanged; the path itself is rechecked below.
        QFile guard(path_);
        const bool guarded=guard.open(QIODevice::ReadOnly);
        const auto guardIdentity=guarded?identityOfFile(guard):FileIdentity{};
        if(guarded && baseIdentity.valid && guardIdentity.valid && !(guardIdentity==baseIdentity)){
            guard.close();
            return fileError(path_,"保存前目标文件已被外部替换（文件身份已变化），请重新加载或另存本地修改");
        }
#else
        const bool guarded=false;
#endif
        if(changedOnDisk()){
#ifndef Q_OS_WIN
            if(guarded)guard.close();
#endif
            return fileError(path_,"写入期间检测到外部修改，请重新加载或另存本地修改");
        }
        if(saveRaceHook)saveRaceHook();
        // Final path content and identity verification as close to commit as practical.
        const auto verified=verifyTargetFile(path_,saved_,baseIdentity);
        if(!verified.ok){
#ifndef Q_OS_WIN
            if(guarded)guard.close();
#endif
            return fileError(path_,verified.message);
        }
        if(saveCommitHook)saveCommitHook();
        if(file.commit()){
#ifndef Q_OS_WIN
            if(guarded){
                auto external=guard.read(maxBytes+1);
                const bool readOk=guard.error()==QFileDevice::NoError;
                guard.close();
                if(!readOk){
                    return fileError(path_,"保存期间无法读取旧文件状态，无法确认外部修改；磁盘上为本次保存内容，本地修改仍保留在窗口中，请检查后另存");
                }
                if(external!=saved_){
                    // Never blindly restore over the project path: a third
                    // version may already be there. Keep the captured external
                    // bytes as an independent non-overwriting side copy.
                    if(saveRecoveryHook)saveRecoveryHook();
                    if(external.size()>maxBytes){
                        return fileError(path_,"保存期间检测到外部修改，但外部版本超过可保留大小上限；磁盘路径可能已变化，本地修改仍保留在窗口中，请立即另存");
                    }
                    QString where,recoveryError;
                    if(!createRecoveryCopy(external,path_,where,recoveryError)){
                        return fileError(path_,"保存期间检测到外部修改，但恢复副本写入失败："+recoveryError+"；磁盘路径可能已变化，本地修改仍保留在窗口中，请立即另存");
                    }
                    return fileError(path_,QString("保存期间检测到外部修改；外部版本已保留为独立副本：%1；本地修改仍保留在窗口中，可另存或重新加载").arg(where));
                }
            }
#endif
            // On Windows the old inode guard is not kept across rename; the
            // final content/identity scan bounds detection and the remaining
            // commit-window race is documented as a platform residual risk.
            break;
        }
#ifndef Q_OS_WIN
        if(guarded)guard.close();
#endif
        if((file.error()!=QFileDevice::RenameError && file.error()!=QFileDevice::PermissionsError) ||
           !retryAccess(attempt))return fileError(path_,"原子替换失败："+file.errorString());
    }
    saved_=bytes_;
    return {};
}
}
