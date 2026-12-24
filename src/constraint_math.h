#pragma once
#include <algorithm>
#include <cmath>
#include "planforge/calendar.h"
#include "planforge/model.h"

namespace pf::constraint {
// Scale-aware comparisons tolerate only floating-point accumulation noise.
// A zero limit has no absolute allowance, so a positive demand can never pass
// a zero-capacity or zero-stock check merely because it is tiny.
inline constexpr double relativeTolerance = 1e-9;

inline double tolerance(double magnitude) {
    return std::isfinite(magnitude) && magnitude > 0 ? relativeTolerance * magnitude : 0.0;
}

inline bool above(double value, double reference, double scale = 0.0) {
    if (!std::isfinite(value) || !std::isfinite(reference)) return true;
    const double magnitude = std::max({std::fabs(value), std::fabs(reference),
                                       std::isfinite(scale) ? std::fabs(scale) : 0.0});
    return value - reference > tolerance(magnitude);
}

inline bool below(double value, double reference, double scale = 0.0) {
    if (!std::isfinite(value) || !std::isfinite(reference)) return true;
    const double magnitude = std::max({std::fabs(value), std::fabs(reference),
                                       std::isfinite(scale) ? std::fabs(scale) : 0.0});
    return reference - value > tolerance(magnitude);
}

inline bool positive(double value, double scale = 0.0) { return above(value, 0.0, scale); }
inline bool negative(double value, double scale = 0.0) { return below(value, 0.0, scale); }

inline qint64 lagMilliseconds(const Dependency &dependency, const WorkCalendar &calendar) {
    if (!std::isfinite(dependency.lagDays) || dependency.lagDays <= 0) return 0;
    return dependency.calendar == LagCalendar::Workday
        ? qRound64(dependency.lagDays * calendar.dailyMinutes() * 60000.0)
        : qRound64(dependency.lagDays * 86400000.0);
}

// A zero lag is the identity even for working-day calendars: successor
// activities align themselves to their own calendar when scheduled.
inline QDateTime applyLag(const Dependency &dependency, QDateTime finish, const WorkCalendar &calendar) {
    const qint64 lag = lagMilliseconds(dependency, calendar);
    if (!finish.isValid() || lag == 0) return finish;
    return dependency.calendar == LagCalendar::Workday
        ? calendar.addMilliseconds(finish, lag)
        : finish.addMSecs(lag);
}
}
