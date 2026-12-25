#include "pfl_window_p.h"
#include "pfl_display.h"
#include "pfl_analysis.h"
#include "pfl_form_p.h"
#include "task_dialog.h"
#include "pfl_tools.h"
#include <cstdio>
#include <QScopeGuard>
#include <QElapsedTimer>
#include <QCryptographicHash>
#include <QFileDialog>
#include <QScrollBar>
#include <QApplication>
#include <QInputDialog>
#include <QMessageBox>
#include <QMenuBar>
#include <QStatusBar>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QPushButton>
#include <QRegularExpression>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QSettings>
#include <QJsonArray>

namespace pf::ui {
QString PflWindow::preferenceKey() const {
    return "projects/"+QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(),QCryptographicHash::Sha256).toHex())+"/";
}
void PflWindow::applyDepth(){
    if(depth->value()==0)rows->expandAll();
    else if(depth->value()==1)rows->collapseAll();
    else rows->expandToDepth(depth->value()-2);
    if(!path.isEmpty())QSettings().setValue(preferenceKey()+"depth",depth->value());
}
void PflWindow::registerActionGate(QAction *action,Features anyOf,bool hideWhenBlocked,bool autoEnable){
    if(!action)return;
    ActionGate gate;
    gate.anyOf=anyOf;
    gate.hide=hideWhenBlocked;
    gate.autoEnable=autoEnable;
    actionGates.insert(action,gate);
}
void PflWindow::setActionBusiness(QAction *action,std::function<bool()> business){
    auto it=actionGates.find(action);
    if(it==actionGates.end()){
        // Ungated actions (core capabilities) can still carry a business condition.
        ActionGate gate;
        gate.anyOf=Feature::None;
        gate.hide=false;
        gate.autoEnable=true;
        it=actionGates.insert(action,gate);
    }
    it->business=std::move(business);
}
void PflWindow::registerDerivedMenu(QMenu *menu){
    if(menu && !derivedMenus.contains(menu))derivedMenus<<menu;
}
bool PflWindow::actionFeatureAllowed(QAction *action) const{
    const auto it=actionGates.constFind(action);
    if(it==actionGates.cend())return true;
    if(it->anyOf==Feature::None)return true;
    return (editingDepth.features() & it->anyOf)!=Feature::None;
}
bool PflWindow::actionBusinessAllowed(QAction *action) const{
    const auto it=actionGates.constFind(action);
    if(it==actionGates.cend() || !it->business)return true;
    return it->business();
}
void PflWindow::applyFeatureGating(){
    const Features features=editingDepth.features();
    for(auto it=actionGates.cbegin();it!=actionGates.cend();++it){
        QAction *action=it.key();
        if(!action)continue;
        const bool allowed=it->anyOf==Feature::None || (features & it->anyOf)!=Feature::None;
        if(it->hide)action->setVisible(allowed);
        if(!allowed){
            action->setEnabled(false);
            continue;
        }
        if(it->autoEnable){
            // Business conditions are recomputed on every refresh so raising the
            // depth again never strands an action disabled by a previous apply.
            const bool business=!it->business || it->business();
            action->setEnabled(!path.isEmpty() && business);
        }
    }
    // A parent menu is visible only when at least one of its own actions is
    // visible; the toolbar/menu handle, context menu and shortcuts share it.
    for(auto *menu:derivedMenus){
        bool anyVisible=false;
        for(auto *action:menu->actions()){
            if(action->isSeparator())continue;
            if(action->isVisible())anyVisible=true;
        }
        menu->menuAction()->setVisible(anyVisible);
        menu->menuAction()->setEnabled(anyVisible);
    }
    // Keep separators meaningful everywhere: no leading, trailing or doubled
    // separators around hidden actions.
    auto tidyMenu=[&](QMenu *menu){
        const auto actions=menu->actions();
        int nextVisible=-1;
        QVector<int> nextIndex(actions.size(),-1);
        for(int i=actions.size()-1;i>=0;--i){
            if(!actions[i]->isSeparator() && actions[i]->isVisible())nextVisible=i;
            nextIndex[i]=nextVisible;
        }
        bool seenVisible=false;
        for(int i=0;i<actions.size();++i){
            auto *action=actions[i];
            if(!action->isSeparator()){if(action->isVisible())seenVisible=true;continue;}
            const bool hasBefore=seenVisible;
            const bool hasAfter=nextIndex[i]>=0;
            action->setVisible(hasBefore && hasAfter);
        }
    };
    for(auto *menu:findChildren<QMenu *>())tidyMenu(menu);
    if(auto *bar=menuBar()){
        for(auto *action:bar->actions())if(action->menu())tidyMenu(action->menu());
    }
}
void PflWindow::updateActions(){
    for(auto *action:projectActions)action->setEnabled(!path.isEmpty());
    validateDraft->setEnabled(source->findChild<QPushButton *>("sourceValidate")->isEnabled());
    updateHistory();
    if(updateResourceActions)updateResourceActions();
    if(updateTaskActions)updateTaskActions();
    applyFeatureGating();
    approveAction->setEnabled(current && current->status==ScheduleStatus::Feasible);
    saveResult->setEnabled(current.has_value());
    exportAction->setEnabled(current && activePage=="charts" && (activeSubpage=="gantt" || activeSubpage=="dual" || activeSubpage=="single"));
}
bool PflWindow::ok(const QVector<text::Diagnostic> &errors){
    if(errors.isEmpty())return true;
    const auto &d=errors.first();
    QMessageBox::warning(this,"工程诊断",QString("%1 (%2,%3)\n%4").arg(d.at.file).arg(d.at.line).arg(d.at.column).arg(d.message));
    return false;
}
void PflWindow::title(){
    setWindowTitle(QFileInfo(path).fileName()+(doc.dirty()?" * 未保存":"")+
        (source->dirty()?" · 源码未应用（视图为有效版本）":"")+" — Planforge");
}
bool PflWindow::applyDraft(){
    auto rev=doc.revision();
    if(!source->apply()){
        showPage(source);
        statusBar()->showMessage("未应用或保存。请等待校验完成，或查看源码诊断后重试。");
        return false;
    }
    if(doc.revision()!=rev)refresh();
    return true;
}
void PflWindow::bindProject(){
    source->bind(++epoch);
    watch();
    refresh();
}
void PflWindow::setPending(bool needed){
    replan.stop();
    if(pending){
        cancelAction->setEnabled(false);
        if(!needed)state->setText("待排程");
    }
    pending.reset();
    if(needed && automatic->isChecked() && !path.isEmpty()){
        pending=context();
        cancelAction->setEnabled(true);
        replan.start();
    }
}
bool PflWindow::resolveDraft(bool targeted){
    auto result=guardDraft();
    if(targeted && result==Guard::Applied){
        statusBar()->showMessage("源码已应用，原操作未执行，请重新选择目标");
        return false;
    }
    return result!=Guard::Cancel;
}
PflWindow::Guard PflWindow::guardDraft(QString advice){
    if(!source->dirty())return Guard::Continue;
    auto before=context();
    auto serial=source->editGeneration();
    QMessageBox box(QMessageBox::Question,"源码未应用","继续前如何处理源码草稿？",QMessageBox::Cancel,this);
    if(!advice.isEmpty())box.setText(box.text()+"\n"+advice);
    auto apply=box.addButton("应用并继续",QMessageBox::AcceptRole);
    apply->setEnabled(source->canApply());
    if(!source->canApply())box.setInformativeText("草稿尚未通过校验。可取消后查看诊断，校验通过后再试。");
    auto exportButton=box.addButton("导出源码草稿…",QMessageBox::ActionRole);
    auto discard=box.addButton("放弃并继续",QMessageBox::DestructiveRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    if(before!=context() || serial!=source->editGeneration())return Guard::Cancel;
    if(box.clickedButton()==apply){
        if(!applyDraft())return Guard::Cancel;
        return before==context()?Guard::Continue:Guard::Applied;
    }
    if(box.clickedButton()==exportButton)source->exportDraft();
    if(box.clickedButton()!=discard)return Guard::Cancel;
    source->sync(true);
    return Guard::Continue;
}
bool PflWindow::leave(){
    if(!resolveDraft())return false;
    auto before=context();
    if(!doc.dirty())return true;
    auto choice=QMessageBox::question(this,"未保存的修改","保存当前工程？",QMessageBox::Save|QMessageBox::Discard|QMessageBox::Cancel);
    if(before!=context() || source->dirty())return false;
    return choice==QMessageBox::Discard || (choice==QMessageBox::Save && ok(doc.save()));
}
void PflWindow::refresh(){
    QElapsedTimer timer;
    if(qEnvironmentVariableIsSet("PFL_MEASURE"))timer.start();
    auto timing=qScopeGuard([&]{
        if(timer.isValid())qInfo()<<"P11REFRESH"<<doc.bytes().size()<<timer.nsecsElapsed()/1000;
    });
    if(observedRevision==0)observedRevision=doc.revision();
    else if(doc.revision()!=observedRevision){
        observedRevision=doc.revision();
        if(!suppressTransactionCounter){
            ++counters.transactions;
            emit documentTransaction(doc.lastOperation());
        }
    }
    source->sync();
    rows->viewGeneration=++generation;
    const auto solverState=solver.state();
    if(solverState==SolverProcess::State::Starting || solverState==SolverProcess::State::Running ||
       solverState==SolverProcess::State::Validating){
        ++counters.solveStaleCancels;
        emit solveCancelled(true);
    }
    solver.cancel(SolverProcess::State::Stale);
    setPending(false);
    cancelAction->setEnabled(false);
    auto previous=std::move(current);
    current.reset();
    ++resultGeneration;
    chartPages.clear();
    analysis->clear();
    analysis->setColumnCount(1);
    analysis->setHeaderLabels({"未计算 · 请查看状态栏"});
    updateActions();
    bool same=displayedPath==path;
    if(previous && same)scheduleEvidenceNote="结果已过期（工程已修改），限制原因未更新";
    if(!same)scheduleEvidenceNote.clear();
    expiredSchedule=same && (previous.has_value() || expiredSchedule);
    displayedPath=path;
    if(!same){
        loadEditingDepthPreferences(preferenceKey());
        QSignalBlocker block(automatic);
        automatic->setChecked(QSettings().value(preferenceKey()+"autoPlan",false).toBool());
        QSignalBlocker stop(depth);
        depth->setValue(QSettings().value(preferenceKey()+"depth",0).toInt());
        gantt->setPreparedData({});
        network->setPreparedData({});
        single->setPreparedData({});
        for(const auto &restore:chartPreferences)restore(preferenceKey());
    }
    int selected=same && rows->currentItem()?rows->currentItem()->data(0,Qt::UserRole).toInt():0;
    int scroll=same?rows->verticalScrollBar()->value():0;
    QSet<int> folded;
    if(same)for(auto [id,item]:taskRows.asKeyValueRange())
        if(item->childCount() && !item->isExpanded())folded.insert(id);
    timeline->clear();
    if(controlChainTree)controlChainTree->clear();
    if(bottleneckTree)bottleneckTree->clear();
    auto selectedResource=same && resourcesView->currentItem()?resourcesView->currentItem()->text(0):QString();
    int resourceScroll=same?resourcesView->verticalScrollBar()->value():0;
    resourcesView->clear();
    crewCalendar->clear();
    records->clear();
    for(const auto &r:doc.records()){
        QStringList values;
        for(auto [key,f]:r.fields.asKeyValueRange())values<<key+"="+f.value;
        auto *item=new QTreeWidgetItem(records,{r.at.section,values.join("  ")});
        item->setData(0,RecordId,r.at.entity);
        item->setData(0,RecordLine,r.at.line);
        item->setData(0,RecordSection,r.at.section);
        item->setData(0,RecordKey,navigationKey(r));
    }
    taskRows.clear();
    rows->clear();

    title();
    const auto input=doc.snapshot();
    if(!input)return;
    auto pool=displayResourcePool(*input);
    resourcesView->setProperty("explicitPool",input->model.availableResources.has_value());
    auto ordered=input->model.tasks;
    std::sort(ordered.begin(),ordered.end(),[](const Activity &a,const Activity &b){
        return std::tie(a.sortOrder,a.id)<std::tie(b.sortOrder,b.id);
    });
    QSet<int> summaryParents;
    for(const auto &a:ordered)if(a.parentId)summaryParents.insert(*a.parentId);
    for(const auto &a:ordered){
        const bool summary=summaryParents.contains(a.id);
        QStringList cells;
        for(int i=0;i<taskColumnDefs().size();++i)cells<<QString();
        auto *item=new TaskItem(cells);
        item->chartOrder=taskRows.size()+1;
        item->setText(TaskItem::PlanColumn,QString::number(item->chartOrder));
        item->setText(0,text::activityId(a));
        item->setText(1,a.displayName(summary,pool));
        item->setData(0,Qt::UserRole,a.id);
        item->setData(0,Qt::UserRole+1,a.type==ActivityType::Milestone?0:1);
        QString detail;
        item->setText(2,formatTaskDuration(a,nullptr,summary,&detail));
        item->setToolTip(1,item->text(1)+"\n"+detail);item->setToolTip(2,detail);
        static const QMap<QString,QString> types{{"work","施工"},{"logistics","物流"},{"inspection","验收"},{"milestone","事件"},{"wait","等待"}};
        item->setText(6,types.value(token(a.type),token(a.type)));
        item->setText(7,a.trade);
        item->setText(8,a.noisy?"是":"否");
        item->setText(9,a.notes);
        if(a.processTemplateId)item->setText(11,input->catalog.processes.value(*a.processTemplateId).name);
        item->setText(12,a.type==ActivityType::Milestone?token(a.eventStatus):text::executionName(a.execution.status));
        if(input->catalog.trades.contains(a.trade))item->setForeground(7,QColor(input->catalog.trades[a.trade].color));
        item->setText(13,text::timestamp(a.earliestStart));
        QStringList spaces,other;
        for(const auto &q:a.requirements){
            auto r=pool.value(q.resourceId);
            (r.servesAsWorkface() || r.type==ResourceType::Access?spaces:other)<<r.name+" × "+QString::number(q.demand);
        }
        item->setText(14,spaces.join("、"));
        item->setText(15,other.join("、"));
        QString actualDetail,remainingDetail;
        item->setText(16,summary?QStringLiteral("—"):formatActualDuration(a,&actualDetail));
        if(summary)actualDetail=QStringLiteral("汇总任务不单独显示实际历时");item->setToolTip(16,actualDetail);
        item->setText(17,summary?QStringLiteral("—"):formatRemainingDuration(a,nullptr,&remainingDetail));
        if(summary)remainingDetail=QStringLiteral("汇总任务不单独显示预计剩余");item->setToolTip(17,remainingDetail);
        // Typed sort keys (never compare formatted display strings for numbers/dates).
        item->setData(1,Qt::UserRole+1,a.name);
        item->setData(7,Qt::UserRole+1,a.trade);
        double durationKey=plannedDurationSortKey(a,summary);
        item->setData(2,Qt::UserRole+1,durationKey);
        item->setData(3,Qt::UserRole+1,QDateTime());
        item->setData(4,Qt::UserRole+1,QDateTime());
        item->setData(12,Qt::UserRole+1,item->text(12));
        item->setData(6,Qt::UserRole+1,item->text(6));
        item->setData(8,Qt::UserRole+1,a.noisy?1:0);
        item->setData(9,Qt::UserRole+1,a.notes);
        item->setData(10,Qt::UserRole+1,QString());
        item->setData(11,Qt::UserRole+1,item->text(11));
        item->setData(5,Qt::UserRole+1,QString());
        item->setData(13,Qt::UserRole+1,a.earliestStart);
        item->setData(16,Qt::UserRole+1,a.execution.actualStart.isValid() && a.execution.actualFinish.isValid()?double(a.execution.actualStart.secsTo(a.execution.actualFinish)):-1.0);
        item->setData(17,Qt::UserRole+1,-1.0);
        taskRows[a.id]=item;
    }
    for(const auto &a:ordered){
        if(a.parentId)taskRows[*a.parentId]->addChild(taskRows[a.id]);
        else rows->addTopLevelItem(taskRows[a.id]);
    }
    for(auto [id,item]:taskRows.asKeyValueRange()){
        if(item->childCount()){
            item->setText(6,QString("汇总（%1 项）").arg(item->childCount()));
            item->setText(12,QString("汇总（%1 项）").arg(item->childCount()));
            item->setData(12,Qt::UserRole+1,item->text(12));
            item->setData(6,Qt::UserRole+1,item->text(6));
            item->setText(2,"—");
            item->setData(2,Qt::UserRole+1,-1.0);
            auto font=item->font(1);
            font.setBold(true);
            item->setFont(1,font);
        }
        item->setExpanded(!folded.contains(id));
    }
    if(!same){
        applyDepth();
        applyTaskColumnPrefs();
        for(auto *chart:QList<ChartView *>{gantt,network,single})chart->update();
    }
    rows->setCurrentItem(taskRows.value(selected));
    rows->verticalScrollBar()->setValue(scroll);
    for(const auto &r:pool){
        auto *item=new QTreeWidgetItem(resourcesView,{text::resourceId(r),r.name,forms::displayValue(token(r.type)),
            QString::number(r.capacity,'g',16),r.skills.join("、"),r.enabled?"是":"否",
            (input->model.availableResources?QString():QString("推导资源池（只读） "))+r.notes});
        item->setData(0,Qt::UserRole,text::resourceId(r));
    }
    if(!selectedResource.isEmpty()){
        auto matches=resourcesView->findItems(selectedResource,Qt::MatchExactly);
        if(!matches.empty())resourcesView->setCurrentItem(matches.first());
    }
    if(filterResources)filterResources();
    refreshWorkspaceViews();
    if(updateTaskActions)updateTaskActions();
    updateProjectUsageSummary();
    applyEditingDepthUi(false);
    resourcesView->verticalScrollBar()->setValue(resourceScroll);
    QStringList legend;
    for(const auto &trade:input->catalog.trades)
        legend<<"<span style='color:"+QColor(trade.color).name()+"'>■</span> "+trade.name.toHtmlEscaped();
    tradeLegend->setText(legend.join("　"));
    tradeLegend->setToolTip(legend.join("<br>"));
    if(manualSolve)return;
    if(previous && same){
        gantt->setPreparedData({});
        network->setPreparedData({});
        single->setPreparedData({});
    }
    finishCard->setText("暂无有效完工日期");
    finishCard->setToolTip({});
    state->setText(expiredSchedule?"结果已过期":"未排程");
    for(auto *chart:QList<ChartView *>{gantt,network,single})chart->setEnabled(false);
    statusBar()->showMessage("双击任务或事件编辑设置。排程结果待更新");
    if(previous && same && previous->inputDigest==text::fingerprint(*input))request(previous);
    else setPending(true);
}
void PflWindow::watch(){
    if(!watcher.files().isEmpty())watcher.removePaths(watcher.files());
    if(!watcher.directories().isEmpty())watcher.removePaths(watcher.directories());
    if(QFileInfo::exists(path))watcher.addPath(path);
    watcher.addPath(QFileInfo(path).absolutePath());
    QSettings settings;
    settings.setValue("lastPfl",path);
    if(path.endsWith(".pfl",Qt::CaseInsensitive))settings.setValue("lastPflFile",path);
    auto recent=settings.value("recentPfl").toStringList();
    recent.removeAll(path);
    recent.prepend(path);
    settings.setValue("recentPfl",recent.mid(0,10));
}
QString projectExamplesDirectory(const QString &applicationDirectory,const QString &portableData){
    // Portable distributions put examples alongside data. In a development
    // checkout both unbundled executables and the .app live in build/<preset>.
    QDir base(applicationDirectory);
    if(base.absolutePath().endsWith(".app/Contents/MacOS"))
        base.cd("../../..");
    const auto examples=portableData.isEmpty()?base.filePath("../../examples"):QDir(portableData).filePath("../examples");
    if(QFileInfo(examples).isDir())return QDir(examples).absolutePath();
    return QDir("examples").exists()?QDir("examples").absolutePath():QString{};
}
void PflWindow::choose(bool create){
    const QString filter="PFL 工程 (*.pfl)";
    auto selected=create?QFileDialog::getSaveFileName(this,"新建工程","工程.pfl",filter):
                         QFileDialog::getOpenFileName(this,"打开工程",projectExamplesDirectory(
                             QCoreApplication::applicationDirPath(),qApp->property("portableData").toString()),filter);
    if(create && !selected.isEmpty() && QFileInfo(selected).suffix().isEmpty())selected+=".pfl";
    if(!selected.isEmpty() && leave())load(selected,create);
}
static QStringList inheritedChanges(const text::Input &before,const text::Input &after,int id,bool *effectiveEstimate=nullptr){
    QStringList changes;
    if(effectiveEstimate)*effectiveEstimate=false;
    auto findTask=[id](const text::Input &input)->const Activity *{
        for(const auto &a:input.model.tasks)if(a.id==id)return &a;
        return nullptr;
    };
    auto *old=findTask(before),*now=findTask(after);
    if(!old || !now || old->methods.isEmpty() || now->methods.isEmpty())return changes;
    auto pool=[](const text::Input &input){
        QMap<int,Resource> resources;
        if(input.model.availableResources)
            for(const auto &r:*input.model.availableResources)resources.insert(r.id,r);
        return resources;
    };
    const auto prior=pool(before),next=pool(after);
    auto displayedMinutes=[](const Activity &task)->std::optional<int>{
        try{return forecastMinutes(task);}
        catch(const std::exception &){return std::nullopt;}
    };
    for(auto it=now->methods.cbegin();it!=now->methods.cend();++it){
        const int method=it.key();
        if(!old->methods.contains(method))continue;
        const auto a=effectiveActivity(*old,method,prior),b=effectiveActivity(*now,method,next);
        const auto &v=it.value(),&previous=old->methods.constFind(method).value();
        QStringList fields;
        auto compare=[&](QString label,QString from,QString to){
            if(from!=to)fields<<label+" "+from+" → "+to;
        };
        auto number=[](double n){return QString::number(n,'g',17);};
        if(!previous.duration && !v.duration && b.production.mode==DurationMode::Fixed)
            compare("工期（分钟）",QString::number(a.durationMinutes),QString::number(b.durationMinutes));
        if(previous.trade.isEmpty() && v.trade.isEmpty())compare("工种",a.trade,b.trade);
        if(usesProduction(b.production.mode)){
            if(!previous.productivity && !v.productivity)compare("小时产量",number(a.production.unitsPerCrewHour),number(b.production.unitsPerCrewHour));
            if(!previous.efficiency && !v.efficiency)compare("效率",number(a.production.efficiency),number(b.production.efficiency));
            // Quantity and unit are common inputs for every quantity-driven
            // method, including methods that explicitly override productivity.
            compare("工程量",number(a.production.quantity),number(b.production.quantity));
            compare("单位",a.production.unit,b.production.unit);
            const auto oldMinutes=displayedMinutes(a),newMinutes=displayedMinutes(b);
            if(oldMinutes && newMinutes && *oldMinutes!=*newMinutes){
                compare("有效工时估算（分钟）",QString::number(*oldMinutes),QString::number(*newMinutes));
                if(effectiveEstimate)*effectiveEstimate=true;
            }
        }
        if(!fields.isEmpty())changes<<QString("XM%1 ").arg(method)+v.name+"  "+fields.join("、");
    }
    return changes;
}

void PflWindow::editTask(int id,std::optional<int> parentId,QString focus,bool overlay){
    if((activePage!="tasks" && !overlay) || editing)return;
    const auto target=activePage=="tasks" && rows->currentItem()?rows->currentItem()->data(0,Qt::UserRole):QVariant();
    if(!resolveDraft(target.isValid()) || (activePage!="tasks" && !overlay))return;
    if(!overlay && target.isValid() && (!rows->currentItem() || rows->currentItem()->data(0,Qt::UserRole)!=target))return;
    if(!overlay && id && target.toInt()!=id)return;
    const auto input=doc.snapshot();
    if(!input)return;
    TaskDialog::Options options;
    options.dayStart=input->model.calendar.sessions.first().first;
    options.features=editingDepth.features();
    options.trades=input->catalog.trades.values();
    options.processes=input->catalog.processes.values();
    QMap<int,Resource> resources;
    if(input->model.availableResources)
        for(const auto &r:*input->model.availableResources)resources[r.id]=r;
    const auto descendants=doc.taskDescendants(id);
    Activity task;
    task.setCrewPolicy(Activity::CrewPolicy::None);
    task.parentId=parentId;
    for(const auto &a:input->model.tasks){
        if(a.id==id)task=a;
        if(a.type!=ActivityType::Milestone)options.tasks.append(a);
        for(const auto &r:a.resources)resources[r.id]=r;
    }
    if(id && !task.id)return;
    options.resources=resources.values();
    options.descendants=descendants;
    options.document=&doc;
    options.provisionalTaskId=id?0:doc.nextId("TASKS");
    const auto depthFeatures=editingDepth.features();
    BusinessContext relatedContext;
    relatedContext.features=depthFeatures;
    options.batchRelated=[relatedContext](QWidget *owner,const text::ProjectDocument &stage,const QString &section,
                                std::optional<text::Record> original,QVector<text::ProjectDocument::Change> &batch,
                                const QString &ownerKey,bool incoming){
        auto working=stage;
        // Clicking an explicit add/edit entry inside the task form is an active
        // edit entry; grant only that record section's required scope for this
        // one dialog without changing the long-term depth or other entries.
        BusinessContext sectionContext=relatedContext;
        if(sectionContext.features)
            sectionContext.features=*sectionContext.features | sectionFeature(section);
        forms::editBusiness(owner,working,section,original,&batch,ownerKey,incoming,false,false,sectionContext);
        return !batch.isEmpty();
    };
    options.locateRelated=[this,relatedContext](QWidget *owner,const QString &section,const QString &ruleId){
        for(const auto &r:doc.records())if(r.at.section==section && r.at.entity==ruleId){
            forms::editBusiness(owner,doc,section,r,nullptr,{},false,true,false,relatedContext);
            break;
        }
    };
    options.conditionSummaryProvider=[this](const Activity &current){
        const auto latest=doc.snapshot();
        return latest?taskConditionSummary(current,*latest):QString();
    };
    options.summaryItemsProvider=[this](const Activity &current){
        const auto latest=doc.snapshot();
        return latest?taskConditionItems(current,*latest):QVector<SummaryNavigationItem>{};
    };
    if(!descendants.isEmpty())options.summary=doc.summaryInfo(id);
    if(current && !current->stale && current->inputDigest==text::fingerprint(*input))
        options.predictedMethod=current->methods.value(id);
    TaskDialog dialog(options,task,this);
    dialog.setObjectName("taskEditor");
    QPointer<TaskDialog> dialogGuard(&dialog);
    connect(&dialog,&TaskDialog::navigationRequested,this,[this,dialogGuard](const NavigationTarget &target){
        auto *active=dialogGuard.data();
        if(!active)return;
        // Preserve drafts/selection while the modal form is suspended for a
        // cross-workspace temporary view or management dialog.
        const bool wasModal=active->windowModality()!=Qt::NonModal;
        active->hide();
        active->setWindowModality(Qt::NonModal);
        auto restore=[this,dialogGuard,wasModal]{
            auto *d=dialogGuard.data();
            if(!d)return;
            d->setWindowModality(wasModal?Qt::ApplicationModal:Qt::NonModal);
            d->show();d->raise();d->activateWindow();
            static_cast<TaskDialog *>(d)->resumeAfterNavigation();
        };
        suspendedTaskResume=restore;
        const bool ok=navigateTo(target);
        if(!ok || !temporaryView.active){
            auto resume=std::move(suspendedTaskResume);
            suspendedTaskResume=nullptr;
            if(!ok && doc.revision()!=0){/* no document change on failure */}
            if(ok && doc.changedOnDisk()){/* handled by watcher */}
            if(resume)resume();
        }
    });
    auto showSchedule=[this,&dialog,&id]{
        if(const auto latest=doc.snapshot()){
            for(const auto &currentTask:latest->model.tasks)
                if(currentTask.id==id){
                    dialog.setConditionSummary(taskConditionSummary(currentTask,*latest),taskConditionItems(currentTask,*latest));
                    break;
                }
        }
        QMap<int,QString> resourceNames,taskKeys;
        QStringList bound;
        if(const auto snapshot=doc.snapshot()){
            if(snapshot->model.availableResources)for(const auto &r:*snapshot->model.availableResources)
                resourceNames[r.id]=text::resourceId(r)+" "+r.name;
            for(const auto &a:snapshot->model.tasks){
                taskKeys[a.id]=text::activityId(a);
                for(const auto &r:a.resources){
                    resourceNames[r.id]=text::resourceId(r)+" "+r.name;
                    if(a.id==id)bound<<resourceNames[r.id];
                }
                if(a.id==id)for(const auto &q:a.requirements)bound<<resourceNames.value(q.resourceId);
            }
        }
        const auto bindings=QString("已定义资源 %1 项，当前任务固定需求：%2").arg(resourceNames.size()).arg(bound.isEmpty()?"无":bound.join("、"));
        dialog.showFieldEvidence({});
        if(!current && !expiredSchedule){
            dialog.setSchedule("未计算",{bindings,"尚未计算排程。点击“计算排程”后可查看预测日期、班组和待排原因。"});
            return;
        }
        const auto latest=doc.snapshot();
        if(!current || current->stale || !latest || current->inputDigest!=text::fingerprint(*latest)){
            dialog.setSchedule("已过期",{"工程已修改，原排程已过期。请重新计算排程。"});
            return;
        }
        QStringList details{"排程结果状态：有效",bindings};
        if(id){
            const auto evidenceRow=taskRows.value(id)?taskRows.value(id)->data(0,Qt::UserRole+20).toJsonObject():QJsonObject{};
            dialog.showFieldEvidence(evidenceRow);
            const QMap<QString,QString> states{{"actual","实绩固定"},{"excluded_by_actual","实绩排除"},
                {"excluded_by_lock","锁定排除"},{"selected","当前选用"},{"untried","未尝试"},{"unrecorded","未记录"},
                {"later_project_finish","已试完整方案完工较晚"},{"conflict_observed","尝试时有冲突"},{"tried","已尝试"}};
            for(const auto &value:evidenceRow["method_alternatives"].toArray()){
                const auto v=value.toObject();
                auto label=v["method"].toString()+" "+v["name"].toString()+" · "+states.value(v["state"].toString(),"未记录");
                if(v.contains("earliest_project_finish"))label+=" · 相关完整方案最早完工 "+v["earliest_project_finish"].toString();
                details<<label;
            }
            if(evidenceRow["kind"]=="activity"){
                QStringList coverage;
                for(auto [family,title]:scopeNames.asKeyValueRange())
                    coverage<<title+" "+scopeStates.value(evidenceRow["scope"][family].toString(),"该版本未提供");
                details<<coverage.join(" · ");
            }
            if(!evidenceRow.contains("space_requirements"))details<<"空间前提：该版本未提供";
            for(QJsonValue rule:evidenceRow["space_requirements"].toArray())
                details<<QString("%1 %2 %3=%4").arg(rule["implicit"].toBool()?"默认限制":"空间前提",
                    rule["space_id"].toString(),rule["flag"].toString(),rule["required"].toBool()?"是":"否");
            if(evidenceRow["execution_status"]=="unknown" && latest->options.statusDate.isValid())details<<"尚未更新施工状态，按未开始预测";
            if(evidenceRow["manual_remaining_minutes"].isDouble())details<<"人工剩余分钟覆盖本任务的工程量推算";
            if(evidenceRow["shared_crew_required"]==false && evidenceRow["kind"]=="activity")details<<"未考虑共享班组";
            if(evidenceRow["execution_status"]=="completed"){
                const auto actual=evidenceRow["actual"];
                details<<"实际起止："+actual["start"].toString()+" → "+actual["finish"].toString();
            }else if(current->dates.contains(id)){
                const auto span=current->dates[id];
                details<<QString(dialog.isSummary()?"重算汇总跨度：%1 → %2":"预测日期：%1 → %2").arg(text::timestamp(span.start),text::timestamp(span.finish));
            }else details<<QStringLiteral("预测日期：尚未排定");
            if(current->crewAssignments.contains(id))
                details<<QStringLiteral("班组：C%1").arg(current->crewAssignments[id]);
            if(current->pending.contains(id))details<<QStringLiteral("待排原因：")+current->pending[id];
            if(current->reasons.contains(id))details<<QStringLiteral("原因：")+current->reasons[id];
            const auto occupied=current->occupancy.value(id);
            for(int rid:occupied.keys())for(const auto &part:occupied.value(rid))
                details<<"预测占用："+resourceNames.value(rid)+" "+text::timestamp(part.start)+" → "+text::timestamp(part.finish);
            for(QJsonValue c:evidenceRow["driving_constraints"].toArray()){
                QStringList sources;
                for(auto source:c["blocking_tasks"].toArray())sources<<source.toString();
                details<<"绑定："+c["code"].toString()+" "+c["ready_at"].toString()+" "+sources.join("、");
            }
            auto evidence=current->conflicts.value(id);
            for(const auto &cause:current->causes.value(id))if(cause.binding && cause.resourceId)evidence<<cause;
            for(const auto &conflict:evidence){
                QStringList blockers;for(int other:conflict.blockers)blockers<<taskKeys.value(other,QString::number(other));
                details<<QStringLiteral("约束 %1：%2%3").arg((conflict.code=="CAPACITY"?QString("同一时段容量被占用"):conflict.code)+" "+resourceNames.value(conflict.resourceId),text::timestamp(conflict.window.start),
                    blockers.isEmpty()?QString():QStringLiteral("，阻塞任务 ")+blockers.join("、"));
            }
        }else{
            details<<QStringLiteral("新任务尚未参与排程；保存并计算后显示预测。");
        }
        dialog.setSchedule("有效",details);
    };
    showSchedule();
    connect(this,&PflWindow::scheduleFinished,&dialog,showSchedule);
    auto expected=context();
    auto valid=[&]{
        if(context()==expected && !source->dirty() && !doc.changedOnDisk())return true;
        QMessageBox::warning(&dialog,"任务表单已过期","任务表单已过期：工程、磁盘文件或源码已变化。未提交本次修改，请关闭表单并重新选择任务。");
        return false;
    };
    quint64 refreshedRevision=expected.revision;
    if(input->model.availableResources && options.descendants.empty() && task.type!=ActivityType::Milestone){
        dialog.enableResourceCreation([&](QString resourceKey){
            if(!valid())return;
            // Only the resource form can modify this preview. commitPreview checks its
            // session, single revision step and exact predecessor bytes.
            auto preview=doc;
            const auto resourceCtx=resourceBusinessContext(editingDepth.features(),activeSubpage);
            manage(&dialog,preview,"RESOURCES",resourceKey,0,{}, {},resourceCtx);
            if(preview.revision()==expected.revision || !valid())return;
            if(!doc.commitPreview(std::move(preview))){
                QMessageBox::warning(&dialog,"提交资源失败","工程版本已改变，请重新打开任务表单。");
                return;
            }
            expected=context();
            const auto latest=doc.snapshot();
            refreshedRevision=expected.revision;
            refresh();
            dialog.appendResourceCandidates(*latest->model.availableResources);
            showSchedule();
        });
    }
    const bool reporting=focus.startsWith("report");
    if(reporting)dialog.beginReport(focus=="reportFinish");
    else dialog.selectCategory(focus);
    if(!focus.isEmpty())QTimer::singleShot(0,&dialog,[&]{
        if(auto *field=dialog.findChild<QWidget *>(focus)){
            field->setFocus();
            if(auto *scroll=dialog.findChild<QScrollArea *>("taskFormScroll"))scroll->ensureWidgetVisible(field);
        }
    });
    dialog.commit=[&]{
        if(!valid())return false;
        auto edited=dialog.task();
        if(!id)edited.id=options.provisionalTaskId;
        const auto key=text::activityId(edited);
        auto draft=doc.candidate();
        auto errors=draft.editTask(edited,dialog.resourceIds(),dialog.applyTradeToChildren(),
            dialog.editsSplitTotal(),dialog.syncProcess(),[&](const text::Document &records){
                return dialog.relatedPlan(records,key);
            },dialog.syncCrew(),dialog.syncResources());
        if(!errors.empty()){
            dialog.focusError(errors.first());
            ok(errors);
            // Dismissing the modal warning must not steal focus from the
            // revealed hidden field; re-apply reveal/focus after the message box.
            dialog.focusError(errors.first());
            return false;
        }
        const auto before=doc.snapshot(),after=draft.snapshot();
        bool effectiveEstimate=false;
        const auto changes=before && after?inheritedChanges(*before,*after,id,&effectiveEstimate):QStringList{};
        if(!changes.isEmpty()){
            auto text=QString("以下方式将继承新的共同参数：\n")+changes.join("\n");
            if(effectiveEstimate)text+="\n有效工时估算仅按工程量、产率与效率计算，不含设备占用、资源冲突或日历等待，不等同排程完工时间。";
            QMessageBox preview(QMessageBox::Question,"施工方式继承变更",text,
                                QMessageBox::Ok|QMessageBox::Cancel,&dialog);
            preview.setTextFormat(Qt::PlainText);
            preview.setDefaultButton(QMessageBox::Cancel);
            previewDiff(preview,doc.bytes(),draft.bytes());
            if(preview.exec()!=QMessageBox::Ok || !valid())return false;
        }
        if(!forms::confirmExecution(&dialog,doc,draft) || !valid())return false;
        if(dialog.isSummary() && draft.bytes()!=doc.bytes() && (dialog.editsSplitTotal() ||
           dialog.applyTradeToChildren() || dialog.syncCrew() || dialog.syncResources())){
            QMessageBox confirm(QMessageBox::Question,"预览下级任务变更","请核对下级任务变更后再应用。",
                                QMessageBox::Ok|QMessageBox::Cancel,&dialog);
            previewDiff(confirm,doc.bytes(),draft.bytes());
            confirm.setDefaultButton(QMessageBox::Cancel);
            if(confirm.exec()!=QMessageBox::Ok || !valid())return false;
        }
        const auto commitErrors=doc.commitCandidate(expected.revision,draft,"编辑任务 "+key);
        if(!commitErrors.isEmpty())return ok(commitErrors);
        id=edited.id;
        expected=context();
        if(doc.revision()!=refreshedRevision){refreshedRevision=doc.revision();refresh();}
        dialog.adoptCommit(id);
        showSchedule();
        return true;
    };
    if(dialog.exec()==QDialog::Accepted && doc.revision()!=expected.revision){
        refresh();
        rows->setCurrentItem(taskRows.value(id));
    }
}
void PflWindow::editRecord(int index){
    if(!resolveDraft(index>=0) || path.isEmpty())return;
    auto original=context();
    auto revision=doc.revision();
    text::Record record;
    if(index>=0)record=doc.records().at(index);
    else {
        auto sections=text::sectionArguments().keys();
        sections.removeOne("FORMAT");
        record.at.section=QInputDialog::getItem(this,"新增记录","分区",sections,0,false);
        if(record.at.section.isEmpty())return;
    }
    QDialog dialog(this);
    dialog.setWindowTitle(record.at.section);
    QVBoxLayout layout(&dialog);
    QTableWidget table(0,3);
    table.setHorizontalHeaderLabels({"字段","值","字符串"});
    table.horizontalHeader()->setSectionResizeMode(1,QHeaderView::Stretch);
    layout.addWidget(&table);
    auto field=[&](const QString &key,const QString &value,bool quoted){
        int i=table.rowCount();
        table.insertRow(i);
        auto *label=new QTableWidgetItem(key);
        if(!key.isEmpty())label->setFlags(label->flags() & ~Qt::ItemIsEditable);
        table.setItem(i,0,label);
        auto *editor=new QTableWidgetItem(value);
        if(index>=0 && key=="@id")editor->setFlags(editor->flags() & ~Qt::ItemIsEditable);
        table.setItem(i,1,editor);
        auto *check=new QTableWidgetItem;
        check->setCheckState(quoted?Qt::Checked:Qt::Unchecked);
        table.setItem(i,2,check);
    };
    for(const auto &key:text::sectionArguments().value(record.at.section))
        field(key,key=="@arrow"?"->":record.fields.value(key).value,false);
    for(auto [key,f]:record.fields.asKeyValueRange())if(!key.startsWith('@'))field(key,f.value,f.quoted);
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    auto *add=buttons.addButton("添加字段",QDialogButtonBox::ActionRole);
    connect(add,&QPushButton::clicked,&dialog,[&]{field({}, {},false);});
    auto *remove=buttons.addButton("删除字段",QDialogButtonBox::ActionRole);
    connect(remove,&QPushButton::clicked,&dialog,[&]{
        int row=table.currentRow();
        if(row>=0 && !table.item(row,0)->text().startsWith('@'))table.removeRow(row);
    });
    layout.addWidget(&buttons);
    connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(&buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        if(original!=context()){dialog.reject();return;}
        record.fields.clear();
        for(int i=0;i<table.rowCount();++i){
            auto key=table.item(i,0)->text();
            if(record.fields.contains(key) || (!key.startsWith('@') && !QRegularExpression("^[a-z][a-z_0-9]*$").match(key).hasMatch())){
                QMessageBox::warning(&dialog,"工程诊断","字段名无效或重复");
                return;
            }
            record.fields[key]={record.at,table.item(i,1)->text(),table.item(i,2)->checkState()==Qt::Checked};
        }
        if(ok(index<0?doc.insertRecord(record):doc.updateRecord(index,record)))dialog.accept();
    });
    dialog.resize(620,460);
    if(dialog.exec()==QDialog::Accepted && revision!=doc.revision())refresh();
}
void PflWindow::externalChange(){
    if(path.isEmpty())return;
    if(!watcher.files().contains(path) && QFileInfo::exists(path))watcher.addPath(path);
    if(!doc.changedOnDisk())return;
    if(QApplication::activeModalWidget()){debounce.start();return;}
    if(!doc.dirty() && !source->dirty()){
        auto errors=doc.open(path);
        if(!errors.empty()){statusBar()->showMessage("磁盘错误，保留有效版本 · "+errors.first().message);return;}
        bindProject();
        statusBar()->showMessage("已重载外部版本，工程撤销历史已重置",8000);
        return;
    }
    text::ProjectDocument external;
    const auto errors=external.open(path);
    QMessageBox prompt(QMessageBox::Warning,"磁盘文件已修改",
        errors.isEmpty()?"本地修改尚未保存。":"保留本地，无法读取外部版本 · "+errors.first().message,QMessageBox::NoButton,this);
    auto *keep=prompt.addButton("保留本地",QMessageBox::RejectRole);
    keep->setObjectName("keepLocal");
    auto *review=prompt.addButton("比较与合并…",QMessageBox::ActionRole);
    review->setEnabled(errors.isEmpty());
    auto *copy=prompt.addButton("另存副本",QMessageBox::ActionRole);
    auto exportButton=source->dirty()?prompt.addButton("导出源码草稿…",QMessageBox::ActionRole):nullptr;
    auto before=context();
    auto serial=source->editGeneration();
    prompt.setDefaultButton(keep);
    prompt.exec();
    if(before!=context() || serial!=source->editGeneration())return;
    if(exportButton && prompt.clickedButton()==exportButton)source->exportDraft();
    else if(prompt.clickedButton()==review){
        const auto local=source->localBytes();
        if(!local){QMessageBox::warning(this,"合并","无法无损读取草稿，请先导出或处理草稿");return;}
        reviewMerge(*local,external);
    }
    else if(prompt.clickedButton()==copy)saveCopy();
    else statusBar()->showMessage("磁盘版本已变化，本地编辑尚未保存");
}
void PflWindow::saveCopy(){
    if(editing || path.isEmpty() || !resolveDraft())return;
    auto before=context();
    auto target=QFileDialog::getSaveFileName(this,"另存为新文件","副本.pfl","PFL (*.pfl)");
    if(target.isEmpty() || context()!=before || source->dirty())return;
    if(QFileInfo(target).suffix().isEmpty())target+=".pfl";
    const auto suffix=QFileInfo(target).suffix().toLower();
    if(suffix!="pfl"){
        QMessageBox::warning(this,"另存为","请使用 .pfl 文件名");
        return;
    }
    if(ok(doc.saveAs(target))){
        ++counters.saves;
        emit projectSaved(target);
        path=QFileInfo(target).canonicalFilePath();
        // Save-as inherits the current display preference at the new path while
        // the original path's stored preference stays untouched.
        saveEditingDepthTo(preferenceKey());
        bindProject();
    }
}
bool PflWindow::load(const QString &selected,bool create,bool allowRepair){
    if(editing)return false;
    const auto suffix=QFileInfo(selected).suffix().toLower();
    if(suffix!="pfl"){
        QMessageBox::warning(this,"工程文件","请使用 .pfl 文件名");
        return false;
    }
    if(!resolveDraft())return false;
    // Switching projects aborts any in-flight slider gesture and clears a
    // temporary expansion so a late release or old view never leaks across.
    if(editingDepthSlider && editingDepthSlider->gestureActive())
        editingDepthSlider->cancelGesture();
    if(editingDepth.preview)cancelEditingDepthPreview();
    if(temporaryView.active){
        temporaryView=TemporaryView{};
        editingDepth.temporary=Feature::None;
    }
    auto errors=create?doc.create(selected):doc.open(selected);
    if(!errors.empty() && (create || !allowRepair || !repairFile(selected))){
        if(create)ok(errors);
        statusBar()->showMessage("加载失败，当前显示上次有效版本");
        return false;
    }
    path=QFileInfo(selected).canonicalFilePath();
    scheduleEvidenceNote.clear();
    bindProject();return true;
}
bool PflWindow::repairFile(const QString &file){
    QFile disk(file);
    if(!disk.open(QIODevice::ReadOnly)){QMessageBox::warning(this,"打开失败",disk.errorString());return false;}
    auto original=disk.read(text::maxBytes+1);
    if(disk.error()!=QFile::NoError || original.size()>text::maxBytes || !original.isValidUtf8() || original.contains(char(0))){
        QMessageBox::warning(this,"无法修复","读取失败、超过 16 MiB、非法 UTF-8 或含 NUL");
        return false;
    }
    disk.close();
    QDialog dialog(this);
    dialog.setWindowTitle("打开源码修复 · "+file);
    dialog.resize(960,660);
    QVBoxLayout layout(&dialog);
    layout.addWidget(new QLabel("仅编辑此文件。应用后切换工程，另行保存才会写入磁盘。可复制草稿。"));
    SourceEditor repair(doc);
    layout.addWidget(&repair);
    repair.startRepair(QFileInfo(file).canonicalFilePath(),original,epoch);
    auto before=context();
    repair.commit=[&]{if(context()==before && repair.apply())dialog.accept();};
    repair.discard=[&]{dialog.reject();};
    do {
        if(dialog.exec()==QDialog::Accepted)return true;
    }while(QMessageBox::question(this,"取消修复","放弃修复草稿？",QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes);
    return false;
}
namespace {
QString lastProjectPath(){
    QSettings settings;
    QStringList candidates;
    const auto last=settings.value("lastPfl").toString();
    const auto remembered=settings.value("lastPflFile").toString();
    if(!remembered.isEmpty() && remembered!=last)candidates<<remembered;
    if(!last.isEmpty())candidates<<last;
    for(const auto &file:settings.value("recentPfl").toStringList())
        if(!file.isEmpty() && !candidates.contains(file))candidates<<file;
    for(const auto &file:candidates){
        if(!QFileInfo(file).isFile())continue;
        if(file.endsWith(".pfl",Qt::CaseInsensitive))return file;
    }
    return {};
}
}
QMainWindow *createPflWindow(const QString &path){
    auto window=std::make_unique<PflWindow>();
    if(path.isEmpty()){
        const auto last=lastProjectPath();
        if(last.isEmpty())return window.release();
        if(!window->load(last,false,false))
            window->statusBar()->showMessage("无法自动打开上次的工程："+last,8000);
        return window.release();
    }
    if(!window->load(path,false))return nullptr;
    return window.release();
}
int PflWindow::checkEngine(){
    QFile help(":/pfl/docs/LANGUAGE_SPEC.md");
    if(!help.open(QIODevice::ReadOnly) || help.size()==0)return 8;
    QTemporaryDir root;
    if(!root.isValid())return 2;
    QFile file(root.filePath("安装 检查.pfl"));
    const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-01T08:00\n[TASKS]\nT1 name=\"check\" type=wait duration=2h calendar=elapsed\n";
    if(!file.open(QIODevice::NewOnly|QIODevice::WriteOnly) || file.write(fixture)!=fixture.size())return 3;
    file.close();
    if(!load(file.fileName(),false))return 4;
    show();
    QString temp;
    bool started=false;
    connect(this,&PflWindow::scheduleStarted,this,[&]{
        temp=solver.temporaryPath();
        started=solver.pid()>0 && solver.pid()!=QCoreApplication::applicationPid() &&
            QFileInfo(solver.programPath()).canonicalPath()==QCoreApplication::applicationDirPath() &&
            QFileInfo::exists(temp);
    });
    connect(this,&PflWindow::scheduleFailed,this,[](const QString &error){
        fprintf(stderr,"planforge-cli: %s\n",error.toUtf8().constData());
        QApplication::exit(7);
    });
    connect(this,&PflWindow::scheduleFinished,this,[&]{
        bool original=file.open(QIODevice::ReadOnly) && file.readAll()==fixture;
        QApplication::exit(original && started && current && current->isComplete() && !QFileInfo::exists(temp)?0:5);
    });
    QTimer::singleShot(0,this,&PflWindow::solve);
    QTimer::singleShot(15000,this,[]{QApplication::exit(6);});
    return QApplication::exec();
}
int runPflWindow(const QString &path){
    std::unique_ptr<QMainWindow> window(createPflWindow(path));
    if(!window)return 1;
    window->show();
    return QApplication::exec();
}
}
