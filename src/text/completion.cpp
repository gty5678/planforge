#include "common.h"
#include <QRegularExpression>
namespace pf::text {
namespace {
void conditions(QMap<QString,QString> &fields,QString section,const QMap<QString,QString> &seen){
    for(auto key:fields.keys()){
        auto rule=fieldCondition(section,key);
        if(!rule.key.isEmpty() && (!seen.contains(rule.key) ||
           (!rule.values.empty() && !rule.values.contains(seen.value(rule.key)))))fields.remove(key);
    }
    if(section=="TASKS"){
        auto job=seen.value("type","work");
        bool shared=seen.value("crew_required",(job=="work" || job=="logistics")?"true":"false")=="true" &&
            seen.value("independent_crew")!="true";
        if(!shared)fields["mode"]="fixed/physical/estimate";
    }
    if(section=="TASKS" && seen.value("mode")!="estimate" && !fields["mode"].contains("quantity")){
        fields.remove("quantity");fields.remove("productivity");
        fields.remove("unit");fields.remove("efficiency");
    }
    if(section=="DELIVERIES" && seen.value("status")=="expected"){
        if(seen.contains("time"))fields.remove("source");
        if(seen.contains("source"))fields.remove("time");
    }
    if(section.startsWith("SPACE_"))for(auto flag:flags)if(seen.contains(flag)){
        for(auto other:flags)if(other!=flag)fields.remove(other);
    }
}
}
Completion completions(const Document &rows,QString section,QString line,int cursor,int number){
    Completion out;
    if(cursor<0 || cursor>line.size())return out;
    out.start=out.end=cursor;
    QString key,self;
    QMap<QString,QString> seen;

    // Scan complete tokens on both sides so the suffix and duplicate keys survive.
    static const QRegularExpression words(R"pfl(#[^\n]*|(?:[a-z][a-z_0-9]*=)(?:"(?:\\.|[^"\\])*"?|[^\s"#]*)|[^\s#]+)pfl");
    auto it=words.globalMatch(line);
    int position=0;
    bool keepValue=false;
    while(it.hasNext()){
        auto match=it.next();
        int start=match.capturedStart(),end=match.capturedEnd();
        auto token=match.captured();
        if(token.startsWith('#')){if(cursor>start)return {};break;}
        int eq=token.indexOf('=');
        if(eq<0){
            if(self.isEmpty())self=token;
            if(end<cursor)++position;
        }else seen[token.left(eq)]=token.mid(eq+1);
        if(start<=cursor && cursor<=end){
            out.start=start;out.end=end;
            if(eq>=0 && cursor>start+eq){
                if(token.mid(eq+1).startsWith('"'))return {};
                key=token.left(eq);out.start+=eq+1;
            }else if(eq>=0){out.end=start+eq;keepValue=true;}
        }
    }
    auto prefix=line.mid(out.start,cursor-out.start);
    auto offer=[&](QString value,QString hint={}){
        if(out.values.size()<120 && value.startsWith(prefix,Qt::CaseInsensitive))out.values.insert(value,hint);
    };
    if(line.trimmed().isEmpty() || line.trimmed().startsWith('[')){
        for(auto name:sectionArguments().keys())offer("["+name+"]");
        if(!line.trimmed().isEmpty())return out;
    }
    if(!sectionArguments().contains(section))return out;
    auto fields=fieldHints(section);
    conditions(fields,section,seen);
    if(section=="EXECUTION_MODES")for(const auto &row:rows){
        if(row.at.section!="TASKS" || row.at.entity!=seen.value("task"))continue;
        if(row.fields.value("mode").value=="quantity")fields.remove("duration");
        else{fields.remove("productivity");fields.remove("efficiency");}
        if(row.fields.value("crew_required").value=="false" || row.fields.value("independent_crew").value=="true")fields.remove("trade");
    }
    if(section=="PROJECT" || section=="FORMAT" || section=="CALENDAR")
        for(const auto &r:rows)if(r.at.section==section && r.at.line!=number)
            for(auto k:r.fields.keys())seen[k]=r.fields.value(k).value;
    auto args=sectionArguments().value(section);
    auto type=fields.value(key);
    if(key.isEmpty() && position<args.size()){
        key=args[position];
        if(key=="@arrow")offer("->");
        type=positional(section,key);
    }
    if(key.isEmpty()){
        static const QMap<QString,QString> descriptions{
            {"name","名称 · 双引号字符串"},{"notes","备注 · 双引号字符串"},{"parent","父任务 · T 编号"},
            {"priority","优先级 · 整数，默认 50"},{"duration","工期 · 默认 480min"},{"lag_days","间隔天数 · 默认 0"},
            {"ignore_noise","忽略噪声限制 · 默认 false"},{"enabled","启用 · 默认 true"},
            {"capacity","容量 · 默认 1"},{"start","开始时刻"},{"sort_order","顺序 · 整数，默认 0"}
        };

        for(auto [field,kind]:fields.asKeyValueRange()){
            if(seen.contains(field) && !(keepValue && field==line.mid(out.start,out.end-out.start)))continue;
            auto hint=descriptions.value(field,kind);
            if(section=="EXECUTION_MODES" && field=="duration")hint="固定工期 · 省略继承任务工期";
            if(required(section,field) || (section=="DELIVERIES" && field=="time" && seen.value("status")=="received"))hint+=" · 必填";
            offer(field+(keepValue?"":kind=="string"?"=\"\"":"="),hint);
        }
    }else if(type=="bool"){offer("true");offer("false");}
    else if(type=="string")offer("\"\"");
    else if(type=="days"){offer(weekdays);offer(allDays);}
    else if(type=="intervals")offer(section=="PREVIOUS_PLAN"?"[]":"08:00-12:00,13:00-17:00");
    else if(type.contains('/') || type=="1"){
        for(auto option:type.split('/')){
            if(key=="type" && section=="RESOURCES" && !self.startsWith(pf::text::prefix(resourceType(option))))continue;
            offer(option);
        }
    }else if(!type.isEmpty()){
        QSet<QString> excluded,summaries;
        QMultiHash<QString,QString> children;
        for(const auto &r:rows)if(r.at.section=="TASKS" || r.at.section=="EVENTS"){
            auto parent=r.fields.value("parent").value;
            if(!parent.isEmpty()){summaries.insert(parent);children.insert(parent,r.at.entity);}
        }
        if(key=="parent"){
            QStringList pending{self};
            while(!pending.empty()){
                auto id=pending.takeLast();
                if(excluded.contains(id))continue;
                excluded.insert(id);pending.append(children.values(id));
            }
        }
        if(key=="alternative" || key=="@to")excluded.insert(self);
        if(section=="DEPENDENCIES" && key=="@id")excluded.insert(line.simplified().section(' ',2,2));
        if(type=="access")for(const auto &r:rows)if(r.at.section=="PATH_SEGMENTS" && r.at.line!=number)
            excluded.insert(r.fields.value("resource").value);
        QString process=seen.value("process");
        if(section=="STEP_LINKS"){
            auto peer=seen.value(key=="from"?"to":"from");
            for(const auto &r:rows)if(r.at.section=="WORK_STEPS" && r.at.entity==peer)process=r.fields.value("process").value;
        }
        if(key=="from")excluded.insert(seen.value("to"));
        if(key=="to")excluded.insert(seen.value("from"));
        if(section=="DEPENDENCIES" || section.startsWith("SPACE_") || section.startsWith("ACTUAL") || section=="MATERIAL_DEMANDS")
            excluded.unite(summaries);
        static const QRegularExpression identifier("^(?:XM|EV|[TCESRM])?([1-9][0-9]*)$");
        const auto resourceTypes=fieldHints("RESOURCES").value("type").split('/');
        for(const auto &r:rows){
            auto s=r.at.section,id=r.at.entity,name=r.fields.value("name").value;
            auto kind=r.fields.value("type").value;
            if(s!=type && !(type=="activity" && (s=="TASKS" || s=="EVENTS")) &&
               !(s=="RESOURCES" && (type=="crew" || type=="access") && kind==type))continue;
            if(s=="TRADES"){
                if(name.isEmpty() || name.contains(QChar::Null) || name.contains('\r'))continue;
                id=quote(name);
            }else if(identifier.match(id).captured(1).toInt()<=0 || excluded.contains(id))continue;
            if(s=="RESOURCES"){
                if(!resourceTypes.contains(kind) ||
                   !id.startsWith(pf::text::prefix(resourceType(kind))))continue;
                if(section=="MODE_REQUIREMENTS" && kind!="equipment")continue;
                if(section=="REQUIREMENTS" && kind=="crew")continue;
                if(section.startsWith("SPACE_") && kind!="workface" && kind!="access")continue;
            }
            if((s=="TASKS" && !id.startsWith('T')) || (s=="EVENTS" && !id.startsWith("EV")) ||
                (s=="MATERIALS" && !id.startsWith('M')))continue;
            if(s=="WORK_STEPS" && !process.isEmpty() && process!=r.fields.value("process").value)continue;
            if(key=="instance" && id!=self && (process.isEmpty() || r.fields.value("instance").value!=id ||
               r.fields.value("process").value!=process))continue;
            if((s=="TASKS" || s=="EVENTS" || s=="RESOURCES" || s=="MATERIALS" || s=="PROCESSES" ||
                s=="ROUTES" || s=="PATH_NODES" || s=="PATH_SEGMENTS" || s=="WORK_STEPS") &&
               (name.trimmed().isEmpty() || !r.fields.value("name").quoted))continue;
            if(s=="TASKS" && (section=="EXECUTION_MODES" || section=="MODE_SELECTION")){
                if(summaries.contains(id) || !(kind.isEmpty() || kind=="work" || kind=="logistics"))continue;
                const auto mode=r.fields.value("mode").value;
                if(!mode.isEmpty() && mode!="fixed" && mode!="quantity")continue;
            }
            if(s=="EXECUTION_MODES" && (key=="method" || key=="actual_method") && r.fields.value("task").value!=self)continue;
            if(s!="EXECUTION_MODES" && s!="TASKS" && s!="EVENTS" && s!="RESOURCES" && s!="MATERIALS" && s!="TRADES" && id.toInt()<=0)continue;
            offer(id,name+"  L"+QString::number(r.at.line));
            if(out.values.size()==120)break;
        }
    }
    return out;
}
}
