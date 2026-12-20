#include <QIODevice>
#include "engine_profile.h"
#include <QDataStream>
#include "planforge/scheduler.h"
#include "search_rules.h"
#include "alns_internal.h"
#include <algorithm>
#include <QElapsedTimer>
#include <functional>
#include <limits>
#include <stdexcept>
#include <tuple>

namespace {
using namespace pf;
using namespace pf::engine;
struct CancelledCalculation {};
struct Limit {QString reason;};
struct DeferredRepair {Repair repair;};
struct Duplicate {};
void checkCancellation(const ScheduleOptions &options){
    if(options.cancelRequested && options.cancelRequested->load())throw CancelledCalculation{};
}
using Transitions=QMap<QPair<int,int>,int>;
Transitions groupTransitions(const ScheduleResult &result,const QMap<int,Activity> &tasks) {
    QMap<int,QVector<QPair<QDateTime,int>>> timelines;
    for (auto it=result.crewAssignments.cbegin();it!=result.crewAssignments.cend();++it) {
        if (!result.dates.contains(it.key())) continue;
        const auto &task=tasks[it.key()];
        timelines[it.value()].append({result.dates[it.key()].start,task.parentId.value_or(it.key())});
    }
    Transitions count;
    for (auto timeline:timelines) {
        std::sort(timeline.begin(),timeline.end());
        for (qsizetype i=1;i<timeline.size();++i) {
            int previous=timeline[i-1].second,current=timeline[i].second;
            if (previous==current) continue;
            ++count[qMakePair(std::min(previous,current),std::max(previous,current))];
        }
    }
    return count;
}
struct SearchBudget {
    const ScheduleOptions &options;
    const QElapsedTimer &timer;
    QDate horizon;
    int candidates=0,verified=0,valid=0;
    qint64 iterations=0,entries=0,bytes=0,dropped=0,searchNs=-1;
    QMap<int,CauseMap> history{};
    QSet<QByteArray> seen{};
    QMap<QString,OperatorStats> operators{};
    qint64 firstImprovement=-1;
    int duplicates=0;
    qint64 firstFeasible=-1;
    bool scoring=false;
    QString deferred{};
    void poll(QDate date={}){
        checkCancellation(options);
        if(searchNs>=0 || !deferred.isEmpty())return;
        try{
            charge(date);
        }catch(const Limit &limit){
            // Finish scoring a validated candidate before stopping the search.
            if(!scoring)throw;
            deferred=limit.reason;
        }
    }
    void charge(QDate date){
        if(date.isValid() && date>horizon)throw Limit{"horizon_limit"};
        if(iterations>=options.maxIterations)throw Limit{"iteration_limit"};
        ++iterations;
        checkTime();
    }
    void checkTime() const {
        if(options.timeoutMs && timer.nsecsElapsed()/1000000>=options.timeoutMs)throw Limit{"timeout"};
    }
    void begin(){
        poll();
        if(candidates>=options.maxCandidates)throw Limit{"candidate_limit"};
        ++candidates;
        if(options.progress)options.progress("candidate",candidates,verified);
    }
    void finalize(){
        checkCancellation(options);
        searchNs=timer.nsecsElapsed();
    }
    void remember(const CauseMap &causes,int limit){
        for(auto [id,list]:causes.asKeyValueRange())for(const auto &c:list){
            if((entries+dropped)%128==0)poll();
            const qint64 size=sizeof(c)+128+4*c.blockers.size()+2*(c.code.size()+c.source.size());
            if(candidates>limit || entries>=options.historyEntries || size>options.historyBytes-bytes){
                ++dropped;
                continue;
            }
            ++entries;
            bytes+=size;
            history[candidates][id].append(c);
        }
    }
};
struct CandidateSpec {
    const QMap<int,int> &methods;
    const QVector<Dependency> &links;
    OptimizationGoal goal;
    bool grouped;
    Repair repair;
};
struct CandidateEvaluator {
    const Compiled &graph;
    const ScheduleModel *original;
    SearchBudget &budget;
    ScheduleResult replay(const CandidateSpec &spec,QVector<int> *decoded){
        const bool portfolio=budget.options.profile!=SearchProfile::Legacy;
        auto settings=budget.options;
        settings.optimizationGoal=spec.goal;
        QByteArray key;
        if(profile || portfolio){
            QDataStream stream(&key,QIODevice::WriteOnly);
            stream<<spec.methods<<int(spec.goal)<<spec.grouped<<spec.repair.promote<<spec.repair.avoidCrew<<int(spec.repair.rule);
            if(spec.repair.rule==ReadyRule::Neighborhood)stream<<spec.repair.rank<<spec.repair.softAvoid<<spec.repair.moved;
            auto unresolved=spec.repair.unresolved.values();
            std::sort(unresolved.begin(),unresolved.end());
            stream<<unresolved;
            for(auto i=graph.model.dependencies.size();i<spec.links.size();++i)
                stream<<spec.links[i].predecessor<<spec.links[i].successor;
            if(portfolio){
                budget.poll();
                if(budget.seen.contains(key)){
                    ++budget.duplicates;
                    throw Duplicate{};
                }
                budget.seen.insert(key);
            }
        }
        budget.begin();
        if(profile)profile->specs.insert(key);
        return serial(graph,spec.links,settings,spec.grouped,spec.repair,decoded);
    }
    void verify(const CandidateSpec &spec,ScheduleResult &r){
        const auto &options=budget.options;
        {
            if(original)for(const auto &a:original->tasks){
                if(a.actualMethod)r.actualMethods[a.id]=a.actualMethod;
                if(a.methods.isEmpty() || !r.forecast.contains(a.id))continue;
                int id=spec.methods.value(a.id);
                r.methods[a.id]=id;
                const auto &task=graph.byId[a.id];
                r.effectiveMethods[a.id]={forecastMinutes(task).value_or(0),task.trade,
                    task.production.unitsPerCrewHour,task.production.efficiency};
                bool preferred=a.selection.policy==ModePolicy::Prefer && a.selection.method==id;
                if(preferred)++r.preferences;
                r.methodSources[a.id]=a.actualMethod?"actual":a.selection.policy==ModePolicy::Locked?"locked":preferred?"preferred":"auto";
                QString source=a.actualMethod?"实绩固定":a.selection.policy==ModePolicy::Locked?"用户锁定":preferred?"符合偏好":"按项目目标选择";
                r.reasons[a.id]+="；施工方式 "+a.methods[id].name+" (XM"+QString::number(id)+") · "+source;
            }
            Phase phase(&Profile::validation);
            SchedulingEngine::validate(original?*original:graph.model,options,r);
        }
        ++budget.verified;
        if(r.isComplete() && budget.firstFeasible<0)budget.firstFeasible=budget.timer.nsecsElapsed();
        if(options.profile!=SearchProfile::Legacy){
            static const QStringList names{"legacy","tail","slack","successors","scarcity","shortest","longest","alns"};
            r.search.readyRule=names.at(int(spec.repair.rule));
        }
        if(r.publishable())++budget.valid;
        r.search.strategy=spec.goal;
        r.search.selectedCandidate=budget.candidates;
        {
            Phase phase(&Profile::evaluation);
            budget.scoring=true;
            r.objectives=evaluate(graph,options,r);
            budget.scoring=false;
        }
        if(options.progress)options.progress("verified",budget.candidates,budget.verified);
    }
};
struct Search {
    const ScheduleModel &model;
    const ScheduleOptions &options;
    const Compiled graph;
    const QMap<int,Activity> &tasks=graph.byId;
    std::optional<SearchRules> analysis;
    std::optional<ScheduleResult> best;
    SearchBudget &budget;
    ReplaySeed winningSeed;
    bool firstPass=false;
    const ScheduleModel *original=nullptr;
    QMap<int,int> combination;
    std::function<void(const ScheduleResult &)> record;

    Search(const ScheduleModel &m,const ScheduleOptions &o,SearchBudget &b):model(m),options(o),graph(m),budget(b){}
    QDateTime fastest;
    QString fallbackReason;
    bool better(const ScheduleResult &a,const ScheduleResult &b) const {
        return engine::better(a,b,options.optimizationGoal);
    }
    // Each attempt replays the original facts into fresh calendars, allocations,
    // reservations and crew history. No mutable solver state survives a rollback.
    ScheduleResult attempt(const QVector<Dependency> &links,OptimizationGoal goal,bool grouped=true,Repair repair={}){
        CandidateSpec spec{combination,links,goal,grouped,std::move(repair)};
        CandidateEvaluator evaluator{graph,original,budget};
        for(;;){
            QVector<int> decoded;
            auto r=evaluator.replay(spec,options.profile==SearchProfile::Alns?&decoded:nullptr);
            bool rollback=false;
            for(auto [id,list]:std::as_const(r.conflicts).asKeyValueRange())for(const auto &conflict:list){
                if(conflict.code=="UNRESOLVED_RELEASE" && r.forecast.contains(id)){
                    spec.repair.unresolved.insert(id);rollback=true;
                }
            }
            budget.remember(r.conflicts,evidenceLimit);
            if(rollback && firstPass)throw DeferredRepair{std::move(spec.repair)};
            if(rollback)continue;
            evaluator.verify(spec,r);
            if(r.isComplete() && (!fastest.isValid() || r.objectives.finish<fastest))fastest=r.objectives.finish;
            if(!best || better(r,*best)){
                best=r;
                if(options.profile==SearchProfile::Alns)winningSeed={spec.repair,std::move(decoded),spec.grouped,spec.links};
            }
            if(record)record(r);
            checkCancellation(options);
            if(!budget.deferred.isEmpty())throw Limit{budget.deferred};
            budget.checkTime();
            return r;
        }
    }
    int evidenceLimit=std::numeric_limits<int>::max();
    void repairConflicts(const ScheduleResult &base,const Repair &previous,int depth){
        if(depth>=options.repairDepth || best->isComplete())return;
        QVector<int> pending=base.conflicts.keys();
        auto urgency=[&](int id){
            QDateTime end;
            for(const auto &c:base.conflicts.value(id))if(c.code=="RESOURCE_WINDOW" && c.window.finish.isValid())
                if(!end.isValid() || c.window.finish<end)end=c.window.finish;
            return std::tuple(!end.isValid(),end,-qint64(tasks[id].priority),id);
        };
        std::sort(pending.begin(),pending.end(),[&](int a,int b){return urgency(a)<urgency(b);});
        auto tryChange=[&](const Repair &change){
            fallbackReason="conflict_repair";
            try{
                auto r=attempt(model.dependencies,OptimizationGoal::Earliest,false,change);
                if(!best->isComplete())repairConflicts(r,change,depth+1);
            }catch(const Duplicate &){}
        };
        for(int id:pending){
            if(best->isComplete() || base.impossible.contains(id))continue;
            const auto list=base.conflicts.value(id);
            QVector<int> blockers;
            for(const auto &c:list)if(c.code=="CAPACITY" || c.code=="MATERIAL_SHORTAGE" || c.code=="SPACE_WINDOW")
                blockers+=c.blockers;
            if(blockers.isEmpty())continue;
            if(!previous.promote.contains(id)){
                Repair next=previous;
                next.promote.append(id);
                const auto task=tasks.value(id);
                for(const auto &r:task.resources)for(auto gate:{r.activationEventId,r.deactivationEventId})
                    if(gate && !next.promote.contains(*gate))next.promote.append(*gate);
                // Promote the real prerequisites as well, so that an urgent task
                // behind a gate can compete with initially ready activities.
                for(qsizetype i=previous.promote.size();i<next.promote.size();++i){
                    model.calendar.poll();
                    for(const auto &d:model.dependencies)
                        if(d.successor==next.promote[i] && !next.promote.contains(d.predecessor))next.promote.append(d.predecessor);
                }
                tryChange(next);
            }
            for(int other:blockers){
                if(best->isComplete())return;
                if(!base.crewAssignments.contains(other) || previous.avoidCrew.contains(other))continue;
                auto next=previous;next.avoidCrew[other]=base.crewAssignments[other];
                tryChange(next);
            }
        }
    }
    bool hasBaseline() const {
        return std::any_of(graph.leafOrder.cbegin(),graph.leafOrder.cend(),[&](int id){
            const auto &a=tasks[id];
            return a.execution.status!=ExecutionStatus::Cancelled && a.execution.status!=ExecutionStatus::Completed &&
                   a.eventStatus!=EventStatus::Occurred && (a.previousDates || (a.previousCrewId && a.needsSharedCrew()));
        });
    }
    void explore(const ScheduleResult &base){
        const auto &rules=analysis.emplace(graph,options,original!=nullptr);
        if(rules.route=="single_pass")return;
        const auto goal=options.optimizationGoal==OptimizationGoal::Stable && !hasBaseline()
            ?OptimizationGoal::Earliest:options.optimizationGoal;
        auto probe=[&](Repair change){
            try{attempt(model.dependencies,goal,true,change);}
            catch(const Duplicate &){}
        };
        auto rule=[&](ReadyRule key){
            Repair change;
            change.rule=key;
            change.rank=rules.ranks.value(key);
            if(!change.rank.isEmpty())probe(change);
        };
        rule(ReadyRule::Tail);
        auto pending=base.conflicts.keys();
        auto deadline=[&](int id){
            QDateTime end;
            for(const auto &c:base.conflicts.value(id))
                if(c.window.finish.isValid() && (!end.isValid() || c.window.finish<end))end=c.window.finish;
            return std::pair(!end.isValid(),end);
        };
        std::stable_sort(pending.begin(),pending.end(),[&](int a,int b){return deadline(a)<deadline(b);});
        auto promote=[&](int id){
            Repair change;
            change.promote.append(id);
            probe(change);
        };
        if(!pending.isEmpty())promote(pending.first());
        int alternatives=0;
        for(auto [id,crew]:base.crewAssignments.asKeyValueRange()){
            const auto &a=tasks[id];
            if(!a.needsSharedCrew() || a.execution.actualCrewId)continue;
            for(const auto &r:graph.resources){
                budget.poll();
                if(r.id!=crew && r.type==ResourceType::Crew && r.enabled && r.skills.contains(a.trade)){
                    Repair change;
                    change.avoidCrew[id]=crew;
                    probe(change);
                    ++alternatives;
                    break;
                }
            }
            if(alternatives>=3)break;
        }
        {
            for(auto key:{ReadyRule::Scarcity,ReadyRule::Slack,ReadyRule::Successors,ReadyRule::Shortest,ReadyRule::Longest})rule(key);
            for(int id:pending.mid(1,7))promote(id);
            auto ids=graph.leafOrder;
            const auto tails=rules.ranks.value(ReadyRule::Tail);
            std::stable_sort(ids.begin(),ids.end(),[&](int a,int b){return tails.value(a)<tails.value(b);});
            for(int id:ids.mid(0,8))if(tasks[id].needsSharedCrew() || !tasks[id].resources.isEmpty())promote(id);
        }
    }
    void optimize(const QVector<Dependency> &dependencies,int rounds=3){
        const auto goal=options.optimizationGoal;
        if(goal==OptimizationGoal::Stable){
            const bool baseline=hasBaseline();
            if(!baseline)fallbackReason="no_baseline";
            attempt(dependencies,baseline?goal:OptimizationGoal::Earliest);
            if(baseline){
                if(!best->isComplete())fallbackReason="incomplete";
                attempt(dependencies,OptimizationGoal::Earliest);
            }
            return;
        }
        if(!best || options.profile==SearchProfile::Legacy || rounds<3)attempt(dependencies,goal);
        if(goal==OptimizationGoal::Earliest){
            attempt(dependencies,OptimizationGoal::Continuity);
            attempt(dependencies,OptimizationGoal::Stable);
        }
        if(goal!=OptimizationGoal::Continuity || best->dates.isEmpty())return;
        attempt(dependencies,goal,false);
        attempt(dependencies,OptimizationGoal::Earliest,false);
        const auto &byId=tasks;
        const auto &children=graph.children;
        const auto &leaves=graph.leaves;
        QMap<QPair<int,int>,int> relationGroupCounts;
        for (const auto &d:dependencies) {
            const auto &a=byId[d.predecessor];const auto &b=byId[d.successor];
            if (a.independentCrew || b.independentCrew) continue;
            if (!a.parentId || !b.parentId || a.parentId==b.parentId || a.trade!=b.trade) continue;
            ++relationGroupCounts[{*a.parentId,*b.parentId}];
        }
        const auto switches=groupTransitions(*best,byId);
        for (auto it=switches.cbegin();it!=switches.cend();++it) {
            int left=it.key().first,right=it.key().second;
            if (it.value()<2 || !children.contains(left) || !children.contains(right)) continue;
            if (!relationGroupCounts.contains({left,right})) relationGroupCounts[{left,right}]=0;
            if (!relationGroupCounts.contains({right,left})) relationGroupCounts[{right,left}]=0;
        }
        QVector<std::tuple<int,int,int,int>> scores;
        for (auto it=relationGroupCounts.cbegin();it!=relationGroupCounts.cend();++it) {
            int a=it.key().first,b=it.key().second;
            int transitions=switches.value({std::min(a,b),std::max(a,b)});
            if ((it.value()>=2 || transitions>=2) && transitions>0) scores.append({transitions,it.value(),a,b});
        }
        std::sort(scores.begin(),scores.end(),std::greater<>());
        if (scores.size()>8) scores.resize(8);
        QSet<QPair<int,int>> dependencyPairs;Edges outgoing;
        for (const auto &d:dependencies) {dependencyPairs.insert({d.predecessor,d.successor});outgoing[d.predecessor].append(d.successor);}
        std::optional<QPair<int,int>> selectedEdge;QVector<Dependency> selectedBarriers;
        for (const auto &[transitionCount,relationCount,predecessorGroup,successorGroup]:scores) {
            Q_UNUSED(transitionCount);Q_UNUSED(relationCount);
            QVector<int> before,after;
            for (int id:children[predecessorGroup]) if (leaves.contains(id) && !byId[id].independentCrew) before.append(id);
            for (int id:children[successorGroup]) if (leaves.contains(id) && !byId[id].independentCrew) after.append(id);
            if (before.isEmpty() || after.isEmpty()) continue;
            bool cycle=false;
            for(int a:before)for(int b:after){model.calendar.poll();if(reachable(outgoing,b,a,&model.calendar))cycle=true;}
            if (cycle) continue;
            QVector<Dependency> barriers;
            for (int a:before) for (int b:after) if (!dependencyPairs.contains({a,b})) barriers.append({a,b});
            if (barriers.isEmpty()) continue;
            const auto previous=*best;
            auto candidate=attempt(dependencies+barriers,goal,false);
            if(better(candidate,previous)){
                selectedEdge=qMakePair(predecessorGroup,successorGroup);selectedBarriers=barriers;
            }
        }
        if(selectedEdge){
            if(rounds>1)optimize(dependencies+selectedBarriers,rounds-1);
            for(int group:{selectedEdge->first,selectedEdge->second})for(int id:children[group]){
                if(!leaves.contains(id) || byId[id].independentCrew)continue;
                best->reasons[id]+=QStringLiteral("；按同一任务组连续施工优化");
                if(best->pending.contains(id))best->pending[id]=best->reasons[id];
            }
        }
    }
};
// Generate by increasing number of changes from the initial assignment.
// Only the active indices and assignment are needed, even for 3^20 choices.
using Assignment=QMap<int,int>;
template<class Visit>
void combinations(const QMap<int,QList<int>> &choices,const QSet<int> &bottlenecks,Visit visit){
    Assignment current;
    QList<int> freeIds;
    for(auto [id,values]:choices.asKeyValueRange()){
        current[id]=values.first();
        if(values.size()>1)freeIds.append(id);
    }
    visit(current);
    const int n=int(freeIds.size());
    for(int k=1;k<=n;++k){
        if(k==2)std::stable_partition(freeIds.begin(),freeIds.end(),[&](int id){return bottlenecks.contains(id);});
        QVector<int> positions(k),digits(k,1);
        for(int i=0;i<k;++i)positions[i]=i;
        for(;;){
            for(int i=0;i<k;++i){
                int id=freeIds[positions[i]];
                current[id]=choices[id][digits[i]];
            }
            visit(current);
            int i=k-1;
            while(i>=0 && ++digits[i]>=choices[freeIds[positions[i]]].size())digits[i--]=1;
            if(i>=0)continue;
            for(int p:positions)current[freeIds[p]]=choices[freeIds[p]].first();
            i=k-1;
            while(i>=0 && positions[i]==n-k+i)--i;
            if(i<0)break;
            ++positions[i];
            for(int j=i+1;j<k;++j)positions[j]=positions[j-1]+1;
        }
    }
}
// Strict improvement keeps current and global best identical, including partial scope ties.
template<class Replay>
void deepen(SearchBudget &budget,const Compiled &graph,const QMap<int,QVector<int>> &choices,
            const std::optional<ScheduleResult> &best,const Assignment &winner,const ReplaySeed &seed,Replay replay){
    const auto &o=budget.options;
    if(o.profile!=SearchProfile::Alns || !best || !best->publishable())return;
    Neighborhoods moves(graph,choices,o.searchSeed);
    if(moves.movable.isEmpty())return;
    auto &stats=budget.operators;
    for(QString op:{"random","chain","capacity","mode","crew"}){
        if(op==o.excludedOperator || (op=="mode" && moves.flexible.isEmpty()) ||
           (op=="crew" && best->crewAssignments.isEmpty()))continue;
        stats.insert(op,{});
    }
    QMap<QString,int> rewards,draws;
    int stale=0;
    for(qint64 i=1;!stats.isEmpty();++i){
        budget.poll();
        if(budget.candidates>=o.maxCandidates)throw Limit{"candidate_limit"};
        if(stale>=o.stagnationLimit)throw Limit{"stagnation"};
        int total=0;
        for(const auto &s:std::as_const(stats))total+=s.weight;
        int ticket=moves.pick(total);
        auto it=stats.begin();
        while((ticket-=it->weight)>=0)++it;
        auto &s=it.value();
        ++s.selected;
        ++draws[it.key()];
        auto ids=winner;
        auto next=moves.propose(it.key(),stale,*best,seed,ids);
        const int previous=best->search.selectedCandidate,verified=budget.verified,valid=budget.valid;
        QString stopped;
        try{replay(ids,next);}catch(const Duplicate &){}
        catch(const Limit &limit){stopped=limit.reason;}
        s.verified+=budget.verified-verified;
        s.valid+=budget.valid-valid;
        if(previous!=best->search.selectedCandidate){
            if(budget.firstImprovement<0)budget.firstImprovement=budget.timer.nsecsElapsed();
            ++s.improved;
            rewards[it.key()]+=500;
            stale=0;
        }else{
            rewards[it.key()]+=100*(budget.valid-valid);
            ++stale;
        }
        if(!stopped.isEmpty())throw Limit{stopped};
        if(o.adaptive && i%16==0){
            for(auto [key,state]:stats.asKeyValueRange())if(draws.value(key))
                state.weight=std::max(20,(4*state.weight+rewards.value(key)/draws.value(key))/5);
            rewards.clear();
            draws.clear();
        }
    }
}
ScheduleResult solveMethods(const ScheduleModel &model,const ScheduleOptions &options,SearchBudget &budget){
    QMap<int,QList<int>> choices;
    QMap<int,Resource> pool;
    if(model.availableResources)for(const auto &r:*model.availableResources)pool[r.id]=r;
    for(const auto &a:model.tasks)if(!a.methods.isEmpty()){
        auto &ids=choices[a.id];
        ids=a.methods.keys();
        if(a.actualMethod)ids={a.actualMethod};
        else if(a.selection.policy==ModePolicy::Locked)ids={a.selection.method};
        else{
            if(a.previousMethod)ids.move(ids.indexOf(a.previousMethod),0);
            if(a.selection.policy==ModePolicy::Prefer)ids.move(ids.indexOf(a.selection.method),0);
        }
    }
    const bool portfolio=options.profile!=SearchProfile::Legacy;
    // Only immutable mode views are shared. Allocations and crew history are
    // rebuilt on every replay. Method IDs are globally unique after normalize.
    QMap<int,Activity> views;
    auto view=[&](const Activity &a,int id)->const Activity &{
        if(!views.contains(id))views.insert(id,effectiveActivity(a,id,pool));
        return views.constFind(id).value();
    };
    auto resolve=[&](const Assignment &assignment){
        auto copy=model;
        for(auto &a:copy.tasks)if(!a.methods.isEmpty()){
            model.calendar.poll();
            int id=assignment.value(a.id);
            a=portfolio?view(a,id):effectiveActivity(a,id,pool);
        }
        return copy;
    };
    int tried=0;
    QMap<int,Assignment> evidence;
    QMap<int,QDateTime> finishes;
    QMap<int,int> pendingCounts;
    const int evidenceLimit=std::min(128,100000/int(choices.size()));

    QDateTime fastest;
    QString stop;
    Assignment winner;
    ReplaySeed winningSeed;
    QDateTime relaxedBound;
    std::optional<ScheduleResult> best;
    QSet<int> bottlenecks;
    int space=1;
    bool deferPrimary=true;
    QVector<QPair<Assignment,Repair>> deferred;
    // Small portfolios keep only the facts used to generate neighbours.
    struct Seed {Assignment ids; QMap<int,int> crews; CauseMap conflicts;};
    QVector<Seed> seeds;
    auto run=[&](Assignment ids,bool first,bool explore=false,const Repair *resume=nullptr){
        const int count=budget.candidates;
        if(count>=options.maxCandidates)throw Limit{"candidate_limit"};
        model.calendar.poll();
        auto effective=resolve(ids);
        Search search(effective,options,budget);
        search.firstPass=first && deferPrimary && !resume;
        search.original=&model;search.combination=ids;
        search.evidenceLimit=evidenceLimit;
        search.record=[&](const ScheduleResult &r){
            if(first){
                if(portfolio && space<=8 && r.publishable())
                    seeds.append(Seed{ids,r.crewAssignments,r.conflicts});
                for(auto [id,list]:r.conflicts.asKeyValueRange()){
                    bottlenecks.insert(id);
                    for(const auto &c:list)for(int other:c.blockers)bottlenecks.insert(other);
                }
                for(auto [id,span]:r.forecast.asKeyValueRange())if(span.finish==r.objectives.subsetFinish)bottlenecks.insert(id);
            }
            if(budget.candidates<=evidenceLimit && r.publishable()){
                pendingCounts[budget.candidates]=int(r.pendingTaskIds.size());
                if(r.isComplete())finishes[budget.candidates]=r.objectives.finish;
            }
            if(r.isComplete() && (!fastest.isValid() || r.objectives.finish<fastest))fastest=r.objectives.finish;
            if(!best || search.better(r,*best)){
                best=r;winner=ids;winningSeed=search.winningSeed;
                best->search.fallbackReason=search.fallbackReason;
            }
        };
        auto collect=[&]{
            if(first && !resume && budget.candidates>count)++tried;
            for(int i=count;i<budget.candidates && i<evidenceLimit;++i)evidence[i+1]=ids;
        };
        try{
            if(resume && !first){
                search.attempt(winningSeed.links,best->search.strategy,winningSeed.grouped,*resume);
            }else if(explore){
                ScheduleResult base;
                if(space<=8){
                    auto seed=std::find_if(seeds.cbegin(),seeds.cend(),[&](const Seed &s){return s.ids==ids;});
                    if(seed==seeds.cend())return;
                    base.crewAssignments=seed->crews;
                    base.conflicts=seed->conflicts;
                }else if(best && ids==winner)base=*best;
                else return;
                search.explore(base);
                if(search.best && options.optimizationGoal==OptimizationGoal::Continuity)
                    search.optimize(model.dependencies);
                if(search.best && !search.best->isComplete()){
                    const auto partial=*search.best;
                    search.repairConflicts(partial,{},0);
                }
            }else if(first){
                auto goal=options.optimizationGoal;
                if(goal==OptimizationGoal::Stable && !search.hasBaseline()){
                    goal=OptimizationGoal::Earliest;
                    search.fallbackReason="no_baseline";
                }
                search.attempt(model.dependencies,goal,true,resume?*resume:Repair{});
            }else{
                if(options.optimizationGoal==OptimizationGoal::Earliest){
                    search.attempt(model.dependencies,OptimizationGoal::Continuity);
                    search.attempt(model.dependencies,OptimizationGoal::Stable);
                }else search.optimize(model.dependencies);
                const auto initial=*search.best;
                search.repairConflicts(initial,{},0);
            }
        }catch(const Duplicate &){collect();return;}catch(const DeferredRepair &pending){
            // Legacy keeps its original second sweep. Resume Portfolio at the
            // next decision, whose fingerprint includes the unresolved set.
            if(portfolio)deferred.append(qMakePair(ids,pending.repair));
        }catch(const Limit &){collect();throw;}
        collect();
    };
    try{
        if(!portfolio){
            combinations(choices,bottlenecks,[&](const Assignment &ids){run(ids,true);});
            combinations(choices,bottlenecks,[&](const Assignment &ids){run(ids,false);});
        }else{
            Assignment initial,shortest,light,history;
            QVector<int> free;
            for(const auto &a:model.tasks)if(choices.contains(a.id)){
                const auto ids=choices.value(a.id);
                space=std::min(9,space*int(std::min<qsizetype>(ids.size(),9)));
                initial[a.id]=ids.first();
                history[a.id]=ids.contains(a.previousMethod)?a.previousMethod:ids.first();
                if(ids.size()>1)free.append(a.id);
            }
            run(initial,true);
            if(budget.candidates>=options.maxCandidates)throw Limit{"candidate_limit"};
            for(const auto &a:model.tasks)if(choices.contains(a.id)){
                double least=std::numeric_limits<double>::infinity();
                qint64 fastestMinutes=std::numeric_limits<qint64>::max();
                for(int id:choices.value(a.id)){
                    budget.poll();
                    const auto &task=view(a,id);
                    auto minutes=forecastMinutes(task).value_or(std::numeric_limits<int>::max());
                    double pressure=scarcity(task,pool);
                    if(minutes<fastestMinutes){shortest[a.id]=id;fastestMinutes=minutes;}
                    if(pressure<least){light[a.id]=id;least=pressure;}
                }
            }
            // Only a fixed, continuous, fact-free relaxation may use an
            // optimistic assignment. Never publish its float as realized slack.
            if(std::all_of(model.tasks.cbegin(),model.tasks.cend(),[](const Activity &a){
                return a.calendar==CalendarType::Elapsed || a.type==ActivityType::Milestone;
            })){
                const Compiled optimistic(resolve(shortest));
                relaxedBound=SearchRules(optimistic,options,false).bound;
            }
            if(space<=8){
                combinations(choices,bottlenecks,[&](const Assignment &ids){if(ids!=initial)run(ids,true);});
            }else{
                run(shortest,true);
                run(light,true);
                run(history,true);
                std::stable_partition(free.begin(),free.end(),[&](int id){return bottlenecks.contains(id);});
                auto change=[&](Assignment &next,int id){
                    const auto ids=choices.value(id);
                    next[id]=ids[(ids.indexOf(next.value(id))+1)%ids.size()];
                };
                for(qsizetype i=0;i<std::min<qsizetype>(3,free.size());++i){
                    auto next=best?winner:initial;
                    change(next,free[i]);
                    run(next,true);
                    if(i+1<free.size()){change(next,free[i+1]);run(next,true);}
                }
            }
            deferPrimary=false;
            for(const auto &[ids,repair]:std::as_const(deferred))run(ids,true,false,&repair);
            const auto firstWinner=winner;
            if(best)run(firstWinner,false,true);
            if(space>8){
                for(int id:free)for(int value:choices.value(id)){
                    if(value==winner.value(id))continue;
                    auto next=winner;
                    next[id]=value;
                    run(next,true);
                }
            }else combinations(choices,bottlenecks,[&](const Assignment &ids){if(ids!=firstWinner)run(ids,false,true);});
            if(options.profile==SearchProfile::Alns && best){
                const Compiled graph(resolve(winner));
                deepen(budget,graph,choices,best,winner,winningSeed,
                       [&](const Assignment &ids,const Repair &next){run(ids,false,false,&next);});
            }
        }
    }catch(const Limit &limit){stop=limit.reason;}
    budget.finalize();
    ScheduleResult r;
    if(best){
        r=std::move(*best);
        // validate already checked each proof against every allowed method.
        // Coverage of unrelated assignments cannot invalidate that proof.
        auto effective=resolve(winner);
        effective.calendar.checkpoint=[&](QDate){checkCancellation(options);};
        analyze(Compiled(effective),options,r);
        if(r.isComplete())r.search.finishCostMs=fastest.msecsTo(r.objectives.finish);
    }else{
        r.status=ScheduleStatus::Invalid;r.violations[0]<<"搜索预算耗尽，尚无经过校验的候选方案";
    }

    if(best && r.search.fallbackReason.isEmpty() && r.search.strategy!=options.optimizationGoal)
        r.search.fallbackReason="alternate_strategy";
    r.search.fallback=!r.search.fallbackReason.isEmpty();
    r.candidateFinishes=std::move(finishes);r.candidatePending=std::move(pendingCounts);
    if(portfolio){r.search.route="mode";r.search.processLowerBound=relaxedBound;}
    r.attemptedMethods=std::move(evidence);r.combinations=tried;

    r.termination=!stop.isEmpty()?stop:r.status==ScheduleStatus::Invalid?"no_valid_candidate":
        !r.impossible.isEmpty()?"task_capacity_gap":r.pendingTaskIds.isEmpty()?"completed":"search_exhausted";
    for(auto [id,notes]:std::as_const(r.historicalConflicts).asKeyValueRange())if(id)r.reasons[id]+="；历史异常："+notes.join("、");
    if(r.isComplete() && choices.size()==1){
        int task=choices.firstKey();
        QMap<int,QDateTime> alternatives;
        for(auto [i,finish]:std::as_const(r.candidateFinishes).asKeyValueRange()){
            int id=r.attemptedMethods.value(i).value(task);
            if(id!=winner.value(task) && (!alternatives.contains(id) || finish<alternatives.value(id)))alternatives[id]=finish;
        }
        int shown=0;
        for(auto [id,finish]:std::as_const(alternatives).asKeyValueRange()){
            if(++shown>3)break;
            r.reasons[task]+=QString("；XM%1 已试完整方案最早完工 %2").arg(id).arg(finish.toString("yyyy-MM-dd HH:mm"));
        }
    }
    if(!stop.isEmpty())for(int id:r.methods.keys())r.reasons[id]+="；预算内最佳已验证方案";
    return r;
}
ScheduleResult solve(const ScheduleModel &input,const ScheduleOptions &options,SearchBudget &budget){
    checkCancellation(options);
    auto copy=input;
    copy.calendar.checkpoint=[&](QDate date){budget.poll(date);};
    auto model=[&]{
        Phase phase(&Profile::normalize);
        return SchedulingEngine::normalize(std::move(copy),options);
    }();
    for(const auto &a:std::as_const(model.tasks))if(!a.methods.isEmpty())return solveMethods(model,options,budget);
    Search search(model,options,budget);
    QString stop;
    try{
        if(options.profile!=SearchProfile::Legacy){
            auto goal=options.optimizationGoal;
            if(goal==OptimizationGoal::Stable && !search.hasBaseline()){
                goal=OptimizationGoal::Earliest;
                search.fallbackReason="no_baseline";
            }
            search.attempt(model.dependencies,goal);
            const auto base=*search.best;
            search.explore(base);
            if(goal==OptimizationGoal::Continuity){
                try{search.optimize(model.dependencies);}
                catch(const Duplicate &){}
            }
            if(goal==OptimizationGoal::Stable)search.attempt(model.dependencies,OptimizationGoal::Earliest);
        }else search.optimize(model.dependencies);
        const auto initial=*search.best;
        search.repairConflicts(initial,{},0);
        if(search.analysis && search.analysis->route!="single_pass")
            deepen(budget,search.graph,{},search.best,search.combination,search.winningSeed,
                   [&](const Assignment &,const Repair &next){
                       search.attempt(search.winningSeed.links,search.best->search.strategy,search.winningSeed.grouped,next);
                   });
    }catch(const Limit &limit){stop=limit.reason;}
    budget.finalize();
    ScheduleResult result;
    if(search.best)result=std::move(*search.best);
    else{
        result.status=ScheduleStatus::Invalid;
        result.violations[0]<<"搜索预算耗尽，尚无经过校验的候选方案";
    }
    if(stop.isEmpty()){
        if(result.status==ScheduleStatus::Invalid)stop="no_valid_candidate";
        else if(!result.impossible.isEmpty())stop="task_capacity_gap";
        else if(!result.pendingTaskIds.isEmpty()){
            stop="unresolved";
            for(const auto &list:std::as_const(result.conflicts))for(const auto &c:list)
                if(c.code=="RESOURCE_WINDOW" || c.code=="UNRESOLVED_RELEASE" || c.code=="CAPACITY" || c.code=="RELEASE_TOO_EARLY")
                    stop="search_exhausted";
        }
        else stop="completed";
    }
    auto &stats=result.search;
    if(search.analysis){
        stats.route=search.analysis->route;
        stats.processLowerBound=search.analysis->bound;
        stats.totalFloatMs=search.analysis->slack;
    }
    stats.fallbackReason=search.fallbackReason;
    if(stats.fallbackReason.isEmpty() && search.best && stats.strategy!=options.optimizationGoal)
        stats.fallbackReason="alternate_strategy";
    stats.fallback=!stats.fallbackReason.isEmpty();

    if(search.fastest.isValid() && result.isComplete())stats.finishCostMs=search.fastest.msecsTo(result.objectives.finish);
    if(search.best)analyze(search.graph,options,result);
    checkCancellation(options);
    result.termination=stop;
    for(auto it=result.historicalConflicts.cbegin();it!=result.historicalConflicts.cend();++it)if(it.key())result.reasons[it.key()]+="；历史异常："+it.value().join("、");
    return result;
}
}
namespace pf {
ScheduleResult SchedulingEngine::calculate(const ScheduleModel &input,const ScheduleOptions &options){
    QElapsedTimer timer;
    timer.start();
    SearchBudget budget{options,timer,std::max(input.projectStart.date(),options.statusDate).addDays(options.horizonDays)};
    ScheduleResult result;
    try{
        result=solve(input,options,budget);
        checkCancellation(options);
        result.search.attempts=std::move(budget.history);
        result.search.droppedConflicts=budget.dropped;
        result.candidates=budget.candidates;
        result.verified=budget.verified;
        result.search.valid=budget.valid;
    }catch(const CancelledCalculation &){
        result={};
        result.status=ScheduleStatus::Cancelled;
        result.termination="cancelled";
    }catch(const Limit &limit){
        result.status=ScheduleStatus::Invalid;
        result.termination=limit.reason;
        result.violations[0]<<"编译约束时已耗尽搜索预算";
    }
    auto &stats=result.search;
    stats.operators=std::move(budget.operators);
    stats.firstImprovementNs=budget.firstImprovement;
    stats.duplicatesSkipped=budget.duplicates;
    stats.firstFeasibleNs=budget.firstFeasible;
    stats.requested=options.optimizationGoal;
    stats.maxIterations=options.maxIterations;
    stats.maxCandidates=options.maxCandidates;
    stats.timeoutMs=options.timeoutMs;
    stats.horizonDays=options.horizonDays;
    stats.repairDepth=options.repairDepth;
    stats.elapsedMs=timer.elapsed();
    stats.iterations=budget.iterations;
    stats.searchNs=budget.searchNs<0?timer.nsecsElapsed():budget.searchNs;
    stats.finalizeNs=timer.nsecsElapsed()-stats.searchNs;
    return result;
}
ScheduleResult SchedulingEngine::calculate(const QVector<Activity> &tasks,const QVector<Dependency> &dependencies,
    QDateTime projectStart,const WorkCalendar &calendar,const std::optional<QVector<Resource>> &resources,const ScheduleOptions &options) {
    return calculate(ScheduleModel{tasks,dependencies,projectStart,calendar,resources},options);
}
}
