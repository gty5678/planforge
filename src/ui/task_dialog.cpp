#include "task_dialog.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QHBoxLayout>
#include "appearance.h"
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <limits>

TaskDialog::TaskDialog(const Options &options,pf::Activity task,QWidget *parent,bool lockParent):QDialog(parent),original_(task),native_(options.native) {
    setWindowTitle(task.id?QStringLiteral("编辑任务/事件"):QStringLiteral("新增任务/事件"));resize(620,780);setMinimumWidth(520);setStyleSheet(pythonApplicationStyle());
    name_=new QLineEdit(task.name);name_->setObjectName("taskName");
    dayStart_=options.dayStart;
    parent_=new QComboBox;parent_->setObjectName("taskParent");parent_->addItem("无（顶层任务）",0);auto excluded=options.descendants;excluded.append(task.id);
    for(const auto &candidate:options.tasks)
        if(!excluded.contains(candidate.id)) parent_->addItem(candidate.name,candidate.id);
    parent_->setCurrentIndex(std::max(0,parent_->findData(task.parentId.value_or(0))));parent_->setEnabled(!lockParent);
    type_=new QComboBox;type_->setObjectName("taskType");
    for(const auto &[label,code]:QVector<QPair<QString,QString>>{{"施工活动","work"},{"物流活动","logistics"},{"验收活动","inspection"},{"等待/养护","wait"},{"事件/里程碑","milestone"}})type_->addItem(label,code);
    type_->setCurrentIndex(type_->findData(pf::token(task.type)));
    summary_=excluded.size()>1;
    splitSummary_=summary_ && options.splitSummary;
    int minutes=task.durationMinutes;durationFactor_=minutes%480==0?480:minutes%60==0?60:1;
    duration_=new QDoubleSpinBox;duration_->setObjectName("durationValue");duration_->setDecimals(6);duration_->setRange(0,double(std::numeric_limits<int>::max())/durationFactor_);duration_->setSingleStep(5.0/durationFactor_);duration_->setValue(double(minutes)/durationFactor_);duration_->setToolTip("内部按整数分钟保存，非里程碑活动最小5分钟");
    durationUnit_=new QComboBox;durationUnit_->setObjectName("durationUnit");durationUnit_->addItem("工日",480);durationUnit_->addItem("小时",60);durationUnit_->addItem("分钟",1);durationUnit_->setCurrentIndex(durationUnit_->findData(durationFactor_));
    connect(durationUnit_,&QComboBox::currentIndexChanged,this,[this]{double minutes=duration_->value()*durationFactor_;durationFactor_=durationUnit_->currentData().toInt();duration_->setMaximum(double(std::numeric_limits<int>::max())/durationFactor_);duration_->setSingleStep(5.0/durationFactor_);duration_->setValue(minutes/durationFactor_);});
    if(summary_)duration_->setToolTip(splitSummary_?"保存后将总工期按分钟平均分给下级执行任务":"下级任务名称不同，请分别编辑");
    auto *durationRow=new QHBoxLayout;durationRow->addWidget(duration_,1);durationRow->addWidget(durationUnit_);
    const auto durationLabel=summary_?QStringLiteral("下级任务合计工期"):QStringLiteral("工期");
    trade_=new QComboBox;trade_->setObjectName("taskTrade");for(const auto &trade:options.trades)trade_->addItem(trade.name,trade.name);trade_->setEditable(native_);if(trade_->findData(task.trade)<0)trade_->addItem(task.trade,task.trade);trade_->setCurrentIndex(trade_->findData(task.trade));
    crewRequirement_=new QLabel;crewRequirement_->setObjectName("crewRequirement");crewRequirement_->setWordWrap(true);
    independentCrew_=new QCheckBox("独立班组");
    independentCrew_->setObjectName("independentCrew");
    independentCrew_->setChecked(task.independentCrew);
    independentCrew_->setToolTip("勾选后，此任务不参与班组分配及班组资源计算");
    connect(independentCrew_,&QCheckBox::toggled,this,[this]{updateType();});
    applyTrade_=new QCheckBox("同步修改全部下级任务工种");applyTrade_->setVisible(summary_ && !splitSummary_);
    calendar_=new QComboBox;calendar_->setObjectName("taskCalendar");calendar_->addItem("按工作日历累计","working");calendar_->addItem("自然连续时间","elapsed");calendar_->setCurrentIndex(calendar_->findData(pf::token(task.calendar)));
    noisy_=new QCheckBox("施工期间产生明显噪音");noisy_->setObjectName("taskNoisy");noisy_->setChecked(task.noisy);noisy_->setToolTip("勾选后强制按工作日历排程，自动避开休息日和节假日");
    earliestEnabled_=new QCheckBox("指定最早开始日期");earliestEnabled_->setToolTip("汇总任务的日期会同步应用到全部下级任务");earliestEnabled_->setChecked(task.earliestStart.isValid());earliestEnabled_->setObjectName("earliestEnabled");earliest_=new QDateTimeEdit(task.earliestStart.isValid()?QDateTime(task.earliestStart.date(),task.earliestStart.time()):QDateTime(QDate::currentDate(),dayStart_));earliest_->setObjectName("earliestStart");earliest_->setCalendarPopup(true);earliest_->setDisplayFormat(native_?"yyyy-MM-dd HH:mm:ss":"yyyy-MM-dd");earliest_->setEnabled(earliestEnabled_->isChecked());connect(earliestEnabled_,&QCheckBox::toggled,earliest_,&QDateTimeEdit::setEnabled);
    auto *constraintRow=new QHBoxLayout;constraintRow->addWidget(earliestEnabled_);constraintRow->addWidget(earliest_);
    eventStatus_=new QComboBox;eventStatus_->setObjectName("eventStatus");for(const auto &[label,code]:QVector<QPair<QString,QString>>{{"由前序任务推导","derived"},{"预计发生","planned"},{"已实际发生","occurred"},{"尚未发生（阻断后续）","pending"}})eventStatus_->addItem(label,code);eventStatus_->setCurrentIndex(eventStatus_->findData(pf::token(task.eventStatus)));
    eventTime_=new QDateTimeEdit(task.eventTime.isValid()?QDateTime(task.eventTime.date(),task.eventTime.time()):QDateTime::currentDateTime());eventTime_->setCalendarPopup(true);eventTime_->setObjectName("eventTime");eventTime_->setDisplayFormat(native_?"yyyy-MM-dd HH:mm:ss":"yyyy-MM-dd HH:mm");
    priority_=new QSpinBox;priority_->setObjectName("taskPriority");priority_->setRange(native_?-INT_MAX:0,native_?INT_MAX:100);priority_->setValue(task.priority);priority_->setToolTip("资源冲突时优先安排数值较高的活动");
    process_=new QComboBox;process_->setObjectName("processTemplate");process_->addItem("无",0);auto templates=options.processes;for(const auto &p:templates)process_->addItem(p.name,p.id);process_->setCurrentIndex(std::max(0,process_->findData(task.processTemplateId.value_or(0))));
    connect(process_,&QComboBox::currentIndexChanged,this,[this,templates]{for(const auto &entry:templates)if(entry.id==process_->currentData().toInt()){int index=trade_->findData(entry.defaultTrade);if(index>=0)trade_->setCurrentIndex(index);}});
    occupancy_=new QComboBox;occupancy_->setObjectName("spatialOccupancy");occupancy_->addItem("正常共享，不影响通行容量","normal");occupancy_->addItem("施工占用部分通行容量","reduce");occupancy_->addItem("施工期间完全封闭通行","close");occupancy_->setCurrentIndex(occupancy_->findData(pf::token(task.spatialOccupancy)));
    traffic_=new QDoubleSpinBox;traffic_->setObjectName("trafficReduction");traffic_->setDecimals(native_?8:2);traffic_->setRange(native_?0:.01,native_?std::max(9999.,task.trafficReduction):9999.);traffic_->setValue(task.trafficReduction);initialTraffic_=traffic_->value();traffic_->setSuffix(" 容量");traffic_->setEnabled(occupancy_->currentData()=="reduce");connect(occupancy_,&QComboBox::currentIndexChanged,this,[this]{traffic_->setEnabled(occupancy_->currentData()=="reduce");});
    notes_=new QPlainTextEdit(task.notes);notes_->setObjectName("taskNotes");notes_->setMaximumHeight(90);
    spaces_=new QListWidget;spaces_->setObjectName("spatialResources");spaces_->setMaximumHeight(120);resources_=new QListWidget;resources_->setObjectName("operationalResources");resources_->setMaximumHeight(120);
    QSet<int> selected;for(const auto &r:task.resources)selected.insert(r.id);
    for(const auto &r:task.requirements)selected.insert(r.resourceId);
    for(const auto &r:options.resources){
        if(r.type==pf::ResourceType::Crew)continue;
        auto *list=r.type==pf::ResourceType::Workface || r.type==pf::ResourceType::Access?spaces_:resources_;
        QString type=r.type==pf::ResourceType::Workface?QStringLiteral("作业面"):r.type==pf::ResourceType::Access?(r.isWorkface?QStringLiteral("作业面＋路径"):QStringLiteral("通行区域")):r.type==pf::ResourceType::Equipment?QStringLiteral("设备"):r.type==pf::ResourceType::Inspector?QStringLiteral("检查人员"):QStringLiteral("资源");
        auto *item=new QListWidgetItem("["+type+"] "+r.name+(r.enabled?QString():QStringLiteral("（已停用）")),list);item->setData(Qt::UserRole,r.id);item->setFlags(item->flags()|Qt::ItemIsUserCheckable);item->setCheckState(selected.contains(r.id)?Qt::Checked:Qt::Unchecked);
        if(splitSummary_ && r.servesAsWorkface()) item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
    }
    auto *body=new QWidget;auto *form=new QFormLayout(body);
    form->addRow("任务名称 *",name_);form->addRow("上级任务",parent_);form->addRow("活动类型",type_);form->addRow("事件状态",eventStatus_);form->addRow("事件时间",eventTime_);form->addRow("所属工序",process_);form->addRow("工种",trade_);form->addRow("所需班组能力",crewRequirement_);form->addRow(QString(),independentCrew_);form->addRow(QString(),applyTrade_);form->addRow(durationLabel,durationRow);form->addRow("时间类型",calendar_);form->addRow("排程优先级",priority_);form->addRow("噪音限制",noisy_);form->addRow("作业面/通行区域",spaces_);form->addRow("施工对通行影响",occupancy_);form->addRow("降低通行容量",traffic_);form->addRow("占用资源",resources_);form->addRow("日期约束",constraintRow);form->addRow("备注",notes_);
    auto *scroll=new QScrollArea;scroll->setObjectName("taskFormScroll");scroll->setFrameShape(QFrame::NoFrame);scroll->setWidgetResizable(true);scroll->setWidget(body);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);buttons->button(QDialogButtonBox::Save)->setText("保存");buttons->button(QDialogButtonBox::Save)->setObjectName("saveTask");buttons->button(QDialogButtonBox::Cancel)->setText("取消");connect(buttons,&QDialogButtonBox::accepted,this,&TaskDialog::save);connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
    auto *layout=new QVBoxLayout(this);layout->addWidget(scroll);layout->addWidget(buttons);
    connect(type_,&QComboBox::currentIndexChanged,this,[this]{updateType();});connect(eventStatus_,&QComboBox::currentIndexChanged,this,[this]{updateType();});connect(trade_,&QComboBox::currentTextChanged,this,[this]{updateType();});updateType();if(summary_ && (!splitSummary_ || native_))type_->setEnabled(false);
}

void TaskDialog::updateType() {
    bool event=type_->currentData()=="milestone";
    const bool hasWork=original_.durationMinutes>0 || pf::token(original_.type)!=type_->currentData().toString();
    const bool canEditDuration=(!summary_ || (splitSummary_ && hasWork)) && !event;
    if (event) duration_->setValue(0);
    else if (canEditDuration && duration_->value()<=0) duration_->setValue(5.0/durationFactor_);
    duration_->setEnabled(canEditDuration);durationUnit_->setEnabled(canEditDuration);calendar_->setEnabled(!event);noisy_->setEnabled(!event);if(event)noisy_->setChecked(false);eventStatus_->setEnabled(event);eventTime_->setEnabled(event && (eventStatus_->currentData()=="planned" || eventStatus_->currentData()=="occurred"));
    const bool usesCrew=type_->currentData()=="work" || type_->currentData()=="logistics";
    independentCrew_->setVisible(usesCrew && (!summary_ || splitSummary_));
    if (summary_ && !splitSummary_) crewRequirement_->setText(QStringLiteral("按各下级任务的班组设置排程。"));
    else if (!usesCrew) crewRequirement_->setText(QStringLiteral("此活动类型不要求施工班组。"));
    else if (independentCrew_->isChecked()) crewRequirement_->setText(QStringLiteral("此任务不占用共享班组。"));
    else crewRequirement_->setText(QStringLiteral("需要具备“%1”能力的班组；具体班组由排程器自动选择。").arg(trade_->currentText()));
}
pf::Activity TaskDialog::task() const {
    auto t=original_;t.name=native_?name_->text():pf::cleanTaskName(name_->text());t.type=pf::activityType(type_->currentData().toString());t.trade=native_?trade_->currentText():trade_->currentData().toString();t.calendar=pf::calendarType(calendar_->currentData().toString());t.noisy=noisy_->isChecked() && t.type!=pf::ActivityType::Milestone;
    if(!native_ || t.type!=original_.type || t.type==pf::ActivityType::Construction || t.type==pf::ActivityType::Logistics)
        t.independentCrew=(t.type==pf::ActivityType::Construction || t.type==pf::ActivityType::Logistics) && independentCrew_->isChecked();
    if(editsSplitTotal() || (!summary_ && t.type!=pf::ActivityType::Milestone))
        t.durationMinutes=int(std::nearbyint(duration_->value()*durationFactor_));
    else if(!summary_)
        t.durationMinutes=0;
    int parent=parent_->currentData().toInt();t.parentId=parent?std::optional<int>(parent):std::nullopt;
    t.earliestStart=earliestEnabled_->isChecked()?pf::civil(earliest_->date(),native_?earliest_->time():dayStart_):QDateTime();t.eventStatus=t.type==pf::ActivityType::Milestone?pf::eventStatus(eventStatus_->currentData().toString()):pf::EventStatus::Derived;
    t.eventTime=(t.eventStatus==pf::EventStatus::Planned || t.eventStatus==pf::EventStatus::Occurred)?pf::civil(eventTime_->date(),eventTime_->time()):QDateTime();t.priority=priority_->value();int process=process_->currentData().toInt();t.processTemplateId=process?std::optional<int>(process):std::nullopt;t.notes=notes_->toPlainText();t.spatialOccupancy=pf::spatialOccupancy(occupancy_->currentData().toString());if(!native_ || traffic_->value()!=initialTraffic_)t.trafficReduction=traffic_->value();return t;
}
QVector<int> TaskDialog::resourceIds() const {QVector<int> ids;for(auto *list:{spaces_,resources_})for(int i=0;i<list->count();++i)if(list->item(i)->checkState()==Qt::Checked)ids.append(list->item(i)->data(Qt::UserRole).toInt());return ids;}
bool TaskDialog::applyTradeToChildren() const{return applyTrade_->isChecked();}
bool TaskDialog::editsSplitTotal() const {
    return splitSummary_ && duration_->isEnabled();
}
void TaskDialog::save() {
    const auto name=native_?name_->text().trimmed():pf::cleanTaskName(name_->text());
    const auto minimum=native_?(original_.id && original_.durationMinutes>0 && original_.durationMinutes<5?1:5):5;
    if(name.isEmpty() || (duration_->isEnabled() && duration_->value()*durationFactor_<minimum-1e-7)){
        QMessageBox::warning(this,"任务无效",QString("请填写名称，非事件任务至少为 %1 分钟。").arg(minimum));
        return;
    }
    if(!commit || commit())accept();
}
