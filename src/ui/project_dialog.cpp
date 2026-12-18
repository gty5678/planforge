#include "project_dialog.h"
#include "appearance.h"
#include <QLabel>
#include <QCheckBox>
#include <QComboBox>
#include <QDateEdit>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include "form_layout.h"
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>
#include <stdexcept>

ProjectDialog::ProjectDialog(pf::ProjectSettings p,QWidget *parent):QDialog(parent),original_(p) {
    setWindowTitle("项目设置");setMinimumWidth(650);setStyleSheet(pythonApplicationStyle());auto *tabs=new QTabWidget;
    auto page=[&](const QString &title){auto *widget=new QWidget;auto *form=new QFormLayout(widget);configurePlanforgeForm(*form);tabs->addTab(widget,title);return form;};
    auto *basic=page("基本控制");name_=new QLineEdit(p.planName);name_->setObjectName("planName");basic->addRow("计划名称",name_);
    auto date=[](QDate value){auto *edit=new QDateEdit(value.isValid()?value:QDate::currentDate());edit->setCalendarPopup(true);edit->setDisplayFormat("yyyy-MM-dd");return edit;};
    start_=date(p.projectStart);start_->setObjectName("projectStart");basic->addRow("无约束任务起始日期",start_);
    finish_=date(p.requiredFinish.isValid()?p.requiredFinish:p.projectStart.addMonths(6));finishEnabled_=new QCheckBox("设置要求完工日期");finishEnabled_->setChecked(p.requiredFinish.isValid());finish_->setEnabled(finishEnabled_->isChecked());connect(finishEnabled_,&QCheckBox::toggled,finish_,&QDateEdit::setEnabled);basic->addRow(finishEnabled_,finish_);
    status_=date(p.statusDate.isValid()?p.statusDate:p.projectStart);statusEnabled_=new QCheckBox("启用排程基准日期");statusEnabled_->setChecked(p.statusDate.isValid());status_->setEnabled(statusEnabled_->isChecked());connect(statusEnabled_,&QCheckBox::toggled,status_,&QDateEdit::setEnabled);basic->addRow(statusEnabled_,status_);
    auto hint=[](const QString &text){auto *label=new QLabel(text);label->setWordWrap(true);label->setStyleSheet("color: #687985;");return label;};
    basic->addRow(QString(),hint("以当日首班开始为界；未知实绩按未开工预测，在施仅排剩余工作。"));
    auto *work=page("工作时间与加班");sessions_=new QLineEdit(p.workSessions);sessions_->setObjectName("workSessions");work->addRow("每日工作时段",sessions_);
    auto check=[&](const QString &field,const QString &label,bool value){auto *c=new QCheckBox(label);c->setChecked(value);work->addRow(field,c);return c;};
    weekend_=check("双休日","允许双休日加班施工",p.weekendWorking);lunch_=check("午休加班","允许午休时段连续施工",p.overtimeLunch);night_=check("夜间加班","允许夜间加班至 22:00",p.overtimeNight);holiday_=check("节假日","允许节假日加班施工",p.overtimeHoliday);
    hours_=new QDoubleSpinBox;hours_->setRange(.5,24);hours_->setDecimals(1);hours_->setValue(p.crewMaxDailyHours);hours_->setSuffix(" 小时");work->addRow("班组每天最多工作",hours_);
    consecutive_=new QSpinBox;consecutive_->setObjectName("crewMaxConsecutiveDays");consecutive_->setRange(1,31);consecutive_->setSuffix(" 天");consecutive_->setValue(p.crewMaxConsecutiveDays>0?p.crewMaxConsecutiveDays:6);limitConsecutive_=new QCheckBox("限制连续工作天数");limitConsecutive_->setObjectName("limitConsecutiveDays");limitConsecutive_->setChecked(p.crewMaxConsecutiveDays>0);consecutive_->setEnabled(limitConsecutive_->isChecked());connect(limitConsecutive_,&QCheckBox::toggled,consecutive_,&QSpinBox::setEnabled);work->addRow(limitConsecutive_,consecutive_);
    noise_=check("噪音施工","无视噪音施工限制",p.ignoreNoiseRestrictions);work->addRow(QString(),hint("默认情况下，有噪音任务会强制按施工日历执行。开启无视噪音限制后，按照任务自身的时间类型排程。"));
    auto *strategy=page("排程策略");goal_=new QComboBox;goal_->addItem("尽量保持原计划（推荐）","stable");goal_->addItem("尽量提前完成项目","earliest");goal_->addItem("尽量减少班组切换","continuity");goal_->setCurrentIndex(goal_->findData(pf::token(p.optimizationGoal)));strategy->addRow("排程优化目标",goal_);
    leveling_=new QComboBox;leveling_->addItem("冲突时自动顺延（推荐）","delay");leveling_->addItem("超负荷诊断（不发布）","allow_overload");leveling_->setCurrentIndex(leveling_->findData(pf::token(p.resourceLevelingMode)));strategy->addRow("自动资源平衡",leveling_);
    updateMode_=new QComboBox;updateMode_->setObjectName("scheduleUpdateMode");updateMode_->addItem("设置保存后自动重新排期（推荐）",true);updateMode_->addItem("手动点击“重新排期”按钮",false);updateMode_->setCurrentIndex(p.autoRecalculate?0:1);strategy->addRow("设置修改后",updateMode_);
    strategy->addRow(QString(),hint("仅分析可增配资源需求，不放宽作业面和路径容量；诊断结果不发布。"));
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);buttons->button(QDialogButtonBox::Save)->setText("保存设置");buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);connect(buttons,&QDialogButtonBox::accepted,this,[this]{try{auto p=settings();p.calendar();if(p.requiredFinish.isValid() && p.requiredFinish<p.projectStart)throw std::invalid_argument("要求完工日期不能早于项目起始日期");if(p.statusDate.isValid() && p.statusDate<p.projectStart)throw std::invalid_argument("排程基准日期不能早于项目起始日期");accept();}catch(const std::exception &e){QMessageBox::warning(this,"设置无效",QString::fromUtf8(e.what()));}});
    auto *layout=new QVBoxLayout(this);layout->addWidget(tabs);layout->addWidget(buttons);
}
pf::ProjectSettings ProjectDialog::settings() const {
    auto p=original_;p.planName=name_->text().trimmed();p.projectStart=start_->date();p.requiredFinish=finishEnabled_->isChecked()?finish_->date():QDate();p.statusDate=statusEnabled_->isChecked()?status_->date():QDate();p.workSessions=sessions_->text();p.weekendWorking=weekend_->isChecked();p.overtimeLunch=lunch_->isChecked();p.overtimeNight=night_->isChecked();p.overtimeHoliday=holiday_->isChecked();p.ignoreNoiseRestrictions=noise_->isChecked();p.crewMaxDailyHours=hours_->value();p.crewMaxConsecutiveDays=limitConsecutive_->isChecked()?consecutive_->value():0;p.optimizationGoal=pf::optimizationGoal(goal_->currentData().toString());p.resourceLevelingMode=pf::resourceLevelingMode(leveling_->currentData().toString());p.autoRecalculate=updateMode_->currentData().toBool();return p;
}
