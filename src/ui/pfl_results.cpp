#include "pfl_analysis.h"
#include "pfl_window_p.h"
#include "pfl_charts.h"
#include "pfl_display.h"
#include <QElapsedTimer>
#include <QJsonArray>
#include <QFileDialog>
#include <QSaveFile>
#include <QStatusBar>
#include <QScrollBar>
#include <QScopeGuard>
#include <QMessageBox>

namespace pf::ui {

void PflWindow::filterIntervals(){
    auto day=crewMonth->selectedDate();
    for(int i=0;i<crewCalendar->topLevelItemCount();++i){
        auto *row=crewCalendar->topLevelItem(i);
        auto from=QDateTime::fromString(row->text(2),Qt::ISODate);
        auto to=QDateTime::fromString(row->text(3),Qt::ISODate);
        row->setHidden(filterCrew->isChecked() && (from.date()>day || to.addMSecs(-1).date()<day));
    }
}
void PflWindow::publish(const text::Input &input,const ScheduleResult &result,const text::Presentation &view){
    if(!result.publishable()){
        state->setText("排程失败 "+result.termination);
        return;
    }
    QElapsedTimer clock;
    const bool measure=qEnvironmentVariableIsSet("BENCH");
    if(measure)clock.start();
    auto mark=[&](const char *stage){
        if(measure){qInfo()<<"STAGE"<<stage<<clock.nsecsElapsed()/1000;clock.restart();}
    };
    auto prepared=prepareCharts(input,result,view.chain);

    mark("prepare");
    if(result.inputDigest!=text::fingerprint(input))return;
    mark("fingerprint");
    const bool crewSort=crewCalendar->isSortingEnabled(),timeSort=timeline->isSortingEnabled();
    crewCalendar->setSortingEnabled(false);
    timeline->setSortingEnabled(false);
    auto restore=qScopeGuard([&]{
        crewCalendar->setSortingEnabled(crewSort);
        timeline->setSortingEnabled(timeSort);
    });
    crewCalendar->clear();

    QMap<QString,QJsonObject> evidence;
    for(const auto &entry:view.report["tasks"].toArray()){
        const auto row=entry.toObject();
        evidence.insert(row["id"].toString(),row);
    }
    for(const auto &a:input.model.tasks){
        auto *item=taskRows[a.id];
        if(!item)continue;
        item->setData(0,Qt::UserRole+20,evidence.value(text::activityId(a)));
        auto span=result.dates.value(a.id);
        item->setText(3,text::timestamp(span.start));
        item->setText(4,text::timestamp(span.finish));
        item->setData(3,Qt::UserRole+1,span.start);
        item->setData(4,Qt::UserRole+1,span.finish);
        item->setText(5,result.pending.value(a.id,result.reasons.value(a.id)));
        item->setData(5,Qt::UserRole+1,item->text(5));
        if(a.execution.status==ExecutionStatus::Completed && a.execution.actualWorkIntervals.isEmpty())
            item->setText(5,item->text(5)+" 实际工作区间未记录");
        bool summary=item->childCount()>0;
        QString detail,actualDetail,remainingDetail;
        auto effective=a;
        if(result.effectiveMethods.contains(a.id)){
            const auto v=result.effectiveMethods.value(a.id);
            effective.trade=v.trade;
            if(a.production.mode==DurationMode::Fixed)effective.durationMinutes=v.minutes;
            else{effective.production.unitsPerCrewHour=v.productivity;effective.production.efficiency=v.efficiency;}
            item->setText(7,v.trade);
        }
        item->setText(2,formatTaskDuration(effective,&result,summary,&detail));
        item->setToolTip(1,item->text(1)+"\n"+detail);item->setToolTip(2,detail);
        item->setText(16,summary?QStringLiteral("—"):formatActualDuration(a,&actualDetail));
        item->setToolTip(16,summary?QStringLiteral("汇总任务不单独显示实际历时"):actualDetail);
        item->setText(17,summary?QStringLiteral("—"):formatRemainingDuration(effective,&result,&remainingDetail));
        item->setToolTip(17,summary?QStringLiteral("汇总任务不单独显示预计剩余"):remainingDetail);
        if(!summary){
            item->setData(2,Qt::UserRole+1,plannedDurationSortKey(effective,summary));
            double remainingKey=-1;
            if(result.remainingMinutes.contains(a.id))remainingKey=result.remainingMinutes[a.id];
            else if(a.execution.remainingDurationMinutes)remainingKey=*a.execution.remainingDurationMinutes;
            item->setData(17,Qt::UserRole+1,remainingKey);
            item->setData(16,Qt::UserRole+1,a.execution.actualStart.isValid() && a.execution.actualFinish.isValid()?double(a.execution.actualStart.secsTo(a.execution.actualFinish)):-1.0);
        }
        if(a.execution.actualCrewId)for(const auto &part:a.execution.actualWorkIntervals)
            new QTreeWidgetItem(crewCalendar,{"C"+QString::number(*a.execution.actualCrewId),a.name,text::timestamp(part.start),text::timestamp(part.finish),"实际"});
        if(result.crewAssignments.contains(a.id)){
            auto crew="C"+QString::number(result.crewAssignments[a.id]);
            item->setText(10,crew);
            item->setData(10,Qt::UserRole+1,crew);
            for(const auto &part:result.productiveIntervals.value(a.id))
                new QTreeWidgetItem(crewCalendar,{crew,a.name,text::timestamp(part.start),text::timestamp(part.finish),"排程"});
        }
    }

    mark("tasks+crew");
    timeline->clear();
    for(const auto &e:result.timeline){
        QString quantity=e.quantity?QString::number(*e.quantity,'g',16)+" "+e.unit:QString();
        if(e.state)quantity+=*e.state?" 是":" 否";
        new QTreeWidgetItem(timeline,{text::timestamp(e.time),e.kind,e.source,QString::number(e.entityId),
            QString::number(e.taskId),quantity});
    }
    for(auto [id,issues]:result.conflicts.asKeyValueRange())for(const auto &issue:issues){
        QStringList blockers;
        for(auto other:issue.blockers)blockers<<QString::number(other);
        auto details=blockers.empty()?QString():"阻塞任务 "+blockers.join("、");
        if(issue.required)details+=" 需要 "+QString::number(*issue.required);
        if(issue.available)details+=" 可用 "+QString::number(*issue.available);
        new QTreeWidgetItem(timeline,{text::timestamp(issue.window.start),issue.code,issue.source,
            QString::number(issue.resourceId?issue.resourceId:issue.materialId),QString::number(id),details});
    }
    crewCalendar->setSortingEnabled(crewSort);
    timeline->setSortingEnabled(timeSort);
    restore.dismiss();
    timelineFilter->textChanged(timelineFilter->text());
    if(crewCalendar->topLevelItemCount()){
        crewCalendar->sortItems(2,Qt::AscendingOrder);
        crewMonth->setSelectedDate(QDate::fromString(crewCalendar->topLevelItem(0)->text(2).left(10),Qt::ISODate));
    }
    filterIntervals();
    int order=0;
    for(const auto &row:prepared.rows())if(auto *task=taskRows.value(row.id)){
        task->chartOrder=++order;
        task->setText(TaskItem::PlanColumn,QString::number(order));
    }
    auto scroll=rows->verticalScrollBar()->value();
    rows->sortItems(TaskItem::PlanColumn,Qt::AscendingOrder);
    rows->verticalScrollBar()->setValue(scroll);
    mark("timeline+sort");
    chartPages.publish(std::move(prepared),gantt,network,single,currentPageContent());
    mark("visibleChart");
    for(auto *chart:QList<ChartView *>{gantt,network,single})chart->setEnabled(true);
    populateAnalysis(analysis,view.report,result);
    populateAnalysisPanels(controlChainTree,bottleneckTree,view.report,result);
    mark("analysis");
    current=result;
    scheduleEvidenceNote.clear();
    ++resultGeneration;
    updateProjectUsageSummary();
    updateActions();
    auto finish=result.isComplete()?result.objectives.finish:result.objectives.subsetFinish;
    QString label=result.isComplete()?"计划完工  ":"已排部分完成  ";
    label+=finish.isValid()?text::timestamp(finish):"—";
    if(result.isComplete() && result.objectives.lateDays)
        label+=QString("   延期 %1 天").arg(*result.objectives.lateDays);
    finishCard->setText(label);
    finishCard->setToolTip(label);
    state->setText(result.isComplete()?"完整方案":QString("部分方案 · %1 项待排").arg(result.pendingTaskIds.size()));
    const bool budget=QStringList{"timeout","candidate_limit","iteration_limit","horizon_limit"}.contains(result.termination);
    if(result.combinations){
        const auto summary=QString("施工方式 · 已试 %1 种组合 · %2").arg(result.combinations)
            .arg(budget?"预算内最佳已验证方案":"按项目目标比较");
        state->setToolTip(summary);finishCard->setToolTip(label+"\n"+summary);
    }else state->setToolTip({});
    statusBar()->showMessage(budget?"搜索预算已耗尽 · "+result.termination:result.termination);
    emit scheduleFinished();
}
void PflWindow::resultDialog(bool save){
    if(path.isEmpty() || (save && !current))return;
    auto before=context();
    auto target=save?QFileDialog::getSaveFileName(this,"保存结果",path+".result.json","JSON (*.json)"):
                     QFileDialog::getOpenFileName(this,"打开结果",path+".result.json","JSON (*.json)");
    if(target.isEmpty() || before!=context() || QFileInfo(target)==QFileInfo(path))return;
    try{
        if(save){
            if(!current)return;
            QSaveFile file(target);
            auto bytes=text::resultFile(*current,path);
            if(!file.open(QIODevice::WriteOnly) || file.write(bytes)!=bytes.size() || !file.commit())
                QMessageBox::warning(this,"保存失败",file.errorString());
        }else{
            request(std::nullopt,target);
        }
    }catch(const std::exception &e){QMessageBox::warning(this,"结果文件",QString::fromUtf8(e.what()));}
}
void PflWindow::solve(){request(std::nullopt);}
QJsonObject PflWindow::currentResultSignature() const{
    QJsonObject out;
    if(!current)return out;
    auto spanJson=[](const Span &s){return QString("%1→%2").arg(text::timestamp(s.start),text::timestamp(s.finish));};
    QJsonObject dates;
    for(auto [id,s]:current->dates.asKeyValueRange())dates[QString::number(id)]=spanJson(s);
    out["dates"]=dates;
    out["valid"]=currentResultValid();
    out["complete"]=current->isComplete();
    QJsonObject pending;
    for(auto [id,why]:current->pending.asKeyValueRange())pending[QString::number(id)]=why;
    out["pending"]=pending;
    QJsonObject assignments;
    for(auto [id,crew]:current->crewAssignments.asKeyValueRange())assignments[QString::number(id)]=crew;
    out["crewAssignments"]=assignments;
    QJsonObject occupancy;
    for(auto [id,byRes]:current->occupancy.asKeyValueRange()){
        QJsonObject res;
        for(auto [rid,spans]:byRes.asKeyValueRange()){
            QStringList list;for(const auto &s:spans)list<<spanJson(s);
            res[QString::number(rid)]=list.join(";");
        }
        occupancy[QString::number(id)]=res;
    }
    out["occupancy"]=occupancy;
    QJsonObject reservations;
    for(auto [id,byMat]:current->reservations.asKeyValueRange()){
        QJsonObject mat;
        for(auto [mid,qty]:byMat.asKeyValueRange())mat[QString::number(mid)]=qty;
        reservations[QString::number(id)]=mat;
    }
    out["reservations"]=reservations;
    QJsonObject remaining;
    for(auto [id,m]:current->remainingMinutes.asKeyValueRange())remaining[QString::number(id)]=m;
    out["remainingMinutes"]=remaining;
    QVector<int> pendingSorted;
    for(int id:current->pendingTaskIds)pendingSorted.append(id);
    std::sort(pendingSorted.begin(),pendingSorted.end());
    QJsonArray pendingIds;
    for(int id:pendingSorted)pendingIds.append(id);
    out["pendingTaskIds"]=pendingIds;
    return out;
}
void PflWindow::request(std::optional<ScheduleResult> existing,QString importPath){
    setPending(false);
    auto input=doc.snapshot();
    if(!input)return;
    ++counters.solveStarts;
    cancelAction->setEnabled(true);
    state->setText(existing || !importPath.isEmpty()?"准备展示…":"排程中…");
    state->setToolTip({});
    statusBar()->clearMessage();
    solver.submit({path,generation,doc.revision(),doc.bytes(),*input,existing,importPath},
        [this](const SolverProcess::Request &r,const ScheduleResult &result,const text::Presentation &view,QString error){
            if(generation!=r.generation || doc.revision()!=r.revision || path!=r.project ||
               text::sha256(doc.bytes())!=r.hash || text::fingerprint(*doc.snapshot())!=r.digest)return;
            cancelAction->setEnabled(false);
            if(error.isEmpty()){
                try{publish(r.input,result,view);return;}
                catch(const std::exception &e){error=QString::fromUtf8(e.what());}
            }
            state->setText(current?"本次失败 · 保留有效方案":"排程失败");
            statusBar()->showMessage(error);
            state->setToolTip(error.toHtmlEscaped());
            emit scheduleFailed(error);
        });
}
}
