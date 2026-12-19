#include "editing_depth.h"
#include <algorithm>

namespace pf::ui {
namespace {
Features baseFeatures(){
    return Feature::Tasks | Feature::GanttChart | Feature::BasicAnalysis |
           Feature::Compare | Feature::Source | Feature::ResultSummary;
}
QVector<EditingDepthPreset> buildPresets(){
    QVector<EditingDepthPreset> presets;
    EditingDepthPreset p;
    p.depth = EditingDepth::L0;
    p.code = "L0";
    p.name = "基础计划";
    p.summary = "输入工作内容和工期，快速查看甘特图";
    p.additions = {"名称、工期、单位、分组、上级、备注、独立工程量估算、汇总、基础分析"};
    p.added = Feature::None;
    p.features = baseFeatures();
    presets << p;

    p.depth = EditingDepth::L1;
    p.code = "L1";
    p.name = "逻辑计划";
    p.summary = "安排先后顺序和交接节点";
    p.additions = {"前后置、FS 串联、间隔、并行组织、事件与里程碑、两种网络图"};
    p.added = Feature::Dependencies | Feature::NetworkCharts | Feature::LogicAnalysis;
    p.features = presets.last().features | p.added;
    presets << p;

    p.depth = EditingDepth::L2;
    p.code = "L2";
    p.name = "时间计划";
    p.summary = "设置工作时段和可施工日期";
    p.additions = {"项目日历、例外与补班、最早开始、时间条件、要求完工与延期评价"};
    p.added = Feature::Calendar | Feature::TimeConditions | Feature::TimeAnalysis;
    p.features = presets.last().features | p.added;
    presets << p;

    p.depth = EditingDepth::L3;
    p.code = "L3";
    p.name = "资源计划";
    p.summary = "选择施工方式，安排共用设备、作业面和施工班组";
    p.additions = {"施工方式、设备与容量、班组与工种、资源日历、班组生产率、工序库、作业面容量、资源负荷和瓶颈"};
    p.added = Feature::ExecutionModes | Feature::Crew | Feature::Equipment | Feature::ResourceCalendar |
              Feature::ProcessLibrary | Feature::CrewProductivity |
              Feature::WorkfaceCapacity | Feature::ResourceAnalysis;
    p.features = presets.last().features | p.added;
    presets << p;

    p.depth = EditingDepth::L4;
    p.code = "L4";
    p.name = "现场计划";
    p.summary = "检查作业面移交、材料供应和运输条件";
    p.additions = {"空间状态、前提与效果、通道与路线、计划材料需求与到货、阶段占用、释放、现场时间线"};
    p.added = Feature::SpaceState | Feature::TransportPath | Feature::MaterialSupply |
              Feature::PhaseOccupancy | Feature::SiteAnalysis;
    p.features = presets.last().features | p.added;
    presets << p;

    p.depth = EditingDepth::L5;
    p.code = "L5";
    p.name = "动态计划";
    p.summary = "记录真实进度，重排剩余工作";
    p.additions = {"数据日期、实际开完工、完成量、暂停复工、实耗及实际占用、剩余预测、基线偏差和重排检查"};
    p.added = Feature::ActualProgress | Feature::ActualConsumption | Feature::ActualAnalysis;
    p.features = presets.last().features | p.added;
    presets << p;
    return presets;
}
QVector<EditingModuleDef> buildModules(){
    return {
        {EditingModule::Logic, "logic", "逻辑关系", "前后置关系、FS 串联、间隔、并行组织、事件与里程碑、两种网络图", EditingDepth::L1,
         Feature::Dependencies | Feature::NetworkCharts | Feature::LogicAnalysis},
        {EditingModule::Calendar, "calendar", "日历", "项目工作时段、例外与补班、最早开始、时间条件、时间分析", EditingDepth::L2,
         Feature::Calendar | Feature::TimeConditions | Feature::TimeAnalysis},
        {EditingModule::Crew, "crew", "班组", "施工班组、工种、班组生产率与占用", EditingDepth::L3,
         Feature::Crew | Feature::CrewProductivity},
        {EditingModule::ExecutionModes, "executionModes", "施工方式", "在同一任务中比较工期与资源组合", EditingDepth::L3, Feature::ExecutionModes},
        {EditingModule::Equipment, "equipment", "设备", "共用设备与容量、设备占用", EditingDepth::L3, Feature::Equipment},
        {EditingModule::ResourceCalendar, "resourceCalendar", "资源日历", "资源每日出勤、容量与例外", EditingDepth::L3, Feature::ResourceCalendar},
        {EditingModule::ProcessLibrary, "processLibrary", "工序库", "工序标准、步骤模板、衔接与现场实例", EditingDepth::L3, Feature::ProcessLibrary},
        {EditingModule::WorkfaceCapacity, "workfaceCapacity", "作业面容量", "作业面与通道容量、占用参数", EditingDepth::L3, Feature::WorkfaceCapacity},
        {EditingModule::SpaceState, "spaceState", "空间状态", "作业面移交、空间前提与完成效果、空间状态", EditingDepth::L4, Feature::SpaceState},
        {EditingModule::TransportPath, "transportPath", "运输路径", "路径节点、通行路段与运输路线", EditingDepth::L4, Feature::TransportPath},
        {EditingModule::MaterialSupply, "materialSupply", "材料供应", "计划材料需求、到货批次与库存", EditingDepth::L4, Feature::MaterialSupply},
        {EditingModule::PhaseOccupancy, "phaseOccupancy", "阶段占用", "资源在任务各阶段的占用与释放", EditingDepth::L4, Feature::PhaseOccupancy},
        {EditingModule::ActualProgress, "actualProgress", "实际进度", "数据日期、实际开完工、完成量、暂停复工、实耗与剩余预测", EditingDepth::L5,
         Feature::ActualProgress | Feature::ActualConsumption | Feature::ActualAnalysis}
    };
}
}

const QVector<EditingDepthPreset> &editingDepthPresets(){
    static const QVector<EditingDepthPreset> presets = buildPresets();
    return presets;
}
const EditingDepthPreset &editingDepthPreset(EditingDepth depth){
    const auto &all = editingDepthPresets();
    const int index = std::clamp(int(depth), 0, int(all.size()) - 1);
    return all[index];
}
QString editingDepthCode(EditingDepth depth){ return editingDepthPreset(depth).code; }
bool parseEditingDepth(const QString &code, EditingDepth &depth){
    for(const auto &preset : editingDepthPresets()){
        if(preset.code.compare(code.trimmed(), Qt::CaseInsensitive) == 0){
            depth = preset.depth;
            return true;
        }
    }
    return false;
}
QString editingDepthDisplayName(EditingDepth depth){
    const auto &preset = editingDepthPreset(depth);
    return preset.code + " " + preset.name;
}
Features alwaysFeatures(){ return baseFeatures() | Feature::Source; }
Features presetFeatures(EditingDepth depth){ return editingDepthPreset(depth).features; }
Features presetAddedFeatures(EditingDepth depth){ return editingDepthPreset(depth).added; }

const QVector<EditingModuleDef> &editingModules(){
    static const QVector<EditingModuleDef> modules = buildModules();
    return modules;
}
const EditingModuleDef *editingModuleByKey(const QString &key){
    for(const auto &module : editingModules())
        if(module.key == key) return &module;
    return nullptr;
}
Features moduleFeatures(const QStringList &keys){
    Features result = Feature::None;
    for(const auto &key : keys)
        if(const auto *module = editingModuleByKey(key)) result |= module->features;
    return result;
}
QStringList moduleKeysForFeatures(Features features){
    QStringList result;
    for(const auto &module : editingModules())
        if((features & module.features) != Feature::None) result << module.key;
    return result;
}
Features resolveEditingFeatures(bool custom, EditingDepth lastPreset, const QStringList &customKeys){
    if(!custom){
        // Unknown presets are normalised by callers to L1 before reaching here.
        return presetFeatures(lastPreset) | Feature::Source;
    }
    return alwaysFeatures() | moduleFeatures(customKeys);
}
EditingDepth presetIntroducing(Feature feature){
    for(const auto &preset : editingDepthPresets())
        if(preset.added.testFlag(feature)) return preset.depth;
    return EditingDepth::L0;
}
QString featureDisplayName(Feature feature){
    switch(feature){
        case Feature::Tasks: return "基础任务";
        case Feature::GanttChart: return "甘特图";
        case Feature::BasicAnalysis: return "基础分析";
        case Feature::Compare: return "方案比较";
        case Feature::Source: return "PFL 源码";
        case Feature::ResultSummary: return "排程结果摘要";
        case Feature::Dependencies: return "前后置关系";
        case Feature::NetworkCharts: return "网络图";
        case Feature::LogicAnalysis: return "逻辑分析";
        case Feature::Calendar: return "项目日历";
        case Feature::TimeConditions: return "时间条件";
        case Feature::TimeAnalysis: return "时间分析";
        case Feature::Crew: return "班组";
        case Feature::ExecutionModes: return "施工方式";
        case Feature::Equipment: return "设备";
        case Feature::ResourceCalendar: return "资源日历";
        case Feature::ProcessLibrary: return "工序库";
        case Feature::CrewProductivity: return "班组生产率";
        case Feature::WorkfaceCapacity: return "作业面容量";
        case Feature::ResourceAnalysis: return "资源分析";
        case Feature::SpaceState: return "空间状态";
        case Feature::TransportPath: return "运输路径";
        case Feature::MaterialSupply: return "材料供应";
        case Feature::PhaseOccupancy: return "阶段占用";
        case Feature::SiteAnalysis: return "现场分析";
        case Feature::ActualProgress: return "实际进度";
        case Feature::ActualConsumption: return "材料实耗";
        case Feature::ActualAnalysis: return "实绩偏差";
        case Feature::None: return {};
    }
    return {};
}
QString featureGroupTitle(Feature feature){
    const EditingDepth depth = presetIntroducing(feature);
    return editingDepthDisplayName(depth);
}

QString editingDepthModuleGroup(const QString &moduleKey){
    if(moduleKey=="logic")return QStringLiteral("逻辑");
    if(moduleKey=="calendar")return QStringLiteral("时间");
    if(moduleKey=="actualProgress")return QStringLiteral("实绩");
    if(moduleKey=="spaceState" || moduleKey=="transportPath" || moduleKey=="materialSupply" || moduleKey=="phaseOccupancy")
        return QStringLiteral("现场");
    return QStringLiteral("资源");
}
EditingDepthChanges editingDepthChanges(Features from, Features to){
    EditingDepthChanges out;
    auto appendUnique=[](QStringList &list,const QString &value){
        if(!list.contains(value))list<<value;
    };
    for(const auto &module:editingModules()){
        const bool hasFrom=(from & module.features)!=Feature::None;
        const bool hasTo=(to & module.features)!=Feature::None;
        if(!hasFrom && hasTo){
            appendUnique(out.addedGroups,editingDepthModuleGroup(module.key));
            appendUnique(out.addedModules,module.title);
        }else if(hasFrom && !hasTo){
            appendUnique(out.removedGroups,editingDepthModuleGroup(module.key));
            appendUnique(out.removedModules,module.title);
        }
    }
    return out;
}
bool workspaceVisible(const QString &page, Features features){
    if(page == "tasks" || page == "charts" || page == "analysis" || page == "source") return true;
    if(page == "calendar") return features.testFlag(Feature::Calendar);
    if(page == "resources")
        return features.testAnyFlags(Feature::Crew | Feature::Equipment | Feature::ResourceCalendar);
    if(page == "catalog") return features.testFlag(Feature::ProcessLibrary);
    if(page == "space")
        return features.testAnyFlags(Feature::SpaceState | Feature::TransportPath | Feature::PhaseOccupancy);
    if(page == "site")
        return features.testAnyFlags(Feature::MaterialSupply | Feature::SpaceState |
                                     Feature::ActualProgress | Feature::ActualConsumption | Feature::PhaseOccupancy);
    return false;
}
QStringList visibleSubpages(const QString &page, Features features){
    if(page == "tasks") return {"tree"};
    if(page == "calendar" && workspaceVisible(page,features)) return {"month"};
    if(page == "charts"){
        QStringList out{"gantt"};
        if(features.testFlag(Feature::NetworkCharts)) out << "dual" << "single";
        return out;
    }
    if(page == "resources"){
        QStringList out;
        if(features.testFlag(Feature::Crew)) out << "crew" << "intervals";
        if(features.testFlag(Feature::Equipment)) out << "equipment";
        if(features.testFlag(Feature::ResourceCalendar)) out << "calendar";
        if(features.testFlag(Feature::MaterialSupply)) out << "materials";
        return out;
    }
    if(page == "catalog"){
        if(!features.testFlag(Feature::ProcessLibrary)) return {};
        return {"processes", "steps", "step_links", "links", "instances", "library"};
    }
    if(page == "space"){
        QStringList out;
        if(features.testAnyFlags(Feature::WorkfaceCapacity | Feature::SpaceState |
                                 Feature::TransportPath | Feature::PhaseOccupancy))
            out << "workfaces";
        if(features.testFlag(Feature::TransportPath)) out << "nodes" << "segments" << "routes";
        if(features.testFlag(Feature::SpaceState) || features.testFlag(Feature::PhaseOccupancy))
            out << "states" << "conditions" << "effects";
        return out;
    }
    if(page == "site"){
        QStringList out;
        if(features.testFlag(Feature::ActualProgress)) out << "actuals";
        if(features.testFlag(Feature::MaterialSupply)) out << "materials";
        if(features.testFlag(Feature::SpaceState)) out << "spatial";
        if(features.testAnyFlags(Feature::SiteAnalysis | Feature::MaterialSupply | Feature::SpaceState | Feature::PhaseOccupancy))
            out << "timeline";
        return out;
    }
    if(page == "analysis") return {"report", "chain", "bottlenecks", "compare", "history"};
    if(page == "source") return {"editor"};
    return {};
}
QString defaultSubpage(const QString &page, Features features){
    const auto pages = visibleSubpages(page, features);
    return pages.isEmpty() ? QString() : pages.first();
}
QString resolveSubpage(const QString &page, const QString &preferred, Features features,
                       const QStringList &remembered){
    const auto allowed = visibleSubpages(page, features);
    if(allowed.isEmpty()) return {};
    if(!preferred.isEmpty() && allowed.contains(preferred)) return preferred;
    for(const auto &candidate : remembered)
        if(allowed.contains(candidate)) return candidate;
    return allowed.first();
}
QString columnFeatureKey(int logicalColumn){
    // Task column logical indices follow taskColumnDefs() in pfl_display.cpp.
    switch(logicalColumn){
        case 7: return "crew";          // 工种
        case 8: return "crew";          // 噪音
        case 10: return "crew";         // 班组
        case 11: return "processLibrary"; // 工序
        case 13: return "timeConditions"; // 约束开始
        case 14: return "workface";     // 作业面/通行
        case 15: return "resources";    // 占用资源
        case 16: return "actuals";      // 实际历时
        case 17: return "actuals";      // 预计剩余
        default: return {};
    }
}
bool columnVisible(int logicalColumn, Features features){
    const auto key = columnFeatureKey(logicalColumn);
    if(key.isEmpty()) return true;
    if(key == "crew") return features.testFlag(Feature::Crew);
    if(key == "processLibrary") return features.testFlag(Feature::ProcessLibrary);
    if(key == "timeConditions") return features.testFlag(Feature::TimeConditions);
    if(key == "workface")
        return features.testAnyFlags(Feature::WorkfaceCapacity | Feature::SpaceState | Feature::TransportPath);
    if(key == "resources")
        return features.testAnyFlags(Feature::Crew | Feature::Equipment | Feature::WorkfaceCapacity);
    if(key == "actuals")
        return features.testAnyFlags(Feature::ActualProgress | Feature::ActualConsumption);
    return true;
}
bool needsSourceFeature(const QString &section){
    Q_UNUSED(section);
    return true; // PFL source and diagnostics stay reachable at every depth.
}
}
