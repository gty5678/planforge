#pragma once
#include "planforge/model.h"
#include "planforge/scheduler.h"
#include <QMap>
#include <QSet>
#include <QStringList>
#include <QTreeWidget>

namespace pf::text { struct Input; }

namespace pf::ui {
// Read-only display index: an explicit resource pool wins even when empty;
// otherwise task-bound resources are deduplicated by id with later entries winning.
QMap<int, pf::Resource> displayResourcePool(const pf::text::Input &input);
struct TaskColumnDef {
    int logical;
    QString key;
    QString title;
    bool defaultVisible;
};
const QVector<TaskColumnDef> &taskColumnDefs();
const TaskColumnDef *taskColumnByKey(const QString &key);

struct TaskColumnConfig {
    QStringList order;
    QSet<QString> visible;
    QMap<QString, int> widths;
};
TaskColumnConfig defaultTaskColumns();
TaskColumnConfig loadTaskColumns(const QString &preferenceKey);
void saveTaskColumns(const QString &preferenceKey, const TaskColumnConfig &config);
void applyTaskColumns(QTreeWidget *tree, const TaskColumnConfig &config);
void persistTaskColumns(QTreeWidget *tree, const QString &preferenceKey);
bool configureTaskColumns(QWidget *parent, QTreeWidget *tree, const QString &preferenceKey);

// Friendly, read-only duration projections. They never change PFL input.
QString formatDurationText(int minutes, pf::CalendarType calendar, int *outDays = nullptr);
QString formatTaskDuration(const pf::Activity &task, const ScheduleResult *result, bool summary, QString *detail = nullptr);
QString formatActualDuration(const pf::Activity &task, QString *detail = nullptr);
QString formatRemainingDuration(const pf::Activity &task, const ScheduleResult *result, QString *detail = nullptr);
// Numeric sort key for the task tree's planned-duration column; -1 means unknown/not applicable.
double plannedDurationSortKey(const pf::Activity &task, bool summary);
}
