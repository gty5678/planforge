#include "task_dialog.h"
#include "planforge/database.h"
#include <stdexcept>

TaskDialog::TaskDialog(const pf::Database &db,pf::Activity task,QWidget *parent,bool lockParent)
    :TaskDialog(Options{db.tasks(),db.resources(),db.trades(),db.processTemplates(),
                        task.id?db.descendantIds(task.id):QVector<int>{},
                        db.projectSettings().calendar(db.calendarExceptionMap()).sessions.first().first,
                        task.id && db.isWorkfaceSplitSummary(task.id)},task,parent,lockParent) {}

std::optional<int> createOperationTask(pf::Database &database,const pf::ProcessTemplate &operation,
                                       std::optional<int> parentId,QWidget *parent) {
    pf::Activity task;
    task.name=operation.name;
    task.trade=operation.defaultTrade;
    task.processTemplateId=operation.id;
    task.parentId=parentId;
    TaskDialog dialog(database,task,parent);
    dialog.setWindowTitle(QStringLiteral("创建工序任务"));
    if(dialog.exec()!=QDialog::Accepted) return std::nullopt;
    task=dialog.task();
    if(task.parentId) {
        for(const auto &relation:database.dependencies())
            if(relation.predecessor==*task.parentId || relation.successor==*task.parentId)
                throw std::invalid_argument("所选上级任务已参与关系，请先调整关系");
    }
    return database.addTask(task,dialog.resourceIds());
}
