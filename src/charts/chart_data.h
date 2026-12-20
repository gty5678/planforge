#pragma once
#include "planforge/project_settings.h"
#include "planforge/scheduler.h"
#include <QColor>

struct ChartProject {
    QVector<pf::Activity> tasks;
    QVector<pf::Dependency> dependencies;
    pf::ScheduleResult schedule;
    pf::ProjectSettings settings;
    QMap<QDate,bool> calendarExceptions;
    QMap<QString,QString> tradeColors;
    std::optional<pf::WorkCalendar> effectiveCalendar;
    std::optional<double> dailyLimit;
    QMap<int,pf::Resource> resourcePool;
};
struct ChartRow {int id;int depth;bool summary;QColor color;int descendants;};
class ChartData {
public:
    ChartProject project;
    pf::WorkCalendar calendar;
    pf::CriticalPathResult critical;
    QMap<int,pf::Activity> tasks;
    QMap<int,QVector<pf::Span>> productiveIntervals;
    void setPreparedProject(const ChartProject &,const pf::CriticalPathResult &);
    void setProject(const ChartProject &project);
    QVector<int> childIds(std::optional<int> parent = std::nullopt) const { return children_.value(parent); }
    QVector<ChartRow> rows(const QSet<int> &collapsed = {},std::optional<int> maxDepth = std::nullopt,const QSet<int> &expanded = {}) const;
    QPair<QDate,QDate> dateRange(const QVector<int> &ids) const;
private:
    void indexProject(const ChartProject &);
    void orderChildren();
    QMap<std::optional<int>,QVector<int>> children_;
    QMap<int,QSet<QString>> trades_;
    QMap<int,int> descendantCounts_;
};
