#include "task_dialog.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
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

TaskDialog::TaskDialog(const pf::Database &db,pf::Activity task,QWidget *parent,bool lockParent):QDialog(parent),original_(task) {
    setWindowTitle(task.id?QStringLiteral("编辑任务/事件"):QStringLiteral("新增任务/事件"));resize(620,780);setMinimumWidth(520);setStyleSheet(pythonApplicationStyle());
    name_=new QLineEdit(task.name);name_->setObjectName("taskName");
    dayStart_=db.projectSettings().calendar(db.calendarExceptionMap()).sessions.first().first;
    parent_=new QComboBox;parent_->setObjectName("taskParent");parent_->addItem("无（顶层任务）",0);auto excluded=task.id?db.descendantIds(task.id):QVector<int>{};excluded.append(task.id);
    for(const auto &candidate:db.tasks()) {
        if(!excluded.contains(candidate.id)) parent_->addItem(candidate.name,candidate.id);
        else if(candidate.id!=task.id && candidate.type!=pf::ActivityType::Milestone &&
                std::any_of(candidate.resources.cbegin(),candidate.resources.cend(),[](const pf::Resource &resource){return resource.servesAsWorkface();}))
            workfaceSummary_=true;
    }
    parent_->setCurrentIndex(std::max(0,parent_->findData(task.parentId.value_or(0))));parent_->setEnabled(!lockParent);
    type_=new QComboBox;type_->setObjectName("taskType");
    for(const auto &[label,code]:QVector<QPair<QString,QString>>{{"施工活动","work"},{"物流活动","logistics"},{"验收活动","inspection"},{"等待/养护","wait"},{"事件/里程碑","milestone"}})type_->addItem(label,code);
    type_->setCurrentIndex(type_->findData(pf::token(task.type)));
    auto children=task.id?db.directChildren(task.id):QVector<pf::Activity>{};int total=0;for(const auto &child:children)total+=child.durationMinutes;zeroSummary_=!children.isEmpty() && total==0;
    int minutes=children.isEmpty()?task.durationMinutes:total;durationFactor_=minutes%480==0?480:minutes%60==0?60:1;
    duration_=new QDoubleSpinBox;duration_->setObjectName("durationValue");duration_->setRange(0,999999);duration_->setDecimals(6);duration_->setSingleStep(5.0/durationFactor_);duration_->setValue(double(minutes)/durationFactor_);duration_->setToolTip("内部按整数分钟保存，非里程碑活动最小5分钟");
    durationUnit_=new QComboBox;durationUnit_->setObjectName("durationUnit");durationUnit_->addItem("工日",480);durationUnit_->addItem("小时",60);durationUnit_->addItem("分钟",1);durationUnit_->setCurrentIndex(durationUnit_->findData(durationFactor_));
    connect(durationUnit_,&QComboBox::currentIndexChanged,this,[this]{double minutes=duration_->value()*durationFactor_;durationFactor_=durationUnit_->currentData().toInt();duration_->setSingleStep(5.0/durationFactor_);duration_->setValue(minutes/durationFactor_);});
    if(workfaceSummary_)duration_->setToolTip("工期由作业面子任务汇总，请在子任务中分别调整");
    auto *durationRow=new QHBoxLayout;durationRow->addWidget(duration_,1);durationRow->addWidget(durationUnit_);
    trade_=new QComboBox;trade_->setObjectName("taskTrade");for(const auto &trade:db.trades())trade_->addItem(trade.name,trade.name);if(trade_->findData(task.trade)<0)trade_->addItem(task.trade,task.trade);trade_->setCurrentIndex(trade_->findData(task.trade));
    crewRequirement_=new QLabel;crewRequirement_->setObjectName("crewRequirement");crewRequirement_->setWordWrap(true);
    applyTrade_=new QCheckBox("同步修改全部下级任务工种");applyTrade_->setVisible(!children.isEmpty());
    calendar_=new QComboBox;calendar_->addItem("按工作日历累计","working");calendar_->addItem("自然连续时间","elapsed");calendar_->setCurrentIndex(calendar_->findData(pf::token(task.calendar)));
    noisy_=new QCheckBox("施工期间产生明显噪音");noisy_->setChecked(task.noisy);noisy_->setToolTip("勾选后强制按工作日历排程，自动避开休息日和节假日");
    earliestEnabled_=new QCheckBox("指定最早开始日期");earliestEnabled_->setToolTip("汇总任务的日期会同步应用到全部下级任务");earliestEnabled_->setChecked(task.earliestStart.isValid());earliest_=new QDateEdit(task.earliestStart.isValid()?task.earliestStart.date():QDate::currentDate());earliest_->setCalendarPopup(true);earliest_->setDisplayFormat("yyyy-MM-dd");earliest_->setEnabled(earliestEnabled_->isChecked());connect(earliestEnabled_,&QCheckBox::toggled,earliest_,&QDateEdit::setEnabled);
    auto *constraintRow=new QHBoxLayout;constraintRow->addWidget(earliestEnabled_);constraintRow->addWidget(earliest_);
    eventStatus_=new QComboBox;eventStatus_->setObjectName("eventStatus");for(const auto &[label,code]:QVector<QPair<QString,QString>>{{"由前序任务推导","derived"},{"预计发生","planned"},{"已实际发生","occurred"},{"尚未发生（阻断后续）","pending"}})eventStatus_->addItem(label,code);eventStatus_->setCurrentIndex(eventStatus_->findData(pf::token(task.eventStatus)));
    eventTime_=new QDateTimeEdit(task.eventTime.isValid()?QDateTime(task.eventTime.date(),task.eventTime.time()):QDateTime::currentDateTime());eventTime_->setCalendarPopup(true);eventTime_->setDisplayFormat("yyyy-MM-dd HH:mm");
    priority_=new QSpinBox;priority_->setRange(0,100);priority_->setValue(task.priority);priority_->setToolTip("资源冲突时优先安排数值较高的活动");
    process_=new QComboBox;process_->setObjectName("processTemplate");process_->addItem("无",0);auto templates=db.processTemplates();for(const auto &p:templates)process_->addItem(p.name,p.id);process_->setCurrentIndex(std::max(0,process_->findData(task.processTemplateId.value_or(0))));
    connect(process_,&QComboBox::currentIndexChanged,this,[this,templates]{for(const auto &entry:templates)if(entry.id==process_->currentData().toInt()){int index=trade_->findData(entry.defaultTrade);if(index>=0)trade_->setCurrentIndex(index);}});
    occupancy_=new QComboBox;occupancy_->setObjectName("spatialOccupancy");occupancy_->addItem("正常共享，不影响通行容量","normal");occupancy_->addItem("施工占用部分通行容量","reduce");occupancy_->addItem("施工期间完全封闭通行","close");occupancy_->setCurrentIndex(occupancy_->findData(pf::token(task.spatialOccupancy)));
    traffic_=new QDoubleSpinBox;traffic_->setObjectName("trafficReduction");traffic_->setRange(.01,9999);traffic_->setDecimals(2);traffic_->setValue(task.trafficReduction);traffic_->setSuffix(" 容量");traffic_->setEnabled(occupancy_->currentData()=="reduce");connect(occupancy_,&QComboBox::currentIndexChanged,this,[this]{traffic_->setEnabled(occupancy_->currentData()=="reduce");});
    notes_=new QPlainTextEdit(task.notes);notes_->setMaximumHeight(90);
    spaces_=new QListWidget;spaces_->setObjectName("spatialResources");spaces_->setMaximumHeight(120);resources_=new QListWidget;resources_->setObjectName("operationalResources");resources_->setMaximumHeight(120);
    QSet<int> selected;for(const auto &r:task.resources)selected.insert(r.id);
    for(const auto &r:db.resources()){
        if(r.type==pf::ResourceType::Crew)continue;
        auto *list=r.type==pf::ResourceType::Workface || r.type==pf::ResourceType::Access?spaces_:resources_;
        QString type=r.type==pf::ResourceType::Workface?QStringLiteral("作业面"):r.type==pf::ResourceType::Access?(r.isWorkface?QStringLiteral("作业面＋路径"):QStringLiteral("通行区域")):r.type==pf::ResourceType::Equipment?QStringLiteral("设备"):QStringLiteral("检查人员");
        auto *item=new QListWidgetItem("["+type+"] "+r.name+(r.enabled?QString():QStringLiteral("（已停用）")),list);item->setData(Qt::UserRole,r.id);item->setFlags(item->flags()|Qt::ItemIsUserCheckable);item->setCheckState(selected.contains(r.id)?Qt::Checked:Qt::Unchecked);
    }
    auto *body=new QWidget;auto *form=new QFormLayout(body);
    form->addRow("任务名称 *",name_);form->addRow("上级任务",parent_);form->addRow("活动类型",type_);form->addRow("事件状态",eventStatus_);form->addRow("事件时间",eventTime_);form->addRow("继承的工艺模板",process_);form->addRow("工种",trade_);form->addRow("所需班组能力",crewRequirement_);form->addRow(QString(),applyTrade_);form->addRow("工期",durationRow);form->addRow("时间类型",calendar_);form->addRow("排程优先级",priority_);form->addRow("噪音限制",noisy_);form->addRow("作业面/通行区域",spaces_);form->addRow("施工对通行影响",occupancy_);form->addRow("降低通行容量",traffic_);form->addRow("占用资源",resources_);form->addRow("日期约束",constraintRow);form->addRow("备注",notes_);
    auto *scroll=new QScrollArea;scroll->setObjectName("taskFormScroll");scroll->setFrameShape(QFrame::NoFrame);scroll->setWidgetResizable(true);scroll->setWidget(body);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);buttons->button(QDialogButtonBox::Save)->setText("保存");buttons->button(QDialogButtonBox::Save)->setObjectName("saveTask");buttons->button(QDialogButtonBox::Cancel)->setText("取消");connect(buttons,&QDialogButtonBox::accepted,this,&TaskDialog::save);connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
    auto *layout=new QVBoxLayout(this);layout->addWidget(scroll);layout->addWidget(buttons);
    connect(type_,&QComboBox::currentIndexChanged,this,[this]{updateType();});connect(eventStatus_,&QComboBox::currentIndexChanged,this,[this]{updateType();});connect(trade_,&QComboBox::currentIndexChanged,this,[this]{updateType();});updateType();if(!children.isEmpty())type_->setEnabled(false);
}

void TaskDialog::updateType() {
    bool event=type_->currentData()=="milestone";
    if(event)duration_->setValue(0);else if(!zeroSummary_ && duration_->value()<=0)duration_->setValue(5.0/durationFactor_);
    duration_->setEnabled(!event && !zeroSummary_ && !workfaceSummary_);durationUnit_->setEnabled(!event && !zeroSummary_ && !workfaceSummary_);calendar_->setEnabled(!event);noisy_->setEnabled(!event);if(event)noisy_->setChecked(false);eventStatus_->setEnabled(event);eventTime_->setEnabled(event && (eventStatus_->currentData()=="planned" || eventStatus_->currentData()=="occurred"));
    crewRequirement_->setText(type_->currentData()=="work" || type_->currentData()=="logistics"?QStringLiteral("需要具备“%1”能力的班组；具体班组由排程器自动选择。").arg(trade_->currentText()):QStringLiteral("此活动类型不要求施工班组。"));
}
pf::Activity TaskDialog::task() const {
    auto t=original_;t.name=name_->text().trimmed();t.type=pf::activityType(type_->currentData().toString());t.durationMinutes=t.type==pf::ActivityType::Milestone?0:int(std::nearbyint(duration_->value()*durationFactor_/480.0*480.0));t.trade=trade_->currentData().toString();t.calendar=pf::calendarType(calendar_->currentData().toString());t.noisy=noisy_->isChecked() && t.type!=pf::ActivityType::Milestone;
    int parent=parent_->currentData().toInt();t.parentId=parent?std::optional<int>(parent):std::nullopt;
    t.earliestStart=earliestEnabled_->isChecked()?pf::civil(earliest_->date(),dayStart_):QDateTime();t.eventStatus=t.type==pf::ActivityType::Milestone?pf::eventStatus(eventStatus_->currentData().toString()):pf::EventStatus::Derived;
    t.eventTime=(t.eventStatus==pf::EventStatus::Planned || t.eventStatus==pf::EventStatus::Occurred)?pf::civil(eventTime_->date(),eventTime_->time()):QDateTime();t.priority=priority_->value();int process=process_->currentData().toInt();t.processTemplateId=process?std::optional<int>(process):std::nullopt;t.notes=notes_->toPlainText();t.spatialOccupancy=pf::spatialOccupancy(occupancy_->currentData().toString());t.trafficReduction=traffic_->value();return t;
}
QVector<int> TaskDialog::resourceIds() const {QVector<int> ids;for(auto *list:{spaces_,resources_})for(int i=0;i<list->count();++i)if(list->item(i)->checkState()==Qt::Checked)ids.append(list->item(i)->data(Qt::UserRole).toInt());return ids;}
bool TaskDialog::applyTradeToChildren() const{return applyTrade_->isChecked();}
void TaskDialog::save() {auto t=task();if(t.name.isEmpty() || (!zeroSummary_ && t.type!=pf::ActivityType::Milestone && duration_->value()*durationFactor_<5-1e-7)){QMessageBox::warning(this,"任务无效","请填写名称，非事件任务至少为 5 分钟。");return;}accept();}
