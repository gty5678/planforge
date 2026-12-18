#pragma once
#include "planforge/text/protocol.h"
#include <QJsonArray>
#include <QTreeWidget>
#include <QHeaderView>
#include <QDateEdit>
#include <QLineEdit>
#include <QCheckBox>
#include <QHBoxLayout>

namespace pf::ui {
inline const QMap<QString,QString> scopeNames{{"crew","共享班组"},{"resource","固定资源"},{"space","作业面"},
    {"material","材料"},{"event","事件"},{"time","时间条件"}};
inline const QMap<QString,QString> scopeStates{{"absent","未建模"},{"unlinked","已声明未关联"},{"linked","已关联"},
    {"binding","本次绑定"},{"blocked","待排或冲突"},{"unknown","限制未知"}};
inline QString offsetLabel(QJsonValue value){
    if(value.isUndefined())return "该版本未提供";
    if(!value.isDouble())return "不可计算";
    auto ms=value.toInteger();
    if(!ms)return "不变";
    auto minutes=qAbs(ms)/60000;
    return QString("%1 %2 天 %3 小时 %4 分钟").arg(ms<0?"提前":"推迟").arg(minutes/1440).arg(minutes/60%24).arg(minutes%60)
        +(ms%60000?QString(" %1 秒").arg(qAbs(ms%60000)/1000.):QString());
}
inline void filterReview(QTreeWidget *tree){
    auto *panel=tree->parentWidget();
    auto *query=panel?panel->findChild<QLineEdit *>("reviewTask"):nullptr;
    if(!query || !tree->topLevelItemCount())return;
    auto from=panel->findChild<QDateEdit *>("reviewFrom"),to=panel->findChild<QDateEdit *>("reviewTo");
    bool changes=panel->findChild<QCheckBox *>("reviewChanges")->isChecked();
    auto *head=tree->topLevelItem(0);
    for(int i=0;i<head->childCount();++i){
        auto *group=head->child(i);
        if(group->data(0,Qt::UserRole)!="review")continue;
        int shown=0;
        for(int j=0;j<group->childCount();++j){
            auto *row=group->child(j);
            bool hide=!row->text(1).contains(query->text().trimmed(),Qt::CaseInsensitive)
                || (changes && !row->data(1,Qt::UserRole).toBool())
                || (from->date()!=from->minimumDate() && row->data(7,Qt::UserRole).toDate()<from->date())
                || (to->date()!=to->minimumDate() && row->data(6,Qt::UserRole).toDate()>to->date());
            row->setHidden(hide);
            if(!hide)++shown;
        }
        group->setText(1,group->childCount()?QString("预测减基线 · %1 / %2").arg(shown).arg(group->childCount()):"无基线或该版本未提供");
    }
}
inline QLayout *reviewControls(QTreeWidget *tree){
    auto *layout=new QHBoxLayout;
    auto *query=new QLineEdit;
    query->setObjectName("reviewTask");query->setPlaceholderText("变更检查 · 任务编号或名称");
    layout->addWidget(query);
    auto update=[tree]{filterReview(tree);};
    QObject::connect(query,&QLineEdit::textChanged,tree,update);
    for(QString key:{"reviewFrom","reviewTo"}){
        auto *date=new QDateEdit;
        date->setObjectName(key);date->setCalendarPopup(true);
        date->setDisplayFormat("yyyy-MM-dd");
        date->setSpecialValueText(key=="reviewFrom"?"基线起日不限":"基线止日不限");
        date->setDate(date->minimumDate());
        layout->addWidget(date);
        QObject::connect(date,&QDateEdit::dateChanged,tree,update);
    }
    auto *only=new QCheckBox("仅看变化");
    only->setObjectName("reviewChanges");layout->addWidget(only);
    QObject::connect(only,&QCheckBox::toggled,tree,update);
    return layout;
}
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
    auto *ranges=new QTreeWidgetItem(head,{"计算范围 · 末级任务，不含事件","对象数 / 关联任务 / 绑定任务 / 冲突任务"});
    for(auto [key,label]:scopeNames.asKeyValueRange()){
        const auto group=scope["scope"][key];
        if(!group.isObject()){new QTreeWidgetItem(ranges,{label,"该版本未提供"});continue;}
        const auto counts=QString("%1 / %2 / %3 / %4").arg(fmt(group["objects"]),fmt(group["linked"]),fmt(group["binding"]),fmt(group["blocked"]));
        auto *branch=new QTreeWidgetItem(ranges,{label,counts,group["linked"].toInt()?"已关联":group["objects"].toInt()?"已声明未关联":"未建模"});
        for(auto id:group["unused_ids"].toArray()){
            auto *unused=new QTreeWidgetItem(branch,{"未关联",id.toString(),{},id.toString()});
            unused->setData(3,Qt::UserRole,id.toString());
        }
    }
    head->setExpanded(true);
    auto *pending=new QTreeWidgetItem(tree,{"待排原因","每项按主因计一次"});
    auto *chain=new QTreeWidgetItem(tree,{"控制链 · 绑定约束","未计算 CPM 时差"});
    auto *issues=new QTreeWidgetItem(tree,{"冲突与原因","按证据逐条显示"});
    auto *review=new QTreeWidgetItem(head,{"变更检查 · 历史偏好，不锁定日期","预测减基线（毫秒）"});
    review->setData(0,Qt::UserRole,"review");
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
                row->setData(3,Qt::UserRole,resource.isEmpty()?c["material_id"].toString():resource);
            }
        };
        if(task["previous_plan"].isObject()){
            auto old=task.value("previous_plan"),next=task.value("forecast");
            auto *row=attach(review,"旧日期 → 新日期");
            auto start=old["start_delta_ms"],finish=old["finish_delta_ms"];
            row->setData(1,Qt::UserRole,!start.isDouble() || !finish.isDouble() || start.toInteger()!=0 || finish.toInteger()!=0);
            for(int col:{6,7}){
                auto key=col==6?"start":"finish";
                row->setData(col,Qt::UserRole,QDate::fromString(old[key].toString().left(10),Qt::ISODate));
                auto label=fmt(old[key])+" → "+(task["pending"].toBool()?"待排":fmt(next[key]))+" ("+offsetLabel(col==6?start:finish)+")";
                row->setText(col,label);row->setToolTip(col,label);
            }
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
    filterReview(tree);
    pending->setExpanded(true);
    chain->setExpanded(true);
    for(int i=0;i<tree->columnCount();++i){
        tree->resizeColumnToContents(i);
        tree->setColumnWidth(i,std::clamp(tree->columnWidth(i),100,340));
    }
}
}
