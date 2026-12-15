#include "pfl_forms.h"
#include <QCalendarWidget>
#include <QCheckBox>
#include <QTextCharFormat>
#include <QColorDialog>
#include <QComboBox>
#include <QCompleter>
#include <QDateTimeEdit>
#include <QTimeZone>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace pf::ui {
using namespace text;
namespace {
using Change=ProjectDocument::Change;
bool checked(QWidget *parent,const QVector<Diagnostic> &errors){
    if(errors.empty())return true;
    QMessageBox::warning(parent,"无法提交",errors.first().message);
    return false;
}
QString value(const Record &r,QString key){return r.fields.value(key).value;}
void put(Record &r,QString key,QString v,bool quoted=false){
    if(value(r,key)==v)return;
    if(v.isEmpty())r.fields.remove(key);
    else r.fields[key]={{},v,quoted};
}
QString displayValue(QString token){
    static const QMap<QString,QString> labels{
            {"stable","保持原计划"},{"earliest","尽早完工"},{"continuity","减少班组切换"},
            {"delay","顺延"},{"allow_overload","允许超载"},{"crew","班组"},{"equipment","设备"},
            {"access","通道"},{"workface","作业面"},{"inspector","检查人员"},{"resource","其他资源"},
            {"Mon,Tue,Wed,Thu,Fri","周一至周五"},{"Mon,Tue,Wed,Thu,Fri,Sat,Sun","每天"},
            {"calendar_day","自然日"},{"workday","工作日"},{"process","工序"},{"inspection","检查"},
            {"logistics","物流"},{"material","材料"},{"drawing","图纸"},{"handover","移交"},{"legal","手续"},
            {"unknown","未知"},{"not_started","未开始"},{"in_progress","施工中"},{"suspended","暂停"},
            {"completed","已完成"},{"cancelled","已取消"},{"pending","待发生"},{"expected","预计"},
            {"received","已到货"},{"fixed","固定工期"},{"quantity","工程量驱动"},{"physical","物理时间"},
            {"productive","工作区间"},{"start","开始阶段"},{"finish","结束阶段"},{"full","全程"},
            {"until_release","直到释放"},{"true","是"},{"false","否"},{"","未设置"},
            {"working","工作日历"},{"elapsed","自然连续"},{"work","施工"},{"wait","等待"},
            {"milestone","里程碑"},{"execution","执行"},{"prerequisite","先决条件"},{"postcondition","后置条件"},
            {"output","产出"},{"derived","推导"},{"planned","预计"},{"occurred","已发生"},
            {"two_way","双向"},{"forward","单向"},{"junction","交叉点"},{"entrance","入口"},
            {"loading","装卸点"},{"elevator","电梯"},{"stair","楼梯"},{"manual","手工"},{"route_template","路线生成"},{"workface_flow","作业面流水"},
            {"handed_over","已移交"},{"accessible","可通行"},{"restricted","受限"},{"protected","受保护"},
            {"closed","关闭"},{"accepted","已验收"},{"process_template","工序生成"},{"work_template","步骤生成"}
        };
    return labels.value(token,token);
}
class Form:public QDialog {
    QFormLayout *fields=new QFormLayout;
    QVector<std::function<void()>> collect;
public:
    Form(QWidget *parent,QString title):QDialog(parent){
        setWindowTitle(title);
        auto *layout=new QVBoxLayout(this);
        auto *scroll=new QScrollArea;
        auto *page=new QWidget;
        page->setLayout(fields);
        scroll->setWidgetResizable(true);
        scroll->setWidget(page);
        layout->addWidget(scroll);
        auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
        buttons->button(QDialogButtonBox::Ok)->setText("确定");
        buttons->button(QDialogButtonBox::Cancel)->setText("取消");
        layout->addWidget(buttons);
        connect(buttons,&QDialogButtonBox::accepted,this,&QDialog::accept);
        connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
        resize(560,590);
    }
    void row(QString label,QWidget *widget){fields->addRow(label,widget);}
    QLineEdit *line(Record &r,QString key,QString label,bool quoted=false,QString hint={}){
        auto *w=new QLineEdit;
        w->setMaxLength(text::maxBytes);
        w->setText(value(r,key));
        w->setObjectName(key);
        w->setPlaceholderText(hint);
        row(label,w);
        collect.append([=,&r]{
            if(w->isModified() || w->text()!=value(r,key))put(r,key,w->text(),quoted);
        });
        return w;
    }
    void choice(Record &r,QString key,QString label,QStringList options,QString fallback={}){
        auto *box=new QComboBox;
        box->setObjectName(key);
        auto initial=r.fields.contains(key)?value(r,key):fallback;
        if(!options.contains(initial))options.prepend(initial);
        for(const auto &option:options)box->addItem(displayValue(option),option);
        box->setCurrentIndex(options.indexOf(initial));
        row(label,box);
        collect.append([=,&r]{
            if(box->currentData().toString()!=initial)put(r,key,box->currentData().toString());
        });
    }
    void flag(Record &r,QString key,QString label,bool fallback=false){
        auto *box=new QCheckBox;
        box->setObjectName(key);
        bool initial=r.fields.contains(key)?value(r,key)=="true":fallback;
        box->setChecked(initial);
        row(label,box);
        collect.append([=,&r]{
            if(box->isChecked()!=initial)put(r,key,box->isChecked()?"true":"false");
        });
    }
    void reference(Record &r,QString key,QString label,const Document &source,QStringList sections){
        auto *box=new QComboBox;
        box->setObjectName(key);
        box->setEditable(true);
        box->setInsertPolicy(QComboBox::NoInsert);
        box->completer()->setFilterMode(Qt::MatchContains);
        box->addItem("—",QString());
        for(const auto &item:source)if(sections.contains(item.at.section))
            box->addItem(item.at.entity+"  "+value(item,"name"),item.at.entity);
        box->setCurrentIndex(std::max(0,box->findData(value(r,key))));
        row(label,box);
        collect.append([=,&r]{
            auto i=box->findText(box->currentText());
            if(i>=0)put(r,key,box->itemData(i).toString());
            else put(r,key,box->currentText());
        });
    }
    bool submit(){
        if(exec()!=Accepted)return false;
        for(auto &f:collect)f();
        return true;
    }
};
}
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
namespace {
const QMap<QString,QString> titles{
    {"TRADES","工种与颜色"},{"RESOURCES","施工资源"},{"PROCESSES","工序库"},{"WORK_STEPS","模板步骤"},
    {"PROCESS_LINKS","工序衔接"},{"STEP_LINKS","步骤关系"},{"DEPENDENCIES","完成后开始（FS）"},
    {"PATH_NODES","路径节点"},{"PATH_SEGMENTS","通行路段"},{"ROUTES","运输路线"},{"ROUTE_STEPS","路线步骤"},
    {"ACTUALS","施工实绩"},{"ACTUAL_WORK","实际工作区间"},{"ACTUAL_OCCUPANCY","实际占用"},
    {"REQUIREMENTS","资源需求"},{"MATERIALS","材料库存"},{"MATERIAL_DEMANDS","材料需求"},
    {"DELIVERIES","到货"},{"ACTUAL_CONSUMPTION","实际消耗"},{"SPACE_STATE","空间状态"},
    {"SPACE_EFFECTS","完成效果"},{"SPACE_CONDITIONS","空间前提"}
};
void editBusiness(QWidget *parent,ProjectDocument &doc,QString section,std::optional<Record> original,QVector<Change> *batch=nullptr){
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
void batchLinks(QWidget *parent,ProjectDocument &doc,bool reverse){
    auto input=doc.snapshot();
    if(!input)return;
    auto rev=doc.revision();
    Form f(parent,reverse?"批量选择前置":"批量选择后继");
    auto *anchor=new QComboBox;
    auto *search=new QLineEdit;
    auto *choices=new QListWidget;
    choices->setMinimumHeight(260);
    QMap<int,QString> ids;
    QSet<int> summaries;
    QMap<int,QSet<int>> graph,back;
    for(const auto &a:input->model.tasks)if(a.parentId)summaries.insert(*a.parentId);
    for(const auto &a:input->model.tasks)if(!summaries.contains(a.id)){
        ids[a.id]=activityId(a);
        anchor->addItem(ids[a.id]+" "+a.name,a.id);
    }
    for(const auto &d:input->model.dependencies){
        graph[d.predecessor].insert(d.successor);
        back[d.successor].insert(d.predecessor);
    }
    f.row(reverse?"后继":"前置",anchor);
    f.row("筛选",search);
    f.row("选择新关系",choices);
    auto show=[&]{
        choices->clear();
        int fixed=anchor->currentData().toInt();
        const auto &adjacent=reverse?graph:back;
        QSet<int> cycle;
        QVector<int> pending{fixed};
        while(!pending.empty()){
            auto id=pending.takeLast();
            if(cycle.contains(id))continue;
            cycle.insert(id);
            for(int other:adjacent.value(id))pending<<other;
        }
        auto existing=(reverse?back:graph).value(fixed);
        for(int i=0;i<anchor->count();++i){
            int id=anchor->itemData(i).toInt();
            if(id==fixed)continue;
            auto *item=new QListWidgetItem(anchor->itemText(i),choices);
            item->setData(Qt::UserRole,id);
            if(existing.contains(id) || cycle.contains(id)){
                item->setText(item->text()+(cycle.contains(id)?"（成环）":"（已有）"));
                item->setFlags(Qt::NoItemFlags);
            }else item->setCheckState(Qt::Unchecked);
        }
        search->clear();
    };
    QObject::connect(anchor,&QComboBox::currentIndexChanged,&f,show);
    QObject::connect(search,&QLineEdit::textChanged,&f,[&](QString query){
        for(int i=0;i<choices->count();++i)choices->item(i)->setHidden(!choices->item(i)->text().contains(query,Qt::CaseInsensitive));
    });
    show();
    Record base;
    base.at.section="DEPENDENCIES";
    put(base,"@arrow","->");
    f.line(base,"lag_days","间隔天数",false,"0");
    f.choice(base,"calendar","日历",{"calendar_day","workday"},"calendar_day");
    f.choice(base,"category","类别",{"process","material","drawing","inspection","handover","legal","logistics"},"process");
    if(!f.submit())return;
    QVector<Change> changes;
    for(int i=0;i<choices->count();++i)if(choices->item(i)->checkState()==Qt::Checked){
        auto r=base;
        put(r,reverse?"@to":"@id",ids.value(anchor->currentData().toInt()));
        put(r,reverse?"@id":"@to",ids.value(choices->item(i)->data(Qt::UserRole).toInt()));
        changes.append(Change{{},r});
    }
    if(!changes.empty())checked(parent,doc.applyChanges(rev,changes));
}
void overview(QWidget *parent,ProjectDocument &doc){
    auto input=doc.snapshot();
    if(!input)return;
    QDialog dialog(parent);
    dialog.setWindowTitle("约束总览 · 双击定位来源");
    auto *layout=new QVBoxLayout(&dialog);
    auto *type=new QComboBox;
    type->addItem("全部");
    auto *search=new QLineEdit;
    search->setPlaceholderText("筛选任务、资源或条件");
    auto *tree=new QTreeWidget;
    tree->setHeaderLabels({"类型","对象","约束","来源"});
    layout->addWidget(type);
    layout->addWidget(search);
    layout->addWidget(tree);
    QMap<int,QString> names;
    QMap<QString,QString> labels;
    for(const auto &a:input->model.tasks)names[a.id]=labels[activityId(a)]=activityId(a)+" "+a.name;
    auto add=[&](QString category,QString name,QString details,QString source,QString id){
        if(type->findText(category)<0)type->addItem(category);
        auto *item=new QTreeWidgetItem(tree,{category,name,details,source});
        item->setData(0,Qt::UserRole,id);
    };
    for(const auto &d:input->model.dependencies){
        auto source=d.templateRelationId?"PROCESS_LINKS":d.workTemplateStepRelationId?"STEP_LINKS":"DEPENDENCIES";
        auto rule=d.templateRelationId?d.templateRelationId:d.workTemplateStepRelationId;
        add("完成后开始",names[d.predecessor]+" → "+names[d.successor],
            d.category+" · "+QString::number(d.lagDays)+" "+token(d.calendar)+" · "+d.sourceType,
            source,rule?QString::number(*rule):QString());
    }
    for(const auto &r:doc.records()){
        const auto &s=r.at.section;
        if(s=="DEPENDENCIES" || s=="FORMAT" || s=="TRADES" || s=="PREVIOUS_PLAN")continue;
        QStringList parts;
        for(auto [key,field]:r.fields.asKeyValueRange())if(key!="@id")
            parts<<key+"="+field.value;
        add(titles.value(s,s),labels.value(r.at.entity,r.at.entity),parts.join("   "),s,r.at.entity);
    }
    tree->setColumnWidth(0,150);
    tree->setColumnWidth(1,270);
    tree->setColumnWidth(2,510);
    auto filter=[&]{
        for(int i=0;i<tree->topLevelItemCount();++i){
            auto *item=tree->topLevelItem(i);
            item->setHidden((type->currentIndex() && item->text(0)!=type->currentText()) ||
                !(item->text(1)+item->text(2)+item->text(3)).contains(search->text(),Qt::CaseInsensitive));
        }
    };
    QObject::connect(type,&QComboBox::currentIndexChanged,&dialog,filter);
    QObject::connect(search,&QLineEdit::textChanged,&dialog,filter);
    QObject::connect(tree,&QTreeWidget::itemDoubleClicked,&dialog,[&](QTreeWidgetItem *item){
        auto s=item->text(3);
        if(titles.contains(s)){
            auto id=item->data(0,Qt::UserRole).toString();
            if(!QStringList{"STEP_LINKS","PROCESS_LINKS","RESOURCES","PROCESSES","PATH_SEGMENTS","ROUTES","MATERIALS"}.contains(s))id.clear();
            manage(&dialog,doc,s,id);
            dialog.accept();
        }else if(s=="PROJECT" || s=="CALENDAR"){projectSettings(&dialog,doc);dialog.accept();}
        else if(s=="CALENDAR_EXCEPTIONS"){calendarEditor(&dialog,doc);dialog.accept();}
    });
    dialog.resize(1130,620);
    dialog.exec();
}

void sequenceDialog(QWidget *parent,ProjectDocument &doc){
    auto input=doc.snapshot();
    if(!input || !input->model.availableResources)return;
    auto rev=doc.revision();
    QMap<int,QString> faces;
    for(const auto &r:*input->model.availableResources)if(r.enabled && r.servesAsWorkface())
        faces[r.id]=resourceId(r)+" "+r.name;
    QMap<int,QVector<Activity>> groups;
    QSet<int> parents;
    for(const auto &a:input->model.tasks)if(a.parentId)parents.insert(*a.parentId);
    for(const auto &a:input->model.tasks)if(a.parentId && !parents.contains(a.id))
        for(auto q:a.requirements)if(faces.contains(q.resourceId)){
            groups[*a.parentId].append(a);
            break;
        }
    Form f(parent,"同一工序按作业面串联");
    auto *summary=new QComboBox;
    summary->setObjectName("workfaceSequenceSummary");
    for(const auto &a:input->model.tasks)if(groups.value(a.id).size()>=2)
        summary->addItem(activityId(a)+" "+a.name,a.id);
    if(!summary->count()){
        QMessageBox::information(parent,"作业面串联","请先拆分至少两个作业面。");
        return;
    }
    f.row("工序",summary);
    auto *list=new QListWidget;
    list->setObjectName("workfaceSequenceOrder");
    list->setDragDropMode(QAbstractItemView::InternalMove);
    list->setMinimumHeight(275);
    f.row("拖动排列顺序",list);
    auto refresh=[&]{
        list->clear();
        auto tasks=groups.value(summary->currentData().toInt());
        std::sort(tasks.begin(),tasks.end(),[](const auto &a,const auto &b){
            return std::tie(a.sortOrder,a.id)<std::tie(b.sortOrder,b.id);
        });
        for(const auto &a:tasks)for(auto q:a.requirements)if(faces.contains(q.resourceId)){
            auto *row=new QListWidgetItem(faces[q.resourceId]+" · "+activityId(a)+" "+a.name,list);
            row->setData(Qt::UserRole,a.id);
            row->setCheckState(Qt::Checked);
            break;
        }
    };
    QObject::connect(summary,&QComboBox::currentIndexChanged,&f,refresh);
    refresh();
    auto *lag=new QSpinBox;
    lag->setRange(0,3650000);
    f.row("间隔天数",lag);
    auto *days=new QComboBox;
    days->addItems({"自然日","工作日"});
    f.row("日历",days);
    while(f.submit()){
        QVector<int> ordered;
        for(int i=0;i<list->count();++i)if(list->item(i)->checkState()==Qt::Checked)
            ordered<<list->item(i)->data(Qt::UserRole).toInt();
        auto errors=doc.sequenceFaces(rev,summary->currentData().toInt(),ordered,lag->value(),
            days->currentIndex()?LagCalendar::Workday:LagCalendar::CalendarDay);
        if(checked(parent,errors) || rev!=doc.revision())return;
    }
}

void importProcesses(QWidget *parent,ProjectDocument &doc){
    auto rev=doc.revision();
    auto file=QFileDialog::getOpenFileName(parent,"复制其他工程的工序库",{},"PFL (*.pfl *.pf)");
    if(file.isEmpty())return;
    ProjectDocument source;
    if(!checked(parent,source.open(file)))return;
    auto changes=doc.copyProcesses(source);
    if(changes.empty()){QMessageBox::information(parent,"工序库","所选工程没有可复制的工序。");return;}
    QStringList preview;
    for(const auto &change:changes)if(change.after->at.section=="PROCESSES")
        preview<<change.after->at.entity+" "+value(*change.after,"name");
    QMessageBox prompt(QMessageBox::Question,"复制工序库",
        QString("复制 %1 个工序及其步骤与衔接规则？编号将重新分配，同名工种保留本工程颜色。不会导入任务或现场记录。")
        .arg(preview.size()),QMessageBox::Ok|QMessageBox::Cancel,parent);
    prompt.setDetailedText(preview.join("\n"));
    if(prompt.exec()==QMessageBox::Ok)checked(parent,doc.applyChanges(rev,changes));
}

void showInstances(QWidget *parent,ProjectDocument &doc,QString key,QString id){
    QDialog dialog(parent);
    dialog.setWindowTitle("已应用的任务 · "+id);
    auto *layout=new QVBoxLayout(&dialog);
    auto *tree=new QTreeWidget;
    tree->setHeaderLabels({"编号","任务","父级","实例","继承步骤"});
    layout->addWidget(tree);
    for(const auto &r:doc.records())if((r.at.section=="TASKS" || r.at.section=="EVENTS") && value(r,key)==id)
        new QTreeWidgetItem(tree,{r.at.entity,value(r,"name"),value(r,"parent"),value(r,"instance"),value(r,"step")});
    tree->setColumnWidth(1,260);
    layout->addWidget(new QLabel("实例字段在创建时复制，修改模板关系会重新编译现有实例的继承关系。"));
    dialog.resize(760,480);
    dialog.exec();
}

void manage(QWidget *parent,ProjectDocument &doc,QString section,QString selected){
    if(!doc.snapshot())return;
    if(selected=="+"){editBusiness(parent,doc,section,{});return;}
    if(!selected.isEmpty()){
        for(const auto &r:doc.records())if(r.at.section==section && r.at.entity==selected){
            editBusiness(parent,doc,section,r);
            return;
        }
        return;
    }
    QDialog dialog(parent);
    dialog.setWindowTitle(titles.value(section));
    auto *layout=new QVBoxLayout(&dialog);
    auto *filter=new QLineEdit;
    filter->setPlaceholderText("搜索名称、编号或属性");
    layout->addWidget(filter);
    auto *category=new QComboBox;
    if(section=="RESOURCES"){
        category->addItem("全部资源",QString());
        for(auto key:{"crew","equipment","inspector","access","workface","resource"})
            category->addItem(displayValue(key),key);
        layout->addWidget(category);
    }else{category->setParent(&dialog);category->hide();}
    auto *list=new QTreeWidget;
    list->setRootIsDecorated(false);
    list->setAlternatingRowColors(true);
    list->setSelectionBehavior(QAbstractItemView::SelectRows);
    static const QMap<QString,QStringList> headers{
        {"TRADES",{"工种","颜色","排序"}},
        {"RESOURCES",{"编号","名称","类别","容量","班组技能","启用","作业面","备注"}},
        {"DEPENDENCIES",{"前置任务","后继任务","来源","类别","间隔天数","日历"}},
        {"PROCESSES",{"编号","工序","默认工种","生产率","单位","效率","备注"}},
        {"WORK_STEPS",{"编号","步骤","工序","角色","类型","工种","分钟","顺序"}},
        {"PROCESS_LINKS",{"编号","前置工序","后继工序","间隔天数","日历","类别"}},
        {"STEP_LINKS",{"编号","前置步骤","后继步骤","间隔天数","日历","类别"}},
        {"PATH_NODES",{"编号","节点","类型","备注"}},
        {"PATH_SEGMENTS",{"编号","路段","起点","终点","方向","通道","分钟","备注"}},
        {"ROUTES",{"编号","路线","默认工种","备用路线","备注"}},
        {"ROUTE_STEPS",{"编号","路线","顺序","路段","反向","分钟","需求量"}},
        {"MATERIALS",{"编号","材料","单位","期初库存","期初时刻"}},
        {"ACTUALS",{"任务","状态","实际开始","实际完成","复工","完成量","剩余分钟","班组"}},
        {"ACTUAL_WORK",{"任务","实际开始","实际结束"}},
        {"ACTUAL_OCCUPANCY",{"任务","资源","实际开始","实际结束","占用量"}},
        {"REQUIREMENTS",{"任务","资源","数量","阶段","阶段分钟","释放事件"}},
        {"DELIVERIES",{"材料","数量","单位","状态","时刻","来源事件"}},
        {"MATERIAL_DEMANDS",{"任务","材料","数量","单位"}},
        {"ACTUAL_CONSUMPTION",{"任务","材料","数量","单位","实际时间"}},
        {"SPACE_STATE",{"空间","属性","状态","确认时刻"}},
        {"SPACE_EFFECTS",{"任务","空间","完成效果","状态"}},
        {"SPACE_CONDITIONS",{"任务","空间","前提","状态"}}
    };
    list->setHeaderLabels(headers.value(section));
    layout->addWidget(list);
    auto *actions=new QHBoxLayout;
    layout->addLayout(actions);
    if(section=="DEPENDENCIES")list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    Document entries;
    quint64 rev=0;
    auto reload=[&]{
        rev=doc.revision();
        auto previous=list->currentItem()?list->currentItem()->text(0):QString();
        entries.clear();
        list->clear();
        QMap<QString,QString> names;
        QMap<QString,QMap<QString,QString>> library;
        for(const auto &r:doc.records())if(r.fields.contains("name") && !r.at.entity.isEmpty()){
            auto label=r.at.entity+" "+value(r,"name");
            if(r.at.entity.front().isLetter())names[r.at.entity]=label;
            else library[r.at.section][r.at.entity]=label;
        }
        auto append=[&](QStringList cells,const Record *record){
            if(!cells.join(" ").contains(filter->text(),Qt::CaseInsensitive))return;
            auto *item=new QTreeWidgetItem(list,cells);
            if(!record){
                item->setFlags(Qt::ItemIsEnabled);
                item->setToolTip(2,"请从约束总览定位并编辑来源规则");
                return;
            }
            if(section=="TRADES")item->setForeground(0,QColor(value(*record,"color")));
            if(!previous.isEmpty() && cells.first()==previous && !list->currentItem())list->setCurrentItem(item);
            entries.append(*record);
        };
        for(const auto &r:doc.records())if(r.at.section==section){
            auto get=[&](QString key,QString fallback={}){
                return r.fields.contains(key)?value(r,key):fallback;
            };
            auto ref=[&](QString key,QString table={}){
                auto v=get(key);
                return table.isEmpty()?names.value(v,v):library.value(table).value(v,v);
            };
            auto id=r.at.entity,name=get("name"),trade=get("trade","杂工");
            auto task=ref("@id");
            auto resource=ref("@resource");
            QStringList cells;
            if(section=="TRADES")cells={name,get("color"),get("sort_order","0")};
            else if(section=="RESOURCES"){
                if(category->currentIndex() && category->currentData().toString()!=get("type"))continue;
                cells={id,name,displayValue(get("type")),get("capacity","1"),get("skills"),displayValue(get("enabled","true")),
                    displayValue(get("type")=="workface"?"true":get("is_workface","false")),get("notes")};
            }else if(section=="DEPENDENCIES")
                cells={task,ref("@to"),displayValue(get("source","manual")),displayValue(get("category","process")),
                       get("lag_days","0"),displayValue(get("calendar","calendar_day"))};
            else if(section=="PROCESSES")cells={id,name,trade,get("productivity"),get("unit"),get("efficiency"),get("notes")};
            else if(section=="WORK_STEPS")cells={id,name,ref("process","PROCESSES"),displayValue(get("role","execution")),
                displayValue(get("type","work")),trade,get("duration_minutes","480"),get("sort_order","0")};
            else if(section.endsWith("_LINKS")){
                auto table=section=="STEP_LINKS"?"WORK_STEPS":"PROCESSES";
                cells={id,ref("from",table),ref("to",table),get("lag_days","0"),displayValue(get("calendar","calendar_day")),displayValue(get("category","process"))};
            }else if(section=="PATH_NODES")cells={id,name,displayValue(get("type","junction")),get("notes")};
            else if(section=="PATH_SEGMENTS")cells={id,name,ref("from","PATH_NODES"),ref("to","PATH_NODES"),
                displayValue(get("direction","two_way")),ref("resource"),get("travel_minutes","10"),get("notes")};
            else if(section=="ROUTES")cells={id,name,trade,ref("alternative","ROUTES"),get("notes")};
            else if(section=="ROUTE_STEPS")cells={id,ref("route","ROUTES"),get("sort_order","0"),ref("segment","PATH_SEGMENTS"),
                displayValue(get("reverse","false")),get("duration_minutes"),get("demand","1")};
            else if(section=="MATERIALS")cells={id,name,get("unit"),get("opening","0"),get("opening_at")};
            else if(section=="ACTUALS")cells={task,displayValue(get("status")),get("start"),get("finish"),get("resume"),get("completed"),get("remaining_minutes"),ref("crew")};
            else if(section=="ACTUAL_WORK")cells={task,get("start"),get("finish")};
            else if(section=="ACTUAL_OCCUPANCY")cells={task,resource,get("start"),get("finish"),get("demand","1")};
            else if(section=="REQUIREMENTS")cells={task,resource,get("demand","1"),displayValue(get("occupancy","full")),get("phase_minutes"),ref("release")};
            else if(section=="DELIVERIES")cells={task,get("quantity"),get("unit"),displayValue(get("status")),get("time"),ref("source")};
            else if(section.startsWith("SPACE_")){
                for(auto key:{"handed_over","accessible","restricted","protected","closed","accepted"})if(r.fields.contains(key)){
                    if(section=="SPACE_STATE")cells={task,displayValue(key),displayValue(get(key)),get("at")};
                    else cells={task,resource,displayValue(key),displayValue(get(key))};
                }
            }else{
                cells={task,ref("@material"),get("quantity"),get("unit")};
                if(section=="ACTUAL_CONSUMPTION")cells<<get("time");
            }
            append(cells,&r);
        }
        if(section=="DEPENDENCIES"){
            auto input=doc.snapshot();
            QMap<int,QString> tasks;
            for(const auto &a:input->model.tasks)tasks[a.id]=names.value(activityId(a));
            for(const auto &d:input->model.dependencies)if(d.templateRelationId || d.workTemplateStepRelationId)
                append({tasks[d.predecessor],tasks[d.successor],d.templateRelationId?"工序继承":"步骤继承",
                        displayValue(d.category),QString::number(d.lagDays),displayValue(token(d.calendar))},nullptr);
        }
        for(int col=0;col<list->columnCount();++col){
            list->resizeColumnToContents(col);
            list->setColumnWidth(col,std::clamp(list->columnWidth(col),85,280));
        }
    };
    QObject::connect(category,&QComboBox::currentIndexChanged,&dialog,reload);
    auto button=[&](QString title,auto operation){
        auto *b=new QPushButton(title);
        actions->addWidget(b);
        b->setEnabled(title!="编辑" && title!="删除" && title!="实例查询" && title!="资源日历");
        if(!b->isEnabled())QObject::connect(list,&QTreeWidget::itemSelectionChanged,b,[=]{
            auto count=list->selectedItems().size();
            b->setEnabled(count==1 || (count>1 && title=="删除"));
        });
        QObject::connect(b,&QPushButton::clicked,&dialog,[&,operation]{
            if(rev!=doc.revision()){reload();return;}
            auto index=list->indexOfTopLevelItem(list->currentItem());
            operation(index<entries.size()?index:-1);
            reload();
        });
        return b;
    };
    button("新增",[&](int){editBusiness(&dialog,doc,section,{});});
    if(section.startsWith("ACTUAL") || section.startsWith("SPACE_") ||
       section=="MATERIAL_DEMANDS" || section=="DELIVERIES" || section=="REQUIREMENTS")
        button("批量新增",[&](int){batchSite(&dialog,doc,section);});
    if(section=="DEPENDENCIES"){
        button("作业面串联",[&](int){sequenceDialog(&dialog,doc);})->setObjectName("addWorkfaceSequence");
        button("一对多",[&](int){batchLinks(&dialog,doc,false);});
        button("多对一",[&](int){batchLinks(&dialog,doc,true);});
    }
    if(section=="PROCESSES")button("从 PFL 复制",[&](int){importProcesses(&dialog,doc);});
    if(section=="PROCESSES" || section=="ROUTES" || section=="WORK_STEPS")
        button("实例查询",[&](int i){
            if(i>=0)showInstances(&dialog,doc,section=="PROCESSES"?"process":section=="ROUTES"?"route":"step",entries[i].at.entity);
        });
    auto *edit=button("编辑",[&](int i){if(i>=0 && list->selectedItems().size()==1)editBusiness(&dialog,doc,section,entries[i]);});
    QObject::connect(list,&QTreeWidget::itemDoubleClicked,edit,&QPushButton::click);
    if(section=="RESOURCES")button("资源日历",[&](int i){if(i>=0)calendarEditor(&dialog,doc,entries[i].at.entity);});
    button("删除",[&](int i){
        if(i<0)return;
        if(section=="DEPENDENCIES" && list->selectedItems().size()>1){
            QVector<Change> changes;
            for(auto *item:list->selectedItems())changes.append(Change{entries[list->indexOfTopLevelItem(item)],{}});
            if(QMessageBox::question(&dialog,"批量删除",QString("删除 %1 条显式关系？").arg(changes.size()))==QMessageBox::Yes)
                checked(&dialog,doc.applyChanges(rev,changes));
            return;
        }
        auto r=entries[i];
        if(section=="ROUTES"){
            auto changes=doc.detachRoute(r.at.entity.toInt());
            QStringList details;
            for(const auto &change:changes)
                details<<(change.after?"解除引用 ":"删除 ")+change.before->at.section+" "+change.before->at.entity;
            QMessageBox prompt(QMessageBox::Warning,"删除路线",
                "删除路线和步骤，并清除相关备用路线及物流任务上的路线引用？保留现有任务、实绩、通道和显式运输关系。",
                QMessageBox::Yes|QMessageBox::Cancel,&dialog);
            prompt.setDefaultButton(QMessageBox::Cancel);
            prompt.setDetailedText(details.join("\n"));
            if(prompt.exec()==QMessageBox::Yes)checked(&dialog,doc.applyChanges(rev,changes));
            return;
        }
        if(section=="PROCESSES"){
            auto changes=doc.detachProcess(r.at.entity.toInt());
            QStringList impact;
            int detached=0;
            for(const auto &change:changes){
                if(change.after)++detached;
                impact<<(change.after?"解除引用 ":"删除 ")+change.before->at.section+" "+change.before->at.entity+" "+value(*change.before,"name");
            }
            QMessageBox prompt(QMessageBox::Warning,"删除工序",
                QString("删除 %1 及所属步骤和关系规则，解除 %2 个任务或事件的模板引用。继承关系将消失，任务、显式关系和实绩保留。")
                .arg(value(r,"name")).arg(detached),QMessageBox::Yes|QMessageBox::Cancel,&dialog);
            prompt.setDefaultButton(QMessageBox::Cancel);
            prompt.setDetailedText(impact.join("\n"));
            if(prompt.exec()==QMessageBox::Yes)checked(&dialog,doc.applyChanges(rev,changes));
            return;
        }
        QStringList refs;
        if(section=="RESOURCES")for(const auto &row:doc.records())if(row.at.section!=section)
            for(const auto &field:row.fields)if(!field.quoted && field.value==r.at.entity)
                refs<<row.at.section+" "+row.at.entity;
        if(!refs.empty()){QMessageBox::information(&dialog,"请先处理资源引用",refs.join("\n"));return;}
        if(QMessageBox::question(&dialog,"删除确认","删除"+titles.value(section)+" "+r.at.entity+" "+value(r,"name")+"？")!=QMessageBox::Yes)return;
        checked(&dialog,section=="TRADES"?doc.changeTrade(rev,value(r,"name"),{},{},0):doc.applyChanges(rev,{{r,{}}}));
    });
    auto *close=new QPushButton("关闭");
    layout->addWidget(new QLabel("确认的编辑已保留在内存中。请在主窗口保存工程。"));
    actions->addWidget(close);
    QObject::connect(close,&QPushButton::clicked,&dialog,&QDialog::accept);
    QObject::connect(filter,&QLineEdit::textChanged,&dialog,reload);
    reload();
    dialog.resize(820,510);
    dialog.exec();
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
namespace pf::ui {
void splitFaces(QWidget *parent,text::ProjectDocument &doc,int id){
    auto input=doc.snapshot();
    if(!input || !input->model.availableResources)return;
    auto rev=doc.revision();
    Form form(parent,"按作业面拆分");
    QSet<int> existing;
    for(const auto &a:input->model.tasks)if(a.parentId==id)
        for(auto q:a.requirements)existing.insert(q.resourceId);
    auto *table=new QTableWidget(0,2);
    table->setHorizontalHeaderLabels({"作业面","每面分钟（0 跳过）"});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->setMinimumHeight(300);
    QMap<int,QSpinBox *> durations;
    for(const auto &r:*input->model.availableResources)if(r.enabled && r.servesAsWorkface()){
        int i=table->rowCount();
        table->insertRow(i);
        auto *item=new QTableWidgetItem(text::resourceId(r)+" "+r.name);
        item->setFlags(Qt::ItemIsEnabled|Qt::ItemIsSelectable);
        table->setItem(i,0,item);
        auto *spin=new QSpinBox;
        spin->setRange(0,INT_MAX);
        if(existing.contains(r.id)){
            spin->setSpecialValueText("已有子任务");
            spin->setEnabled(false);
        }
        table->setCellWidget(i,1,spin);
        durations[r.id]=spin;
    }
    form.row("",table);
    auto *all=new QSpinBox;
    all->setRange(0,INT_MAX);
    form.row("统一分钟",all);
    QObject::connect(all,&QSpinBox::valueChanged,&form,[&](int minutes){
        for(auto *spin:durations)if(spin->isEnabled())spin->setValue(minutes);
    });
    for(const auto &d:input->model.dependencies){
        if(d.predecessor==id)form.row("末项接续",new QLabel("→ "+QString::number(d.successor)));
        if(d.successor==id)form.row("首项承接",new QLabel(QString::number(d.predecessor)+" →"));
    }
    if(!form.submit() || rev!=doc.revision())return;
    QMap<int,int> minutes;
    for(auto [face,spin]:durations.asKeyValueRange())if(spin->value())minutes[face]=spin->value();
    if(!minutes.empty())checked(parent,doc.split(id,minutes));
}
void flowFaces(QWidget *parent,text::ProjectDocument &doc,int id){
    auto input=doc.snapshot();
    if(!input || !input->model.availableResources)return;
    auto rev=doc.revision();
    QMap<int,QString> names;
    for(const auto &r:*input->model.availableResources)if(r.enabled && r.servesAsWorkface())
        names[r.id]=text::resourceId(r)+" "+r.name;
    QMap<int,QMap<int,int>> byParent;
    for(const auto &a:input->model.tasks)if(a.parentId)
        for(auto q:a.requirements)if(names.contains(q.resourceId))byParent[*a.parentId][q.resourceId]=a.id;
    Form form(parent,"作业面流水");
    auto *target=new QComboBox;
    target->setEditable(true);
    target->setInsertPolicy(QComboBox::NoInsert);
    for(const auto &a:input->model.tasks)if(a.id!=id && byParent.contains(a.id))
        target->addItem(text::activityId(a)+" "+a.name,a.id);
    form.row("后继汇总",target);
    auto *lag=new QSpinBox;
    lag->setMaximum(3650000);
    form.row("间隔自然日",lag);
    auto *preview=new QListWidget;
    form.row("共同作业面",preview);
    auto show=[&]{
        preview->clear();
        auto right=byParent.value(target->currentData().toInt());
        for(auto [face,left]:byParent[id].asKeyValueRange())if(right.contains(face))
            preview->addItem(names[face]+QString("   T%1 → T%2").arg(left).arg(right[face]));
    };
    QObject::connect(target,&QComboBox::currentIndexChanged,&form,show);
    show();
    if(form.submit() && rev==doc.revision() && target->currentText()==target->itemText(target->currentIndex()))
        checked(parent,doc.flow(id,target->currentData().toInt(),lag->value()));
}
}
