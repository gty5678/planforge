#pragma once
#include "database.h"
#include "scheduler.h"

namespace pf {
struct SavedSchedule {int runId;ScheduleResult result;};
// Coordinate template rules, calculation, and publishing a current version.
class SchedulingService {
public:
    explicit SchedulingService(Database &database):database_(database){}
    ScheduleModel loadModel(const ProjectSettings &settings);
    SavedSchedule recalculate(std::optional<ProjectSettings> settings = std::nullopt,const std::atomic_bool *cancel=nullptr);
private:
    Database &database_;
};
}
