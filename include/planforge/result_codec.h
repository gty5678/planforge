#pragma once
#include "model.h"

namespace pf {
QByteArray encodeSchedule(const ScheduleResult &result);
ScheduleResult decodeSchedule(const QByteArray &bytes);
}
