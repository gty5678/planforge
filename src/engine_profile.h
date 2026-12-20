#pragma once
#include <QElapsedTimer>
#include <QSet>
#include <functional>

namespace pf::engine {
// Opt-in, scoped to the calling thread. Times are inclusive, in nanoseconds.
struct Profile {
    QSet<QByteArray> specs;
    std::function<void()> capacityValidationCheckpoint;
    qint64 normalize=0,compile=0,order=0,slot=0,validation=0,evaluation=0,analyze=0;
    qint64 queries=0,overlaps=0,jumps=0,passes=0;
};
inline thread_local Profile *profile=nullptr;
struct Phase {
    qint64 *elapsed;
    QElapsedTimer timer;
    explicit Phase(qint64 Profile::*field):elapsed(profile?&(profile->*field):nullptr){
        if(elapsed)timer.start();
    }
    ~Phase(){if(elapsed)*elapsed+=timer.nsecsElapsed();}
};
}
