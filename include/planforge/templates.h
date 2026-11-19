#pragma once
#include "model.h"

namespace pf {
enum class StepRole { Prerequisite, Execution, Postcondition, Output };
QString token(StepRole role);
StepRole stepRole(const QString &value);
struct ProcessTemplate {
    int id=0;
    QString name;
    QString defaultTrade=QStringLiteral("杂工");
    QString notes{};
};
struct WorkTemplateStep {
    int id=0;
    int templateId=0;
    QString name;
    ActivityType type=ActivityType::Construction;
    StepRole role=StepRole::Execution;
    QString defaultTrade=QStringLiteral("杂工");
    int durationMinutes=480;
    CalendarType calendar=CalendarType::Working;
    bool noisy=false;
    QString notes;
    EventStatus eventStatus=EventStatus::Derived;
    int sortOrder=0;
};
}
