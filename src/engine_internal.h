#pragma once
#include "planforge/scheduler.h"

namespace pf::engine {
using Edges=QMap<int,QVector<int>>;
enum class ReadyRule { Legacy, Tail, Slack, Successors, Scarcity, Shortest, Longest, Neighborhood };
struct Repair {
    QVector<int> promote;
    QMap<int,int> avoidCrew;
    QSet<int> unresolved;
    ReadyRule rule=ReadyRule::Legacy;
    QMap<int,double> rank{};
    QMap<int,int> softAvoid{};
    QVector<int> moved{};
};

// Compiled once from normalized inputs. Heuristic ordering edges are private
// to each serial pass and never enter this graph or independent verification.
struct Compiled {
    ScheduleModel model;
    SiteConditions site;
    QMap<int,Activity> byId;
    Edges children,outgoing;
    QSet<int> leaves;
    QVector<int> leafOrder;
    QMap<int,Resource> resources;
    QMap<int,QVector<Dependency>> incoming;
    QMap<int,QVector<SpaceRule>> spaceNeeds;
    QMap<int,QMap<int,double>> materialNeeds;
    explicit Compiled(const ScheduleModel &normalized);
};
bool reachable(const Edges &,int start,int target,const WorkCalendar *control=nullptr);
ScheduleResult serial(const Compiled &,const QVector<Dependency> &,const ScheduleOptions &,bool grouped,const Repair &,QVector<int> *decoded=nullptr);
ObjectiveValues evaluate(const Compiled &,const ScheduleOptions &,const ScheduleResult &);
bool better(const ScheduleResult &,const ScheduleResult &,OptimizationGoal);
int location(const Activity &);
void analyze(const Compiled &,const ScheduleOptions &,ScheduleResult &);
void summarizeWbs(const Compiled &,ScheduleResult &);
}
