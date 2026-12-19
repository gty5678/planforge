#pragma once
#include <QFlags>
#include <QString>
#include <QStringList>
#include <QVector>
#include <optional>

namespace pf::ui {
// Editing depth only controls ordinary GUI entry visibility. It never changes
// PFL input, scheduling semantics, permissions or validation rules.
enum class EditingDepth : int { L0 = 0, L1 = 1, L2 = 2, L3 = 3, L4 = 4, L5 = 5 };

enum class Feature : quint32 {
    None = 0,
    // Always available: basic tasks, gantt, basic analysis, comparison, result
    // summary and on-demand source/diagnostics.
    Tasks = 1u << 0,
    GanttChart = 1u << 1,
    BasicAnalysis = 1u << 2,
    Compare = 1u << 3,
    Source = 1u << 4,
    ResultSummary = 1u << 5,
    // L1 logical planning.
    Dependencies = 1u << 6,
    NetworkCharts = 1u << 7,
    LogicAnalysis = 1u << 8,
    // L2 calendar and time constraints.
    Calendar = 1u << 9,
    TimeConditions = 1u << 10,
    TimeAnalysis = 1u << 11,
    // L3 resources and crews.
    Crew = 1u << 12,
    Equipment = 1u << 13,
    ResourceCalendar = 1u << 14,
    ProcessLibrary = 1u << 15,
    CrewProductivity = 1u << 16,
    WorkfaceCapacity = 1u << 17,
    ResourceAnalysis = 1u << 18,
    // L4 site, space and material supply.
    SpaceState = 1u << 19,
    TransportPath = 1u << 20,
    MaterialSupply = 1u << 21,
    PhaseOccupancy = 1u << 22,
    SiteAnalysis = 1u << 23,
    // L5 actual progress.
    ActualProgress = 1u << 24,
    ActualConsumption = 1u << 25,
    ActualAnalysis = 1u << 26, ExecutionModes = 1u << 27
};
Q_DECLARE_FLAGS(Features, Feature)
Q_DECLARE_OPERATORS_FOR_FLAGS(Features)

enum class EditingModule {
    Logic, Calendar, Crew, ExecutionModes, Equipment, ResourceCalendar, ProcessLibrary,
    WorkfaceCapacity, SpaceState, TransportPath, MaterialSupply, PhaseOccupancy, ActualProgress
};

struct EditingDepthPreset {
    EditingDepth depth{EditingDepth::L1};
    QString code;        // stable "L0".."L5", never translated
    QString name;        // Chinese display name
    QString summary;     // short purpose text for hover/preview
    QStringList additions; // ordinary entries added relative to the previous preset
    Features added;      // features added relative to the previous preset
    Features features;   // cumulative feature set including always-on features
};

struct EditingModuleDef {
    EditingModule module{EditingModule::Logic};
    QString key;         // stable preference key
    QString title;       // Chinese checkbox text
    QString description;
    EditingDepth preset; // preset that first introduces the module
    Features features;
};

const QVector<EditingDepthPreset> &editingDepthPresets();
const EditingDepthPreset &editingDepthPreset(EditingDepth depth);
QString editingDepthCode(EditingDepth depth);
bool parseEditingDepth(const QString &code, EditingDepth &depth);
QString editingDepthDisplayName(EditingDepth depth);

Features alwaysFeatures();
Features presetFeatures(EditingDepth depth);
Features presetAddedFeatures(EditingDepth depth);

const QVector<EditingModuleDef> &editingModules();
const EditingModuleDef *editingModuleByKey(const QString &key);
Features moduleFeatures(const QStringList &keys);
QStringList moduleKeysForFeatures(Features features);
// Resolve the effective ordinary feature set for a stored preference. Unknown
// module keys are ignored; unknown presets fall back to L1.
Features resolveEditingFeatures(bool custom, EditingDepth lastPreset, const QStringList &customKeys);
// Preset that first introduces the module owning a feature, used by "更多设置".
EditingDepth presetIntroducing(Feature feature);
QString featureDisplayName(Feature feature);
QString featureGroupTitle(Feature feature);

// Workspace and subpage visibility derived from a resolved feature set.
bool workspaceVisible(const QString &page, Features features);
QStringList visibleSubpages(const QString &page, Features features);
QString defaultSubpage(const QString &page, Features features);
// Unified ordinary-navigation subpage choice: keep a legal preferred/remembered
// subpage for the target page, otherwise choose the first visible subpage.
// Returns an empty string when the workspace itself is hidden.
QString resolveSubpage(const QString &page, const QString &preferred, Features features,
                       const QStringList &remembered = {});
// Preview-only difference between the confirmed long-term feature set and a
// target preset. Groups use user-facing module names (时间/资源/现场/实绩/逻辑).
struct EditingDepthChanges {
    QStringList addedGroups, removedGroups;
    QStringList addedModules, removedModules;
    bool isEmpty() const { return addedModules.isEmpty() && removedModules.isEmpty(); }
};
EditingDepthChanges editingDepthChanges(Features from, Features to);
QString editingDepthModuleGroup(const QString &moduleKey);
QString columnFeatureKey(int logicalColumn); // empty when always visible
bool columnVisible(int logicalColumn, Features features);
bool needsSourceFeature(const QString &section);

// Controller state shared by toolbar slider, narrow popup, View menu and the
// custom module dialog. It stores applied state only; preview is transient.
struct EditingDepthState {
    bool custom = false;
    EditingDepth applied = EditingDepth::L1; // preset when !custom
    EditingDepth lastPreset = EditingDepth::L1;
    Features customSet; // ordinary custom features (always-on added on resolve)
    bool customDefined = false; // a custom combination has been confirmed before
    Features temporary; // temporary expansion for this gesture/navigation
    std::optional<EditingDepth> preview; // previewed preset, never persisted
    Features features() const {
        const Features base = alwaysFeatures();
        Features ordinary = custom ? (customSet | base) : presetFeatures(applied);
        return ordinary | temporary;
    }
    bool isCustom() const { return custom; }
    EditingDepth sliderValue() const { return custom ? lastPreset : applied; }
    bool sameAs(EditingDepth depth) const { return !custom && applied == depth; }
    void beginPreview(EditingDepth depth) { preview = depth; }
    void clearPreview() { preview.reset(); }
};
}
