#pragma once
#include "engine_internal.h"
#include <algorithm>
#include <random>

namespace pf::engine {
// Rankings only break ties among ready leaves. The decoder retains the real DAG,
// event gates and actuals. Every proposal starts from the verified incumbent.
struct Neighborhoods {
    const WorkCalendar &calendar;
    std::mt19937 random;
    QVector<int> movable,flexible;
    QMap<int,QVector<int>> parents;
    const QMap<int,QVector<int>> &choices;
    Neighborhoods(const Compiled &g,const QMap<int,QVector<int>> &allowed,int seed)
        :calendar(g.model.calendar),random(seed),choices(allowed){
        for(int id:g.leafOrder){
            g.model.calendar.poll();
            const auto &a=g.byId[id];
            if(a.execution.actualStart.isValid() || a.execution.status==ExecutionStatus::Cancelled ||
               a.execution.status==ExecutionStatus::Completed || a.execution.status==ExecutionStatus::Suspended ||
               a.eventStatus==EventStatus::Occurred || a.eventStatus==EventStatus::Planned)continue;
            movable.append(id);
            if(choices.value(id).size()>1)flexible.append(id);
            for(const auto &d:g.incoming.value(id))parents[id].append(d.predecessor);
        }
    }
    int pick(qsizetype size){return int(random()%size);}
    Repair propose(const QString &op,int stale,const ScheduleResult &base,Repair change,QMap<int,int> &methods){
        auto order=movable;
        std::stable_sort(order.begin(),order.end(),[&](int a,int b){
            return std::pair(-change.promote.lastIndexOf(a),change.rank.value(a))<
                   std::pair(-change.promote.lastIndexOf(b),change.rank.value(b));
        });
        int count=std::max(1,int(order.size()*(stale<32?10:stale<64?25:40)/100));
        QVector<int> pool;
        if(op=="chain"){
            // Approximate driving chain via latest-finishing real predecessors.
            auto latest=[&](const QVector<int> &ids){
                return *std::max_element(ids.begin(),ids.end(),[&](int a,int b){
                    return base.dates.value(a).finish<base.dates.value(b).finish;
                });
            };
            int id=latest(order);
            for(qsizetype depth=0;depth<movable.size();++depth){
                calendar.poll();
                if(order.contains(id))pool.append(id);
                if(parents.value(id).isEmpty())break;
                id=latest(parents.value(id));
            }
        }else if(op=="capacity"){
            for(auto [id,list]:base.conflicts.asKeyValueRange())
                for(const auto &c:list)if(c.code=="CAPACITY" && order.contains(id)){
                    pool.append(id);
                    for(int other:c.blockers)if(order.contains(other))pool.append(other);
                }
            if(pool.isEmpty()){
                // Select a busy resource and its users in one contiguous time window.
                QMap<int,QVector<int>> users;
                for(int id:order)for(int resource:base.occupancy.value(id).keys())users[resource].append(id);
                for(const auto &ids:std::as_const(users))if(ids.size()>pool.size())pool=ids;
                std::stable_sort(pool.begin(),pool.end(),[&](int a,int b){
                    return base.dates.value(a).start<base.dates.value(b).start;
                });
                if(pool.size()>count)pool=pool.mid(pick(pool.size()-count+1),count);
            }
        }else if(op=="mode")pool=flexible;
        else if(op=="crew"){
            for(int id:order)if(base.crewAssignments.contains(id))pool.append(id);
        }
        if(pool.isEmpty())pool=order;
        change.unresolved.clear(); // rollback decisions are replay-specific
        change.softAvoid.insert(change.avoidCrew);
        change.avoidCrew.clear();
        QVector<int> moved;
        while(!pool.isEmpty() && moved.size()<count){
            calendar.poll();
            int id=pool.takeAt(pick(pool.size()));
            if(moved.contains(id))continue;
            moved.append(id);
            order.removeOne(id);
            change.promote.removeAll(id);
            if(op=="mode"){
                auto alternatives=choices.value(id);
                alternatives.removeAll(methods.value(id));
                if(!alternatives.isEmpty())methods[id]=alternatives[pick(alternatives.size())];
            }
            if((op=="crew" || op=="mode") && base.crewAssignments.contains(id))
                change.softAvoid[id]=base.crewAssignments.value(id);
        }
        for(int id:moved)order.insert(op=="chain"?pick(1+order.size()/4):pick(order.size()+1),id);
        change.rule=ReadyRule::Neighborhood;
        change.rank.clear();
        for(qsizetype i=0;i<order.size();++i)change.rank[order[i]]=double(i);
        return change;
    }
};
}
