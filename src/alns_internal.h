#pragma once
#include "engine_internal.h"
#include <algorithm>
#include <random>

namespace pf::engine {
struct ReplaySeed {
    Repair repair;
    QVector<int> order;
    bool grouped=true;
    QVector<Dependency> links; // private to this replay, never added to Compiled
};

// Rankings only break ties among ready leaves. The decoder retains the real DAG,
// event gates and actuals. Every proposal starts from the verified incumbent.
struct Neighborhoods {
    const WorkCalendar &calendar;
    std::mt19937 random;
    QVector<int> movable,flexible;
    QMap<int,QVector<int>> parents;
    QSet<int> equipment;
    const QMap<int,QVector<int>> &choices;
    Neighborhoods(const Compiled &g,const QMap<int,QVector<int>> &allowed,int seed)
        :calendar(g.model.calendar),random(seed),choices(allowed){
        for(const auto &r:g.resources)if(r.type==ResourceType::Equipment)equipment.insert(r.id);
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
    Repair propose(const QString &op,int stale,const ScheduleResult &base,const ReplaySeed &seed,QMap<int,int> &methods){
        auto change=seed.repair;
        auto order=seed.order;
        int count=std::max(1,int(movable.size()*(stale<32?10:stale<64?25:40)/100));
        QVector<int> pool;
        if(op=="chain"){
            // Approximate driving chain via latest-finishing real predecessors.
            auto latest=[&](const QVector<int> &ids){
                return *std::max_element(ids.begin(),ids.end(),[&](int a,int b){
                    return base.dates.value(a).finish<base.dates.value(b).finish;
                });
            };
            int id=latest(movable);
            for(qsizetype depth=0;depth<movable.size();++depth){
                calendar.poll();
                if(movable.contains(id))pool.append(id);
                if(parents.value(id).isEmpty())break;
                id=latest(parents.value(id));
            }
        }else if(op=="capacity"){
            for(auto [id,list]:base.conflicts.asKeyValueRange())
                for(const auto &c:list)if(c.code=="CAPACITY" && movable.contains(id)){
                    pool.append(id);
                    for(int other:c.blockers)if(movable.contains(other))pool.append(other);
                }
            if(pool.isEmpty()){
                // Select a busy resource and its users in one contiguous time window.
                QMap<int,QVector<int>> users;
                for(int id:movable)for(int resource:base.occupancy.value(id).keys())users[resource].append(id);
                for(const auto &ids:std::as_const(users))if(ids.size()>pool.size())pool=ids;
                std::stable_sort(pool.begin(),pool.end(),[&](int a,int b){
                    return base.dates.value(a).start<base.dates.value(b).start;
                });
                if(pool.size()>count)pool=pool.mid(pick(pool.size()-count+1),count);
            }
        }else if(op=="mode"){
            pool=flexible;
            if(count>1 && !pool.isEmpty()){
                int anchor=pool[pick(pool.size())];
                QVector<int> related;
                const auto occupied=base.occupancy.value(anchor);
                for(int id:flexible){
                    if(id==anchor)continue;
                    bool shared=parents.value(anchor).contains(id) || parents.value(id).contains(anchor);
                    for(int r:base.occupancy.value(id).keys())
                        if(equipment.contains(r) && occupied.contains(r))shared=true;
                    if(shared)related.append(id);
                }
                if(!related.isEmpty()){
                    pool={anchor};
                    while(!related.isEmpty() && pool.size()<count)
                        pool.append(related.takeAt(pick(related.size())));
                }
            }
        }else if(op=="crew"){
            for(int id:movable)if(base.crewAssignments.contains(id))pool.append(id);
        }
        if(pool.isEmpty())pool=movable;
        change.unresolved.clear(); // rollback decisions are replay-specific
        change.moved.clear();
        auto &moved=change.moved;
        while(!pool.isEmpty() && moved.size()<count){
            calendar.poll();
            int id=pool.takeAt(pick(pool.size()));
            if(moved.contains(id))continue;
            moved.append(id);
            change.avoidCrew.remove(id);
            change.promote.removeAll(id);
            if(op=="mode"){
                auto alternatives=choices.value(id);
                alternatives.removeAll(methods.value(id));
                if(!alternatives.isEmpty())methods[id]=alternatives[pick(alternatives.size())];
            }
            if((op=="crew" || op=="mode") && base.crewAssignments.contains(id))
                change.softAvoid[id]=base.crewAssignments.value(id);
        }
        // Reinsert one at a time inside the interval allowed by the real DAG
        // and any winning temporary barriers. Information hints stay in serial.
        for(int id:moved){
            calendar.poll();
            auto original=order.indexOf(id);
            order.removeAt(original);
            qsizetype low=0,high=order.size();
            for(const auto &d:seed.links){
                if(d.successor==id)low=std::max(low,order.indexOf(d.predecessor)+1);
                if(d.predecessor==id)high=std::min(high,order.indexOf(d.successor));
            }
            if(op=="chain")high=low+(high-low)/4;
            auto position=low+pick(high-low+1);
            if(position==original && high>low)position=position==high?low:position+1;
            order.insert(position,id);
        }
        std::sort(moved.begin(),moved.end());
        change.rule=ReadyRule::Neighborhood;
        change.rank.clear();
        for(qsizetype i=0;i<order.size();++i)change.rank[order[i]]=double(i);
        return change;
    }
};
}
