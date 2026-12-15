#include "planforge/text/project_document.h"
#include "common.h"
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QLockFile>
#include <QTemporaryFile>
#include <filesystem>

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
QVector<Diagnostic> ProjectDocument::insertRecord(const Record &record){
    if(!sectionArguments().contains(record.at.section))return {{record.at,"PFL100","未知分区"}};
    try{return append(record.at.section,QString::fromUtf8(renderRecord(record)));}
    catch(const std::invalid_argument &e){return {{record.at,"PFL100",QString::fromUtf8(e.what())}};}
}
QVector<Diagnostic> ProjectDocument::updateRecord(int index,const Record &record){
    if(index<0 || index>=syntax_.size() || syntax_[index].at.section!=record.at.section)
        return {{record.at,"PFL300","记录不存在"}};
    auto [start,size]=bounds(bytes_,syntax_[index]);
    try{return apply({start,bytes_.mid(start,size),renderRecord(record)});}
    catch(const std::invalid_argument &e){return {{record.at,"PFL100",QString::fromUtf8(e.what())}};}
}
QVector<Diagnostic> ProjectDocument::removeRecord(int index){
    if(index<0 || index>=syntax_.size())return fileError(path_,"记录不存在");
    auto [start,size]=bounds(bytes_,syntax_[index]);
    return apply({start,bytes_.mid(start,size),{}});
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
QVector<Diagnostic> ProjectDocument::split(int parent,const QMap<int,int> &minutes){
    if(!input_ || minutes.empty())return fileError(path_,"请选择作业面");
    const QString task="T"+QString::number(parent);
    const auto faces=workfaceIds(*input_);
    const auto &model=input_->model;
    for(const auto &a:model.tasks){
        if(a.parentId==parent)return fileError(path_,"请选择末级任务");
        if(a.id==parent && (a.templateInstanceId || a.routeTemplateId || a.execution.status!=ExecutionStatus::Unknown ||
           a.production.mode!=DurationMode::Fixed || a.previousDates || a.previousCrewId || a.previousProductiveIntervals))
            return fileError(path_,"已有实绩、基准、模板或非固定工期的任务不能拆分");
    }
    for(const auto &d:model.dependencies)
        if((d.predecessor==parent || d.successor==parent) && d.sourceType!="manual")
            return fileError(path_,"请先调整生成关系");
    Record original;
    Document shared,links;
    for(const auto &row:std::as_const(syntax_)){
        if(row.at.section=="DEPENDENCIES" && (row.at.entity==task || row.fields["@to"].value==task))
            links.append(row);
        if(row.at.entity!=task)continue;
        if(row.at.section=="TASKS")original=row;
        else if(row.at.section=="REQUIREMENTS"){
            auto rid=row.fields["@resource"].value;
            if(!faces.values().contains(rid))shared.append(row);
        }else if(row.at.section!="DEPENDENCIES")return {{row.at,"PFL500","请先处理关联的现场或基准记录"}};
    }
    if(original.fields.empty())return fileError(path_,"缺少可拆分任务");
    const QString newline=bytes_.contains("\r\n")?"\r\n":"\n";
    auto candidate=bytes_;
    qint64 next=input_->locations.lastKey();
    QString first,last;
    QStringList extra;
    for(auto [face,duration]:minutes.asKeyValueRange()){
        if(!faces.contains(face) || duration<5)return fileError(path_,"需要启用的作业面和至少五分钟工期");
        last="T"+QString::number(++next);
        if(first.isEmpty())first=last;
        auto child=original;
        child.fields["@id"].value=last;
        child.fields["parent"].value=task;
        child.fields["duration"].value=QString::number(duration)+"min";
        child.fields["sort_order"].value=QString::number(next-input_->locations.lastKey());
        extra<<"[TASKS]"<<QString::fromUtf8(renderRecord(child))<<"[REQUIREMENTS]"<<last+" "+faces[face];
        for(auto binding:shared){
            binding.fields["@id"].value=last;
            extra<<QString::fromUtf8(renderRecord(binding));
        }
    }
    for(auto it=links.crbegin();it!=links.crend();++it){
        auto [start,size]=bounds(bytes_,*it);
        auto link=*it;
        if(link.at.entity==task)link.fields["@id"].value=last;
        else link.fields["@to"].value=first;
        candidate.replace(start,size,renderRecord(link));
    }
    candidate+=(newline+extra.join(newline)+newline).toUtf8();
    return apply({0,bytes_,candidate});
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
    QStringList links;
    for(int id:faces.keys()){
        int left=tasks.value({from,id}),right=tasks.value({to,id});
        if(left && right)links<<QString("T%1 -> T%2 source=workface_flow lag_days=%3").arg(left).arg(right).arg(lagDays);
    }
    if(links.isEmpty())return fileError(path_,"没有共同作业面");
    return append("DEPENDENCIES",links.join(bytes_.contains("\r\n")?"\r\n":"\n"));
}
QVector<Diagnostic> ProjectDocument::instantiate(int templateId,bool route,const QString &name){
    if(!input_ || name.trimmed().isEmpty())return fileError(path_,"需要实例名称");
    const auto &c=input_->catalog;
    const auto &model=input_->model;
    const qint64 root=input_->locations.empty()?1:qint64(input_->locations.lastKey())+1;
    auto id=[](qint64 value){return QString::number(value);};
    QStringList records;
    auto appendTask=[&](QString section,QString task){records<<"["+section+"]"<<task;};
    qint64 total=0;
    qint64 next=root;
    if(!route){
        if(!c.processes.contains(templateId))return fileError(path_,"工序不存在");
        auto steps=c.steps.values();
        std::sort(steps.begin(),steps.end(),[](const auto &a,const auto &b){
            return std::tie(a.sortOrder,a.id)<std::tie(b.sortOrder,b.id);
        });
        auto origin=" process="+id(templateId)+" instance=T"+id(root);
        for(const auto &step:steps){
            if(step.templateId!=templateId)continue;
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
        if(next==root)return fileError(path_,"模板没有步骤");
        appendTask("TASKS","T"+id(root)+" name="+quote(name)+origin+" trade="+quote(c.processes[templateId].defaultTrade)
            +" duration="+id(total)+"min");
    }else{
        QMap<int,Resource> resources;
        if(model.availableResources)for(const auto &v:*model.availableResources)resources[v.id]=v;
        QMap<int,QDate> events;
        for(const auto &a:model.tasks)if(a.eventTime.isValid())events[a.id]=a.eventTime.date();
        const auto date=model.projectStart.date();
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
        appendTask("TASKS","T"+id(root)+" name="+quote(name)+origin+" duration="+id(total)+"min");
    }
    const QString newline=bytes_.contains("\r\n")?"\r\n":"\n";
    return apply({bytes_.size(),{},(newline+records.join(newline)+newline).toUtf8()});
}
QVector<Diagnostic> ProjectDocument::approve(const ScheduleResult &result){
    if(!input_ || !result.publishable() || result.stale || result.legacy || result.inputDigest!=fingerprint(*input_))
        return fileError(path_,"没有可批准的当前结果");
    if(result.dates.isEmpty())return fileError(path_,"没有可批准的日期");
    auto baseline=*input_;
    for(auto &a:baseline.model.tasks){
        a.previousDates.reset();
        a.previousCrewId.reset();
        a.previousProductiveIntervals.reset();
        if(result.dates.contains(a.id))a.previousDates=result.dates[a.id];
        if(result.crewAssignments.contains(a.id))a.previousCrewId=result.crewAssignments[a.id];
        if(result.productiveIntervals.contains(a.id))a.previousProductiveIntervals=result.productiveIntervals[a.id];
    }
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
        candidate+=suffix;
    }
    return apply({0,bytes_,candidate});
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
    ProjectDocument fresh;
    auto errors=fresh.accept("[FORMAT]\nversion=1\n[PROJECT]\nstart="+QDate::currentDate().toString(Qt::ISODate).toLatin1()+"T08:00\n",path);
    if(!errors.empty())return errors;
    errors=fresh.saveAs(path);
    if(!errors.empty())return errors;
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
bool ProjectDocument::changedOnDisk() const {
    QFile file(path_);
    return !file.open(QIODevice::ReadOnly) || file.read(maxBytes+1)!=saved_ || file.error()!=QFile::NoError;
}
QVector<Diagnostic> ProjectDocument::saveAs(const QString &path){
    if(!input_)return fileError(path,"无有效工程");
    QTemporaryFile file(path+".XXXXXX");
    if(!file.open() || file.write(bytes_)!=bytes_.size() || !file.flush())return fileError(path,file.errorString());
    file.close();
    std::error_code error;
    std::filesystem::create_hard_link(QFileInfo(file.fileName()).filesystemFilePath(),QFileInfo(path).filesystemFilePath(),error);
    if(error)return fileError(path,"无法创建工程，请选择支持硬链接的新文件路径");
    path_=QFileInfo(path).canonicalFilePath();
    saved_=bytes_;
    return {};
}
QVector<Diagnostic> ProjectDocument::save(){
    if(!input_)return fileError(path_,"无有效工程");
    QLockFile lock(path_+".lock");
    if(!lock.tryLock())return fileError(path_,"工程正在保存，请稍后重试");
    QFile existing(path_);
    if(!existing.open(QIODevice::ReadOnly))return fileError(path_,existing.errorString());
    const auto disk=existing.read(maxBytes+1);
    if(existing.error()!=QFile::NoError)return fileError(path_,existing.errorString());
    if(disk!=saved_)return fileError(path_,"文件已被外部修改，请重新加载");
    existing.close();
    if(!dirty())return {};
    QSaveFile file(path_);
    file.setDirectWriteFallback(false);
    if(!file.open(QIODevice::WriteOnly) || file.write(bytes_)!=bytes_.size())
        return fileError(path_,file.errorString());
    if(changedOnDisk())return fileError(path_,"写入期间磁盘文件已更改");
    if(!file.commit())
        return fileError(path_,file.errorString());
    saved_=bytes_;
    return {};
}
}
