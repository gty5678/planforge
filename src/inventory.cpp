#include "constraint_math.h"
#include "planforge/site_conditions.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace pf {
QMap<int,double> outstanding(const SiteConditions &site,int taskId,const WorkCalendar *control){
    QMap<int,double> needs,scales;
    for(const auto &entry:site.stock){
        if(control)control->poll();
        if(entry.taskId!=taskId)continue;
        if(entry.kind!=StockKind::Demand && entry.kind!=StockKind::Consumed)continue;
        const double amount=entry.kind==StockKind::Demand?entry.quantity:-entry.quantity;
        needs[entry.materialId]+=amount;
        scales[entry.materialId]+=entry.quantity;
    }
    needs.removeIf([&](QMap<int,double>::iterator it){
        // Keep non-finite demands visible so materialOpening reports overflow.
        return std::isfinite(it.value()) &&
               !constraint::positive(it.value(),scales.value(it.key()));
    });
    return needs;
}
namespace {
struct Delta {double received=0,consumed=0,expected=0,reserved=0;};
using Ledger=QMap<QDateTime,Delta>;
bool safeAdd(double &target,double value){
    const double next=target+value;
    if(!std::isfinite(next))return false;
    target=next;
    return true;
}
bool safeDelta(Delta &delta,double value,double Delta::*field){
    return safeAdd(delta.*field,value);
}
Ledger ledger(const SiteConditions &site,const Material &material,const ScheduleResult &result,QDateTime boundary,
              const WorkCalendar *control,bool *overflow){
    if(overflow)*overflow=false;
    Ledger changes;changes[material.openingAt];
    auto add=[&](const QDateTime &time,double value,double Delta::*field) {
        if(!std::isfinite(value) || !safeDelta(changes[time],value,field)){
            if(overflow)*overflow=true;
            return false;
        }
        return true;
    };
    for(const auto &entry:site.stock){
        if(control)control->poll();
        if(entry.materialId!=material.id)continue;
        if(entry.kind==StockKind::Expected){
            auto time=entry.taskId?result.dates.value(entry.taskId).finish:entry.time;
            if(time.isValid() && time>=material.openingAt && time>=boundary)add(time,entry.quantity,&Delta::expected);
        }else if(entry.time>material.openingAt){
            if(entry.kind==StockKind::Received)add(entry.time,entry.quantity,&Delta::received);
            if(entry.kind==StockKind::Consumed)add(entry.time,entry.quantity,&Delta::consumed);
        }
    }
    for(auto it=result.reservations.cbegin();it!=result.reservations.cend();++it){
        if(control)control->poll();
        if(!it->contains(material.id))continue;
        const auto start=result.dates.value(it.key()).start;
        if(!start.isValid()){
            if(overflow)*overflow=true;
            continue;
        }
        add(start,it->value(material.id),&Delta::reserved);
    }
    return changes;
}
}
QDateTime materialOpening(const SiteConditions &site,const ScheduleResult &result,const QMap<int,double> &needs,
                          QDateTime earliest,QDateTime boundary,QString &reason,const WorkCalendar *control,QVector<ScheduleConflict> *trace){
    if(needs.isEmpty())return earliest;
    for(const auto &material:site.materials){
        if(!needs.contains(material.id))continue;
        const double demand=needs[material.id];
        bool overflow=!std::isfinite(demand);
        auto changes=ledger(site,material,result,boundary,control,&overflow);double balance=material.openingStock;
        if(!std::isfinite(balance))overflow=true;
        QDateTime safe;double openingBalance=0;
        double balanceScale=std::fabs(material.openingStock);
        for(auto it=changes.cbegin();it!=changes.cend() && !overflow;++it){
            if(control)control->poll();
            overflow=!std::isfinite(it->received) || !std::isfinite(it->expected) ||
                     !std::isfinite(it->consumed) || !std::isfinite(it->reserved) ||
                     !safeAdd(balance,it->received) || !safeAdd(balance,it->expected) ||
                     !safeAdd(balance,-it->consumed) || !safeAdd(balance,-it->reserved);
            if(overflow)break;
            balanceScale+=std::fabs(it->received)+std::fabs(it->expected)+
                         std::fabs(it->consumed)+std::fabs(it->reserved);
            if(constraint::below(balance,demand,balanceScale))safe={};
            else if(!safe.isValid()){safe=it.key();openingBalance=balance;}
        }
        if(overflow){
            reason=QString("%1 数量累计超出可表示范围").arg(material.name);
            if(trace){
                ScheduleConflict c{"NUMERIC_OVERFLOW",0,{},{},material.id};
                c.source="unknown";trace->append(c);
            }
            return {};
        }
        if(trace){
            ScheduleConflict c{safe.isValid()?"MATERIAL_READY":"MATERIAL_SHORTAGE",0,{}, {},material.id};
            c.releaseAt=c.readyAt=safe;
            c.required=demand;c.available=safe.isValid()?openingBalance:balance;
            c.source=safe.isValid()?"fact":"unknown";
            for(const auto &e:site.stock){
                if(control)control->poll();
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
    for(auto [owner,reserved]:result.reservations.asKeyValueRange())
        for(auto [material,quantity]:reserved.asKeyValueRange())
            if(!std::isfinite(quantity)){
                ScheduleConflict c{"NUMERIC_OVERFLOW",0,{},{},material};
                c.source="forecast";result.hardIssues[owner].append(c);
                result.violations[owner]<<"材料预留数量超出可表示范围";
            }
    for(const auto &material:model.site.materials){
        bool overflow=!std::isfinite(material.openingStock);
        auto changes=ledger(model.site,material,result,boundary,&model.calendar,&overflow);
        double actual=material.openingStock,forecast=actual;
        double actualScale=std::fabs(material.openingStock),forecastScale=actualScale;
        for(auto it=changes.cbegin();it!=changes.cend() && !overflow;++it){
            model.calendar.poll();
            if(it.key()<material.openingAt && it->reserved>0){
                result.hardIssues[0].append({"RESERVATION_BEFORE_OPENING",0,{}, {it.key(),material.openingAt},material.id});
                result.violations[0]<<"预留早于期初盘点";
            }
            overflow=!std::isfinite(it->received) || !std::isfinite(it->expected) ||
                     !std::isfinite(it->consumed) || !std::isfinite(it->reserved) ||
                     !safeAdd(actual,it->received) || !safeAdd(actual,-it->consumed) ||
                     !safeAdd(forecast,it->received) || !safeAdd(forecast,it->expected) ||
                     !safeAdd(forecast,-it->consumed) || !safeAdd(forecast,-it->reserved);
            if(overflow)break;
            actualScale+=std::fabs(it->received)+std::fabs(it->consumed);
            forecastScale+=std::fabs(it->received)+std::fabs(it->expected)+
                           std::fabs(it->consumed)+std::fabs(it->reserved);
            const auto label=it.key().toString(Qt::ISODate)+"  "+material.name+" ("+material.unit+")";
            if(constraint::negative(actual,actualScale)){
                ScheduleConflict c{"NEGATIVE_STOCK",0,{}, {it.key(),{}},material.id};
                c.source="fact";c.available=actual;result.factIssues[0].append(c);
                result.historicalConflicts[0]<<label+" 实际负库存";
            }
            if(constraint::negative(forecast,forecastScale) &&
               (it->reserved>0 || constraint::below(forecast,actual,std::max(actualScale,forecastScale)))){
                ScheduleConflict c{"STOCK_DEFICIT",0,{}, {it.key(),{}},material.id};
                c.available=forecast;result.hardIssues[0].append(c);
                result.violations[0]<<label+" 预测库存不足";
            }
            result.siteTimeline<<label+QString("  实收 +%1 实耗 -%2 预计到货 +%3 预留 -%4  实际余额 %5 预测余额 %6%7")
                .arg(it->received).arg(it->consumed).arg(it->expected).arg(it->reserved).arg(actual).arg(forecast).arg(actual<0?"（实际负库存）":"");
        }
        if(overflow){
            ScheduleConflict c{"NUMERIC_OVERFLOW",0,{},{},material.id};
            c.source="forecast";result.hardIssues[0].append(c);
            result.violations[0]<<QString("材料 %1 数量累计超出可表示范围").arg(material.name);
        }
    }
    result.siteTimeline.sort();
}
}
