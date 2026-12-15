#include "planforge/site_conditions.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace pf {
QStringList stockLabels(){return {"待到货","预计到货","实际到货","实际消耗","开始需求"};}
void validateStock(const ScheduleModel &model,const ScheduleOptions &options){
    const auto boundary=civil(options.statusDate,model.calendar.sessions.first().first);
    QMap<int,QString> units;QSet<int> events,tasks,parents;
    for(const auto &task:model.tasks){
        if(task.parentId)parents.insert(*task.parentId);
        if(task.type==ActivityType::Milestone)events.insert(task.id);else tasks.insert(task.id);
    }
    tasks.subtract(parents);
    for(const auto &material:model.site.materials){
        if(material.id<=0 || units.contains(material.id) || material.name.trimmed().isEmpty() || material.unit.trimmed().isEmpty() ||
            !std::isfinite(material.openingStock) || !material.openingAt.isValid() || (boundary.isValid() && material.openingAt>boundary))
            throw std::invalid_argument("材料编号、名称、单位、期初数量或基准时间无效");
        units.insert(material.id,material.unit);
    }
    for(const auto &entry:model.site.stock){
        if(!units.contains(entry.materialId) || units[entry.materialId]!=entry.unit || !std::isfinite(entry.quantity) || entry.quantity<=0 ||
           entry.kind<StockKind::Pending || entry.kind>StockKind::Demand)throw std::invalid_argument("材料不存在、单位不一致、类型或数量无效");
        const bool usage=entry.kind==StockKind::Demand || entry.kind==StockKind::Consumed;
        if(usage?!tasks.contains(entry.taskId):(entry.taskId && !events.contains(entry.taskId)))throw std::invalid_argument("消耗须关联活动，到货来源须为事件");
        const bool fact=entry.kind==StockKind::Consumed || entry.kind==StockKind::Received;
        if(fact && (!entry.time.isValid() || (boundary.isValid() && entry.time>boundary)))throw std::invalid_argument("实际出入库时间缺失或晚于基准时刻");
        if(entry.kind==StockKind::Expected && entry.time.isValid()==bool(entry.taskId))throw std::invalid_argument("预计到货请指定时间或来源事件，二选一");
        if((entry.kind==StockKind::Pending || entry.kind==StockKind::Demand) && entry.time.isValid())throw std::invalid_argument("待到货或开始需求不能填写时间");
    }
}
QMap<int,double> outstanding(const SiteConditions &site,int taskId,const WorkCalendar *control){
    QMap<int,double> needs;
    for(const auto &entry:site.stock){
        if(control)control->poll();
        if(entry.taskId!=taskId)continue;
        if(entry.kind==StockKind::Demand)needs[entry.materialId]+=entry.quantity;
        if(entry.kind==StockKind::Consumed)needs[entry.materialId]-=entry.quantity;
    }
    needs.removeIf([](QMap<int,double>::iterator it){return it.value()<=0;});return needs;
}
namespace {
struct Delta {double received=0,consumed=0,expected=0,reserved=0;};
using Ledger=QMap<QDateTime,Delta>;
Ledger ledger(const SiteConditions &site,const Material &material,const ScheduleResult &result,QDateTime boundary,const WorkCalendar *control){
    Ledger changes;changes[material.openingAt];
    for(const auto &entry:site.stock){
        if(control)control->poll();
        if(entry.materialId!=material.id)continue;
        if(entry.kind==StockKind::Expected){
            auto time=entry.taskId?result.dates.value(entry.taskId).finish:entry.time;
            if(time.isValid() && time>=material.openingAt && time>=boundary)changes[time].expected+=entry.quantity;
        }else if(entry.time>material.openingAt){
            if(entry.kind==StockKind::Received)changes[entry.time].received+=entry.quantity;
            if(entry.kind==StockKind::Consumed)changes[entry.time].consumed+=entry.quantity;
        }
    }
    for(auto it=result.reservations.cbegin();it!=result.reservations.cend();++it){
        if(control)control->poll();
        if(it->contains(material.id))changes[result.dates.value(it.key()).start].reserved+=it->value(material.id);
    }
    return changes;
}
}
QDateTime materialOpening(const SiteConditions &site,const ScheduleResult &result,const QMap<int,double> &needs,
                          QDateTime earliest,QDateTime boundary,QString &reason,const WorkCalendar *control,QVector<ScheduleConflict> *trace){
    if(needs.isEmpty())return earliest;
    for(const auto &material:site.materials){
        if(!needs.contains(material.id))continue;
        auto changes=ledger(site,material,result,boundary,control);double balance=material.openingStock;
        const double demand=needs[material.id];QDateTime safe;double openingBalance=0;
        for(auto it=changes.cbegin();it!=changes.cend();++it){
            balance+=it->received+it->expected-it->consumed-it->reserved;
            if(balance+1e-9<demand)safe={};else if(!safe.isValid()){safe=it.key();openingBalance=balance;}
        }
        if(trace){
            ScheduleConflict c{safe.isValid()?"MATERIAL_READY":"MATERIAL_SHORTAGE",0,{}, {},material.id};
            c.releaseAt=c.readyAt=safe;
            c.required=demand;c.available=safe.isValid()?openingBalance:balance;
            c.source=safe.isValid()?"fact":"unknown";
            for(const auto &e:site.stock){
                if(e.materialId!=material.id || e.kind!=StockKind::Expected)continue;
                auto at=e.taskId?result.dates.value(e.taskId).finish:e.time;
                if(at.isValid() && at>=boundary && at>=material.openingAt && at<=safe)c.source="forecast";
                if(e.taskId && at==safe && (!safe.isValid() || (at>=boundary && at>=material.openingAt)))c.blockers.append(e.taskId);
            }
            if(!safe.isValid())for(auto [other,reserved]:result.reservations.asKeyValueRange())
                if(reserved.contains(material.id))c.blockers.append(other);
            trace->append(c);
        }
        if(!safe.isValid()){
            reason=QString("%1 需 %2 %3，尚缺 %4 %3；等待确认到货或调整预留顺序").arg(material.name).arg(demand).arg(material.unit).arg(demand-balance);
            return {};
        }
        earliest=std::max(earliest,safe);
    }
    return earliest;
}
void auditStock(const ScheduleModel &model,const ScheduleOptions &options,ScheduleResult &result){
    const auto boundary=civil(options.statusDate,model.calendar.sessions.first().first);
    for(auto it=result.forecast.cbegin();it!=result.forecast.cend();++it){
        if(outstanding(model.site,it.key(),&model.calendar)!=result.reservations.value(it.key())){
            result.hardIssues[it.key()].append({"RESERVATION_MISMATCH",0,{},it.value()});
            result.violations[it.key()]<<"材料预留与剩余需求不符";
        }
    }
    for(const auto &material:model.site.materials){
        auto changes=ledger(model.site,material,result,boundary,&model.calendar);
        double actual=material.openingStock,forecast=actual;
        for(auto it=changes.cbegin();it!=changes.cend();++it){
            model.calendar.poll();
            if(it.key()<material.openingAt && it->reserved>0){
                result.hardIssues[0].append({"RESERVATION_BEFORE_OPENING",0,{}, {it.key(),material.openingAt},material.id});
                result.violations[0]<<"预留早于期初盘点";
            }
            actual+=it->received-it->consumed;forecast+=it->received+it->expected-it->consumed-it->reserved;
            const auto label=it.key().toString(Qt::ISODate)+"  "+material.name+" ("+material.unit+")";
            if(actual<-1e-9){
                ScheduleConflict c{"NEGATIVE_STOCK",0,{}, {it.key(),{}},material.id};
                c.source="fact";c.available=actual;result.factIssues[0].append(c);
                result.historicalConflicts[0]<<label+" 实际负库存";
            }
            if(forecast<-1e-9 && (it->reserved>0 || forecast<actual-1e-9)){
                ScheduleConflict c{"STOCK_DEFICIT",0,{}, {it.key(),{}},material.id};
                c.available=forecast;result.hardIssues[0].append(c);
                result.violations[0]<<label+" 预测库存不足";
            }
            result.siteTimeline<<label+QString("  实收 +%1 实耗 -%2 预计到货 +%3 预留 -%4  实际余额 %5 预测余额 %6%7")
                .arg(it->received).arg(it->consumed).arg(it->expected).arg(it->reserved).arg(actual).arg(forecast).arg(actual<0?"（实际负库存）":"");
        }
    }
    result.siteTimeline.sort();
}
}
