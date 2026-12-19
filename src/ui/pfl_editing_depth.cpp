#include "pfl_window_p.h"
#include "pfl_display.h"
#include "pfl_forms.h"
#include "pfl_form_p.h"
#include "disclosure_rules.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScopedValueRollback>
#include <QSet>
#include <QSettings>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTabBar>
#include <QTreeWidgetItemIterator>
#include <QTimer>
#include <QVBoxLayout>

namespace pf::ui {
using namespace forms;
namespace {
constexpr const char *kPresetKey = "editingDepth/v1/preset";
constexpr const char *kLastPresetKey = "editingDepth/v1/lastPreset";
constexpr const char *kCustomKey = "editingDepth/v1/customFeatures";
constexpr const char *kSourcePinnedKey = "editingDepth/v1/sourcePinned";

QStringList initialCustomModuleKeys(const EditingDepthState &state){
    if(state.customDefined) return moduleKeysForFeatures(state.customSet);
    const EditingDepth reference = state.custom ? state.lastPreset : state.applied;
    return moduleKeysForFeatures(presetFeatures(reference));
}
QStringList checkedModuleKeys(const QVector<QCheckBox *> &boxes){
    QStringList keys;
    for(auto *box : boxes) if(box->isChecked()) keys << box->property("moduleKey").toString();
    return keys;
}
}

QString PflWindow::editingDepthPreviewSummary(EditingDepth target) const{
    const auto &preset=editingDepthPreset(target);
    const auto changes=editingDepthChanges(editingDepthAppliedFeatures(),preset.features);
    QStringList parts;
    if(!changes.addedGroups.isEmpty())parts<<"新增 "+changes.addedGroups.join("、");
    if(!changes.removedGroups.isEmpty())parts<<"收起 "+changes.removedGroups.join("、");
    if(parts.isEmpty())parts<<"无变化";
    return QString("预览 %1 · %2").arg(editingDepthDisplayName(target),parts.join("；"));
}
QString PflWindow::editingDepthPreviewDetails(EditingDepth target) const{
    const auto &preset=editingDepthPreset(target);
    const auto changes=editingDepthChanges(editingDepthAppliedFeatures(),preset.features);
    QStringList lines;
    lines<<"预览 "+editingDepthDisplayName(target)+"："+preset.summary;
    if(!changes.addedGroups.isEmpty())
        lines<<"新增："+changes.addedGroups.join("、")+"（"+changes.addedModules.join("、")+"）";
    if(!changes.removedGroups.isEmpty())
        lines<<"收起："+changes.removedGroups.join("、")+"（"+changes.removedModules.join("、")+"）";
    if(changes.isEmpty())lines<<"与当前模式相同，松开不改变编辑深度";
    lines<<"收起只隐藏入口，已设置的条件仍继续参与排程。";
    return lines.join('\n');
}
QString PflWindow::editingDepthCurrentText() const{
    if(editingDepth.preview)
        return editingDepthPreviewSummary(*editingDepth.preview);
    if(editingDepth.custom)
        return QString("自定义 · 已选 %1 项").arg(moduleKeysForFeatures(editingDepth.customSet).size());
    return editingDepthDisplayName(editingDepth.applied);
}

void PflWindow::loadEditingDepthPreferences(const QString &key, bool useCurrentWhenEmpty){
    if(key.isEmpty()) return;
    QSettings settings;
    EditingDepthState next;
    next.applied = EditingDepth::L1;
    next.lastPreset = EditingDepth::L1;
    const QString preset = settings.value(key + kPresetKey).toString().trimmed();
    EditingDepth parsed = EditingDepth::L1;
    if(preset.compare("custom", Qt::CaseInsensitive) == 0){
        next.custom = true;
        EditingDepth last = EditingDepth::L1;
        if(parseEditingDepth(settings.value(key + kLastPresetKey).toString(), last)) next.lastPreset = last;
        next.applied = next.lastPreset;
        next.customDefined = settings.contains(key + kCustomKey);
        next.customSet = moduleFeatures(settings.value(key + kCustomKey).toStringList());
    }else if(parseEditingDepth(preset, parsed)){
        next.custom = false;
        next.applied = parsed;
        next.lastPreset = parsed;
        next.customDefined = settings.contains(key + kCustomKey);
        if(next.customDefined) next.customSet = moduleFeatures(settings.value(key + kCustomKey).toStringList());
    }else{
        // Fresh projects and unknown stored presets fall back to L1; invalid
        // module keys were already ignored by moduleFeatures().
        Q_UNUSED(useCurrentWhenEmpty);
    }
    next.preview.reset();
    sourcePinnedByUser = settings.value(key + kSourcePinnedKey, false).toBool();
    editingDepth = next;
}

void PflWindow::saveEditingDepthTo(const QString &key){
    if(key.isEmpty() || path.isEmpty()) return; // never write settings for an untitled window
    ++counters.depthPreferenceWrites;
    QSettings settings;
    settings.setValue(key + kPresetKey,
        editingDepth.custom ? QStringLiteral("custom") : editingDepthCode(editingDepth.applied));
    settings.setValue(key + kLastPresetKey, editingDepthCode(editingDepth.lastPreset));
    if(editingDepth.customDefined)
        settings.setValue(key + kCustomKey, moduleKeysForFeatures(editingDepth.customSet));
    else
        settings.remove(key + kCustomKey);
    settings.setValue(key + kSourcePinnedKey, sourcePinnedByUser);
}

void PflWindow::saveEditingDepthPreferences(){
    if(path.isEmpty()) return;
    saveEditingDepthTo(preferenceKey());
}

void PflWindow::updateEditingDepthWidgets(){
    const QString text = editingDepthCurrentText();
    if(editingDepthSlider){
        // Never reset the handle position or gesture state while the user is
        // actively dragging/previewing on the slider itself.
        if(!editingDepthSlider->gestureActive())
            editingDepthSlider->setAppliedValue(int(editingDepth.sliderValue()));
        editingDepthSlider->setCustomMode(editingDepth.custom);
        editingDepthSlider->setToolTip("切换只改变界面显示，已设置的条件仍参与排程。");
        if(editingDepth.preview){
            editingDepthSlider->setAccessibleDescription(
                editingDepthPreviewDetails(*editingDepth.preview).replace('\n',"；")+" 松开应用，Esc 取消。");
        }else{
            editingDepthSlider->setAccessibleDescription(text + "；切换只改变界面显示，已设置的条件仍参与排程。");
        }
    }
    if(editingDepthCurrent){
        editingDepthCurrent->setText(text);
        editingDepthCurrent->setAccessibleName("当前编辑深度：" + text);
        if(editingDepth.preview){
            editingDepthCurrent->setToolTip(editingDepthPreviewDetails(*editingDepth.preview)+"\n松开应用，Esc 取消。");
        }else{
            editingDepthCurrent->setToolTip("切换只改变界面显示，已设置的条件仍参与排程。");
        }
    }
    if(editingDepthCustomButton){
        editingDepthCustomButton->setText("自定义…");
        editingDepthCustomButton->setToolTip("从当前预设复制功能集合，按模块调整并单独记忆。");
        editingDepthCustomButton->setAccessibleName(editingDepth.custom ? "自定义编辑深度（当前自定义）" : "自定义编辑深度");
    }
    if(editingDepthCompactButton){
        editingDepthCompactButton->setText("编辑深度 · " + text);
        editingDepthCompactButton->setAccessibleName("当前编辑深度：" + text + "，打开六档滑条");
    }
    for(auto it = editingDepthMenuActions.cbegin(); it != editingDepthMenuActions.cend(); ++it){
        const int value = it.key();
        if(value >= 0 && value <= 5) it.value()->setChecked(!editingDepth.custom && int(editingDepth.applied) == value);
        else it.value()->setChecked(editingDepth.custom);
    }
    if(editingDepthStatusLabel){
        QString status = "编辑深度 " + text;
        if(!projectUsageSummary.isEmpty()) status += " ｜ " + projectUsageSummary;
        editingDepthStatusLabel->setText(status);
        editingDepthStatusLabel->setToolTip("切换只改变界面显示，已设置的条件仍参与排程。");
    }
}

bool PflWindow::currentResultValid() const{
    if(!current || current->stale)return false;
    const auto input=doc.snapshot();
    return input && current->inputDigest==text::fingerprint(*input);
}
QString PflWindow::taskConditionSummary(const Activity &task,const text::Input &input) const{
    QStringList parts;
    const Features features=editingDepth.features();
    const bool valid=current && !current->stale && current->inputDigest==text::fingerprint(input);
    if(valid){
        if(current->pending.contains(task.id))parts<<"待排原因："+current->pending.value(task.id);
        else if(current->reasons.contains(task.id))parts<<"原因："+current->reasons.value(task.id);
    }
    if(task.type==ActivityType::Milestone)parts<<"事件/里程碑无工期";
    else if(task.production.mode==DurationMode::Estimate)parts<<"工期由独立估算锁定";
    else if(task.production.mode==DurationMode::QuantityDriven)parts<<"工期由工程量预测锁定";
    else if(task.execution.status==ExecutionStatus::InProgress || task.execution.status==ExecutionStatus::Suspended)
        parts<<"已有实绩，剩余工期按预测";
    QStringList hidden;
    if(!task.methods.isEmpty() && !features.testFlag(Feature::ExecutionModes))hidden<<"施工方式";
    QMap<int,Resource> pool=displayResourcePool(input);
    if(!features.testFlag(Feature::Crew) &&
       (task.crewPolicy()!=Activity::CrewPolicy::None || task.execution.actualCrewId.has_value()))
        hidden<<"班组";
    if(!features.testFlag(Feature::Dependencies)){
        for(const auto &d:input.model.dependencies)
            if(d.predecessor==task.id || d.successor==task.id){hidden<<"前后置";break;}
    }
    if(!features.testFlag(Feature::TimeConditions) && (task.earliestStart.isValid() || task.noisy))
        hidden<<"时间条件";
    if(!features.testFlag(Feature::Crew) && task.production.mode==DurationMode::QuantityDriven)
        hidden<<"工程量驱动";
    if(!features.testFlag(Feature::TimeConditions) && task.production.mode==DurationMode::Physical)
        hidden<<"物理时间";
    for(const auto &q:task.requirements){
        const auto r=pool.value(q.resourceId);
        if(r.type==ResourceType::Equipment && !features.testFlag(Feature::Equipment))hidden<<"设备";
        if(r.servesAsWorkface() && !features.testFlag(Feature::WorkfaceCapacity) &&
           !features.testFlag(Feature::SpaceState))hidden<<"作业面容量";
        if(!features.testFlag(Feature::PhaseOccupancy) &&
           (q.occupancy==OccupancyMode::StartPhase || q.occupancy==OccupancyMode::FinishPhase ||
            q.occupancy==OccupancyMode::UntilReleaseEvent)){
            const QString label=q.occupancy==OccupancyMode::StartPhase?QStringLiteral("开始阶段占用"):
                q.occupancy==OccupancyMode::FinishPhase?QStringLiteral("结束阶段占用"):QStringLiteral("直到释放");
            if(q.phaseMinutes>0 && q.occupancy!=OccupancyMode::UntilReleaseEvent)
                hidden<<QStringLiteral("%1 %2 分钟").arg(label).arg(q.phaseMinutes);
            else hidden<<label;
        }
    }
    for(const auto &r:task.resources){
        if(r.type==ResourceType::Equipment && !features.testFlag(Feature::Equipment))hidden<<"设备";
        if(r.type==ResourceType::Crew && !features.testFlag(Feature::Crew))hidden<<"班组";
        if((r.servesAsWorkface() || r.type==ResourceType::Access) &&
           !features.testFlag(Feature::WorkfaceCapacity) && !features.testFlag(Feature::SpaceState))hidden<<"作业面";
    }
    const QString taskKey=text::activityId(task);
    for(const auto &r:doc.records()){
        const auto id=value(r,"@id");
        if(r.at.section=="MATERIAL_DEMANDS" && id==taskKey && !features.testFlag(Feature::MaterialSupply))
            hidden<<"材料需求";
        if((r.at.section=="SPACE_CONDITIONS" || r.at.section=="SPACE_EFFECTS") &&
           (id==taskKey || value(r,"@task")==taskKey) &&
           !features.testFlag(Feature::SpaceState) && !features.testFlag(Feature::PhaseOccupancy))
            hidden<<"空间前提/效果";
        if((r.at.section=="ACTUALS" || r.at.section=="ACTUAL_WORK" || r.at.section=="ACTUAL_OCCUPANCY" ||
            r.at.section=="ACTUAL_CONSUMPTION") && (id==taskKey || value(r,"@task")==taskKey) &&
           !features.testFlag(Feature::ActualProgress) && !features.testFlag(Feature::ActualConsumption))
            hidden<<"施工实绩";
    }
    const auto &e=task.execution;
    if((e.status!=ExecutionStatus::Unknown || e.actualStart.isValid() || e.actualFinish.isValid() ||
        !e.actualWorkIntervals.isEmpty() || !e.actualOccupancy.isEmpty() || e.completedQuantity ||
        e.remainingDurationMinutes || e.actualCrewId) && !features.testFlag(Feature::ActualProgress))
        hidden<<"施工实绩";
    hidden.removeDuplicates();
    if(!hidden.isEmpty())parts<<"隐藏约束："+hidden.join("、")+"（仍参与排程）";
    int calendarExceptions=0;
    for(const auto &r:doc.records())if(r.at.section=="CALENDAR_EXCEPTIONS")++calendarExceptions;
    if(calendarExceptions)parts<<"日历例外 "+QString::number(calendarExceptions)+" 项";
    if(parts.isEmpty()){
        QStringList usage;
        if(!task.requirements.isEmpty())usage<<QString("%1 个资源需求").arg(task.requirements.size());
        int spaces=0;
        for(const auto &r:task.resources)if(r.servesAsWorkface() || r.type==ResourceType::Access)++spaces;
        if(spaces)usage<<QString("%1 个作业面").arg(spaces);
        int materials=0;
        for(const auto &r:doc.records())
            if(r.at.section=="MATERIAL_DEMANDS" && value(r,"@id")==taskKey)++materials;
        if(materials)usage<<QString("%1 项材料需求").arg(materials);
        if(!usage.isEmpty())parts<<usage.join(" · ");
    }
    return parts.join(" · ");
}
QVector<SummaryNavigationItem> PflWindow::taskConditionItems(const Activity &task,const text::Input &input) const{
    const Features features=editingDepth.features();
    QVector<SummaryNavigationItem> items;
    QSet<QString> seen;
    auto add=[&](const QString &label,NavigationTarget target,const QString &category,const QString &field,
                 const QString &rowKey,bool inForm,const QString &hint){
        const QString key=target.kind+"|"+target.id+"|"+field+"|"+rowKey+"|"+label;
        if(seen.contains(key))return;
        seen.insert(key);
        SummaryNavigationItem item;
        item.label=label;item.target=std::move(target);item.category=category;item.field=field;
        item.rowKey=rowKey;item.inForm=inForm;item.hint=hint;
        items<<item;
    };
    const QMap<int,Resource> pool=displayResourcePool(input);
    const QString taskKey=text::activityId(task);
    NavigationTarget taskTarget;taskTarget.kind=task.type==ActivityType::Milestone?"event":"task";taskTarget.id=taskKey;
    if(!task.methods.isEmpty()){
        add(QString("施工方式 · %1 项").arg(task.methods.size()),taskTarget,"duration","executionModes",{},true,"施工方式及选择策略");
        for(auto [id,v]:task.methods.asKeyValueRange())for(const auto &q:v.requirements){
            const auto r=pool.value(q.resourceId);
            NavigationTarget target;target.kind="resource";target.id=text::resourceId(r);
            add(QString("XM%1 · %2 · %3").arg(id).arg(v.name,r.name),target,"duration","executionModes",target.id,false,"方式专属设备");
        }
    }
    auto addResource=[&](const Resource &r,const QString &suffix={}){
        if(r.id<=0)return;
        const QString rid=text::resourceId(r);
        if(r.type==ResourceType::Equipment){
            NavigationTarget target;target.kind="resource";target.id=rid;
            add("设备 "+rid+(r.name.isEmpty()?QString():" "+r.name)+suffix,target,"resources","requirementTable",rid,false,"资源需求 / 设备条件");
        }else if(r.servesAsWorkface() || r.type==ResourceType::Access){
            NavigationTarget target;target.kind="resource";target.id=rid;
            add("作业面 "+rid+(r.name.isEmpty()?QString():" "+r.name)+suffix,target,"spatial","spatialResources",rid,false,"作业面条件");
        }else if(r.type==ResourceType::Crew){
            NavigationTarget target;target.kind="resource";target.id=rid;
            add("班组 "+rid+(r.name.isEmpty()?QString():" "+r.name)+suffix,target,"resources","requirementTable",rid,false,"资源需求 / 班组条件");
        }
    };
    for(const auto &q:task.requirements){
        const auto it=pool.constFind(q.resourceId);
        if(it==pool.cend())continue;
        QString suffix;
        if(!features.testFlag(Feature::PhaseOccupancy) &&
           (q.occupancy==OccupancyMode::StartPhase || q.occupancy==OccupancyMode::FinishPhase ||
            q.occupancy==OccupancyMode::UntilReleaseEvent)){
            const QString label=q.occupancy==OccupancyMode::StartPhase?QStringLiteral("开始阶段占用"):
                q.occupancy==OccupancyMode::FinishPhase?QStringLiteral("结束阶段占用"):QStringLiteral("直到释放");
            suffix=QStringLiteral("（")+label+(q.phaseMinutes>0 && q.occupancy!=OccupancyMode::UntilReleaseEvent?
                QStringLiteral(" · %1 分钟").arg(q.phaseMinutes):QString())+QStringLiteral("）");
        }
        addResource(it.value(),suffix);
    }
    for(const auto &r:task.resources)addResource(r);
    // Material demands owned by this task (in-form hidden field preferred).
    for(const auto &r:doc.records()){
        if(r.at.section!="MATERIAL_DEMANDS" || value(r,"@id")!=taskKey)continue;
        const auto mid=value(r,"@material");
        if(mid.isEmpty())continue;
        QString materialName;
        for(const auto &m:doc.records())if(m.at.section=="MATERIALS" && m.at.entity==mid){
            materialName=value(m,"name");break;
        }
        NavigationTarget target;target.kind="material";target.id=mid;target.section="MATERIALS";
        add("材料 "+mid+(materialName.isEmpty()?QString():" "+materialName),target,"materials",
            "materialDemandTree",mid,true,"材料需求 / 材料需求行 "+mid);
    }
    // Explicit/derived dependency links.
    QSet<int> linked;
    for(const auto &d:input.model.dependencies){
        if(d.predecessor==task.id && d.successor!=task.id)linked.insert(d.successor);
        else if(d.successor==task.id && d.predecessor!=task.id)linked.insert(d.predecessor);
    }
    if(!linked.isEmpty()){
        QStringList names;
        for(int id:linked)for(const auto &a:input.model.tasks)if(a.id==id){names<<text::activityId(a);break;}
        add(QString("前后置关系 %1 条").arg(linked.size()),taskTarget,"dependencies","dependencyTree","",true,
            "前后置关系 / 关系列表");
    }
    // Time conditions.
    if(task.earliestStart.isValid())
        add("时间条件：最早开始 "+text::timestamp(task.earliestStart),taskTarget,"duration","earliestStart","",true,
            "工期与生产率 / 日期约束行");
    if(task.noisy)
        add("时间条件：噪音限制",taskTarget,"duration","taskNoisy","",true,"工期与生产率 / 噪音限制行");
    // Crew/process fields when present.
    if(task.crewPolicy()!=Activity::CrewPolicy::None){
        const QString label=task.crewPolicy()==Activity::CrewPolicy::Shared?QStringLiteral("共享班组"):QStringLiteral("独立施工");
        add("班组方式："+label,taskTarget,"basic","taskCrewPolicy","",true,"基本属性 / 高级属性 / 班组方式行");
    }
    if(task.processTemplateId){
        const QString processName=input.catalog.processes.value(*task.processTemplateId).name;
        add("所属工序 "+(processName.isEmpty()?QString::number(*task.processTemplateId):processName),taskTarget,
            "basic","processTemplate","",true,"基本属性 / 高级属性 / 所属工序行");
    }
    if(task.execution.actualCrewId)
        add("实际班组 "+text::resourceId(pool.value(*task.execution.actualCrewId)),taskTarget,"actuals","actualCrew","",true,
            "施工实绩 / 实际班组行");
    // Space conditions and effects.
    for(const auto &r:doc.records()){
        const auto section=r.at.section;
        if(section!="SPACE_CONDITIONS" && section!="SPACE_EFFECTS")continue;
        if(value(r,"@id")!=taskKey && value(r,"@task")!=taskKey)continue;
        const auto rid=value(r,"@resource");
        if(rid.isEmpty())continue;
        const Resource res=pool.value(rid.mid(1).toInt());
        const QString rname=res.name.isEmpty()?QString():QString(" ")+res.name;
        const bool condition=section=="SPACE_CONDITIONS";
        QStringList detail;
        for(auto key:{"handed_over","accessible","restricted","protected","closed","accepted"})
            if(r.fields.contains(key))detail<<QString(key)+"="+value(r,key);
        const QString recordKey=QString(rid)+"#"+QString::number(r.at.line);
        add(QString(condition?"空间前提 ":"完成效果 ")+rid+rname+(detail.isEmpty()?QString():" "+detail.join(",")),
            taskTarget,"spatial",condition?"conditionTree":"effectTree",recordKey,true,
            QString("作业面与空间 / ")+(condition?"空间前提行":"完成效果行"));
    }
    const auto &e=task.execution;
    const bool hasActual=e.status!=ExecutionStatus::Unknown || e.actualStart.isValid() || e.actualFinish.isValid() ||
        e.resumeAt.isValid() || !e.actualWorkIntervals.isEmpty() || !e.actualOccupancy.isEmpty() ||
        e.completedQuantity || e.remainingDurationMinutes.has_value() || e.actualCrewId.has_value();
    if(hasActual){
        QString detail;
        if(e.remainingDurationMinutes)detail="，剩余 "+QString::number(*e.remainingDurationMinutes)+" 分钟";
        add("施工实绩"+(detail.isEmpty()?QString():detail),taskTarget,"actuals","actualStatus","",true,
            "施工实绩 / 状态行");
    }
    // Project calendar exceptions: cross-workspace locate in the calendar editor.
    for(const auto &r:doc.records()){
        if(r.at.section!="CALENDAR_EXCEPTIONS")continue;
        QString date=value(r,"@date");
        if(date.isEmpty())date=r.at.entity;
        if(date.isEmpty())continue;
        const bool resting=value(r,"working")=="false";
        const QString note=value(r,"name");
        const QString label=QString("日历例外 %1 %2%3").arg(date,resting?QStringLiteral("休息"):QStringLiteral("上班"),
            note.isEmpty()?QString():" "+note);
        NavigationTarget target;target.kind="calendarException";target.id=date;
        target.section="CALENDAR_EXCEPTIONS";target.recordKey=navigationKey(r);
        add(label,target,"","","",false,"项目日历例外");
    }
    return items;
}
QString PflWindow::taskConditionSummaryFor(int taskId) const{
    const auto input=doc.snapshot();
    if(!input)return {};
    for(const auto &a:input->model.tasks)if(a.id==taskId)return taskConditionSummary(a,*input);
    return {};
}
void PflWindow::updateProjectUsageSummary(){
    const auto input=doc.snapshot();
    if(!input){
        projectUsageSummary.clear();
        updateEditingDepthWidgets();
        return;
    }
    // Cache by document revision + result identity: pure depth switching and
    // widget refreshes never re-parse the project or invoke the solver.
    if(usageRevision==doc.revision() && usageResultGeneration==resultGeneration){
        updateEditingDepthWidgets();
        return;
    }
    usageRevision=doc.revision();
    usageResultGeneration=resultGeneration;

    // Defined objects come only from the current project definitions.
    QSet<int> defCrew,defEquipment,defSpace,defMaterial,defProcess;
    QMap<int,QString> labels; // stable domain id -> "E1 汽车吊" / "M1 材料" etc.
    QMap<int,QString> families; // domain id -> crew/equipment/space/material/process
    if(input->model.availableResources){
        for(const auto &r:*input->model.availableResources){
            const QString label=text::resourceId(r)+(r.name.isEmpty()?QString():" "+r.name);
            if(r.type==ResourceType::Crew){defCrew.insert(r.id);labels.insert(r.id,label);families.insert(r.id,"crew");}
            else if(r.type==ResourceType::Equipment){defEquipment.insert(r.id);labels.insert(r.id,label);families.insert(r.id,"equipment");}
            else if(r.servesAsWorkface() || r.type==ResourceType::Access){defSpace.insert(r.id);labels.insert(r.id,label);families.insert(r.id,"space");}
        }
    }
    for(const auto &r:doc.records()){
        if(r.at.section=="MATERIALS"){
            const int n=value(r,"@id").mid(1).toInt();
            if(n){defMaterial.insert(n);families.insert(n,"material");
                labels.insert(n,value(r,"@id")+(value(r,"name").isEmpty()?QString():" "+value(r,"name")));}
        }else if(r.at.section=="PROCESSES"){
            const int n=value(r,"@id").mid(1).toInt();
            if(n){defProcess.insert(n);families.insert(n,"process");
                labels.insert(n,value(r,"@id")+(value(r,"name").isEmpty()?QString():" "+value(r,"name")));}
        }
    }

    QSet<int> boundCrew,boundEquipment,boundSpace,boundMaterial,boundProcess;
    bool boundActual=false;
    auto bindResource=[&](int rid,ResourceType type,bool implicitSpace){
        if(families.value(rid)=="crew")boundCrew.insert(rid);
        else if(families.value(rid)=="equipment")boundEquipment.insert(rid);
        else if(families.value(rid)=="space")boundSpace.insert(rid);
        Q_UNUSED(type);Q_UNUSED(implicitSpace);
    };
    for(const auto &a:input->model.tasks){
        for(const auto &v:a.methods)for(const auto &q:v.requirements)bindResource(q.resourceId,ResourceType::Equipment,false);
        for(const auto &q:a.requirements)if(families.contains(q.resourceId))bindResource(q.resourceId,ResourceType::Equipment,false);
        for(const auto &r:a.resources)if(families.contains(r.id))bindResource(r.id,r.type,r.servesAsWorkface()||r.type==ResourceType::Access);
        if(a.execution.actualCrewId && families.value(*a.execution.actualCrewId)=="crew")boundCrew.insert(*a.execution.actualCrewId);
        for(auto [rid,spans]:a.execution.actualOccupancy.asKeyValueRange()){
            Q_UNUSED(spans);
            if(families.contains(rid))bindResource(rid,ResourceType::Equipment,false);
        }
        if(a.processTemplateId && defProcess.contains(*a.processTemplateId))boundProcess.insert(*a.processTemplateId);
        if(a.workTemplateStepId && defProcess.contains(*a.workTemplateStepId))boundProcess.insert(*a.workTemplateStepId);
        const auto &e=a.execution;
        if(e.status!=ExecutionStatus::Unknown || e.actualStart.isValid() || e.actualFinish.isValid() ||
           e.resumeAt.isValid() || !e.actualWorkIntervals.isEmpty() || !e.actualOccupancy.isEmpty() ||
           e.completedQuantity || e.remainingDurationMinutes)
            boundActual=true;
    }
    for(const auto &r:doc.records()){
        const auto section=r.at.section;
        if(section=="MATERIAL_DEMANDS"){
            const int n=value(r,"@material").mid(1).toInt();
            if(defMaterial.contains(n))boundMaterial.insert(n);
        }else if(section=="ACTUAL_CONSUMPTION"){
            const int n=value(r,"@material").mid(1).toInt();
            if(defMaterial.contains(n))boundMaterial.insert(n);
            boundActual=true;
        }else if(section=="DELIVERIES"){
            const int n=value(r,"@id").mid(1).toInt();
            if(defMaterial.contains(n))boundMaterial.insert(n);
        }else if(section=="ACTUALS" || section=="ACTUAL_WORK" || section=="ACTUAL_OCCUPANCY"){
            boundActual=true;
        }else if(section=="SPACE_STATE" || section=="SPACE_CONDITIONS" || section=="SPACE_EFFECTS"){
            const int n=value(r,"@resource").mid(1).toInt();
            if(defSpace.contains(n))boundSpace.insert(n);
        }else if(section=="PATH_NODES" || section=="PATH_SEGMENTS" || section=="ROUTES"){
            const int n=value(r,"@id").mid(1).toInt();
            if(defSpace.contains(n))boundSpace.insert(n);
        }else if(section=="WORK_STEPS" || section=="STEP_LINKS" || section=="PROCESS_LINKS"){
            const int n=value(r,"@process").mid(1).toInt();
            if(defProcess.contains(n))boundProcess.insert(n);
        }
    }
    QSet<int> unboundCrew=defCrew,unboundEquipment=defEquipment,unboundSpace=defSpace,
        unboundMaterial=defMaterial,unboundProcess=defProcess;
    for(int id:boundCrew)unboundCrew.remove(id);
    for(int id:boundEquipment)unboundEquipment.remove(id);
    for(int id:boundSpace)unboundSpace.remove(id);
    for(int id:boundMaterial)unboundMaterial.remove(id);
    for(int id:boundProcess)unboundProcess.remove(id);

    auto labelsFor=[&](const QSet<int> &ids,const QMap<int,QString> &names){
        QList<int> sorted;for(int id:ids)sorted<<id;
        std::sort(sorted.begin(),sorted.end());
        QStringList out;
        for(int id:sorted){
            const auto name=names.value(id);
            out<<(name.isEmpty()?QString::number(id):name);
        }
        if(out.size()>6)return QString("%1 项").arg(out.size());
        return out.join("、");
    };
    auto familyName=[](QString family){
        if(family=="crew")return QStringLiteral("班组");
        if(family=="equipment")return QStringLiteral("设备");
        if(family=="space")return QStringLiteral("空间");
        if(family=="material")return QStringLiteral("材料");
        return QStringLiteral("工序");
    };
    auto joinSet=[&](const QSet<int> &ids,const QString &family){
        return familyName(family)+" "+labelsFor(ids,labels);
    };

    // Set-up facts: calendar exceptions, resource calendar exceptions, space
    // states. Definitions alone do not count as use.
    int calendarExceptions=int(input->model.calendar.exceptions.size())+int(input->catalog.exceptions.size());
    int resourceCalendar=0;
    if(input->model.availableResources)
        for(const auto &r:*input->model.availableResources)
            resourceCalendar+=int(r.availabilityExceptions.size())+int(r.dailyCapacity.size());
    int spaceStates=0;
    for(const auto &r:doc.records())if(r.at.section=="SPACE_STATE")++spaceStates;

    QStringList parts;
    QStringList bound;
    if(!boundCrew.isEmpty())bound<<joinSet(boundCrew,"crew");
    if(!boundEquipment.isEmpty())bound<<joinSet(boundEquipment,"equipment");
    if(!boundSpace.isEmpty())bound<<joinSet(boundSpace,"space");
    if(!boundMaterial.isEmpty())bound<<joinSet(boundMaterial,"material");
    if(!boundProcess.isEmpty())bound<<joinSet(boundProcess,"process");
    if(boundActual)bound<<"施工实绩";
    if(!bound.isEmpty())parts<<"已绑定："+bound.join("、");

    QStringList unbound;
    if(!unboundCrew.isEmpty())unbound<<joinSet(unboundCrew,"crew");
    if(!unboundEquipment.isEmpty())unbound<<joinSet(unboundEquipment,"equipment");
    if(!unboundSpace.isEmpty())unbound<<joinSet(unboundSpace,"space");
    if(!unboundMaterial.isEmpty())unbound<<joinSet(unboundMaterial,"material");
    if(!unboundProcess.isEmpty())unbound<<joinSet(unboundProcess,"process");
    if(!unbound.isEmpty())parts<<"已定义未绑定："+unbound.join("、");

    QStringList settings;
    if(calendarExceptions)settings<<QString("日历例外 %1 项").arg(calendarExceptions);
    if(resourceCalendar)settings<<QString("资源日历 %1 项").arg(resourceCalendar);
    if(spaceStates)settings<<QString("空间状态 %1 项").arg(spaceStates);
    if(!settings.isEmpty())parts<<"已设置："+settings.join("、");

    if(current){
        if(currentResultValid()){
            // Pending and conflicts are reported separately and only from the
            // current valid result.
            const int pendingCount=int(current->pendingTaskIds.size());
            int conflictEntries=0;
            for(const auto &list:current->conflicts)conflictEntries+=int(list.size());
            QStringList stats;
            if(pendingCount)stats<<QString("待排 %1 项").arg(pendingCount);
            if(conflictEntries)stats<<QString("冲突 %1 项").arg(conflictEntries);
            parts<<(stats.isEmpty()?QStringLiteral("本次无待排或冲突"):"本次"+stats.join("、"));
            // Even a feasible schedule can be delayed by explicit binding
            // constraints. Only report objects/codes present in this valid result.
            struct Limit {QSet<int> tasks;QSet<QString> codes;};
            QMap<QString,Limit> limits;
            auto noteLimit=[&](const QString &key,const QString &code,int taskId){
                auto &item=limits[key];item.tasks.insert(taskId);item.codes.insert(code);
            };
            for(auto it=current->causes.cbegin();it!=current->causes.cend();++it){
                for(const auto &c:it.value()){
                    if(!c.binding)continue;
                    if(c.resourceId && families.contains(c.resourceId))
                        noteLimit("r:"+QString::number(c.resourceId),c.code,it.key());
                    else if(c.spaceId && defSpace.contains(c.spaceId))
                        noteLimit("s:"+QString::number(c.spaceId),c.code,it.key());
                    else if(c.materialId && defMaterial.contains(c.materialId))
                        noteLimit("m:"+QString::number(c.materialId),c.code,it.key());
                }
            }
            QStringList limitText;
            for(auto it=limits.cbegin();it!=limits.cend();++it){
                const auto &key=it.key();
                const int id=key.mid(2).toInt();
                const auto &info=it.value();
                QString label;
                if(key.startsWith("r:"))label=familyName(families.value(id))+" "+labels.value(id);
                else if(key.startsWith("s:"))label="空间 "+labels.value(id);
                else label="材料 "+labels.value(id);
                QStringList codes;for(const auto &code:info.codes)codes<<code;
                codes.sort();
                QStringList tasks;for(int tid:info.tasks){
                    for(const auto &a:input->model.tasks)if(a.id==tid){tasks<<text::activityId(a);break;}
                }
                tasks.sort();
                QString reason;
                if(codes.contains("CAPACITY"))reason=QStringLiteral("容量限制");
                else if(codes.contains("RESOURCE_AVAILABLE"))reason=QStringLiteral("资源占用");
                else if(codes.contains("RESOURCE_CALENDAR")||codes.contains("CREW_CALENDAR")||codes.contains("CREW_REST"))
                    reason=QStringLiteral("日历限制");
                else if(codes.contains("MATERIAL_READY")||codes.contains("MATERIAL_SHORTAGE"))
                    reason=QStringLiteral("材料就绪");
                else if(codes.contains("SPACE_READY")||codes.contains("SPACE_WINDOW"))
                    reason=QStringLiteral("空间条件");
                else reason=codes.value(0);
                limitText<<QString("%1（%2，任务 %3）").arg(label,reason,tasks.join("、"));
            }
            if(!limitText.isEmpty())parts<<"限制："+limitText.join("；");
        }else if(current->stale || !current->inputDigest.isEmpty()){
            parts<<"结果已过期，限制原因未更新";
        }else{
            parts<<"结果来源无效，不推断限制原因";
        }
    }else if(!scheduleEvidenceNote.isEmpty()){
        parts<<scheduleEvidenceNote;
    }
    if(parts.isEmpty())parts<<"工程未声明高级模块";
    projectUsageSummary=parts.join(" ｜ ");
    updateEditingDepthWidgets();
}

void PflWindow::previewEditingDepth(int value){
    if(value < 0 || value > 5) return;
    editingDepth.preview = static_cast<EditingDepth>(value);
    updateEditingDepthWidgets();
}

void PflWindow::cancelEditingDepthPreview(){
    if(!editingDepth.preview) return;
    editingDepth.clearPreview();
    updateEditingDepthWidgets();
}

void PflWindow::commitEditingDepth(int value){
    if(value < 0 || value > 5) return;
    const EditingDepth target=static_cast<EditingDepth>(value);
    const bool changes = editingDepth.custom || editingDepth.applied != target;
    editingDepth.clearPreview();
    if(!changes){
        updateEditingDepthWidgets();
        return; // same preset: no write, no UI churn
    }
    editingDepth.custom = false;
    editingDepth.applied = target;
    editingDepth.lastPreset = target;
    applyEditingDepthUi(true);
}

void PflWindow::applyEditingDepthPreset(EditingDepth depth){
    commitEditingDepth(int(depth));
}

void PflWindow::applyEditingDepthUi(bool persist){
    if(applyingEditingDepth) return;
    QScopedValueRollback<bool> guard(applyingEditingDepth, true);
    if(!restoringNavigation) ++counters.depthApplies;
    const Features features = editingDepth.features();
    auto allowedFor=[&](const QString &page){
        if(temporaryView.active && page==temporaryView.targetPage)
            return QStringList{temporaryView.targetSubpage};
        return visibleSubpages(page,features);
    };

    // Work area tabs: keep all registered pages; hide by stable route so
    // indices never shift and drafts/editors stay alive.
    {
        QSignalBlocker block(tabs);
        for(auto it = outerPages.cbegin(); it != outerPages.cend(); ++it){
            const int index = tabs->indexOf(it.value());
            if(index < 0) continue;
            bool visible = workspaceVisible(it.key(), features);
            if(it.key() == "source")
                visible = sourcePinnedByUser || activePage == "source";
            if(temporaryView.active && it.key()==temporaryView.targetPage) visible = true;
            tabs->setTabVisible(index, visible);
        }
        if(chartTabs){
            QSignalBlocker inner(chartTabs);
            const auto allowed=allowedFor("charts");
            if(chartTabs->count() >= 3){
                chartTabs->setTabVisible(0, allowed.contains("gantt"));
                chartTabs->setTabVisible(1, allowed.contains("dual"));
                chartTabs->setTabVisible(2, allowed.contains("single"));
            }
        }
        if(resourceTabs){
            QSignalBlocker inner(resourceTabs);
            const auto allowed=allowedFor("resources");
            if(resourceTabs->count() >= 5){
                resourceTabs->setTabVisible(0, allowed.contains("crew"));
                resourceTabs->setTabVisible(1, allowed.contains("equipment"));
                resourceTabs->setTabVisible(2, allowed.contains("calendar"));
                resourceTabs->setTabVisible(3, allowed.contains("intervals"));
                resourceTabs->setTabVisible(4, allowed.contains("materials"));
            }
        }
        if(spaceTabs){
            QSignalBlocker inner(spaceTabs);
            const QStringList names{"workfaces", "nodes", "segments", "routes", "states", "conditions", "effects"};
            const auto allowed = allowedFor("space");
            for(int i = 0; i < names.size() && i < spaceTabs->count(); ++i)
                spaceTabs->setTabVisible(i, allowed.contains(names[i]));
        }
        if(siteTabs){
            QSignalBlocker inner(siteTabs);
            const QStringList names{"actuals", "materials", "spatial", "timeline"};
            const auto allowed = allowedFor("site");
            for(int i = 0; i < names.size() && i < siteTabs->count(); ++i)
                siteTabs->setTabVisible(i, allowed.contains(names[i]));
        }
        if(catalogTabs){
            QSignalBlocker inner(catalogTabs);
            const auto allowed=allowedFor("catalog");
            const QStringList names{"processes","steps","step_links","links","instances","library"};
            for(int i = 0; i < catalogTabs->count(); ++i)
                catalogTabs->setTabVisible(i, i<names.size()?allowed.contains(names[i]):true);
        }
        if(analysisTabs){
            QSignalBlocker inner(analysisTabs);
            const auto allowed=allowedFor("analysis");
            const QStringList names{"report","chain","bottlenecks","compare","history"};
            for(int i = 0; i < analysisTabs->count(); ++i)
                analysisTabs->setTabVisible(i, i<names.size()?allowed.contains(names[i]):true);
        }
    }

    // Safe landing: keep the current page if still visible; keep a visible
    // subpage or choose the first visible subpage; otherwise fall back to tasks.
    QString page = activePage;
    QString sub = activeSubpage;
    const bool temporaryPage = temporaryView.active && page==temporaryView.targetPage;
    if(page == "source"){
        // Source is on-demand at every depth and stays visible while viewed.
    }else if(page.isEmpty() || (!workspaceVisible(page, features) && !temporaryPage)){
        page = "tasks";
        sub = "tree";
    }else{
        const auto allowed = allowedFor(page);
        if(!allowed.contains(sub)){
            sub = allowed.isEmpty()?QString():allowed.first();
            if(sub.isEmpty()){ page = "tasks"; sub = "tree"; }
        }
    }
    if(page==activePage && sub==activeSubpage) setActiveState(page,sub);
    else navigate(page,sub);

    // Task columns: keep the header's current order/widths and only change
    // section visibility. Feature-owned columns are hidden temporarily; user
    // visibility preferences are never overwritten by a depth switch.
    auto *header = rows ? rows->header() : nullptr;
    if(header){
        const auto saved = loadTaskColumns(preferenceKey());
        for(const auto &def : taskColumnDefs()){
            const bool featureVisible = columnVisible(def.logical, features);
            const bool userVisible = def.key == "name" || saved.visible.contains(def.key);
            header->setSectionHidden(def.logical, !(featureVisible && userVisible));
        }
    }
    updateTemporaryBar();
    applyFeatureGating();
    updateEditingDepthWidgets();
    updateActions();
    if(updateTaskActions) updateTaskActions();
    if(persist) saveEditingDepthPreferences();
}

void PflWindow::updateTemporaryBar(){
    if(!temporaryBar)return;
    temporaryBar->setVisible(temporaryView.active);
    if(temporaryLabel && temporaryView.active){
        QString text="临时展开 · 返回原视图";
        if(!temporaryView.returnPage.isEmpty())
            text+=QString("（原 %1 / %2）").arg(temporaryView.returnPage,temporaryView.returnSubpage);
        temporaryLabel->setText(text);
        temporaryLabel->setAccessibleName(text);
    }
}
bool PflWindow::beginTemporaryView(const QString &page,const QString &subpage,Features required,
                                   const QString &focusObject){
    const Features expanded=editingDepth.features()|required;
    if(!outerPages.contains(page))return false;
    QString want=resolveSubpage(page,subpage,expanded);
    if(want.isEmpty() && !(page=="space" && subpage=="workfaces"))return false;
    if(want.isEmpty())want=subpage;
    if(!temporaryView.active){
        temporaryView.active=true;
        temporaryView.returnPage=activePage;
        temporaryView.returnSubpage=activeSubpage;
        temporaryView.returnTaskId=rows && rows->currentItem()?rows->currentItem()->data(0,Qt::UserRole).toInt():0;
        if(auto *tree=primaryTreeFor(activePage,activeSubpage); tree && tree->currentItem()){
            temporaryView.returnTreeName=tree->objectName();
            temporaryView.returnTreeKey=treeSelectionKey(tree->currentItem());
        }
        auto *fw=QApplication::focusWidget();
        temporaryView.returnFocus=fw?fw->objectName():QString();
        temporaryView.added=required & ~editingDepth.features();
        editingDepth.temporary |= temporaryView.added;
        temporaryView.sourcePinnedBefore=sourcePinnedByUser;
    }else{
        editingDepth.temporary |= (required & ~editingDepth.features());
    }
    temporaryView.targetPage=page;
    temporaryView.targetSubpage=want;
    applyEditingDepthUi(false);
    navigate(page,want,true);
    scheduleEditingFocus(focusObject);
    return true;
}
void PflWindow::endTemporaryView(){
    if(!temporaryView.active)return;
    const auto saved=temporaryView;
    temporaryView=TemporaryView{};
    editingDepth.temporary=Feature::None;
    sourcePinnedByUser=saved.sourcePinnedBefore;
    applyEditingDepthUi(false);
    const Features features=editingDepth.features();
    QString page=saved.returnPage,sub=saved.returnSubpage;
    if(page.isEmpty() || (!workspaceVisible(page,features) && page!="source")){
        page="tasks";sub="tree";
    }else{
        const auto allowed=visibleSubpages(page,features);
        if(!allowed.contains(sub))sub=resolveSubpage(page,{},features);
        if(sub.isEmpty()){page="tasks";sub="tree";}
    }
    bool missing=false;
    if(saved.returnTaskId>0 && !taskRows.contains(saved.returnTaskId))missing=true;
    if(!missing && !saved.returnTreeName.isEmpty() && !saved.returnTreeKey.isEmpty()){
        // The original object may have been deleted while the temporary view was open.
        bool found=false;
        if(auto *tree=findChild<QTreeWidget *>(saved.returnTreeName)){
            QTreeWidgetItemIterator it(tree);
            for(;*it;++it)if(treeSelectionKey(*it)==saved.returnTreeKey){found=true;break;}
        }
        if(!found)missing=true;
    }
    if(missing){
        navigate("tasks","tree");
        rows->clearSelection();
        rows->setCurrentItem(nullptr);
        statusBar()->showMessage("原对象已删除，已回到安全页面（任务）",6000);
        ++navigationFocusToken;
        return;
    }
    navigate(page,sub);
    if(saved.returnTaskId>0 && taskRows.contains(saved.returnTaskId)){
        auto *item=taskRows.value(saved.returnTaskId);
        for(auto *ancestor=item->parent();ancestor;ancestor=ancestor->parent())ancestor->setExpanded(true);
        rows->setCurrentItem(item);
        rows->scrollToItem(item);
    }else if(!saved.returnTreeName.isEmpty() && !saved.returnTreeKey.isEmpty()){
        if(auto *tree=findChild<QTreeWidget *>(saved.returnTreeName)){
            QTreeWidgetItemIterator it(tree);
            for(;*it;++it)if(treeSelectionKey(*it)==saved.returnTreeKey){
                tree->setCurrentItem(*it);tree->scrollToItem(*it);break;
            }
        }
    }
    resumeSuspendedTaskDialog();
    scheduleEditingFocus(saved.returnFocus);
}
void PflWindow::resumeSuspendedTaskDialog(){
    if(!suspendedTaskResume)return;
    auto resume=std::move(suspendedTaskResume);
    suspendedTaskResume=nullptr;
    resume();
}
void PflWindow::openWorkfaceCapacityManager(){
    if(!editingDepth.features().testFlag(Feature::WorkfaceCapacity)){
        statusBar()->showMessage("当前编辑深度未开启作业面容量",5000);
        return;
    }
    beginTemporaryView("space","workfaces",Feature::WorkfaceCapacity);
}

void PflWindow::openEditingDepthCustomDialog(){
    QDialog dialog(this);
    dialog.setObjectName("editingDepthCustomDialog");
    dialog.setWindowTitle("自定义编辑深度");
    dialog.setMinimumWidth(520);
    auto *layout = new QVBoxLayout(&dialog);
    auto *hint = new QLabel("基础任务、甘特图、基本分析和诊断始终保留。勾选日常需要的可选模块；确认后仍是自定义模式，取消不写偏好。");
    hint->setWordWrap(true);
    layout->addWidget(hint);

    const QStringList initial = initialCustomModuleKeys(editingDepth);
    QVector<QCheckBox *> boxes;
    auto *group = new QGroupBox("可选模块");
    auto *grid = new QVBoxLayout(group);
    for(const auto &module : editingModules()){
        auto *box = new QCheckBox(QString("%1（%2 起）").arg(module.title, editingDepthCode(module.preset)));
        box->setObjectName("module_" + module.key);
        box->setProperty("moduleKey", module.key);
        box->setChecked(initial.contains(module.key));
        box->setToolTip(module.description);
        box->setAccessibleDescription(module.description);
        grid->addWidget(box);
        boxes << box;
    }
    layout->addWidget(group);

    auto applyPreset = [boxes](EditingDepth depth){
        const auto keys = moduleKeysForFeatures(presetFeatures(depth));
        for(auto *box : boxes) box->setChecked(keys.contains(box->property("moduleKey").toString()));
    };
    auto *loadRow = new QHBoxLayout;
    auto *presetCombo = new QComboBox;
    presetCombo->setObjectName("editingDepthCustomPreset");
    for(const auto &preset : editingDepthPresets())
        presetCombo->addItem(editingDepthDisplayName(preset.depth), int(preset.depth));
    presetCombo->setCurrentIndex(std::max(0, int(editingDepth.sliderValue())));
    auto *loadButton = new QPushButton("从预设载入");
    loadButton->setObjectName("editingDepthCustomLoadPreset");
    loadButton->setAutoDefault(false);
    auto *reset = new QPushButton("恢复 L1 默认");
    reset->setObjectName("editingDepthCustomResetL1");
    reset->setAutoDefault(false);
    connect(loadButton, &QPushButton::clicked, &dialog, [applyPreset, presetCombo]{
        applyPreset(static_cast<EditingDepth>(presetCombo->currentData().toInt()));
    });
    connect(reset, &QPushButton::clicked, &dialog, [applyPreset]{ applyPreset(EditingDepth::L1); });
    loadRow->addWidget(new QLabel("预设"));
    loadRow->addWidget(presetCombo, 1);
    loadRow->addWidget(loadButton);
    loadRow->addWidget(reset);
    layout->addLayout(loadRow);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText("应用自定义");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    layout->addWidget(buttons);
    if(dialog.exec() != QDialog::Accepted) return;

    const auto keys = checkedModuleKeys(boxes);
    if(!editingDepth.custom) editingDepth.lastPreset = editingDepth.applied;
    editingDepth.customSet = moduleFeatures(keys);
    editingDepth.customDefined = true;
    editingDepth.custom = true;
    editingDepth.applied = editingDepth.lastPreset; // nearest preset reference
    editingDepth.clearPreview();
    applyEditingDepthUi(true);
}

void PflWindow::openEditingDepthCompactPopup(){
    QDialog *popup = new QDialog(this);
    popup->setObjectName("editingDepthCompactPopup");
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setWindowTitle("编辑深度");
    auto *layout = new QVBoxLayout(popup);
    auto *slider = new EditingDepthSlider(popup);
    slider->setObjectName("editingDepthCompactSlider");
    slider->setMinimumWidth(380);
    slider->setAppliedValue(int(editingDepth.sliderValue()));
    slider->setCustomMode(editingDepth.custom);
    auto *current = new QLabel(editingDepthCurrentText(), popup);
    current->setObjectName("editingDepthCompactCurrent");
    current->setTextFormat(Qt::PlainText);
    // Long preview summaries must not resize the popup mid-drag; otherwise the
    // release coordinate would map to a different tick than the one previewed.
    current->setWordWrap(true);
    current->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    current->setMinimumWidth(0);
    auto *hint = new QLabel("切换只改变界面显示，已设置的条件仍参与排程。", popup);
    hint->setWordWrap(true);
    auto *custom = new QPushButton("自定义…", popup);
    custom->setObjectName("editingDepthCompactCustom");
    custom->setAutoDefault(false);
    auto *row = new QHBoxLayout;
    row->addWidget(current, 1);
    row->addWidget(custom);
    layout->addWidget(slider);
    layout->addLayout(row);
    layout->addWidget(hint);
    // Hint: preview updates the shared controller; it never applies until release.
    QObject::connect(slider, &EditingDepthSlider::previewRequested, popup, [this, current, slider](int value){
        previewEditingDepth(value);
        const auto target=static_cast<EditingDepth>(value);
        current->setText(editingDepthPreviewSummary(target));
        current->setToolTip(editingDepthPreviewDetails(target)+"\n松开应用，Esc 取消。");
        slider->setAccessibleDescription(
            editingDepthPreviewDetails(target).replace('\n',"；")+" 松开应用，Esc 取消。");
    });
    QObject::connect(slider, &EditingDepthSlider::commitRequested, popup, [this, popup](int value){
        commitEditingDepth(value);
        popup->accept();
    });
    QObject::connect(slider, &EditingDepthSlider::cancelRequested, popup, [this, current]{
        cancelEditingDepthPreview();
        current->setText(editingDepthCurrentText());
        current->setToolTip({});
    });
    QObject::connect(custom, &QPushButton::clicked, popup, [this, popup]{
        const bool wasCustom = editingDepth.custom;
        const EditingDepth before = editingDepth.applied;
        openEditingDepthCustomDialog();
        if(editingDepth.custom != wasCustom || editingDepth.applied != before) popup->accept();
    });
    QObject::connect(popup, &QDialog::finished, this, [this, slider]{
        Q_UNUSED(slider);
        cancelEditingDepthPreview();
    });
    QTimer::singleShot(0, slider, [slider]{ slider->setFocus(); });
    popup->setFixedWidth(420);
    popup->resize(420, 190);
    popup->exec();
}

void PflWindow::resizeEvent(QResizeEvent *event){
    QMainWindow::resizeEvent(event);
    if(!editingDepthPanel) return;
    // Narrow windows collapse the inline controls into a compact entry that
    // opens the same six-tick slider and custom action in a popup.
    // The inline controls share the project toolbar with schedule actions and
    // the finish card, so collapse earlier than the old standalone row did.
    const bool narrow = width() < 1120;
    if(narrow && editingDepthSlider && editingDepthSlider->gestureActive())
        editingDepthSlider->cancelGesture();
    if(editingDepthLabel) editingDepthLabel->setVisible(!narrow);
    if(editingDepthSlider) editingDepthSlider->setVisible(!narrow);
    if(editingDepthCurrent) editingDepthCurrent->setVisible(!narrow);
    if(editingDepthCustomButton) editingDepthCustomButton->setVisible(!narrow);
    if(editingDepthCompactButton) editingDepthCompactButton->setVisible(narrow);
}

void PflWindow::openMissingModulesDialog(Feature context){
    Q_UNUSED(context);
    const Features features=editingDepth.features();
    struct Landing {QString page,sub;};
    auto landingFor=[this](const QString &key)->Landing{
        if(key=="logic")return Landing{"tasks","tree"};
        if(key=="calendar")return Landing{"calendar","month"};
        if(key=="crew")return Landing{"resources","crew"};
        if(key=="executionModes")return Landing{"tasks","tree"};
        if(key=="equipment")return Landing{"resources","equipment"};
        if(key=="resourceCalendar")return Landing{"resources","calendar"};
        if(key=="processLibrary")return Landing{"catalog","processes"};
        if(key=="workfaceCapacity")return Landing{"space","workfaces"};
        if(key=="spaceState")return Landing{"space","states"};
        if(key=="transportPath")return Landing{"space","nodes"};
        if(key=="materialSupply")return Landing{"resources","materials"};
        if(key=="phaseOccupancy")return Landing{"site","timeline"};
        if(key=="actualProgress")return Landing{"site","actuals"};
        return Landing{"tasks","tree"};
    };
    auto landingTitle=[this](const Landing &landing,const QString &key){
        Q_UNUSED(key);
        QHash<QString,QString> pages{{"tasks","任务"},{"charts","进度图"},{"calendar","日历"},{"resources","资源"},
            {"catalog","工序库"},{"space","空间与路径"},{"site","现场"},{"analysis","分析"}};
        QHash<QString,QString> subs{{"tree","任务树"},{"month","项目月历"},{"crew","班组"},{"equipment","设备"},
            {"calendar","资源日历"},{"materials","材料"},{"processes","工序标准"},{"workfaces","作业面/通道"},
            {"nodes","路径"},{"states","空间状态"},{"routes","路线"},{"timeline","现场时间线"},{"actuals","实绩"}};
        return pages.value(landing.page,landing.page)+" → "+subs.value(landing.sub,landing.sub);
    };
    QVector<const EditingModuleDef *> missingModules;
    for(const auto &module:editingModules()){
        const Features missing=module.features & ~features;
        if(missing!=Feature::None)missingModules<<&module;
    }
    QDialog dialog(this);
    dialog.setObjectName("editingDepthMoreSettings");
    dialog.setWindowTitle("更多设置");
    dialog.setMinimumWidth(620);
    auto *layout=new QVBoxLayout(&dialog);
    auto *intro=new QLabel(missingModules.isEmpty()
        ? QStringLiteral("当前编辑深度已显示全部可选模块。")
        : QStringLiteral("以下模块当前未显示完整；它们已设置的约束仍参与排程。可仅本次临时打开，或明确切换到对应预设。"));
    intro->setWordWrap(true);
    layout->addWidget(intro);
    auto *status=new QLabel;
    status->setObjectName("moreSettingsStatus");
    status->setWordWrap(true);
    status->setStyleSheet("color:#8a5a00;");
    status->setVisible(false);
    layout->addWidget(status);
    if(missingModules.isEmpty()){
        auto *empty=new QLabel(QStringLiteral("没有缺失模块。可继续使用“自定义…”调整组合。"));
        empty->setObjectName("moreEmpty");
        empty->setWordWrap(true);
        layout->addWidget(empty);
    }
    QString requestedTempOpen,requestedCustom;
    std::optional<EditingDepth> requestedSwitch;
    for(const auto *module:missingModules){
        auto *group=new QGroupBox(QString("%1（%2 起）").arg(module->title,editingDepthDisplayName(module->preset)),&dialog);
        group->setObjectName("moreGroup_"+module->key);
        auto *row=new QVBoxLayout(group);
        auto *purpose=new QLabel(QStringLiteral("用途：")+module->description);
        purpose->setObjectName("morePurpose_"+module->key);
        purpose->setWordWrap(true);
        row->addWidget(purpose);
        const Features missing=module->features & ~features;
        if((features & module->features)!=Feature::None){
            QStringList names;
            for(int bit=0;bit<31;++bit){
                const Feature f=Feature(1u<<bit);
                if(missing.testFlag(f))names<<featureDisplayName(f);
            }
            auto *partial=new QLabel(QStringLiteral("部分开放，缺少：")+names.join("、"));
            partial->setObjectName("moreMissing_"+module->key);
            partial->setWordWrap(true);
            row->addWidget(partial);
        }
        auto *actions=new QHBoxLayout;
        auto *preset=new QLabel("对应预设："+editingDepthDisplayName(module->preset));
        actions->addWidget(preset,1);
        auto *tempOpen=new QPushButton("仅本次打开",group);
        tempOpen->setObjectName("moreTemp_"+module->key);
        tempOpen->setAutoDefault(false);
        tempOpen->setToolTip("临时展开该模块并打开"+landingTitle(landingFor(module->key),module->key)+"，返回后恢复原视图，不写入长期偏好");
        auto *switchButton=new QPushButton("切换至 "+editingDepthCode(module->preset),group);
        switchButton->setObjectName("moreSwitch_"+module->key);
        switchButton->setAutoDefault(false);
        switchButton->setToolTip("明确切换到预设 "+editingDepthDisplayName(module->preset)+"，并保留上次自定义组合");
        actions->addWidget(tempOpen);
        actions->addWidget(switchButton);
        row->addLayout(actions);
        layout->addWidget(group);
        connect(tempOpen,&QPushButton::clicked,&dialog,[&,module,landing=landingFor(module->key),tempOpen]{
            const bool taskSelected=activePage=="tasks" && rows && rows->currentItem() &&
                rows->currentItem()->data(0,Qt::UserRole).isValid();
            const bool alreadyThere=activePage==landing.page;
            if(!taskSelected && !alreadyThere){
                const QString text=QStringLiteral("请先在任务表选择一个目标任务，或进入“%1”管理页后再点“仅本次打开”。")
                    .arg(landingTitle(landing,module->key));
                status->setText(text);status->setVisible(true);
                statusBar()->showMessage(text,6000);
                tempOpen->setFocus();
                return;
            }
            requestedTempOpen=module->key;
            dialog.accept();
        });
        connect(switchButton,&QPushButton::clicked,&dialog,[&,preset=module->preset]{
            requestedSwitch=preset;
            dialog.accept();
        });
    }
    auto *buttons=new QHBoxLayout;
    auto *custom=new QPushButton("自定义…",&dialog);
    custom->setObjectName("editingDepthMoreCustom");
    custom->setAutoDefault(false);
    custom->setToolTip("打开自定义编辑深度，按模块调整并单独记忆");
    auto *close=new QPushButton("取消",&dialog);
    close->setObjectName("editingDepthMoreClose");
    close->setAutoDefault(false);
    buttons->addWidget(custom);
    buttons->addStretch();
    buttons->addWidget(close);
    layout->addLayout(buttons);
    connect(custom,&QPushButton::clicked,&dialog,[&]{
        requestedCustom="custom";
        dialog.accept();
    });
    connect(close,&QPushButton::clicked,&dialog,&QDialog::reject);
    if(dialog.exec()!=QDialog::Accepted)return;
    if(!requestedTempOpen.isEmpty()){
        const auto *module=editingModuleByKey(requestedTempOpen);
        if(module){
            const auto landing=landingFor(module->key);
            if(!beginTemporaryView(landing.page,landing.sub,module->features)){
                statusBar()->showMessage(QStringLiteral("无法临时打开模块：")+module->title,6000);
            }
        }
        return;
    }
    if(requestedSwitch){
        // Explicit switch commits exactly once; the previous custom combination
        // stays stored by the controller and is preserved on restart.
        commitEditingDepth(int(*requestedSwitch));
        return;
    }
    if(!requestedCustom.isEmpty())openEditingDepthCustomDialog();
}
}
