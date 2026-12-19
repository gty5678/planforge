#include "pfl_form_p.h"
#include "pfl_tools.h"
#include <QCloseEvent>
#include <QIntValidator>
#include <QRegularExpression>
#include <QSignalBlocker>
#include <memory>

namespace pf::ui {
using namespace forms;
void projectSettings(QWidget *parent,ProjectDocument &doc,SettingsPage page,QDate calendarFocus){
    auto input=doc.snapshot();
    if(!input)return;
    auto rev=doc.revision();
    Record settings;
    auto source=doc.records();
    for(const auto &r:source)if(r.at.section=="PROJECT" || r.at.section=="CALENDAR")
        settings.fields.insert(r.fields);

    const auto original=settings;
    Form form(parent,page==SettingsPage::Basic?"项目基本信息":page==SettingsPage::Progress?"现场进度设置":
                     page==SettingsPage::Schedule?"排程设置":"项目日历");
    auto changesForSettings=[&](QVector<Change> &changes){
        auto remaining=settings.fields;
        for(const auto &r:source)if(r.at.section=="PROJECT" || r.at.section=="CALENDAR"){
            auto next=r;
            bool modified=false;
            for(auto key:r.fields.keys()){
                modified|=!settings.fields.contains(key) || value(settings,key)!=value(r,key);
                remaining.remove(key);
                if(settings.fields.contains(key))next.fields[key]=settings.fields.value(key);
                else next.fields.remove(key);
            }
            if(!modified)continue;
            if(next.fields.empty())changes.append(Change{r,{}});
            else changes.append(Change{r,next});
        }
        for(auto [key,f]:remaining.asKeyValueRange()){
            Record r;
            r.at.section=QStringList{"sessions","workdays","ignore_noise"}.contains(key)?"CALENDAR":"PROJECT";
            r.fields[key]=f;
            changes.append(Change{{},r});
        }
    };
    auto save=[&]{
        QVector<Change> changes;
        changesForSettings(changes);
        if(changes.empty() || checked(parent,doc.applyChanges(rev,changes)) || rev!=doc.revision())return true;
        settings=original;
        return false;
    };
    auto dateField=[&](QString key,QString label){
        auto *date=new QDateEdit;
        date->setObjectName(key);
        date->setCalendarPopup(true);
        date->setDisplayFormat("yyyy-MM-dd");
        date->setDateRange(QDate(1,1,1),QDate(9999,12,31));
        bool enabled=settings.fields.contains(key);
        date->setDate(enabled?QDate::fromString(value(settings,key),Qt::ISODate):input->model.projectStart.date());
        auto *check=new QCheckBox("指定");
        check->setChecked(enabled);
        date->setEnabled(enabled);
        QObject::connect(check,&QCheckBox::toggled,date,&QWidget::setEnabled);
        auto *panel=new QWidget;
        auto *row=new QHBoxLayout(panel);
        row->setContentsMargins(0,0,0,0);
        row->addWidget(check);row->addWidget(date,1);
        form.row(label,panel);
        return [=,&settings]{put(settings,key,check->isChecked()?date->date().toString(Qt::ISODate):QString());};
    };
    if(page==SettingsPage::Basic){
        form.line(settings,"name","工程名称",true);
        auto *start=new QDateTimeEdit;
        start->setTimeZone(input->model.projectStart.timeZone());
        start->setDateTime(input->model.projectStart);
        start->setObjectName("projectStart");
        start->setDisplayFormat("yyyy-MM-dd HH:mm:ss.zzz");
        start->setCalendarPopup(true);
        form.row("开工时刻",start);
        auto finish=dateField("required_finish","要求完工");
        form.row("",new QLabel("用于评价完工偏差，不作为排程硬约束。"));
        while(form.submit()){
            finish();
            if(start->dateTime()!=input->model.projectStart)put(settings,"start",timestamp(start->dateTime()));
            if(save())break;
        }
    }else if(page==SettingsPage::Progress){
        auto date=dateField("data_date","数据日期（实绩截止日）");
        form.row("",new QLabel("记录实绩的截止日期。计划基线由排程菜单单独设置。"));
        while(form.submit()){date();if(save())break;}
    }else if(page==SettingsPage::Schedule){
        form.choice(settings,"objective","优化目标",{"stable","earliest","continuity"},"stable");
        form.choice(settings,"resource_leveling","资源平衡",{"delay","allow_overload"},"delay");
        auto *hours=new QDoubleSpinBox;
        hours->setObjectName("crew_max_daily_hours");
        hours->setDecimals(6);
        hours->setRange(0,24);
        hours->setSingleStep(0.5);
        hours->setSpecialValueText("无限制");
        hours->setValue(input->options.crewMaxDailyHours.value_or(0));
        double originalHours=hours->value();
        form.row("班组每日工时上限（小时）",hours);
        auto *streak=new QSpinBox;
        streak->setObjectName("crew_max_consecutive_days");
        streak->setRange(0,INT_MAX);
        streak->setSpecialValueText("无限制");
        int originalDays=value(settings,"crew_max_consecutive_days").toInt();
        streak->setValue(originalDays);
        form.row("连续工作天数",streak);
        while(form.submit()){
            if(hours->value()!=originalHours)put(settings,"crew_max_daily_hours",hours->value()==0?QString("none"):QString::number(hours->value(),'g',12));
            if(streak->value()!=originalDays)put(settings,"crew_max_consecutive_days",QString::number(streak->value()));
            if(save())break;
        }
    }else{
        QString weekdays="Mon,Tue,Wed,Thu,Fri";
        form.choice(settings,"workdays","工作日",{weekdays,weekdays+",Sat,Sun"},weekdays);
        QStringList sessions;
        for(auto [a,b]:input->model.calendar.sessions)sessions<<a.toString("HH:mm")+"-"+b.toString("HH:mm");
        auto *shifts=new QTableWidget(0,2);
        shifts->setObjectName("sessions");
        shifts->setHorizontalHeaderLabels({"开始","结束"});
        shifts->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        shifts->setMinimumHeight(136);
        form.row("有效班次",shifts);
        auto *total=new QLabel;
        auto read=[&]{
            QStringList parts;
            for(int i=0;i<shifts->rowCount();++i){
                auto time=[&](int c){return static_cast<QTimeEdit *>(shifts->cellWidget(i,c))->time().toString("HH:mm");};
                parts<<time(0)+"-"+time(1);
            }
            parts.sort();
            return parts;
        };
        auto validate=[&]{
            int minutes=0;
            QTime previous;
            auto parts=read();
            for(auto part:parts){
                auto a=QTime::fromString(part.left(5),"HH:mm"),b=QTime::fromString(part.right(5),"HH:mm");
                if(a>=b || a<previous){total->setText("班次重叠、逆序或跨午夜，请调整");return false;}
                minutes+=a.secsTo(b)/60;
                previous=b;
            }
            total->setText(minutes?parts.join("，")+QString(" · 共 %1 分钟").arg(minutes):"至少需要一个班次");
            return minutes>0;
        };
        auto append=[&](QTime a,QTime b){
            int row=shifts->rowCount();
            shifts->insertRow(row);
            for(int c=0;c<2;++c){
                auto *time=new QTimeEdit(c?b:a);
                time->setDisplayFormat("HH:mm");
                shifts->setCellWidget(row,c,time);
                QObject::connect(time,&QTimeEdit::timeChanged,shifts,validate);
            }
            shifts->setCurrentCell(row,0);
            validate();
        };
        for(auto [a,b]:input->model.calendar.sessions)append(a,b);
        auto *controls=new QWidget;
        auto *bar=new QHBoxLayout(controls);
        bar->setContentsMargins(0,0,0,0);
        auto action=[&](QString text,auto fn){
            auto *b=new QPushButton(text);
            bar->addWidget(b);
            QObject::connect(b,&QPushButton::clicked,shifts,fn);
        };
        action("新增",[&]{append({8,0},{12,0});});
        action("删除",[&]{shifts->removeRow(shifts->currentRow());validate();});
        action("午间",[&]{append({12,0},{13,0});});
        action("夜间",[&]{append({19,0},{21,0});});
        action("排序",[&]{
            auto parts=read();
            shifts->setRowCount(0);
            for(auto part:parts)append(QTime::fromString(part.left(5),"HH:mm"),QTime::fromString(part.right(5),"HH:mm"));
        });
        form.row("",controls);
        total->setWordWrap(true);
        form.row("生效预览",total);
        form.resize(640,740);
        form.flag(settings,"ignore_noise","忽略噪音限制");
        auto *regular=form.findChild<QScrollArea *>();
        calendarDialog(parent,doc,{},regular,[&](QVector<Change> &changes){
            if(!validate())return false;
            settings=original;
            form.readFields();
            if(read()!=sessions)put(settings,"sessions",read().join(','));
            changesForSettings(changes);
            return true;
        },calendarFocus);
    }
}
namespace forms {
static QStringList executionRows(const ProjectDocument &doc){
    QStringList rows;
    for(const auto &r:doc.records()){
        if(r.at.section!="ACTUALS" && r.at.section!="ACTUAL_WORK" && r.at.section!="ACTUAL_OCCUPANCY")continue;
        QStringList fields{r.at.section};
        for(auto [key,field]:r.fields.asKeyValueRange())fields<<key+"="+field.value;
        rows<<fields.join(" ");
    }
    return rows;
}
bool confirmExecution(QWidget *parent,const ProjectDocument &doc,const ProjectDocument &draft){
    const auto prior=doc.snapshot()->options.statusDate,date=draft.snapshot()->options.statusDate;
    auto before=executionRows(doc),after=executionRows(draft);
    if(before==after && prior==date)return true;
    if(!date.isValid()){
        QMessageBox::warning(parent,"请确认工程数据日期","请在施工实绩中设置数据日期。全工程从当天第一工作时段开始预测，休息日不顺移。");
        return false;
    }
    QMessageBox confirm(QMessageBox::Question,"核对施工实绩",
        QString("工程数据日期 %1 → %2，按当日 %3 分界。应用后需重新计算全工程预测。\n核对实际起止、完成量、实际班组及资源占用。人工剩余分钟优先于工程量推算。")
        .arg(prior.isValid()?prior.toString(Qt::ISODate):"未设置",date.toString(Qt::ISODate),
             draft.snapshot()->model.calendar.sessions.first().first.toString("HH:mm")),
        QMessageBox::Ok|QMessageBox::Cancel,parent);
    confirm.setObjectName("executionPreview");
    QStringList details;
    QMap<QString,int> counts;
    for(const auto &row:after)++counts[row];
    for(const auto &row:before)--counts[row];
    for(auto [row,count]:counts.asKeyValueRange())if(count)details<<(count>0?"提交 ":"原记录 ")+row;
    previewDiff(confirm,doc.bytes(),draft.bytes(),details);
    confirm.setDefaultButton(QMessageBox::Cancel);
    return confirm.exec()==QMessageBox::Ok;
}
bool submitRecords(QWidget *parent,ProjectDocument &doc,quint64 rev,QVector<Change> changes){
    const bool actual=std::any_of(changes.cbegin(),changes.cend(),[](const Change &c){
        const auto &s=(c.after?c.after:c.before)->at.section;
        return s=="ACTUALS" || s=="ACTUAL_WORK" || s=="ACTUAL_OCCUPANCY";
    });
    if(!actual)return checked(parent,doc.applyChanges(rev,changes));
    auto draft=doc.candidate();
    if(!doc.snapshot()->options.statusDate.isValid()){
        Form f(parent,"确认工程数据日期");
        f.setObjectName("executionDate");
        auto *date=new QDateEdit(doc.snapshot()->model.projectStart.date());
        date->setCalendarPopup(true);date->setDisplayFormat("yyyy-MM-dd");
        f.row("当日首班开始为界，休息日不顺移",date);
        if(!f.submit())return false;
        Record r;r.at.section="PROJECT";put(r,"data_date",date->date().toString(Qt::ISODate));
        changes.append(Change{{},r});
    }
    if(doc.revision()!=rev || doc.changedOnDisk()){
        QMessageBox::warning(parent,"提交已取消","工程已变化，请重新核对。");
        return false;
    }
    if(!checked(parent,draft.applyChanges(rev,changes)))return false;
    if(!confirmExecution(parent,doc,draft))return false;
    if(doc.changedOnDisk() || rev!=doc.revision()){
        QMessageBox::warning(parent,"提交已取消","工程已变化，请重新核对。");
        return false;
    }
    return checked(parent,doc.commitCandidate(rev,draft,"施工实绩"));
}
// A displayed date is only a suggestion until the user checks “记录”.
static void actualTimeRules(Form &form,QDateTime boundary={}){
    auto *ok=form.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
    auto *hint=new QLabel;
    hint->setObjectName("actualTimeHint");
    hint->setWordWrap(true);
    form.row("",hint);
    auto *status=form.findChild<QComboBox *>("status");
    auto *start=form.findChild<QCheckBox *>("startEnabled");
    auto *finish=form.findChild<QCheckBox *>("finishEnabled");
    auto *resume=form.findChild<QCheckBox *>("resumeEnabled");
    auto *time=form.findChild<QCheckBox *>("timeEnabled");
    auto *begin=form.findChild<QDateTimeEdit *>("start");
    auto *end=form.findChild<QDateTimeEdit *>("finish");
    auto *resumeEdit=form.findChild<QDateTimeEdit *>("resume");
    auto *completedEdit=form.findChild<QLineEdit *>("completed");
    auto *remainingEdit=form.findChild<QLineEdit *>("remaining_minutes");
    auto *crewBox=form.findChild<QComboBox *>("crew");
    auto refreshVisibility=[&form,status,start,finish,resume,time,begin,end,resumeEdit,completedEdit,remainingEdit,crewBox]{
        if(time){
            form.setRowVisible(time,true);
            return;
        }
        if(!status)return;
        const auto state=status->currentData().toString();
        const bool activeState=state=="in_progress"||state=="suspended";
        const bool started=activeState||state=="completed";
        const bool completed=state=="completed";
        const bool cancelled=state=="cancelled";
        if(start)form.setRowVisible(start,started||cancelled||start->isChecked());
        if(finish)form.setRowVisible(finish,completed||finish->isChecked());
        if(resume)form.setRowVisible(resume,state=="suspended"||resume->isChecked());
        if(completedEdit)form.setRowVisible(completedEdit,activeState||completed||!completedEdit->text().trimmed().isEmpty());
        if(remainingEdit)form.setRowVisible(remainingEdit,activeState||!remainingEdit->text().trimmed().isEmpty());
        if(crewBox)form.setRowVisible(crewBox,activeState||completed||!crewBox->currentData().toString().isEmpty());
    };
    auto update=[=,&form]{
        QString error;
        if(time){
            time->setText("记录（必填）");
            if(!time->isChecked())error="请记录实际消耗时刻。";
        }else{
            const auto state=status?status->currentData().toString():QString();
            const bool completed=state=="completed";
            const bool activeState=state=="in_progress"||state=="suspended";
            const bool requireStart=!status || completed || activeState;
            const bool requireFinish=!status || completed;
            auto configure=[](QCheckBox *box,bool allowed,bool required){
                box->setEnabled(allowed || box->isChecked());
                box->setText(required?"记录（必填）":"记录");
            };
            configure(start,requireStart || state=="cancelled",requireStart);
            configure(finish,requireFinish,requireFinish);
            if(resume)configure(resume,state=="suspended",false);
            QStringList incompatible;
            if(!requireStart && state!="cancelled" && start->isChecked())incompatible<<"实际开始";
            if(!requireFinish && finish->isChecked())incompatible<<"实际结束";
            if(resume && state!="suspended" && resume->isChecked())incompatible<<"复工时刻";
            if(!incompatible.isEmpty())error="当前状态不允许以下记录，请核实后手动取消勾选或恢复状态："+incompatible.join("、");
            else if(requireStart && !start->isChecked())error="请记录实际开始时间。";
            else if(requireFinish && !finish->isChecked())error="请记录实际结束时间。";
            else if(requireFinish && end->dateTime()<begin->dateTime())error="实际结束不能早于实际开始。";
            else if(resume && state=="suspended" && resume->isChecked() && resumeEdit && resumeEdit->dateTime()<begin->dateTime())
                error="预计复工不能早于实际开始。";
            else if(boundary.isValid() && ((start->isChecked()&&begin->dateTime()>boundary)||(finish->isChecked()&&end->dateTime()>boundary)))
                error="实绩晚于基准时刻。";
            else if(remainingEdit){
                const auto text=remainingEdit->text().trimmed();
                if(!text.isEmpty()){
                    bool okInt=false;const int v=text.toInt(&okInt);
                    if(!okInt||v<=0)error="人工剩余分钟仅在施或暂停时可填大于 0 的整数。";
                    else if(!activeState)error="人工剩余分钟仅在施或暂停时可填。";
                }
            }
            if(error.isEmpty()&&completedEdit && !completedEdit->text().trimmed().isEmpty()){
                bool okNum=false;QLocale::c().toDouble(completedEdit->text().trimmed(),&okNum);
                if(!okNum)error="完成量须为空或有效数字。";
            }
        }
        refreshVisibility();
        hint->setText(error);
        ok->setEnabled(error.isEmpty());
    };
    if(status)QObject::connect(status,&QComboBox::currentIndexChanged,&form,update);
    for(auto *box:{start,finish,time,resume})if(box)QObject::connect(box,&QCheckBox::toggled,&form,update);
    for(auto *edit:{begin,end,resumeEdit})if(edit)QObject::connect(edit,&QDateTimeEdit::dateTimeChanged,&form,update);
    if(completedEdit)QObject::connect(completedEdit,&QLineEdit::textChanged,&form,update);
    if(remainingEdit)QObject::connect(remainingEdit,&QLineEdit::textChanged,&form,update);
    if(crewBox)QObject::connect(crewBox,&QComboBox::currentIndexChanged,&form,update);
    update();
}
void editBusiness(QWidget *parent,ProjectDocument &doc,QString section,std::optional<Record> original,QVector<Change> *batch,QString owner,bool incoming,bool readOnly,bool receive,const BusinessContext &context){
    auto rev=doc.revision();
    auto source=doc.records();
    auto r=original.value_or(Record{});
    r.at.section=section;
    if(receive){
        if(!original || section!="DELIVERIES" || value(r,"status")!="expected")return;
        put(r,"status","received");
        r.fields.remove("time");
    }
    const bool idOwned=QStringList{"SPACE_STATE","DELIVERIES","ACTUALS","ACTUAL_WORK","ACTUAL_OCCUPANCY","MATERIAL_DEMANDS",
        "ACTUAL_CONSUMPTION","SPACE_EFFECTS","SPACE_CONDITIONS"}.contains(section);
    if(!owner.isEmpty() && section=="DEPENDENCIES"){
        if(!original)put(r,incoming?"@to":"@id",owner);
    }else if(!owner.isEmpty() && idOwned){
        if(!original)put(r,"@id",owner);
    }else if(!owner.isEmpty()){
        if(section=="STEP_LINKS")source.removeIf([&](const Record &step){
            return step.at.section=="WORK_STEPS" && value(step,"process")!=owner;
        });
        if(!original && section!="STEP_LINKS")
            put(r,section=="WORK_STEPS"?"process":section=="ROUTE_STEPS"?"route":"from",owner);
    }
    auto id=QString::number(doc.nextId(section));
    Form f(parent,titles.value(section));
    auto name=[&]{return f.line(r,"name","名称",true);};
    auto notes=[&]{f.line(r,"notes","备注",true);};
    auto order=[&]{f.line(r,"sort_order","排序");};
    auto trade=[&]{f.line(r,"trade","默认工种",true,"杂工");};
    auto ref=[&](QString field,QString label,QString type){return f.reference(r,field,label,source,{type});};
    QString locked;
    if(!owner.isEmpty() && section=="DEPENDENCIES"){
        locked=value(r,"@to")==owner?"@to":"@id";
        if(value(r,locked)!=owner)return;
    }else if(!owner.isEmpty() && idOwned){
        locked="@id";
        if(value(r,"@id")!=owner)return;
    }
    auto taskReference=[&](QString key,QString label){
        auto *box=f.reference(r,key,label,source,section=="DEPENDENCIES"?QStringList{"TASKS","EVENTS"}:QStringList{"TASKS"});
        if(locked.isEmpty())return;
        box->setEditable(false);
        if(key==locked){
            box->setEnabled(false);
            return;
        }
        QSet<QString> summaries;
        for(const auto &row:source)if(row.at.section=="TASKS")summaries.insert(value(row,"parent"));
        for(int i=box->count()-1;i>0;--i){
            auto endpoint=box->itemData(i).toString();
            if(endpoint==owner || summaries.contains(endpoint))box->removeItem(i);
        }
    };
    auto link=[&]{
        f.line(r,"lag_days","间隔天数",false,"0");
        f.choice(r,"calendar","间隔日历",{"calendar_day","workday"},"calendar_day");
        f.choice(r,"category","类别",{"process","material","drawing","inspection","handover","legal","logistics"},"process");
    };
    auto span=[&]{
        f.dateTime(r,"start","实际开始",true);
        f.dateTime(r,"finish","实际结束",true);
    };
    std::optional<Record> accessBefore;
    Record access;
    access.at.section="RESOURCES";
    if(section=="TRADES"){
        auto old=value(r,"name");
        name();
        auto *color=f.line(r,"color","颜色",true);
        auto *pick=new QPushButton("选择颜色");
        f.row("",pick);
        auto *swatch=new QLabel;
        swatch->setObjectName("tradeColorPreview");
        swatch->setFixedHeight(18);
        auto refreshSwatch=[swatch,color]{
            QColor value(color->text());
            swatch->setStyleSheet(value.isValid()?"background:"+value.name()+";border:1px solid #888;":QString());
            swatch->setToolTip(value.isValid()?value.name():QStringLiteral("颜色无效"));
        };
        QObject::connect(color,&QLineEdit::textChanged,&f,refreshSwatch);
        refreshSwatch();
        f.row("颜色预览",swatch);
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
        QStringList allowed=context.allowedResourceTypes;
        if(allowed.isEmpty())allowed={"crew","equipment","access","workface","inspector","resource"};
        QString fixedType=original?value(r,"type"):QString();
        QString defaultType=fixedType;
        if(!original){
            defaultType=context.defaultResourceType;
            if(defaultType.isEmpty() || !allowed.contains(defaultType))
                defaultType=allowed.contains("equipment")?QStringLiteral("equipment"):allowed.value(0);
            if(!allowed.isEmpty() && !allowed.contains(defaultType))allowed.prepend(defaultType);
            put(r,"type",defaultType);
        }
        QComboBox *typeBox=nullptr;
        if(!original){
            typeBox=new QComboBox;
            typeBox->setObjectName("type");
            for(const QString &key:{"crew","equipment","access","workface","inspector","resource"})
                if(allowed.contains(key))typeBox->addItem(displayValue(key),key);
            typeBox->setCurrentIndex(std::max(0,typeBox->findData(defaultType)));
            f.row("类别",typeBox);
            f.addCollector([&r,typeBox]{put(r,"type",typeBox->currentData().toString());});
        }else f.row("类别",new QLabel(displayValue(fixedType)));
        auto currentType=[typeBox,fixedType]{
            return typeBox?typeBox->currentData().toString():fixedType;
        };
        auto *capacityEdit=new QLineEdit;
        capacityEdit->setObjectName("capacity");
        capacityEdit->setPlaceholderText("1");
        const QString initialCapacityText=original
            ?(original->fields.contains("capacity")?value(*original,"capacity"):QStringLiteral("1"))
            :QStringLiteral("1");
        capacityEdit->setText(initialCapacityText);
        f.row("容量",capacityEdit);
        f.addCollector([&r,capacityEdit,initialCapacityText]{
            const QString text=capacityEdit->text();
            if(text==initialCapacityText)return;
            put(r,"capacity",text);
        });
        auto *skills=f.line(r,"skills","班组技能",true,"多个工种用英文逗号分隔");
        auto *crewDemand=f.line(r,"crew_demand","班组需求量");
        f.setApplicable(skills,[currentType]{return currentType()=="crew";});
        f.setApplicable(crewDemand,[currentType]{return currentType()=="crew";});
        auto *more=new QCheckBox("更多设置（日期范围、启停事件、作业面）");
        more->setObjectName("resourceMoreSettings");
        f.row("",more);
        auto *optionsSummary=new QLabel;
        optionsSummary->setObjectName("resourceOptionsSummary");
        optionsSummary->setWordWrap(true);optionsSummary->setTextFormat(Qt::PlainText);
        f.row("",optionsSummary);
        auto *availableFrom=f.line(r,"available_from","启用日期",false,"yyyy-MM-dd");
        auto *availableUntil=f.line(r,"available_until","停用日期",false,"yyyy-MM-dd");
        auto *activation=f.reference(r,"activation","启用事件",source,{"EVENTS"});
        auto *deactivation=f.reference(r,"deactivation","停用事件",source,{"EVENTS"});
        auto *isWorkface=f.flag(r,"is_workface","兼作作业面");
        f.setApplicable(isWorkface,[currentType]{return currentType()=="access";});
        QList<QWidget *> optionalRows{availableFrom,availableUntil,activation,deactivation,isWorkface};
        for(auto *w:optionalRows)f.setRowVisible(w,false);
        auto refreshOptional=[&f,optionalRows,more,availableFrom,availableUntil,activation,deactivation,isWorkface,optionsSummary]{
            for(auto *w:optionalRows)f.setRowVisible(w,more->isChecked());
            QStringList parts;
            if(!availableFrom->text().trimmed().isEmpty())parts<<"启用日期 "+availableFrom->text().trimmed();
            if(!availableUntil->text().trimmed().isEmpty())parts<<"停用日期 "+availableUntil->text().trimmed();
            if(activation->currentIndex()>0)parts<<"启用事件 "+activation->currentText();
            if(deactivation->currentIndex()>0)parts<<"停用事件 "+deactivation->currentText();
            if(isWorkface->isChecked())parts<<"兼作作业面";
            optionsSummary->setText(parts.join("；"));
            optionsSummary->setVisible(!more->isChecked() && !parts.isEmpty());
        };
        QObject::connect(more,&QCheckBox::toggled,&f,refreshOptional);
        QObject::connect(activation,&QComboBox::currentIndexChanged,&f,refreshOptional);
        QObject::connect(deactivation,&QComboBox::currentIndexChanged,&f,refreshOptional);
        QObject::connect(isWorkface,&QCheckBox::toggled,&f,refreshOptional);
        QObject::connect(availableFrom,&QLineEdit::textChanged,&f,refreshOptional);
        QObject::connect(availableUntil,&QLineEdit::textChanged,&f,refreshOptional);
        auto refreshType=[&f,skills,crewDemand,isWorkface,currentType]{
            const QString type=currentType();
            f.setRowVisible(skills,type=="crew");
            f.setRowVisible(crewDemand,type=="crew");
            f.setRowVisible(isWorkface,type=="access");
        };
        if(typeBox)QObject::connect(typeBox,&QComboBox::currentIndexChanged,&f,
            [&f,original,currentType,skills,parent,refreshType,refreshOptional]{
            if(!original && currentType()=="crew" && skills->text().isEmpty()){
                if(auto *trade=parent?parent->findChild<QComboBox *>("taskTrade"):nullptr)
                    skills->setText(trade->currentText());
            }
            refreshType();
            refreshOptional();
        });
        refreshType();
        refreshOptional();
        f.flag(r,"enabled","启用",true);
        notes();
    }else if(section=="DEPENDENCIES"){
        taskReference("@id","前置");
        taskReference("@to","后继");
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
        }else{
            for(const auto &row:source)if(row.at.section=="RESOURCES" && row.at.entity==value(r,"resource")){
                accessBefore=row;
                access=row;
                f.row("关联通道",new QLabel(row.at.entity+" "+value(row,"name")));
                f.line(access,"capacity","通道容量",false,"1");
                f.flag(access,"enabled","启用通道",true);
                f.line(access,"available_from","通道启用日期",false,"yyyy-MM-dd");
                f.line(access,"available_until","通道停用日期",false,"yyyy-MM-dd");
                f.reference(access,"activation","启用事件",source,{"EVENTS"});
                f.reference(access,"deactivation","停用事件",source,{"EVENTS"});
                break;
            }
        }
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
            if(!owner.isEmpty())route->currentIndexChanged(route->currentIndex());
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
        f.dateTime(r,"opening_at","期初时刻",false);
    }else if(section.startsWith("SPACE_")){
        if(section=="SPACE_STATE"){
            auto *space=ref("@id","空间","RESOURCES");
            if(locked=="@id"){space->setEditable(false);space->setEnabled(false);}
            f.line(r,"at","确认时刻");
        }else{
            auto *taskBox=f.reference(r,"@id","任务或事件",source,{"TASKS","EVENTS"});
            if(locked=="@id"){taskBox->setEditable(false);taskBox->setEnabled(false);}
            ref("@resource","空间","RESOURCES");
        }
        for(auto key:QStringList{"handed_over","accessible","restricted","protected","closed","accepted"})
            f.choice(r,key,displayValue(key),{"","true","false"});
        f.row("",new QLabel("每条规则只选一项属性。"));
    }else{
        if(section!="DELIVERIES")taskReference("@id","施工任务");
        if(section=="ACTUALS"){
            if(!original)put(r,"status","not_started");
            f.choice(r,"status","执行状态",{"unknown","not_started","in_progress","suspended","completed","cancelled"});
            span();
            f.dateTime(r,"resume","复工时刻",true);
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
                auto *occupancy=f.findChild<QComboBox *>("occupancy");
                auto *phase=f.line(r,"phase_minutes","阶段分钟");
                auto *release=ref("release","释放事件","EVENTS");
                auto phaseActive=[occupancy]{const auto m=occupancy->currentData().toString();return m=="start"||m=="finish";};
                auto releaseActive=[occupancy]{return occupancy->currentData().toString()=="until_release";};
                f.setApplicable(phase,phaseActive);
                f.setApplicable(release,releaseActive);
                auto sync=[&f,occupancy,phase,phaseActive,release,releaseActive]{
                    f.setRowVisible(phase,phaseActive());
                    f.setRowVisible(release,releaseActive());
                };
                QObject::connect(occupancy,&QComboBox::currentIndexChanged,&f,sync);
                sync();
                f.addCollector([&r,occupancy]{
                    const auto mode=occupancy->currentData().toString();
                    if(mode!="start"&&mode!="finish")r.fields.remove("phase_minutes");
                    if(mode!="until_release")r.fields.remove("release");
                });
            }
        }else{
            auto materialUnit=[&source](const QString &key){
                for(const auto &row:source)if(row.at.section=="MATERIALS" && row.at.entity==key)
                    return value(row,"unit");
                return QString();
            };
            auto *material=ref(section=="DELIVERIES"?"@id":"@material","材料","MATERIALS");
            if(locked=="@id"){material->setEditable(false);material->setEnabled(false);}
            f.line(r,"quantity","数量");
            auto *unitEdit=f.line(r,"unit","单位",true);
            auto *unitNotice=new QLabel;
            unitNotice->setObjectName("materialUnitNotice");
            unitNotice->setWordWrap(true);unitNotice->setTextFormat(Qt::PlainText);
            auto *restoreUnit=new QPushButton("恢复正确单位");
            restoreUnit->setObjectName("restoreMaterialUnit");restoreUnit->setAutoDefault(false);
            f.row("",unitNotice);
            f.row("",restoreUnit);
            auto currentMasterUnit=std::make_shared<QString>(materialUnit(material->currentData().toString()));
            auto refreshUnit=[materialUnit,material,unitEdit,unitNotice,restoreUnit]{
                const QString master=materialUnit(material->currentData().toString());
                const QString text=unitEdit->text().trimmed();
                const bool mismatch=!master.isEmpty() && !text.isEmpty() && text!=master;
                unitNotice->setText(mismatch?QStringLiteral("手工填写的单位与材料主数据不一致（应为 %1），请恢复或确认。").arg(master):QString());
                unitNotice->setVisible(mismatch);
                restoreUnit->setVisible(mismatch);
            };
            auto applyMaterialUnit=[materialUnit,material,unitEdit,refreshUnit,currentMasterUnit](bool force){
                const QString master=materialUnit(material->currentData().toString());
                const QString text=unitEdit->text().trimmed();
                const bool autoValue=text.isEmpty() || text==*currentMasterUnit;
                if(force || autoValue){
                    QSignalBlocker block(unitEdit);
                    unitEdit->setText(master);
                    unitEdit->setModified(false);
                }
                *currentMasterUnit=master;
                refreshUnit();
            };
            if(!original || unitEdit->text().trimmed().isEmpty())applyMaterialUnit(true);
            else refreshUnit();
            QObject::connect(material,&QComboBox::currentIndexChanged,&f,[applyMaterialUnit]{applyMaterialUnit(false);});
            QObject::connect(unitEdit,&QLineEdit::textChanged,&f,[refreshUnit]{refreshUnit();});
            QObject::connect(restoreUnit,&QPushButton::clicked,&f,[materialUnit,material,unitEdit,refreshUnit]{
                const QString master=materialUnit(material->currentData().toString());
                {QSignalBlocker block(unitEdit);unitEdit->setText(master);unitEdit->setModified(false);}
                refreshUnit();
            });
            QDateTimeEdit *timeEdit=nullptr;
            QCheckBox *timeEnable=nullptr;
            const bool hasTime=section=="ACTUAL_CONSUMPTION" || section=="DELIVERIES";
            if(hasTime){
                timeEdit=f.dateTime(r,"time",section=="ACTUAL_CONSUMPTION"?QStringLiteral("实际时刻"):QStringLiteral("预计/实收时刻"),true);
                timeEnable=f.findChild<QCheckBox *>("timeEnabled");
            }
            if(section=="DELIVERIES"){
                if(!original)put(r,"status","pending");
                f.choice(r,"status","到货状态",{"pending","expected","received"});
                auto *status=f.findChild<QComboBox *>("status");
                auto *basis=new QComboBox;
                basis->setObjectName("deliveryTimeBasis");
                basis->addItem("按预计时间","time");
                basis->addItem("按来源事件","source");
                const bool initialHasTime=!value(r,"time").isEmpty();
                const bool initialHasSource=!value(r,"source").isEmpty();
                basis->setCurrentIndex(basis->findData(!initialHasTime && initialHasSource?"source":"time"));
                f.row("预计依据",basis);
                auto *event=ref("source","来源事件","EVENTS");
                basis->setEnabled(false);
                f.setRowVisible(basis,false);
                if(receive){
                    f.setWindowTitle("转为实收");
                    for(auto *box:{event,material,status})box->setEnabled(false);
                }
                auto *preview=new QLabel;
                preview->setWordWrap(true);
                preview->setTextFormat(Qt::PlainText);
                f.row("",preview);
                auto effectiveStatus=[status]{return status->currentData().toString();};
                f.setApplicable(timeEdit,[effectiveStatus,basis]{
                    const QString state=effectiveStatus();
                    if(state=="pending")return false;
                    if(state=="expected")return basis->currentData().toString()=="time";
                    return true;
                });
                f.setApplicable(event,[effectiveStatus,basis]{
                    return !(effectiveStatus()=="expected" && basis->currentData().toString()=="time");
                });
                // Remove fields belonging to inactive branches after collection.
                f.addCollector([&r,effectiveStatus,basis]{
                    const QString state=effectiveStatus();
                    if(state=="pending")r.fields.remove("time");
                    else if(state=="expected"){
                        if(basis->currentData().toString()=="time")r.fields.remove("source");
                        else r.fields.remove("time");
                    }
                });
                auto boundary=[&doc]()->QDateTime{
                    const auto input=doc.snapshot();
                    if(!input || !input->options.statusDate.isValid())return {};
                    return pf::civil(input->options.statusDate,
                                     input->model.calendar.sessions.isEmpty()?QTime(0,0):input->model.calendar.sessions.first().first);
                };
                auto validate=[boundary,effectiveStatus,basis,event,timeEnable,timeEdit]()->QString{
                    const QString state=effectiveStatus();
                    if(state=="expected"){
                        if(basis->currentData().toString()=="time"){
                            if(!timeEnable->isChecked())return QStringLiteral("按预计时间到货必须填写预计时间。");
                        }else if(event->currentData().toString().trimmed().isEmpty()){
                            return QStringLiteral("按来源事件到货必须选择来源事件。");
                        }
                    }else if(state=="received"){
                        if(!timeEnable->isChecked())return QStringLiteral("实收必须填写实收时刻。");
                        const auto limit=boundary();
                        if(limit.isValid()){
                            auto dt=timeEdit->dateTime();
                            if(pf::civil(dt.date(),dt.time())>limit)
                                return QStringLiteral("实收时刻不得晚于有效基准 %1。").arg(limit.toString("yyyy-MM-dd HH:mm"));
                        }
                    }
                    return {};
                };
                auto *ok=f.findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
                auto update=[effectiveStatus,validate,basis,timeEdit,event,timeEnable,material,preview,ok,&source,&original,&f]{
                    const QString state=effectiveStatus();
                    QSignalBlocker b1(basis),b2(timeEdit),b3(event);
                    f.setRowVisible(basis,state=="expected");
                    basis->setEnabled(state=="expected");
                    const bool showTime=state=="expected"?basis->currentData().toString()=="time":state=="received";
                    f.setRowVisible(timeEdit,showTime);
                    f.setRowVisible(event,!(state=="expected" && basis->currentData().toString()=="time"));
                    const bool timeRequired=state=="received" || (state=="expected" && basis->currentData().toString()=="time");
                    if(timeEnable)timeEnable->setText(timeRequired?"记录（必填）":"记录（可选）");
                    const QString eventFailure=validate();
                    const auto key=event->currentData().toString();
                    QStringList successors;
                    bool duplicate=false;
                    for(const auto &row:source){
                        if(key.isEmpty())break;
                        if(row.at.section=="DEPENDENCIES" && value(row,"@id")==key)successors<<value(row,"@to");
                        if(row.at.section=="DELIVERIES" && value(row,"source")==key &&
                           value(row,"@id")==material->currentData().toString() &&
                           (!original || row.at.line!=original->at.line))duplicate=true;
                    }
                    QStringList lines;
                    if(!eventFailure.isEmpty())lines<<eventFailure;
                    else lines<<"预计到货按选定依据填写；实收必须填写实际时刻并保留来源事件（可选）。";
                    if(!successors.isEmpty())lines<<"保留 "+key+" → "+successors.join("、")+" 的 FS。如需解除，请在前后置关系中逐条选择。";
                    if(duplicate)lines<<"该事件已有同种材料的到货记录，新增会重复计量，请核实批次。";
                    preview->setText(lines.join('\n'));
                    preview->setStyleSheet(eventFailure.isEmpty()?QString():QStringLiteral("color:#b3261e;"));
                    if(ok)ok->setEnabled(eventFailure.isEmpty());
                };
                QObject::connect(status,&QComboBox::currentIndexChanged,&f,update);
                QObject::connect(basis,&QComboBox::currentIndexChanged,&f,update);
                QObject::connect(event,&QComboBox::currentIndexChanged,&f,update);
                QObject::connect(material,&QComboBox::currentIndexChanged,&f,update);
                if(timeEnable)QObject::connect(timeEnable,&QCheckBox::toggled,&f,update);
                if(timeEdit)QObject::connect(timeEdit,&QDateTimeEdit::dateTimeChanged,&f,update);
                update();
            }
        }
    }
    if(section.startsWith("ACTUAL")){
        QDateTime boundary;
        if(const auto input=doc.snapshot(); input && input->options.statusDate.isValid())
            boundary=pf::civil(input->options.statusDate,
                input->model.calendar.sessions.isEmpty()?QTime(0,0):input->model.calendar.sessions.first().first);
        actualTimeRules(f,boundary);
    }
    if(readOnly){
        f.setWindowTitle(f.windowTitle()+" · "+r.at.entity+"（只读）");
        f.findChild<QScrollArea *>()->widget()->setEnabled(false);
        f.findChild<QDialogButtonBox *>()->setStandardButtons(QDialogButtonBox::Close);
        f.exec();
        return;
    }
    // Every submit starts from the record captured at the beginning of this edit
    // window; failed candidates never become the next baseline.
    const Record seed=r;
    f.prepareCandidate=[&]{r=seed;};
    while(f.submit()){
        if(!locked.isEmpty() && (value(r,locked)!=owner || rev!=doc.revision())){
            QMessageBox::warning(parent,"任务范围已变化","未提交，请重新选择任务。");
            return;
        }
        if(!original){
            if(section=="RESOURCES"){
                auto type=value(r,"type");
                put(r,"@id",(type=="crew"?"C":type=="equipment"?"E":type=="workface"?"S":"R")+id);
            }else if(section=="MATERIALS")put(r,"@id","M"+id);
            else if(QStringList{"PROCESSES","WORK_STEPS","STEP_LINKS","PROCESS_LINKS","PATH_NODES","PATH_SEGMENTS","ROUTES","ROUTE_STEPS"}.contains(section))
                put(r,"@id",id);
        }
        if(section=="RESOURCES" && original && value(*original,"enabled")!="false" &&
           value(r,"enabled")=="false" && !confirmDisable(parent,doc,r.at.entity))return;
        auto target=original;
        if(section=="REQUIREMENTS" && original){
            QStringList removed;
            if(original->fields.contains("phase_minutes") && !r.fields.contains("phase_minutes"))
                removed<<"phase_minutes="+value(*original,"phase_minutes");
            if(original->fields.contains("release") && !r.fields.contains("release"))
                removed<<"release="+value(*original,"release");
            if(!removed.isEmpty()){
                const auto oldMode=value(*original,"occupancy").isEmpty()?QString("full"):value(*original,"occupancy");
                const auto newMode=value(r,"occupancy").isEmpty()?QString("full"):value(r,"occupancy");
                QMessageBox box(QMessageBox::Question,"占用参数变更",
                    QString("占用方式 %1 → %2，保存后将移除 %3。确认保存？取消将保留原记录。")
                        .arg(displayValue(oldMode),displayValue(newMode),removed.join("、")),
                    QMessageBox::Yes|QMessageBox::Cancel,parent);
                box.setObjectName("requirementImpact");
                box.setDefaultButton(QMessageBox::Cancel);
                if(box.exec()!=QMessageBox::Yes)return;
            }
        }
        if(section=="DELIVERIES"){
            const auto event=value(r,"source"),material=value(r,"@id");
            QStringList successors;
            QVector<Record> matches;
            for(const auto &row:source){
                if(event.isEmpty())break;
                if(row.at.section=="DEPENDENCIES" && value(row,"@id")==event)successors<<value(row,"@to");
                if(row.at.section=="DELIVERIES" && value(row,"source")==event && value(row,"@id")==material)
                    matches.append(row);
            }
            if(!original && !matches.empty()){
                Form choice(parent,"同材料、同来源事件的到货记录");
                choice.setObjectName("deliveryChoice");
                auto *options=new QComboBox;
                options->setObjectName("deliveryMatches");
                options->addItem("新增独立批次，数量另计");
                for(const auto &row:matches)options->addItem(QString("更新第 %1 行 · %2 %3 %4 %5 %6")
                    .arg(row.at.line).arg(material,event,displayValue(value(row,"status")),value(row,"quantity")+value(row,"unit"),value(row,"time")));
                options->setCurrentIndex(-1);
                choice.row("请明确选择",options);
                if(!choice.submit() || options->currentIndex()<0)return;
                if(options->currentIndex()>0)target=matches.at(options->currentIndex()-1);
            }
            if(value(r,"status")=="received"){
                QMessageBox box(QMessageBox::Question,"核对实收",
                    QString("%1 %2 · 实收 %3 %4，时刻 %5\n来源 %6。保留所有 FS 后继 %7。\n%8")
                    .arg(material,target?QString("更新第 %1 行").arg(target->at.line):"独立新增",
                        value(r,"quantity"),value(r,"unit"),value(r,"time"),
                        event.isEmpty()?"无事件，无法匹配原预计批次":event,successors.join("、"),
                        target?"替换原数量 "+value(*target,"quantity")+"，不叠加原记录。":"此批单独入账，盘点时刻及以前的实收不重复增加余额。"),
                    QMessageBox::Ok|QMessageBox::Cancel,parent);
                box.setObjectName("receiptPreview");
                box.setDefaultButton(QMessageBox::Cancel);
                if(box.exec()!=QMessageBox::Ok)return;
            }
            if(doc.revision()!=rev || doc.changedOnDisk()){
                QMessageBox::warning(parent,"提交已取消","输入已变化，请重新核对到货记录。");return;
            }
        }
        QVector<Change> changes{{target,r}};
        if(!access.fields.isEmpty()){
            if(!accessBefore)put(access,"name",value(r,"name"),true);
            changes.append(Change{accessBefore,access});
        }
        if(batch){*batch+=changes;return;}
        if(section=="ACTUALS" || section=="ACTUAL_WORK" || section=="ACTUAL_OCCUPANCY"){
            submitRecords(parent,doc,rev,changes);
            return;
        }
        if(checked(parent,doc.applyChanges(rev,changes)) || rev!=doc.revision())break;
    }
}
void batchSite(QWidget *parent,ProjectDocument &doc,QString first){
    auto rev=doc.revision();
    QVector<Change> pending;
    struct BatchDialog:public QDialog{
        using QDialog::QDialog;
        std::function<bool()> confirmClose;
        void closeEvent(QCloseEvent *event) override{if(confirmClose && !confirmClose()){event->ignore();return;}QDialog::closeEvent(event);}
    };
    BatchDialog dialog(parent);
    dialog.confirmClose=[&]{if(pending.isEmpty())return true;return QMessageBox::question(&dialog,"批量草稿","放弃尚未提交的批量草稿？",QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Yes;};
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
        if(submitRecords(&dialog,doc,rev,pending))dialog.accept();
    });
    dialog.resize(760,480);
    dialog.exec();
}
}
}
