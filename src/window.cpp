#include "project_file.h"
#include "ui/pfl_dialog.h"
#include <QTemporaryDir>
#include "window.h"
#include "ui/task_tree.h"
#include "ui/task_dialog.h"
#include "ui/project_dialog.h"
#include "ui/resource_dialogs.h"
#include "ui/template_library.h"
#include "ui/path_network.h"
#include "planforge/resource_allocation.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include "charts/gantt_widget.h"
#include "charts/network_widget.h"
#include <QCheckBox>
#include <QFileDialog>
#include <QDir>
#include <QStandardPaths>
#include <QSlider>
#include <QTabWidget>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStatusBar>
#include <QTableWidget>
#include <QTimer>
#include <QToolBar>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>
#include <cmath>
#include <utility>

Window::~Window(){watcher_->waitForFinished();}
void Window::warn(const std::exception &error){QMessageBox::warning(this,"操作失败",QString::fromUtf8(error.what()));}
std::optional<int> Window::selectedId() const {auto selected=tree_->selectedItems();return selected.isEmpty()?std::nullopt:std::optional<int>(selected.first()->data(0,Qt::UserRole).toInt());}
void Window::updateActions(){bool working=busy();if(cancelSchedule_)cancelSchedule_->setEnabled(working);for(auto *a:allActions_)a->setEnabled(!working);for(auto *a:selectionActions_)a->setEnabled(!working && selectedId().has_value());tree_->setEnabled(!working);history_->setEnabled(!working);depth_->setEnabled(!working);}
void Window::recalculate(){if(busy()){recalculateAgain_=true;return;}cancelRequested_=false;statusBar()->showMessage("正在重新排程…");watcher_->setFuture(QtConcurrent::run([this]{CalculationOutcome outcome;try{outcome.saved=pf::SchedulingService(database_).recalculate(std::nullopt,&cancelRequested_);}catch(const std::exception &e){outcome.error=QString::fromUtf8(e.what());}catch(...){outcome.error="未知排程错误";}return outcome;}));updateActions();}
void Window::afterChange(std::optional<int> focus, bool recalculateAfterMove) {
    focusAfter_=focus;
    resultsDirty_=true;
    refresh();
    if(recalculateAfterMove || database_.projectSettings().autoRecalculate) recalculate();
    else statusBar()->showMessage("修改已保存；当前为手动排程，请点击右上角“重新排期”更新日期",6000);
}
void Window::selectTask(int id){for(QTreeWidgetItemIterator it(tree_);*it;++it)if((*it)->data(0,Qt::UserRole).toInt()==id){for(auto *p=(*it)->parent();p;p=p->parent())p->setExpanded(true);tree_->setCurrentItem(*it);(*it)->setSelected(true);tree_->scrollToItem(*it);break;}}
void Window::updateTaskSearch(bool jump) {
    const auto query = taskSearch_->text().trimmed();
    if (query.isEmpty()) {
        taskSearchResult_->clear();
        nextTaskMatch_->setEnabled(false);
        return;
    }

    const auto matches = tree_->findItems(query, Qt::MatchContains | Qt::MatchRecursive, TaskTree::Name);
    nextTaskMatch_->setEnabled(!matches.isEmpty());
    taskSearchResult_->setText(matches.isEmpty()
        ? QStringLiteral("未找到匹配任务")
        : QStringLiteral("找到 %1 项任务").arg(matches.size()));

    if (jump && !matches.isEmpty()) {
        const auto current = matches.indexOf(tree_->selectedItems().value(0));
        const auto *match = matches.at((current + 1) % matches.size());
        selectTask(match->data(TaskTree::Name, Qt::UserRole).toInt());
    }
}
void Window::refresh() {
    auto selected=focusAfter_?focusAfter_:selectedId();QSet<int> expanded;for(QTreeWidgetItemIterator it(tree_);*it;++it)if((*it)->childCount()>0 && (*it)->isExpanded())expanded.insert((*it)->data(0,Qt::UserRole).toInt());
    expanded.unite(expandAfter_);expandAfter_.clear();
    tasks_=database_.tasks();dependencies_=database_.dependencies();result_=database_.loadSchedule();
    QSet<int> parents;
    for(const auto &t:tasks_)if(t.parentId)parents.insert(*t.parentId);
    const bool outdated=result_.stale || result_.legacy;
    QMap<int,QString> crewNames;
    for(const auto &crew:database_.resources(pf::ResourceType::Crew))crewNames[crew.id]=crew.name;
    const auto settings=database_.projectSettings();
    ChartProject project{tasks_,dependencies_,result_,settings,database_.calendarExceptionMap(),{}};
    QStringList legend;
    for(const auto &trade:database_.trades()){project.tradeColors[trade.name]=trade.color;legend.append(QStringLiteral("<span style='color:%1;'>■</span> %2").arg(QColor(trade.color).name(),trade.name.toHtmlEscaped()));}
    ChartData prepared;
    prepared.setProject(project);
    const auto &byId=std::as_const(prepared.tasks);
    QSignalBlocker blocker(tree_);tree_->clear();
    QMap<int,QString> templateNames,stepNames;
    QSet<int> usedTemplates;for(const auto &task:tasks_)if(task.processTemplateId)usedTemplates.insert(*task.processTemplateId);
    for(const auto &entry:database_.processTemplates())if(usedTemplates.contains(entry.id)){templateNames[entry.id]=entry.name;for(const auto &step:database_.workTemplateSteps(entry.id))stepNames[step.id]=step.name;}
    QMap<int,QSet<QString>> descendantTrades;
    std::function<QSet<QString>(int)> collectTrades=[&](int id){if(descendantTrades.contains(id))return descendantTrades[id];QSet<QString> trades;for(int child:prepared.childIds(id))trades.unite(collectTrades(child));if(trades.isEmpty())trades.insert(byId[id].trade.trimmed().isEmpty()?QStringLiteral("杂工"):byId[id].trade);descendantTrades[id]=trades;return trades;};
    const QMap<pf::ActivityType,QString> types{{pf::ActivityType::Construction,"施工"},{pf::ActivityType::Logistics,"物流"},{pf::ActivityType::Waiting,"等待/养护"},{pf::ActivityType::Inspection,"验收"},{pf::ActivityType::Milestone,"事件"}};
    const QMap<pf::EventStatus,QString> eventLabels{{pf::EventStatus::Derived,"前序推导"},{pf::EventStatus::Pending,"待发生"},{pf::EventStatus::Planned,"预计发生"},{pf::EventStatus::Occurred,"已发生"}};
    std::function<void(int,QTreeWidgetItem*)> append=[&](int id,QTreeWidgetItem *parent){
        const auto &task=byId[id];const auto children=prepared.childIds(id);bool summary=parents.contains(id);auto *item=parent?new QTreeWidgetItem(parent):new QTreeWidgetItem(tree_);item->setData(0,Qt::UserRole,id);
        auto trades=collectTrades(id);QString trade=trades.size()==1?*trades.cbegin():QStringLiteral("混合工种");
        QString type=summary?QStringLiteral("汇总任务（%1项）").arg(children.size()):task.type==pf::ActivityType::Milestone?QStringLiteral("事件·")+eventLabels.value(task.eventStatus):types.value(task.type);
        QString source;auto templateName=task.processTemplateId?templateNames.value(*task.processTemplateId):QString();
        if(!templateName.isEmpty()){if(task.templateInstanceId && *task.templateInstanceId==id)source="模板实例 · "+templateName;else if(task.templateInstanceId && task.workTemplateStepId){source="继承步骤 · "+templateName;auto step=stepNames.value(*task.workTemplateStepId);if(!step.isEmpty())source+=" / "+step;}else source="所属工序 · "+templateName;}
        QString duration;int minutes=result_.remainingMinutes.value(id,task.durationMinutes);
        if(!summary && task.type!=pf::ActivityType::Milestone && (settings.statusDate.isValid() || task.execution.status!=pf::ExecutionStatus::Unknown)){
            const QStringList labels{"未知","未开始","在施","暂停","完工","取消"};
            type+=(outdated?" · 当前输入":" · 现场")+labels.value(int(task.execution.status));
        }
        if(summary && result_.dates.contains(id)){auto span=result_.dates[id];duration=QString::number(pf::WorkCalendar::naturalDaysBetween(span.start.date(),span.finish.date()))+" 自然日";}
        else if(task.type==pf::ActivityType::Milestone)duration="0（里程碑）";
        else if(result_.actuals.value(id).status==pf::ExecutionStatus::Completed)duration="实际完工";
        else if(!result_.remainingMinutes.contains(id) && task.production.mode==pf::DurationMode::QuantityDriven)duration="待估算";
        else if(!minutes)duration="待确认";
        else if(minutes<60)duration=QStringLiteral("%1分钟").arg(minutes);
        else if(minutes%60==0)duration=QStringLiteral("%1小时 / %2工日").arg(minutes/60.0,0,'g',6).arg(minutes/480.0,0,'g',6);
        else duration=QStringLiteral("%1小时%2分钟").arg(minutes/60).arg(minutes%60);
        QStringList spaces,resources;for(const auto &resource:task.resources){if(resource.type==pf::ResourceType::Access || resource.type==pf::ResourceType::Workface)spaces.append(resource.name);else if(resource.type==pf::ResourceType::Equipment || resource.type==pf::ResourceType::Inspector)resources.append(resource.name);}
        auto span=result_.dates.value(id);
        QString crew=QStringLiteral("—");
        if (!summary) {
            if (result_.crewAssignments.contains(id)){
                int assigned=result_.crewAssignments.value(id);
                crew=crewNames.value(assigned,QString("C%1").arg(assigned));
            }else if (task.independentCrew) crew=QStringLiteral("独立班组");
            else if (task.needsSharedCrew()) crew=QStringLiteral("待计算");
        }
        QStringList values{task.displayName(summary),type,source.isEmpty()?QStringLiteral("—"):source,task.noisy && !summary?QStringLiteral("有"):QStringLiteral("—"),trade,crew,duration,spaces.join("、"),resources.join("、"),task.earliestStart.toString("yyyy-MM-dd HH:mm"),span.start.toString("yyyy-MM-dd HH:mm"),span.finish.toString("yyyy-MM-dd HH:mm"),result_.reasons.value(id),task.notes};
        for(int col=0;col<values.size();++col){item->setText(col,values[col]);item->setToolTip(col,values[col]);}item->setToolTip(TaskTree::Name,task.notes);
        QStringList controls;
        for(const auto &c:result_.causes.value(id))if(c.binding){
            QString label=c.code;
            if(c.resourceId)label+=QString(" · 资源 %1").arg(c.resourceId);
            if(c.materialId)label+=QString(" · 材料 %1").arg(c.materialId);
            for(int other:c.blockers)label+=QString(" · 任务 %1").arg(other);
            controls.append(label);
        }
        if(!controls.isEmpty())item->setToolTip(TaskTree::Reason,QString("控制条件：%1").arg(controls.join("，")));
        if(summary){auto font=item->font(0);font.setBold(true);item->setFont(0,font);}for(int child:children)append(child,item);item->setExpanded(expanded.contains(id));
    };
    for(int id:prepared.childIds())append(id,nullptr);if(selected)selectTask(*selected);focusAfter_.reset();
    updateTaskSearch();
    const int minimumWidths[]={220,90,110,60,80,120,120,150,140,110,130,130,180,180};
    for(int column=0;column<TaskTree::ColumnCount;++column){tree_->resizeColumnToContents(column);tree_->setColumnWidth(column,std::max(minimumWidths[column],tree_->columnWidth(column)));}
    QSignalBlocker historyBlock(history_);history_->clear();auto current=database_.currentScheduleRunId();int index=-1;for(const auto &run:database_.scheduleRuns()){history_->addItem(run["name"].toString(),run["id"]);if(current && run["id"].toInt()==*current)index=history_->count()-1;}history_->setCurrentIndex(index);
    setWindowTitle(QFileInfo(database_.path()).fileName()+" — Planforge");const auto latest=result_.objectives.subsetFinish;
    QString color="#17324d",detail=latest.isValid()?latest.toString("yyyy-MM-dd HH:mm"):QStringLiteral("尚无排程结果");QStringList latestNames;
    for(const auto &task:tasks_)if(!parents.contains(task.id) && result_.dates.contains(task.id) && result_.dates[task.id].finish==latest)latestNames.append(task.displayName());
    QString tip=latest.isValid()?QStringLiteral("最晚完成任务：")+latestNames.join("、"):QStringLiteral("当前没有已计算完成时间的末级任务");
    deadline_->clear();deadline_->setToolTip(QString());
    if(!latest.isValid())color="#687985";
    else if(settings.requiredFinish.isValid() && result_.isComplete() && !outdated){
        auto days=settings.requiredFinish.daysTo(latest.date());color=days>0?"#b42318":"#18733c";
        auto status=days>0?QStringLiteral("延期 %1 天").arg(days):days<0?QStringLiteral("提前 %1 天").arg(-days):QStringLiteral("按期");detail+="　"+status;
        deadline_->setText(days==0?QStringLiteral("预计按期完成"):QStringLiteral("预计")+status);deadline_->setStyleSheet("color: "+color+"; font-weight: 700; padding: 0 10px;");
        deadline_->setToolTip(QStringLiteral("当前预计完成：%1；要求完工：%2").arg(latest.toString("yyyy-MM-dd HH:mm"),settings.requiredFinish.toString(Qt::ISODate)));tip+="\n"+deadline_->toolTip();
    }
    if(latest.isValid() && !result_.pendingTaskIds.isEmpty()){detail+=QStringLiteral("　%1 项待排").arg(result_.pendingTaskIds.size());color="#a15c00";tip+=QStringLiteral("\n另有 %1 个末级任务尚未排入计划").arg(result_.pendingTaskIds.size());}
    if(!result_.legacy && result_.search.selectedCandidate){
        const auto &v=result_.objectives;
        tip+=QString("\n策略 %1 · 已校验 %2 个候选 · 转场 %3%4")
            .arg(pf::token(result_.search.strategy)).arg(result_.verified).arg(v.switches).arg(v.locationProxy?"（含代理指标）":"");
        if(result_.search.finishCostMs && *result_.search.finishCostMs>0)
            tip+=QString("\n比本次最快完整方案晚 %1 小时").arg(*result_.search.finishCostMs/3600000.,0,'g',5);
    }
    finish_->setText((result_.pendingTaskIds.isEmpty()?"项目预计完成\n":"已排部分最晚完成\n")+detail);finish_->setToolTip(tip);finish_->setStyleSheet("background: "+color+"; color: white; border-radius: 7px; padding: 5px 14px; font-size: 15px; font-weight: 700;");
    if(resultsDirty_){finish_->setText("项目预计完成（待重排）\n"+detail);finish_->setStyleSheet("background: #D9822B; color: white; border-radius: 7px; padding: 5px 14px; font-size: 15px; font-weight: 700;");deadline_->setText("排程结果待更新");}
    if(outdated){
        finish_->setText((result_.legacy?"旧版结果（信息不完整）\n":"历史结果（输入已变化，待重排）\n")+detail);
        deadline_->setText("排程结果待更新");
    }
    tradeLegend_->setText(QStringLiteral("工种颜色：")+legend.join("　")+QStringLiteral("　深蓝色：混合工种汇总　<span style='color:#D32F2F;'>■</span> 关键路径（开启时）"));
    chart_->setPreparedData(prepared);network_->setPreparedData(prepared);singleNetwork_->setPreparedData(prepared);
    updateActions();statusBar()->showMessage(QStringLiteral("数据保存在：%1%2").arg(database_.path(),settings.autoRecalculate?QString():QStringLiteral(" · 手动重排模式")));
}
void Window::exportChart(bool network,bool single) {
    auto name=network?(single?QStringLiteral("计划_单代号时标网络图.png"):QStringLiteral("计划_双代号时标网络图.png")):QStringLiteral("计划_横道图.png");
    auto path=QFileDialog::getSaveFileName(this,"导出完整日期范围与全部可见行",QDir(QStandardPaths::writableLocation(QStandardPaths::DesktopLocation)).filePath(name),"PNG 图片 (*.png)");
    if(path.isEmpty())return;if(!path.endsWith(".png",Qt::CaseInsensitive))path+=".png";
    try{if(network)(single?singleNetwork_:network_)->exportFullImage(path);else chart_->exportFullImage(path);statusBar()->showMessage("已导出："+path,8000);}catch(const std::exception &error){warn(error);}
}
void Window::addTask(bool child) {
    auto selected=selectedId();pf::Activity task;
    if(selected){auto original=database_.task(*selected);if(original)task.parentId=child?selected:original->parentId;}
    if(child && !selected)return;
    if(task.parentId)for(const auto &d:database_.dependencies())if(d.predecessor==*task.parentId || d.successor==*task.parentId){QMessageBox::warning(this,"无法新增子任务","上级任务已参与关系，请先调整上级任务的直接关系。");return;}
    TaskDialog dialog(database_,task,this,true);if(dialog.exec()!=QDialog::Accepted)return;try{afterChange(database_.addTask(dialog.task(),dialog.resourceIds()));}catch(const std::exception &e){warn(e);}
}
void Window::editTask(){auto id=selectedId();if(!id)return;auto task=database_.task(*id);if(!task)return;TaskDialog dialog(database_,*task,this);if(dialog.exec()==QDialog::Accepted)try{auto edited=dialog.task();if(edited.parentId)for(const auto &d:database_.dependencies())if(d.predecessor==*edited.parentId || d.successor==*edited.parentId)throw std::invalid_argument("所选上级任务已参与关系，请先调整关系");database_.updateTask(*id,edited,dialog.resourceIds(),dialog.applyTradeToChildren(),dialog.editsSplitTotal()?pf::Database::DurationEdit::SplitTotal:dialog.isSummary()?pf::Database::DurationEdit::KeepSummary:pf::Database::DurationEdit::Existing);afterChange(*id);}catch(const std::exception &e){warn(e);}}
void Window::deleteTask(){auto id=selectedId();if(!id)return;if(QMessageBox::question(this,"删除任务","删除该任务及其全部下级任务？",QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;try{database_.deleteTask(*id);afterChange();}catch(const std::exception &e){warn(e);}}
void Window::splitTaskByWorkfaces() {
    const auto id=selectedId();
    if(!id) return;
    const auto task=database_.task(*id);
    if(!task) return;
    if(task->type==pf::ActivityType::Milestone) {
        QMessageBox::information(this,"按作业面拆分","请选择有工期的工序，事件不能拆分。");
        return;
    }
    QSet<int> existing;
    for(const auto &child:database_.directChildren(*id))
        for(const auto &resource:child.resources)
            if(resource.servesAsWorkface()) existing.insert(resource.id);
    auto workfaces=database_.spatialObjects();
    workfaces.erase(std::remove_if(workfaces.begin(),workfaces.end(),[](const pf::Resource &resource){
        return !resource.servesAsWorkface() || !resource.enabled;
    }),workfaces.end());
    if(workfaces.isEmpty()) {
        QMessageBox::information(this,"按作业面拆分","请在「现场空间」中先添加或启用作业面。");
        return;
    }
    if(std::all_of(workfaces.cbegin(),workfaces.cend(),[&](const pf::Resource &resource){return existing.contains(resource.id);})) {
        QMessageBox::information(this,"按作业面拆分","所有可选作业面都已有子任务。");
        return;
    }

    QDialog dialog(this);
    dialog.setWindowTitle("按作业面拆分 · "+task->name);
    dialog.resize(600,460);
    auto *layout=new QVBoxLayout(&dialog);
    auto *hint=new QLabel("勾选本工序覆盖的作业面，填写各区工期。已有子任务保留。");
    hint->setWordWrap(true);
    layout->addWidget(hint);

    const auto durationInput=[]{
        auto *input=new QDoubleSpinBox;
        input->setDecimals(3);
        input->setRange(0.084,999999);
        input->setSuffix(" 小时");
        input->setValue(8);
        return input;
    };
    auto *durationRow=new QHBoxLayout;
    auto *defaultHours=durationInput();
    defaultHours->setObjectName("workfaceDefaultHours");
    auto *fill=new QPushButton("应用到已选作业面");
    fill->setObjectName("applyWorkfaceHours");
    durationRow->addWidget(new QLabel("批量工期"));
    durationRow->addWidget(defaultHours);
    durationRow->addWidget(fill);
    durationRow->addStretch();
    layout->addLayout(durationRow);

    auto *table=new QTableWidget(workfaces.size(),2);
    table->setObjectName("workfaceSplitTable");
    table->setHorizontalHeaderLabels({"作业面","工期"});
    table->horizontalHeader()->setSectionResizeMode(0,QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    QVector<QDoubleSpinBox*> hours;
    for(qsizetype i=0;i<workfaces.size();++i) {
        const auto &face=workfaces[i];
        auto *item=new QTableWidgetItem(face.name);
        auto *input=durationInput();
        if(existing.contains(face.id)) {
            item->setFlags(Qt::ItemIsEnabled);
            table->setItem(i,1,new QTableWidgetItem("已有子任务"));
            delete input;
            hours.append(nullptr);
        } else {
            item->setFlags(Qt::ItemIsEnabled|Qt::ItemIsUserCheckable);
            item->setCheckState(Qt::Unchecked);
            table->setCellWidget(i,1,input);
            input->setEnabled(false);
            hours.append(input);
        }
        table->setItem(i,0,item);
    }
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->resizeRowsToContents();
    layout->addWidget(table);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    auto *apply=buttons->button(QDialogButtonBox::Ok);
    apply->setText("生成子任务");
    apply->setObjectName("saveWorkfaceSplit");
    apply->setEnabled(false);
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    layout->addWidget(buttons);
    connect(table,&QTableWidget::itemChanged,&dialog,[&]{
        bool any=false;
        for(qsizetype i=0;i<hours.size();++i) {
            if(!hours[i]) continue;
            const bool checked=table->item(i,0)->checkState()==Qt::Checked;
            hours[i]->setEnabled(checked);
            any|=checked;
        }
        apply->setEnabled(any);
    });
    connect(fill,&QPushButton::clicked,&dialog,[&]{
        for(auto *input:hours) if(input && input->isEnabled()) input->setValue(defaultHours->value());
    });
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        QVector<pf::WorkfaceSplit> splits;
        for(qsizetype i=0;i<hours.size();++i)
            if(hours[i] && hours[i]->isEnabled())
                splits.append({workfaces[i].id,int(std::lround(hours[i]->value()*60))});
        try {
            database_.splitTaskByWorkfaces(*id,splits);
            dialog.accept();
        } catch(const std::exception &error) {
            warn(error);
        }
    });
    if(dialog.exec()==QDialog::Accepted) {
        expandAfter_.insert(*id);
        afterChange(*id);
    }
}
void Window::createFromTemplate() {
    const auto templates=database_.processTemplates();
    if(templates.isEmpty()) {
        QMessageBox::information(this,"没有可用工序","请先在工序库中建立工序。");
        return;
    }
    QStringList choices;
    for(const auto &entry:templates) choices.append(entry.name);
    bool ok=false;
    const auto choice=QInputDialog::getItem(this,"从工序创建任务","选择工序",choices,0,false,&ok);
    if(!ok) return;
    const auto &operation=templates[choices.indexOf(choice)];
    const auto selected=selectedId();
    try {
        const auto task=selected?database_.task(*selected):std::nullopt;
        if(const auto id=createOperationTask(database_,operation,task?task->parentId:std::nullopt,this))
            afterChange(*id);
    } catch(const std::exception &e) {
        warn(e);
    }
}
void Window::showConstraints() {
    QDialog dialog(this);dialog.setObjectName("constraintOverview");dialog.setWindowTitle("排程约束总览");dialog.resize(1050,560);auto *layout=new QVBoxLayout(&dialog);auto *description=new QLabel("这里统一显示时间关系、事件状态、班组能力、作业面和设备容量。时间关系在“约束关系”中维护，其余约束在任务/事件或作业面与资源中维护。");description->setWordWrap(true);layout->addWidget(description);
    auto *search=new QLineEdit;search->setObjectName("constraintSearch");search->setPlaceholderText("输入任务、事件、班组、作业面、路径或规则内容");search->setClearButtonEnabled(true);auto *kind=new QComboBox;kind->setObjectName("constraintKind");kind->addItem("全部约束类型",QString());const QMap<QString,QString> kinds{{"temporal","时间"},{"calendar","工作日历"},{"state","事件/状态"},{"resource","能力/资源"},{"spatial","空间"}};for(const auto *code:{"temporal","state","resource","spatial","calendar"})kind->addItem(kinds.value(code),code);auto *count=new QLabel;count->setObjectName("constraintCount");auto *clear=new QPushButton("清除查询");auto *searchRow=new QHBoxLayout;searchRow->addWidget(new QLabel("查询"));searchRow->addWidget(search,1);searchRow->addWidget(kind);searchRow->addWidget(clear);searchRow->addWidget(count);layout->addLayout(searchRow);
    auto *table=new QTableWidget;table->setObjectName("constraintTable");table->setColumnCount(5);table->setHorizontalHeaderLabels({"约束大类","业务类别","约束对象","规则","当前状态"});table->setEditTriggers(QAbstractItemView::NoEditTriggers);table->setSelectionBehavior(QAbstractItemView::SelectRows);table->horizontalHeader()->setStretchLastSection(true);auto rows=database_.constraintOverview();table->setRowCount(rows.size());
    const QMap<QString,QString> categories{{"process","工序衔接"},{"material","材料"},{"drawing","图纸"},{"inspection","验收"},{"handover","移交"},{"legal","手续/法规"},{"logistics","物流"},{"date","日期"},{"noise","噪音限制"},{"event","事件"},{"crew","班组能力"},{"equipment","设备"},{"inspector","检查人员"},{"workface","作业面"},{"access","通行区域"},{"dynamic_path","路径启停"},{"crew_calendar","班组日历"}};
    for(int i=0;i<rows.size();++i){QStringList values{kinds.value(rows[i].kind,rows[i].kind),categories.value(rows[i].category,rows[i].category),rows[i].subject,rows[i].rule,rows[i].status};for(int col=0;col<values.size();++col)table->setItem(i,col,new QTableWidgetItem(values[col]));table->item(i,0)->setData(Qt::UserRole,rows[i].kind);}table->resizeColumnsToContents();layout->addWidget(table,1);
    auto filter=[&]{int visible=0;auto query=search->text().trimmed();auto selected=kind->currentData().toString();for(int row=0;row<table->rowCount();++row){bool match=false;for(int col=0;col<table->columnCount();++col)match|=table->item(row,col)->text().contains(query,Qt::CaseInsensitive);bool show=match && (selected.isEmpty() || table->item(row,0)->data(Qt::UserRole)==selected);table->setRowHidden(row,!show);visible+=show;}count->setText(QStringLiteral("找到 %1 条").arg(visible));};connect(search,&QLineEdit::textChanged,&dialog,filter);connect(kind,&QComboBox::currentIndexChanged,&dialog,filter);connect(clear,&QPushButton::clicked,&dialog,[&]{search->clear();kind->setCurrentIndex(0);});auto *buttons=new QDialogButtonBox(QDialogButtonBox::Close);buttons->button(QDialogButtonBox::Close)->setText("关闭");connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);layout->addWidget(buttons);filter();dialog.exec();
}

void Window::openProject(const QString &path) {
    if(busy()) throw std::runtime_error("请等待排程完成后切换工程");
    pf::validateProjectFile(path);
    pf::Database next(path);
    database_=std::move(next);
    recalculateAgain_=false;focusAfter_.reset();expandAfter_.clear();
    tree_->clear();refreshProjectViews();
    if (resultsDirty_ && database_.projectSettings().autoRecalculate) recalculate();
}
void Window::saveProjectAs(const QString &path) {
    if(busy()) throw std::runtime_error("请等待排程完成后保存工程副本");
    const bool dirty=resultsDirty_;
    pf::saveProjectFile(database_,path);
    openProject(path);
    resultsDirty_=dirty;refresh();
}
void Window::newProject(const QString &path) {
    if(busy()) throw std::runtime_error("请等待排程完成后新建工程");
    if(QFileInfo::exists(path)) throw std::runtime_error("新工程请使用新的文件名，已有工程可通过打开或另存为操作");
    QTemporaryDir temporary;
    if(!temporary.isValid()) throw std::runtime_error("无法创建临时工程");
    pf::Database empty(temporary.filePath("new.db"));
    pf::saveProjectFile(empty,path);openProject(path);
}
void Window::importPflDialog(QString path){
    if(busy())return;
    try{
        if(path.isEmpty())path=pf::ui::choosePfl(this,QFileInfo(database_.path()).absolutePath());
        const auto project=pf::ui::importPfl(this,path);
        if(project.isEmpty())return;
        openProject(project);
        statusBar()->showMessage("PFL 已导入独立工程，请点击“重新排期”计算日期。",10000);
    }catch(const std::exception &error){warn(error);}
}
void Window::exportPflDialog(){
    if(busy())return;
    try{
        const auto file=pf::ui::exportPfl(this,database_.path());
        if(!file.isEmpty())statusBar()->showMessage("已导出求解快照（不含模板库和排程历史）  "+file,10000);
    }catch(const std::exception &error){warn(error);}
}
void Window::projectFileDialog(int mode) {
    const QString filter=mode==1?"Planforge 工程 (*.planforge *.pfl *.pf);;PFL 工程描述 (*.pfl *.pf *.txt);;旧版数据库 (*.db);;所有文件 (*)"
                                :"Planforge 工程 (*.planforge);;旧版数据库 (*.db);;所有文件 (*)";
    auto path=mode==1?QFileDialog::getOpenFileName(this,"打开工程",QFileInfo(database_.path()).absolutePath(),filter)
        :QFileDialog::getSaveFileName(this,mode==0?"新建工程":"工程另存为",QFileInfo(database_.path()).absolutePath()+"/新工程.planforge",filter);
    if(path.isEmpty()) return;
    if(mode==1 && pf::ui::isPflFile(path)){importPflDialog(path);return;}
    if(mode!=1 && pf::ui::isPflFile(path)){QMessageBox::warning(this,"工程文件","请使用“导出 .PFL…”保存文本文件。");return;}
    if(mode!=1 && QFileInfo(path).suffix().isEmpty()) path+=".planforge";
    try{if(mode==0)newProject(path);else if(mode==1)openProject(path);else saveProjectAs(path);}
    catch(const std::exception &error){warn(error);}
}
