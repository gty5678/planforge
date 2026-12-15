#include "pfl_form_p.h"

namespace pf::ui {
using namespace forms;
void projectSettings(QWidget *parent,ProjectDocument &doc){
    auto input=doc.snapshot();
    if(!input)return;
    auto rev=doc.revision();
    Record settings;
    auto source=doc.records();
    for(const auto &r:source)if(r.at.section=="PROJECT" || r.at.section=="CALENDAR")
        settings.fields.insert(r.fields);

    Form form(parent,"项目设置");
    form.line(settings,"name","工程名称",true);
    auto *start=new QDateTimeEdit;
    start->setTimeZone(input->model.projectStart.timeZone());
    start->setDateTime(input->model.projectStart);
    start->setObjectName("projectStart");
    start->setDisplayFormat("yyyy-MM-dd HH:mm:ss.zzz");
    start->setCalendarPopup(true);
    form.row("开工时刻",start);
    form.line(settings,"required_finish","要求完工",false,"yyyy-MM-dd");
    form.line(settings,"data_date","基准日",false,"yyyy-MM-dd");
    form.choice(settings,"objective","优化目标",{"stable","earliest","continuity"},"stable");
    form.choice(settings,"resource_leveling","资源平衡",{"delay","allow_overload"},"delay");
    form.line(settings,"crew_max_daily_hours","班组每日工时",false,"默认 8，无上限填 none");
    form.line(settings,"crew_max_consecutive_days","连续工作天数");
    QString weekdays="Mon,Tue,Wed,Thu,Fri";
    form.choice(settings,"workdays","工作日",{weekdays,weekdays+",Sat,Sun"},weekdays);
    QStringList sessions;
    for(auto [a,b]:input->model.calendar.sessions)sessions<<a.toString("HH:mm")+"-"+b.toString("HH:mm");
    form.line(settings,"sessions","有效班次",false,sessions.join(','));
    form.flag(settings,"ignore_noise","忽略噪音限制");
    while(form.submit()){
        if(start->dateTime()!=input->model.projectStart)put(settings,"start",timestamp(start->dateTime()));
        QVector<Change> changes;
        auto remaining=settings.fields;
        for(const auto &r:source)if(r.at.section=="PROJECT" || r.at.section=="CALENDAR"){
            auto next=r;
            for(auto key:r.fields.keys()){
                remaining.remove(key);
                if(settings.fields.contains(key))next.fields[key]=settings.fields.value(key);
                else next.fields.remove(key);
            }
            if(next.fields.empty())changes.append(Change{r,{}});
            else changes.append(Change{r,next});
        }
        for(auto [key,f]:remaining.asKeyValueRange()){
            Record r;
            r.at.section=QStringList{"sessions","workdays","ignore_noise"}.contains(key)?"CALENDAR":"PROJECT";
            r.fields[key]=f;
            changes.append(Change{{},r});
        }
        if(checked(parent,doc.applyChanges(rev,changes)) || rev!=doc.revision())break;
    }
}
void calendarEditor(QWidget *parent,ProjectDocument &doc,QString resource){
    if(!doc.snapshot())return;
    auto rev=doc.revision();
    auto source=doc.records();
    Form form(parent,resource.isEmpty()?"项目日历":resource+" 资源日历");
    auto *month=new QCalendarWidget;
    month->setSelectedDate(doc.snapshot()->model.projectStart.date());
    form.row("选择日期",month);
    auto *days=new QListWidget;
    days->setObjectName("batchDates");
    days->setSelectionMode(QAbstractItemView::ExtendedSelection);
    form.row("批量日期",days);
    auto *add=new QPushButton("加入日期（可跨月）");
    form.row("",add);
    auto *discard=new QPushButton("移除所选日期");
    form.row("",discard);
    QObject::connect(discard,&QPushButton::clicked,&form,[=]{
        for(auto *item:days->selectedItems())delete item;
    });
    QObject::connect(add,&QPushButton::clicked,&form,[=]{
        auto day=month->selectedDate().toString(Qt::ISODate);
        if(days->findItems(day,Qt::MatchExactly).empty())days->addItem(day);
    });
    auto *mode=new QComboBox;
    mode->setObjectName("calendarMode");
    mode->addItems({"上班","休息","恢复默认","保持出勤设置"});
    form.row("出勤",mode);
    auto *note=new QLineEdit;
    note->setObjectName("calendarNote");
    form.row("备注",note);
    auto *capacity=new QLineEdit(&form);
    capacity->setObjectName("dailyCapacity");
    if(!resource.isEmpty()){
        form.row("每日容量（整数）",capacity);
        form.row("",new QLabel("项目休息日优先。清空已设置的容量可恢复默认。"));
    }else capacity->hide();
    auto section=resource.isEmpty()?"CALENDAR_EXCEPTIONS":"RESOURCE_AVAILABILITY";
    auto field=resource.isEmpty()?"working":"available";
    QMap<QPair<QString,QString>,Record> existing;
    for(const auto &r:source)if((r.at.section==section || (!resource.isEmpty() && r.at.section=="RESOURCE_CAPACITY")) &&
            value(r,"@id")==resource){
        existing[{r.at.section,value(r,"@date")}]=r;
        QTextCharFormat style;
        style.setBackground(QColor(value(r,field)=="false"?"#ffd6d6":"#ccefe4"));
        month->setDateTextFormat(QDate::fromString(value(r,"@date"),Qt::ISODate),style);
    }
    auto load=[&]{
        auto date=month->selectedDate().toString(Qt::ISODate);
        auto r=existing.value({section,date});
        mode->setCurrentIndex(r.fields.empty()?3:value(r,field)=="true"?0:1);
        note->setText(value(r,"name"));
        capacity->setText(value(existing.value({"RESOURCE_CAPACITY",date}),"capacity"));
    };
    load();
    auto initialCapacity=capacity->text();
    auto initialNote=note->text();
    QObject::connect(month,&QCalendarWidget::selectionChanged,&form,[&]{
        initialCapacity=value(existing.value({"RESOURCE_CAPACITY",month->selectedDate().toString(Qt::ISODate)}),"capacity");
        initialNote=value(existing.value({section,month->selectedDate().toString(Qt::ISODate)}),"name");
    });
    QObject::connect(month,&QCalendarWidget::selectionChanged,&form,load);
    if(!form.submit())return;
    if(!days->count())add->click();
    QVector<Change> changes;
    for(int i=0;i<days->count();++i){
        auto day=days->item(i)->text();
        auto set=[&](QString type,QString key,QString v){
            auto record=existing.value({type,day});
            Change change;
            if(!record.fields.empty())change.before=record;
            if(!v.isEmpty()){
                record.at.section=type;
                put(record,"@date",day);
                put(record,"@id",resource);
                put(record,key,v);
                if(type==section && (note->isModified() || note->text()!=initialNote))put(record,"name",note->text(),true);
                change.after=record;
            }
            if(change.before || change.after)changes.append(change);
        };
        if(mode->currentIndex()!=3)
            set(section,field,mode->currentIndex()==2?"":mode->currentIndex()==0?"true":"false");
        else if(note->text()!=initialNote){
            auto old=existing.value({section,day});
            if(old.fields.empty()){
                QMessageBox::warning(parent,"日历备注","新增备注时请选择上班或休息。");
                return;
            }
            set(section,field,value(old,field));
        }
        if(!resource.isEmpty() && (mode->currentIndex()==2 || capacity->isModified() || capacity->text()!=initialCapacity))
            set("RESOURCE_CAPACITY","capacity",mode->currentIndex()==2?"":capacity->text());
    }
    checked(parent,doc.applyChanges(rev,changes));
}
namespace forms {
void editBusiness(QWidget *parent,ProjectDocument &doc,QString section,std::optional<Record> original,QVector<Change> *batch){
    auto rev=doc.revision();
    auto source=doc.records();
    auto r=original.value_or(Record{});
    r.at.section=section;
    auto id=QString::number(doc.nextId(section));
    Form f(parent,titles.value(section));
    auto name=[&]{return f.line(r,"name","名称",true);};
    auto notes=[&]{f.line(r,"notes","备注",true);};
    auto order=[&]{f.line(r,"sort_order","排序");};
    auto trade=[&]{f.line(r,"trade","默认工种",true,"杂工");};
    auto ref=[&](QString field,QString label,QString type){f.reference(r,field,label,source,{type});};
    auto link=[&]{
        f.line(r,"lag_days","间隔天数",false,"0");
        f.choice(r,"calendar","间隔日历",{"calendar_day","workday"},"calendar_day");
        f.choice(r,"category","类别",{"process","material","drawing","inspection","handover","legal","logistics"},"process");
    };
    auto span=[&]{
        f.line(r,"start","实际开始",false,"yyyy-MM-ddTHH:mm:ss");
        f.line(r,"finish","实际结束");
    };
    Record access;
    access.at.section="RESOURCES";
    if(section=="TRADES"){
        auto old=value(r,"name");
        name();
        auto *color=f.line(r,"color","颜色",true);
        auto *pick=new QPushButton("选择颜色");
        f.row("",pick);
        QObject::connect(pick,&QPushButton::clicked,&f,[&]{
            auto c=QColorDialog::getColor(QColor(color->text()),&f);
            if(c.isValid())color->setText(c.name());
        });
        order();
        while(f.submit()){
            bool valid=true;
            int index=value(r,"sort_order").isEmpty()?0:value(r,"sort_order").toInt(&valid);
            if(!valid || value(r,"name").trimmed().isEmpty() || !QColor(value(r,"color")).isValid()){
                QMessageBox::warning(parent,"工种","请输入名称、有效颜色和整数排序");
                continue;
            }
            if(checked(parent,doc.changeTrade(rev,old,value(r,"name"),value(r,"color"),index)) || rev!=doc.revision())break;
        }
        return;
    }
    if(section=="RESOURCES"){
        name();
        if(!original){
            put(r,"type","equipment");
            f.choice(r,"type","类别",{"crew","equipment","access","workface","inspector","resource"});
        }else f.row("类别",new QLabel(value(r,"type")));
        f.line(r,"capacity","容量",false,"1");
        f.line(r,"skills","班组技能",true,"多个工种用英文逗号分隔");
        f.line(r,"crew_demand","班组需求量");
        f.flag(r,"enabled","启用",true);
        f.flag(r,"is_workface","兼作作业面");
        f.line(r,"available_from","启用日期",false,"yyyy-MM-dd");
        f.line(r,"available_until","停用日期",false,"yyyy-MM-dd");
        ref("activation","启用事件","EVENTS");
        ref("deactivation","停用事件","EVENTS");
        notes();
    }else if(section=="DEPENDENCIES"){
        f.reference(r,"@id","前置",source,{"TASKS","EVENTS"});
        f.reference(r,"@to","后继",source,{"TASKS","EVENTS"});
        put(r,"@arrow","->");
        link();
    }else if(section=="PROCESSES" || section=="WORK_STEPS"){
        name();trade();notes();
        if(section=="PROCESSES"){
            f.line(r,"productivity","每班组小时产量");
            f.line(r,"unit","计量单位",true);
            f.line(r,"efficiency","效率",false,"1");
        }else{
            ref("process","所属工序","PROCESSES");
            f.choice(r,"role","步骤作用",{"prerequisite","execution","postcondition","output"},"execution");
            f.choice(r,"type","类型",{"work","logistics","wait","inspection","milestone"},"work");
            f.choice(r,"calendar","日历",{"working","elapsed"},"working");
            f.choice(r,"status","事件状态",{"derived","pending","planned","occurred"},"derived");
            f.flag(r,"noisy","噪音");
            f.line(r,"duration_minutes","工期（分钟）",false,"480");
            order();
        }
    }else if(section=="PROCESS_LINKS" || section=="STEP_LINKS"){
        auto type=section=="PROCESS_LINKS"?"PROCESSES":"WORK_STEPS";
        ref("from","前置",type);ref("to","后继",type);link();
    }else if(section=="PATH_NODES"){
        name();notes();
        f.choice(r,"type","节点类型",{"junction","entrance","loading","elevator","stair","workface"},"junction");
    }else if(section=="PATH_SEGMENTS"){
        name();notes();
        ref("from","起点","PATH_NODES");ref("to","终点","PATH_NODES");
        f.choice(r,"direction","方向",{"two_way","forward"},"two_way");
        f.line(r,"travel_minutes","通行分钟",false,"10");
        if(!original){
            put(access,"@id","R"+QString::number(doc.nextId("RESOURCES")));
            put(access,"type","access");
            put(r,"resource",value(access,"@id"));
            f.line(access,"capacity","新通道容量",false,"1");
            f.flag(access,"enabled","启用通道",true);
            f.flag(access,"is_workface","兼作作业面");
        }else f.row("通道",new QLabel(value(r,"resource")+"（在施工资源中调整容量和启停）"));
    }else if(section=="ROUTES"){
        name();notes();trade();
        ref("alternative","替代路线","ROUTES");
    }else if(section=="ROUTE_STEPS"){
        ref("route","路线","ROUTES");
        ref("segment","路段","PATH_SEGMENTS");
        auto *position=f.line(r,"sort_order","排列顺序");
        auto *minutes=f.line(r,"duration_minutes","工期（分钟）");
        if(!original){
            auto catalog=doc.snapshot()->catalog;
            auto *route=f.findChild<QComboBox *>("route");
            auto *segment=f.findChild<QComboBox *>("segment");
            QObject::connect(route,&QComboBox::currentIndexChanged,&f,[=]{
                int last=0;
                for(const auto &step:catalog.routeSteps)if(step.routeId==route->currentData().toInt())
                    last=std::max(last,step.sortOrder);
                if(!position->isModified())position->setText(QString::number(qint64(last)+10));
            });
            QObject::connect(segment,&QComboBox::currentIndexChanged,&f,[=]{
                if(!minutes->isModified())minutes->setText(QString::number(catalog.segments.value(segment->currentData().toInt()).travelMinutes));
            });
        }
        f.line(r,"demand","需求量",false,"1");
        f.flag(r,"reverse","反向");
    }else if(section=="MATERIALS"){
        name();
        f.line(r,"unit","单位",true);
        f.line(r,"opening","期初库存");
        f.line(r,"opening_at","期初时刻");
    }else if(section.startsWith("SPACE_")){
        if(section=="SPACE_STATE"){
            ref("@id","空间","RESOURCES");
            f.line(r,"at","确认时刻");
        }else{
            f.reference(r,"@id","任务或事件",source,{"TASKS","EVENTS"});
            ref("@resource","空间","RESOURCES");
        }
        for(auto key:QStringList{"handed_over","accessible","restricted","protected","closed","accepted"})
            f.choice(r,key,displayValue(key),{"","true","false"});
        f.row("",new QLabel("每条规则只选一项属性。"));
    }else{
        if(section!="DELIVERIES")ref("@id","施工任务","TASKS");
        if(section=="ACTUALS"){
            if(!original)put(r,"status","not_started");
            f.choice(r,"status","执行状态",{"unknown","not_started","in_progress","suspended","completed","cancelled"});
            span();
            f.line(r,"resume","复工时刻");
            f.line(r,"completed","完成量");
            f.line(r,"remaining_minutes","剩余分钟");
            ref("crew","实际班组","RESOURCES");
        }else if(section=="ACTUAL_WORK")span();
        else if(section=="REQUIREMENTS" || section=="ACTUAL_OCCUPANCY"){
            ref("@resource","资源","RESOURCES");
            f.line(r,"demand","数量",false,"1");
            if(section=="ACTUAL_OCCUPANCY")span();
            else{
                f.choice(r,"occupancy","占用阶段",{"full","productive","start","finish","until_release"},"full");
                f.line(r,"phase_minutes","阶段分钟");
                ref("release","释放事件","EVENTS");
            }
        }else{
            ref(section=="DELIVERIES"?"@id":"@material","材料","MATERIALS");
            f.line(r,"quantity","数量");
            f.line(r,"unit","单位",true);
            if(section!="MATERIAL_DEMANDS")f.line(r,"time","时刻");
            if(section=="DELIVERIES"){
                if(!original)put(r,"status","pending");
                f.choice(r,"status","到货状态",{"pending","expected","received"});
                ref("source","来源事件","EVENTS");
            }
        }
    }
    while(f.submit()){
        if(!original){
            if(section=="RESOURCES"){
                auto type=value(r,"type");
                put(r,"@id",(type=="crew"?"C":type=="equipment"?"E":type=="workface"?"S":"R")+id);
            }else if(section=="MATERIALS")put(r,"@id","M"+id);
            else if(QStringList{"PROCESSES","WORK_STEPS","STEP_LINKS","PROCESS_LINKS","PATH_NODES","PATH_SEGMENTS","ROUTES","ROUTE_STEPS"}.contains(section))
                put(r,"@id",id);
        }
        QVector<Change> changes{{original,r}};
        if(!access.fields.isEmpty()){
            put(access,"name",value(r,"name"),true);
            changes.append(Change{{},access});
        }
        if(batch){*batch+=changes;return;}
        if(checked(parent,doc.applyChanges(rev,changes)) || rev!=doc.revision())break;
    }
}
void batchSite(QWidget *parent,ProjectDocument &doc,QString first){
    auto rev=doc.revision();
    QVector<Change> pending;
    QDialog dialog(parent);
    dialog.setWindowTitle("批量新增 · 全部确认后生效");
    auto *layout=new QVBoxLayout(&dialog);
    auto *kind=new QComboBox;
    for(QString key:{"ACTUALS","ACTUAL_WORK","ACTUAL_OCCUPANCY","REQUIREMENTS","SPACE_STATE",
                      "SPACE_CONDITIONS","SPACE_EFFECTS","DELIVERIES","MATERIAL_DEMANDS","ACTUAL_CONSUMPTION"})
        kind->addItem(titles.value(key),key);
    kind->setCurrentIndex(kind->findData(first));
    layout->addWidget(kind);
    auto *add=new QPushButton("加入草稿");
    add->setObjectName("stageEntry");
    layout->addWidget(add);
    auto *preview=new QListWidget;
    layout->addWidget(preview);
    auto *remove=new QPushButton("移除所选");
    layout->addWidget(remove);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    QObject::connect(add,&QPushButton::clicked,&dialog,[&]{
        auto type=kind->currentData().toString();
        auto size=pending.size();
        editBusiness(&dialog,doc,type,{},&pending);
        if(size==pending.size())return;
        const auto &r=*pending.last().after;
        QStringList details;
        for(auto [key,field]:r.fields.asKeyValueRange())details<<key+"="+field.value;
        preview->addItem(titles.value(type)+"   "+details.join("   "));
    });
    QObject::connect(remove,&QPushButton::clicked,&dialog,[&]{
        auto row=preview->currentRow();
        if(row<0)return;
        pending.removeAt(row);
        delete preview->takeItem(row);
    });
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        if(checked(&dialog,doc.applyChanges(rev,pending)))dialog.accept();
    });
    dialog.resize(760,480);
    dialog.exec();
}
}
void taskSite(QWidget *parent,ProjectDocument &doc,int id){
    auto rev=doc.revision();
    for(auto r:doc.records())if(r.at.section=="TASKS" && r.at.entity=="T"+QString::number(id)){
        auto original=r;
        Form form(parent,"工期与生产率");
        form.choice(r,"mode","工期模式",{"fixed","quantity","physical"},"fixed");
        form.line(r,"quantity","工程量");
        form.line(r,"unit","单位",true);
        form.line(r,"productivity","单位 / 班组小时");
        form.line(r,"efficiency","效率",false,"1");
        form.choice(r,"crew_occupancy","班组占用",{"full","productive"},"productive");
        auto *sync=new QCheckBox("同步至所属工序标准");
        sync->setEnabled(r.fields.contains("process"));
        form.row("",sync);
        if(!form.submit())return;
        QVector<Change> changes{{original,r}};
        if(sync->isChecked())for(auto p:doc.records())if(p.at.section=="PROCESSES" && p.at.entity==value(r,"process")){
            auto before=p;
            for(auto k:{"unit","productivity","efficiency"})put(p,k,value(r,k),QString(k)=="unit");
            changes.append(Change{before,p});
        }
        checked(parent,doc.applyChanges(rev,changes));
        return;
    }
}
}
