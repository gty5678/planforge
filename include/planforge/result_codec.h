#pragma once
#include "model.h"

namespace pf {
constexpr qint64 maxScheduleBytes=64LL<<20;
QByteArray encodeSchedule(const ScheduleResult &result);
QByteArray checkedSchedule(const ScheduleResult &result);
ScheduleResult decodeSchedule(const QByteArray &bytes);
}
