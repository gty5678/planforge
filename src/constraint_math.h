#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include "planforge/calendar.h"
#include "planforge/model.h"

namespace pf::constraint {
// Comparisons tolerate only binary representation and rounding noise of the
// two values actually being compared: a fixed number of machine ulps.
// Historical turnover or other unrelated magnitudes must never enlarge the
// allowance for a real shortage or overload.
// A zero limit has no absolute allowance, so a positive demand can never pass
// a zero-capacity or zero-stock check merely because it is tiny.
inline constexpr double relativeTolerance = 16.0 * std::numeric_limits<double>::epsilon();

inline double tolerance(double magnitude) {
    return std::isfinite(magnitude) && magnitude > 0 ? relativeTolerance * magnitude : 0.0;
}

// 'scale' is the compensated magnitude of the operands that produced the
// compared values (sum of absolute addends). It only widens the bound by a
// few machine epsilons (decimal text representation and final rounding), not
// by a business-relative percentage of historical turnover.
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

// Compensated accumulator using error-free TwoSum. It keeps roughly twice the
// binary precision of a double, so long ledgers cancel without accumulating a
// scale-dependent drift and same-instant offsets retain small remainders.
// The algorithm uses only IEEE-754 double operations and is deterministic
// across platforms. Values outside the double-double range (or non-finite
// inputs) poison the sum so callers can report an explicit overflow instead
// of silently treating it as zero.
class Sum {
public:
    Sum()=default;
    explicit Sum(double value){add(value);}
    Sum &operator=(double value){reset();add(value);return *this;}
    void reset(){hi_=0.0;lo_=0.0;scale_=0.0;valid_=true;}
    void add(double value){
        if(!valid_)return;
        if(!std::isfinite(value)){
            valid_=false;hi_=std::numeric_limits<double>::quiet_NaN();lo_=0.0;scale_=std::numeric_limits<double>::quiet_NaN();return;
        }
        const double nextScale=scale_+std::fabs(value);
        if(!std::isfinite(nextScale)){
            valid_=false;hi_=std::numeric_limits<double>::quiet_NaN();lo_=0.0;scale_=nextScale;return;
        }
        scale_=nextScale;
        addRaw(value);
    }
    void add(const Sum &other){combine(other,false);}
    void addNegated(const Sum &other){combine(other,true);}
    double value() const {return hi_+lo_;}
    // Sum of absolute addends: operands that fed this accumulator. Used only
    // with a machine-epsilon factor to absorb decimal representation rounding
    // around zero, never as a percentage business tolerance.
    double scale() const {return scale_;}
    bool valid() const {return valid_ && std::isfinite(hi_) && std::isfinite(lo_);}
private:
    void combine(const Sum &other,bool negate){
        if(!valid_||!other.valid_){
            valid_=false;hi_=std::numeric_limits<double>::quiet_NaN();lo_=0.0;scale_=std::numeric_limits<double>::quiet_NaN();return;
        }
        const double merged=scale_+other.scale_;
        if(!std::isfinite(merged)){
            valid_=false;hi_=std::numeric_limits<double>::quiet_NaN();lo_=0.0;scale_=merged;return;
        }
        scale_=merged;
        const double sign=negate?-1.0:1.0;
        addRaw(sign*other.hi_);
        addRaw(sign*other.lo_);
    }
    void addRaw(double value){
        if(!valid_)return;
        if(!std::isfinite(value)){
            valid_=false;hi_=std::numeric_limits<double>::quiet_NaN();lo_=0.0;return;
        }
        const double s=hi_+value;
        if(!std::isfinite(s)){valid_=false;hi_=s;lo_=0.0;return;}
        const double bp=s-hi_;
        const double err=(hi_-(s-bp))+(value-bp);
        const double t=lo_+err;
        if(!std::isfinite(t)){valid_=false;hi_=s;lo_=0.0;return;}
        const double r=s+t;
        if(!std::isfinite(r)){valid_=false;hi_=r;lo_=0.0;return;}
        hi_=r;
        lo_=t-(r-s);
    }
    double hi_=0.0,lo_=0.0,scale_=0.0;
    bool valid_=true;
};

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
