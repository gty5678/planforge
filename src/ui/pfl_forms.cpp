#include "pfl_form_p.h"
#include <QIntValidator>
#include <QRegularExpression>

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
    auto finish=dateField("required_finish","要求完工");
    auto baseline=dateField("data_date","基准日");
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
    form.row("每日工时上限",hours);
    auto *streak=new QSpinBox;
    streak->setRange(0,INT_MAX);
    streak->setSpecialValueText("无限制");
    int originalDays=value(settings,"crew_max_consecutive_days").toInt();
    streak->setValue(originalDays);
    form.row("连续工作天数",streak);
    QString weekdays="Mon,Tue,Wed,Thu,Fri";
    form.choice(settings,"workdays","工作日",{weekdays,weekdays+",Sat,Sun"},weekdays);
    QStringList sessions;
    for(auto [a,b]:input->model.calendar.sessions)sessions<<a.toString("HH:mm")+"-"+b.toString("HH:mm");
    auto *shifts=new QTableWidget(0,2);
    shifts->setObjectName("sessions");
    shifts->setHorizontalHeaderLabels({"开始","结束"});
    shifts->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    shifts->setFixedHeight(136);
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
    while(form.submit()){
        if(!validate())continue;
        finish();baseline();
        if(hours->value()!=originalHours)put(settings,"crew_max_daily_hours",hours->value()==0?QString("none"):QString::number(hours->value(),'g',12));
        if(streak->value()!=originalDays)put(settings,"crew_max_consecutive_days",QString::number(streak->value()));
        if(read()!=sessions)put(settings,"sessions",read().join(','));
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
namespace {
class CalendarDialog:public QDialog {
public:
    explicit CalendarDialog(QWidget *parent=nullptr):QDialog(parent){}
    std::function<void()> onSubmit;
    void accept() override {
        if(onSubmit)onSubmit();
        else QDialog::accept();
    }
};
QString calendarKey(QString section,QString id,QString date){
    return section+"\x1f"+id+"\x1f"+date;
}
}
void calendarEditor(QWidget *parent,ProjectDocument &doc,QString resource){
    auto input=doc.snapshot();
    if(!input)return;
    auto source=doc.records();
    const auto rev=doc.revision();
    const bool project=resource.isEmpty();
    const QString exceptionId=project?QString():resource;
    const QString exceptionSection=project?"CALENDAR_EXCEPTIONS":"RESOURCE_AVAILABILITY";
    const QString attendanceField=project?"working":"available";
    QMap<QString,Record> existing;
    for(const auto &r:source){
        const auto &s=r.at.section;
        if(s==exceptionSection || (!project && s=="RESOURCE_CAPACITY"))
            existing[calendarKey(s,value(r,"@id"),value(r,"@date"))]=r;
    }
    CalendarDialog dialog(parent);
    dialog.setWindowTitle(project?"项目日历":"资源日历 · "+resource);
    auto *layout=new QVBoxLayout(&dialog);
    auto *form=new QFormLayout;
    layout->addLayout(form);
    auto *month=new QCalendarWidget;
    month->setSelectedDate(input->model.projectStart.date());
    auto *dates=new QWidget;
    auto *pair=new QHBoxLayout(dates);
    pair->setContentsMargins(0,0,0,0);
    pair->addWidget(month);
    auto *modified=new QListWidget;
    modified->setObjectName("modifiedDates");
    modified->setMaximumWidth(150);
    modified->setToolTip("已修改日期，双击定位");
    for(const auto &r:existing)if(!modified->findItems(value(r,"@date"),Qt::MatchExactly).size())modified->addItem(value(r,"@date"));
    modified->sortItems();
    pair->addWidget(modified);
    form->addRow("选择日期",dates);
    auto locate=[=](QListWidgetItem *item){month->setSelectedDate(QDate::fromString(item->text(),Qt::ISODate));};
    QObject::connect(modified,&QListWidget::itemDoubleClicked,month,locate);
    for(const auto &r:source){
        if(r.at.section!=exceptionSection || value(r,"@id")!=exceptionId)continue;
        const auto date=QDate::fromString(value(r,"@date"),Qt::ISODate);
        if(!date.isValid())continue;
        QTextCharFormat style;
        style.setBackground(QColor(value(r,attendanceField)=="false"?"#ffd6d6":"#ccefe4"));
        month->setDateTextFormat(date,style);
    }
    auto *currentAttendance=new QLabel;
    currentAttendance->setObjectName("currentAttendance");
    form->addRow("当前日期出勤",currentAttendance);
    auto *currentCapacity=new QLabel;
    currentCapacity->setObjectName("currentCapacity");
    auto *currentNote=new QLabel;
    currentNote->setObjectName("currentNote");
    if(!project)form->addRow("当前日期容量",currentCapacity);
    form->addRow("当前日期备注",currentNote);

    auto *days=new QListWidget;
    days->setObjectName("batchDates");
    days->setSelectionMode(QAbstractItemView::ExtendedSelection);
    days->setMinimumHeight(96);
    form->addRow("批量日期",days);
    auto *add=new QPushButton("加入日期（可跨月）");
    auto *discard=new QPushButton("移除所选日期");
    auto *dateRow=new QWidget;
    auto *dateButtons=new QHBoxLayout(dateRow);
    dateButtons->setContentsMargins(0,0,0,0);
    dateButtons->addWidget(add);
    dateButtons->addWidget(discard);
    form->addRow("",dateRow);

    auto makeMode=[](QString name,QList<QPair<QString,QString>> entries){
        auto *box=new QComboBox;
        box->setObjectName(name);
        for(const auto &entry:entries)box->addItem(entry.first,entry.second);
        return box;
    };
    auto *attendanceMode=makeMode("calendarMode",{
        {"保持不变","keep"},{"设为上班","working"},{"设为休息","resting"},{"恢复默认","clear"}});
    form->addRow("出勤批量操作",attendanceMode);
    auto *capacityMode=makeMode("capacityMode",{{"保持不变","keep"},{"设为容量","set"},{"恢复默认","clear"}});
    auto *capacity=new QLineEdit;
    capacity->setObjectName("dailyCapacity");
    capacity->setValidator(new QIntValidator(1,INT_MAX,capacity));
    capacity->setPlaceholderText("正整数");
    if(!project){
        form->addRow("容量批量操作",capacityMode);
        form->addRow("每日容量",capacity);
    }else{
        capacityMode->setParent(&dialog);
        capacity->setParent(&dialog);
        capacityMode->hide();
        capacity->hide();
    }
    auto *noteMode=makeMode("noteMode",{{"保持不变","keep"},{"设置备注","set"},{"清空备注","clear"}});
    auto *note=new QLineEdit;
    note->setObjectName("calendarNote");
    note->setPlaceholderText("写入例外记录的名称；清空备注只移除名称");
    form->addRow("备注批量操作",noteMode);
    form->addRow("备注内容",note);
    auto *resetAll=new QPushButton("恢复出勤和容量默认");
    resetAll->setObjectName("resetAllDefaults");
    form->addRow("",resetAll);

    auto *summary=new QLabel;
    summary->setObjectName("batchSummary");
    summary->setWordWrap(true);
    summary->setMinimumHeight(76);
    summary->setAlignment(Qt::AlignTop|Qt::AlignLeft);
    layout->addWidget(summary);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("确定");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    layout->addWidget(buttons);

    auto selectedDays=[&]{
        QStringList result;
        for(int i=0;i<days->count();++i)result<<days->item(i)->text();
        return result;
    };
    auto updateCurrent=[&]{
        const auto day=month->selectedDate().toString(Qt::ISODate);
        const auto exception=existing.value(calendarKey(exceptionSection,exceptionId,day));
        if(exception.fields.isEmpty())
            currentAttendance->setText(project?"未设置（按项目规则）":"未设置（跟随项目日历）");
        else currentAttendance->setText(value(exception,attendanceField)=="true"?"上班":"休息");
        currentNote->setText(value(exception,"name").isEmpty()?"（无）":value(exception,"name"));
        if(!project){
            const auto capacityRecord=existing.value(calendarKey("RESOURCE_CAPACITY",resource,day));
            currentCapacity->setText(value(capacityRecord,"capacity").isEmpty()?"默认":value(capacityRecord,"capacity"));
        }
    };
    auto dataLabel=[](const QComboBox *box){
        return box->currentData().toString();
    };
    auto attendanceText=[&](QString data){
        if(data=="working")return QString("设为上班");
        if(data=="resting")return QString("设为休息");
        if(data=="clear")return QString("恢复默认");
        return QString("保持不变");
    };
    auto capacityText=[&](QString data){
        if(data=="set")return QString("设为 %1").arg(capacity->text().trimmed().isEmpty()?"（未填）":capacity->text().trimmed());
        if(data=="clear")return QString("恢复默认");
        return QString("保持不变");
    };
    auto noteText=[&](QString data){
        if(data=="set")return QString("设为“%1”").arg(note->text());
        if(data=="clear")return QString("清空备注");
        return QString("保持不变");
    };
    auto updateSummary=[&]{
        const auto list=selectedDays();
        QString text=QString("已选日期 %1 个").arg(list.size());
        if(list.isEmpty()){
            summary->setText(text+"。请先加入至少一个日期。");
            return;
        }
        text+="："+list.mid(0,6).join("、");
        if(list.size()>6)text+=" … "+list.last()+"（全部日期见上表）";
        const auto attendance=dataLabel(attendanceMode);
        text+="\n出勤："+attendanceText(attendance);
        if(!project)text+="；容量："+capacityText(dataLabel(capacityMode));
        text+="；备注："+noteText(dataLabel(noteMode));
        const auto noteAction=dataLabel(noteMode);
        if(noteAction=="set" && !note->text().isEmpty() && attendance!="working" && attendance!="resting"){
            QStringList missing;
            for(const auto &day:list)
                if(!existing.contains(calendarKey(exceptionSection,exceptionId,day)))missing<<day;
            if(!missing.isEmpty())
                text+="\n提示：以下日期没有例外记录，仅设置备注会被拒绝："+missing.mid(0,4).join("、");
        }
        summary->setText(text);
    };

    bool loading=true;
    const auto initialDay=month->selectedDate().toString(Qt::ISODate);
    const auto initialException=existing.value(calendarKey(exceptionSection,exceptionId,initialDay));
    attendanceMode->setCurrentIndex(attendanceMode->findData("keep"));
    capacityMode->setCurrentIndex(capacityMode->findData("keep"));
    noteMode->setCurrentIndex(noteMode->findData("keep"));
    note->setText(value(initialException,"name"));
    if(!project)capacity->setText(value(existing.value(calendarKey("RESOURCE_CAPACITY",resource,initialDay)),"capacity"));
    loading=false;

    QObject::connect(month,&QCalendarWidget::selectionChanged,&dialog,updateCurrent);
    QObject::connect(add,&QPushButton::clicked,&dialog,[&]{
        const auto day=month->selectedDate().toString(Qt::ISODate);
        if(days->findItems(day,Qt::MatchExactly).isEmpty())days->addItem(day);
        updateSummary();
    });
    QObject::connect(days,&QListWidget::itemDoubleClicked,month,locate);
    auto *until=new QDateEdit(month->selectedDate());
    until->setObjectName("rangeEnd");
    until->setCalendarPopup(true);
    until->setDisplayFormat("yyyy-MM-dd");
    dateButtons->addWidget(until);
    for(bool weekend:{false,true}){
        auto *range=new QPushButton(weekend?"仅加入周末":"加入至该日");
        dateButtons->addWidget(range);
        QObject::connect(range,&QPushButton::clicked,&dialog,[&,weekend]{
            auto first=month->selectedDate(),last=until->date();
            if(last<first)std::swap(first,last);
            if(first.daysTo(last)>3660){QMessageBox::warning(&dialog,"日期范围","每次最多选择 3661 天");return;}
            QSet<QString> known;
            for(int i=0;i<days->count();++i)known.insert(days->item(i)->text());
            for(auto d=first;d<=last;d=d.addDays(1))
                if((!weekend || d.dayOfWeek()>5) && !known.contains(d.toString(Qt::ISODate)))days->addItem(d.toString(Qt::ISODate));
            updateSummary();
        });
    }
    QObject::connect(discard,&QPushButton::clicked,&dialog,[&]{
        for(auto *item:days->selectedItems())delete item;
        updateSummary();
    });
    QObject::connect(attendanceMode,&QComboBox::currentIndexChanged,&dialog,updateSummary);
    QObject::connect(capacityMode,&QComboBox::currentIndexChanged,&dialog,updateSummary);
    QObject::connect(noteMode,&QComboBox::currentIndexChanged,&dialog,updateSummary);
    QObject::connect(resetAll,&QPushButton::clicked,&dialog,[&]{
        QSignalBlocker block(attendanceMode),capacityBlock(capacityMode);
        attendanceMode->setCurrentIndex(attendanceMode->findData("clear"));
        if(!project)capacityMode->setCurrentIndex(capacityMode->findData("clear"));
        updateSummary();
    });
    auto connectEditor=[&](QLineEdit *edit,QComboBox *mode){
        QObject::connect(edit,&QLineEdit::textEdited,&dialog,[&,edit,mode]{
            if(loading)return;
            if(mode->currentData().toString()!="set"){
                QSignalBlocker block(mode);
                mode->setCurrentIndex(mode->findData("set"));
            }
            updateSummary();
        });
        QObject::connect(edit,&QLineEdit::textChanged,&dialog,[&,edit,mode]{
            if(loading)return;
            if(mode->currentData().toString()=="keep"){
                QSignalBlocker block(mode);
                mode->setCurrentIndex(mode->findData("set"));
            }
            updateSummary();
        });
    };
    connectEditor(note,noteMode);
    if(!project)connectEditor(capacity,capacityMode);

    auto finish=[&]{dialog.QDialog::accept();};
    auto commit=[&]{
        const auto list=selectedDays();
        if(list.isEmpty()){
            finish();
            return;
        }
        const auto attendance=attendanceMode->currentData().toString();
        const auto cap=project?QString("keep"):capacityMode->currentData().toString();
        const auto noteAction=noteMode->currentData().toString();
        const auto noteValue=note->text();
        if(attendance=="keep" && cap=="keep" && noteAction=="keep"){
            finish();
            return;
        }
        int capValue=0;
        if(!project && cap=="set"){
            const auto text=capacity->text().trimmed();
            static const QRegularExpression digits("^[1-9][0-9]*$");
            bool ok=false;
            const int parsed=text.toInt(&ok);
            if(!ok || !digits.match(text).hasMatch() || parsed<=0){
                QMessageBox::warning(&dialog,"每日容量","容量必须为正整数，本次未提交。");
                return;
            }
            capValue=parsed;
        }
        QString resolvedNote=noteAction;
        if(noteAction=="set" && noteValue.isEmpty())resolvedNote="clear";
        if(resolvedNote=="set" && attendance=="clear"){
            QMessageBox::warning(&dialog,"备注与出勤冲突","恢复出勤默认会删除例外记录，无法同时设置备注；请调整批量意图后再提交。");
            return;
        }
        QMap<QString,Record> working=existing;
        QSet<QString> touched;
        QStringList missingNotes;
        for(const auto &day:list){
            const auto exceptionKey=calendarKey(exceptionSection,exceptionId,day);
            if(attendance=="working" || attendance=="resting"){
                Record record=working.value(exceptionKey);
                if(record.fields.isEmpty())record.at.section=exceptionSection;
                if(project)record.fields.remove("@id");
                else record.fields["@id"].value=resource;
                record.fields["@date"].value=day;
                record.fields[attendanceField].value=attendance=="working"?"true":"false";
                record.fields[attendanceField].quoted=false;
                working[exceptionKey]=record;
                touched.insert(exceptionKey);
            }else if(attendance=="clear"){
                if(working.contains(exceptionKey)){
                    working.remove(exceptionKey);
                    touched.insert(exceptionKey);
                }
            }
            if(resolvedNote=="set"){
                auto it=working.find(exceptionKey);
                if(it==working.end() || it->fields.isEmpty()){
                    missingNotes<<day;
                }else{
                    it->fields["name"].value=noteValue;
                    it->fields["name"].quoted=true;
                    touched.insert(exceptionKey);
                }
            }else if(resolvedNote=="clear"){
                auto it=working.find(exceptionKey);
                if(it!=working.end() && it->fields.contains("name")){
                    it->fields.remove("name");
                    touched.insert(exceptionKey);
                }
            }
            if(!project){
                const auto capacityKey=calendarKey("RESOURCE_CAPACITY",resource,day);
                if(cap=="set"){
                    Record record=working.value(capacityKey);
                    record.at.section="RESOURCE_CAPACITY";
                    record.fields["@id"].value=resource;
                    record.fields["@date"].value=day;
                    record.fields["capacity"].value=QString::number(capValue);
                    record.fields["capacity"].quoted=false;
                    working[capacityKey]=record;
                    touched.insert(capacityKey);
                }else if(cap=="clear"){
                    if(working.contains(capacityKey)){
                        working.remove(capacityKey);
                        touched.insert(capacityKey);
                    }
                }
            }
        }
        if(!missingNotes.isEmpty()){
            QMessageBox::warning(&dialog,"备注需要例外记录",
                QString("以下日期没有例外记录，不能只设置备注：\n%1\n请为这些日期选择上班或休息，或将其从批量日期移除。")
                    .arg(missingNotes.join("、")));
            return;
        }
        auto sameRecord=[](const Record &a,const Record &b){
            if(a.fields.size()!=b.fields.size())return false;
            for(auto it=a.fields.cbegin(),jt=b.fields.cbegin();it!=a.fields.cend();++it,++jt)
                if(it.key()!=jt.key() || it->value!=jt->value || it->quoted!=jt->quoted)return false;
            return true;
        };
        QStringList changedKeys=touched.values();
        changedKeys.sort();
        QVector<Change> changes;
        for(const auto &key:changedKeys){
            const auto before=existing.value(key);
            const auto after=working.value(key);
            const bool hasBefore=!before.fields.isEmpty();
            const bool hasAfter=!after.fields.isEmpty();
            if(hasBefore && hasAfter && sameRecord(before,after))continue;
            Change change;
            if(hasBefore)change.before=before;
            if(hasAfter)change.after=after;
            changes.append(change);
        }
        if(changes.isEmpty()){
            finish();
            return;
        }
        const auto errors=doc.applyChanges(rev,changes);
        if(!errors.isEmpty()){
            QMessageBox::warning(&dialog,"无法提交批量日历",errors.first().message);
            return;
        }
        finish();
    };
    dialog.onSubmit=commit;
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{dialog.accept();});
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    updateCurrent();
    updateSummary();
    dialog.resize(620,680);
    dialog.exec();
}
namespace forms {
void editBusiness(QWidget *parent,ProjectDocument &doc,QString section,std::optional<Record> original,QVector<Change> *batch,QString owner){
    auto rev=doc.revision();
    auto source=doc.records();
    auto r=original.value_or(Record{});
    r.at.section=section;
    if(!owner.isEmpty()){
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
    std::optional<Record> accessBefore;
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
            if(!accessBefore)put(access,"name",value(r,"name"),true);
            changes.append(Change{accessBefore,access});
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
