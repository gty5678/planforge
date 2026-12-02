#include "relations_dialog.h"
#include "dialog_helpers.h"
#include <QLabel>
#include <QComboBox>
#include <QCompleter>
#include <QSet>
#include <QStringListModel>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTableWidget>
#include <QVBoxLayout>

namespace {
void enableTaskSearch(QComboBox *combo) {
    combo->setEditable(true);
    combo->setInsertPolicy(QComboBox::NoInsert);
    combo->lineEdit()->setPlaceholderText("输入任务或事件名称");
    combo->lineEdit()->setClearButtonEnabled(true);
    auto *completer=combo->completer();
    completer->setCaseSensitivity(Qt::CaseInsensitive);
    completer->setFilterMode(Qt::MatchContains);
    completer->setCompletionMode(QCompleter::PopupCompletion);
}

bool hasSelectedTask(const QComboBox *combo) {
    return combo->currentIndex() >= 0 && combo->currentText() == combo->itemText(combo->currentIndex());
}

int batchTaskId(const QComboBox *combo) {
    if (hasSelectedTask(combo)) return combo->currentData().toInt();
    const int index = combo->findText(combo->currentText().trimmed());
    return index >= 0 ? combo->itemData(index).toInt() : 0;
}

pf::Dependency relationRule(int predecessorId, const QComboBox *type,
                            const QDoubleSpinBox *lag, const QComboBox *unit, const QComboBox *category) {
    pf::Dependency rule;
    rule.predecessor = predecessorId;
    rule.type = pf::relationType(type->currentData().toString());
    rule.lagDays = lag->value();
    rule.calendar = pf::lagCalendar(unit->currentData().toString());
    rule.category = category->currentData().toString();
    return rule;
}
}

RelationsDialog::RelationsDialog(pf::Database &db,QWidget *parent):QDialog(parent),database_(db) {
    setWindowTitle("约束关系");resize(1180,520);setStyleSheet(pythonApplicationStyle());auto *layout=new QVBoxLayout(this);
    auto *explanation=new QLabel("任务和事件使用同一套时间约束；业务类别说明这条关系为什么存在。FS：前项完成后后项开始　SS：同时开始　FF：同时完成　SF：前项开始后后项完成。编辑时只选一行；删除时可用 Ctrl/Shift 多选。选中任意一条跨工序的逐段关系，可删除整组流水关系。");explanation->setWordWrap(true);layout->addWidget(explanation);
    auto *editor=new QHBoxLayout;predecessor_=new QComboBox;predecessor_->setObjectName("relationPredecessor");successor_=new QComboBox;successor_->setObjectName("relationSuccessor");type_=new QComboBox;type_->setObjectName("relationType");for(const auto *code:{"FS","SS","FF","SF"})type_->addItem(ui::relationLabel(code),code);
    enableTaskSearch(predecessor_);
    enableTaskSearch(successor_);
    lag_=new QDoubleSpinBox;lag_->setObjectName("relationLag");lag_->setRange(0,100000);lag_->setDecimals(3);unit_=new QComboBox;unit_->setObjectName("relationUnit");unit_->addItem("自然日","calendar_day");unit_->addItem("工作日","workday");category_=new QComboBox;category_->setObjectName("relationCategory");for(const auto &[label,code]:QVector<QPair<QString,QString>>{{"工艺","process"},{"材料","material"},{"图纸","drawing"},{"验收","inspection"},{"移交","handover"},{"手续/法规","legal"},{"物流","logistics"}})category_->addItem(label,code);
    editor->addWidget(new QLabel("类别"));editor->addWidget(category_);editor->addWidget(new QLabel("前置任务"));editor->addWidget(predecessor_,1);editor->addWidget(new QLabel("关系"));editor->addWidget(type_);editor->addWidget(new QLabel("间隔"));editor->addWidget(lag_);editor->addWidget(unit_);editor->addWidget(new QLabel("后续任务"));editor->addWidget(successor_,1);
    save_=new QPushButton("添加关系");save_->setObjectName("saveRelation");save_->setProperty("primary",true);editor->addWidget(save_);cancel_=new QPushButton("取消编辑");cancel_->setObjectName("cancelRelationEdit");editor->addWidget(cancel_);layout->addLayout(editor);
    auto *searchRow=new QHBoxLayout;searchRow->addWidget(new QLabel("搜索任务"));search_=new QLineEdit;search_->setObjectName("relationsSearch");search_->setPlaceholderText("输入任务名称，搜索其前置或后续关系");search_->setClearButtonEnabled(true);searchRow->addWidget(search_,1);auto *next=new QPushButton("定位下一条");next->setObjectName("nextRelationMatch");searchRow->addWidget(next);auto *clear=new QPushButton("显示全部");searchRow->addWidget(clear);searchResult_=new QLabel;searchResult_->setObjectName("relationsSearchResult");searchResult_->setStyleSheet("color:#607783;");searchRow->addWidget(searchResult_);layout->addLayout(searchRow);
    table_=new QTableWidget;table_->setObjectName("relationsTable");table_->setColumnCount(7);table_->setHorizontalHeaderLabels({"来源","业务类别","前置任务/事件","关系类型","间隔","单位","后续任务/事件"});table_->setSelectionBehavior(QAbstractItemView::SelectRows);table_->setSelectionMode(QAbstractItemView::ExtendedSelection);table_->setEditTriggers(QAbstractItemView::NoEditTriggers);table_->horizontalHeader()->setStretchLastSection(true);layout->addWidget(table_,1);
    auto *footer=new QHBoxLayout;auto add=[&](const QString &text,const QString &name,auto callback){auto *button=new QPushButton(text);button->setObjectName(name);footer->addWidget(button);connect(button,&QPushButton::clicked,this,callback);};add("批量添加后续任务","addSuccessors",[this]{addSuccessors();});add("编辑选中关系","editRelation",[this]{edit(true);});add("全选","selectAllRelations",[this]{table_->selectAll();});add("批量删除选中关系","deleteRelations",[this]{remove(false);});add("删除整组流水关系","deleteFlowRelations",[this]{remove(true);});footer->addStretch();auto *close=new QDialogButtonBox(QDialogButtonBox::Close);close->button(QDialogButtonBox::Close)->setText("关闭");footer->addWidget(close);layout->addLayout(footer);
    connect(close,&QDialogButtonBox::rejected,this,&QDialog::accept);connect(save_,&QPushButton::clicked,this,&RelationsDialog::saveEditor);connect(cancel_,&QPushButton::clicked,this,&RelationsDialog::resetEditor);connect(search_,&QLineEdit::textChanged,this,&RelationsDialog::filter);connect(search_,&QLineEdit::returnPressed,this,&RelationsDialog::nextMatch);connect(next,&QPushButton::clicked,this,&RelationsDialog::nextMatch);connect(clear,&QPushButton::clicked,search_,&QLineEdit::clear);connect(table_,&QTableWidget::cellDoubleClicked,this,[this]{edit(true);});reload();resetEditor();
}
void RelationsDialog::reload() {
    relations_=database_.dependencies();QMap<int,QString> names;for(const auto &t:database_.tasks())names[t.id]=t.name;
    int before=predecessor_->currentData().toInt(),after=successor_->currentData().toInt();predecessor_->clear();successor_->clear();QStringList taskNames;for(const auto &task:database_.leafTasks()){auto label=task.name;taskNames.append(label);predecessor_->addItem(label,task.id);successor_->addItem(label,task.id);}if(before)predecessor_->setCurrentIndex(predecessor_->findData(before));if(after)successor_->setCurrentIndex(successor_->findData(after));
    taskNames.removeDuplicates();taskNames.sort();auto *completer=search_->completer();if(!completer){completer=new QCompleter(new QStringListModel(search_),search_);completer->setCaseSensitivity(Qt::CaseInsensitive);completer->setFilterMode(Qt::MatchContains);completer->setCompletionMode(QCompleter::PopupCompletion);search_->setCompleter(completer);}qobject_cast<QStringListModel*>(completer->model())->setStringList(taskNames);
    table_->setRowCount(relations_.size());for(int i=0;i<relations_.size();++i){const auto &d=relations_[i];QString source=d.sourceType=="work_template"?QStringLiteral("模板步骤继承"):d.sourceType=="process_template"?QStringLiteral("模板衔接继承"):d.sourceType=="route_template"?QStringLiteral("路线生成"):d.sourceType=="workface_flow"?QStringLiteral("作业面流水"):QStringLiteral("手工");QStringList values{source,ui::categoryLabel(d.category),names[d.predecessor],ui::relationLabel(pf::token(d.type)),QString::number(d.lagDays),d.calendar==pf::LagCalendar::CalendarDay?QStringLiteral("自然日"):QStringLiteral("工作日"),names[d.successor]};for(int col=0;col<values.size();++col)table_->setItem(i,col,new QTableWidgetItem(values[col]));}table_->resizeColumnsToContents();filter();
}
void RelationsDialog::filter() {
    int matches=0;auto text=search_->text().trimmed();for(int row=0;row<table_->rowCount();++row){bool match=table_->item(row,2)->text().contains(text,Qt::CaseInsensitive) || table_->item(row,6)->text().contains(text,Qt::CaseInsensitive);table_->setRowHidden(row,!match);if(match)++matches;}searchResult_->setText((text.isEmpty()?QStringLiteral("共 %1 条关系"):QStringLiteral("找到 %1 条关系")).arg(matches));
}
void RelationsDialog::nextMatch(){int start=table_->currentRow();for(int n=1;n<=table_->rowCount();++n){int row=(start+n)%table_->rowCount();if(!table_->isRowHidden(row)){table_->selectRow(row);table_->scrollToItem(table_->item(row,0));break;}}}
void RelationsDialog::resetEditor(){editing_.reset();save_->setText("添加关系");cancel_->hide();predecessor_->setCurrentIndex(predecessor_->count()?0:-1);successor_->setCurrentIndex(successor_->count()>1?1:0);type_->setCurrentIndex(0);lag_->setValue(0);unit_->setCurrentIndex(0);category_->setCurrentIndex(0);}
void RelationsDialog::edit(bool existing){if(!existing){resetEditor();return;}auto selected=table_->selectionModel()->selectedRows();if(selected.size()!=1){QMessageBox::information(this,"只能编辑一条","编辑关系时请只选择一行。");return;}int row=selected.first().row();const auto &d=relations_[row];if(d.sourceType=="process_template" || d.sourceType=="work_template"){QMessageBox::information(this,"模板继承关系","请在对应作业模板或路线中修改继承规则。");return;}editing_=d.id;predecessor_->setCurrentIndex(predecessor_->findData(d.predecessor));successor_->setCurrentIndex(successor_->findData(d.successor));type_->setCurrentIndex(type_->findData(pf::token(d.type)));lag_->setValue(d.lagDays);unit_->setCurrentIndex(unit_->findData(pf::token(d.calendar)));category_->setCurrentIndex(category_->findData(d.category));save_->setText("保存修改");cancel_->show();}
void RelationsDialog::saveEditor(){try{
    if(!hasSelectedTask(predecessor_))
        throw std::invalid_argument("请从搜索结果或下拉列表中选择前置任务。");
    if(!hasSelectedTask(successor_))
        throw std::invalid_argument("请从搜索结果或下拉列表中选择后续任务。");
    auto d=relationRule(predecessor_->currentData().toInt(),type_,lag_,unit_,category_);
    d.successor=successor_->currentData().toInt();
    QMap<int,QVector<int>> outgoing;for(const auto &relation:database_.dependencies())if(!editing_ || relation.id!=*editing_)outgoing[relation.predecessor].append(relation.successor);
    QVector<int> pending{d.successor};QSet<int> visited;while(!pending.isEmpty()){int id=pending.takeLast();if(id==d.predecessor)throw std::invalid_argument("这条关系会形成循环，请调整前置任务或后续任务。");if(visited.contains(id))continue;visited.insert(id);pending+=outgoing.value(id);}
    if(editing_){d.id=*editing_;database_.updateDependency(d.id,d);}else database_.addDependency(d);changed_=true;reload();resetEditor();}catch(const std::exception &e){QMessageBox::warning(this,"关系无效",QString::fromUtf8(e.what()));}}

void RelationsDialog::addSuccessors() {
    using Status = pf::SuccessorDependencyStatus;
    QDialog dialog(this);
    dialog.setWindowTitle("批量添加后续任务");
    dialog.resize(640, 530);
    auto *layout = new QVBoxLayout(&dialog);
    auto *form = new QFormLayout;
    layout->addLayout(form);

    const auto tasks = database_.tasks();
    QHash<int, QVector<int>> children;
    QHash<int, QString> names;
    QHash<QString, int> nameCounts;
    for (const auto &task : tasks) {
        if (task.parentId) children[*task.parentId].append(task.id);
        names.insert(task.id, task.name);
        ++nameCounts[task.name];
    }
    for (const auto &task : tasks)
        if (nameCounts.value(task.name) > 1) names[task.id] += QStringLiteral(" [#%1]").arg(task.id);

    auto *before = new QComboBox;
    before->setObjectName("batchPredecessor");
    enableTaskSearch(before);
    auto *group = new QComboBox;
    group->setObjectName("batchSuccessorGroup");
    enableTaskSearch(group);
    group->lineEdit()->setPlaceholderText("输入汇总任务名称");
    for (const auto &task : tasks) {
        auto *combo = children.contains(task.id) ? group : before;
        combo->addItem(names.value(task.id), task.id);
    }
    before->setCurrentIndex(hasSelectedTask(predecessor_) ? before->findData(predecessor_->currentData()) : -1);
    group->setCurrentIndex(-1);
    form->addRow("前置任务或事件", before);
    form->addRow("后续汇总任务", group);

    const auto copyOptions = [](const QComboBox *source, const QString &name) {
        auto *combo = new QComboBox;
        combo->setObjectName(name);
        for (int i = 0; i < source->count(); ++i) combo->addItem(source->itemText(i), source->itemData(i));
        combo->setCurrentIndex(source->currentIndex());
        return combo;
    };
    auto *type = copyOptions(type_, "batchRelationType");
    auto *unit = copyOptions(unit_, "batchRelationUnit");
    auto *category = copyOptions(category_, "batchRelationCategory");
    auto *lag = new QDoubleSpinBox;
    lag->setObjectName("batchRelationLag");
    lag->setRange(lag_->minimum(), lag_->maximum());
    lag->setDecimals(lag_->decimals());
    lag->setValue(lag_->value());
    auto *timing = new QHBoxLayout;
    timing->addWidget(type);
    timing->addWidget(lag);
    timing->addWidget(unit);
    timing->addStretch();
    form->addRow("关系与间隔", timing);
    form->addRow("类别", category);

    auto *targets = new QListWidget;
    targets->setObjectName("batchSuccessorTasks");
    layout->addWidget(targets, 1);
    auto *selection = new QHBoxLayout;
    auto *selectAll = new QPushButton("全选");
    auto *selectNone = new QPushButton("取消全选");
    selection->addWidget(selectAll);
    selection->addWidget(selectNone);
    auto *preview = new QLabel;
    preview->setObjectName("batchRelationPreview");
    preview->setWordWrap(true);
    selection->addWidget(preview, 1);
    layout->addLayout(selection);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    auto *save = buttons->button(QDialogButtonBox::Save);
    save->setObjectName("saveBatchSuccessors");
    save->setText("保存新增关系");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    layout->addWidget(buttons);

    QVector<int> candidateIds;
    QVector<int> additions;
    QMap<int, Status> statuses;
    int groupId = 0;
    const auto updateCounts = [&] {
        additions.clear();
        int existing = 0, conflicts = 0;
        for (int i = 0; i < targets->count(); ++i) {
            if (targets->item(i)->checkState() != Qt::Checked) continue;
            const int id = candidateIds[i];
            switch (statuses.value(id, Status::InvalidTask)) {
            case Status::New: additions.append(id); break;
            case Status::Existing: ++existing; break;
            case Status::Conflict:
            case Status::Cycle:
            case Status::InvalidTask: ++conflicts; break;
            }
        }
        save->setEnabled(!additions.isEmpty());
        if (!batchTaskId(before) || !groupId) {
            preview->setText("请选择前置任务和后续汇总任务。");
            return;
        }
        preview->setText(QStringLiteral("新增 %1 条，已有 %2 条，冲突 %3 条。仅保存新增关系。")
            .arg(additions.size()).arg(existing).arg(conflicts));
    };
    const auto refreshPreview = [&] {
        statuses.clear();
        const int predecessorId = batchTaskId(before);
        if (predecessorId && !candidateIds.isEmpty()) {
            try {
                statuses = database_.previewSuccessorDependencies(relationRule(predecessorId,type,lag,unit,category), candidateIds);
            } catch (const std::exception &error) {
                updateCounts();
                preview->setText(QString::fromUtf8(error.what()));
                return;
            }
        }
        QSignalBlocker blocker(targets);
        for (int i = 0; i < targets->count(); ++i) {
            const int id = candidateIds[i];
            QString label = names.value(id);
            if (statuses.contains(id)) {
                switch (statuses.value(id)) {
                case Status::New: label += "（待新增）"; break;
                case Status::Existing: label += "（已有相同关系）"; break;
                case Status::Conflict: label += "（已有不同关系）"; break;
                case Status::Cycle: label += "（会形成循环）"; break;
                case Status::InvalidTask: label += "（任务已变更）"; break;
                }
            }
            targets->item(i)->setText(label);
        }
        updateCounts();
    };
    const auto loadTargets = [&] {
        const int selectedGroupId = batchTaskId(group);
        if (selectedGroupId == groupId) return;
        groupId = selectedGroupId;
        QSignalBlocker blocker(targets);
        targets->clear();
        candidateIds.clear();
        if (groupId) {
            QVector<int> pending{groupId};
            while (!pending.isEmpty()) {
                const int id = pending.takeLast();
                const auto descendants = children.value(id);
                if (!descendants.isEmpty()) {
                    for (auto it = descendants.crbegin(); it != descendants.crend(); ++it) pending.append(*it);
                    continue;
                }
                candidateIds.append(id);
                auto *item = new QListWidgetItem(names.value(id), targets);
                item->setCheckState(Qt::Checked);
            }
        }
        refreshPreview();
    };
    const auto setChecks = [&](Qt::CheckState status) {
        QSignalBlocker blocker(targets);
        for (int i = 0; i < targets->count(); ++i) targets->item(i)->setCheckState(status);
        updateCounts();
    };
    connect(group, &QComboBox::currentTextChanged, &dialog, loadTargets);
    connect(before, &QComboBox::currentTextChanged, &dialog, refreshPreview);
    for (auto *combo : {type,unit,category})
        connect(combo, &QComboBox::currentIndexChanged, &dialog, refreshPreview);
    connect(lag, &QDoubleSpinBox::valueChanged, &dialog, refreshPreview);
    connect(targets, &QListWidget::itemChanged, &dialog, updateCounts);
    connect(selectAll, &QPushButton::clicked, &dialog, [&]{setChecks(Qt::Checked);});
    connect(selectNone, &QPushButton::clicked, &dialog, [&]{setChecks(Qt::Unchecked);});
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, [&] {
        if (additions.isEmpty()) return;
        try {
            const int added = database_.addSuccessorDependencies(relationRule(batchTaskId(before),type,lag,unit,category), additions);
            changed_ = changed_ || added > 0;
            dialog.accept();
        } catch (const std::exception &error) {
            refreshPreview();
            QMessageBox::warning(&dialog, "无法批量添加", QString::fromUtf8(error.what()));
        }
    });
    refreshPreview();
    if (dialog.exec() == QDialog::Accepted) reload();
}

void RelationsDialog::remove(bool flow) {
    QVector<int> ids;
    try {
        auto selected=table_->selectionModel()->selectedRows();
        if(flow){
            if(selected.size()!=1){QMessageBox::information(this,"请选择一条流水关系","请在要删除的流水关系组中选择任意一行。");return;}
            const auto &relation=relations_[selected.first().row()];
            if(relation.sourceType=="process_template" || relation.sourceType=="work_template"){QMessageBox::information(this,"由作业模板库管理","模板继承关系不能作为手工流水关系删除。");return;}
            ids=database_.flowDependencyIds(relation.id);
        }else for(const auto &index:selected)ids.append(relations_[index.row()].id);
        if(ids.isEmpty())return;
        for(const auto &relation:relations_)if(ids.contains(relation.id) && (relation.sourceType=="process_template" || relation.sourceType=="work_template")){
            QMessageBox::information(this,"包含继承关系","选中内容包含模板继承关系。请到“作业模板库”修改或删除模板规则。");return;
        }
        if(QMessageBox::question(this,"删除关系",QStringLiteral("删除选中的 %1 条关系？").arg(ids.size()),QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
        database_.deleteDependencies(ids);changed_=true;if(editing_ && ids.contains(*editing_))resetEditor();reload();
    }catch(const std::exception &e){QMessageBox::warning(this,"无法删除",QString::fromUtf8(e.what()));}
}
