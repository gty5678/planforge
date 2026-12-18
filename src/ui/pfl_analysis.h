#pragma once
#include "planforge/text/protocol.h"
#include <QJsonArray>
#include <QTreeWidget>
#include <QHeaderView>

namespace pf::ui {
void populateAnalysisPanels(QTreeWidget *chain,QTreeWidget *bottleneck,const QJsonObject &report,const ScheduleResult &result);
inline void populateAnalysis(QTreeWidget *tree,const QJsonObject &report,const ScheduleResult &result){
    tree->clear();
    tree->setUniformRowHeights(true);
    tree->header()->setResizeContentsPrecision(100);
    tree->setColumnCount(8);
    tree->setHeaderLabels({"结果与依据","值 / 任务","来源","资源 / 材料","阻塞任务","需要 / 可用","开始","结束"});
    tree->setAlternatingRowColors(true);
    auto fmt=[](QJsonValue v){return v.isNull() || v.isUndefined()?QString("不适用"):v.toVariant().toString();};
    auto metrics=report["objectives"].toObject();
    bool full=result.isComplete();
    auto *head=new QTreeWidgetItem(tree,{full?"完整方案 · 预计完工":"部分方案 · 已排部分完工",fmt(metrics[full?"forecast_finish":"scheduled_subset_finish"])});
    new QTreeWidgetItem(head,{"末级已排 / 待排（引擎口径）",QString("%1 / %2").arg(result.objectives.scheduled).arg(result.pendingTaskIds.size())});
    const QMap<QString,QString> labels{{"late_days","延期天数"},{"start_deviation_ms","开工偏差 ms"},
        {"finish_deviation_ms","完工偏差 ms"},{"crew_changes","班组变化"},{"crew_idle_ms","班组空闲 ms"},{"switches","切换次数"}};
    for(auto [key,title]:labels.asKeyValueRange())new QTreeWidgetItem(head,{title,fmt(metrics[key])});
    new QTreeWidgetItem(head,{"候选 / 已验证",QString("%1 / %2").arg(result.candidates).arg(result.verified),result.termination});
    new QTreeWidgetItem(head,{"选中候选",fmt(report["search"].toObject()["selected_candidate"]),result.search.fallbackReason});
    new QTreeWidgetItem(head,{"求解构建",result.producerBuild.isEmpty()?"未知（旧版）":result.producerBuild});
    new QTreeWidgetItem(head,{"展示构建",text::capabilities()["engine_build"].toString()});
    const auto scope=report["summary"];
    auto count=[&](QString key){return scope[key].isDouble()?fmt(scope[key]):QString("该版本未提供");};
    new QTreeWidgetItem(head,{"共享班组需求 / 末级任务（不含事件）",count("shared_crew_activity_count")+" / "+count("activity_count")});
    new QTreeWidgetItem(head,{"固定资源关联 / 末级任务（不含事件）",count("resource_activity_count")+" / "+count("activity_count")});
    new QTreeWidgetItem(head,{"材料种类 / 空间前提（含默认）",count("material_count")+" / "+count("space_rule_count")});
    auto coverage=[&](int defined,QString key){
        if(!scope[key].isDouble() || defined<0)return QString("该版本未提供");
        if(!defined)return QString("未建模");
        return scope[key].toInt()?QString("已关联 %1 / %2").arg(count(key),count("activity_count")):QString("已声明未关联");
    };
    new QTreeWidgetItem(head,{"材料需求 · 末级任务",coverage(scope["material_count"].toInt(-1),"material_activity_count")});
    new QTreeWidgetItem(head,{"模板生成关系",count("generated_dependency_count")});
    new QTreeWidgetItem(head,{"工程工作时段",scope["sessions"].isArray()?scope["sessions"].toVariant().toStringList().join("、"):QString("该版本未提供")});
    head->setExpanded(true);
    auto *pending=new QTreeWidgetItem(tree,{"待排原因","每项按主因计一次"});
    auto *chain=new QTreeWidgetItem(tree,{"控制链 · 绑定约束","未计算 CPM 时差"});
    auto *issues=new QTreeWidgetItem(tree,{"冲突与原因","按证据逐条显示"});
    auto *review=new QTreeWidgetItem(head,{"变更检查 · 历史偏好，不锁定日期","预测减基线（毫秒）"});
    QMap<QString,QTreeWidgetItem *> reasons;
    QSet<QString> members;
    for(auto v:report["control_chain"].toObject()["task_ids"].toArray())members.insert(v.toString());
    QMap<QString,int> counts;
    for(auto v:report["tasks"].toArray()){
        auto task=v.toObject();
        ++counts[task["kind"].toString()];
        auto id=task["id"].toString(),name=id+" "+task["name"].toString();
        auto attach=[&](QTreeWidgetItem *parent,QString label){
            auto *item=new QTreeWidgetItem(parent,{label,name,task["kind"].toString()});
            item->setData(0,Qt::UserRole,id);
            return item;
        };
        auto evidence=[&](QTreeWidgetItem *parent,QString key){
            for(auto entry:task[key].toArray()){
                auto c=entry.toObject(),window=c["window"].toObject();
                QStringList blockers;
                for(auto b:c["blocking_tasks"].toArray())blockers<<b.toString();
                auto resource=c["resource_id"].toString(c["space_id"].toString());
                auto *row=new QTreeWidgetItem(parent,{c["code"].toString(),name,c["source"].toString(),
                    resource.isEmpty()?c["material_id"].toString():resource,blockers.join("、"),
                    fmt(c["required"])+" / "+fmt(c["available"]),fmt(window["start"]),fmt(window["finish"])});
                row->setData(0,Qt::UserRole,id);
                row->setData(3,Qt::UserRole,resource);
            }
        };
        if(task["previous_plan"].isObject()){
            auto old=task.value("previous_plan"),next=task.value("forecast");
            auto *row=attach(review,"旧日期 → 新日期");
            row->setText(6,fmt(old["start"])+" → "+fmt(next["start"])+" ("+fmt(old["start_delta_ms"])+")");
            row->setText(7,fmt(old["finish"])+" → "+fmt(next["finish"])+" ("+fmt(old["finish_delta_ms"])+")");
        }
        if(task["pending"].toBool()){
            auto reason=task["pending_reason"].toString();
            if(reason.isEmpty())reason="未给出原因";
            auto *&bucket=reasons[reason];
            if(!bucket)bucket=new QTreeWidgetItem(pending,{reason});
            auto *row=attach(bucket,"待排");
            auto ids=[&](QString key){
                if(!task[key].isArray())return QString("该版本未提供");
                QStringList values;
                for(auto entry:task[key].toArray())values<<entry.toString();
                return values.join("、");
            };
            row->setText(4,"根因 "+ids("pending_roots")+"  影响 "+ids("downstream"));
            evidence(row,"conflicts");
            bucket->setText(1,QString::number(bucket->childCount()));
        }
        if(members.contains(id))evidence(attach(chain,"控制活动"),"driving_constraints");
        if(!task["reason"].toString().isEmpty())attach(issues,task["reason"].toString());
        evidence(issues,"conflicts");
    }
    new QTreeWidgetItem(head,{"活动 / 事件 / 汇总（全部）",QString("%1 / %2 / %3").arg(counts["activity"]).arg(counts["event"]).arg(counts["summary"])});
    pending->setExpanded(true);
    chain->setExpanded(true);
    for(int i=0;i<tree->columnCount();++i){
        tree->resizeColumnToContents(i);
        tree->setColumnWidth(i,std::clamp(tree->columnWidth(i),100,340));
    }
}
}
