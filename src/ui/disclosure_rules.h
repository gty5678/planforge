#pragma once
#include "editing_depth.h"
#include "task_capabilities.h"
#include <QString>
#include <QStringList>
#include <optional>

namespace pf::ui {
// Unified progressive-disclosure decision for a single option or field.
// Hidden: the current depth/object does not need to understand it.
// Disabled: it is understandable but an independent business prerequisite is missing.
// Enabled: visible and operable.
enum class OptionState { Hidden, Disabled, Enabled };
struct OptionDecision {
    OptionState state=OptionState::Hidden;
    QString reason;
    bool visible() const { return state!=OptionState::Hidden; }
    bool enabled() const { return state==OptionState::Enabled; }
};
inline OptionDecision optionHidden(const QString &reason={}){return {OptionState::Hidden,reason};}
inline OptionDecision optionDisabled(const QString &reason){return {OptionState::Disabled,reason};}
inline OptionDecision optionEnabled(){return {OptionState::Enabled,{}};}

// Generic helper: applicability picks Hidden, availability picks Hidden (not open
// at current depth), and an independent prerequisite picks Disabled with reason.
inline OptionDecision decideOption(bool applicable,bool available,bool prerequisite=true,const QString &reason={}){
    if(!applicable || !available)return optionHidden(reason);
    if(!prerequisite)return optionDisabled(reason.isEmpty()?QStringLiteral("当前暂不可用"):reason);
    return optionEnabled();
}

// Task type switching only depends on Dependencies and non-summary tasks.
OptionDecision taskTypeOption(Features features,const TaskCapabilities &caps,bool summary);
// Modes are selected from business tokens: fixed, estimate, physical, quantity.
OptionDecision taskModeOption(const QString &token,Features features,const TaskCapabilities &caps,bool summary);
// Duration display units: 480, 1440, 60, 1 minutes per unit.
OptionDecision durationUnitOption(int factor,Features features,bool waiting,bool elapsed);
// Resource requirement occupancy tokens: full, productive, start, finish, until_release.
OptionDecision requirementOccupancyOption(const QString &token,Features features,bool resourceEditable,
                                          bool hasValidReleaseEvent,const QString &releaseReason={});
// Spatial impact choices: normal, reduce, close.
OptionDecision spaceOccupancyOption(const QString &token,Features features,const TaskCapabilities &caps,
                                    bool hasSelectedAccess);
// Section/record gating used by shared forms and managers. Returns Feature::None for
// always-available records.
Feature sectionFeature(const QString &section);
// Whether a record section requires an explicit feature at the current depth.
OptionDecision sectionOption(const QString &section,const std::optional<Features> &features);

// Actual execution shared state rules for TaskDialog and the generic ACTUALS form.
struct ActualFieldVisibility {
    bool start=false,finish=false,resume=false,completed=false,remaining=false,crew=false;
    bool startRequired=false,finishRequired=false;
    QStringList conflicts;
};
struct ActualStateInput {
    QString state;
    bool hasStart=false,hasFinish=false,hasResume=false,hasCompleted=false,hasRemaining=false,hasCrew=false;
    bool hasWork=false,hasOcc=false;
};
ActualFieldVisibility actualFieldVisibility(const ActualStateInput &input);
// Shared conflicts list for actual state; same labels in both entries.
QStringList actualStateConflicts(const ActualStateInput &input);
// WORK_STEPS template semantics.
OptionDecision workStepFieldOption(const QString &field,const QString &stepType);

QString taskTypeLabel(const QString &token);
QString taskModeLabel(const QString &token);
QString durationUnitLabel(int factor);
QString occupancyLabel(const QString &token);
QString spatialOccupancyLabel(const QString &token);
QString actualStateLabel(const QString &state);
}
