#include "template_library.h"
#include "dialog_helpers.h"
#include "task_dialog.h"
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QSignalBlocker>
#include <QStandardPaths>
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
}
TemplateLibraryDialog::TemplateLibraryDialog(pf::Database &db,QWidget *parent,std::optional<int> scope,bool publicLibrary):QDialog(parent),database_(db),scope_(scope),publicLibrary_(publicLibrary) {
    setObjectName("templateLibrary");setWindowTitle(publicLibrary_?"公共工序库":"项目工序库");resize(1100,720);setStyleSheet(pythonApplicationStyle());
    auto *layout=new QVBoxLayout(this);auto *description=new QLabel("工序可直接生成现场任务。工序之间按完成后开始（FS）衔接，可设置交接间隔。");description->setWordWrap(true);layout->addWidget(description);
    auto *libraries=new QHBoxLayout;
    libraries->addWidget(new QLabel(publicLibrary_?"公共工序库由本机共用":"项目工序库随工程保存"));
    if(!publicLibrary_) {
        ui::button(libraries,"管理公共工序库","managePublicLibrary",this,[this]{try{pf::Database shared(publicLibraryPath());TemplateLibraryDialog dialog(shared,this,std::nullopt,true);dialog.exec();}catch(const std::exception &e){ui::warn(this,e);}});
        ui::button(libraries,"从公共库复制","importPublicTemplate",this,[this]{importPublicTemplate();});
        ui::button(libraries,"存入公共库","exportPublicTemplate",this,[this]{exportPublicTemplate();});
    }
    libraries->addStretch();layout->addLayout(libraries);
    auto *inheritance=new QLabel("同一上级任务下，有作业面绑定的工序按共同作业面衔接。");inheritance->setStyleSheet("font-weight: 600; color: #24527A; padding: 4px 0;");layout->addWidget(inheritance);
    auto *selection=new QHBoxLayout;selection->addWidget(new QLabel("当前工序"));selector_=new QComboBox;selector_->setObjectName("templateSelector");selection->addWidget(selector_,1);selection->addStretch();layout->addLayout(selection);
    tabs_=new QTabWidget;tabs_->setObjectName("templateTabs");layout->addWidget(tabs_,1);
    auto page=[&](const QString &title,QTableWidget *table){auto *page=new QWidget;auto *body=new QVBoxLayout(page);auto *buttons=new QHBoxLayout;body->addLayout(buttons);body->addWidget(table,1);tabs_->addTab(page,title);return buttons;};
    templates_=ui::table({"工序名称","默认工种","说明"},"templatesTable");auto *templateButtons=page("工序",templates_);
    ui::button(templateButtons,"新增工序","addTemplate",this,[this]{editTemplate(false);});ui::button(templateButtons,"修改工序","editTemplate",this,[this]{editTemplate(true);});ui::button(templateButtons,"删除工序","deleteTemplate",this,[this]{removeTemplate();});if(!publicLibrary_)ui::button(templateButtons,"创建现场任务","instantiateTemplate",this,[this]{instantiate();});templateButtons->addStretch();
    instances_=ui::table({"现场任务实例","计算开始","计算完成","来源说明"},"templateInstances");
    rules_=ui::table({"业务类别","前道工序","间隔","单位","后道工序"},"templateRules");auto *ruleButtons=page("工序衔接",rules_);ui::button(ruleButtons,"新增工序衔接","addTemplateRule",this,[this]{addRule();});ui::button(ruleButtons,"删除工序衔接","deleteTemplateRule",this,[this]{removeRule();});ruleButtons->addStretch();
    page("现场任务实例",instances_)->addStretch();
    auto *createdInfo=new QLabel;createdInfo->setObjectName("instanceCreated");createdInfo->hide();layout->addWidget(createdInfo);auto *close=new QDialogButtonBox(QDialogButtonBox::Close);close->button(QDialogButtonBox::Close)->setText("关闭");connect(close,&QDialogButtonBox::rejected,this,&QDialog::reject);layout->addWidget(close);
    connect(selector_,&QComboBox::currentIndexChanged,this,[this]{QSignalBlocker blocker(templates_);ui::select(templates_,selector_->currentData().toInt());reloadInstances();});
    connect(templates_,&QTableWidget::currentCellChanged,this,[this]{QSignalBlocker blocker(selector_);selector_->setCurrentIndex(selector_->findData(ui::selected(templates_).value_or(0)));reloadInstances();});
    connect(templates_,&QTableWidget::cellDoubleClicked,this,[this]{editTemplate(true);});reload();
}

void TemplateLibraryDialog::reload(std::optional<int> selected) {
    if(!selected)selected=ui::selected(templates_);auto templates=database_.processTemplates();QMap<int,QString> names;if(selected && std::none_of(templates.cbegin(),templates.cend(),[&](const auto &entry){return entry.id==*selected;}))selected.reset();if(!selected && !templates.isEmpty())selected=templates.first().id;
    {QSignalBlocker blocker(selector_);selector_->clear();for(const auto &entry:templates)selector_->addItem(entry.name,entry.id);if(selected)selector_->setCurrentIndex(std::max(0,selector_->findData(*selected)));}
    {QSignalBlocker blocker(templates_);templates_->setRowCount(templates.size());for(int i=0;i<templates.size();++i){const auto &t=templates[i];ui::row(templates_,i,t.id,{t.name,t.defaultTrade,t.notes});names[t.id]=t.name;}if(selected)ui::select(templates_,*selected);if(templates_->currentRow()<0 && !templates.isEmpty())templates_->selectRow(0);}
    auto rules=database_.processTemplateDependencies();rules_->setRowCount(rules.size());for(int i=0;i<rules.size();++i){const auto &r=rules[i];ui::row(rules_,i,r.id,{ui::categoryLabel(r.category),names[r.predecessor],QString::number(r.lagDays),r.calendar==pf::LagCalendar::Workday?QStringLiteral("工作日"):QStringLiteral("自然日"),names[r.successor]});}reloadInstances();
}
void TemplateLibraryDialog::reloadInstances() {
    const auto id=ui::selected(templates_);
    instances_->setRowCount(0);
    const auto title=id?QStringLiteral("“%1”的现场实例").arg(selector_->currentText()):QStringLiteral("现场任务实例");
    tabs_->setTabText(tabs_->count()-1,title);
    if(!id) return;
    for(const auto &task:database_.tasks()) {
        if(task.processTemplateId!=id || (task.templateInstanceId && task.templateInstanceId!=task.id)) continue;
        int row=instances_->rowCount();
        instances_->insertRow(row);
        ui::row(instances_,row,task.id,{task.name,
            task.previousDates?task.previousDates->start.toString("yyyy-MM-dd HH:mm"):QStringLiteral("—"),
            task.previousDates?task.previousDates->finish.toString("yyyy-MM-dd HH:mm"):QStringLiteral("—"),
            selector_->currentText()});
    }
}
void TemplateLibraryDialog::editTemplate(bool existing) {
    auto id=ui::selected(templates_);if(existing && !id)return;pf::ProcessTemplate original;
    if(existing)for(const auto &t:database_.processTemplates())if(t.id==*id)original=t;
    ui::Form dialog(existing?"编辑工序":"新增工序",this);auto *name=new QLineEdit(original.name);name->setObjectName("templateName");auto *trade=trades(database_,original.defaultTrade);auto *notes=new QPlainTextEdit(original.notes);notes->setMaximumHeight(90);
    dialog.form->addRow("工序名称",name);dialog.form->addRow("默认工种",trade);dialog.form->addRow("说明",notes);int selected=original.id;
    dialog.save([&]{auto value=original;value.name=name->text();value.defaultTrade=trade->currentData().toString();value.notes=notes->toPlainText();if(existing)database_.updateProcessTemplate(*id,value);else selected=database_.addProcessTemplate(value);changed_=true;});
    if(dialog.exec()==QDialog::Accepted)reload(selected);
}
void TemplateLibraryDialog::addRule() {
    ui::Form dialog("新增工序衔接",this);
    auto *a=new QComboBox,*b=new QComboBox;
    a->setObjectName("rulePredecessor");
    b->setObjectName("ruleSuccessor");
    for(const auto &entry:database_.processTemplates()) {
        a->addItem(entry.name,entry.id);
        b->addItem(entry.name,entry.id);
    }
    if(b->count()>1) b->setCurrentIndex(1);
    auto *lag=new QDoubleSpinBox;lag->setRange(0,100000);lag->setDecimals(3);auto *unit=new QComboBox;unit->addItem("自然日","calendar_day");unit->addItem("工作日","workday");auto *category=new QComboBox;for(const auto &[label,code]:QVector<QPair<QString,QString>>{{"工序衔接","process"},{"材料","material"},{"图纸","drawing"},{"验收","inspection"},{"移交","handover"},{"手续 / 法规","legal"},{"物流","logistics"}})category->addItem(label,code);
    dialog.form->addRow("前序",a);dialog.form->addRow("后续",b);dialog.form->addRow("间隔",lag);dialog.form->addRow("单位",unit);dialog.form->addRow("业务类别",category);
    dialog.save([&]{pf::Dependency d{a->currentData().toInt(),b->currentData().toInt(),lag->value(),pf::lagCalendar(unit->currentData().toString()),category->currentData().toString()};database_.addProcessTemplateDependency(d);changed_=true;});if(dialog.exec()==QDialog::Accepted)reload();
}
void TemplateLibraryDialog::removeTemplate(){auto id=ui::selected(templates_);if(!id || QMessageBox::question(this,"删除工序","删除工序和继承规则，保留已经生成的业务任务？",QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;try{database_.deleteProcessTemplate(*id);changed_=true;reload();}catch(const std::exception &e){ui::warn(this,e);}}
void TemplateLibraryDialog::removeRule() {
    const auto id=ui::selected(rules_);
    if(!id || QMessageBox::question(this,"删除工序衔接","删除选中的工序衔接规则？",QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes) return;
    try {
        database_.deleteProcessTemplateDependency(*id);
        changed_=true;
        reload();
    } catch(const std::exception &e) {
        ui::warn(this,e);
    }
}
void TemplateLibraryDialog::instantiate() {
    const auto id=ui::selected(templates_);
    if(!id) return;
    const auto operations=database_.processTemplates();
    const auto operation=std::find_if(operations.cbegin(),operations.cend(),[&](const auto &entry){return entry.id==*id;});
    if(operation==operations.cend()) return;
    try {
        const auto task=createOperationTask(database_,*operation,scope_,this);
        if(!task) return;
        created_=task;
        const auto saved=database_.task(*task);
        const auto name=saved?saved->name:operation->name;
        changed_=true;
        auto *info=findChild<QLabel*>("instanceCreated");
        info->setText(QStringLiteral("已创建“%1”").arg(name));
        info->show();
        reloadInstances();
    } catch(const std::exception &e) {
        ui::warn(this,e);
    }
}

void TemplateLibraryDialog::importPublicTemplate() {
    try {
        pf::Database shared(publicLibraryPath());auto entries=shared.processTemplates();
        if(entries.isEmpty()){QMessageBox::information(this,"公共工序库","公共工序库还没有工序，可先管理公共库或将项目工序存入公共库。");return;}
        QStringList labels;for(const auto &t:entries)labels.append(QStringLiteral("%1 · %2").arg(t.id).arg(t.name));
        bool ok=false;auto selected=QInputDialog::getItem(this,"从公共库复制","选择工序",labels,0,false,&ok);if(!ok)return;
        int id=database_.copyProcessTemplateFrom(shared,entries[labels.indexOf(selected)].id);changed_=true;reload(id);
    }catch(const std::exception &e){ui::warn(this,e);}
}
void TemplateLibraryDialog::exportPublicTemplate() {
    auto id=ui::selected(templates_);if(!id)return;
    try{pf::Database shared(publicLibraryPath());shared.copyProcessTemplateFrom(database_,*id);QMessageBox::information(this,"存入公共库","已复制到公共工序库，可供其他项目使用。");}catch(const std::exception &e){ui::warn(this,e);}
}
