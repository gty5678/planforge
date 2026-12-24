#include "task_capabilities.h"
#include "disclosure_rules.h"
#include "pfl_form_p.h"
#include "task_dialog.h"
#include <QApplication>
#include <QJsonArray>
#include <QJsonObject>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDialogButtonBox>
#include <QToolTip>
#include <QDoubleSpinBox>
#include "form_layout.h"
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QScreen>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTabWidget>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>
#include "appearance.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace {
QFormLayout *addTaskForm(QVBoxLayout *layout){
    auto *form=new QFormLayout;
    configurePlanforgeForm(*form);
    layout->addLayout(form);
    return form;
}

QString fieldValue(const pf::text::Record &r,const QString &key){
    return r.fields.value(key).value;
}
void setField(pf::text::Record &r,const QString &key,const QString &value){
    if(fieldValue(r,key)==value)return;
    if(value.isEmpty())r.fields.remove(key);
    else r.fields[key]={{},value,false};
}
QString executionToken(pf::ExecutionStatus status){
    switch(status){
        case pf::ExecutionStatus::Unknown:return "unknown";
        case pf::ExecutionStatus::NotStarted:return "not_started";
        case pf::ExecutionStatus::InProgress:return "in_progress";
        case pf::ExecutionStatus::Suspended:return "suspended";
        case pf::ExecutionStatus::Completed:return "completed";
        case pf::ExecutionStatus::Cancelled:return "cancelled";
    }
    return "unknown";
}
QString token(pf::OccupancyMode mode){
    switch(mode){
        case pf::OccupancyMode::FullActivitySpan:return "full";
        case pf::OccupancyMode::ProductiveTime:return "productive";
        case pf::OccupancyMode::StartPhase:return "start";
        case pf::OccupancyMode::FinishPhase:return "finish";
        case pf::OccupancyMode::UntilReleaseEvent:return "until_release";
    }
    return "full";
}
pf::OccupancyMode occupancyMode(const QString &value){
    if(value=="productive")return pf::OccupancyMode::ProductiveTime;
    if(value=="start")return pf::OccupancyMode::StartPhase;
    if(value=="finish")return pf::OccupancyMode::FinishPhase;
    if(value=="until_release")return pf::OccupancyMode::UntilReleaseEvent;
    return pf::OccupancyMode::FullActivitySpan;
}
QString timestampText(const QDateTimeEdit *edit){
    const auto value=edit->dateTime();
    return pf::text::timestamp(pf::civil(value.date(),value.time()));
}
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
QWidget *buttonRow(std::initializer_list<QPushButton *> buttons){
    auto *panel=new QWidget;
    auto *bar=new QHBoxLayout(panel);
    bar->setContentsMargins(0,0,0,0);
    for(auto *button:buttons)bar->addWidget(button);
    bar->addStretch();
    return panel;
}
}

using namespace pf::ui;
using pf::ui::SummaryNavigationItem;

TaskDialog::TaskDialog(const Options &options,pf::Activity task,QWidget *parent,bool lockParent):
    QDialog(parent),original_(task),options_(options),features_(options.features){
    setWindowTitle(task.id?QStringLiteral("编辑任务/事件"):QStringLiteral("新增任务/事件"));
    QScreen *screen=parent?parent->screen():QGuiApplication::primaryScreen();
    const QRect available=screen?screen->availableGeometry():QRect();
    const int initialHeight=available.isValid()?std::clamp(int(available.height()*0.82),520,760):700;
    resize(860,initialHeight);setMinimumSize(620,420);setStyleSheet(pythonApplicationStyle());
    if(options_.document)originalRows_=options_.document->records();
    provisionalOwner_=QString("T")+QString::number(options_.provisionalTaskId>0?options_.provisionalTaskId:options_.document?options_.document->nextId("TASKS"):1);
    for(const auto &resource:options_.resources){
        resourceKeys_[resource.id]=pf::text::resourceId(resource);
        resourceNames_[resource.id]=pf::text::resourceId(resource)+" "+resource.name;
    }
    summary_=!options.descendants.empty();

    int minutes=summary_?int(std::min<qint64>(options.summary.minutes,INT_MAX)):task.durationMinutes;
    durationFactor_=minutes>0 && task.calendar==pf::CalendarType::Elapsed && minutes%1440==0?1440:
        minutes%480==0?480:minutes%60==0?60:1;
    if(minutes==0)durationFactor_=480;

    name_=new QLineEdit(task.name);name_->setObjectName("taskName");
    dayStart_=options.dayStart;
    parent_=new QComboBox;parent_->setObjectName("taskParent");parent_->addItem("无（顶层任务）",0);
    auto excluded=options.descendants;excluded.append(task.id);
    for(const auto &candidate:options.tasks)
        if(!excluded.contains(candidate.id))parent_->addItem(candidate.name,candidate.id);
    parent_->setCurrentIndex(std::max(0,parent_->findData(task.parentId.value_or(0))));parent_->setEnabled(!lockParent);
    type_=new QComboBox;type_->setObjectName("taskType");
    for(const auto &[label,code]:QVector<QPair<QString,QString>>{{"施工活动","work"},{"物流活动","logistics"},{"验收活动","inspection"},{"等待/养护","wait"},{"事件/里程碑","milestone"}})
        type_->addItem(label,code);
    type_->setCurrentIndex(type_->findData(pf::token(task.type)));
    duration_=new QDoubleSpinBox;duration_->setObjectName("durationValue");
    duration_->setDecimals(8);duration_->setRange(0,double(std::numeric_limits<int>::max())/durationFactor_);
    duration_->setSingleStep(5.0/durationFactor_);duration_->setValue(double(minutes)/durationFactor_);
    duration_->setToolTip("内部按整数分钟保存，非里程碑活动最小5分钟");
    durationUnit_=new QComboBox;durationUnit_->setObjectName("durationUnit");
    durationUnit_->addItem("工日",480);durationUnit_->addItem("自然日",1440);durationUnit_->addItem("小时",60);durationUnit_->addItem("分钟",1);
    durationUnit_->setCurrentIndex(std::max(0,durationUnit_->findData(durationFactor_)));
    connect(durationUnit_,&QComboBox::currentIndexChanged,this,[this]{
        if(rebuildingMode_)return;
        const int newFactor=durationUnit_->currentData().toInt();
        const bool elapsed=calendar_ && (calendar_->currentData().toString()=="elapsed" || type_->currentData()=="wait");
        if(newFactor<=0 || (newFactor==1440 && !elapsed)){
            rebuildDurationUnitModel();
            return;
        }
        const qint64 totalMinutes=qRound64(duration_->value()*durationFactor_);
        durationFactor_=newFactor;
        duration_->setMaximum(double(std::numeric_limits<int>::max())/durationFactor_);
        duration_->setSingleStep(5.0/durationFactor_);
        duration_->setValue(double(totalMinutes)/durationFactor_);
    });
    if(summary_)duration_->setToolTip("仅在明确选择均分时修改末级固定工期");
    const auto &production=task.production;
    const auto modeToken=production.mode==pf::DurationMode::Estimate?"estimate":production.mode==pf::DurationMode::QuantityDriven?"quantity":
        production.mode==pf::DurationMode::Physical?"physical":"fixed";
    mode_=new QComboBox;mode_->setObjectName("taskMode");
    modeSelection_=modeToken;
    mode_->setToolTip("固定工期按指定工期排程；工程量驱动按 工程量 ÷（单位/班组小时 × 效率）自动计算工期；物理时间按自然连续时间计算");
    period_=new QComboBox;period_->setObjectName("productionPeriod");
    period_->addItem("每有效小时",1);period_->addItem("每工日（8 小时）",8);
    periodMultiplier_=1;
    period_->setCurrentIndex(0);
    quantity_=new QLineEdit;quantity_->setObjectName("taskQuantity");quantity_->setPlaceholderText("如 12");quantity_->setMaxLength(64);
    if(production.quantity>0)quantity_->setText(QString::number(production.quantity,'g',17));
    unit_=new QLineEdit;unit_->setObjectName("taskUnit");unit_->setPlaceholderText("如 t、m2、m3");unit_->setMaxLength(64);unit_->setText(production.unit);
    productivity_=new QLineEdit;productivity_->setObjectName("taskProductivity");productivity_->setPlaceholderText("如 1.5");productivity_->setMaxLength(64);
    if(production.unitsPerCrewHour>0)productivity_->setText(QString::number(production.unitsPerCrewHour,'g',17));
    efficiency_=new QDoubleSpinBox;efficiency_->setObjectName("taskEfficiency");efficiency_->setDecimals(6);efficiency_->setRange(0.0001,1.0);efficiency_->setSingleStep(0.05);
    if(pf::usesProduction(production.mode) && production.efficiency>0){
        efficiency_->setMinimum(std::min(0.0001,production.efficiency));
        efficiency_->setValue(production.efficiency);
        for(int precision=7;precision<=17 && efficiency_->value()!=production.efficiency;++precision){
            efficiency_->setDecimals(precision);
            efficiency_->setMinimum(std::min(0.0001,production.efficiency));
            efficiency_->setValue(production.efficiency);
        }
        if(efficiency_->value()!=production.efficiency)materialized_.efficiency=production.efficiency;
    }
    efficiency_->setValue(production.efficiency>0 && production.efficiency<=1?production.efficiency:1.0);
    efficiency_->setToolTip("0 < 效率 ≤ 1，1 表示满效率");
    crewOccupancy_=new QComboBox;crewOccupancy_->setObjectName("taskCrewOccupancy");
    crewOccupancy_->addItem("工作区间（仅占用生产时间）","productive");crewOccupancy_->addItem("全程（含间歇）","full");
    crewOccupancy_->setCurrentIndex(std::max(0,crewOccupancy_->findData(task.crewOccupancy==pf::OccupancyMode::FullActivitySpan?"full":"productive")));
    crewOccupancy_->setToolTip("共享班组在任务全程还是仅生产区间被占用");
    forecast_=new QLabel;forecast_->setObjectName("taskForecast");forecast_->setWordWrap(true);forecast_->setTextFormat(Qt::PlainText);
    forecast_->setContentsMargins(0,6,0,6);
    forecast_->setMinimumHeight(2*forecast_->fontMetrics().lineSpacing()+12);
    syncProcess_=new QCheckBox("同步至所属工序标准");syncProcess_->setObjectName("taskSyncProcess");
    syncProcess_->setToolTip("把当前单位、单位/班组小时和效率写入“所属工序”的产能标准，之后引用该工序的任务沿用");
    trade_=new QComboBox;trade_->setObjectName("taskTrade");
    for(const auto &trade:options.trades)trade_->addItem(trade.name,trade.name);
    trade_->setEditable(true);
    if(trade_->findData(task.trade)<0)trade_->addItem(task.trade,task.trade);
    trade_->setCurrentIndex(std::max(0,trade_->findData(task.trade)));
    crewRequirement_=new QLabel;crewRequirement_->setObjectName("crewRequirement");crewRequirement_->setWordWrap(true);crewRequirement_->setTextFormat(Qt::PlainText);
    crewRequirement_->setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Preferred);
    crewRequirement_->setMinimumHeight(2*crewRequirement_->fontMetrics().lineSpacing()+8);
    crewPolicy_=new QComboBox;crewPolicy_->setObjectName("crewPolicy");
    crewPolicy_->addItem("无需共享班组","none");crewPolicy_->addItem("独立施工","independent");crewPolicy_->addItem("共享班组","shared");
    crewPolicySelection_=task.crewPolicy()==pf::Activity::CrewPolicy::Shared?"shared":
        task.crewPolicy()==pf::Activity::CrewPolicy::Independent?"independent":"none";
    crewPolicy_->setCurrentIndex(std::max(0,crewPolicy_->findData(crewPolicySelection_)));
    connect(crewPolicy_,&QComboBox::activated,this,[this]{policyChosen_=true;});
    connect(crewPolicy_,&QComboBox::currentIndexChanged,this,[this](int index){
        if(rebuildingMode_ || index<0)return;
        crewPolicySelection_=crewPolicy_->itemData(index).toString();
        updateProduction();
    });
    advanced_=new QCheckBox("高级属性（工序、工种和班组）");
    advanced_->setObjectName("taskAdvanced");
    advanced_->setChecked(task.needsSharedCrew() || task.processTemplateId.has_value());
    connect(advanced_,&QCheckBox::toggled,this,[this]{updateProduction();});
    applyTrade_=new QCheckBox("同步修改全部下级任务工种");applyTrade_->setObjectName("applyTrade");
    calendar_=new QComboBox;calendar_->setObjectName("taskCalendar");
    calendar_->addItem("按工作日历累计","working");calendar_->addItem("自然连续时间","elapsed");
    calendar_->setCurrentIndex(std::max(0,calendar_->findData(pf::token(task.calendar))));
    noisy_=new QCheckBox("施工期间产生明显噪音");noisy_->setObjectName("taskNoisy");noisy_->setChecked(task.noisy);
    noisy_->setToolTip("勾选后强制按工作日历排程，自动避开休息日和节假日");
    earliestEnabled_=new QCheckBox("指定最早开始日期");earliestEnabled_->setToolTip("只修改当前任务的最早开始日期");
    earliestEnabled_->setObjectName("earliestEnabled");earliestEnabled_->setChecked(task.earliestStart.isValid());
    earliest_=new QDateTimeEdit(task.earliestStart.isValid()?QDateTime(task.earliestStart.date(),task.earliestStart.time()):QDateTime(QDate::currentDate(),dayStart_));
    earliest_->setObjectName("earliestStart");earliest_->setCalendarPopup(true);earliest_->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
    earliest_->setEnabled(earliestEnabled_->isChecked());connect(earliestEnabled_,&QCheckBox::toggled,earliest_,&QDateTimeEdit::setEnabled);
    eventStatus_=new QComboBox;eventStatus_->setObjectName("eventStatus");
    for(const auto &[label,code]:QVector<QPair<QString,QString>>{{"由前序任务推导","derived"},{"预计发生","planned"},{"已实际发生","occurred"},{"尚未发生（阻断后续）","pending"}})
        eventStatus_->addItem(label,code);
    eventStatus_->setCurrentIndex(std::max(0,eventStatus_->findData(pf::token(task.eventStatus))));
    eventTime_=new QDateTimeEdit(task.eventTime.isValid()?QDateTime(task.eventTime.date(),task.eventTime.time()):QDateTime::currentDateTime());
    eventTime_->setCalendarPopup(true);eventTime_->setObjectName("eventTime");eventTime_->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
    priority_=new QSpinBox;priority_->setObjectName("taskPriority");priority_->setRange(-INT_MAX,INT_MAX);priority_->setValue(task.priority);
    priority_->setToolTip("资源冲突时优先安排数值较高的活动");
    process_=new QComboBox;process_->setObjectName("processTemplate");process_->addItem("无",0);
    auto templates=options.processes;
    for(const auto &p:templates)process_->addItem(p.id?QString::number(p.id)+" "+p.name:p.name,p.id);
    process_->setCurrentIndex(std::max(0,process_->findData(task.processTemplateId.value_or(0))));
    connect(process_,&QComboBox::currentIndexChanged,this,[this,templates]{
        for(const auto &entry:templates)if(entry.id==process_->currentData().toInt()){
            int index=trade_->findData(entry.defaultTrade);if(index>=0)trade_->setCurrentIndex(index);
        }
    });
    occupancy_=new QComboBox;occupancy_->setObjectName("spatialOccupancy");
    occupancy_->addItem("正常共享，不影响通行容量","normal");occupancy_->addItem("施工占用部分通行容量","reduce");occupancy_->addItem("扣减通道额定容量（禁行请设置空间状态）","close");
    occupancy_->setCurrentIndex(std::max(0,occupancy_->findData(pf::token(task.spatialOccupancy))));
    traffic_=new QDoubleSpinBox;traffic_->setObjectName("trafficReduction");traffic_->setDecimals(8);
    traffic_->setRange(0,std::max(9999.,task.trafficReduction));traffic_->setValue(task.trafficReduction);
    initialTraffic_=traffic_->value();traffic_->setSuffix(" 容量");
    traffic_->setEnabled(occupancy_->currentData()=="reduce");
    connect(occupancy_,&QComboBox::currentIndexChanged,this,[this]{applyFeatureVisibility();});
    notes_=new QPlainTextEdit(task.notes);notes_->setObjectName("taskNotes");notes_->setMinimumHeight(90);
    spaces_=new QListWidget;spaces_->setObjectName("spatialResources");
    resources_=new QListWidget;resources_->setObjectName("operationalResources");
    requirementTable_=new QTableWidget(0,5);requirementTable_->setObjectName("requirementTable");
    requirementTable_->setHorizontalHeaderLabels({"资源","数量","占用阶段","阶段分钟","释放事件"});
    requirementTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);requirementTable_->setMinimumHeight(140);

    categoryTabs_=new QTabWidget;categoryTabs_->setObjectName("taskCategories");
    buildBasicPage();buildDurationPage();buildResourcePage();buildSpacePage();
    buildDependencyPage();buildMaterialPage();buildActualPage();buildResultPage();
    connect(categoryTabs_,&QTabWidget::currentChanged,this,[this](int index){
        if(index!=5)restoreMaterialSearchIfNeeded();
        if(index==2)refreshRequirementEventOptions();
    });

    auto *header=new QWidget;
    auto *headerLayout=new QHBoxLayout(header);
    headerLayout->setContentsMargins(0,0,0,0);
    taskContext_=new QLabel;taskContext_->setObjectName("taskContext");taskContext_->setTextFormat(Qt::PlainText);
    relatedNotice_=new QLabel;relatedNotice_->setObjectName("relatedNotice");relatedNotice_->setTextFormat(Qt::PlainText);relatedNotice_->setStyleSheet("color:#8a5a00;");
    applyStatus_=new QLabel;applyStatus_->setObjectName("taskApplyNotice");applyStatus_->setTextFormat(Qt::PlainText);
    applyStatus_->setStyleSheet("color:#1b5e20;");
    usageSummary_=new QLabel;usageSummary_->setObjectName("taskUsageSummary");usageSummary_->setTextFormat(Qt::PlainText);
    usageSummary_->setStyleSheet("color:#455a64;");
    summaryBlock_=new QWidget;
    summaryBlock_->setObjectName("taskSummaryBlock");
    auto *summaryLayout=new QVBoxLayout(summaryBlock_);
    summaryLayout->setContentsMargins(0,0,0,0);summaryLayout->setSpacing(2);
    summaryLayout->addWidget(usageSummary_);
    summaryLinks_=new QWidget;
    summaryLinks_->setObjectName("taskSummaryLinks");
    auto *linksLayout=new QHBoxLayout(summaryLinks_);
    linksLayout->setContentsMargins(0,0,0,0);linksLayout->setSpacing(8);
    linksLayout->addStretch();
    summaryLayout->addWidget(summaryLinks_);
    summaryLinks_->setVisible(false);
    summaryTempNotice_=new QLabel;
    summaryTempNotice_->setObjectName("summaryTempNotice");
    summaryTempNotice_->setTextFormat(Qt::PlainText);
    summaryTempNotice_->setWordWrap(true);
    summaryTempNotice_->setStyleSheet("color:#0d47a1;");
    summaryTempNotice_->setVisible(false);
    summaryLayout->addWidget(summaryTempNotice_);
    headerLayout->addWidget(taskContext_,1);headerLayout->addWidget(summaryBlock_);
    headerLayout->addWidget(applyStatus_);headerLayout->addWidget(relatedNotice_);
    refreshTaskContext();
    connect(name_,&QLineEdit::textChanged,this,[this]{refreshTaskContext();});

    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Cancel);
    auto *applyButton=buttons->addButton("应用",QDialogButtonBox::ApplyRole);
    applyButton->setObjectName("applyTask");applyButton->setAutoDefault(false);
    auto *applyClose=buttons->addButton("应用并关闭",QDialogButtonBox::AcceptRole);
    applyClose->setObjectName("saveTask");applyClose->setAutoDefault(false);
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    applyButton->setToolTip("提交当前未应用修改到内存 PFL 文档，编辑器保持打开");
    applyClose->setToolTip("提交当前修改到内存 PFL 文档并关闭编辑器");
    connect(applyButton,&QPushButton::clicked,this,&TaskDialog::applyOnly);
    connect(applyClose,&QPushButton::clicked,this,&TaskDialog::save);
    connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
    auto *layout=new QVBoxLayout(this);
    layout->addWidget(header);
    auto *quick=addTaskForm(layout);
    quick->addRow("任务名称 *",name_);
    durationPanel_=new QWidget;
    auto *row=new QHBoxLayout(durationPanel_);row->setContentsMargins(0,0,0,0);
    row->addWidget(duration_,1);row->addWidget(durationUnit_);
    if(summary_){
        auto *reference=new QLabel(QString("原工期参考 %1 分钟 · 末级工时合计 %2 分钟 · 重算跨度见排程结果")
            .arg(task.durationMinutes).arg(options.summary.minutes));
        reference->setObjectName("summaryDurations");
        quick->addRow(reference);
        distribute_=new QCheckBox("将以下总工期均分给末级任务");
        distribute_->setObjectName("distributeDuration");
        distribute_->setEnabled(options.summary.canDistribute);
        if(!options.summary.canDistribute)distribute_->setToolTip("末级任务含实绩、基线或施工方式，不能均分");
        quick->addRow(distribute_);
        connect(distribute_,&QCheckBox::toggled,this,[this]{updateProduction();});
    }
    quick->addRow(summary_?"下级任务合计工期":"工期",durationPanel_);
    quickForm_=quick;
    layout->addWidget(categoryTabs_,1);
    setTabOrder(name_,duration_);setTabOrder(duration_,durationUnit_);setTabOrder(durationUnit_,parent_);
    name_->setFocus();
    if(!summary_){
        auto *shortcuts=new QHBoxLayout;
        auto link=[&](QString name,int index){
            auto *button=new QPushButton;
            button->setObjectName(name);
            button->setAutoDefault(false);
            shortcuts->addWidget(button);
            connect(button,&QPushButton::clicked,this,[this,index]{
                categoryTabs_->setCurrentIndex(index);
                if(index==0){
                    advanced_->setChecked(true);
                    crewPolicy_->setFocus();
                }
            });
            return button;
        };
        relationLink_=link("relationSummary",4);
        crewLink_=link("crewSummary",0);
        resourceLink_=link("resourceSummary",2);
        spaceLink_=link("spaceSummary",3);
        materialLink_=link("materialSummary",5);
        actualLink_=link("actualSummary",6);
        for(auto *check:{actualStartEnabled_,actualFinishEnabled_,actualResumeEnabled_})
            connect(check,&QCheckBox::toggled,this,&TaskDialog::refreshSummaries);
        for(auto *edit:{actualRemaining_,actualCompleted_})
            connect(edit,&QLineEdit::textChanged,this,&TaskDialog::refreshSummaries);
        for(auto *combo:{actualStatus_,actualCrew_})
            connect(combo,&QComboBox::currentTextChanged,this,&TaskDialog::refreshSummaries);
        connect(actualWorkTable_->model(),&QAbstractItemModel::rowsInserted,this,&TaskDialog::refreshSummaries);
        connect(actualWorkTable_->model(),&QAbstractItemModel::rowsRemoved,this,&TaskDialog::refreshSummaries);
        shortcuts->addStretch();
        layout->addLayout(shortcuts);
    }
    layout->addWidget(buttons);

    for(auto *edit:QList<QLineEdit *>{quantity_,unit_,productivity_})
        connect(edit,&QLineEdit::textChanged,this,[this]{updateProduction();});
    connect(duration_,&QDoubleSpinBox::valueChanged,this,[this]{materialized_.duration.reset();});
    connect(productivity_,&QLineEdit::textChanged,this,[this]{materialized_.productivity.reset();});
    connect(trade_,&QComboBox::currentTextChanged,this,[this]{materialized_.trade.clear();});
    connect(efficiency_,&QDoubleSpinBox::valueChanged,this,[this]{materialized_.efficiency.reset();updateProduction();});
    connect(period_,&QComboBox::currentIndexChanged,this,[this](int index){
        Q_UNUSED(index);
        if(rebuildingMode_)return;
        const int next=std::max(1,period_->currentData().toInt());
        bool ok=false;double rate=QLocale::c().toDouble(productivity_->text(),&ok);
        if(ok && next!=periodMultiplier_)
            productivity_->setText(QString::number(rate*double(next)/double(periodMultiplier_),'g',17));
        periodMultiplier_=next;
        updateProduction();
    });
    connect(duration_,&QDoubleSpinBox::valueChanged,this,[this]{
        if(!rebuildingMode_ && convertingEstimate_ && modeSelection_=="fixed")updateProduction();
    });
    connect(mode_,&QComboBox::currentIndexChanged,this,[this](int index){
        if(rebuildingMode_ || index<0)return;
        const auto next=mode_->itemData(index).toString();
        if(next.isEmpty() || next==modeSelection_)return;
        const auto previous=modeSelection_;
        if(next=="estimate" && previous=="fixed" && !convertingEstimate_)
            manualDuration_=qRound64(duration_->value()*durationFactor_);
        if(previous=="estimate" && next!="estimate"){
            int minutes=0;QString error;
            if(!productionForecast(minutes,error)){
                if(!productionApplyFailed_){
                    modeSelection_=previous;
                    rebuildProductionModeModel();
                    updateProduction();
                    return;
                }
                convertingEstimate_=false;
            }else{
                convertingEstimate_=true;
                savedDurationMinutes_=minutes;
            }
        }
        if(next=="estimate")productionApplyFailed_=false;
        modeSelection_=next;
        updateProduction();
    });
    connect(process_,&QComboBox::currentIndexChanged,this,[this]{updateProduction();});
    connect(calendar_,&QComboBox::currentIndexChanged,this,[this]{updateProduction();});
    connect(type_,&QComboBox::currentIndexChanged,this,[this]{
        const bool originalCrew=TaskCapabilities::forType(original_.type,summary_).crew;
        if((!original_.id || !originalCrew) && !policyChosen_ && modeSelection_!="quantity"){
            crewPolicySelection_=type_->currentData()=="logistics"?"shared":"none";
            rebuildCrewPolicyModel(crewPolicySelection_);
        }
        updateType();
    });
    connect(eventStatus_,&QComboBox::currentIndexChanged,this,[this]{updateType();});
    connect(trade_,&QComboBox::currentTextChanged,this,[this]{updateType();});
    connect(spaces_,&QListWidget::itemChanged,this,[this]{
        if(buildingRequirements_)return;
        rebuildRequirementTable();
        applyFeatureVisibility();
    });
    connect(resources_,&QListWidget::itemChanged,this,[this]{
        if(buildingRequirements_)return;
        rebuildRequirementTable();
        applyFeatureVisibility();
    });
    appendResourceCandidates(options.resources);
    updateType();
    if(summary_)type_->setEnabled(false);
    selectCategory("basic");
    applyFeatureVisibility();
}

QString TaskDialog::ownerKey() const {
    return original_.id?pf::text::activityId(original_):provisionalOwner_;
}
void TaskDialog::refreshSummaries(){
    if(!relationLink_)return;
    const auto caps=TaskCapabilities::forType(pf::activityType(type_->currentData().toString()),summary_);
    relationLink_->setText(QString("前置 / 后继（%1）").arg(dependencyTree_->topLevelItemCount()));
    crewLink_->setVisible(caps.crew);
    crewLink_->setText(crewPolicy_->currentText());
    auto checked=[](QListWidget *list){
        int count=0;
        for(int i=0;i<list->count();++i)if(list->item(i)->checkState()==Qt::Checked)++count;
        return count;
    };
    auto showCount=[](QPushButton *button,QString title,int count){
        button->setVisible(count>0);
        button->setText(title+" "+QString::number(count));
    };
    showCount(resourceLink_,"资源",caps.execution()?checked(resources_):0);
    showCount(spaceLink_,"作业面与条件",(caps.event?0:checked(spaces_))+conditionTree_->topLevelItemCount()+effectTree_->topLevelItemCount());
    showCount(materialLink_,"材料",caps.execution()?materialTree_->topLevelItemCount():0);
    const bool actual=actualStatus_->currentData()!="unknown" || actualStartEnabled_->isChecked() ||
        actualFinishEnabled_->isChecked() || actualResumeEnabled_->isChecked() ||
        !actualRemaining_->text().trimmed().isEmpty() || !actualCompleted_->text().trimmed().isEmpty() ||
        (!actualCrew_->currentText().trimmed().isEmpty() && actualCrew_->currentText()!="—");
    showCount(actualLink_,"施工实绩",caps.execution()?int(actual)+actualWorkTable_->rowCount()+occupancyTree_->topLevelItemCount():0);
}
void TaskDialog::setConditionSummary(const QString &summary,const QVector<SummaryNavigationItem> &items){
    conditionSummary_=summary;
    conditionSummarySet_=true;
    summaryItems_=items;
    rebuildSummaryLinks();
    if(!usageSummary_)return;
    usageSummary_->setText(conditionSummary_);
    usageSummary_->setToolTip(conditionSummary_);
    usageSummary_->setVisible(!conditionSummary_.isEmpty() || !summaryItems_.isEmpty());
    if(usageSummary_->parentWidget() && usageSummary_->parentWidget()->layout())
        usageSummary_->parentWidget()->layout()->activate();
}
void TaskDialog::setConditionItems(const QVector<SummaryNavigationItem> &items){
    summaryItems_=items;
    rebuildSummaryLinks();
}
void TaskDialog::rebuildSummaryLinks(){
    if(!summaryLinks_)return;
    auto *layout=qobject_cast<QHBoxLayout *>(summaryLinks_->layout());
    if(!layout)return;
    while(QLayoutItem *entry=layout->takeAt(0)){
        if(auto *widget=entry->widget())widget->deleteLater();
        delete entry;
    }
    auto safe=[](QString text){
        for(QChar &c:text)if(!c.isLetterOrNumber() && c!='_' && c!='-')c='_';
        return text;
    };
    for(int i=0;i<summaryItems_.size();++i){
        const auto item=summaryItems_[i];
        auto *button=new QPushButton(item.label,summaryLinks_);
        // Include the record key / field so several hidden conditions that share
        // the same owning task stay individually addressable (mouse and keyboard).
        QStringList nameParts{"summaryLink",safe(item.target.kind.isEmpty()?"field":item.target.kind)};
        if(!item.target.id.isEmpty())nameParts<<safe(item.target.id);
        if(!item.field.isEmpty())nameParts<<safe(item.field);
        if(!item.rowKey.isEmpty() && item.rowKey!=item.target.id)nameParts<<safe(item.rowKey);
        if(nameParts.size()==2)nameParts<<"item"+QString::number(i);
        button->setObjectName(nameParts.join('_'));
        button->setProperty("navKind",item.target.kind);
        button->setProperty("navId",item.target.id);
        button->setProperty("navSubpage",item.target.subpage);
        button->setProperty("navSection",item.target.section);
        button->setProperty("navRecordKey",item.target.recordKey);
        button->setProperty("targetField",item.field);
        button->setProperty("targetCategory",item.category);
        button->setProperty("rowKey",item.rowKey);
        button->setProperty("inForm",item.inForm);
        button->setAccessibleName("定位条件："+item.label);
        button->setToolTip(item.inForm
            ? QStringLiteral("在原表单临时展开并聚焦：")+item.label
            : QStringLiteral("定位到：")+item.label);
        button->setStyleSheet("QPushButton{border:none;background:transparent;color:#1565c0;text-decoration:underline;padding:0 2px;text-align:left;} QPushButton:focus{border:1px dotted #1565c0;}");
        button->setAutoDefault(false);
        button->setFocusPolicy(Qt::StrongFocus);
        connect(button,&QPushButton::clicked,this,[this,item,button]{
            lastSummaryFocus_=button;
            lastSummaryKey_=button->objectName();
            activateSummaryItem(item);
        });
        layout->addWidget(button);
    }
    layout->addStretch();
    summaryLinks_->setVisible(!summaryItems_.isEmpty());
}
void TaskDialog::revealTemporaryRow(QFormLayout *form,QWidget *row){
    if(!form || !row)return;
    if(!temporaryRowBusinessAllowed(row))return;
    if(!temporaryRows_.contains({form,row}))temporaryRows_.append({form,row});
    form->setRowVisible(row,true);
    row->setVisible(true);
}
void TaskDialog::revealTemporaryTab(int index){
    if(!categoryTabs_ || index<0 || index>=categoryTabs_->count())return;
    temporaryTabs_.insert(index);
    categoryTabs_->setTabVisible(index,true);
    categoryTabs_->setTabEnabled(index,true);
}
void TaskDialog::resumeAfterNavigation(){
    if(lastSummaryFocus_ && lastSummaryFocus_->isVisible()){
        lastSummaryFocus_->setFocus(Qt::OtherFocusReason);
        return;
    }
    if(!lastSummaryKey_.isEmpty()){
        if(auto *button=findChild<QPushButton *>(lastSummaryKey_); button && button->isVisible()){
            lastSummaryFocus_=button;
            button->setFocus(Qt::OtherFocusReason);
            return;
        }
    }
    name_->setFocus(Qt::OtherFocusReason);
}
void TaskDialog::activateSummaryItem(const SummaryNavigationItem &item){
    if(item.inForm && locateSummaryItem(item))return;
    if(item.target.kind.isEmpty() && item.target.id.isEmpty() && item.target.section.isEmpty())return;
    emit navigationRequested(item.target);
}
void TaskDialog::restoreMaterialSearchIfNeeded(const QString &keepKey){
    if(!materialSearchTemporary_ || !materialSearch_)return;
    if(!keepKey.isEmpty() && keepKey==materialSearchTempKey_)return;
    const auto backup=materialSearchBackup_;
    materialSearchTemporary_=false;
    materialSearchTempKey_.clear();
    materialSearchBackup_.clear();
    materialSearch_->setText(backup);
}
void TaskDialog::reportFormLocateIssue(const QString &message){
    if(summaryTempNotice_){summaryTempNotice_->setText(message);summaryTempNotice_->setVisible(true);}
}
void TaskDialog::selectExactTreeRow(QTreeWidget *tree,const QString &rowKey,bool &ok,int &matches){
    ok=false;matches=0;
    if(!tree)return;
    QTreeWidgetItem *match=nullptr;
    if(!rowKey.isEmpty()){
        for(int i=0;i<tree->topLevelItemCount();++i){
            auto *item=tree->topLevelItem(i);
            if(item->data(0,Qt::UserRole+1).toString()==rowKey){++matches;match=item;}
        }
        if(matches==0)for(int i=0;i<tree->topLevelItemCount();++i){
            auto *item=tree->topLevelItem(i);
            if(item->data(0,Qt::UserRole).toString()==rowKey || item->text(0)==rowKey || item->text(0).startsWith(rowKey+" ")){
                ++matches;match=item;
            }
        }
    }
    if(matches==1 && match){
        tree->setCurrentItem(match);
        tree->scrollToItem(match);
        ok=true;
    }else{
        tree->clearSelection();
        tree->setCurrentItem(nullptr);
    }
}
bool TaskDialog::locateRequirementInForm(const QString &resourceKey,int column,const QString &fieldHint,const QString &group,const QString &rowLabel){
    if(!categoryTabs_)return false;
    revealTemporaryTab(2);
    if(resourceForm_ && requirementTable_){
        revealTemporaryRow(resourceForm_,requirementTable_);
        resourceForm_->setRowVisible(requirementTable_,requirementTable_->rowCount()>0);
    }
    applyFeatureVisibility();
    categoryTabs_->setCurrentIndex(2);
    syncRequirementColumns();
    if(!locateRequirementRow(resourceKey,column,fieldHint))return false;
    reportFormLocateIssue(QStringLiteral("临时展开：%1 / %2（仅本次查看，不改变编辑深度）")
        .arg(group.isEmpty()?QStringLiteral("班组与资源"):group,
             rowLabel.isEmpty()?QStringLiteral("资源需求行"):rowLabel));
    return true;
}
bool TaskDialog::locateSummaryItem(const SummaryNavigationItem &item){
    if(!categoryTabs_)return false;
    const QHash<QString,int> indexes{{"basic",0},{"duration",1},{"resources",2},{"spatial",3},
        {"dependencies",4},{"materials",5},{"actuals",6},{"results",7}};
    const int index=indexes.value(item.category,-1);
    if(index<0 || index>=categoryTabs_->count())return false;
    if(item.category!="materials" && materialSearchTemporary_)restoreMaterialSearchIfNeeded();
    revealTemporaryTab(index);
    categoryTabs_->setCurrentIndex(index);
    QWidget *focus=nullptr;
    QString group;
    QString rowLabel;
    bool alreadyFocused=false;
    if(item.category=="basic"){
        const QString field=item.field;
        if(field=="taskTrade" || field=="taskProcess" || field=="taskCrewPolicy" || field=="taskAdvanced" ||
           field=="processTemplate" || field=="crewPolicy" || field=="trade"){
            revealTemporaryRow(basicForm_,advanced_);
            advanced_->setVisible(true);
            advanced_->setChecked(true);
            group=QStringLiteral("基本属性 / 高级属性（工序、工种和班组）");
            if(field=="processTemplate" || field=="taskProcess"){
                revealTemporaryRow(basicForm_,process_);focus=process_;rowLabel="所属工序行";
            }else if(field=="taskTrade" || field=="trade"){
                revealTemporaryRow(basicForm_,trade_);revealTemporaryRow(basicForm_,crewRequirement_);
                focus=trade_;rowLabel="工种行";
            }else{
                revealTemporaryRow(basicForm_,crewPolicy_);revealTemporaryRow(basicForm_,crewRequirement_);
                focus=crewPolicy_;rowLabel="班组方式行";
            }
        }else if(field=="taskName"){
            focus=name_;group="基本属性";rowLabel="任务名称";
        }
    }else if(item.category=="duration"){
        const QString field=item.field;
        group=QStringLiteral("工期与生产率");
        if(field=="earliestStart" || field=="earliestEnabled" || field=="taskCalendar" || field=="calendar"){
            revealTemporaryRow(form_,calendar_);
            revealTemporaryRow(form_,earliestRow_);
            const bool calendarField=(field=="taskCalendar" || field=="calendar");
            focus=calendarField?static_cast<QWidget *>(calendar_):static_cast<QWidget *>(earliest_);
            rowLabel=calendarField?"时间类型行":"日期约束行";
        }else if(field=="taskNoisy" || field=="noisy"){
            revealTemporaryRow(form_,noisy_);focus=noisy_;rowLabel="噪音限制行";
        }else if(field=="durationValue" || field=="duration"){
            focus=duration_;rowLabel="工期行";
        }else if(field=="taskQuantity"){
            revealTemporaryRow(form_,quantity_);focus=quantity_;rowLabel="工程量行";
        }else if(field=="taskUnit"){
            revealTemporaryRow(form_,unit_);focus=unit_;rowLabel="单位行";
        }else if(field=="taskProductivity"){
            revealTemporaryRow(form_,productivity_);focus=productivity_;rowLabel="产量行";
        }else if(field=="taskEfficiency"){
            revealTemporaryRow(form_,efficiency_);focus=efficiency_;rowLabel="效率行";
        }else if(field=="executionModes"){
            expandedMethods_=true;refreshMethods();
            focus=methods_;rowLabel="施工方式";
        }else if(field=="taskMode"){
            focus=mode_;rowLabel="工期模式行";
        }else if(field=="taskForecast"){
            focus=forecast_;rowLabel="预计工期行";
        }else{
            revealTemporaryRow(form_,calendar_);revealTemporaryRow(form_,earliestRow_);
            focus=earliestEnabled_;rowLabel="日期约束行";
        }
    }else if(item.category=="dependencies"){
        group="前后置关系";rowLabel="关系列表";
        bool ok=false;int matches=0;
        selectExactTreeRow(dependencyTree_,item.rowKey,ok,matches);
        if(item.rowKey.isEmpty() && dependencyTree_)dependencyTree_->setCurrentItem(nullptr);
        focus=dependencyTree_;
    }else if(item.category=="materials"){
        group="材料需求";rowLabel="材料需求行";
        const QString key=item.rowKey.isEmpty()?item.target.id:item.rowKey;
        if(key.isEmpty()){
            reportFormLocateIssue(QStringLiteral("无法唯一定位材料需求：缺少材料记录键，留在材料需求分组。"));
            if(materialTree_){materialTree_->clearSelection();materialTree_->setFocus(Qt::OtherFocusReason);}
            return true;
        }
        restoreMaterialSearchIfNeeded(key);
        if(materialTree_)materialTree_->setVisible(true);
        bool ok=false;int matches=0;
        selectExactTreeRow(materialTree_,key,ok,matches);
        if(matches==0){
            reportFormLocateIssue(QStringLiteral("无法定位材料需求 %1：目标不存在或已删除，留在材料需求分组。").arg(key));
            if(materialTree_)materialTree_->setFocus(Qt::OtherFocusReason);
            return true;
        }
        if(matches>1){
            reportFormLocateIssue(QStringLiteral("无法唯一定位材料需求 %1：存在 %2 条匹配，请先核对记录键。").arg(key).arg(matches));
            if(materialTree_)materialTree_->setFocus(Qt::OtherFocusReason);
            return true;
        }
        if(materialTree_ && materialTree_->currentItem() && materialTree_->currentItem()->isHidden()){
            if(!materialSearchTemporary_){
                materialSearchBackup_=materialSearch_?materialSearch_->text():QString();
                materialSearchTempKey_=key;
                materialSearchTemporary_=true;
            }
            if(materialSearch_)materialSearch_->clear();
            if(materialTree_->currentItem())materialTree_->scrollToItem(materialTree_->currentItem());
        }
        focus=materialTree_;
    }else if(item.category=="spatial"){
        group="作业面与空间";
        if(item.field=="conditionTree" || item.field=="effectTree"){
            auto *tree=item.field=="conditionTree"?conditionTree_:effectTree_;
            rowLabel=item.field=="conditionTree"?"空间前提行":"完成效果行";
            if(tree && spaceForm_)revealTemporaryRow(spaceForm_,tree);
            applyFeatureVisibility();
            bool ok=false;int matches=0;
            selectExactTreeRow(tree,item.rowKey,ok,matches);
            if(!ok){
                if(item.rowKey.isEmpty())
                    reportFormLocateIssue(QStringLiteral("无法唯一定位%1：缺少记录键，留在作业面与空间分组。").arg(rowLabel));
                else if(matches==0)
                    reportFormLocateIssue(QStringLiteral("无法定位%1 %2：目标不存在或已删除，留在作业面与空间分组。").arg(rowLabel,item.rowKey));
                else
                    reportFormLocateIssue(QStringLiteral("无法唯一定位%1 %2：存在 %3 条匹配，请先核对记录键。").arg(rowLabel,item.rowKey).arg(matches));
                if(tree)tree->setFocus(Qt::OtherFocusReason);
                return true;
            }
            focus=tree;
        }else{
            rowLabel="空间行";
            if(spaces_ && spaceForm_)revealTemporaryRow(spaceForm_,spaces_);
            focus=spaces_;
        }
    }else if(item.category=="resources"){
        group="班组与资源";rowLabel="资源行";
        if(item.field=="operationalResources" || item.field=="resources"){
            focus=resources_;
        }else if(item.field=="requirementTable"){
            revealTemporaryRow(resourceForm_,requirementTable_);
            resourceForm_->setRowVisible(requirementTable_,true);
            if(item.rowKey.isEmpty()){
                reportFormLocateIssue(QStringLiteral("无法唯一定位资源需求：缺少资源记录键，留在班组与资源分组。"));
                requirementTable_->clearSelection();
                requirementTable_->setFocus(Qt::OtherFocusReason);
                return true;
            }
            if(!locateRequirementRow(item.rowKey,2,item.hint)){
                requirementTable_->setFocus(Qt::OtherFocusReason);
                return true;
            }
            alreadyFocused=true;
            rowLabel="资源需求行";
        }else{
            focus=resources_;
        }
    }else if(item.category=="actuals"){
        group="施工实绩";rowLabel="实绩行";
        const QString field=item.field;
        if(field=="actualRemaining")focus=static_cast<QWidget *>(actualRemaining_);
        else if(field=="actualCompleted")focus=static_cast<QWidget *>(actualCompleted_);
        else if(field=="actualCrew")focus=static_cast<QWidget *>(actualCrew_);
        else if(field=="actualWork" || field=="actualWorkTable")focus=static_cast<QWidget *>(actualWorkTable_);
        else if(field=="actualOccupancy" || field=="occupancyTree")focus=static_cast<QWidget *>(occupancyTree_);
        else if(field=="actualStart")focus=static_cast<QWidget *>(actualStart_);
        else if(field=="actualFinish")focus=static_cast<QWidget *>(actualFinish_);
        else if(field=="actualResume")focus=static_cast<QWidget *>(actualResume_);
        else focus=static_cast<QWidget *>(actualStatus_);
        refreshActualState();
        if(focus && focus->isHidden()){
            // Do not force an inapplicable state editor open; focus the selector
            // that controls the row instead and keep the validation notice visible.
            focus=actualStatus_;rowLabel="执行状态行";
        }
    }
    // Re-run visibility rules with the temporary reveals active; keep drafts.
    if(item.category=="basic" && advanced_->isChecked())updateProduction();
    applyFeatureVisibility();
    bool located=true;
    if(focus && (!focus->isVisible() || !focus->isEnabled())){
        QWidget *fallback=nullptr;
        if(item.category=="duration" && mode_ && mode_->isVisible() && mode_->isEnabled()){
            fallback=mode_;group=QStringLiteral("工期与生产率");rowLabel=QStringLiteral("工期模式行");
        }else if(item.category=="basic" && name_ && name_->isVisible() && name_->isEnabled()){
            fallback=name_;group=QStringLiteral("基本属性");rowLabel=QStringLiteral("任务名称");
        }
        if(fallback){
            reportFormLocateIssue(QStringLiteral("目标字段在当前业务方式下不适用，已返回可操作的选择器。"));
            focus=fallback;located=false;
        }else{
            reportFormLocateIssue(QStringLiteral("目标字段当前不可见或不可用，未展开。"));
            focus=nullptr;located=false;
        }
    }
    if(summaryTempNotice_ && located){
        QStringList parts;
        if(!group.isEmpty())parts<<group;
        if(!rowLabel.isEmpty())parts<<rowLabel;
        const QString where=parts.isEmpty()?QStringLiteral("目标字段"):parts.join(" / ");
        summaryTempNotice_->setText(QStringLiteral("临时展开：%1（仅本次查看，不改变编辑深度）").arg(where));
        summaryTempNotice_->setVisible(true);
    }
    if(focus && !alreadyFocused){
        focus->setFocus(Qt::OtherFocusReason);
        if(auto *view=qobject_cast<QAbstractItemView *>(focus)){
            if(view->currentIndex().isValid())view->scrollTo(view->currentIndex());
        }
    }
    return true;
}
void TaskDialog::refreshTaskContext(){
    const auto id=original_.id?pf::text::activityId(original_):provisionalOwner_;
    const auto text=name_->text().trimmed();
    taskContext_->setText((original_.id?"编辑任务 ":"新增任务 ")+(id.isEmpty()?QString():id)+" · "+(text.isEmpty()?QStringLiteral("（未命名）"):text)+
        (summary_?" · 汇总任务":""));
    taskContext_->setToolTip("对象编号用于事务定位；修改名称不会改变编号。");
    if(usageSummary_){
        if(conditionSummarySet_){
            usageSummary_->setText(conditionSummary_);
            usageSummary_->setToolTip(conditionSummary_);
            usageSummary_->setVisible(!conditionSummary_.isEmpty());
            return;
        }
        int requirementCount=original_.requirements.size();
        int spaceCount=0;
        for(const auto &r:original_.resources)
            if(r.servesAsWorkface() || r.type==pf::ResourceType::Access) ++spaceCount;
        int materialCount=0;
        if(options_.document && original_.id){
            const auto key=pf::text::activityId(original_);
            for(const auto &r:options_.document->records())
                if(r.at.section=="MATERIAL_DEMANDS" && fieldValue(r,"@id")==key) ++materialCount;
        }
        QStringList parts;
        if(requirementCount) parts<<QString("%1 个资源需求").arg(requirementCount);
        if(spaceCount) parts<<QString("%1 个作业面").arg(spaceCount);
        if(materialCount) parts<<QString("%1 项材料需求").arg(materialCount);
        usageSummary_->setText(parts.isEmpty()?QString():"另有 "+parts.join("、"));
        usageSummary_->setVisible(!parts.isEmpty());
    }
}
void TaskDialog::noteRelatedPending(){
    if(!relatedNotice_)return;
    if(!pending_.isEmpty())relatedNotice_->setText(QString("已暂存 %1 条附属记录，保存时与任务一并提交").arg(pending_.size()));
    else relatedNotice_->clear();
}
void TaskDialog::selectCategory(const QString &focus){
    int index=0;
    if(focus=="taskTrade" || focus=="processTemplate" || focus=="crewPolicy")advanced_->setChecked(true);
    if(focus=="duration" || focus=="durationValue" || focus=="taskCrewOccupancy")index=1;
    else if(focus=="resources" || focus=="operationalResources")index=2;
    else if(focus=="spatial" || focus=="spatialResources" || focus=="spaces")index=3;
    else if(focus=="dependencies" || focus=="relations")index=4;
    else if(focus=="materials")index=5;
    else if(focus=="actuals" || focus=="actual")index=6;
    else if(focus=="results" || focus=="schedule")index=7;
    else if(focus=="taskName" || focus=="basic")index=0;
    auto available=[this](int i){
        return i>=0 && i<categoryTabs_->count() && categoryTabs_->isTabVisible(i) && categoryTabs_->isTabEnabled(i);
    };
    categoryTabs_->setCurrentIndex(available(index)?index:0);
}

void TaskDialog::addCategoryPage(QWidget *page,const QString &title){
    auto *scroll=new QScrollArea;
    scroll->setObjectName("taskCategoryScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(page);
    categoryTabs_->addTab(scroll,title);
}
void TaskDialog::buildBasicPage(){
    auto *page=new QWidget;auto *layout=new QVBoxLayout(page);
    basicForm_=addTaskForm(layout);

    basicForm_->addRow("上级任务",parent_);
    basicForm_->addRow("活动类型",type_);
    typeSummary_=new QLabel;typeSummary_->setObjectName("taskTypeSummary");typeSummary_->setWordWrap(true);typeSummary_->setTextFormat(Qt::PlainText);
    basicForm_->addRow(QString(),typeSummary_);
    basicForm_->setRowVisible(typeSummary_,false);
    basicForm_->addRow("事件状态",eventStatus_);
    basicForm_->addRow("事件时间",eventTime_);
    if(!summary_){
        auto *prerequisite=new QPushButton("选择前置任务（可选）");
        prerequisite->setAutoDefault(false);
        prerequisiteButton_=prerequisite;
        connect(prerequisite,&QPushButton::clicked,this,[this]{selectCategory("relations");addPrereq_->click();});
        basicForm_->addRow("前置关系",prerequisite);
        if(!original_.id)basicForm_->addRow(new QLabel("无依赖时允许并行，实际开始时间仍受资源和现场条件限制。"));
    }
    basicForm_->addRow(advanced_);
    basicForm_->addRow("班组方式",crewPolicy_);
    basicForm_->addRow("所属工序",process_);
    basicForm_->addRow("工种",trade_);
    basicForm_->addRow("所需班组能力",crewRequirement_);
    basicForm_->addRow(QString(),applyTrade_);
    if(summary_){
        syncCrew_=new QCheckBox("同步班组方式到末级任务");
        syncResources_=new QCheckBox("将汇总项的设备增删应用到末级任务");
        basicForm_->addRow(syncCrew_);
        basicForm_->addRow(syncResources_);
    }
    basicForm_->addRow("备注",notes_);
    addCategoryPage(page,"基本属性");
}
void TaskDialog::buildDurationPage(){
    auto *page=new QWidget;auto *layout=new QVBoxLayout(page);
    form_=addTaskForm(layout);layout->addStretch();
    form_->addRow("工期模式",mode_);
    modeSummaryPanel_=new QWidget;
    auto *modeSummaryLayout=new QHBoxLayout(modeSummaryPanel_);modeSummaryLayout->setContentsMargins(0,0,0,0);
    modeSummary_=new QLabel;modeSummary_->setObjectName("taskModeSummary");modeSummary_->setTextFormat(Qt::PlainText);modeSummary_->setWordWrap(true);
    modeDetailsButton_=new QPushButton("查看详情");modeDetailsButton_->setObjectName("taskModeSummaryDetails");modeDetailsButton_->setAutoDefault(false);modeDetailsButton_->setCheckable(true);
    modeSummaryLayout->addWidget(modeSummary_,1);modeSummaryLayout->addWidget(modeDetailsButton_);
    form_->addRow(QString(),modeSummaryPanel_);
    modeDetails_=new QLabel;modeDetails_->setObjectName("taskModeDetails");modeDetails_->setTextFormat(Qt::PlainText);modeDetails_->setWordWrap(true);
    form_->addRow(QString(),modeDetails_);
    form_->setRowVisible(modeSummaryPanel_,false);form_->setRowVisible(modeDetails_,false);
    connect(modeDetailsButton_,&QPushButton::clicked,this,[this](bool on){
        form_->setRowVisible(modeDetails_,on && !modeDetails_->text().isEmpty());
    });
    buildMethods();
    restoreDuration_=new QPushButton;
    restoreDuration_->setObjectName("restoreManualDuration");
    restoreDuration_->setAutoDefault(false);
    form_->addRow(restoreDuration_);
    connect(restoreDuration_,&QPushButton::clicked,this,[this]{
        duration_->setValue(double(manualDuration_)/durationFactor_);
        updateProduction();
    });
    quantityHint_=new QLabel("工程量驱动需要共享班组。应用前切回固定工期可恢复原选择。");
    form_->addRow(quantityHint_);
    form_->addRow("工程量",quantity_);
    form_->addRow("单位",unit_);
    form_->addRow("产量周期",period_);
    form_->addRow("产量",productivity_);
    efficiencyAdvanced_=new QCheckBox("调整效率（默认 1）");
    efficiencyAdvanced_->setObjectName("efficiencyAdvanced");
    efficiencyAdvanced_->setChecked(original_.production.mode==pf::DurationMode::Estimate && original_.production.efficiency!=1.0);
    form_->addRow(QString(),efficiencyAdvanced_);
    efficiencySummary_=new QLabel;efficiencySummary_->setObjectName("taskEfficiencySummary");efficiencySummary_->setWordWrap(true);
    form_->addRow(QString(),efficiencySummary_);
    form_->addRow("效率",efficiency_);
    form_->addRow("共享班组占用",crewOccupancy_);
    form_->addRow(forecast_);
    form_->addRow(QString(),syncProcess_);
    syncPreview_=new QLabel;syncPreview_->setObjectName("syncProcessPreview");syncPreview_->setWordWrap(true);syncPreview_->setTextFormat(Qt::PlainText);
    form_->addRow(QString(),syncPreview_);
    form_->addRow("时间类型",calendar_);
    if(const auto input=options_.document?options_.document->snapshot():std::nullopt){
        QStringList sessions;
        for(const auto &session:input->model.calendar.sessions)
            sessions<<session.first.toString("HH:mm")+"–"+session.second.toString("HH:mm");
        workHoursLabel_=new QLabel(sessions.join("、")+"（工日 480 分钟，自然日 1440 分钟）");
        workHoursLabel_->setObjectName("taskWorkHours");
        form_->addRow("工程工作时段",workHoursLabel_);
    }
    moreSchedule_=new QCheckBox("更多排程设置（优先级）");
    moreSchedule_->setObjectName("moreSchedule");
    moreSchedule_->setChecked(original_.priority!=50);
    form_->addRow(QString(),moreSchedule_);
    scheduleOptionsSummary_=new QLabel;scheduleOptionsSummary_->setObjectName("scheduleOptionsSummary");
    form_->addRow(QString(),scheduleOptionsSummary_);
    form_->addRow("排程优先级",priority_);
    form_->addRow("噪音限制",noisy_);
    auto *constraint=new QWidget;auto *constraintRow=new QHBoxLayout(constraint);constraintRow->setContentsMargins(0,0,0,0);
    constraintRow->addWidget(earliestEnabled_);constraintRow->addWidget(earliest_);
    earliestRow_=constraint;
    form_->addRow("日期约束",constraint);
    const bool efficiencyExpanded=efficiencyAdvanced_->isChecked() || efficiency_->value()!=1.0;
    efficiency_->setVisible(efficiencyExpanded);
    connect(efficiencyAdvanced_,&QCheckBox::toggled,this,[this]{updateProduction();});
    connect(moreSchedule_,&QCheckBox::toggled,this,[this]{updateProduction();});
    connect(priority_,&QSpinBox::valueChanged,this,[this]{
        if(scheduleOptionsSummary_){
            scheduleOptionsSummary_->setText(QStringLiteral("排程优先级：%1").arg(priority_->value()));
            scheduleOptionsSummary_->setVisible(!moreSchedule_->isChecked() && priority_->value()!=50);
        }
    });
    connect(efficiency_,&QDoubleSpinBox::valueChanged,this,[this](double v){
        if(efficiencySummary_)efficiencySummary_->setText(QStringLiteral("效率：%1（%2）").arg(QString::number(v,'g',12),v==1.0?QStringLiteral("默认"):QStringLiteral("非默认")));
    });
    earliest_->setVisible(earliestEnabled_->isChecked());
    connect(earliestEnabled_,&QCheckBox::toggled,this,[this](bool on){
        if(earliest_)earliest_->setVisible(on);
    });
    productionRows_={mode_,quantity_,unit_,period_,productivity_,efficiency_,crewOccupancy_,forecast_,syncProcess_,syncPreview_};
    addCategoryPage(page,"工期与生产率");
}
void TaskDialog::buildResourcePage(){
    auto *page=new QWidget;auto *layout=new QVBoxLayout(page);
    resourceForm_=addTaskForm(layout);
    resourceForm_->addRow("共用设备或作业面",resources_);
    resourceForm_->addRow("资源占用参数",requirementTable_);
    requirementHint_=new QLabel;
    requirementHint_->setObjectName("requirementOccupancyHint");
    requirementHint_->setWordWrap(true);requirementHint_->setTextFormat(Qt::PlainText);
    resourceForm_->addRow("",requirementHint_);
    resourceForm_->setRowVisible(requirementHint_,false);
    resourcePhaseHint_=new QLabel("当前仅开放阶段占用且尚未绑定资源：请先通过已有资源绑定入口绑定资源，再设置占用方式。");
    resourcePhaseHint_->setObjectName("resourcePhaseHint");
    resourcePhaseHint_->setWordWrap(true);resourcePhaseHint_->setTextFormat(Qt::PlainText);
    resourceForm_->addRow("",resourcePhaseHint_);
    resourceForm_->setRowVisible(resourcePhaseHint_,false);
    addCategoryPage(page,"班组与资源");
}
void TaskDialog::buildSpacePage(){
    auto *page=new QWidget;auto *layout=new QVBoxLayout(page);
    spaceForm_=addTaskForm(layout);
    spaceForm_->addRow("作业面/通行区域",spaces_);
    spaceForm_->addRow("施工对通行影响",occupancy_);
    spaceForm_->addRow("降低通行容量",traffic_);
    auto makeSpaceList=[&](QTreeWidget *&tree,QStringList headers){
        tree=new QTreeWidget;tree->setRootIsDecorated(false);tree->setAlternatingRowColors(true);
        tree->setHeaderLabels(headers);
    };
    makeSpaceList(conditionTree_,{"任务","空间","前提","状态","备注"});
    makeSpaceList(effectTree_,{"任务","空间","完成效果","状态","备注"});
    conditionTree_->setObjectName("conditionTree");
    effectTree_->setObjectName("effectTree");
    auto *addCondition=new QPushButton("新增前提");addCondition->setObjectName("addCondition");
    auto *editCondition=new QPushButton("编辑前提");auto *removeCondition=new QPushButton("删除前提");
    auto *addEffect=new QPushButton("新增效果");addEffect->setObjectName("addEffect");
    auto *editEffect=new QPushButton("编辑效果");auto *removeEffect=new QPushButton("删除效果");
    auto editSpaceRecord=[this](const QString &section,std::optional<pf::text::Record> original){
        stage(section,original);
    };
    auto deleteSelected=[this](QTreeWidget *tree,const QVector<pf::text::Record> &rows){
        int i=tree->indexOfTopLevelItem(tree->currentItem());
        if(i>=0 && i<rows.size())stage(rows[i].at.section,rows[i],false,true);
    };
    connect(addCondition,&QPushButton::clicked,this,[editSpaceRecord]{editSpaceRecord("SPACE_CONDITIONS",std::nullopt);});
    connect(editCondition,&QPushButton::clicked,this,[=,this]{
        int i=conditionTree_->indexOfTopLevelItem(conditionTree_->currentItem());
        if(i>=0 && i<conditionRows_.size())editSpaceRecord("SPACE_CONDITIONS",conditionRows_[i]);
    });
    connect(removeCondition,&QPushButton::clicked,this,[=,this]{deleteSelected(conditionTree_,conditionRows_);});
    connect(addEffect,&QPushButton::clicked,this,[editSpaceRecord]{editSpaceRecord("SPACE_EFFECTS",std::nullopt);});
    connect(editEffect,&QPushButton::clicked,this,[=,this]{
        int i=effectTree_->indexOfTopLevelItem(effectTree_->currentItem());
        if(i>=0 && i<effectRows_.size())editSpaceRecord("SPACE_EFFECTS",effectRows_[i]);
    });
    connect(removeEffect,&QPushButton::clicked,this,[=,this]{deleteSelected(effectTree_,effectRows_);});
    connect(conditionTree_,&QTreeWidget::itemDoubleClicked,editCondition,&QPushButton::click);
    connect(effectTree_,&QTreeWidget::itemDoubleClicked,editEffect,&QPushButton::click);
    spaceForm_->addRow("空间前提",conditionTree_);
    conditionButtons_=buttonRow({addCondition,editCondition,removeCondition});
    spaceForm_->addRow(QString(),conditionButtons_);
    spaceForm_->addRow("完成效果",effectTree_);
    effectButtons_=buttonRow({addEffect,editEffect,removeEffect});
    spaceForm_->addRow(QString(),effectButtons_);
    spaceHint_=new QLabel;
    spaceHint_->setObjectName("spaceModuleHint");
    spaceHint_->setWordWrap(true);spaceHint_->setTextFormat(Qt::PlainText);
    spaceForm_->addRow("",spaceHint_);
    spaceForm_->setRowVisible(spaceHint_,false);
    addCategoryPage(page,"作业面与空间");
    refreshSpaceRelated();
}
void TaskDialog::buildDependencyPage(){
    auto *page=new QWidget;auto *layout=new QVBoxLayout(page);
    dependencySearch_=new QLineEdit;dependencySearch_->setObjectName("dependencySearch");
    dependencySearch_->setPlaceholderText("按名称、编号、类别或来源筛选前后置关系");
    dependencyTree_=new QTreeWidget;dependencyTree_->setObjectName("dependencyTree");
    dependencyTree_->setRootIsDecorated(false);dependencyTree_->setAlternatingRowColors(true);
    dependencyTree_->setSelectionBehavior(QAbstractItemView::SelectRows);
    dependencyTree_->setHeaderLabels({"方向","关联任务","来源","类别","间隔天数","日历"});
    addPrereq_=new QPushButton("新增前置");addPrereq_->setObjectName("addPrerequisite");
    addSucc_=new QPushButton("新增后继");addSucc_->setObjectName("addSuccessor");
    editDependency_=new QPushButton("编辑关系");editDependency_->setObjectName("editDependency");
    removeDependency_=new QPushButton("删除关系");removeDependency_->setObjectName("removeDependency");
    locateDependency_=new QPushButton("定位来源规则");locateDependency_->setObjectName("locateDependencyRule");
    auto editRelationship=[this](bool incoming,std::optional<pf::text::Record> original){
        if(summary_)return;
        stage("DEPENDENCIES",original,incoming);
    };
    connect(addPrereq_,&QPushButton::clicked,this,[editRelationship]{editRelationship(true,std::nullopt);});
    connect(addSucc_,&QPushButton::clicked,this,[editRelationship]{editRelationship(false,std::nullopt);});
    connect(editDependency_,&QPushButton::clicked,this,[=,this]{
        int i=dependencyTree_->indexOfTopLevelItem(dependencyTree_->currentItem());
        if(i<0 || i>=dependencyRows_.size() || dependencyRows_[i].derived)return;
        editRelationship(dependencyRows_[i].incoming,dependencyRows_[i].record);
    });
    connect(dependencyTree_,&QTreeWidget::itemDoubleClicked,editDependency_,&QPushButton::click);
    connect(removeDependency_,&QPushButton::clicked,this,[=,this]{
        int i=dependencyTree_->indexOfTopLevelItem(dependencyTree_->currentItem());
        if(i<0 || i>=dependencyRows_.size() || dependencyRows_[i].derived)return;
        stage("DEPENDENCIES",dependencyRows_[i].record,false,true);
    });
    connect(locateDependency_,&QPushButton::clicked,this,[=,this]{
        int i=dependencyTree_->indexOfTopLevelItem(dependencyTree_->currentItem());
        if(i<0 || i>=dependencyRows_.size())return;
        const auto &row=dependencyRows_[i];
        if(row.derived && options_.locateRelated && !row.ruleId.isEmpty())
            options_.locateRelated(this,row.ruleSection,row.ruleId);
    });
    auto selectionChanged=[this]{
        int i=dependencyTree_->indexOfTopLevelItem(dependencyTree_->currentItem());
        bool has=i>=0 && i<dependencyRows_.size();
        bool explicitRow=has && !dependencyRows_[i].derived;
        editDependency_->setEnabled(explicitRow);
        removeDependency_->setEnabled(explicitRow);
        locateDependency_->setEnabled(has && dependencyRows_[i].derived);
    };
    connect(dependencyTree_,&QTreeWidget::itemSelectionChanged,this,selectionChanged);
    connect(dependencySearch_,&QLineEdit::textChanged,this,[this](const QString &needle){
        for(int i=0;i<dependencyTree_->topLevelItemCount();++i){
            auto *item=dependencyTree_->topLevelItem(i);
            QStringList cells;for(int c=0;c<item->columnCount();++c)cells<<item->text(c);
            item->setHidden(!cells.join(' ').contains(needle,Qt::CaseInsensitive));
        }
    });
    layout->addWidget(dependencySearch_);
    layout->addWidget(dependencyTree_,1);
    layout->addWidget(buttonRow({addPrereq_,addSucc_,editDependency_,removeDependency_,locateDependency_}));
    auto *note=new QLabel("显式关系可直接编辑；由工序或步骤规则生成的继承关系只读，可通过“定位来源规则”查看来源，请修改规则而非直接改写投影。");
    note->setWordWrap(true);note->setTextFormat(Qt::PlainText);layout->addWidget(note);
    if(summary_){
        note->setText("汇总任务不直接维护前后置关系，请编辑具体执行任务或来源规则。");
        for(auto *b:{addPrereq_,addSucc_,editDependency_,removeDependency_,locateDependency_})b->setEnabled(false);
    }
    editDependency_->setEnabled(false);removeDependency_->setEnabled(false);locateDependency_->setEnabled(false);
    addCategoryPage(page,"前后置关系");
    refreshDependencies();
}
void TaskDialog::buildMaterialPage(){
    auto *page=new QWidget;auto *layout=new QVBoxLayout(page);
    materialSearch_=new QLineEdit;materialSearch_->setObjectName("materialSearch");
    materialSearch_->setPlaceholderText("搜索材料、数量或单位");
    materialTree_=new QTreeWidget;materialTree_->setObjectName("materialDemandTree");
    materialTree_->setRootIsDecorated(false);materialTree_->setAlternatingRowColors(true);
    materialTree_->setHeaderLabels({"材料","数量","单位","累计实耗（同材料）","剩余需求（同材料）"});
    addMaterial_=new QPushButton("新增材料需求");addMaterial_->setObjectName("addMaterialDemand");
    editMaterial_=new QPushButton("编辑材料需求");editMaterial_->setObjectName("editMaterialDemand");
    removeMaterial_=new QPushButton("删除材料需求");removeMaterial_->setObjectName("removeMaterialDemand");
    auto editOne=[this](std::optional<pf::text::Record> original){
        if(summary_)return;
        stage("MATERIAL_DEMANDS",original);
    };
    connect(addMaterial_,&QPushButton::clicked,this,[editOne]{editOne(std::nullopt);});
    connect(editMaterial_,&QPushButton::clicked,this,[=,this]{
        int i=materialTree_->indexOfTopLevelItem(materialTree_->currentItem());
        if(i>=0 && i<materialRows_.size())editOne(materialRows_[i]);
    });
    connect(materialTree_,&QTreeWidget::itemDoubleClicked,editMaterial_,&QPushButton::click);
    connect(removeMaterial_,&QPushButton::clicked,this,[=,this]{
        int i=materialTree_->indexOfTopLevelItem(materialTree_->currentItem());
        if(i<0 || i>=materialRows_.size())return;
        stage("MATERIAL_DEMANDS",materialRows_[i],false,true);
    });
    connect(materialTree_,&QTreeWidget::itemSelectionChanged,this,[=,this]{
        bool has=materialTree_->currentItem()!=nullptr;
        editMaterial_->setEnabled(has);removeMaterial_->setEnabled(has);
    });
    connect(materialSearch_,&QLineEdit::textChanged,this,[this](const QString &needle){
        for(int i=0;i<materialTree_->topLevelItemCount();++i){
            auto *item=materialTree_->topLevelItem(i);
            QStringList cells;for(int c=0;c<item->columnCount();++c)cells<<item->text(c);
            item->setHidden(!cells.join(' ').contains(needle,Qt::CaseInsensitive));
        }
    });
    connect(materialSearch_,&QLineEdit::textEdited,this,[this]{
        materialSearchTemporary_=false;
        materialSearchTempKey_.clear();
        materialSearchBackup_.clear();
    });
    editMaterial_->setEnabled(false);removeMaterial_->setEnabled(false);
    supply_=new QLabel;
    supply_->setWordWrap(true);
    supply_->setTextFormat(Qt::PlainText);
    layout->addWidget(supply_);
    layout->addWidget(materialSearch_);layout->addWidget(materialTree_,1);
    layout->addWidget(buttonRow({addMaterial_,editMaterial_,removeMaterial_}));
    addCategoryPage(page,"材料需求");
    refreshMaterials();
}
void TaskDialog::showFieldEvidence(const QJsonObject &row){
    QStringList lines;
    for(auto key:{"constraints","conflicts"})for(QJsonValue c:row[key].toArray()){
        if(!c["material_id"].isString())continue;
        auto info=c["material_id"].toString();
        if(c["ready_at"].isString())info+=" 可供 "+c["ready_at"].toString();
        else if(c["required"].isDouble() && c["available"].isDouble())
            info+=" 需求 "+c["required"].toVariant().toString()+" 可用 "+c["available"].toVariant().toString();
        else info+=" "+c["code"].toString();
        lines<<info;
    }
    lines.removeDuplicates();
    if(supply_)supply_->setText(lines.isEmpty()?QString():"已应用方案 · "+lines.join("、"));
}
void TaskDialog::beginReport(bool complete){
    selectCategory("actuals");
    if(complete || initialActualStatus_==pf::ExecutionStatus::Unknown || initialActualStatus_==pf::ExecutionStatus::NotStarted)
        actualStatus_->setCurrentIndex(actualStatus_->findData(complete?"completed":"in_progress"));
    actualDate_->setFocus();
}
void TaskDialog::buildActualPage(){
    auto *page=new QWidget;auto *layout=new QVBoxLayout(page);
    actualForm_=addTaskForm(layout);
    actualStatus_=new QComboBox;actualStatus_->setObjectName("actualStatus");
    for(const auto &[label,code]:QVector<QPair<QString,QString>>{{"未知","unknown"},{"未开始","not_started"},{"施工中","in_progress"},
                                                                    {"暂停","suspended"},{"已完成","completed"},{"已取消","cancelled"}})
        actualStatus_->addItem(label,code);
    const auto &exec=original_.execution;
    initialActualStatus_=exec.status;
    actualStatus_->setCurrentIndex(std::max(0,actualStatus_->findData(executionToken(exec.status))));
    auto makeDateRow=[&](const QString &objectName,const QDateTime &initial,bool enabled,
                         QCheckBox *&check,QDateTimeEdit *&edit){
        check=new QCheckBox("记录");check->setObjectName(objectName+"Enabled");check->setChecked(enabled);
        edit=new QDateTimeEdit;
        edit->setTimeZone(QTimeZone::UTC);
        edit->setDateTime(initial.isValid()?initial:pf::civil(QDate::currentDate(),dayStart_));
        edit->setObjectName(objectName);edit->setCalendarPopup(true);edit->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
        edit->setEnabled(enabled);QObject::connect(check,&QCheckBox::toggled,edit,&QWidget::setEnabled);
        auto *row=new QWidget;auto *bar=new QHBoxLayout(row);bar->setContentsMargins(0,0,0,0);
        bar->addWidget(check);bar->addWidget(edit,1);
        return row;
    };
    initialHasActualStart_=exec.actualStart.isValid();initialActualStart_=exec.actualStart;
    initialHasActualFinish_=exec.actualFinish.isValid();initialActualFinish_=exec.actualFinish;
    initialHasResume_=exec.resumeAt.isValid();initialResume_=exec.resumeAt;
    initialCompleted_=exec.completedQuantity?QString::number(*exec.completedQuantity,'g',17):QString();
    initialRemaining_=exec.remainingDurationMinutes?QString::number(*exec.remainingDurationMinutes):QString();
    initialCrew_=exec.actualCrewId?"C"+QString::number(*exec.actualCrewId):QString();
    auto *startRow=makeDateRow("actualStart",initialActualStart_,initialHasActualStart_,actualStartEnabled_,actualStart_);
    auto *finishRow=makeDateRow("actualFinish",initialActualFinish_,initialHasActualFinish_,actualFinishEnabled_,actualFinish_);
    auto *resumeRow=makeDateRow("actualResume",initialResume_,initialHasResume_,actualResumeEnabled_,actualResume_);
    actualCompleted_=new QLineEdit(initialCompleted_);actualCompleted_->setObjectName("actualCompleted");
    actualCompleted_->setPlaceholderText("可填小数，留空表示未记录");
    actualRemaining_=new QLineEdit(initialRemaining_);actualRemaining_->setObjectName("actualRemaining");
    actualRemaining_->setPlaceholderText("剩余工期（分钟），留空表示未记录");
    actualCrew_=new QComboBox;actualCrew_->setObjectName("actualCrew");actualCrew_->setEditable(true);
    actualCrew_->setInsertPolicy(QComboBox::NoInsert);actualCrew_->addItem("—","");
    for(const auto &resource:options_.resources)
        if(resource.type==pf::ResourceType::Crew)actualCrew_->addItem(pf::text::resourceId(resource)+" "+resource.name,pf::text::resourceId(resource));
    if(!initialCrew_.isEmpty() && actualCrew_->findData(initialCrew_)<0)actualCrew_->addItem(initialCrew_,initialCrew_);
    actualCrew_->setCurrentIndex(std::max(0,actualCrew_->findData(initialCrew_)));
    actualDate_=new QDateEdit;
    actualDate_->setObjectName("actualDataDate");
    actualDate_->setCalendarPopup(true);
    actualDate_->setDisplayFormat("yyyy-MM-dd");
    auto date=QDate(),suggested=QDate::currentDate();
    if(options_.document)if(auto input=options_.document->snapshot()){
        date=input->options.statusDate;
        suggested=input->model.projectStart.date();
    }
    actualDate_->setDate(date.isValid()?date:suggested);
    auto *confirmDate=new QCheckBox("设置工程数据日期");
    confirmDate->setChecked(date.isValid());
    confirmDate->setEnabled(!date.isValid());
    connect(actualDate_,&QDateEdit::dateChanged,confirmDate,[confirmDate]{confirmDate->setChecked(true);});
    connect(actualDate_,&QDateEdit::dateChanged,this,[this]{refreshActualState();});
    connect(confirmDate,&QCheckBox::toggled,this,[this](bool checked){dateConfirmed_=checked;refreshActualState();});
    dateConfirmed_=date.isValid();
    actualForm_->addRow(confirmDate,actualDate_);
    actualHint_=new QLabel(QString("全工程按当日 %1 分界，休息日不顺移。请勾选并核实实际时间。在施或暂停时，人工剩余分钟优先于工程量推算。").arg(dayStart_.toString("HH:mm")));
    actualHint_->setObjectName("actualHint");
    actualHint_->setWordWrap(true);
    actualForm_->addRow(actualHint_);
    actualValidationNotice_=new QLabel;
    actualValidationNotice_->setObjectName("actualValidationNotice");
    actualValidationNotice_->setWordWrap(true);actualValidationNotice_->setTextFormat(Qt::PlainText);
    actualValidationNotice_->setStyleSheet("color:#b3261e;");
    actualForm_->addRow(actualValidationNotice_);
    actualRestoreStatusButton_=new QPushButton("恢复原状态");
    actualRestoreStatusButton_->setObjectName("actualRestoreStatus");
    actualRestoreStatusButton_->setAutoDefault(false);
    connect(actualRestoreStatusButton_,&QPushButton::clicked,this,[this]{
        const int index=actualStatus_->findData(executionToken(initialActualStatus_));
        if(index>=0)actualStatus_->setCurrentIndex(index);
    });
    actualForm_->addRow(QString(),actualRestoreStatusButton_);
    actualForm_->addRow("执行状态",actualStatus_);
    actualMethod_=new QComboBox;
    actualMethod_->setObjectName("actualMethod");
    actualForm_->addRow("实际施工方式",actualMethod_);
    actualForm_->addRow("实际开始",startRow);
    actualStartRow_=startRow;
    actualForm_->addRow("实际结束",finishRow);
    actualFinishRow_=finishRow;
    actualForm_->addRow("复工时刻",resumeRow);
    actualResumeRow_=resumeRow;
    actualForm_->addRow("完成量",actualCompleted_);
    actualForm_->addRow("剩余工期",actualRemaining_);
    actualForm_->addRow("实际班组",actualCrew_);
    actualWorkLabel_=new QLabel("实际工作区间（可增删，工作时间和日期均按工程民用时钟）");
    actualWorkLabel_->setObjectName("actualWorkLabel");
    actualWorkLabel_->setWordWrap(true);
    layout->addWidget(actualWorkLabel_);
    actualWorkSummary_=new QLabel;
    actualWorkSummary_->setObjectName("actualWorkSummary");
    actualWorkSummary_->setWordWrap(true);actualWorkSummary_->setTextFormat(Qt::PlainText);
    layout->addWidget(actualWorkSummary_);
    actualWorkTable_=new QTableWidget(0,2);actualWorkTable_->setObjectName("actualWorkTable");
    actualWorkTable_->setHorizontalHeaderLabels({"开始","结束"});actualWorkTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    actualWorkTable_->setMinimumHeight(110);layout->addWidget(actualWorkTable_,1);
    auto *addWork=new QPushButton("添加工作区间");addWork->setObjectName("addActualWork");addWork->setFocusPolicy(Qt::StrongFocus);
    auto *removeWork=new QPushButton("删除所选区间");removeWork->setObjectName("removeActualWork");removeWork->setFocusPolicy(Qt::StrongFocus);
    addActualWorkButton_=addWork;removeActualWorkButton_=removeWork;
    connect(addWork,&QPushButton::clicked,this,[this]{
        actualWorkExpanded_=true;
        auto start=pf::civil(QDate::currentDate(),dayStart_);
        appendActualWorkRow(start,start.addSecs(3600),std::nullopt);
        refreshActualState();
        const int row=actualWorkTable_->rowCount()-1;
        if(row>=0){
            actualWorkTable_->setCurrentCell(row,0);
            if(auto *editor=qobject_cast<QDateTimeEdit *>(actualWorkTable_->cellWidget(row,0))){
                actualWorkTable_->scrollToItem(actualWorkTable_->item(row,0));
                editor->setFocus(Qt::OtherFocusReason);
            }
        }
    });
    connect(removeWork,&QPushButton::clicked,this,[this]{
        int row=actualWorkTable_->currentRow();if(row<0 || row>=actualWorkRows_.size())return;
        if(actualWorkRows_[row].before)removedActualWork_.append(*actualWorkRows_[row].before);
        actualWorkTable_->removeRow(row);actualWorkRows_.removeAt(row);
        if(actualWorkTable_->rowCount()==0)actualWorkExpanded_=false;
        refreshActualState();
    });
    actualWorkButtons_=buttonRow({addWork,removeWork});
    layout->addWidget(actualWorkButtons_);
    if(options_.document){
        for(const auto &r:options_.document->records()){
            if(r.at.section!="ACTUAL_WORK" || fieldValue(r,"@id")!=ownerKey())continue;
            QDateTime a=QDateTime::fromString(fieldValue(r,"start")+"Z",Qt::ISODateWithMs);
            QDateTime b=QDateTime::fromString(fieldValue(r,"finish")+"Z",Qt::ISODateWithMs);
            if(!a.isValid() || !b.isValid())continue;
            appendActualWorkRow(pf::civil(a.date(),a.time()),pf::civil(b.date(),b.time()),r);
        }
    }else{
        for(const auto &span:original_.execution.actualWorkIntervals){
            QDateTime a(span.start.date(),span.start.time()),b(span.finish.date(),span.finish.time());
            if(!a.isValid())a=QDateTime(QDate::currentDate(),dayStart_);
            if(!b.isValid())b=a.addSecs(3600);
            appendActualWorkRow(a,b,std::nullopt);
        }
    }
    actualOccupancyLabel_=new QLabel("实际资源占用");
    actualOccupancyLabel_->setObjectName("actualOccupancyLabel");
    layout->addWidget(actualOccupancyLabel_);
    actualOccupancySummary_=new QLabel;
    actualOccupancySummary_->setObjectName("actualOccupancySummary");
    actualOccupancySummary_->setWordWrap(true);actualOccupancySummary_->setTextFormat(Qt::PlainText);
    layout->addWidget(actualOccupancySummary_);
    occupancyTree_=new QTreeWidget;occupancyTree_->setObjectName("actualOccupancyTree");
    occupancyTree_->setRootIsDecorated(false);occupancyTree_->setHeaderLabels({"资源","开始","结束","占用量"});
    occupancyTree_->setMinimumHeight(110);
    occupancyTree_->header()->setSectionResizeMode(QHeaderView::Stretch);
    occupancyTree_->header()->setStretchLastSection(false);
    layout->addWidget(occupancyTree_,1);
    auto *addOcc=new QPushButton("添加实际占用");addOcc->setObjectName("addActualOccupancy");addOcc->setFocusPolicy(Qt::StrongFocus);
    auto *editOcc=new QPushButton("编辑占用");editOcc->setObjectName("editActualOccupancy");editOcc->setFocusPolicy(Qt::StrongFocus);
    auto *removeOcc=new QPushButton("删除占用");removeOcc->setObjectName("removeActualOccupancy");removeOcc->setFocusPolicy(Qt::StrongFocus);
    addActualOccupancyButton_=addOcc;editActualOccupancyButton_=editOcc;removeActualOccupancyButton_=removeOcc;
    connect(addOcc,&QPushButton::clicked,this,[this]{
        if(summary_)return;
        const int before=occupancyRows_.size();
        stage("ACTUAL_OCCUPANCY");
        if(occupancyRows_.size()>before){
            actualOccupancyExpanded_=true;
            refreshActualState();
            const int index=std::min(before,occupancyTree_->topLevelItemCount()-1);
            if(index>=0 && occupancyTree_->topLevelItem(index)){
                occupancyTree_->setCurrentItem(occupancyTree_->topLevelItem(index));
                occupancyTree_->scrollToItem(occupancyTree_->topLevelItem(index));
                occupancyTree_->setFocus(Qt::OtherFocusReason);
            }
        }
    });
    connect(editOcc,&QPushButton::clicked,this,[this]{
        int i=occupancyTree_->indexOfTopLevelItem(occupancyTree_->currentItem());
        if(i<0 || i>=occupancyRows_.size())return;
        stage("ACTUAL_OCCUPANCY",occupancyRows_[i]);
    });
    connect(removeOcc,&QPushButton::clicked,this,[this]{
        int i=occupancyTree_->indexOfTopLevelItem(occupancyTree_->currentItem());
        if(i<0 || i>=occupancyRows_.size())return;
        stage("ACTUAL_OCCUPANCY",occupancyRows_[i],false,true);
    });
    actualOccupancyButtons_=buttonRow({addOcc,editOcc,removeOcc});
    layout->addWidget(actualOccupancyButtons_);
    addCategoryPage(page,"施工实绩");
    refreshActualOccupancy();
    connect(actualStatus_,&QComboBox::currentIndexChanged,this,[this]{refreshActualState();});
    connect(actualCompleted_,&QLineEdit::textChanged,this,[this]{refreshActualState();});
    connect(actualRemaining_,&QLineEdit::textChanged,this,[this]{refreshActualState();});
    for(auto *box:{actualStartEnabled_,actualFinishEnabled_,actualResumeEnabled_})
        connect(box,&QCheckBox::toggled,this,[this]{refreshActualState();});
    for(auto *edit:{actualStart_,actualFinish_,actualResume_})
        connect(edit,&QDateTimeEdit::dateTimeChanged,this,[this]{refreshActualState();});
    refreshActualState();
}
void TaskDialog::refreshActualState(){
    if(!actualForm_)return;
    const auto caps=TaskCapabilities::forType(pf::activityType(type_?type_->currentData().toString():QStringLiteral("work")),summary_);
    if(!(caps.execution()||summary_))return;
    const auto state=actualStatus_->currentData().toString();
    const bool active=state=="in_progress"||state=="suspended";
    const bool started=active||state=="completed";
    const bool completed=state=="completed";
    const bool cancelled=state=="cancelled";
    const bool statusChanged=state!=executionToken(initialActualStatus_);
    const bool hasStartRecord=actualStartEnabled_->isChecked();
    const bool hasFinishRecord=actualFinishEnabled_->isChecked();
    const bool hasResumeRecord=actualResumeEnabled_->isChecked();
    const bool hasCompleted=!actualCompleted_->text().trimmed().isEmpty();
    const bool hasRemaining=!actualRemaining_->text().trimmed().isEmpty();
    const bool hasCrew=actualCrew_->currentIndex()>0;
    const bool hasWork=actualWorkTable_->rowCount()>0;
    const bool hasOcc=occupancyTree_->topLevelItemCount()>0;
    ActualStateInput input;
    input.state=state;
    input.hasStart=hasStartRecord;input.hasFinish=hasFinishRecord;input.hasResume=hasResumeRecord;
    input.hasCompleted=hasCompleted;input.hasRemaining=hasRemaining;input.hasCrew=hasCrew;
    input.hasWork=hasWork;input.hasOcc=hasOcc;
    const auto vis=actualFieldVisibility(input);
    const bool showStart=vis.start,showFinish=vis.finish,showResume=vis.resume;
    const bool showCompleted=vis.completed,showRemaining=vis.remaining,showCrew=vis.crew;
    const bool intervalsAllowed=started||cancelled||hasWork||hasOcc;
    const bool showWork=intervalsAllowed&&(hasWork||actualWorkExpanded_);
    const bool showOcc=intervalsAllowed&&(hasOcc||actualOccupancyExpanded_);
    auto setFormRow=[this](QWidget *field,bool visible){
        if(actualForm_)actualForm_->setRowVisible(field,visible);
    };
    setFormRow(actualStartRow_,showStart);
    setFormRow(actualFinishRow_,showFinish);
    setFormRow(actualResumeRow_,showResume);
    setFormRow(actualCompleted_,showCompleted);
    setFormRow(actualRemaining_,showRemaining);
    setFormRow(actualCrew_,showCrew);
    actualWorkLabel_->setVisible(showWork);
    actualOccupancyLabel_->setVisible(showOcc);
    actualWorkTable_->setVisible(showWork);
    occupancyTree_->setVisible(showOcc);
    actualWorkButtons_->setVisible(intervalsAllowed);
    actualOccupancyButtons_->setVisible(intervalsAllowed);
    if(removeActualWorkButton_)removeActualWorkButton_->setVisible(showWork&&hasWork);
    if(editActualOccupancyButton_)editActualOccupancyButton_->setVisible(showOcc&&hasOcc);
    if(removeActualOccupancyButton_)removeActualOccupancyButton_->setVisible(showOcc&&hasOcc);
    actualWorkSummary_->setVisible(showWork&&hasWork);
    actualOccupancySummary_->setVisible(showOcc&&hasOcc);
    actualWorkSummary_->setText(QStringLiteral("已记录 %1 条实际工作区间").arg(actualWorkTable_->rowCount()));
    actualOccupancySummary_->setText(QStringLiteral("已记录 %1 条实际占用").arg(occupancyTree_->topLevelItemCount()));
    actualWorkTable_->setMinimumHeight(showWork?110:0);
    occupancyTree_->setMinimumHeight(showOcc?110:0);
    const auto conflicts=vis.conflicts;
    actualStartEnabled_->setText(started?"记录（必填）":cancelled?"记录（可选）":"记录");
    actualFinishEnabled_->setText(completed?"记录（必填）":"记录");
    actualResumeEnabled_->setText(state=="suspended"?"记录（可选）":"记录");
    actualStartEnabled_->setEnabled(started||cancelled||actualStartEnabled_->isChecked());
    actualStart_->setEnabled(actualStartEnabled_->isChecked()&&actualStartEnabled_->isEnabled());
    actualFinishEnabled_->setEnabled(completed||actualFinishEnabled_->isChecked());
    actualFinish_->setEnabled(actualFinishEnabled_->isChecked()&&actualFinishEnabled_->isEnabled());
    actualResumeEnabled_->setEnabled(state=="suspended"||actualResumeEnabled_->isChecked());
    actualResume_->setEnabled(actualResumeEnabled_->isChecked()&&actualResumeEnabled_->isEnabled());
    QString error;
    auto boundary=[this]()->QDateTime{
        if(!options_.document)return {};
        const auto input=options_.document->snapshot();
        if(!input)return {};
        QDate date=input->options.statusDate;
        if(dateConfirmed_&&actualDate_&&actualDate_->date().isValid())date=actualDate_->date();
        if(!date.isValid())return {};
        return pf::civil(date,
                         input->model.calendar.sessions.isEmpty()?QTime(0,0):input->model.calendar.sessions.first().first);
    };
    const auto limit=boundary();
    if(started&&!hasStartRecord)error=QStringLiteral("请记录实际开始时间。");
    else if(completed&&!hasFinishRecord)error=QStringLiteral("请记录实际结束时间。");
    else if(completed&&actualFinish_->dateTime()<actualStart_->dateTime())error=QStringLiteral("实际结束不能早于实际开始。");
    else if(state=="suspended"&&hasResumeRecord&&actualResume_->dateTime()<actualStart_->dateTime())
        error=QStringLiteral("预计复工不能早于实际开始。");
    else if(limit.isValid()&&((hasStartRecord&&pf::civil(actualStart_->date(),actualStart_->time())>limit)||
                            (hasFinishRecord&&pf::civil(actualFinish_->date(),actualFinish_->time())>limit)))
        error=QStringLiteral("实绩晚于数据日期基准 %1。").arg(limit.toString("yyyy-MM-dd HH:mm"));
    else if(!conflicts.isEmpty())
        error=QStringLiteral("当前状态不允许以下记录，请取消勾选或恢复原状态：")+conflicts.join("、");
    else if(hasRemaining){
        bool ok=false;const int v=actualRemaining_->text().trimmed().toInt(&ok);
        if(!ok||v<=0)error=QStringLiteral("人工剩余分钟须为大于 0 的整数。");
    }
    if(error.isEmpty()&&hasCompleted){
        bool ok=false;QLocale::c().toDouble(actualCompleted_->text().trimmed(),&ok);
        if(!ok)error=QStringLiteral("完成量须为空或有效数字。");
    }
    actualValidationNotice_->setText(error);
    actualValid_=error.isEmpty();
    actualForm_->setRowVisible(actualValidationNotice_,!error.isEmpty());
    actualForm_->setRowVisible(actualRestoreStatusButton_,!error.isEmpty()&&statusChanged);
    if(QWidget *focus=QApplication::focusWidget()){
        auto *page=actualForm_->parentWidget();
        if(page && page->isAncestorOf(focus) && !focus->isVisible())
            actualStatus_->setFocus(Qt::OtherFocusReason);
    }
}
void TaskDialog::appendActualWorkRow(const QDateTime &start,const QDateTime &finish,const std::optional<pf::text::Record> &before){
    ActualWorkRow row;
    row.before=before;
    int index=actualWorkTable_->rowCount();
    actualWorkTable_->insertRow(index);
    row.start=new QDateTimeEdit;row.start->setTimeZone(QTimeZone::UTC);row.start->setDateTime(pf::civil(start.date(),start.time()));row.start->setCalendarPopup(true);row.start->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
    row.finish=new QDateTimeEdit;row.finish->setTimeZone(QTimeZone::UTC);row.finish->setDateTime(pf::civil(finish.date(),finish.time()));row.finish->setCalendarPopup(true);row.finish->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
    actualWorkTable_->setCellWidget(index,0,row.start);
    actualWorkTable_->setCellWidget(index,1,row.finish);
    actualWorkRows_.append(row);
}
void TaskDialog::setSchedule(const QString &state,const QStringList &details){
    resultState_->setText(state);
    resultDetails_->setPlainText(details.join("\n"));
}
void TaskDialog::buildResultPage(){
    auto *page=new QWidget;auto *layout=new QVBoxLayout(page);
    resultForm_=addTaskForm(layout);
    resultState_=new QLabel;resultState_->setObjectName("scheduleResultState");
    resultDetails_=new QPlainTextEdit;resultDetails_->setObjectName("scheduleResultDetails");
    resultDetails_->setReadOnly(true);
    resultDetails_->setMinimumHeight(220);
    setSchedule("未计算",{});
    resultForm_->addRow("排程状态",resultState_);
    resultForm_->addRow("预测与约束",resultDetails_);
    auto *note=new QLabel("排程结果为只读预测，不修改模型；待排原因、约束和班组分配以最近一次有效排程为准。");
    note->setWordWrap(true);note->setTextFormat(Qt::PlainText);layout->addWidget(note);
    addCategoryPage(page,"排程结果");
}

void TaskDialog::enableResourceCreation(std::function<void(QString)> create){
    auto *panel=new QWidget;
    resourceCreationPanel_=panel;
    auto *layout=new QVBoxLayout(panel);
    layout->setContentsMargins(0,0,0,0);
    auto *add=new QPushButton("新增资源…");
    add->setObjectName("inlineAddResource");
    add->setAutoDefault(false);
    layout->addWidget(add);
    crewEditor_=new QComboBox;
    auto *editCrew=new QPushButton("定位班组并编辑技能…");
    editCrew->setObjectName("inlineEditCrew");
    editCrew->setAutoDefault(false);
    layout->addWidget(crewEditor_);layout->addWidget(editCrew);
    connect(editCrew,&QPushButton::clicked,this,[this,create]{
        if(crewEditor_->currentIndex()>=0)create(crewEditor_->currentData().toString());
    });
    connect(crewEditor_,&QComboBox::currentIndexChanged,editCrew,[editCrew](int index){editCrew->setEnabled(index>=0);});
    editCrew->setEnabled(false);
    for(const auto &r:options_.resources)if(r.type==pf::ResourceType::Crew)
        crewEditor_->addItem(resourceNames_[r.id],resourceKeys_[r.id]);
    resourceNote_=new QLabel("资源单独提交，取消任务后仍保留，可独立撤销。班组按工种自动分配。");
    resourceNote_->setWordWrap(true);
    resourceNote_->setTextFormat(Qt::PlainText);
    layout->addWidget(resourceNote_);
    int row=0;QFormLayout::ItemRole role;
    resourceForm_->getWidgetPosition(resources_,&row,&role);
    resourceForm_->insertRow(row+1,panel);
    auto visible=[this,panel]{
        const auto caps=TaskCapabilities::forType(pf::activityType(type_->currentData().toString()),summary_);
        const bool enabled=(caps.execution()||summary_)&&(hasFeature(pf::ui::Feature::Crew)||hasFeature(pf::ui::Feature::Equipment));
        resourceForm_->setRowVisible(panel,enabled);
        if(auto *editCrew=findChild<QPushButton *>("inlineEditCrew"))
            editCrew->setVisible(enabled&&hasFeature(pf::ui::Feature::Crew)&&caps.crew);
        if(crewEditor_)crewEditor_->setVisible(enabled&&hasFeature(pf::ui::Feature::Crew)&&caps.crew);
    };
    connect(type_,&QComboBox::currentIndexChanged,panel,visible);
    visible();
    connect(add,&QPushButton::clicked,this,[this,create]{
        if(type_->currentData()!="milestone")create("+");
    });
}

void TaskDialog::appendResourceCandidates(const QVector<pf::Resource> &resources){
    for(const auto &r:resources)if(r.type==pf::ResourceType::Crew && actualCrew_->findData(pf::text::resourceId(r))<0)
        actualCrew_->addItem(pf::text::resourceId(r)+" "+r.name,pf::text::resourceId(r));
    QSet<int> selected;for(const auto &r:original_.resources)selected.insert(r.id);
    for(const auto &r:original_.requirements)selected.insert(r.resourceId);
    if(resourceNote_){
        options_.resources=resources;updateProduction();
        crewEditor_->clear();
        for(const auto &r:resources)if(r.type==pf::ResourceType::Crew)
            crewEditor_->addItem(pf::text::resourceId(r)+" "+r.name,pf::text::resourceId(r));
        QStringList crews;
        for(const auto &r:resources)if(r.type==pf::ResourceType::Crew && r.enabled)crews<<r.name;
        resourceNote_->setText("资源已独立提交，取消任务后仍保留。班组由排程器自动分配。"+
            (crews.empty()?QString():QString("\n已启用班组：")+crews.join("、")));
    }
    for(const auto &resource:resources){
        resourceKeys_[resource.id]=pf::text::resourceId(resource);
        resourceNames_[resource.id]=pf::text::resourceId(resource)+" "+resource.name;
    }
    QSet<int> known;
    for(auto *list:{spaces_,resources_})for(int i=0;i<list->count();++i)
        known.insert(list->item(i)->data(Qt::UserRole).toInt());
    buildingRequirements_=true;
    for(const auto &r:resources){
        if(known.contains(r.id))continue;
        if(r.type==pf::ResourceType::Crew)continue;
        auto *list=r.type==pf::ResourceType::Workface || r.type==pf::ResourceType::Access?spaces_:resources_;
        QString type=r.type==pf::ResourceType::Workface?QStringLiteral("作业面"):r.type==pf::ResourceType::Access?(r.isWorkface?QStringLiteral("作业面＋路径"):QStringLiteral("通行区域")):
            r.type==pf::ResourceType::Equipment?QStringLiteral("设备"):r.type==pf::ResourceType::Inspector?QStringLiteral("检查人员"):QStringLiteral("资源");
        auto *item=new QListWidgetItem("["+type+"] "+r.name+(r.enabled?QString():QStringLiteral("（已停用）")),list);
        item->setData(Qt::UserRole,r.id);item->setFlags(item->flags()|Qt::ItemIsUserCheckable);
        item->setData(Qt::UserRole+1,r.type==pf::ResourceType::Equipment?QStringLiteral("equipment"):
            r.type==pf::ResourceType::Crew?QStringLiteral("crew"):QStringLiteral("other"));
        item->setData(Qt::UserRole+2,r.type==pf::ResourceType::Access?QStringLiteral("access"):
            r.type==pf::ResourceType::Workface?QStringLiteral("workface"):
            r.type==pf::ResourceType::Equipment?QStringLiteral("equipment"):QStringLiteral("other"));
        item->setCheckState(selected.contains(r.id)?Qt::Checked:Qt::Unchecked);
        if(summary_ && r.servesAsWorkface())item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
    }
    buildingRequirements_=false;
    rebuildRequirementTable();
    applyFeatureVisibility();
}
QStringList TaskDialog::releaseEventKeys() const{
    QStringList keys;
    if(options_.document)for(const auto &r:options_.document->records())
        if(r.at.section=="EVENTS"){
            if(original_.id && original_.type==pf::ActivityType::Milestone && r.at.entity==ownerKey())continue;
            keys<<r.at.entity;
        }
    return keys;
}
bool TaskDialog::validReleaseEvent(const QString &key) const{
    return !key.isEmpty() && releaseEventKeys().contains(key);
}
void TaskDialog::captureRequirementFocus(){
    if(!requirementTable_)return;
    const int current=requirementTable_->currentRow();
    if(current>=0 && current<requirementTable_->rowCount()){
        if(auto *item=requirementTable_->item(current,0)){
            const auto key=resourceKeys_.value(item->data(Qt::UserRole).toInt());
            if(!key.isEmpty())requirementFocusKey_=key;
        }
    }
    QWidget *focus=QApplication::focusWidget();
    if(!focus)return;
    for(int row=0;row<requirementTable_->rowCount();++row)
        for(int column=1;column<requirementTable_->columnCount();++column){
            auto *cell=requirementTable_->cellWidget(row,column);
            if(cell && (cell==focus || cell->isAncestorOf(focus))){
                auto *item=requirementTable_->item(row,0);
                if(item){
                    requirementFocusKey_=resourceKeys_.value(item->data(Qt::UserRole).toInt());
                    requirementFocusColumn_=column;
                }
                return;
            }
        }
}
void TaskDialog::restoreRequirementFocus(){
    if(!requirementTable_ || requirementFocusKey_.isEmpty())return;
    if(locateRequirementRow(requirementFocusKey_,requirementFocusColumn_))return;
}
QWidget *TaskDialog::requirementCell(const QString &resourceKey,int column) const{
    if(!requirementTable_ || resourceKey.isEmpty())return nullptr;
    for(int row=0;row<requirementTable_->rowCount();++row){
        auto *item=requirementTable_->item(row,0);
        if(!item)continue;
        if(resourceKeys_.value(item->data(Qt::UserRole).toInt())==resourceKey)
            return requirementTable_->cellWidget(row,column);
    }
    return nullptr;
}
void TaskDialog::refreshRequirementEventOptions(){
    if(buildingRequirements_ || !requirementTable_)return;
    const bool previous=buildingRequirements_;
    buildingRequirements_=true;
    const QStringList keys=releaseEventKeys();
    for(int row=0;row<requirementTable_->rowCount();++row){
        auto *occupancyBox=qobject_cast<QComboBox *>(requirementTable_->cellWidget(row,2));
        auto *releaseBox=qobject_cast<QComboBox *>(requirementTable_->cellWidget(row,4));
        if(occupancyBox){
            const int index=occupancyBox->findData("until_release");
            if(index>=0){
                if(auto *model=qobject_cast<QStandardItemModel *>(occupancyBox->model()))
                    if(auto *item=model->item(index)){
                        const auto flags=keys.isEmpty()?item->flags()&~Qt::ItemIsEnabled:item->flags()|Qt::ItemIsEnabled;
                        item->setFlags(flags);
                        occupancyBox->setItemData(index,keys.isEmpty()?QStringLiteral("请先创建可用的释放事件"):QString(),Qt::ToolTipRole);
                    }
            }
        }
        if(releaseBox){
            QSignalBlocker block(releaseBox);
            const QString desired=releaseBox->currentIndex()>=0?releaseBox->currentData().toString():QString();
            releaseBox->clear();
            for(const auto &key:keys)releaseBox->addItem(key,key);
            if(!desired.isEmpty() && releaseBox->findData(desired)<0)
                releaseBox->addItem(desired+QStringLiteral("（事件已失效）"),desired);
            releaseBox->setCurrentIndex(desired.isEmpty()?-1:releaseBox->findData(desired));
        }
    }
    buildingRequirements_=previous;
    syncRequirementColumns();
}
void TaskDialog::syncRequirementColumns(){
    if(!requirementTable_)return;
    bool anyPhase=false,anyRelease=false;
    const QStringList events=releaseEventKeys();
    QStringList hintLines;
    for(int row=0;row<requirementTable_->rowCount();++row){
        auto *item=requirementTable_->item(row,0);
        const int resourceId=item?item->data(Qt::UserRole).toInt():0;
        const QString resourceKey=resourceKeys_.value(resourceId);
        const QString rowName=resourceNames_.value(resourceId,resourceKey);
        auto *occupancyBox=qobject_cast<QComboBox *>(requirementTable_->cellWidget(row,2));
        auto *phaseSpin=qobject_cast<QSpinBox *>(requirementTable_->cellWidget(row,3));
        auto *releaseBox=qobject_cast<QComboBox *>(requirementTable_->cellWidget(row,4));
        if(!occupancyBox){
            // Read-only hidden advanced occupancy summary row.
            if(phaseSpin){phaseSpin->setEnabled(false);phaseSpin->setVisible(false);}
            if(releaseBox){releaseBox->setEnabled(false);releaseBox->setVisible(false);}
            continue;
        }
        const auto mode=occupancyMode(occupancyBox->currentData().toString());
        const bool hasSelection=occupancyBox->currentIndex()>=0 && !occupancyBox->currentData().toString().isEmpty();
        const bool phase=hasSelection && (mode==pf::OccupancyMode::StartPhase || mode==pf::OccupancyMode::FinishPhase);
        const bool release=hasSelection && (mode==pf::OccupancyMode::UntilReleaseEvent);
        anyPhase|=phase;anyRelease|=release;
        if(phaseSpin){
            phaseSpin->setEnabled(phase);
            phaseSpin->setVisible(phase);
            phaseSpin->setSpecialValueText(phase?QString():QStringLiteral("—"));
        }
        if(releaseBox){
            const bool hasValidChoices=!events.isEmpty();
            releaseBox->setEnabled(release);
            releaseBox->setVisible(release);
            releaseBox->setPlaceholderText(release?(hasValidChoices?QStringLiteral("请选择事件"):QStringLiteral("请先创建可用的释放事件")):QStringLiteral("—"));
            if(release && !hasValidChoices){
                releaseBox->setEnabled(false);
                releaseBox->setToolTip(QStringLiteral("请先创建可用的释放事件"));
                releaseBox->setAccessibleDescription(QStringLiteral("请先创建可用的释放事件"));
            }else if(release){
                releaseBox->setToolTip(QString());
                releaseBox->setAccessibleDescription(QString());
            }
            const auto releaseKey=releaseBox->currentIndex()>=0?releaseBox->currentData().toString():QString();
            if(release && !releaseKey.isEmpty() && !events.contains(releaseKey)){
                const auto notice=QStringLiteral("释放事件 %1 已失效：请重新选择有效事件，或改选其他占用方式。").arg(releaseKey);
                releaseBox->setToolTip(notice);
                releaseBox->setAccessibleDescription(notice);
                hintLines<<QStringLiteral("%1：%2").arg(rowName,notice);
            }
        }
        // Disabled occupancy options stay visible with readable reason in the
        // shared description below the table (not only a tooltip).
        if(auto *model=qobject_cast<QStandardItemModel *>(occupancyBox->model())){
            for(int i=0;i<occupancyBox->count();++i){
                auto *opt=model->item(i);
                if(!opt || (opt->flags()&Qt::ItemIsEnabled))continue;
                const auto reason=occupancyBox->itemData(i,Qt::ToolTipRole).toString();
                const auto line=QStringLiteral("%1：%2 — %3").arg(rowName,occupancyBox->itemText(i),
                    reason.isEmpty()?QStringLiteral("当前暂不可用"):reason);
                if(!hintLines.contains(line))hintLines<<line;
            }
        }
    }
    requirementTable_->setColumnHidden(3,!anyPhase);
    requirementTable_->setColumnHidden(4,!anyRelease);
    if(requirementHint_){
        requirementHint_->setText(hintLines.join('\n'));
        requirementHint_->setAccessibleName(hintLines.join(QStringLiteral("；")));
        requirementHint_->setVisible(!hintLines.isEmpty());
        requirementHint_->setToolTip(hintLines.join('\n'));
        if(requirementHint_->parentWidget() && requirementHint_->parentWidget()->layout())
            requirementHint_->parentWidget()->layout()->activate();
    }
    requirementTable_->setAccessibleDescription(hintLines.join(QStringLiteral("；")));
}
bool TaskDialog::locateRequirementRow(const QString &resourceKey,int column,const QString &fieldHint){
    if(!requirementTable_ || resourceKey.isEmpty()){
        if(summaryTempNotice_){
            summaryTempNotice_->setText(QStringLiteral("无法唯一定位资源需求：缺少资源标识，请检查资源需求分组。"));
            summaryTempNotice_->setVisible(true);
        }
        if(requirementTable_)requirementTable_->clearSelection();
        return false;
    }
    int match=-1,count=0;
    for(int row=0;row<requirementTable_->rowCount();++row){
        auto *item=requirementTable_->item(row,0);
        if(!item)continue;
        if(resourceKeys_.value(item->data(Qt::UserRole).toInt())==resourceKey || item->text().startsWith(resourceKey+" ")){
            match=row;++count;
        }
    }
    if(count!=1){
        if(summaryTempNotice_){
            summaryTempNotice_->setText(count==0
                ?QStringLiteral("无法定位资源需求 %1：目标不存在或尚未绑定，留在资源需求分组。").arg(resourceKey)
                :QStringLiteral("无法唯一定位资源需求 %1：存在 %2 条匹配，请先核对记录键。").arg(resourceKey).arg(count));
            summaryTempNotice_->setVisible(true);
        }
        requirementTable_->clearSelection();
        requirementTable_->setCurrentItem(nullptr);
        requirementTable_->setFocus(Qt::OtherFocusReason);
        return false;
    }
    int targetColumn=column;
    if(targetColumn<0){
        if(fieldHint.contains("release") || fieldHint.contains("释放"))targetColumn=4;
        else if(fieldHint.contains("phase_minutes") || fieldHint.contains("阶段分钟"))targetColumn=3;
        else if(fieldHint.contains("occupancy") || fieldHint.contains("占用"))targetColumn=2;
        else if(fieldHint.contains("demand") || fieldHint.contains("数量"))targetColumn=1;
        else targetColumn=2;
    }
    if(targetColumn>=requirementTable_->columnCount())targetColumn=2;
    QWidget *target=requirementTable_->cellWidget(match,targetColumn);
    // Explicit diagnostic repair may reveal a hidden advanced branch's target
    // editor for this visit; ordinary views remain read-only summaries.
    if((targetColumn==3 || targetColumn==4) && target){
        bool reveal=false;
        if(auto *occupancyBox=qobject_cast<QComboBox *>(requirementTable_->cellWidget(match,2)))
            reveal=occupancyBox->currentData().toString()=="until_release" || occupancyBox->currentData().toString()=="start" ||
                   occupancyBox->currentData().toString()=="finish";
        else
            reveal=true; // hidden advanced summary row
        if(reveal){
            requirementTable_->setColumnHidden(targetColumn,false);
            target->setVisible(true);
            target->setEnabled(true);
            if(auto *sub=qobject_cast<QComboBox *>(target))sub->setEnabled(true);
        }
    }
    requirementTable_->setCurrentCell(match,std::min(targetColumn,4));
    requirementTable_->scrollToItem(requirementTable_->item(match,0));
    QWidget *focus=target;
    if(!focus || focus->isHidden() || !focus->isEnabled()){
        for(int fallback:{2,1,0,3,4}){
            auto *candidate=requirementTable_->cellWidget(match,fallback);
            if(candidate && !candidate->isHidden() && candidate->isEnabled()){
                requirementTable_->setCurrentCell(match,fallback);focus=candidate;break;
            }
        }
    }
    if(!focus){
        requirementTable_->setFocus(Qt::OtherFocusReason);
        focus=requirementTable_;
    }else focus->setFocus(Qt::OtherFocusReason);
    requirementFocusKey_=resourceKey;
    requirementFocusColumn_=targetColumn;
    return focus && !focus->isHidden() && focus->isEnabled();
}
void TaskDialog::rebuildRequirementTable(){
    if(buildingRequirements_ || !requirementTable_)return;
    captureRequirementFocus();
    buildingRequirements_=true;
    QVector<int> selectedIds;
    QSet<int> seen;
    for(auto *list:{spaces_,resources_})for(int i=0;i<list->count();++i)
        if(list->item(i)->checkState()==Qt::Checked){
            const int id=list->item(i)->data(Qt::UserRole).toInt();
            if(!seen.contains(id)){seen.insert(id);selectedIds.append(id);}
        }
    std::sort(selectedIds.begin(),selectedIds.end());
    QStringList releaseChoices=releaseEventKeys();
    const bool hasValidEvents=!releaseChoices.isEmpty();
    requirementTable_->setRowCount(0);
    for(int resourceId:selectedIds){
        const auto resourceKey=resourceKeys_.value(resourceId);
        const auto name=resourceNames_.value(resourceId,resourceKey+" 资源");
        auto existing=std::find_if(original_.requirements.begin(),original_.requirements.end(),
            [resourceId](const pf::ResourceRequirement &q){return q.resourceId==resourceId;});
        pf::ResourceRequirement inferred;
        const auto *binding=existing!=original_.requirements.end()?&*existing:nullptr;
        if(!binding)for(const auto &resource:original_.resources)if(resource.id==resourceId){
            inferred=resource.requirement();binding=&inferred;break;
        }
        const bool hasExisting=binding!=nullptr;
        if(!reqDemand_.contains(resourceId))
            reqDemand_[resourceId]=QString::number(hasExisting?binding->demand:1.0,'g',17);
        if(!reqOccupancy_.contains(resourceId))
            reqOccupancy_[resourceId]=hasExisting?binding->occupancy:pf::OccupancyMode::ProductiveTime;
        if(!reqStartMinutes_.contains(resourceId))
            reqStartMinutes_[resourceId]=(hasExisting && binding->occupancy==pf::OccupancyMode::StartPhase && binding->phaseMinutes>0)?binding->phaseMinutes:1;
        if(!reqFinishMinutes_.contains(resourceId))
            reqFinishMinutes_[resourceId]=(hasExisting && binding->occupancy==pf::OccupancyMode::FinishPhase && binding->phaseMinutes>0)?binding->phaseMinutes:1;
        if(!reqReleaseEvent_.contains(resourceId))
            reqReleaseEvent_[resourceId]=(hasExisting && binding->occupancy==pf::OccupancyMode::UntilReleaseEvent && binding->releaseEventId)
                ?"EV"+QString::number(*binding->releaseEventId):QString();
        const auto occupancy=reqOccupancy_[resourceId];
        const QString occupancyToken=token(occupancy);
        const bool phaseMode=occupancy==pf::OccupancyMode::StartPhase || occupancy==pf::OccupancyMode::FinishPhase;
        const bool releaseMode=occupancy==pf::OccupancyMode::UntilReleaseEvent;
        const int phase=occupancy==pf::OccupancyMode::StartPhase?reqStartMinutes_.value(resourceId,1):
            occupancy==pf::OccupancyMode::FinishPhase?reqFinishMinutes_.value(resourceId,1):1;
        const QString release=releaseMode?reqReleaseEvent_.value(resourceId):QString();
        const auto modeDecision=requirementOccupancyOption(occupancyToken,features_,true,hasValidEvents,
            QStringLiteral("请先创建可用的释放事件"));
        const bool hiddenAdvanced=!modeDecision.visible();
        int row=requirementTable_->rowCount();requirementTable_->insertRow(row);
        auto *nameItem=new QTableWidgetItem(name);nameItem->setData(Qt::UserRole,resourceId);nameItem->setFlags(nameItem->flags()&~Qt::ItemIsEditable);
        requirementTable_->setItem(row,0,nameItem);
        auto *demandEdit=new QLineEdit(reqDemand_.value(resourceId));demandEdit->setObjectName("requirementDemand");
        QComboBox *occupancyBox=nullptr;
        if(hiddenAdvanced){
            const QString summaryText=[&]{
                if(occupancy==pf::OccupancyMode::StartPhase)
                    return QStringLiteral("开始阶段占用 · %1 分钟").arg(phase);
                if(occupancy==pf::OccupancyMode::FinishPhase)
                    return QStringLiteral("结束阶段占用 · %1 分钟").arg(phase);
                if(occupancy==pf::OccupancyMode::UntilReleaseEvent){
                    QString text=release.isEmpty()?QStringLiteral("未选择"):release;
                    if(!release.isEmpty() && !releaseChoices.contains(release))text+=QStringLiteral("（事件已失效）");
                    return QStringLiteral("直到释放 · 释放事件 %1").arg(text);
                }
                return occupancyLabel(occupancyToken);
            }();
            const QString detailText=QStringLiteral("只读摘要：%1。当前编辑深度未开放阶段占用；原值、引用及排程影响保留，不改变编辑深度。").arg(summaryText);
            auto *summaryPanel=new QWidget;
            auto *summaryLayout=new QHBoxLayout(summaryPanel);summaryLayout->setContentsMargins(2,0,2,0);summaryLayout->setSpacing(4);
            auto *summaryLabel=new QLabel(summaryText);summaryLabel->setObjectName("requirementOccupancySummary");
            summaryLabel->setTextFormat(Qt::PlainText);summaryLabel->setToolTip(detailText);
            auto *detailsButton=new QPushButton(QStringLiteral("查看详情"));detailsButton->setObjectName("requirementOccupancyDetails");
            detailsButton->setAutoDefault(false);detailsButton->setFlat(true);detailsButton->setFocusPolicy(Qt::StrongFocus);
            summaryLayout->addWidget(summaryLabel,1);summaryLayout->addWidget(detailsButton);
            summaryPanel->setFocusPolicy(Qt::StrongFocus);
            summaryPanel->setAccessibleName(summaryText);
            summaryPanel->setAccessibleDescription(detailText);
            connect(detailsButton,&QPushButton::clicked,this,[this,detailText]{
                if(summaryTempNotice_){summaryTempNotice_->setText(detailText);summaryTempNotice_->setVisible(true);}
            });
            requirementTable_->setCellWidget(row,2,summaryPanel);
        }else{
            occupancyBox=new QComboBox;occupancyBox->setObjectName("requirementOccupancy");
            for(const auto &option:QStringList{"full","productive","start","finish","until_release"}){
                const auto decision=requirementOccupancyOption(option,features_,true,hasValidEvents,
                    QStringLiteral("请先创建可用的释放事件"));
                if(!decision.visible())continue;
                occupancyBox->addItem(occupancyLabel(option),option);
                const int index=occupancyBox->count()-1;
                if(!decision.enabled()){
                    if(auto *model=qobject_cast<QStandardItemModel *>(occupancyBox->model()))
                        if(auto *opt=model->item(index))opt->setFlags(opt->flags()&~Qt::ItemIsEnabled);
                    occupancyBox->setItemData(index,decision.reason,Qt::ToolTipRole);
                }
            }
            const int selected=occupancyBox->findData(occupancyToken);
            occupancyBox->setCurrentIndex(selected);
            if(selected<0)occupancyBox->setPlaceholderText(occupancyLabel(occupancyToken));
            requirementTable_->setCellWidget(row,2,occupancyBox);
        }
        auto *phaseSpin=new QSpinBox;phaseSpin->setObjectName("requirementPhase");phaseSpin->setRange(1,INT_MAX);phaseSpin->setValue(phaseMode?phase:1);
        phaseSpin->setSpecialValueText(phaseMode?QString():QStringLiteral("—"));
        auto *releaseBox=new QComboBox;releaseBox->setObjectName("requirementRelease");
        for(const auto &key:releaseChoices)releaseBox->addItem(key,key);
        if(releaseMode && !release.isEmpty() && releaseBox->findData(release)<0)
            releaseBox->addItem(release+QStringLiteral("（事件已失效）"),release);
        releaseBox->setCurrentIndex(releaseMode?(release.isEmpty()?-1:releaseBox->findData(release)):-1);
        releaseBox->setPlaceholderText(releaseMode?(releaseChoices.isEmpty()?QStringLiteral("请先创建可用的释放事件"):QStringLiteral("请选择事件")):QStringLiteral("—"));
        requirementTable_->setCellWidget(row,1,demandEdit);
        requirementTable_->setCellWidget(row,3,phaseSpin);
        requirementTable_->setCellWidget(row,4,releaseBox);
        auto syncing=std::make_shared<bool>(false);
        connect(demandEdit,&QLineEdit::textChanged,this,[this,resourceId,demandEdit]{
            if(buildingRequirements_)return;
            reqDirty_[resourceId]=true;
            reqDemand_[resourceId]=demandEdit->text();
        });
        connect(phaseSpin,&QSpinBox::valueChanged,this,[this,resourceId,phaseSpin,syncing]{
            if(*syncing || buildingRequirements_)return;
            const auto mode=reqOccupancy_.value(resourceId,pf::OccupancyMode::FullActivitySpan);
            if(mode==pf::OccupancyMode::StartPhase)reqStartMinutes_[resourceId]=phaseSpin->value();
            else if(mode==pf::OccupancyMode::FinishPhase)reqFinishMinutes_[resourceId]=phaseSpin->value();
            reqDirty_[resourceId]=true;
        });
        connect(releaseBox,&QComboBox::currentIndexChanged,this,[this,resourceId,releaseBox,syncing]{
            if(*syncing || buildingRequirements_)return;
            if(reqOccupancy_.value(resourceId,pf::OccupancyMode::FullActivitySpan)==pf::OccupancyMode::UntilReleaseEvent)
                reqReleaseEvent_[resourceId]=releaseBox->currentIndex()>=0?releaseBox->currentData().toString():QString();
            reqDirty_[resourceId]=true;
        });
        if(occupancyBox)connect(occupancyBox,&QComboBox::currentIndexChanged,this,[=,this]{
            if(buildingRequirements_)return;
            if(occupancyBox->currentIndex()<0)return;
            const auto previous=reqOccupancy_.value(resourceId,pf::OccupancyMode::FullActivitySpan);
            if(previous==pf::OccupancyMode::StartPhase)reqStartMinutes_[resourceId]=phaseSpin->value();
            else if(previous==pf::OccupancyMode::FinishPhase)reqFinishMinutes_[resourceId]=phaseSpin->value();
            else if(previous==pf::OccupancyMode::UntilReleaseEvent && releaseBox->currentIndex()>=0)
                reqReleaseEvent_[resourceId]=releaseBox->currentData().toString();
            const auto next=occupancyMode(occupancyBox->currentData().toString());
            reqOccupancy_[resourceId]=next;
            *syncing=true;
            QSignalBlocker b1(phaseSpin),b2(releaseBox);
            const bool nextPhase=next==pf::OccupancyMode::StartPhase || next==pf::OccupancyMode::FinishPhase;
            const bool nextRelease=next==pf::OccupancyMode::UntilReleaseEvent;
            if(nextPhase){
                const int minutes=next==pf::OccupancyMode::StartPhase?reqStartMinutes_.value(resourceId,1):reqFinishMinutes_.value(resourceId,1);
                phaseSpin->setSpecialValueText(QString());
                phaseSpin->setValue(std::clamp(minutes,1,INT_MAX));
            }else{
                phaseSpin->setSpecialValueText(QStringLiteral("—"));
                phaseSpin->setValue(1);
            }
            if(nextRelease){
                const auto desired=reqReleaseEvent_.value(resourceId);
                if(!desired.isEmpty() && releaseBox->findData(desired)<0)
                    releaseBox->addItem(desired+QStringLiteral("（事件已失效）"),desired);
                releaseBox->setCurrentIndex(desired.isEmpty()?-1:releaseBox->findData(desired));
            }else releaseBox->setCurrentIndex(-1);
            *syncing=false;
            syncRequirementColumns();
            reqDirty_[resourceId]=true;
            refreshSummaries();
        });
        connect(demandEdit,&QLineEdit::textChanged,this,[this]{if(!buildingRequirements_)refreshSummaries();});
    }
    buildingRequirements_=false;
    syncRequirementColumns();
    refreshSummaries();
    restoreRequirementFocus();
}
// The opening syntax is immutable. Positive line numbers identify its records,
// negative numbers identify additions. Resource insertions cannot shift either key.
pf::text::Document TaskDialog::relatedRows(const QString &section) const {
    pf::text::Document rows;
    for(const auto &r:originalRows_){
        if(r.at.section!=section || (fieldValue(r,"@id")!=ownerKey() &&
            !(section=="DEPENDENCIES" && fieldValue(r,"@to")==ownerKey())))continue;
        auto it=std::find_if(pending_.cbegin(),pending_.cend(),[&](const auto &c){
            return c.before && c.before->at.line==r.at.line;
        });
        if(it==pending_.cend())rows.append(r);
        else if(it->after)rows.append(*it->after);
    }
    for(const auto &c:pending_)if(!c.before && c.after && c.after->at.section==section)rows.append(*c.after);
    return rows;
}
void TaskDialog::stage(const QString &section,std::optional<pf::text::Record> original,bool incoming,bool remove){
    if(summary_ || !options_.document || !options_.batchRelated)return;
    std::optional<pf::text::Record> after;
    if(remove){
        if(!original)return;
        QMessageBox box(QMessageBox::Question,"删除附属记录","确认移除此记录？",QMessageBox::Yes|QMessageBox::No,this);
        box.setDefaultButton(QMessageBox::No);
        if(section.startsWith("SPACE_") || section=="MATERIAL_DEMANDS"){
            auto describe=[](const pf::text::Record &r){
                QStringList fields{r.at.section};
                for(auto [key,field]:r.fields.asKeyValueRange())fields<<key+"="+field.value;
                return fields.join(" ");
            };
            box.setObjectName("conditionRemoval");
            box.setTextFormat(Qt::PlainText);
            box.setText("仅解除本任务的关联："+describe(*original)+"\n共享对象和历史记录保留，详见详细信息。");
            QStringList details{"保留的本任务引用"};
            QSet<QString> shared;
            for(const auto &key:{"@resource","@material"})shared.insert(fieldValue(*original,key));
            for(int rid:resourceIds())for(const auto &resource:options_.resources)if(resource.id==rid){
                auto id=pf::text::resourceId(resource);details<<"资源 "+id;shared.insert(id);
            }
            for(const auto &edge:dependencyRows_){
                details<<(edge.incoming?edge.otherKey+" → "+ownerKey():ownerKey()+" → "+edge.otherKey);
                if(edge.otherKey.startsWith("EV"))shared.insert(edge.otherKey);
            }
            for(auto kind:{"SPACE_CONDITIONS","SPACE_EFFECTS","MATERIAL_DEMANDS","ACTUAL_CONSUMPTION","ACTUALS","ACTUAL_OCCUPANCY"}){
                for(const auto &row:relatedRows(kind)){
                    if(section==kind && row.at.line==original->at.line)continue;
                    details<<describe(row);
                    shared.insert(fieldValue(row,"@resource"));shared.insert(fieldValue(row,"@material"));
                }
            }
            shared.remove(QString());
            details<<"保留的共享对象、其他任务引用及现场确认";
            for(const auto &r:originalRows_){
                if(fieldValue(r,"@id")==ownerKey() || fieldValue(r,"@to")==ownerKey())continue;
                for(auto key:{"@id","@resource","@material","@to","source","release"})
                    if(shared.contains(fieldValue(r,key))){details<<describe(r);break;}
            }
            box.setDetailedText(details.join("\n"));
        }
        if(box.exec()!=QMessageBox::Yes)return;
    }else{
        QVector<pf::text::ProjectDocument::Change> batch;
        if(!options_.batchRelated(this,*options_.document,section,original,batch,ownerKey(),incoming) ||
           batch.size()!=1 || !batch.first().after)return;
        after=batch.first().after;
        after->at.line=original?original->at.line:nextTemporaryLine_--;
    }
    auto it=std::find_if(pending_.begin(),pending_.end(),[&](const auto &c){
        return original && c.after && c.after->at.line==original->at.line;
    });
    if(it==pending_.end())pending_.append(pf::text::ProjectDocument::Change{original,after});
    else if(!after && !it->before)pending_.erase(it);
    else it->after=after;
    noteRelatedPending();
    QTreeWidget *tree=section=="DEPENDENCIES"?dependencyTree_:section=="MATERIAL_DEMANDS"?materialTree_:
        section=="ACTUAL_OCCUPANCY"?occupancyTree_:section=="SPACE_EFFECTS"?effectTree_:conditionTree_;
    int index=tree->indexOfTopLevelItem(tree->currentItem());
    if(section=="DEPENDENCIES")refreshDependencies();
    else if(section=="MATERIAL_DEMANDS")refreshMaterials();
    else if(section=="ACTUAL_OCCUPANCY")refreshActualOccupancy();
    else refreshSpaceRelated();
    refreshRequirementEventOptions();
    refreshSummaries();
    if(!original)index=int(relatedRows(section).size())-1;
    if(auto *item=tree->topLevelItem(std::min(index,tree->topLevelItemCount()-1));item && !item->isHidden())
        tree->setCurrentItem(item);
}
void TaskDialog::refreshDependencies(){
    if(!dependencyTree_)return;
    dependencyTree_->clear();dependencyRows_.clear();
    if(!options_.document)return;
    auto input=options_.document->snapshot();
    if(!input)return;
    QMap<int,QString> names,keys;
    for(const auto &task:input->model.tasks){
        keys[task.id]=pf::text::activityId(task);
        names[task.id]=keys[task.id]+" "+task.name;
    }
    const int taskId=original_.id;
    {
        QMap<QString,QString> keyNames;
        for(auto [id,key]:keys.asKeyValueRange())keyNames[key]=names.value(id,key);
        for(const auto &r:relatedRows("DEPENDENCIES")){
            DependencyRow row;
            row.incoming=fieldValue(r,"@to")==ownerKey();
            row.otherKey=row.incoming?fieldValue(r,"@id"):fieldValue(r,"@to");
            row.otherName=keyNames.value(row.otherKey,row.otherKey);
            row.lagDays=fieldValue(r,"lag_days").isEmpty()?0:fieldValue(r,"lag_days").toDouble();
            row.calendar=fieldValue(r,"calendar")=="workday"?pf::LagCalendar::Workday:pf::LagCalendar::CalendarDay;
            row.category=fieldValue(r,"category").isEmpty()?"process":fieldValue(r,"category");
            row.sourceLabel=r.at.line<0?"显式（待保存）":"显式";row.record=r;
            dependencyRows_.append(row);
            auto *item=new QTreeWidgetItem(dependencyTree_,{row.incoming?"前置":"后继",row.otherName,
                row.sourceLabel,row.category,QString::number(row.lagDays,'g',12),row.calendar==pf::LagCalendar::Workday?"工作日":"自然日"});
            item->setData(0,Qt::UserRole,row.otherKey);
            item->setToolTip(2,"保存任务后将写入显式关系");
        }
    }
    for(const auto &dep:input->model.dependencies){
        if(dep.predecessor!=taskId && dep.successor!=taskId)continue;
        DependencyRow row;
        row.incoming=dep.successor==taskId;
        const int other=row.incoming?dep.predecessor:dep.successor;
        row.otherKey=keys.value(other,QString::number(other));
        row.otherName=names.value(other,QString::number(other));
        row.lagDays=dep.lagDays;row.calendar=dep.calendar;row.category=dep.category;
        const bool derived=dep.templateRelationId.has_value() || dep.workTemplateStepRelationId.has_value();
        row.derived=derived;
        if(derived){
            row.sourceLabel=dep.templateRelationId?"工序继承":"步骤继承";
            row.ruleSection=dep.templateRelationId?"PROCESS_LINKS":"STEP_LINKS";
            row.ruleId=QString::number(dep.templateRelationId?*dep.templateRelationId:*dep.workTemplateStepRelationId);
        }else continue;
        dependencyRows_.append(row);
        auto *item=new QTreeWidgetItem(dependencyTree_,{row.incoming?"前置":"后继",row.otherName,
            row.sourceLabel,row.category,QString::number(row.lagDays,'g',12),dep.calendar==pf::LagCalendar::Workday?"工作日":"自然日"});
        item->setData(0,Qt::UserRole,row.otherKey);
        item->setToolTip(2,row.derived?"由来源规则生成，只读；请修改规则":"显式记录，可编辑间隔、日历与类别");
    }
    for(int c=0;c<dependencyTree_->columnCount();++c)dependencyTree_->resizeColumnToContents(c);
    dependencySearch_->textChanged(dependencySearch_->text());
}
void TaskDialog::refreshMaterials(){
    if(!materialTree_)return;
    materialTree_->clear();materialRows_.clear();
    if(!options_.document)return;
    auto materialName=[&](QString key){
        for(const auto &r:options_.document->records())if(r.at.section=="MATERIALS" && r.at.entity==key)
            return key+" "+fieldValue(r,"name");
        return key;
    };
    using MaterialUnit=QPair<QString,QString>;
    QMap<MaterialUnit,double> consumed,demand;
    auto keyOf=[](const auto &row){return MaterialUnit{fieldValue(row,"@material"),fieldValue(row,"unit")};};
    for(const auto &fact:originalRows_)if(fact.at.section=="ACTUAL_CONSUMPTION" && fieldValue(fact,"@id")==ownerKey())
        consumed[keyOf(fact)]+=fieldValue(fact,"quantity").toDouble();
    materialRows_=relatedRows("MATERIAL_DEMANDS");
    for(const auto &r:materialRows_)demand[keyOf(r)]+=fieldValue(r,"quantity").toDouble();
    for(const auto &r:materialRows_){
        auto key=fieldValue(r,"@material");
        const double used=consumed.value(keyOf(r));
        auto *item=new QTreeWidgetItem(materialTree_,{materialName(key),fieldValue(r,"quantity"),fieldValue(r,"unit"),
            QString::number(used,'g',12),QString::number(std::max(0.,demand.value(keyOf(r))-used),'g',12)});
        item->setData(0,Qt::UserRole,key);
    }
    for(int c=0;c<materialTree_->columnCount();++c)materialTree_->resizeColumnToContents(c);
    materialSearch_->textChanged(materialSearch_->text());
}
void TaskDialog::refreshSpaceRelated(){
    auto reload=[&](QTreeWidget *tree,const QString &section,QVector<pf::text::Record> &rows){
        if(!tree)return;tree->clear();rows.clear();
        for(const auto &r:relatedRows(section)){
            rows.append(r);
            auto *item=new QTreeWidgetItem(tree,QStringList{fieldValue(r,"@id"),fieldValue(r,"@resource")}+
                pf::ui::forms::spatialCells(r)+QStringList{fieldValue(r,"notes")});
            const auto resource=fieldValue(r,"@resource");
            item->setData(0,Qt::UserRole,resource);
            item->setData(0,Qt::UserRole+1,resource+"#"+QString::number(r.at.line));
            item->setData(0,Qt::UserRole+2,fieldValue(r,"@id"));
        }
    };
    reload(conditionTree_,"SPACE_CONDITIONS",conditionRows_);
    reload(effectTree_,"SPACE_EFFECTS",effectRows_);
}
void TaskDialog::refreshActualOccupancy(){
    if(!occupancyTree_)return;
    occupancyTree_->clear();occupancyRows_.clear();
    if(!options_.document)return;
    auto resourceName=[&](QString key){
        for(const auto &r:options_.document->records())if(r.at.section=="RESOURCES" && r.at.entity==key)return key+" "+fieldValue(r,"name");
        return key;
    };
    for(const auto &r:relatedRows("ACTUAL_OCCUPANCY")){
        occupancyRows_.append(r);
        auto *item=new QTreeWidgetItem(occupancyTree_,{resourceName(fieldValue(r,"@resource")),fieldValue(r,"start"),fieldValue(r,"finish"),fieldValue(r,"demand")});
        item->setData(0,Qt::UserRole,fieldValue(r,"@resource"));
        item->setData(0,Qt::UserRole+1,r.at.line);
    }
    if(occupancyRows_.isEmpty())actualOccupancyExpanded_=false;
    if(occupancyTree_->currentItem())occupancyTree_->itemSelectionChanged();
    refreshActualState();
}

void TaskDialog::rebuildProductionModeModel(){
    if(!mode_)return;
    const auto caps=TaskCapabilities::forType(pf::activityType(type_?type_->currentData().toString():QStringLiteral("work")),summary_);
    QStringList desired;
    for(const auto &token:QStringList{"fixed","estimate","physical","quantity"}){
        if(taskModeOption(token,features_,caps,summary_).enabled())desired<<token;
    }
    QSignalBlocker block(mode_);
    rebuildingMode_=true;
    mode_->clear();
    for(const auto &token:desired)mode_->addItem(taskModeLabel(token),token);
    if(desired.contains(modeSelection_)){
        mode_->setCurrentIndex(mode_->findData(modeSelection_));
    }else{
        mode_->setCurrentIndex(-1);
        mode_->setPlaceholderText(modeSelection_.isEmpty()?QStringLiteral("—"):taskModeLabel(modeSelection_)+QStringLiteral("（当前不可选）"));
    }
    QStringList names;
    for(const auto &token:desired)names<<taskModeLabel(token);
    mode_->setToolTip(names.isEmpty()?QStringLiteral("当前任务类型不适用工期模式"):
        QStringLiteral("可选工期模式：")+names.join("、")+QStringLiteral("。已隐藏当前编辑深度或任务能力不提供的模式。"));
    rebuildingMode_=false;
}
void TaskDialog::rebuildCrewPolicyModel(const QString &select){
    if(!crewPolicy_)return;
    if(!select.isEmpty())crewPolicySelection_=select;
    const auto caps=TaskCapabilities::forType(pf::activityType(type_?type_->currentData().toString():QStringLiteral("work")),summary_);
    const bool forcedShared=caps.production() && modeSelection_=="quantity" &&
        taskModeOption("quantity",features_,caps,summary_).enabled();
    QSignalBlocker block(crewPolicy_);
    rebuildingMode_=true;
    crewPolicy_->clear();
    if(forcedShared){
        crewPolicy_->addItem(QStringLiteral("共享班组（工程量驱动）"),QStringLiteral("shared"));
        crewPolicy_->setCurrentIndex(0);
    }else{
        crewPolicy_->addItem(QStringLiteral("无需共享班组"),QStringLiteral("none"));
        crewPolicy_->addItem(QStringLiteral("独立施工"),QStringLiteral("independent"));
        crewPolicy_->addItem(QStringLiteral("共享班组"),QStringLiteral("shared"));
        crewPolicy_->setCurrentIndex(std::max(0,crewPolicy_->findData(crewPolicySelection_)));
    }
    rebuildingMode_=false;
}
void TaskDialog::rebuildDurationUnitModel(){
    if(!durationUnit_)return;
    const bool wasRebuilding=rebuildingMode_;
    rebuildingMode_=true;
    const auto caps=TaskCapabilities::forType(pf::activityType(type_?type_->currentData().toString():QStringLiteral("work")),summary_);
    const bool waiting=caps.waiting;
    const bool elapsed=calendar_ && calendar_->currentData().toString()=="elapsed";
    QVector<int> factors{480,60,1};
    if(durationUnitOption(1440,features_,waiting,elapsed).enabled())factors.insert(1,1440);
    if(durationFactor_==1440 && !durationUnitOption(1440,features_,waiting,elapsed).enabled()){
        const qint64 minutes=qRound64(duration_->value()*durationFactor_);
        durationFactor_=480;
        duration_->setMaximum(double(std::numeric_limits<int>::max())/durationFactor_);
        duration_->setSingleStep(5.0/durationFactor_);
        duration_->setValue(double(minutes)/480.0);
    }
    QSignalBlocker block(durationUnit_);
    rebuildingMode_=true;
    durationUnit_->clear();
    for(int factor:factors)durationUnit_->addItem(durationUnitLabel(factor),factor);
    durationUnit_->setCurrentIndex(std::max(0,durationUnit_->findData(durationFactor_)));
    rebuildingMode_=wasRebuilding;
}
void TaskDialog::rebuildTaskTypeVisibility(){
    if(!type_ || !basicForm_)return;
    const auto caps=TaskCapabilities::forType(pf::activityType(type_->currentData().toString()),summary_);
    const bool visible=taskTypeOption(features_,caps,summary_).visible();
    basicForm_->setRowVisible(type_,visible);
    type_->setEnabled(visible);
    if(!visible){
        type_->setToolTip(QStringLiteral("当前编辑深度或汇总任务不提供活动类型转换；已有类型原值保留并继续参与排程。"));
    }else{
        type_->setToolTip(QString());
    }
    QString summaryText;
    const QString token=type_->currentData().toString();
    if(summary_){
        summaryText=QStringLiteral("汇总任务（不直接参与排程，不提供类型切换）");
    }else if(token!="work"){
        summaryText=QStringLiteral("活动类型：")+taskTypeLabel(token)+QStringLiteral("（当前档位仅只读摘要，不提供类型切换；原类型继续参与排程）");
    }
    if(typeSummary_){
        typeSummary_->setText(summaryText);
        typeSummary_->setAccessibleName(summaryText);
        typeSummary_->setVisible(!visible && !summaryText.isEmpty());
        basicForm_->setRowVisible(typeSummary_,!visible && !summaryText.isEmpty());
    }
}
QString modeDraftSummary(const QString &mode,const QString &quantity,const QString &unit,
                         const QString &productivity,int periodMultiplier,double efficiency){
    QString out=taskModeLabel(mode);
    if(!quantity.trimmed().isEmpty())out+=" · "+quantity.trimmed()+(!unit.trimmed().isEmpty()?" "+unit.trimmed():"");
    if(mode=="quantity")out+=QStringLiteral(" · 共享班组");
    if(efficiency>0 && efficiency!=1.0)out+=QStringLiteral(" · 效率 ")+QString::number(efficiency,'g',12);
    Q_UNUSED(productivity);Q_UNUSED(periodMultiplier);
    return out;
}
void TaskDialog::updateType() {
    const auto caps=TaskCapabilities::forType(pf::activityType(type_->currentData().toString()),summary_);
    const bool event=caps.event,waiting=caps.waiting;
    categoryTabs_->setTabEnabled(2,caps.execution() || summary_);
    for(int index:{3,4})categoryTabs_->setTabEnabled(index,caps.leaf);
    for(int index:{5,6})categoryTabs_->setTabEnabled(index,caps.execution());
    refreshActualState();
    traffic_->setEnabled(!event && occupancy_->currentData()=="reduce" && spaceOccupancyOption(occupancy_->currentData().toString(),features_,caps,hasSelectedAccess()).enabled());
    if(!event && original_.type==pf::ActivityType::Milestone && duration_->value()==0)
        duration_->setValue(5.0/durationFactor_);
    if(!waiting && !previousCalendarToken_.isEmpty()){
        QSignalBlocker block(calendar_);
        const int index=calendar_->findData(previousCalendarToken_);
        if(index>=0)calendar_->setCurrentIndex(index);
        previousCalendarToken_.clear();
    }
    if(form_ && quickForm_)
        quickForm_->setRowVisible(durationPanel_,!event && (!summary_ || options_.summary.canDistribute));
    if(basicForm_){
        const bool eventRows=event && !summary_;
        basicForm_->setRowVisible(eventStatus_,eventRows);
        basicForm_->setRowVisible(eventTime_,eventRows && (eventStatus_->currentData()=="planned" || eventStatus_->currentData()=="occurred"));
    }
    if(waiting){
        if(previousCalendarToken_.isEmpty())previousCalendarToken_=calendar_->currentData().toString();
        QSignalBlocker block(calendar_);
        calendar_->setCurrentIndex(std::max(0,calendar_->findData("elapsed")));
        calendar_->setEnabled(false);
    }else{
        calendar_->setEnabled(!event && hasFeature(pf::ui::Feature::TimeConditions));
    }
    noisy_->setEnabled(!event && !waiting && hasFeature(pf::ui::Feature::TimeConditions));
    earliestEnabled_->setEnabled(!event && hasFeature(pf::ui::Feature::TimeConditions));
    earliest_->setEnabled(earliestEnabled_->isEnabled() && earliestEnabled_->isChecked());
    eventStatus_->setEnabled(event);
    eventTime_->setEnabled(event && (eventStatus_->currentData()=="planned" || eventStatus_->currentData()=="occurred"));
    updateProduction();
}
void TaskDialog::updateProduction() {
    const auto caps=TaskCapabilities::forType(pf::activityType(type_->currentData().toString()),summary_);
    const bool event=caps.event,waiting=caps.waiting,usesCrew=caps.crew;
    const bool showProduction=!summary_ && !event && !waiting && caps.production();
    const bool processFeature=hasFeature(pf::ui::Feature::ProcessLibrary);
    rebuildProductionModeModel();
    rebuildCrewPolicyModel();
    rebuildDurationUnitModel();

    const bool modeVisible=showProduction && mode_ && mode_->currentIndex()>=0 &&
        !mode_->currentData().toString().isEmpty();
    const QString modeToken=modeSelection_;
    const bool advancedFiltered=showProduction && !modeVisible;
    const bool quantityMode=modeVisible && modeToken=="quantity";
    const bool estimate=modeVisible && modeToken=="estimate";
    const bool physical=modeVisible && modeToken=="physical";
    const bool calculated=quantityMode || estimate;
    const bool readOnlyCalculated=advancedFiltered && (modeToken=="quantity" || modeToken=="estimate");
    if(quantityMode && periodMultiplier_!=1){
        bool ok=false;const double rate=QLocale::c().toDouble(productivity_->text(),&ok);
        const int oldMultiplier=periodMultiplier_;
        periodMultiplier_=1;
        if(ok){
            QSignalBlocker rateBlock(productivity_);
            productivity_->setText(QString::number(rate/double(oldMultiplier),'g',17));
        }
        QSignalBlocker block(period_);
        period_->setCurrentIndex(std::max(0,period_->findData(1)));
    }
    const bool shared=quantityMode || crewPolicySelection_=="shared";
    if(estimate && efficiency_->value()!=1.0 && efficiencyAdvanced_ && !efficiencyAdvanced_->isChecked()){
        QSignalBlocker block(efficiencyAdvanced_);
        efficiencyAdvanced_->setChecked(true);
    }
    const bool processSelected=process_->currentData().toInt()!=0;
    const bool syncAvailable=processFeature && quantityMode && processSelected;
    QWidget *focusBefore=QApplication::focusWidget();
    if(form_){
        quantityHint_->setText(estimate?QStringLiteral("综合产量按每有效小时保存，班组数不改变估算。"):
            (modeToken=="quantity"?QStringLiteral("工程量驱动使用单班组小时产量，需要共享班组。"):QString()));
        form_->setRowVisible(mode_,productionRowBusinessAllowed(mode_));
        form_->setRowVisible(quantity_,productionRowBusinessAllowed(quantity_));
        form_->setRowVisible(unit_,productionRowBusinessAllowed(unit_));
        form_->setRowVisible(period_,productionRowBusinessAllowed(period_));
        form_->setRowVisible(productivity_,productionRowBusinessAllowed(productivity_));
        form_->setRowVisible(efficiency_,productionRowBusinessAllowed(efficiency_));
        form_->setRowVisible(efficiencyAdvanced_,productionRowBusinessAllowed(efficiencyAdvanced_));
        form_->setRowVisible(efficiencySummary_,productionRowBusinessAllowed(efficiencySummary_));
        form_->setRowVisible(crewOccupancy_,productionRowBusinessAllowed(crewOccupancy_));
        form_->setRowVisible(forecast_,productionRowBusinessAllowed(forecast_));
        form_->setRowVisible(syncProcess_,productionRowBusinessAllowed(syncProcess_));
        form_->setRowVisible(syncPreview_,productionRowBusinessAllowed(syncPreview_));
        form_->setRowVisible(quantityHint_,productionRowBusinessAllowed(quantityHint_));
        const bool showModeSummary=advancedFiltered;
        form_->setRowVisible(modeSummaryPanel_,showModeSummary);
        if(modeDetailsButton_)modeDetailsButton_->setVisible(showModeSummary);
        if(modeDetails_ && !showModeSummary){
            if(modeDetailsButton_)modeDetailsButton_->setChecked(false);
            form_->setRowVisible(modeDetails_,false);
        }
        if(showModeSummary && modeSummary_){
            const QString summary=modeDraftSummary(modeToken,quantity_->text(),unit_->text(),productivity_->text(),
                periodMultiplier_,efficiency_->value());
            modeSummary_->setText(summary);
            modeSummary_->setAccessibleName(summary);
            if(modeDetails_){
                QStringList lines;
                lines<<QStringLiteral("当前配置：")+modeSummary_->text();
                lines<<QStringLiteral("工程数量：")+(quantity_->text().trimmed().isEmpty()?QStringLiteral("未填写"):quantity_->text().trimmed());
                lines<<QStringLiteral("单位：")+(unit_->text().trimmed().isEmpty()?QStringLiteral("未填写"):unit_->text().trimmed());
                lines<<QStringLiteral("产量：")+(productivity_->text().trimmed().isEmpty()?QStringLiteral("未填写"):productivity_->text().trimmed())
                       +" / "+(periodMultiplier_==8?QStringLiteral("每工日"):QStringLiteral("每有效小时"));
                lines<<QStringLiteral("效率：")+QString::number(efficiency_->value(),'g',12);
                lines<<QStringLiteral("班组方式：共享班组");
                lines<<QStringLiteral("当前编辑深度不提供该模式的编辑入口；原值及排程影响保留，切换更高编辑深度后可继续编辑。");
                modeDetails_->setText(lines.join('\n'));
                form_->setRowVisible(modeDetails_,modeDetailsButton_ && modeDetailsButton_->isChecked());
            }
        }
        mode_->setEnabled(showProduction && !advancedFiltered);
        for(auto *w:QList<QWidget *>{quantity_,unit_,productivity_,efficiency_})w->setEnabled(calculated);
        period_->setEnabled(estimate);
        crewOccupancy_->setEnabled(usesCrew && !physical && !advancedFiltered);
        form_->setRowVisible(restoreDuration_,false);
    }
    if(efficiencySummary_){
        const double v=efficiency_->value();
        efficiencySummary_->setText(QStringLiteral("效率：%1（%2）").arg(QString::number(v,'g',12),v==1.0?QStringLiteral("默认"):QStringLiteral("非默认")));
    }
    if(scheduleOptionsSummary_){
        scheduleOptionsSummary_->setText(QStringLiteral("排程优先级：%1").arg(priority_->value()));
        scheduleOptionsSummary_->setVisible(!moreSchedule_->isChecked() && priority_->value()!=50);
    }
    if(moreSchedule_&&form_)form_->setRowVisible(priority_,moreSchedule_->isChecked());
    if(earliestEnabled_ && earliest_)earliest_->setVisible(earliestEnabled_->isChecked() && !event);
    refreshSummaries();
    const bool expanded=advanced_->isChecked();
    basicForm_->setRowVisible(process_,expanded && processFeature && caps.execution());
    basicForm_->setRowVisible(trade_,expanded && usesCrew);
    basicForm_->setRowVisible(applyTrade_,expanded && usesCrew && summary_ && trade_->isEnabled());
    basicForm_->setRowVisible(crewRequirement_,expanded && usesCrew);
    basicForm_->setRowVisible(crewPolicy_,expanded && usesCrew);
    if(summary_)basicForm_->setRowVisible(syncCrew_,expanded && usesCrew);
    crewPolicy_->setEnabled(!quantityMode && !event);
    syncProcess_->setEnabled(syncAvailable);
    if(!syncAvailable){QSignalBlocker block(syncProcess_);syncProcess_->setChecked(false);}
    if(syncPreview_){
        const int processId=process_->currentData().toInt();
        QString processName;
        for(const auto &entry:options_.processes)if(entry.id==processId)processName=entry.id?QString::number(entry.id)+" "+entry.name:entry.name;
        if(processFeature && quantityMode && !processSelected){
            syncPreview_->setText(QStringLiteral("请先选择工序模板"));
        }else if(syncAvailable){
            syncPreview_->setText(QStringLiteral("同步预览：保存并勾选后将把工序 %1 的标准更新为 单位=%2，每班组小时产量=%3，效率=%4。")
                .arg(processName,unit_->text().trimmed(),productivity_->text().trimmed(),QString::number(efficiency_->value(),'g',12)));
        }else{
            syncPreview_->setText(QStringLiteral("同步仅在选择所属工序并使用工程量驱动模式时可用；默认不勾选，不会修改工序标准。"));
        }
    }
    if(calculated && !lastQuantityMode_)savedDurationMinutes_=qRound64(duration_->value()*durationFactor_);
    lastQuantityMode_=calculated;
    if(calculated || readOnlyCalculated){
        int minutes=0;QString message;
        if(productionForecast(minutes,message)){
            if(calculated)duration_->setValue(double(minutes)/durationFactor_);
            forecast_->setText(QStringLiteral("预计工期：%1（%2 分钟）\n%3").arg(durationText(minutes),QString::number(minutes),message));
            forecast_->setStyleSheet(QString());
        }else{
            forecast_->setText(QStringLiteral("无法计算预计工期：")+message);
            forecast_->setStyleSheet(QStringLiteral("color:#b3261e;"));
        }
    }else{
        if(savedDurationMinutes_>0 && !event && !waiting && !advancedFiltered)
            duration_->setValue(double(savedDurationMinutes_)/durationFactor_);
        savedDurationMinutes_=0;
        if(waiting)
            forecast_->setText(QStringLiteral("等待/养护：工期按自然连续时间计算，不受工作日历、休息日与班次限制。"));
        else if(physical)
            forecast_->setText(QStringLiteral("物理时间：工期按自然连续时间计算，不受工作日历与休息日限制。"));
        else
            forecast_->setText(QStringLiteral("固定工期：按填写的工期排程。\n工程量驱动：工期 = 工程量 ÷（单位/班组小时 × 效率）。"));
        forecast_->setStyleSheet(QString());
    }
    const bool toFixed=convertingEstimate_ && modeVisible && modeToken=="fixed";
    form_->setRowVisible(restoreDuration_,toFixed && manualDuration_>0);
    if(toFixed){
        restoreDuration_->setText(QString("恢复此前手填的 %1 分钟").arg(manualDuration_));
        forecast_->setText(QString("采用 %1 分钟，保存后移除工程量、单位、产量和效率。")
            .arg(qRound64(duration_->value()*durationFactor_)));
    }
    const bool focusWasProduction=focusBefore && (focusBefore==mode_ || focusBefore==quantity_ || focusBefore==unit_ ||
        focusBefore==period_ || focusBefore==productivity_ || focusBefore==efficiency_ || focusBefore==crewOccupancy_ ||
        focusBefore==forecast_ || focusBefore==efficiencyAdvanced_ || focusBefore==syncProcess_ || focusBefore==quantityHint_ ||
        focusBefore==restoreDuration_ || focusBefore==modeSummaryPanel_);
    if(focusWasProduction && (!focusBefore->isVisible() || !focusBefore->isEnabled()) &&
       mode_ && mode_->isVisible() && mode_->isEnabled())
        mode_->setFocus(Qt::OtherFocusReason);
    const bool canEditDuration=(!summary_ || (distribute_ && distribute_->isChecked())) && !event;
    duration_->setEnabled(canEditDuration && !calculated && !advancedFiltered);
    durationUnit_->setEnabled(canEditDuration && !calculated && !advancedFiltered);
    if(summary_)crewRequirement_->setText(QStringLiteral("按各下级任务的班组设置排程。"));
    else if(waiting)crewRequirement_->setText(QStringLiteral("等待/养护活动不要求施工班组，按自然连续时间占用空间。"));
    else if(!usesCrew)crewRequirement_->setText(QStringLiteral("此活动类型不要求施工班组。"));
    else if(!shared)crewRequirement_->setText(QStringLiteral("此任务不占用共享班组。"));
    else {
        QStringList candidates;
        for(const auto &r:options_.resources)if(r.type==pf::ResourceType::Crew)
            candidates<<pf::text::resourceId(r)+" "+r.name+" · "+(!r.enabled?"已停用":!r.skills.contains(trade_->currentText())?"技能不符":r.capacity<=0?"基础容量为零":"技能匹配");
        crewRequirement_->setText("所需工种："+trade_->currentText()+"。实际分配以排程为准。\n"+
            (candidates.empty()?QString("暂无班组，可在资源页新增班组或补充技能。"):candidates.join("、")));
    }
    applyFeatureVisibility();
}
bool TaskDialog::temporaryTabBusinessAllowed(int index) const{
    const auto caps=TaskCapabilities::forType(pf::activityType(type_?type_->currentData().toString():QStringLiteral("work")),summary_);
    if(index==0||index==1||index==7)return true;
    if(index==2)return caps.execution()||summary_;
    if(index==3||index==4)return caps.leaf;
    if(index==5||index==6)return caps.execution();
    return false;
}
bool TaskDialog::productionRowBusinessAllowed(QWidget *row) const{
    if(!row || !form_)return false;
    const auto caps=TaskCapabilities::forType(pf::activityType(type_?type_->currentData().toString():QStringLiteral("work")),summary_);
    const bool event=caps.event,waiting=caps.waiting,usesCrew=caps.crew;
    const bool showProduction=!summary_ && !event && !waiting && caps.production();
    const bool processFeature=hasFeature(pf::ui::Feature::ProcessLibrary);
    const bool modeVisible=showProduction && mode_ && mode_->currentIndex()>=0 &&
        !mode_->currentData().toString().isEmpty();
    const bool advancedFiltered=showProduction && !modeVisible;
    const QString modeToken=modeSelection_;
    const bool quantityMode=modeVisible && modeToken=="quantity";
    const bool estimate=modeVisible && modeToken=="estimate";
    const bool physical=modeVisible && modeToken=="physical";
    const bool calculated=quantityMode || estimate;
    const bool shared=quantityMode || crewPolicySelection_=="shared";
    const bool efficiencyExpanded=!estimate ||
        (efficiencyAdvanced_ && (efficiencyAdvanced_->isChecked() || efficiency_->value()!=1.0));
    if(row==mode_)return showProduction && !advancedFiltered;
    if(row==forecast_)return waiting || (showProduction && (estimate || quantityMode || physical || advancedFiltered));
    if(advancedFiltered)return false;
    if(row==quantity_||row==unit_||row==productivity_)return showProduction && calculated;
    if(row==period_)return showProduction && estimate;
    if(row==efficiency_)return showProduction && calculated && efficiencyExpanded;
    if(row==efficiencyAdvanced_)return showProduction && estimate;
    if(row==efficiencySummary_)return showProduction && estimate && !efficiencyExpanded;
    if(row==crewOccupancy_)return showProduction && quantityMode && usesCrew && shared;
    if(row==syncProcess_||row==syncPreview_)return showProduction && quantityMode && processFeature;
    if(row==quantityHint_)return showProduction && calculated;
    return false;
}
bool TaskDialog::temporaryRowBusinessAllowed(QWidget *row) const{
    if(!row)return false;
    const auto caps=TaskCapabilities::forType(pf::activityType(type_?type_->currentData().toString():QStringLiteral("work")),summary_);
    const bool event=caps.event,usesCrew=caps.crew;
    if(row==advanced_||row==prerequisiteButton_||row==name_)return true;
    if(row==mode_||row==crewOccupancy_||row==quantity_||row==unit_||row==period_||row==productivity_||
       row==efficiency_||row==efficiencyAdvanced_||row==efficiencySummary_||row==forecast_||
       row==syncProcess_||row==syncPreview_||row==quantityHint_)
        return productionRowBusinessAllowed(row);
    if(row==process_)return caps.execution();
    if(row==trade_||row==applyTrade_||row==crewRequirement_||row==crewPolicy_)return usesCrew;
    if(row==calendar_||row==noisy_)return !event && !caps.waiting;
    if(row==earliestRow_||row==moreSchedule_||row==priority_||row==scheduleOptionsSummary_)
        return !event;
    if(row==requirementTable_)return (caps.execution()||summary_) && requirementTable_ && requirementTable_->rowCount()>0;
    if(row==resources_||row==resourcePhaseHint_||row==resourceCreationPanel_)return caps.execution()||summary_;
    if(row==spaces_)return caps.leaf;
    if(row==conditionTree_||row==effectTree_||row==conditionButtons_||row==effectButtons_)return caps.leaf && !event;
    if(row==occupancy_||row==traffic_)return caps.leaf && !event;
    if(row==actualStatus_||row==actualDate_)return caps.execution();
    return caps.execution()||caps.leaf;
}
bool TaskDialog::hasSelectedAccess() const{
    if(!spaces_)return false;
    for(int i=0;i<spaces_->count();++i){
        auto *item=spaces_->item(i);
        if(!item->isHidden() && item->checkState()==Qt::Checked &&
           item->data(Qt::UserRole+2).toString()=="access")return true;
    }
    return false;
}
void TaskDialog::applyFeatureVisibility(){
    if(methods_)refreshMethods();
    const auto caps=TaskCapabilities::forType(pf::activityType(type_?type_->currentData().toString():QStringLiteral("work")),summary_);
    const bool event=caps.event,waiting=caps.waiting;
    const bool logic=hasFeature(pf::ui::Feature::Dependencies);
    const bool crew=hasFeature(pf::ui::Feature::Crew);
    const bool equipment=hasFeature(pf::ui::Feature::Equipment);
    const bool workface=hasFeature(pf::ui::Feature::WorkfaceCapacity);
    const bool spaceState=hasFeature(pf::ui::Feature::SpaceState);
    const bool transport=hasFeature(pf::ui::Feature::TransportPath);
    const bool phase=hasFeature(pf::ui::Feature::PhaseOccupancy);
    const bool resources=crew || equipment || workface || phase;
    const bool space=workface || spaceState || transport || phase;
    const bool material=hasFeature(pf::ui::Feature::MaterialSupply);
    const bool actual=hasFeature(pf::ui::Feature::ActualProgress);
    const bool processLib=hasFeature(pf::ui::Feature::ProcessLibrary);
    const bool timeConditions=hasFeature(pf::ui::Feature::TimeConditions);
    if(categoryTabs_){
        const auto tabAllowed=[&](int index,bool normally){
            return normally || (temporaryTabs_.contains(index) && temporaryTabBusinessAllowed(index));
        };
        categoryTabs_->setTabVisible(2,tabAllowed(2,resources));
        categoryTabs_->setTabVisible(3,tabAllowed(3,space));
        categoryTabs_->setTabVisible(4,tabAllowed(4,logic));
        categoryTabs_->setTabVisible(5,tabAllowed(5,material));
        categoryTabs_->setTabVisible(6,tabAllowed(6,actual));
        for(int index:temporaryTabs_){
            if(index>=0 && index<categoryTabs_->count() && temporaryTabBusinessAllowed(index)){
                categoryTabs_->setTabVisible(index,true);
                if(!(index==2 && !(caps.execution()||summary_)) && !((index==5||index==6) && !caps.execution()))
                    categoryTabs_->setTabEnabled(index,true);
            }
        }
        // Never leave focus on a hidden page.
        if(categoryTabs_->currentIndex()>=0 && !categoryTabs_->isTabVisible(categoryTabs_->currentIndex()))
            categoryTabs_->setCurrentIndex(0);
        if(QWidget *focus=QApplication::focusWidget()){
            for(int index=0;index<categoryTabs_->count();++index){
                QWidget *page=categoryTabs_->widget(index);
                if(page && page->isAncestorOf(focus) && !categoryTabs_->isTabVisible(index)){
                    if(name_&&name_->isVisible())name_->setFocus(Qt::OtherFocusReason);
                    break;
                }
            }
        }
    }
    rebuildTaskTypeVisibility();
    if(basicForm_){
        if(prerequisiteButton_)basicForm_->setRowVisible(prerequisiteButton_,logic && !summary_);
        if(!processLib)basicForm_->setRowVisible(process_,false);
        if(!crew){
            basicForm_->setRowVisible(trade_,false);
            basicForm_->setRowVisible(applyTrade_,false);
            basicForm_->setRowVisible(crewRequirement_,false);
            basicForm_->setRowVisible(crewPolicy_,false);
        }
        if(!crew && !processLib){
            basicForm_->setRowVisible(advanced_,false);
            basicForm_->setRowVisible(process_,false);
            basicForm_->setRowVisible(trade_,false);
            basicForm_->setRowVisible(applyTrade_,false);
            basicForm_->setRowVisible(crewRequirement_,false);
            basicForm_->setRowVisible(crewPolicy_,false);
            if(summary_){
                if(syncCrew_)basicForm_->setRowVisible(syncCrew_,false);
                if(syncResources_)basicForm_->setRowVisible(syncResources_,false);
            }
        }else{
            basicForm_->setRowVisible(advanced_,true);
        }
    }
    if(form_){
        if(!crew){
            form_->setRowVisible(crewOccupancy_,false);
            form_->setRowVisible(quantityHint_,false);
        }
        if(!processLib){
            form_->setRowVisible(syncProcess_,false);
            form_->setRowVisible(syncPreview_,false);
        }
        const bool timeRows=timeConditions && !event;
        if(!timeRows){
            form_->setRowVisible(calendar_,false);
            if(earliestRow_)form_->setRowVisible(earliestRow_,false);
            form_->setRowVisible(noisy_,false);
            if(workHoursLabel_)form_->setRowVisible(workHoursLabel_,false);
            if(moreSchedule_)form_->setRowVisible(moreSchedule_,false);
            if(scheduleOptionsSummary_)form_->setRowVisible(scheduleOptionsSummary_,false);
            form_->setRowVisible(priority_,false);
        }else{
            form_->setRowVisible(calendar_,!waiting);
            if(earliestRow_)form_->setRowVisible(earliestRow_,!waiting);
            form_->setRowVisible(noisy_,!waiting);
            if(workHoursLabel_)form_->setRowVisible(workHoursLabel_,!waiting);
            if(moreSchedule_)form_->setRowVisible(moreSchedule_,!waiting);
            if(scheduleOptionsSummary_)form_->setRowVisible(scheduleOptionsSummary_,!waiting && !moreSchedule_->isChecked() && priority_->value()!=50);
            form_->setRowVisible(priority_,!waiting && moreSchedule_->isChecked());
        }
    }
    if(resourceForm_){
        for(int i=0;i<resources_->count();++i){
            auto *item=resources_->item(i);
            const QString category=item->data(Qt::UserRole+1).toString();
            // Keep an existing checked binding visible even when its type is not
            // being offered for new creation; filtering never drops existing objects.
            const bool visible=category=="equipment"?(equipment || item->checkState()==Qt::Checked):true;
            item->setHidden(!visible);
        }
        for(int i=0;i<spaces_->count();++i){
            auto *item=spaces_->item(i);
            const bool existing=item->checkState()==Qt::Checked;
            item->setHidden(!(space || existing));
        }
        const bool showResourcesList=equipment||crew;
        const bool showSpacesList=workface||transport;
        const bool hasReqRows=requirementTable_ && requirementTable_->rowCount()>0;
        resourceForm_->setRowVisible(resources_,showResourcesList);
        Q_UNUSED(showSpacesList);
        resourceForm_->setRowVisible(requirementTable_,(equipment||crew||workface||phase) && hasReqRows);
        if(resourcePhaseHint_){
            const bool hint=phase && !crew && !equipment && !workface;
            resourceForm_->setRowVisible(resourcePhaseHint_,hint);
        }
        if(resourceCreationPanel_)resourceForm_->setRowVisible(resourceCreationPanel_,(crew||equipment)&&caps.execution());
        if(auto *editCrew=findChild<QPushButton *>("inlineEditCrew"))
            editCrew->setVisible(crew&&caps.crew&&caps.execution());
        if(crewEditor_)crewEditor_->setVisible(crew&&caps.crew&&caps.execution());
    }
    if(spaceForm_){
        const bool showSpacesList=workface||transport;
        spaceForm_->setRowVisible(spaces_,showSpacesList);
        const bool showRules=spaceState && caps.leaf && !event;
        spaceForm_->setRowVisible(conditionTree_,showRules);
        spaceForm_->setRowVisible(conditionButtons_,showRules);
        spaceForm_->setRowVisible(effectTree_,showRules);
        spaceForm_->setRowVisible(effectButtons_,showRules);
        const bool allowOccupancy=transport && caps.leaf && !event && !waiting;
        const bool accessSelected=hasSelectedAccess();
        spaceForm_->setRowVisible(occupancy_,allowOccupancy);
        occupancy_->setEnabled(allowOccupancy && accessSelected);
        const bool reduction=allowOccupancy && accessSelected && occupancy_->currentData()=="reduce";
        spaceForm_->setRowVisible(traffic_,reduction);
        traffic_->setEnabled(reduction);
        if(spaceHint_){
            QString hint;
            if(allowOccupancy && !accessSelected)
                hint=QStringLiteral("请先选择通道资源");
            else if(phase && !workface && !spaceState && !transport)
                hint=QStringLiteral("当前仅开放阶段占用：请先绑定资源，再在资源需求中设置开始阶段、结束阶段或直到释放；这里不开放设备或班组新建。");
            else if(transport && !spaceState && !workface && !phase && !accessSelected)
                hint=QStringLiteral("仅开放运输路径：请先绑定通行区域资源，再设置通行影响。");
            spaceHint_->setText(hint);
            spaceHint_->setAccessibleName(hint);
            spaceForm_->setRowVisible(spaceHint_,!hint.isEmpty());
        }
        spaces_->setEnabled(!event && caps.leaf);
        conditionTree_->setEnabled(!event && caps.leaf);
        effectTree_->setEnabled(!event && caps.leaf);
        occupancy_->setToolTip(allowOccupancy && !accessSelected?QStringLiteral("请先选择通道资源"):QString());
        occupancy_->setAccessibleDescription(allowOccupancy && !accessSelected?QStringLiteral("请先选择通道资源"):QString());
    }
    for(auto [form,row]:temporaryRows_){
        if(form && row && temporaryRowBusinessAllowed(row)){
            form->setRowVisible(row,true);
            row->setVisible(true);
        }
    }
    for(int index:temporaryTabs_){
        if(categoryTabs_ && index>=0 && index<categoryTabs_->count() && temporaryTabBusinessAllowed(index)){
            categoryTabs_->setTabVisible(index,true);
            categoryTabs_->setTabEnabled(index,true);
        }
    }
}
bool TaskDialog::productionValidation(QString &field,QString &message) const {
    const QString quantityText=quantity_->text().trimmed();
    if(quantityText.isEmpty()){field="taskQuantity";message=QStringLiteral("请填写工程量");return false;}
    bool okQuantity=false;
    const double quantity=QLocale::c().toDouble(quantityText,&okQuantity);
    if(!okQuantity || !std::isfinite(quantity) || quantity<=0){field="taskQuantity";message=QStringLiteral("工程量须为大于 0 的数字");return false;}
    const QString unit=unit_->text().trimmed();
    if(unit.isEmpty()){field="taskUnit";message=QStringLiteral("请填写单位（如 t、m2、m3）");return false;}
    const QString productivityText=productivity_->text().trimmed();
    if(productivityText.isEmpty()){field="taskProductivity";message=QStringLiteral("请填写产量");return false;}
    bool okProductivity=false;
    const double productivity=QLocale::c().toDouble(productivityText,&okProductivity)/double(std::max(1,period_->currentData().toInt()));
    if(!okProductivity || !std::isfinite(productivity) || productivity<=0){field="taskProductivity";message=QStringLiteral("产量须为大于 0 的数字");return false;}
    const double efficiency=efficiency_->value();
    if(!(efficiency>0 && efficiency<=1)){field="taskEfficiency";message=QStringLiteral("效率须大于 0 且不超过 1");return false;}
    return true;
}
void TaskDialog::focusProductionField(const QString &field){
    QWidget *target=nullptr;
    if(field=="taskQuantity")target=quantity_;
    else if(field=="taskUnit")target=unit_;
    else if(field=="taskProductivity")target=productivity_;
    else if(field=="taskEfficiency")target=efficiency_;
    else target=quantity_;
    if(form_ && target){
        revealTemporaryRow(form_,target);
        if(target==efficiency_)revealTemporaryRow(form_,efficiency_);
    }
    if(categoryTabs_)revealTemporaryTab(1);
    if(categoryTabs_)categoryTabs_->setCurrentIndex(1);
    applyFeatureVisibility();
    if(target)target->setFocus(Qt::OtherFocusReason);
}
bool TaskDialog::productionForecast(int &minutes,QString &message) const {
    QString field;
    if(!productionValidation(field,message))return false;
    bool okQuantity=false,okProductivity=false;
    const double quantity=QLocale::c().toDouble(quantity_->text().trimmed(),&okQuantity);
    const double productivity=QLocale::c().toDouble(productivity_->text().trimmed(),&okProductivity)/double(std::max(1,period_->currentData().toInt()));
    const QString unit=unit_->text().trimmed();
    const double efficiency=efficiency_->value();
    pf::Activity preview;
    preview.production={pf::DurationMode::Estimate,quantity,unit,productivity,efficiency};
    try{minutes=pf::forecastMinutes(preview).value();}
    catch(const std::exception &e){message=QString::fromUtf8(e.what());return false;}
    message=QStringLiteral("计算式：%1 %2 ÷（%3 %2/有效小时 × 效率 %4）")
        .arg(QString::number(quantity,'g',12),unit,QString::number(productivity,'g',12),QString::number(efficiency,'g',12));
    return true;
}
bool TaskDialog::syncProcess() const {
    return syncProcess_ && syncProcess_->isEnabled() && syncProcess_->isChecked() &&
        mode_ && mode_->currentIndex()>=0 && mode_->currentData().toString()=="quantity" &&
        process_->currentData().toInt()!=0;
}
pf::Activity TaskDialog::task() const {
    auto t=original_;
    t.name=name_->text();
    const auto currentCaps=TaskCapabilities::forType(pf::activityType(type_->currentData().toString()),summary_);
    const bool typeEditable=taskTypeOption(features_,currentCaps,summary_).enabled() &&
        type_ && type_->currentIndex()>=0;
    t.type=typeEditable?pf::activityType(type_->currentData().toString()):original_.type;
    t.trade=hasFeature(pf::ui::Feature::Crew)?trade_->currentText():original_.trade;
    const auto caps=TaskCapabilities::forType(t.type,summary_);
    const bool event=caps.event,waiting=caps.waiting,usesCrew=caps.crew;
    const bool timeConditions=hasFeature(pf::ui::Feature::TimeConditions);
    const bool calendarAvailable=timeConditions && !event && !waiting;
    if(waiting){
        // Preserve the original representation on unrelated edits to legacy waiting tasks.
        if(original_.id && original_.type==t.type && qRound64(duration_->value()*durationFactor_)==original_.durationMinutes)
            t.calendar=original_.calendar;
        else t.calendar=pf::CalendarType::Elapsed;
    }else if(calendarAvailable && calendar_ && calendar_->currentIndex()>=0){
        t.calendar=pf::calendarType(calendar_->currentData().toString());
    }else{
        t.calendar=original_.calendar;
    }
    const bool noisyAvailable=timeConditions && !event && !waiting;
    t.noisy=(noisyAvailable?noisy_->isChecked():original_.noisy) && t.type!=pf::ActivityType::Milestone;
    // Crew policy uses a stable business token; empty/unsupported indices never
    // become "no shared crew".
    if(t.type==pf::ActivityType::Construction || t.type==pf::ActivityType::Logistics){
        if(crewPolicy_ && crewPolicy_->currentIndex()>=0){
            const auto token=crewPolicy_->currentData().toString();
            if(!token.isEmpty()){
                const auto policy=token=="shared"?pf::Activity::CrewPolicy::Shared:
                    token=="independent"?pf::Activity::CrewPolicy::Independent:pf::Activity::CrewPolicy::None;
                if(policy!=original_.crewPolicy())t.setCrewPolicy(policy);
            }
        }
    }else if(t.type!=original_.type)t.setCrewPolicy(pf::Activity::CrewPolicy::None);

    const bool productionCapable=caps.production();
    const bool modeSelectable=productionCapable && mode_ && mode_->currentIndex()>=0 &&
        !mode_->currentData().toString().isEmpty();
    const QString mode=modeSelectable?mode_->currentData().toString():QString();
    const bool advancedFiltered=productionCapable && !modeSelectable &&
        original_.type==t.type && (modeSelection_=="quantity"||modeSelection_=="physical");
    if(advancedFiltered){
        // Hidden advanced mode at a lower depth: keep original production and
        // duration semantics intact on unrelated edits such as renaming.
        t.production=original_.production;
        t.durationMinutes=original_.durationMinutes;
        t.crewOccupancy=original_.crewOccupancy;
    }else{
        if(editsSplitTotal() || (!summary_ && t.type!=pf::ActivityType::Milestone))
            t.durationMinutes=int(std::nearbyint(duration_->value()*durationFactor_));
        else if(!summary_)
            t.durationMinutes=0;
        if(caps.execution()){
            if(usesCrew && crewOccupancy_){
                const auto token=crewOccupancy_->currentData().toString();
                if(!token.isEmpty())t.crewOccupancy=token=="full"?pf::OccupancyMode::FullActivitySpan:pf::OccupancyMode::ProductiveTime;
            }
            if(productionCapable){
                if(mode=="quantity" || mode=="estimate"){
                    t.production.mode=mode=="quantity"?pf::DurationMode::QuantityDriven:pf::DurationMode::Estimate;
                    t.production.quantity=QLocale::c().toDouble(quantity_->text().trimmed());
                    t.production.unit=unit_->text().trimmed();
                    const int multiplier=period_->currentIndex()>=0?std::max(1,period_->currentData().toInt()):1;
                    t.production.unitsPerCrewHour=QLocale::c().toDouble(productivity_->text().trimmed())/double(multiplier);
                    t.production.efficiency=efficiency_->value();
                    if(mode=="quantity")t.setCrewPolicy(pf::Activity::CrewPolicy::Shared);
                    int minutes=0;QString message;
                    const auto &old=original_.production;
                    if(old.mode==t.production.mode && old.quantity==t.production.quantity && old.unit==t.production.unit &&
                       old.unitsPerCrewHour==t.production.unitsPerCrewHour && old.efficiency==t.production.efficiency)
                        t.durationMinutes=original_.durationMinutes;
                    else if(productionForecast(minutes,message))t.durationMinutes=minutes;
                }else{
                    t.production.mode=mode=="physical"?pf::DurationMode::Physical:pf::DurationMode::Fixed;
                }
            }else if(original_.type!=t.type){
                t.production.mode=pf::DurationMode::Fixed;
            }else{
                t.production=original_.production;
            }
        }else if(original_.type==t.type){
            t.production=original_.production;
        }
    }
    int parent=parent_->currentIndex()>=0?parent_->currentData().toInt():original_.parentId.value_or(0);
    t.parentId=parent?std::optional<int>(parent):std::nullopt;
    const bool earliestAvailable=timeConditions && !event && !waiting;
    t.earliestStart=earliestAvailable && earliestEnabled_ && earliestEnabled_->isChecked() &&
        earliest_ ?pf::civil(earliest_->date(),earliest_->time()):original_.earliestStart;
    if(t.type==pf::ActivityType::Milestone && eventStatus_ && eventStatus_->currentIndex()>=0){
        t.eventStatus=pf::eventStatus(eventStatus_->currentData().toString());
        t.eventTime=(t.eventStatus==pf::EventStatus::Planned || t.eventStatus==pf::EventStatus::Occurred) && eventTime_
            ?pf::civil(eventTime_->date(),eventTime_->time()):QDateTime();
    }else if(t.type!=pf::ActivityType::Milestone){
        t.eventStatus=pf::EventStatus::Derived;
        t.eventTime=QDateTime();
    }
    t.priority=(timeConditions && !event && !waiting)?priority_->value():original_.priority;
    if(hasFeature(pf::ui::Feature::ProcessLibrary) && caps.execution() && process_ && process_->currentIndex()>=0){
        int process=process_->currentData().toInt();
        t.processTemplateId=process?std::optional<int>(process):std::nullopt;
    }else{
        t.processTemplateId=original_.processTemplateId;
    }
    t.notes=notes_->toPlainText();
    const bool spatialAvailable=spaceOccupancyOption("normal",features_,caps,true).visible() && occupancy_ &&
        occupancy_->isEnabled() && occupancy_->currentIndex()>=0;
    t.spatialOccupancy=spatialAvailable?pf::spatialOccupancy(occupancy_->currentData().toString()):original_.spatialOccupancy;
    if(spatialAvailable && t.spatialOccupancy==pf::SpatialOccupancy::Reduce && traffic_ && traffic_->isEnabled()){
        if(traffic_->value()!=initialTraffic_)t.trafficReduction=traffic_->value();
    }else{
        t.trafficReduction=original_.trafficReduction;
    }
    if(materialized_.duration)t.durationMinutes=*materialized_.duration;
    if(!materialized_.trade.isEmpty())t.trade=materialized_.trade;
    if(pf::usesProduction(t.production.mode)){
        if(materialized_.productivity)t.production.unitsPerCrewHour=*materialized_.productivity;
        if(materialized_.efficiency)t.production.efficiency=*materialized_.efficiency;
    }
    return t;
}
QVector<int> TaskDialog::resourceIds() const {
    QVector<int> ids;
    for(auto *list:{spaces_,resources_})for(int i=0;i<list->count();++i)
        if(list->item(i)->checkState()==Qt::Checked)ids.append(list->item(i)->data(Qt::UserRole).toInt());
    std::sort(ids.begin(),ids.end());ids.erase(std::unique(ids.begin(),ids.end()),ids.end());
    return ids;
}
bool TaskDialog::applyTradeToChildren() const{return applyTrade_->isChecked();}
bool TaskDialog::editsSplitTotal() const {return summary_ && distribute_->isChecked();}
bool TaskDialog::syncCrew() const {return summary_ && syncCrew_->isChecked();}
bool TaskDialog::syncResources() const {return summary_ && syncResources_->isChecked();}
QVector<pf::text::ProjectDocument::Change> TaskDialog::relatedPlan(const pf::text::Document &records,const QString &taskKey) const {
    using namespace pf::text;
    if(summary_)return {};
    QVector<ProjectDocument::Change> plan;
    if(methodsChanged_){
        auto desired=methodRecords(taskKey);
        for(const auto &before:records){
            const auto section=before.at.section;
            if(section=="MODE_SELECTION"?before.at.entity!=taskKey:
              ((section!="EXECUTION_MODES" && section!="MODE_REQUIREMENTS") ||
               !original_.methods.contains(before.at.entity.mid(2).toInt())))continue;
            auto it=std::find_if(desired.begin(),desired.end(),[&](const Record &r){
                return r.at.section==section && r.at.entity==before.at.entity && fieldValue(r,"@resource")==fieldValue(before,"@resource");
            });
            if(it==desired.end())plan.append(ProjectDocument::Change{before,std::nullopt});
            else{plan.append(ProjectDocument::Change{before,*it});desired.erase(it);}
        }
        for(const auto &r:desired)plan.append(ProjectDocument::Change{std::nullopt,r});
    }
    if(!pending_.isEmpty()){
        for(auto change:pending_){
            if(change.before && (change.before->at.section=="DEPENDENCIES" || change.before->at.section.startsWith("SPACE_"))){
                auto before=*change.before;
                for(const auto &key:{"@id","@to"})if(fieldValue(before,key)==ownerKey())setField(before,key,taskKey);
                change.before=before;
            }
            if(change.after){
                auto after=*change.after;
                for(const auto &key:{"@id","@to"})if(fieldValue(after,key)==ownerKey())setField(after,key,taskKey);
                change.after=after;
            }
            plan.append(change);
        }
    }
    // 2. Requirement detail overrides, driven by the current stable per-resource
    // drafts. Untouched records compare equal and are not rewritten.
    {
        QVector<ProjectDocument::Change> changes;
        auto applyDraft=[&](Record &after,int resourceId){
            const auto occupancy=reqOccupancy_.value(resourceId,pf::OccupancyMode::FullActivitySpan);
            const auto mode=token(occupancy);
            const auto demandText=reqDemand_.value(resourceId,"1").trimmed();
            bool ok=false;
            const double demand=QLocale::c().toDouble(demandText,&ok);
            const double currentDemand=fieldValue(after,"demand").isEmpty()?1.0:fieldValue(after,"demand").toDouble();
            if(!std::isfinite(demand) || std::abs(demand-currentDemand)>1e-12)
                setField(after,"demand",QString::number(demand,'g',17));
            const auto currentOccupancy=fieldValue(after,"occupancy").isEmpty()?"full":fieldValue(after,"occupancy");
            if(currentOccupancy!=mode)
                setField(after,"occupancy",mode=="full"?QString():mode);
            int phase=0;
            if(occupancy==pf::OccupancyMode::StartPhase)phase=reqStartMinutes_.value(resourceId,1);
            else if(occupancy==pf::OccupancyMode::FinishPhase)phase=reqFinishMinutes_.value(resourceId,1);
            if(phase<1 && (occupancy==pf::OccupancyMode::StartPhase || occupancy==pf::OccupancyMode::FinishPhase))phase=1;
            const int currentPhase=fieldValue(after,"phase_minutes").toInt();
            if(currentPhase!=phase)setField(after,"phase_minutes",phase?QString::number(phase):QString());
            const QString release=occupancy==pf::OccupancyMode::UntilReleaseEvent?reqReleaseEvent_.value(resourceId):QString();
            if(fieldValue(after,"release")!=release)setField(after,"release",release);
        };
        for(int resourceId:resourceIds()){
            const auto key=resourceKeys_.value(resourceId);
            if(key.isEmpty())continue;
            const Record *before=nullptr;
            for(const auto &r:records)
                if(r.at.section=="REQUIREMENTS" && r.at.entity==taskKey && fieldValue(r,"@resource")==key){before=&r;break;}
            if(before){
                auto after=*before;
                applyDraft(after,resourceId);
                bool changed=false;
                for(auto [k,f]:after.fields.asKeyValueRange())
                    if(!before->fields.contains(k) || before->fields.value(k).value!=f.value || before->fields.value(k).quoted!=f.quoted)changed=true;
                for(const auto &[k,f]:before->fields.asKeyValueRange())
                    if(!after.fields.contains(k))changed=true;
                if(changed)changes.append(ProjectDocument::Change{*before,after});
            }else{
                Record after;
                after.at.section="REQUIREMENTS";
                after.at.entity=taskKey;
                after.fields["@id"]={{},taskKey,false};
                after.fields["@resource"]={{},key,false};
                applyDraft(after,resourceId);
                changes.append(ProjectDocument::Change{std::nullopt,after});
            }
        }
        plan+=changes;
    }
    if(actualDate_ && dateConfirmed_){
        std::optional<Record> before;
        for(const auto &r:records)if(r.at.section=="PROJECT" && r.fields.contains("data_date"))before=r;
        Record after=before.value_or(Record{});
        after.at.section="PROJECT";
        const auto date=actualDate_->date().toString(Qt::ISODate);
        if(fieldValue(after,"data_date")!=date){
            setField(after,"data_date",date);
            plan.append(ProjectDocument::Change{before,after});
        }
    }
    // 3. Inline actuals + actual work interval table.
    if(actualStatus_){
        auto editText=[](QLineEdit *edit){return edit?edit->text().trimmed():QString();};
        const auto currentCompleted=editText(actualCompleted_);
        const auto currentRemaining=editText(actualRemaining_);
        const auto currentCrew=[&]{
            auto key=actualCrew_->currentData().toString();
            if(key.isEmpty() && actualCrew_->currentText().trimmed()!=QStringLiteral("—"))
                key=actualCrew_->currentText().trimmed();
            return key;
        }();
        auto sameCivil=[](const QDateTime &a,const QDateTime &b){
            return a.isValid() && b.isValid() && a.date()==b.date() && a.time()==b.time();
        };
        auto changed=[&](QCheckBox *check,QDateTimeEdit *edit,const QDateTime &initial){
            return check->isChecked()!=initial.isValid() || (check->isChecked() && !sameCivil(edit->dateTime(),initial));
        };
        const bool startChanged=changed(actualStartEnabled_,actualStart_,initialActualStart_);
        const bool finishChanged=changed(actualFinishEnabled_,actualFinish_,initialActualFinish_);
        const bool resumeChanged=changed(actualResumeEnabled_,actualResume_,initialResume_);
        const bool statusChanged=actualStatus_->currentData().toString()!=executionToken(initialActualStatus_);
        if(statusChanged || startChanged || finishChanged || resumeChanged ||
           currentCompleted!=initialCompleted_ || currentRemaining!=initialRemaining_ || currentCrew!=initialCrew_){
            const Record *before=nullptr;
            for(const auto &r:records)if(r.at.section=="ACTUALS" && r.at.entity==taskKey){before=&r;break;}
            Record after=before?*before:Record{};
            after.at.section="ACTUALS";
            if(!before)after.fields["@id"]={{},taskKey,false};
            else after.at.entity=before->at.entity;
            const auto status=actualStatus_->currentData().toString();
            if(!before || statusChanged)setField(after,"status",status);
            if(startChanged)setField(after,"start",actualStartEnabled_->isChecked()?timestampText(actualStart_):QString());
            if(finishChanged)setField(after,"finish",actualFinishEnabled_->isChecked()?timestampText(actualFinish_):QString());
            if(resumeChanged)setField(after,"resume",actualResumeEnabled_->isChecked()?timestampText(actualResume_):QString());
            if(currentCompleted!=initialCompleted_)setField(after,"completed",currentCompleted);
            if(currentRemaining!=initialRemaining_)setField(after,"remaining_minutes",currentRemaining);
            if(methods_->rowCount() && actualStartEnabled_->isChecked())
                setField(after,"actual_method",actualMethod_->currentData().toString());
            if(currentCrew!=initialCrew_)setField(after,"crew",currentCrew);
            plan.append(ProjectDocument::Change{before?std::optional<Record>(*before):std::nullopt,after});
        }
    }
    if(actualWorkTable_){
        QVector<ProjectDocument::Change> changes;
        // applyChanges resolves the original record by identity after task patches.
        for(const auto &before:removedActualWork_)changes.append(ProjectDocument::Change{before,std::nullopt});
        for(const auto &row:actualWorkRows_){
            if(row.removed)continue;
            const auto start=timestampText(row.start),finish=timestampText(row.finish);
            if(row.before){
                const auto &before=*row.before;
                auto after=before;
                if(row.start->dateTime()!=QDateTime::fromString(fieldValue(before,"start")+"Z",Qt::ISODateWithMs))
                    setField(after,"start",start);
                if(row.finish->dateTime()!=QDateTime::fromString(fieldValue(before,"finish")+"Z",Qt::ISODateWithMs))
                    setField(after,"finish",finish);
                if(fieldValue(after,"start")!=fieldValue(before,"start") || fieldValue(after,"finish")!=fieldValue(before,"finish"))
                    changes.append(ProjectDocument::Change{before,after});
            }else{
                Record after;after.at.section="ACTUAL_WORK";
                after.fields["@id"]={{},taskKey,false};
                after.fields["start"]={{},start,false};
                after.fields["finish"]={{},finish,false};
                changes.append(ProjectDocument::Change{std::nullopt,after});
            }
        }
        plan+=changes;
    }
    return plan;
}
void TaskDialog::focusError(const pf::text::Diagnostic &error){
    const auto &message=error.message;
    const QString section=error.at.section;
    auto locate=[this](const QString &category,const QString &field,const QString &rowKey={}){
        SummaryNavigationItem item;
        item.inForm=true;
        item.category=category;
        item.field=field;
        item.rowKey=rowKey;
        return locateSummaryItem(item);
    };
    auto findResourceToken=[&](const QString &text)->QString{
        QRegularExpression byName("(?:资源|空间|resource|space)?\\s*([ECSR][0-9]+)");
        auto match=byName.match(text);
        if(match.hasMatch()){
            const QString token=match.captured(1);
            if(resourceKeys_.values().contains(token))return token;
        }
        QRegularExpression numeric("资源\\s*([0-9]+)");
        match=numeric.match(text);
        if(match.hasMatch())return resourceKeys_.value(match.captured(1).toInt());
        for(const auto &key:resourceKeys_.values()){
            QRegularExpression exact("(^|[^A-Za-z0-9])"+QRegularExpression::escape(key)+"($|[^A-Za-z0-9])");
            if(exact.match(text).hasMatch())return key;
        }
        return {};
    };
    // Validation errors may target fields whose tab/row is hidden at the current
    // editing depth: temporarily reveal the exact page, group and row, then
    // focus the target without touching any other draft value.
    if(section=="MODE_SELECTION" || section=="MODE_REQUIREMENTS" || section=="EXECUTION_MODES"){
        locate("duration","executionModes");
        for(int i=0;i<methods_->rowCount();++i)if(methods_->verticalHeaderItem(i)->text()==error.at.entity)
            methods_->selectRow(i);
        return;
    }
    if(section=="REQUIREMENTS" || message.contains("资源需求") || message.contains("release_event") ||
       message.contains("occupancy/phase_minutes") || message.contains("demand/crew") ||
       (message.contains("资源") && (message.contains("需求") || message.contains("occupancy") || message.contains("phase_minutes")))){
        QString key;
        if(resourceKeys_.values().contains(error.at.entity))key=error.at.entity;
        if(key.isEmpty() && error.at.line>0){
            for(const auto &r:originalRows_)
                if(r.at.section=="REQUIREMENTS" && r.at.line==error.at.line &&
                   (r.at.entity==ownerKey() || fieldValue(r,"@id")==ownerKey())){
                    key=fieldValue(r,"@resource");break;
                }
        }
        if(key.isEmpty())key=findResourceToken(message);
        int column=2;
        if(message.contains("release") || message.contains("释放"))column=4;
        else if(message.contains("phase_minutes") || message.contains("阶段分钟"))column=3;
        else if(message.contains("occupancy") || message.contains("占用"))column=2;
        else if(message.contains("demand") || message.contains("数量"))column=1;
        locateRequirementInForm(key,column,message, QStringLiteral("班组与资源"), QStringLiteral("资源需求行"));
        return;
    }
    if(section.startsWith("ACTUAL") || message.contains("实绩") || message.contains("实际") || message.contains("复工")){
        QString field="actualStatus";
        if(section=="ACTUAL_WORK")field="actualWorkTable";
        else if(section=="ACTUAL_OCCUPANCY")field="occupancyTree";
        else if(message.contains("复工"))field="actualResume";
        else if(message.contains("完工") || message.contains("结束"))field="actualFinish";
        else if(message.contains("开始"))field="actualStart";
        else if(message.contains("剩余"))field="actualRemaining";
        else if(message.contains("完成量"))field="actualCompleted";
        else if(message.contains("占用"))field="occupancyTree";
        else if(message.contains("区间"))field="actualWorkTable";
        else if(message.contains("班组"))field="actualCrew";
        locate("actuals",field);
        if(field=="actualWorkTable" && actualWorkTable_){
            int target=-1;
            if(error.at.line>0){
                for(int i=0;i<actualWorkRows_.size();++i)
                    if(actualWorkRows_[i].before && actualWorkRows_[i].before->at.line==error.at.line){target=i;break;}
            }
            if(target>=0 && target<actualWorkTable_->rowCount()){
                actualWorkTable_->setCurrentCell(target,0);
                if(auto *item=actualWorkTable_->item(target,0))actualWorkTable_->scrollToItem(item);
            }else{
                actualWorkTable_->clearSelection();
                actualWorkTable_->setCurrentCell(-1,-1);
            }
        }
        if(field=="occupancyTree" && occupancyTree_){
            int target=-1;
            if(error.at.line>0){
                for(int i=0;i<occupancyRows_.size();++i)
                    if(occupancyRows_[i].at.line==error.at.line){target=i;break;}
            }
            if(target>=0 && target<occupancyTree_->topLevelItemCount()){
                occupancyTree_->setCurrentItem(occupancyTree_->topLevelItem(target));
                occupancyTree_->scrollToItem(occupancyTree_->topLevelItem(target));
            }else{
                occupancyTree_->clearSelection();
                occupancyTree_->setCurrentItem(nullptr);
            }
        }
        return;
    }
    if(section.startsWith("SPACE") || message.contains("空间前提") || message.contains("完成效果")){
        const bool effect=section=="SPACE_EFFECTS" || message.contains("完成效果");
        const QString treeName=effect?"effectTree":"conditionTree";
        QString key;
        if(error.at.line>0){
            for(const auto &r:originalRows_){
                if(r.at.line!=error.at.line)continue;
                if(r.at.section=="SPACE_CONDITIONS" || r.at.section=="SPACE_EFFECTS"){
                    if(fieldValue(r,"@id")==ownerKey() || fieldValue(r,"@task")==ownerKey()){
                        key=fieldValue(r,"@resource")+"#"+QString::number(r.at.line);
                        break;
                    }
                }
            }
        }
        if(key.isEmpty())key=findResourceToken(message);
        if(key.isEmpty() && !section.isEmpty() && categoryTabs_){
            revealTemporaryTab(3);categoryTabs_->setCurrentIndex(3);
            reportFormLocateIssue(QStringLiteral("无法唯一定位空间规则：诊断缺少记录键，留在作业面与空间分组。"));
            return;
        }
        locate("spatial",treeName,key);
        return;
    }
    if(section=="DEPENDENCIES"){locate("dependencies","dependencyTree");return;}
    if(section=="MATERIAL_DEMANDS" || message.contains("材料需求")){
        auto match=QRegularExpression("M[0-9]+").match(message);
        const QString key=match.hasMatch()?match.captured(0):QString();
        locate("materials","materialDemandTree",key);
        return;
    }
    if(message.contains("效率") && (message.contains("工程量") || message.contains("产量") || message.contains("效率"))){locate("duration","taskEfficiency");return;}
    if(message.contains("产量") || message.contains("小时产量")){locate("duration","taskProductivity");return;}
    if(message.contains("单位")){locate("duration","taskUnit");return;}
    if(message.contains("工程量") && !message.contains("完成量")){locate("duration","taskQuantity");return;}
    if(message.contains("工种")){locate("basic","taskTrade");return;}
    if(message.contains("工序")){locate("basic","processTemplate");return;}
    if(message.contains("班组")){locate("basic","taskCrewPolicy");return;}
    if(message.contains("最早") || message.contains("日期约束")){locate("duration","earliestStart");return;}
    if(message.contains("噪音")){locate("duration","taskNoisy");return;}
    if(message.contains("工期")){locate("duration","durationValue");return;}
    if(message.contains("空间")){locate("spatial","conditionTree","");return;}
    if(message.contains("材料")){
        auto match=QRegularExpression("M[0-9]+").match(message);
        locate("materials","materialDemandTree",match.hasMatch()?match.captured(0):QString());
        return;
    }
    if(message.contains("名称") || section=="TASKS"){locate("basic","taskName");return;}
    // Fallback keeps the existing tab-level reveal for unmapped diagnostics.
    if(categoryTabs_)selectCategory("basic");
}
void TaskDialog::selectTreeLike(QTreeWidget *tree,const QString &key){
    if(!tree)return;
    if(!key.isEmpty()){
        int match=-1,count=0;
        for(int i=0;i<tree->topLevelItemCount();++i){
            auto *row=tree->topLevelItem(i);
            if(row->data(0,Qt::UserRole).toString()==key || row->text(0)==key || row->text(0).startsWith(key+" ")){
                match=i;++count;
            }
        }
        if(count==1 && match>=0){
            auto *row=tree->topLevelItem(match);
            tree->setCurrentItem(row);tree->scrollToItem(row);return;
        }
    }
    // Missing or ambiguous key stays at group level: never guess the first row.
    tree->clearSelection();
    tree->setCurrentItem(nullptr);
}
bool TaskDialog::confirmRequirementParameterRemoval(const QString &taskKey,const pf::text::Document &records){
    QStringList lines;
    for(int resourceId:resourceIds()){
        const auto key=resourceKeys_.value(resourceId);
        if(key.isEmpty())continue;
        const pf::text::Record *before=nullptr;
        for(const auto &r:records)
            if(r.at.section=="REQUIREMENTS" && r.at.entity==taskKey && fieldValue(r,"@resource")==key){before=&r;break;}
        if(!before)continue;
        const auto oldOccupancy=fieldValue(*before,"occupancy").isEmpty()?"full":fieldValue(*before,"occupancy");
        const auto oldMode=occupancyMode(oldOccupancy);
        const auto newMode=reqOccupancy_.value(resourceId,oldMode);
        QStringList removed;
        const auto oldPhase=fieldValue(*before,"phase_minutes");
        if(!oldPhase.isEmpty() && oldPhase.toInt()>0 &&
           !(newMode==pf::OccupancyMode::StartPhase || newMode==pf::OccupancyMode::FinishPhase))
            removed<<"phase_minutes="+oldPhase;
        const auto oldRelease=fieldValue(*before,"release");
        if(!oldRelease.isEmpty() && newMode!=pf::OccupancyMode::UntilReleaseEvent)
            removed<<"release="+oldRelease;
        if(removed.isEmpty())continue;
        QString detail=pf::ui::forms::displayValue(oldOccupancy)+" → "+pf::ui::forms::displayValue(token(newMode));
        lines<<QString("%1（%2）：%3；保存后移除 %4")
            .arg(resourceNames_.value(resourceId,key),key,detail,removed.join("、"));
    }
    if(lines.isEmpty())return true;
    QMessageBox box(QMessageBox::Question,"占用参数变更",
        QString("以下已有资源需求将改变占用方式并移除原有参数：\n%1\n\n确认保存？取消将保留原记录并返回表单。").arg(lines.join("\n")),
        QMessageBox::Yes|QMessageBox::Cancel,this);
    box.setObjectName("requirementImpact");
    box.setDefaultButton(QMessageBox::Cancel);
    return box.exec()==QMessageBox::Yes;
}
void TaskDialog::save(){commitEdits(true);}
void TaskDialog::applyOnly(){commitEdits(false);}
bool TaskDialog::commitEdits(bool closeAfter){
    if(requirementTable_){
        for(int row=0;row<requirementTable_->rowCount();++row){
            auto *mode=qobject_cast<QComboBox *>(requirementTable_->cellWidget(row,2));
            auto *demandEdit=qobject_cast<QLineEdit *>(requirementTable_->cellWidget(row,1));
            auto *release=qobject_cast<QComboBox *>(requirementTable_->cellWidget(row,4));
            auto *item=requirementTable_->item(row,0);
            const auto key=item?resourceKeys_.value(item->data(Qt::UserRole).toInt()):QString();
            if(demandEdit){
                const auto text=demandEdit->text().trimmed();
                bool ok=false;const double value=QLocale::c().toDouble(text,&ok);
                if(text.isEmpty() || !ok || !std::isfinite(value) || value<=0){
                    revealTemporaryTab(2);categoryTabs_->setCurrentIndex(2);
                    locateRequirementRow(key,1,"demand");
                    if(summaryTempNotice_){
                        summaryTempNotice_->setText(text.isEmpty()?QStringLiteral("请填写资源数量。"):QStringLiteral("资源数量须为大于 0 的数字。"));
                        summaryTempNotice_->setVisible(true);
                    }
                    return false;
                }
            }
            if(!mode || mode->currentData()!="until_release")continue;
            const QString releaseKey=release && release->currentIndex()>=0?release->currentData().toString():QString();
            if(validReleaseEvent(releaseKey))continue;
            revealTemporaryTab(2);categoryTabs_->setCurrentIndex(2);
            locateRequirementRow(key,4,"release");
            QString message=releaseKey.isEmpty()
                ?QStringLiteral("直到释放必须选择项目中的有效释放事件；当前没有可选事件时，请先创建事件或返回将占用方式改为其他选项。")
                :QStringLiteral("释放事件 %1 已失效：请重新选择有效事件，或返回将占用方式改为其他选项。").arg(releaseKey);
            if(summaryTempNotice_){summaryTempNotice_->setText(message);summaryTempNotice_->setVisible(true);}
            if(release)QToolTip::showText(release->mapToGlobal(release->rect().bottomLeft()),message,release);
            return false;
        }
    }
    const auto name=name_->text().trimmed();
    const auto minimum=(original_.id && original_.durationMinutes>0 && original_.durationMinutes<5?1:5);
    const bool event=type_->currentData()=="milestone";
    // A fixed-duration method conversion has already resolved and validated its
    // positive duration above. Validate that pending value here, without relaxing
    // the ordinary 5-minute form rule. Any manual duration edit clears
    // materialized_.duration and falls back to the normal rule.
    const bool convertedFixed=materialized_.duration.has_value() &&
        !pf::usesProduction(original_.production.mode);
    const bool invalidDuration=!event && duration_->isEnabled() &&
        (convertedFixed?*materialized_.duration<=0:duration_->value()*durationFactor_<minimum-1e-7);
    if(name.isEmpty() || invalidDuration){
        QMessageBox::warning(this,"任务无效",event?QString("请填写名称。"):QString("请填写名称，非事件任务至少为 %1 分钟。").arg(minimum));
        if(name.trimmed().isEmpty()){categoryTabs_->setCurrentIndex(0);name_->setFocus();}
        else {categoryTabs_->setCurrentIndex(1);duration_->setFocus();}
        return false;
    }
    const auto caps=TaskCapabilities::forType(pf::activityType(type_->currentData().toString()),summary_);
    const QString effectiveMode=mode_&&mode_->currentIndex()>=0?mode_->currentData().toString():modeSelection_;
    const bool modeSelectable=!effectiveMode.isEmpty() && mode_&&mode_->currentIndex()>=0;
    const bool calculated=modeSelectable && (effectiveMode=="quantity" || effectiveMode=="estimate");
    if(!caps.production() && !summary_ && (calculated || modeSelection_=="quantity" || modeSelection_=="estimate")){
        QMessageBox::warning(this,"类型不兼容","请返回施工或物流类型，先调整工程量驱动模式。");
        return false;
    }
    if(caps.production() && calculated){
        int minutes=0;QString message;
        if(!productionForecast(minutes,message)){
            productionApplyFailed_=true;
            QString field;QString specific;
            productionValidation(field,specific);
            if(specific.isEmpty())specific=message;
            if(summaryTempNotice_){summaryTempNotice_->setText(specific);summaryTempNotice_->setVisible(true);}
            focusProductionField(field);
            return false;
        }
    }
    productionApplyFailed_=false;
    if((convertingEstimate_ || original_.production.mode==pf::DurationMode::Estimate) && effectiveMode!="estimate"){
        if(original_.execution.status!=pf::ExecutionStatus::Unknown || actualStatus_->currentData()!="unknown" || event){
            mode_->setCurrentIndex(mode_->findData("estimate"));
            QMessageBox::warning(this,"保留估算","请先在施工实绩页核对已完量和剩余工期，并保留普通任务类型。");return false;
        }
        const auto next=task();
        const auto note=calculated?QString("综合产量将改为单班组产量。确认工种 %1，产量 %2 %3/小时？")
            .arg(next.trade,QString::number(next.production.unitsPerCrewHour),next.production.unit):
            QString("采用 %1 分钟，移除工程量、单位、产量和效率。当前无关联实绩。").arg(next.durationMinutes);
        if(QMessageBox::question(this,"转换估算",note,QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)!=QMessageBox::Yes){
            mode_->setCurrentIndex(mode_->findData("estimate"));return false;
        }
    }
    if(!event && original_.type==pf::ActivityType::Milestone && eventStatus_->currentData()!="derived"){
        QMessageBox::warning(this,"类型不兼容","请先返回事件类型，将事件状态调整为推导后再转换。");
        return false;
    }
    if(!caps.crew && original_.type!=pf::activityType(type_->currentData().toString()) &&
       (crewPolicy_->currentData().toString()=="independent" || crewOccupancy_->currentData().toString()=="full")){
        QMessageBox::warning(this,"类型不兼容","请先在原活动类型中调整班组占用设置。");
        return false;
    }
    if(event && original_.type!=pf::ActivityType::Milestone &&
       (effectiveMode=="physical" || !resourceIds().empty() || occupancy_->currentData().toString()=="close" || traffic_->value()!=1.0 || noisy_->isChecked())){
        QMessageBox::warning(this,"类型不兼容","请返回原类型，先解除资源、物理工期或施工限制。");
        return false;
    }
    if(actualStatus_ && type_->currentData()!="milestone"){
        refreshActualState();
        if(!actualValid_){
            selectCategory("actuals");
            const auto state=actualStatus_->currentData().toString();
            if((state=="in_progress"||state=="suspended"||state=="completed")&&!actualStartEnabled_->isChecked())
                actualStartEnabled_->setFocus(Qt::OtherFocusReason);
            else if(state=="completed"&&!actualFinishEnabled_->isChecked())
                actualFinishEnabled_->setFocus(Qt::OtherFocusReason);
            else if(state=="completed"||state=="suspended")
                (actualFinishEnabled_->isChecked()?actualFinish_:actualResume_)->setFocus(Qt::OtherFocusReason);
            else if(!actualRemaining_->isHidden())actualRemaining_->setFocus(Qt::OtherFocusReason);
            else if(!actualCompleted_->isHidden())actualCompleted_->setFocus(Qt::OtherFocusReason);
            else actualStatus_->setFocus(Qt::OtherFocusReason);
            return false;
        }
    }
    if(methods_->rowCount() && !original_.methods.isEmpty() && task().production.mode!=original_.production.mode){
        QMessageBox::warning(this,"施工方式","请先转为普通任务，再切换工期模式。");return false;
    }
    if(methods_->rowCount() && actualStartEnabled_->isChecked() && !actualMethod_->currentIndex()){
        selectCategory("actuals");
        QMessageBox::warning(this,"确认实绩","请选择实际施工方式，开工后将固定该方式。");
        actualMethod_->setFocus();return false;
    }
    if(!confirmRequirementParameterRemoval(ownerKey(),originalRows_))return false;
    if(!commit || !commit())return false;
    if(closeAfter)accept();
    else if(applyStatus_)applyStatus_->setText(QStringLiteral("已应用到内存工程（尚未保存到磁盘）"));
    return true;
}
void TaskDialog::adoptCommit(int assignedId){
    auto current=task();
    current.id=assignedId>0?assignedId:current.id;
    if(const auto input=options_.document?options_.document->snapshot():std::nullopt)
        for(const auto &saved:input->model.tasks)if(saved.id==current.id)current=saved;
    original_=current;
    methodsChanged_=false;options_.predictedMethod=0;
    {
        QSignalBlocker block(methods_);
        for(int i=0;i<methods_->rowCount();++i)methods_->item(i,6)->setText("未记录");
        for(auto *b:methodPanel_->findChildren<QPushButton *>())if(b->text()=="锁定本次方式")b->hide();
    }
    convertingEstimate_=false;
    if(current.production.mode!=pf::DurationMode::Estimate)manualDuration_=0;
    if(summary_){
        if(options_.document){
            options_.summary=options_.document->summaryInfo(current.id);
            findChild<QLabel *>("summaryDurations")->setText(QString("原工期参考 %1 分钟 · 末级工时合计 %2 分钟 · 重算跨度见排程结果")
                .arg(current.durationMinutes).arg(options_.summary.minutes));
            if(options_.summary.canDistribute)duration_->setValue(double(options_.summary.minutes)/durationFactor_);
        }
        distribute_->setChecked(false);syncCrew_->setChecked(false);
        syncResources_->setChecked(false);applyTrade_->setChecked(false);
    }
    updateProduction();
    policyChosen_=false;
    crewPolicySelection_=current.crewPolicy()==pf::Activity::CrewPolicy::Shared?"shared":
        current.crewPolicy()==pf::Activity::CrewPolicy::Independent?"independent":"none";
    rebuildCrewPolicyModel(crewPolicySelection_);
    provisionalOwner_=pf::text::activityId(current);
    if(options_.document)originalRows_=options_.document->records();
    pending_.clear();removedActualWork_.clear();reqDirty_.clear();
    const auto &exec=original_.execution;
    initialActualStatus_=exec.status;
    initialHasActualStart_=exec.actualStart.isValid();initialActualStart_=exec.actualStart;
    initialHasActualFinish_=exec.actualFinish.isValid();initialActualFinish_=exec.actualFinish;
    initialHasResume_=exec.resumeAt.isValid();initialResume_=exec.resumeAt;
    initialCompleted_=exec.completedQuantity?QString::number(*exec.completedQuantity,'g',17):QString();
    initialRemaining_=exec.remainingDurationMinutes?QString::number(*exec.remainingDurationMinutes):QString();
    initialCrew_=exec.actualCrewId?"C"+QString::number(*exec.actualCrewId):QString();
    for(auto &row:actualWorkRows_){
        row.before.reset();
        if(!options_.document)continue;
        const auto start=timestampText(row.start),finish=timestampText(row.finish);
        for(const auto &r:options_.document->records()){
            if(r.at.section!="ACTUAL_WORK" || fieldValue(r,"@id")!=ownerKey())continue;
            if(fieldValue(r,"start")==start && fieldValue(r,"finish")==finish)row.before=r;
        }
    }
    refreshDependencies();refreshMaterials();refreshSpaceRelated();refreshActualOccupancy();
    refreshSummaries();
    refreshTaskContext();
    if(options_.conditionSummaryProvider)
        setConditionSummary(options_.conditionSummaryProvider(current),
            options_.summaryItemsProvider?options_.summaryItemsProvider(current):QVector<SummaryNavigationItem>{});
    if(applyStatus_)applyStatus_->setText(QStringLiteral("已应用到内存工程（尚未保存到磁盘）"));
}

