#pragma once
#include "planforge/model.h"

struct TaskCapabilities {
    bool event,waiting,crew,leaf;
    bool production() const {return leaf && crew;}
    bool execution() const {return leaf && !event;}
    static TaskCapabilities forType(pf::ActivityType type,bool summary){
        using enum pf::ActivityType;
        return {type==Milestone,type==Waiting,type==Construction || type==Logistics,!summary};
    }
};
