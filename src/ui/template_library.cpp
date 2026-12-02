#include "template_library.h"
#include "dialog_helpers.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardPaths>
#include <QSplitter>
#include <QTabWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace {
QString publicLibraryPath() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)+"/public-process-library.db";
}
QComboBox *trades(const pf::Database &db,const QString &selected) {
    auto *combo=new QComboBox;
    for(const auto &t:db.trades())combo->addItem(t.name,t.name);
    if(combo->findData(selected)<0)combo->addItem(selected,selected);
    combo->setCurrentIndex(combo->findData(selected));return combo;
}
QString typeLabel(pf::ActivityType type) {
    switch(type){case pf::ActivityType::Construction:return "施工";case pf::ActivityType::Logistics:return "搬运 / 物流";case pf::ActivityType::Inspection:return "审批 / 验收";case pf::ActivityType::Waiting:return "等待 / 养护";case pf::ActivityType::Milestone:return "事件";}return {};
}
}
TemplateLibraryDialog::TemplateLibraryDialog(pf::Database &db,QWidget *parent,std::optional<int> scope,bool publicLibrary):QDialog(parent),database_(db),scope_(scope),publicLibrary_(publicLibrary) {
    setObjectName("templateLibrary");setWindowTitle(publicLibrary_?"公共工艺库":"项目工艺库");resize(1100,720);setStyleSheet(pythonApplicationStyle());
    auto *layout=new QVBoxLayout(this);auto *description=new QLabel("项目工艺库随工程保存；公共工艺库由本机各项目共用。复制工艺会包含步骤和步骤关系，之后两份可独立修改。模板衔接在各库内单独维护。");description->setWordWrap(true);layout->addWidget(description);
    auto *libraries=new QHBoxLayout;
    libraries->addWidget(new QLabel(publicLibrary_?"当前：公共工艺库（本机共用）":"当前：项目工艺库"));
    if(!publicLibrary_) {
        ui::button(libraries,"管理公共工艺库","managePublicLibrary",this,[this]{try{pf::Database shared(publicLibraryPath());TemplateLibraryDialog dialog(shared,this,std::nullopt,true);dialog.exec();}catch(const std::exception &e){ui::warn(this,e);}});
        ui::button(libraries,"从公共库复制","importPublicTemplate",this,[this]{importPublicTemplate();});
        ui::button(libraries,"存入公共库","exportPublicTemplate",this,[this]{exportPublicTemplate();});
    }
    libraries->addStretch();layout->addLayout(libraries);
    auto *inheritance=new QLabel("继承关系：作业模板  →  模板步骤与规则  →  现场任务实例");inheritance->setStyleSheet("font-weight: 600; color: #24527A; padding: 4px 0;");layout->addWidget(inheritance);
    auto *selection=new QHBoxLayout;selection->addWidget(new QLabel("当前模板"));selector_=new QComboBox;selector_->setObjectName("templateSelector");selection->addWidget(selector_,1);selection->addStretch();layout->addLayout(selection);
    tabs_=new QTabWidget;tabs_->setObjectName("templateTabs");layout->addWidget(tabs_,1);
    auto page=[&](const QString &title,QTableWidget *table){auto *page=new QWidget;auto *body=new QVBoxLayout(page);auto *buttons=new QHBoxLayout;body->addLayout(buttons);body->addWidget(table,1);tabs_->addTab(page,title);return buttons;};
    templates_=ui::table({"模板名称","默认工种","说明"},"templatesTable");auto *templateButtons=page("作业模板",templates_);
    ui::button(templateButtons,"新增模板","addTemplate",this,[this]{editTemplate(false);});ui::button(templateButtons,"修改模板","editTemplate",this,[this]{editTemplate(true);});ui::button(templateButtons,"删除模板","deleteTemplate",this,[this]{removeTemplate();});if(!publicLibrary_)ui::button(templateButtons,"生成作业实例","instantiateTemplate",this,[this]{instantiate();});templateButtons->addStretch();
    steps_=ui::table({"步骤","类型","角色","默认工种","时长","时间类型","说明"},"templateSteps");auto *stepButtons=page("模板步骤",steps_);ui::button(stepButtons,"新增步骤","addTemplateStep",this,[this]{editStep(false);});ui::button(stepButtons,"修改步骤","editTemplateStep",this,[this]{editStep(true);});ui::button(stepButtons,"删除步骤","deleteTemplateStep",this,[this]{removeStep();});stepButtons->addStretch();
    stepRules_=ui::table({"业务类别","前置步骤","关系","间隔","单位","后续步骤"},"templateStepRules");auto *stepRuleButtons=page("步骤关系",stepRules_);ui::button(stepRuleButtons,"新增步骤关系","addStepRule",this,[this]{addRule(true);});ui::button(stepRuleButtons,"删除步骤关系","deleteStepRule",this,[this]{removeRule(true);});stepRuleButtons->addStretch();
    instances_=ui::table({"现场任务实例","继承步骤","计算开始","计算完成","来源说明"},"templateInstances");page("现场任务实例",instances_)->addStretch();
    rules_=ui::table({"业务类别","前置模板","关系","间隔","单位","后续模板"},"templateRules");auto *ruleButtons=page("模板衔接",rules_);ui::button(ruleButtons,"新增模板衔接","addTemplateRule",this,[this]{addRule(false);});ui::button(ruleButtons,"删除模板衔接","deleteTemplateRule",this,[this]{removeRule(false);});ruleButtons->addStretch();
    auto *createdInfo=new QLabel;createdInfo->setObjectName("instanceCreated");createdInfo->hide();layout->addWidget(createdInfo);auto *close=new QDialogButtonBox(QDialogButtonBox::Close);close->button(QDialogButtonBox::Close)->setText("关闭");connect(close,&QDialogButtonBox::rejected,this,&QDialog::reject);layout->addWidget(close);
    connect(selector_,&QComboBox::currentIndexChanged,this,[this]{QSignalBlocker blocker(templates_);ui::select(templates_,selector_->currentData().toInt());reloadSteps();});
    connect(templates_,&QTableWidget::currentCellChanged,this,[this]{QSignalBlocker blocker(selector_);selector_->setCurrentIndex(selector_->findData(ui::selected(templates_).value_or(0)));reloadSteps();});
    connect(templates_,&QTableWidget::cellDoubleClicked,this,[this]{editTemplate(true);});connect(steps_,&QTableWidget::cellDoubleClicked,this,[this]{editStep(true);});reload();
}

void TemplateLibraryDialog::reload(std::optional<int> selected) {
    if(!selected)selected=ui::selected(templates_);auto templates=database_.processTemplates();QMap<int,QString> names;if(selected && std::none_of(templates.cbegin(),templates.cend(),[&](const auto &entry){return entry.id==*selected;}))selected.reset();if(!selected && !templates.isEmpty())selected=templates.first().id;
    {QSignalBlocker blocker(selector_);selector_->clear();for(const auto &entry:templates)selector_->addItem(entry.name,entry.id);if(selected)selector_->setCurrentIndex(std::max(0,selector_->findData(*selected)));}
    {QSignalBlocker blocker(templates_);templates_->setRowCount(templates.size());for(int i=0;i<templates.size();++i){const auto &t=templates[i];ui::row(templates_,i,t.id,{t.name,t.defaultTrade,t.notes});names[t.id]=t.name;}if(selected)ui::select(templates_,*selected);if(templates_->currentRow()<0 && !templates.isEmpty())templates_->selectRow(0);}
    auto rules=database_.processTemplateDependencies();rules_->setRowCount(rules.size());for(int i=0;i<rules.size();++i){const auto &r=rules[i];ui::row(rules_,i,r.id,{ui::categoryLabel(r.category),names[r.predecessor],pf::token(r.type),QString::number(r.lagDays),r.calendar==pf::LagCalendar::Workday?QStringLiteral("工作日"):QStringLiteral("自然日"),names[r.successor]});}reloadSteps();
}
void TemplateLibraryDialog::reloadSteps() {
    auto id=ui::selected(templates_);steps_->setRowCount(0);stepRules_->setRowCount(0);instances_->setRowCount(0);
    auto quoted=selector_->currentText().isEmpty()?QStringLiteral("当前模板"):QStringLiteral("“%1”").arg(selector_->currentText());tabs_->setTabText(1,quoted+"的步骤");tabs_->setTabText(2,quoted+"的步骤关系");tabs_->setTabText(3,quoted+"的现场实例");if(!id)return;
    const QMap<pf::StepRole,QString> roles{{pf::StepRole::Prerequisite,"前置条件"},{pf::StepRole::Execution,"执行"},{pf::StepRole::Postcondition,"后置条件"},{pf::StepRole::Output,"输出"}};
    auto allTasks=database_.tasks();QMap<int,int> inherited;
    for(const auto &task:allTasks)if(task.templateInstanceId && task.workTemplateStepId)++inherited[*task.templateInstanceId];
    int stepCount=database_.workTemplateSteps(*id).size();
    for(const auto &task:allTasks)if(task.processTemplateId==id && task.templateInstanceId==task.id){int row=instances_->rowCount();instances_->insertRow(row);ui::row(instances_,row,task.id,{task.name,QStringLiteral("%1/%2 项").arg(inherited[task.id]).arg(stepCount),task.previousDates?task.previousDates->start.toString("yyyy-MM-dd HH:mm"):QStringLiteral("—"),task.previousDates?task.previousDates->finish.toString("yyyy-MM-dd HH:mm"):QStringLiteral("—"),QStringLiteral("继承自作业模板“%1”").arg(selector_->currentText())});}
    auto steps=database_.workTemplateSteps(*id);QMap<int,QString> names;steps_->setRowCount(steps.size());
    for(int i=0;i<steps.size();++i){const auto &s=steps[i];names[s.id]=s.name;ui::row(steps_,i,s.id,{s.name,typeLabel(s.type),roles.value(s.role),s.defaultTrade,s.type==pf::ActivityType::Milestone?QStringLiteral("0（事件）"):QStringLiteral("%1小时").arg(s.durationMinutes/60.0),s.calendar==pf::CalendarType::Working?QStringLiteral("工作日历"):QStringLiteral("自然连续"),s.notes});}
    auto rules=database_.workTemplateStepDependencies(*id);stepRules_->setRowCount(rules.size());for(int i=0;i<rules.size();++i){const auto &r=rules[i];ui::row(stepRules_,i,r.id,{ui::categoryLabel(r.category),names[r.predecessor],pf::token(r.type),QString::number(r.lagDays),r.calendar==pf::LagCalendar::Workday?QStringLiteral("工作日"):QStringLiteral("自然日"),names[r.successor]});}
}
void TemplateLibraryDialog::editTemplate(bool existing) {
    auto id=ui::selected(templates_);if(existing && !id)return;pf::ProcessTemplate original;
    if(existing)for(const auto &t:database_.processTemplates())if(t.id==*id)original=t;
    ui::Form dialog(existing?"编辑作业模板":"新增作业模板",this);auto *name=new QLineEdit(original.name);name->setObjectName("templateName");auto *trade=trades(database_,original.defaultTrade);auto *notes=new QPlainTextEdit(original.notes);notes->setMaximumHeight(90);
    dialog.form->addRow("模板名称",name);dialog.form->addRow("默认工种",trade);dialog.form->addRow("说明",notes);int selected=original.id;
    dialog.save([&]{auto value=original;value.name=name->text();value.defaultTrade=trade->currentData().toString();value.notes=notes->toPlainText();if(existing)database_.updateProcessTemplate(*id,value);else selected=database_.addProcessTemplate(value);changed_=true;});
    if(dialog.exec()==QDialog::Accepted)reload(selected);
}
void TemplateLibraryDialog::editStep(bool existing) {
    auto templateId=ui::selected(templates_),id=ui::selected(steps_);if(!templateId || (existing && !id))return;pf::WorkTemplateStep original;original.templateId=*templateId;
    if(existing)for(const auto &s:database_.workTemplateSteps(*templateId))if(s.id==*id)original=s;
    ui::Form dialog(existing?"编辑模板步骤":"新增模板步骤",this);dialog.setMinimumWidth(540);auto *name=new QLineEdit(original.name);name->setObjectName("stepName");auto *type=new QComboBox;type->setObjectName("stepType");for(auto value:{pf::ActivityType::Construction,pf::ActivityType::Logistics,pf::ActivityType::Inspection,pf::ActivityType::Waiting,pf::ActivityType::Milestone})type->addItem(QMap<pf::ActivityType,QString>{{pf::ActivityType::Construction,"施工活动"},{pf::ActivityType::Logistics,"搬运/物流"},{pf::ActivityType::Inspection,"审批/验收"},{pf::ActivityType::Waiting,"等待/养护"},{pf::ActivityType::Milestone,"事件/条件达成"}}.value(value),pf::token(value));type->setCurrentIndex(type->findData(pf::token(original.type)));
    auto *role=new QComboBox;for(const auto &[label,code]:QVector<QPair<QString,QString>>{{"前置条件","prerequisite"},{"执行步骤","execution"},{"后置步骤","postcondition"},{"输出事件","output"}})role->addItem(label,code);role->setCurrentIndex(role->findData(pf::token(original.role)));
    auto *trade=trades(database_,original.defaultTrade);auto *hours=new QDoubleSpinBox;hours->setObjectName("stepHours");hours->setRange(0,99999);hours->setDecimals(6);hours->setSingleStep(5.0/60);hours->setSuffix(" 小时");hours->setValue(original.durationMinutes/60.0);auto *calendar=new QComboBox;calendar->addItem("工作日历","working");calendar->addItem("自然连续","elapsed");calendar->setCurrentIndex(calendar->findData(pf::token(original.calendar)));auto *noisy=new QCheckBox("该步骤有噪音");noisy->setChecked(original.noisy);
    auto *status=new QComboBox;status->setObjectName("stepEventStatus");status->addItem("由前序推导","derived");status->addItem("待现场确认（阻断后续）","pending");status->setCurrentIndex(status->findData(pf::token(original.eventStatus)));auto *notes=new QPlainTextEdit(original.notes);notes->setMaximumHeight(80);
    dialog.form->addRow("步骤名称",name);dialog.form->addRow("步骤类型",type);dialog.form->addRow("步骤角色",role);dialog.form->addRow("默认工种",trade);dialog.form->addRow("时长",hours);dialog.form->addRow("时间类型",calendar);dialog.form->addRow(QString(),noisy);dialog.form->addRow("事件默认状态",status);dialog.form->addRow("步骤说明",notes);
    auto sync=[&]{bool event=type->currentData()=="milestone";if(event)hours->setValue(0);else if(hours->value()<=0)hours->setValue(1);hours->setEnabled(!event);trade->setEnabled(!event);noisy->setEnabled(!event);status->setEnabled(event);};connect(type,&QComboBox::currentIndexChanged,&dialog,sync);sync();
    dialog.save([&]{auto value=original;value.name=name->text();value.type=pf::activityType(type->currentData().toString());value.role=pf::stepRole(role->currentData().toString());value.defaultTrade=trade->currentData().toString();value.durationMinutes=value.type==pf::ActivityType::Milestone?0:qRound(hours->value()*60);value.calendar=pf::calendarType(calendar->currentData().toString());value.noisy=noisy->isChecked();value.eventStatus=pf::eventStatus(status->currentData().toString());value.notes=notes->toPlainText();if(existing)database_.updateWorkTemplateStep(*id,value);else database_.addWorkTemplateStep(value);changed_=true;});
    if(dialog.exec()==QDialog::Accepted)reloadSteps();
}
void TemplateLibraryDialog::addRule(bool stepRule) {
    auto templateId=ui::selected(templates_);if(stepRule && !templateId)return;ui::Form dialog(stepRule?"新增步骤关系":"新增模板衔接",this);auto *a=new QComboBox,*b=new QComboBox;a->setObjectName("rulePredecessor");b->setObjectName("ruleSuccessor");
    if(stepRule)for(const auto &s:database_.workTemplateSteps(*templateId)){a->addItem(s.name,s.id);b->addItem(s.name,s.id);}else for(const auto &t:database_.processTemplates()){a->addItem(t.name,t.id);b->addItem(t.name,t.id);}if(b->count()>1)b->setCurrentIndex(1);
    auto *type=new QComboBox;for(const auto *code:{"FS","SS","FF","SF"})type->addItem(code,code);auto *lag=new QDoubleSpinBox;lag->setRange(0,100000);lag->setDecimals(3);auto *unit=new QComboBox;unit->addItem("自然日","calendar_day");unit->addItem("工作日","workday");auto *category=new QComboBox;for(const auto &[label,code]:QVector<QPair<QString,QString>>{{"工艺","process"},{"材料","material"},{"图纸","drawing"},{"验收","inspection"},{"移交","handover"},{"手续 / 法规","legal"},{"物流","logistics"}})category->addItem(label,code);
    dialog.form->addRow("前序",a);dialog.form->addRow("后续",b);dialog.form->addRow("关系类型",type);dialog.form->addRow("间隔",lag);dialog.form->addRow("单位",unit);dialog.form->addRow("业务类别",category);
    dialog.save([&]{pf::Dependency d{a->currentData().toInt(),b->currentData().toInt(),pf::relationType(type->currentData().toString()),lag->value(),pf::lagCalendar(unit->currentData().toString()),category->currentData().toString()};if(stepRule)database_.addWorkTemplateStepDependency(*templateId,d);else database_.addProcessTemplateDependency(d);changed_=true;});if(dialog.exec()==QDialog::Accepted)reload();
}
void TemplateLibraryDialog::removeTemplate(){auto id=ui::selected(templates_);if(!id || QMessageBox::question(this,"删除模板","删除模板和继承规则，保留已经生成的业务任务？",QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;try{database_.deleteProcessTemplate(*id);changed_=true;reload();}catch(const std::exception &e){ui::warn(this,e);}}
void TemplateLibraryDialog::removeStep(){auto id=ui::selected(steps_);if(!id || QMessageBox::question(this,"删除步骤","删除模板步骤和继承关系，保留已生成的任务？",QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;try{database_.deleteWorkTemplateStep(*id);changed_=true;reloadSteps();}catch(const std::exception &e){ui::warn(this,e);}}
void TemplateLibraryDialog::removeRule(bool stepRule){auto id=ui::selected(stepRule?stepRules_:rules_);if(!id || QMessageBox::question(this,"删除规则","删除选中的模板规则？",QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;try{if(stepRule)database_.deleteWorkTemplateStepDependency(*id);else database_.deleteProcessTemplateDependency(*id);changed_=true;reload();}catch(const std::exception &e){ui::warn(this,e);}}
void TemplateLibraryDialog::instantiate(){auto id=ui::selected(templates_);if(!id)return;bool ok=false;auto name=QInputDialog::getText(this,"生成作业实例","实例名称",QLineEdit::Normal,templates_->item(templates_->currentRow(),0)->text(),&ok);if(!ok)return;try{created_=database_.createWorkTemplateInstance(*id,name,scope_);changed_=true;findChild<QLabel*>("instanceCreated")->setText(QStringLiteral("已生成“%1”；关闭窗口后更新排程。").arg(name));findChild<QLabel*>("instanceCreated")->show();reloadSteps();}catch(const std::exception &e){ui::warn(this,e);}}

void TemplateLibraryDialog::importPublicTemplate() {
    try {
        pf::Database shared(publicLibraryPath());auto entries=shared.processTemplates();
        if(entries.isEmpty()){QMessageBox::information(this,"公共工艺库","公共工艺库还没有工艺，可先管理公共库或将项目工艺存入公共库。");return;}
        QStringList labels;for(const auto &t:entries)labels.append(QStringLiteral("%1 · %2").arg(t.id).arg(t.name));
        bool ok=false;auto selected=QInputDialog::getItem(this,"从公共库复制","选择工艺（含步骤和步骤关系）",labels,0,false,&ok);if(!ok)return;
        int id=database_.copyProcessTemplateFrom(shared,entries[labels.indexOf(selected)].id);changed_=true;reload(id);
    }catch(const std::exception &e){ui::warn(this,e);}
}
void TemplateLibraryDialog::exportPublicTemplate() {
    auto id=ui::selected(templates_);if(!id)return;
    try{pf::Database shared(publicLibraryPath());shared.copyProcessTemplateFrom(database_,*id);QMessageBox::information(this,"存入公共库","已复制到公共工艺库，包含步骤和步骤关系。可供其他项目使用。");}catch(const std::exception &e){ui::warn(this,e);}
}
