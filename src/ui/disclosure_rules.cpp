#include "disclosure_rules.h"

namespace pf::ui {

OptionDecision taskTypeOption(Features features,const TaskCapabilities &caps,bool summary){
    Q_UNUSED(caps);
    const bool allowed=features.testFlag(Feature::Dependencies) && !summary;
    return decideOption(true,allowed,true);
}

OptionDecision taskModeOption(const QString &token,Features features,const TaskCapabilities &caps,bool summary){
    // Waiting, events, summaries and inspection keep fixed-duration semantics;
    // the mode row itself is hidden for them by the caller.
    if(summary || !caps.production())return optionHidden(QStringLiteral("当前任务类型不适用工期模式"));
    if(token=="fixed" || token=="estimate")return optionEnabled();
    if(token=="physical"){
        if(!features.testFlag(Feature::TimeConditions))
            return optionHidden(QStringLiteral("当前编辑深度未开放时间条件"));
        return optionEnabled();
    }
    if(token=="quantity"){
        if(!features.testFlag(Feature::Crew))
            return optionHidden(QStringLiteral("当前编辑深度未开放班组"));
        return optionEnabled();
    }
    return optionHidden();
}

OptionDecision durationUnitOption(int factor,Features features,bool waiting,bool elapsed){
    Q_UNUSED(features);
    if(factor!=1 && factor!=60 && factor!=480 && factor!=1440)
        return optionHidden();
    if(factor==1440){
        if(!waiting && !elapsed)
            return optionHidden(QStringLiteral("工作日历只能按工日、小时或分钟计量"));
        return optionEnabled();
    }
    return optionEnabled();
}

OptionDecision requirementOccupancyOption(const QString &token,Features features,bool resourceEditable,
                                          bool hasValidReleaseEvent,const QString &releaseReason){
    if(!resourceEditable)return optionHidden();
    if(token=="full" || token=="productive")return optionEnabled();
    if(token=="start" || token=="finish"){
        if(!features.testFlag(Feature::PhaseOccupancy))
            return optionHidden(QStringLiteral("当前编辑深度未开放阶段占用"));
        return optionEnabled();
    }
    if(token=="until_release"){
        if(!features.testFlag(Feature::PhaseOccupancy))
            return optionHidden(QStringLiteral("当前编辑深度未开放阶段占用"));
        if(!hasValidReleaseEvent)
            return optionDisabled(releaseReason.isEmpty()?QStringLiteral("请先创建可用的释放事件"):releaseReason);
        return optionEnabled();
    }
    return optionHidden();
}

OptionDecision spaceOccupancyOption(const QString &token,Features features,const TaskCapabilities &caps,
                                    bool hasSelectedAccess){
    if(token!="normal" && token!="reduce" && token!="close")return optionHidden();
    const bool applicable=features.testFlag(Feature::TransportPath) && caps.leaf && !caps.event && !caps.waiting;
    if(!applicable)return optionHidden();
    if(!hasSelectedAccess)return optionDisabled(QStringLiteral("请先选择通道资源"));
    return optionEnabled();
}

Feature sectionFeature(const QString &section){
    if(section=="ACTUALS" || section=="ACTUAL_WORK" || section=="ACTUAL_OCCUPANCY")return Feature::ActualProgress;
    if(section=="ACTUAL_CONSUMPTION")return Feature::ActualConsumption;
    if(section=="MATERIALS" || section=="MATERIAL_DEMANDS" || section=="DELIVERIES")return Feature::MaterialSupply;
    if(section=="REQUIREMENTS" || section=="SPACE_STATE"){
        // Requirements can be edited from resources; space state belongs to site/space.
        if(section=="SPACE_STATE")return Feature::SpaceState;
        return Feature::None;
    }
    if(section=="SPACE_CONDITIONS" || section=="SPACE_EFFECTS")return Feature::SpaceState;
    if(section=="PATH_NODES" || section=="PATH_SEGMENTS" || section=="ROUTES" || section=="ROUTE_STEPS")
        return Feature::TransportPath;
    if(section=="PROCESSES" || section=="WORK_STEPS" || section=="PROCESS_LINKS" || section=="STEP_LINKS")
        return Feature::ProcessLibrary;
    return Feature::None;
}

OptionDecision sectionOption(const QString &section,const std::optional<Features> &features){
    if(!features)return optionEnabled(); // Legacy caller without explicit depth context.
    const Feature feature=sectionFeature(section);
    if(feature==Feature::None)return optionEnabled();
    const bool available=features->testFlag(feature);
    return decideOption(true,available,true);
}

QStringList actualStateConflicts(const ActualStateInput &input){
    QStringList conflicts;
    const auto state=input.state;
    if(state=="unknown" || state=="not_started"){
        if(input.hasStart)conflicts<<"实际开始";
        if(input.hasFinish)conflicts<<"实际结束";
        if(input.hasResume)conflicts<<"复工时刻";
        if(input.hasRemaining)conflicts<<"人工剩余分钟";
        if(input.hasCompleted)conflicts<<"完成量";
        if(input.hasCrew)conflicts<<"实际班组";
        if(input.hasWork)conflicts<<"实际工作区间";
        if(input.hasOcc)conflicts<<"实际占用";
    }else if(state=="in_progress"){
        if(input.hasFinish)conflicts<<"实际结束";
        if(input.hasResume)conflicts<<"复工时刻";
        if(!input.hasStart)conflicts<<"实际开始(缺少必填记录)";
    }else if(state=="suspended"){
        if(input.hasFinish)conflicts<<"实际结束";
        if(!input.hasStart)conflicts<<"实际开始(缺少必填记录)";
    }else if(state=="completed"){
        if(input.hasResume)conflicts<<"复工时刻";
        if(input.hasRemaining)conflicts<<"人工剩余分钟";
        if(!input.hasStart)conflicts<<"实际开始(缺少必填记录)";
    }else if(state=="cancelled"){
        if(input.hasFinish)conflicts<<"实际结束";
        if(input.hasResume)conflicts<<"复工时刻";
        if(input.hasRemaining)conflicts<<"人工剩余分钟";
    }
    return conflicts;
}

ActualFieldVisibility actualFieldVisibility(const ActualStateInput &input){
    ActualFieldVisibility out;
    const auto state=input.state;
    const bool active=state=="in_progress" || state=="suspended";
    const bool started=active || state=="completed";
    const bool completed=state=="completed";
    const bool cancelled=state=="cancelled";
    out.start=started || cancelled || input.hasStart;
    out.finish=completed || input.hasFinish;
    out.resume=state=="suspended" || input.hasResume;
    out.completed=active || completed || input.hasCompleted;
    out.remaining=active || input.hasRemaining;
    out.crew=active || completed || input.hasCrew;
    out.startRequired=started;
    out.finishRequired=completed;
    out.conflicts=actualStateConflicts(input);
    return out;
}

OptionDecision workStepFieldOption(const QString &field,const QString &stepType){
    if(field=="status"){
        if(stepType=="milestone")return optionEnabled();
        return optionHidden(QStringLiteral("普通步骤没有事件状态"));
    }
    if(field=="calendar"){
        if(stepType=="wait")return optionHidden(QStringLiteral("等待步骤按自然连续时间处理"));
        return optionEnabled();
    }
    if(field=="duration" || field=="noisy"){
        if(stepType=="milestone")return optionHidden(QStringLiteral("事件/里程碑步骤无工期"));
        return optionEnabled();
    }
    return optionEnabled();
}

QString taskTypeLabel(const QString &token){
    if(token=="work")return QStringLiteral("施工活动");
    if(token=="logistics")return QStringLiteral("物流活动");
    if(token=="inspection")return QStringLiteral("验收活动");
    if(token=="wait")return QStringLiteral("等待/养护");
    if(token=="milestone")return QStringLiteral("事件/里程碑");
    return token;
}
QString taskModeLabel(const QString &token){
    if(token=="fixed")return QStringLiteral("固定工期");
    if(token=="estimate")return QStringLiteral("独立工程量估算");
    if(token=="physical")return QStringLiteral("物理时间");
    if(token=="quantity")return QStringLiteral("工程量驱动");
    return token;
}
QString durationUnitLabel(int factor){
    if(factor==480)return QStringLiteral("工日");
    if(factor==1440)return QStringLiteral("自然日");
    if(factor==60)return QStringLiteral("小时");
    if(factor==1)return QStringLiteral("分钟");
    return QString::number(factor);
}
QString occupancyLabel(const QString &token){
    if(token=="full")return QStringLiteral("全程");
    if(token=="productive")return QStringLiteral("工作区间");
    if(token=="start")return QStringLiteral("开始阶段");
    if(token=="finish")return QStringLiteral("结束阶段");
    if(token=="until_release")return QStringLiteral("直到释放");
    return token;
}
QString spatialOccupancyLabel(const QString &token){
    if(token=="normal")return QStringLiteral("正常共享");
    if(token=="reduce")return QStringLiteral("部分占用");
    if(token=="close")return QStringLiteral("完全封闭");
    return token;
}
QString actualStateLabel(const QString &state){
    if(state=="unknown")return QStringLiteral("未知");
    if(state=="not_started")return QStringLiteral("未开始");
    if(state=="in_progress")return QStringLiteral("施工中");
    if(state=="suspended")return QStringLiteral("暂停");
    if(state=="completed")return QStringLiteral("已完成");
    if(state=="cancelled")return QStringLiteral("已取消");
    return state;
}
}
