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
#include <QLocale>
#include <QSignalBlocker>
#include <QStandardItemModel>
#include "appearance.h"
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
QString durationText(int minutes){
    const int days=minutes/480,hours=(minutes%480)/60,mins=minutes%60;
    QStringList parts;
    if(days)parts<<QString("%1 工日").arg(days);
    if(hours)parts<<QString("%1 小时").arg(hours);
    if(mins)parts<<QString("%1 分钟").arg(mins);
    if(parts.isEmpty())return QStringLiteral("0 分钟");
    if(days)parts<<QString("（共 %1 小时）").arg(minutes/60.0,'g',6);
    return parts.join(" ");
}
}

TaskDialog::TaskDialog(const Options &options,pf::Activity task,QWidget *parent,bool lockParent):QDialog(parent),original_(task) {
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
    const auto &production=task.production;
    const auto modeToken=production.mode==pf::DurationMode::QuantityDriven?"quantity":
        production.mode==pf::DurationMode::Physical?"physical":"fixed";
    mode_=new QComboBox;mode_->setObjectName("taskMode");
    mode_->addItem("固定工期","fixed");mode_->addItem("工程量驱动","quantity");mode_->addItem("物理时间","physical");
    mode_->setCurrentIndex(std::max(0,mode_->findData(modeToken)));
    mode_->setToolTip("固定工期按指定工期排程；工程量驱动按 工程量 ÷（单位/班组小时 × 效率）自动计算工期；物理时间按自然连续时间计算");
    quantity_=new QLineEdit;quantity_->setObjectName("taskQuantity");quantity_->setPlaceholderText("如 12");quantity_->setMaxLength(64);
    if(production.quantity>0)quantity_->setText(QString::number(production.quantity,'g',17));
    unit_=new QLineEdit;unit_->setObjectName("taskUnit");unit_->setPlaceholderText("如 t、m2、m3");unit_->setMaxLength(64);unit_->setText(production.unit);
    productivity_=new QLineEdit;productivity_->setObjectName("taskProductivity");productivity_->setPlaceholderText("如 1.5");productivity_->setMaxLength(64);
    if(production.unitsPerCrewHour>0)productivity_->setText(QString::number(production.unitsPerCrewHour,'g',17));
    efficiency_=new QDoubleSpinBox;efficiency_->setObjectName("taskEfficiency");efficiency_->setDecimals(4);efficiency_->setRange(0.0001,1.0);efficiency_->setSingleStep(0.05);
    efficiency_->setValue(production.efficiency>0 && production.efficiency<=1?production.efficiency:1.0);
    efficiency_->setToolTip("0 < 效率 ≤ 1，1 表示满效率");
    crewOccupancy_=new QComboBox;crewOccupancy_->setObjectName("taskCrewOccupancy");
    crewOccupancy_->addItem("工作区间（仅占用生产时间）","productive");crewOccupancy_->addItem("全程（含间歇）","full");
    crewOccupancy_->setCurrentIndex(crewOccupancy_->findData(task.crewOccupancy==pf::OccupancyMode::FullActivitySpan?"full":"productive"));
    crewOccupancy_->setToolTip("共享班组在任务全程还是仅生产区间被占用");
    forecast_=new QLabel;forecast_->setObjectName("taskForecast");forecast_->setWordWrap(true);forecast_->setMinimumWidth(320);
    syncProcess_=new QCheckBox("同步至所属工序标准");syncProcess_->setObjectName("taskSyncProcess");
    syncProcess_->setToolTip("把当前单位、单位/班组小时和效率写入“所属工序”的产能标准，之后引用该工序的任务沿用");
    trade_=new QComboBox;trade_->setObjectName("taskTrade");for(const auto &trade:options.trades)trade_->addItem(trade.name,trade.name);trade_->setEditable(true);if(trade_->findData(task.trade)<0)trade_->addItem(task.trade,task.trade);trade_->setCurrentIndex(trade_->findData(task.trade));
    crewRequirement_=new QLabel;crewRequirement_->setObjectName("crewRequirement");crewRequirement_->setWordWrap(true);
    independentCrew_=new QCheckBox("不参与共享班组调度");
    independentCrew_->setObjectName("independentCrew");
    independentCrew_->setChecked(task.independentCrew);
    independentCrew_->setToolTip("勾选后，此任务不参与班组分配及班组资源计算");
    connect(independentCrew_,&QCheckBox::toggled,this,[this]{updateType();});
    applyTrade_=new QCheckBox("同步修改全部下级任务工种");applyTrade_->setVisible(summary_ && !splitSummary_);
    calendar_=new QComboBox;calendar_->setObjectName("taskCalendar");calendar_->addItem("按工作日历累计","working");calendar_->addItem("自然连续时间","elapsed");calendar_->setCurrentIndex(calendar_->findData(pf::token(task.calendar)));
    noisy_=new QCheckBox("施工期间产生明显噪音");noisy_->setObjectName("taskNoisy");noisy_->setChecked(task.noisy);noisy_->setToolTip("勾选后强制按工作日历排程，自动避开休息日和节假日");
    earliestEnabled_=new QCheckBox("指定最早开始日期");earliestEnabled_->setToolTip("汇总任务的日期会同步应用到全部下级任务");earliestEnabled_->setChecked(task.earliestStart.isValid());earliestEnabled_->setObjectName("earliestEnabled");earliest_=new QDateTimeEdit(task.earliestStart.isValid()?QDateTime(task.earliestStart.date(),task.earliestStart.time()):QDateTime(QDate::currentDate(),dayStart_));earliest_->setObjectName("earliestStart");earliest_->setCalendarPopup(true);earliest_->setDisplayFormat("yyyy-MM-dd HH:mm:ss");earliest_->setEnabled(earliestEnabled_->isChecked());connect(earliestEnabled_,&QCheckBox::toggled,earliest_,&QDateTimeEdit::setEnabled);
    auto *constraintRow=new QHBoxLayout;constraintRow->addWidget(earliestEnabled_);constraintRow->addWidget(earliest_);
    eventStatus_=new QComboBox;eventStatus_->setObjectName("eventStatus");for(const auto &[label,code]:QVector<QPair<QString,QString>>{{"由前序任务推导","derived"},{"预计发生","planned"},{"已实际发生","occurred"},{"尚未发生（阻断后续）","pending"}})eventStatus_->addItem(label,code);eventStatus_->setCurrentIndex(eventStatus_->findData(pf::token(task.eventStatus)));
    eventTime_=new QDateTimeEdit(task.eventTime.isValid()?QDateTime(task.eventTime.date(),task.eventTime.time()):QDateTime::currentDateTime());eventTime_->setCalendarPopup(true);eventTime_->setObjectName("eventTime");eventTime_->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
    priority_=new QSpinBox;priority_->setObjectName("taskPriority");priority_->setRange(-INT_MAX,INT_MAX);priority_->setValue(task.priority);priority_->setToolTip("资源冲突时优先安排数值较高的活动");
    process_=new QComboBox;process_->setObjectName("processTemplate");process_->addItem("无",0);auto templates=options.processes;for(const auto &p:templates)process_->addItem(p.name,p.id);process_->setCurrentIndex(std::max(0,process_->findData(task.processTemplateId.value_or(0))));
    connect(process_,&QComboBox::currentIndexChanged,this,[this,templates]{for(const auto &entry:templates)if(entry.id==process_->currentData().toInt()){int index=trade_->findData(entry.defaultTrade);if(index>=0)trade_->setCurrentIndex(index);}});
    occupancy_=new QComboBox;occupancy_->setObjectName("spatialOccupancy");occupancy_->addItem("正常共享，不影响通行容量","normal");occupancy_->addItem("施工占用部分通行容量","reduce");occupancy_->addItem("施工期间完全封闭通行","close");occupancy_->setCurrentIndex(occupancy_->findData(pf::token(task.spatialOccupancy)));
    traffic_=new QDoubleSpinBox;traffic_->setObjectName("trafficReduction");traffic_->setDecimals(8);traffic_->setRange(0,std::max(9999.,task.trafficReduction));traffic_->setValue(task.trafficReduction);initialTraffic_=traffic_->value();traffic_->setSuffix(" 容量");traffic_->setEnabled(occupancy_->currentData()=="reduce");connect(occupancy_,&QComboBox::currentIndexChanged,this,[this]{traffic_->setEnabled(occupancy_->currentData()=="reduce");});
    notes_=new QPlainTextEdit(task.notes);notes_->setObjectName("taskNotes");notes_->setMaximumHeight(90);
    spaces_=new QListWidget;spaces_->setObjectName("spatialResources");spaces_->setMaximumHeight(120);resources_=new QListWidget;resources_->setObjectName("operationalResources");resources_->setMaximumHeight(120);
    appendResourceCandidates(options.resources);
    auto *body=new QWidget;auto *form=new QFormLayout(body);form_=form;
    form->addRow("任务名称 *",name_);form->addRow("上级任务",parent_);form->addRow("活动类型",type_);form->addRow("事件状态",eventStatus_);form->addRow("事件时间",eventTime_);form->addRow("所属工序",process_);form->addRow("工种",trade_);form->addRow("所需班组能力",crewRequirement_);form->addRow(QString(),independentCrew_);form->addRow(QString(),applyTrade_);
    form->addRow("工期模式",mode_);form->addRow(durationLabel,durationRow);
    form->addRow("工程量",quantity_);form->addRow("单位",unit_);form->addRow("单位 / 班组小时",productivity_);form->addRow("效率",efficiency_);form->addRow("班组占用",crewOccupancy_);form->addRow("预计工期",forecast_);form->addRow(QString(),syncProcess_);
    form->addRow("时间类型",calendar_);form->addRow("排程优先级",priority_);form->addRow("噪音限制",noisy_);form->addRow("作业面/通行区域",spaces_);form->addRow("施工对通行影响",occupancy_);form->addRow("降低通行容量",traffic_);form->addRow("占用资源",resources_);form->addRow("日期约束",constraintRow);form->addRow("备注",notes_);
    productionRows_={mode_,quantity_,unit_,productivity_,efficiency_,crewOccupancy_,forecast_,syncProcess_};
    auto *scroll=new QScrollArea;scroll->setObjectName("taskFormScroll");scroll->setFrameShape(QFrame::NoFrame);scroll->setWidgetResizable(true);scroll->setWidget(body);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);buttons->button(QDialogButtonBox::Save)->setText("保存");buttons->button(QDialogButtonBox::Save)->setObjectName("saveTask");buttons->button(QDialogButtonBox::Cancel)->setText("取消");connect(buttons,&QDialogButtonBox::accepted,this,&TaskDialog::save);connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
    auto *layout=new QVBoxLayout(this);layout->addWidget(scroll);layout->addWidget(buttons);
    for(auto *edit:QList<QLineEdit *>{quantity_,unit_,productivity_})
        connect(edit,&QLineEdit::textChanged,this,[this]{updateProduction();});
    connect(efficiency_,&QDoubleSpinBox::valueChanged,this,[this]{updateProduction();});
    connect(mode_,&QComboBox::currentIndexChanged,this,[this]{updateProduction();});
    connect(process_,&QComboBox::currentIndexChanged,this,[this]{updateProduction();});
    connect(type_,&QComboBox::currentIndexChanged,this,[this]{updateType();});connect(eventStatus_,&QComboBox::currentIndexChanged,this,[this]{updateType();});connect(trade_,&QComboBox::currentTextChanged,this,[this]{updateType();});updateType();if(summary_)type_->setEnabled(false);
}

void TaskDialog::enableResourceCreation(std::function<void()> create){
    auto *panel=new QWidget;
    auto *layout=new QVBoxLayout(panel);
    layout->setContentsMargins(0,0,0,0);
    auto *add=new QPushButton("新增资源…");
    add->setObjectName("inlineAddResource");
    add->setAutoDefault(false);
    layout->addWidget(add);
    resourceNote_=new QLabel("资源单独提交，取消任务后仍保留，可独立撤销。班组按工种自动分配。");
    resourceNote_->setWordWrap(true);
    resourceNote_->setTextFormat(Qt::PlainText);
    layout->addWidget(resourceNote_);
    int row;
    QFormLayout::ItemRole role;
    form_->getWidgetPosition(resources_,&row,&role);
    form_->insertRow(row+1,panel);
    auto visible=[this,panel]{form_->setRowVisible(panel,type_->currentData()!="milestone");};
    connect(type_,&QComboBox::currentIndexChanged,panel,visible);
    visible();
    connect(add,&QPushButton::clicked,this,[this,create]{
        if(type_->currentData()!="milestone")create();
    });
}

void TaskDialog::appendResourceCandidates(const QVector<pf::Resource> &resources){
    QSet<int> selected;for(const auto &r:original_.resources)selected.insert(r.id);
    for(const auto &r:original_.requirements)selected.insert(r.resourceId);
    if(resourceNote_){
        QStringList crews;
        for(const auto &r:resources)if(r.type==pf::ResourceType::Crew && r.enabled)crews<<r.name;
        resourceNote_->setText("资源已独立提交，取消任务后仍保留。班组由排程器自动分配。"+
            (crews.empty()?QString():QString("\n已启用班组：")+crews.join("、")));
    }
    QSet<int> known;
    for(auto *list:{spaces_,resources_})for(int i=0;i<list->count();++i)
        known.insert(list->item(i)->data(Qt::UserRole).toInt());
    for(const auto &r:resources){
        if(known.contains(r.id))continue;
        if(r.type==pf::ResourceType::Crew)continue;
        auto *list=r.type==pf::ResourceType::Workface || r.type==pf::ResourceType::Access?spaces_:resources_;
        QString type=r.type==pf::ResourceType::Workface?QStringLiteral("作业面"):r.type==pf::ResourceType::Access?(r.isWorkface?QStringLiteral("作业面＋路径"):QStringLiteral("通行区域")):r.type==pf::ResourceType::Equipment?QStringLiteral("设备"):r.type==pf::ResourceType::Inspector?QStringLiteral("检查人员"):QStringLiteral("资源");
        auto *item=new QListWidgetItem("["+type+"] "+r.name+(r.enabled?QString():QStringLiteral("（已停用）")),list);item->setData(Qt::UserRole,r.id);item->setFlags(item->flags()|Qt::ItemIsUserCheckable);item->setCheckState(selected.contains(r.id)?Qt::Checked:Qt::Unchecked);
        if(splitSummary_ && r.servesAsWorkface()) item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
    }
}

void TaskDialog::updateType() {
    const bool event=type_->currentData()=="milestone";
    const bool hasWork=original_.durationMinutes>0 || pf::token(original_.type)!=type_->currentData().toString();
    const bool canEditDuration=(!summary_ || (splitSummary_ && hasWork)) && !event;
    if (event) duration_->setValue(0);
    else if (canEditDuration && duration_->value()<=0) duration_->setValue(5.0/durationFactor_);
    calendar_->setEnabled(!event);noisy_->setEnabled(!event);if(event)noisy_->setChecked(false);eventStatus_->setEnabled(event);eventTime_->setEnabled(event && (eventStatus_->currentData()=="planned" || eventStatus_->currentData()=="occurred"));
    updateProduction();
}
void TaskDialog::updateProduction() {
    const bool event=type_->currentData()=="milestone";
    const bool usesCrew=type_->currentData()=="work" || type_->currentData()=="logistics";
    const bool hasWork=original_.durationMinutes>0 || pf::token(original_.type)!=type_->currentData().toString();
    const bool canEditDuration=(!summary_ || (splitSummary_ && hasWork)) && !event;
    const bool showProduction=!summary_ && !event;
    const bool canQuantity=showProduction && usesCrew;
    if(auto *model=qobject_cast<QStandardItemModel *>(mode_->model())){
        if(auto *item=model->item(mode_->findData("quantity"))){
            const auto flags=canQuantity?item->flags()|Qt::ItemIsEnabled:item->flags()&~Qt::ItemIsEnabled;
            if(item->flags()!=flags)item->setFlags(flags);
        }
    }
    if(!canQuantity && mode_->currentData().toString()=="quantity"){
        QSignalBlocker block(mode_);
        mode_->setCurrentIndex(mode_->findData("fixed"));
    }
    const bool quantityMode=showProduction && mode_->currentData().toString()=="quantity";
    for(auto *w:productionRows_)form_->setRowVisible(w,showProduction);
    mode_->setEnabled(showProduction);
    for(auto *w:QList<QWidget *>{quantity_,unit_,productivity_,efficiency_,syncProcess_})w->setEnabled(quantityMode);
    crewOccupancy_->setEnabled(usesCrew);
    if(quantityMode && independentCrew_->isChecked()){
        QSignalBlocker block(independentCrew_);
        independentCrew_->setChecked(false);
    }
    const bool independentVisible=usesCrew && (!summary_ || splitSummary_);
    independentCrew_->setVisible(independentVisible);
    independentCrew_->setEnabled(independentVisible && !quantityMode);
    const bool syncAvailable=quantityMode && process_->currentData().toInt()!=0;
    syncProcess_->setEnabled(syncAvailable);
    if(!syncAvailable){QSignalBlocker block(syncProcess_);syncProcess_->setChecked(false);}
    if(quantityMode && !lastQuantityMode_)savedDurationMinutes_=int(std::nearbyint(duration_->value()*durationFactor_));
    lastQuantityMode_=quantityMode;
    if(quantityMode){
        int minutes=0;QString message;
        if(productionForecast(minutes,message)){
            duration_->setValue(double(minutes)/durationFactor_);
            forecast_->setText(QStringLiteral("预计工期：%1（%2 分钟）。%3").arg(durationText(minutes),QString::number(minutes),message));
            forecast_->setStyleSheet(QString());
        }else{
            forecast_->setText(QStringLiteral("无法计算预计工期：")+message);
            forecast_->setStyleSheet(QStringLiteral("color:#b3261e;"));
        }
    }else{
        if(savedDurationMinutes_>0 && !event && canEditDuration)
            duration_->setValue(double(savedDurationMinutes_)/durationFactor_);
        savedDurationMinutes_=0;
        forecast_->setText(mode_->currentData()=="physical"?
            QStringLiteral("物理时间：工期按自然连续时间计算，不受工作日历与休息日限制。"):
            QStringLiteral("固定工期：按左侧工期排程。切换到“工程量驱动”后按 工程量 ÷（单位/班组小时 × 效率）自动计算工期。"));
        forecast_->setStyleSheet(QString());
    }
    duration_->setEnabled(canEditDuration && !quantityMode);
    durationUnit_->setEnabled(canEditDuration && !quantityMode);
    if (summary_ && !splitSummary_) crewRequirement_->setText(QStringLiteral("按各下级任务的班组设置排程。"));
    else if (!usesCrew) crewRequirement_->setText(QStringLiteral("此活动类型不要求施工班组。"));
    else if (independentCrew_->isChecked()) crewRequirement_->setText(QStringLiteral("此任务不占用共享班组。"));
    else crewRequirement_->setText(QStringLiteral("需要具备“%1”能力的班组；具体班组由排程器自动选择。").arg(trade_->currentText()));
}
bool TaskDialog::productionForecast(int &minutes,QString &message) const {
    bool okQuantity=false,okProductivity=false;
    const double quantity=QLocale::c().toDouble(quantity_->text().trimmed(),&okQuantity);
    const double productivity=QLocale::c().toDouble(productivity_->text().trimmed(),&okProductivity);
    const QString unit=unit_->text().trimmed();
    const double efficiency=efficiency_->value();
    if(!okQuantity || !std::isfinite(quantity) || quantity<=0){message=QStringLiteral("工程量须为大于 0 的数字");return false;}
    if(unit.isEmpty()){message=QStringLiteral("请填写单位（如 t、m2、m3）");return false;}
    if(!okProductivity || !std::isfinite(productivity) || productivity<=0){message=QStringLiteral("单位 / 班组小时须为大于 0 的数字");return false;}
    if(!(efficiency>0 && efficiency<=1)){message=QStringLiteral("效率须大于 0 且不超过 1");return false;}
    const double value=std::ceil(quantity/productivity/efficiency*60);
    if(!std::isfinite(value) || value<1 || value>double(std::numeric_limits<int>::max())){message=QStringLiteral("预计工期超出可表示范围");return false;}
    minutes=int(value);
    message=QStringLiteral("计算式：%1 %2 ÷（%3 %2/班组小时 × 效率 %4）")
        .arg(QString::number(quantity,'g',12),unit,QString::number(productivity,'g',12),QString::number(efficiency,'g',12));
    return true;
}
bool TaskDialog::syncProcess() const {
    return syncProcess_ && syncProcess_->isEnabled() && syncProcess_->isChecked() &&
        mode_->currentData().toString()=="quantity" && process_->currentData().toInt()!=0;
}
pf::Activity TaskDialog::task() const {
    auto t=original_;t.name=name_->text();t.type=pf::activityType(type_->currentData().toString());t.trade=trade_->currentText();t.calendar=pf::calendarType(calendar_->currentData().toString());t.noisy=noisy_->isChecked() && t.type!=pf::ActivityType::Milestone;
    if(t.type!=original_.type || t.type==pf::ActivityType::Construction || t.type==pf::ActivityType::Logistics)
        t.independentCrew=(t.type==pf::ActivityType::Construction || t.type==pf::ActivityType::Logistics) && independentCrew_->isChecked();
    if(editsSplitTotal() || (!summary_ && t.type!=pf::ActivityType::Milestone))
        t.durationMinutes=int(std::nearbyint(duration_->value()*durationFactor_));
    else if(!summary_)
        t.durationMinutes=0;
    if(!summary_ && t.type!=pf::ActivityType::Milestone){
        const bool usesCrew=t.type==pf::ActivityType::Construction || t.type==pf::ActivityType::Logistics;
        const QString mode=mode_->currentData().toString();
        t.crewOccupancy=crewOccupancy_->currentData().toString()=="full"?pf::OccupancyMode::FullActivitySpan:pf::OccupancyMode::ProductiveTime;
        if(mode=="quantity" && usesCrew){
            t.production.mode=pf::DurationMode::QuantityDriven;
            t.production.quantity=QLocale::c().toDouble(quantity_->text().trimmed());
            t.production.unit=unit_->text().trimmed();
            t.production.unitsPerCrewHour=QLocale::c().toDouble(productivity_->text().trimmed());
            t.production.efficiency=efficiency_->value();
            t.crewRequired=true;t.independentCrew=false;
            int minutes=0;QString message;
            if(productionForecast(minutes,message))t.durationMinutes=minutes;
        }else{
            t.production.mode=mode=="physical"?pf::DurationMode::Physical:pf::DurationMode::Fixed;
        }
    }
    int parent=parent_->currentData().toInt();t.parentId=parent?std::optional<int>(parent):std::nullopt;
    t.earliestStart=earliestEnabled_->isChecked()?pf::civil(earliest_->date(),earliest_->time()):QDateTime();t.eventStatus=t.type==pf::ActivityType::Milestone?pf::eventStatus(eventStatus_->currentData().toString()):pf::EventStatus::Derived;
    t.eventTime=(t.eventStatus==pf::EventStatus::Planned || t.eventStatus==pf::EventStatus::Occurred)?pf::civil(eventTime_->date(),eventTime_->time()):QDateTime();t.priority=priority_->value();int process=process_->currentData().toInt();t.processTemplateId=process?std::optional<int>(process):std::nullopt;t.notes=notes_->toPlainText();t.spatialOccupancy=pf::spatialOccupancy(occupancy_->currentData().toString());if(traffic_->value()!=initialTraffic_)t.trafficReduction=traffic_->value();return t;
}
QVector<int> TaskDialog::resourceIds() const {QVector<int> ids;for(auto *list:{spaces_,resources_})for(int i=0;i<list->count();++i)if(list->item(i)->checkState()==Qt::Checked)ids.append(list->item(i)->data(Qt::UserRole).toInt());return ids;}
bool TaskDialog::applyTradeToChildren() const{return applyTrade_->isChecked();}
bool TaskDialog::editsSplitTotal() const {
    return splitSummary_ && duration_->isEnabled();
}
void TaskDialog::save() {
    const auto name=name_->text().trimmed();
    const auto minimum=(original_.id && original_.durationMinutes>0 && original_.durationMinutes<5?1:5);
    if(name.isEmpty() || (duration_->isEnabled() && duration_->value()*durationFactor_<minimum-1e-7)){
        QMessageBox::warning(this,"任务无效",QString("请填写名称，非事件任务至少为 %1 分钟。").arg(minimum));
        return;
    }
    if(!summary_ && type_->currentData()!="milestone" && mode_->currentData().toString()=="quantity"){
        int minutes=0;QString message;
        if(!productionForecast(minutes,message)){
            QMessageBox::warning(this,"工程量设置无效",message);
            return;
        }
    }
    if(!commit || commit())accept();
}
