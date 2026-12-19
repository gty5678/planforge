#include "pfl_display.h"
#include "pfl_form_p.h"
#include "planforge/text/pfl.h"
#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>
#include <cmath>

namespace pf::ui {
QMap<int, Resource> displayResourcePool(const text::Input &input){
    QMap<int, Resource> pool;
    if(input.model.availableResources)
        for(const auto &resource:*input.model.availableResources)pool[resource.id]=resource;
    else
        for(const auto &activity:input.model.tasks)
            for(const auto &resource:activity.resources)pool[resource.id]=resource;
    return pool;
}
const QVector<TaskColumnDef> &taskColumnDefs(){
    static const QVector<TaskColumnDef> defs={
        {0,"id",QStringLiteral("编号"),false},
        {1,"name",QStringLiteral("任务名称"),true},
        {2,"duration",QStringLiteral("工期"),true},
        {3,"start",QStringLiteral("开始"),true},
        {4,"finish",QStringLiteral("完成"),true},
        {5,"reason",QStringLiteral("原因"),false},
        {6,"type",QStringLiteral("类型"),false},
        {7,"trade",QStringLiteral("工种"),true},
        {8,"noise",QStringLiteral("噪音"),false},
        {9,"notes",QStringLiteral("备注"),false},
        {10,"crew",QStringLiteral("班组"),false},
        {11,"process",QStringLiteral("工序"),false},
        {12,"status",QStringLiteral("状态"),true},
        {13,"earliest",QStringLiteral("约束开始"),false},
        {14,"spaces",QStringLiteral("作业面/通行"),false},
        {15,"resources",QStringLiteral("占用资源"),false},
        {16,"actualDuration",QStringLiteral("实际历时"),false},
        {17,"remaining",QStringLiteral("预计剩余"),false},
        {18,"plan",QStringLiteral("计划顺序"),false}
    };
    return defs;
}
const TaskColumnDef *taskColumnByKey(const QString &key){
    for(const auto &def:taskColumnDefs())if(def.key==key)return &def;
    return nullptr;
}
TaskColumnConfig defaultTaskColumns(){
    TaskColumnConfig config;
    for(const auto &def:taskColumnDefs()){
        config.order<<def.key;
        config.widths[def.key]=def.key=="name"?240:120;
        if(def.defaultVisible)config.visible.insert(def.key);
    }
    config.visible.insert("name");
    return config;
}
TaskColumnConfig loadTaskColumns(const QString &preferenceKey){
    auto config=defaultTaskColumns();
    QSettings settings;
    settings.beginGroup(preferenceKey+"taskColumns/v1");
    const auto order=settings.value("order").toStringList();
    const auto visible=settings.value("visible").toStringList();
    const auto widths=settings.value("widths").toMap();
    settings.endGroup();
    if(!order.isEmpty()){
        QStringList normalized;
        for(const auto &key:order)
            if(taskColumnByKey(key) && !normalized.contains(key))normalized<<key;
        // Old or partial configuration must never remove the required name column
        // or silently drop columns added by a newer version.
        for(const auto &def:taskColumnDefs())if(!normalized.contains(def.key))normalized<<def.key;
        config.order=normalized;
    }
    if(!visible.isEmpty() || settings.contains(preferenceKey+"taskColumns/v1/visible")){
        QSet<QString> restored;
        for(const auto &key:visible)if(taskColumnByKey(key))restored.insert(key);
        restored.insert("name");
        config.visible=restored;
    }
    for(auto it=widths.cbegin();it!=widths.cend();++it){
        auto *def=taskColumnByKey(it.key());
        bool ok=false;
        int width=it.value().toInt(&ok);
        if(def && ok && width>=24 && width<=4000)config.widths[def->key]=width;
    }
    return config;
}
void saveTaskColumns(const QString &preferenceKey,const TaskColumnConfig &config){
    QSettings settings;
    settings.beginGroup(preferenceKey+"taskColumns/v1");
    settings.setValue("order",config.order);
    settings.setValue("visible",config.visible.values());
    QVariantMap widths;
    for(auto [key,width]:config.widths.asKeyValueRange())widths.insert(key,width);
    settings.setValue("widths",widths);
    settings.endGroup();
}
void applyTaskColumns(QTreeWidget *tree,const TaskColumnConfig &config){
    if(!tree || tree->columnCount()!=taskColumnDefs().size())return;
    auto *header=tree->header();
    for(int visual=0;visual<config.order.size();++visual){
        auto *def=taskColumnByKey(config.order[visual]);
        if(!def || def->logical<0 || def->logical>=tree->columnCount())continue;
        int from=header->visualIndex(def->logical);
        if(from>=0 && from!=visual)header->moveSection(from,visual);
    }
    for(const auto &def:taskColumnDefs()){
        bool visible=config.visible.contains(def.key);
        if(def.key=="name")visible=true;
        header->setSectionHidden(def.logical,!visible);
    }
    for(auto it=config.widths.cbegin();it!=config.widths.cend();++it){
        if(auto *def=taskColumnByKey(it.key()))tree->setColumnWidth(def->logical,it.value());
    }
    header->setStretchLastSection(true);
}
void persistTaskColumns(QTreeWidget *tree,const QString &preferenceKey){
    if(!tree || tree->columnCount()!=taskColumnDefs().size())return;
    auto *header=tree->header();
    TaskColumnConfig config;
    config.widths=loadTaskColumns(preferenceKey).widths;
    for(int visual=0;visual<header->count();++visual){
        int logical=header->logicalIndex(visual);
        if(logical<0 || logical>=taskColumnDefs().size())continue;
        const auto &def=taskColumnDefs()[logical];
        config.order<<def.key;
        config.widths[def.key]=def.key=="name"?240:120;
        if(!header->isSectionHidden(logical) || def.key=="name")config.visible.insert(def.key);
        if(!header->isSectionHidden(logical))config.widths[def.key]=tree->columnWidth(logical);
    }
    config.visible.insert("name");
    saveTaskColumns(preferenceKey,config);
}
bool configureTaskColumns(QWidget *parent,QTreeWidget *tree,const QString &preferenceKey){
    auto current=loadTaskColumns(preferenceKey);
    QDialog dialog(parent);
    dialog.setObjectName("taskColumnsDialog");
    dialog.setWindowTitle("任务表列设置");
    auto *layout=new QVBoxLayout(&dialog);
    auto *hint=new QLabel("勾选要显示的列，使用“上移/下移”调整顺序。任务名称与关键选择列始终保留。");
    hint->setWordWrap(true);
    layout->addWidget(hint);
    auto *list=new QListWidget;
    list->setObjectName("columnList");
    list->setDragDropMode(QAbstractItemView::InternalMove);
    for(const auto &key:current.order){
        auto *def=taskColumnByKey(key);
        if(!def)continue;
        auto *item=new QListWidgetItem(def->title,list);
        item->setData(Qt::UserRole,def->key);
        item->setFlags(item->flags()|Qt::ItemIsUserCheckable|Qt::ItemIsDragEnabled);
        item->setCheckState(current.visible.contains(def->key) || def->key=="name"?Qt::Checked:Qt::Unchecked);
        if(def->key=="name")item->setFlags(item->flags()&~Qt::ItemIsUserCheckable);
    }
    layout->addWidget(list,1);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("应用列设置");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    bool resetWidths=false;
    auto *restore=buttons->addButton("恢复默认",QDialogButtonBox::ResetRole);
    restore->setObjectName("restoreDefaultColumns");
    auto *up=buttons->addButton("上移",QDialogButtonBox::ActionRole);
    auto *down=buttons->addButton("下移",QDialogButtonBox::ActionRole);
    up->setObjectName("columnUp");
    down->setObjectName("columnDown");
    layout->addWidget(buttons);
    auto move=[&](int delta){
        int row=list->currentRow();
        if(row<0 || row+delta<0 || row+delta>=list->count())return;
        auto *item=list->takeItem(row);
        list->insertItem(row+delta,item);
        list->setCurrentRow(row+delta);
    };
    QObject::connect(up,&QPushButton::clicked,&dialog,[&]{move(-1);});
    QObject::connect(down,&QPushButton::clicked,&dialog,[&]{move(1);});
    QObject::connect(restore,&QPushButton::clicked,&dialog,[&]{
        auto defs=defaultTaskColumns();
        resetWidths=true;
        hint->setText("应用后将恢复默认列顺序、可见性和宽度。");
        list->clear();
        for(const auto &key:defs.order){
            auto *def=taskColumnByKey(key);
            auto *item=new QListWidgetItem(def->title,list);
            item->setData(Qt::UserRole,def->key);
            item->setFlags(item->flags()|Qt::ItemIsUserCheckable|Qt::ItemIsDragEnabled);
            item->setCheckState(defs.visible.contains(def->key)||def->key=="name"?Qt::Checked:Qt::Unchecked);
            if(def->key=="name")item->setFlags(item->flags()&~Qt::ItemIsUserCheckable);
        }
    });
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        TaskColumnConfig next;
        for(int i=0;i<list->count();++i){
            auto *item=list->item(i);
            auto key=item->data(Qt::UserRole).toString();
            if(!taskColumnByKey(key))continue;
            next.order<<key;
            if(item->checkState()==Qt::Checked || key=="name")next.visible.insert(key);
        }
        // Persist current column widths together with visibility and order.
        next.widths=resetWidths?defaultTaskColumns().widths:current.widths;
        if(tree && !resetWidths)for(const auto &def:taskColumnDefs())
            if(!tree->isColumnHidden(def.logical))next.widths[def.key]=tree->columnWidth(def.logical);
        next.visible.insert("name");
        saveTaskColumns(preferenceKey,next);
        dialog.accept();
    });
    dialog.resize(430,520);
    return dialog.exec()==QDialog::Accepted;
}

QString formatDurationText(int minutes,pf::CalendarType calendar,int *outDays){
    if(outDays)*outDays=0;
    if(minutes<0)return QStringLiteral("未记录");
    if(minutes==0)return QStringLiteral("0 分钟");
    if(calendar==pf::CalendarType::Elapsed){
        int days=minutes/1440,remainder=minutes%1440,hours=remainder/60,mins=remainder%60;
        if(outDays)*outDays=days;
        QStringList parts;
        if(days)parts<<QString("%1 自然日").arg(days);
        if(hours)parts<<QString("%1 小时").arg(hours);
        if(mins)parts<<QString("%1 分钟").arg(mins);
        return parts.join(" ");
    }
    int days=minutes/480,remainder=minutes%480,hours=remainder/60,mins=remainder%60;
    if(outDays)*outDays=days;
    QStringList parts;
    if(days)parts<<QString("%1 工日").arg(days);
    if(hours)parts<<QString("%1 小时").arg(hours);
    if(mins)parts<<QString("%1 分钟").arg(mins);
    return parts.join(" ");
}
static pf::CalendarType effectiveCalendar(const pf::Activity &task){
    // Waiting/curing tasks always follow continuous elapsed time even when the
    // project working calendar is the default. This is a display rule only.
    return task.type==pf::ActivityType::Waiting?pf::CalendarType::Elapsed:task.calendar;
}
QString formatTaskDuration(const pf::Activity &task,const ScheduleResult *result,bool summary,QString *detail){
    QStringList lines;
    const auto calendar=effectiveCalendar(task);
    auto kind=calendar==pf::CalendarType::Elapsed?QStringLiteral("自然连续时间"):QStringLiteral("工作日历");
    if(summary){
        if(detail)*detail=QStringLiteral("汇总任务：工期与预测由下级任务汇总，不单独显示或推断叶节点工期");
        return QStringLiteral("—");
    }
    if(task.type==pf::ActivityType::Milestone){
        if(detail)*detail=QStringLiteral("事件/里程碑无工期（0 分钟）");
        return QStringLiteral("—");
    }
    if(task.type==pf::ActivityType::Waiting)
        kind=QStringLiteral("等待/养护按自然连续时间");
    QString text;
    if(usesProduction(task.production.mode)){
        try{
            const auto &p=task.production;
            lines<<(p.mode==pf::DurationMode::Estimate?"综合产量估算":"单班组产量");
            lines<<QStringLiteral("工程量 %1 %2；每有效小时产量 %3 %2；效率 %4")
                .arg(QString::number(p.quantity,'g',12),p.unit,QString::number(p.unitsPerCrewHour,'g',12),QString::number(p.efficiency,'g',12));
            auto forecast=pf::forecastMinutes(task);
            if(forecast){
                text=formatDurationText(*forecast,calendar);
                lines<<QStringLiteral("工期：%1（工程量驱动，%2 分钟）").arg(text).arg(*forecast);
                if(task.execution.remainingDurationMinutes)
                    lines<<QStringLiteral("预计剩余工期：%1（已记录剩余 %2 分钟）")
                        .arg(formatDurationText(*task.execution.remainingDurationMinutes,calendar)).arg(*task.execution.remainingDurationMinutes);
                else
                    lines<<QStringLiteral("预计剩余工期：%1（领域公式按工程量与生产率计算）").arg(text);
            }else{
                text=QStringLiteral("未计算");
                lines<<QStringLiteral("工期：未计算（剩余工程量为零或已开工但缺少完成量/剩余工期）");
            }
        }catch(const std::exception &e){
            text=QStringLiteral("未计算");
            lines<<QStringLiteral("工期：未计算（%1）").arg(QString::fromUtf8(e.what()));
        }
        lines<<QStringLiteral("计划工期输入：%1 分钟（工程量驱动模式下仅作占位，不当作预测工期）").arg(task.durationMinutes);
    }else{
        text=formatDurationText(task.durationMinutes,calendar);
        lines<<QStringLiteral("计划工期：%1（%2 分钟，%3）").arg(text).arg(task.durationMinutes).arg(kind);
    }
    if(result && result->remainingMinutes.contains(task.id) && !task.execution.remainingDurationMinutes){
        const int remaining=result->remainingMinutes[task.id];
        lines<<QStringLiteral("有效结果预计剩余：%1（%2 分钟）").arg(formatDurationText(remaining,calendar)).arg(remaining);
    }else if(!task.execution.remainingDurationMinutes && task.execution.status==pf::ExecutionStatus::InProgress){
        lines<<QStringLiteral("预计剩余工期：未记录");
    }
    if(detail)*detail=lines.join("\n");
    return text;
}
QString formatActualDuration(const pf::Activity &task,QString *detail){
    const auto &exec=task.execution;
    const bool recorded=exec.actualStart.isValid() && exec.actualFinish.isValid();
    if(!recorded){
        if(detail)*detail=exec.actualStart.isValid()?QStringLiteral("实际历时：未记录（只有实际开始，尚无实际完成）"):QStringLiteral("实际历时：未记录（没有实际起止记录，不能由计划日期推断）");
        return QStringLiteral("未记录");
    }
    qint64 seconds=exec.actualStart.secsTo(exec.actualFinish);
    int minutes=int(seconds/60);
    QString text=formatDurationText(minutes,pf::CalendarType::Elapsed);
    if(detail)*detail=QStringLiteral("实际历时：%1（实际 %2 → %3，%4 分钟）")
        .arg(text,text::timestamp(exec.actualStart),text::timestamp(exec.actualFinish)).arg(minutes);
    return text;
}
QString formatRemainingDuration(const pf::Activity &task,const ScheduleResult *result,QString *detail){
    if(task.type==pf::ActivityType::Milestone){if(detail)*detail=QStringLiteral("事件无剩余工期");return QStringLiteral("—");}
    if(task.execution.status==pf::ExecutionStatus::Completed){if(detail)*detail=QStringLiteral("已完成，无剩余工期");return QStringLiteral("—");}
    if(task.execution.status==pf::ExecutionStatus::Cancelled){if(detail)*detail=QStringLiteral("已取消，无剩余工期");return QStringLiteral("—");}
    const auto calendar=effectiveCalendar(task);
    if(task.execution.remainingDurationMinutes){
        int m=*task.execution.remainingDurationMinutes;
        if(detail)*detail=QStringLiteral("预计剩余工期：%1（显式记录剩余 %2 分钟）").arg(formatDurationText(m,calendar)).arg(m);
        return formatDurationText(m,calendar);
    }
    if(result && result->remainingMinutes.contains(task.id)){
        int m=result->remainingMinutes[task.id];
        if(detail)*detail=QStringLiteral("预计剩余工期：%1（有效排程结果，%2 分钟）").arg(formatDurationText(m,calendar)).arg(m);
        return formatDurationText(m,calendar);
    }
    if(usesProduction(task.production.mode)){
        try{
            auto forecast=pf::forecastMinutes(task);
            if(forecast){if(detail)*detail=QStringLiteral("预计剩余工期：%1（工程量公式，%2 分钟）").arg(formatDurationText(*forecast,calendar)).arg(*forecast);return formatDurationText(*forecast,calendar);}
        }catch(const std::exception &){ }
    }
    if(task.execution.actualStart.isValid()){
        if(detail)*detail=QStringLiteral("预计剩余工期：未记录（已开工但无剩余记录或有效排程结果）");
        return QStringLiteral("未记录");
    }
    if(detail)*detail=QStringLiteral("预计剩余工期：未计算（尚未开始且没有有效排程结果）");
    return QStringLiteral("未计算");
}
double plannedDurationSortKey(const pf::Activity &task,bool summary){
    if(summary || task.type==pf::ActivityType::Milestone)return -1;
    if(usesProduction(task.production.mode)){
        try{auto forecast=pf::forecastMinutes(task);if(forecast)return double(*forecast);}catch(const std::exception &){ }
        return -1;
    }
    return double(task.durationMinutes);
}
}
