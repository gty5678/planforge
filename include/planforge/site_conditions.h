#pragma once
#include "scheduler.h"

namespace pf {
void validateSite(const ScheduleModel &model,const ScheduleOptions &options);
SiteConditions compiledSite(const ScheduleModel &model);
QDateTime spaceOpening(const SiteConditions &site,int taskId,const Span &span,const ScheduleResult &result,QString &reason,const WorkCalendar *control=nullptr,
                          QVector<ScheduleConflict> *trace=nullptr);
void auditSite(const ScheduleModel &model,ScheduleResult &result);
void validateStock(const ScheduleModel &model,const ScheduleOptions &options);
QMap<int,double> outstanding(const SiteConditions &site,int taskId,const WorkCalendar *control=nullptr);
QDateTime materialOpening(const SiteConditions &site,const ScheduleResult &result,const QMap<int,double> &needs,
                          QDateTime earliest,QDateTime boundary,QString &reason,const WorkCalendar *control=nullptr,
                          QVector<ScheduleConflict> *trace=nullptr);
void auditStock(const ScheduleModel &model,const ScheduleOptions &options,ScheduleResult &result);
}
