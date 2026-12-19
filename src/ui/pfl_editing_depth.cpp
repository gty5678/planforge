#include "pfl_window_p.h"
#include "pfl_display.h"
#include "pfl_forms.h"
#include "pfl_form_p.h"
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

QString PflWindow::editingDepthCurrentText() const{
    if(editingDepth.preview)
        return "预览 " + editingDepthDisplayName(*editingDepth.preview);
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
            const auto &preset = editingDepthPreset(*editingDepth.preview);
            editingDepthSlider->setAccessibleDescription(QString("预览 %1：%2。松开应用，Esc 取消。")
                .arg(editingDepthDisplayName(preset.depth), preset.summary));
        }else{
            editingDepthSlider->setAccessibleDescription(text + "；切换只改变界面显示，已设置的条件仍参与排程。");
        }
    }
    if(editingDepthCurrent){
        editingDepthCurrent->setText(text);
        editingDepthCurrent->setAccessibleName("当前编辑深度：" + text);
        if(editingDepth.preview){
            const auto &preset = editingDepthPreset(*editingDepth.preview);
            QString tip = QString("预览 %1：%2\n新增：%3\n切换只改变界面显示，已设置的条件仍参与排程。")
                .arg(editingDepthDisplayName(preset.depth), preset.summary, preset.additions.join("、"));
            editingDepthCurrent->setToolTip(tip);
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
    for(const auto &q:task.requirements){
        const auto r=pool.value(q.resourceId);
        if(r.type==ResourceType::Equipment && !features.testFlag(Feature::Equipment))hidden<<"设备";
        if(r.servesAsWorkface() && !features.testFlag(Feature::WorkfaceCapacity) &&
           !features.testFlag(Feature::SpaceState))hidden<<"作业面容量";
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

    auto idsText=[](const QSet<int> &ids){
        QStringList out;for(int id:ids)out<<QString::number(id);
        std::sort(out.begin(),out.end());
        if(out.size()>4)return QString("%1 项").arg(out.size());
        return out.join("、");
    };
    QSet<int> defCrew,defEquipment,defSpace,defMaterial,defProcess;
    if(input->model.availableResources){
        for(const auto &r:*input->model.availableResources){
            if(r.type==ResourceType::Crew)defCrew.insert(r.id);
            else if(r.type==ResourceType::Equipment)defEquipment.insert(r.id);
            else if(r.servesAsWorkface() || r.type==ResourceType::Access)defSpace.insert(r.id);
        }
    }
    for(const auto &r:doc.records()){
        if(r.at.section=="MATERIALS"){
            const int n=value(r,"@id").mid(1).toInt();if(n)defMaterial.insert(n);
        }else if(r.at.section=="PROCESSES"){
            const int n=value(r,"@id").mid(1).toInt();if(n)defProcess.insert(n);
        }
    }
    QSet<int> useCrew,useEquipment,useSpace,useMaterial,useProcess;
    bool useActual=false;
    for(const auto &a:input->model.tasks){
        if(a.crewPolicy()!=Activity::CrewPolicy::None)for(int id:defCrew)useCrew.insert(id);
        for(const auto &r:a.resources){
            if(r.type==ResourceType::Crew)useCrew.insert(r.id);
            else if(r.type==ResourceType::Equipment)useEquipment.insert(r.id);
            else if(r.servesAsWorkface() || r.type==ResourceType::Access)useSpace.insert(r.id);
        }
        for(const auto &q:a.requirements){
            if(defCrew.contains(q.resourceId))useCrew.insert(q.resourceId);
            else if(defEquipment.contains(q.resourceId))useEquipment.insert(q.resourceId);
            else if(defSpace.contains(q.resourceId))useSpace.insert(q.resourceId);
        }
        if(a.processTemplateId || a.workTemplateStepId || a.templateInstanceId){
            if(a.processTemplateId)useProcess.insert(*a.processTemplateId);
            else if(a.workTemplateStepId)useProcess.insert(*a.workTemplateStepId);
        }
        if(a.execution.actualCrewId)useCrew.insert(*a.execution.actualCrewId);
        for(auto [rid,spans]:a.execution.actualOccupancy.asKeyValueRange()){
            Q_UNUSED(spans);
            if(defCrew.contains(rid))useCrew.insert(rid);
            if(defEquipment.contains(rid))useEquipment.insert(rid);
            if(defSpace.contains(rid))useSpace.insert(rid);
        }
        const auto &e=a.execution;
        if(e.status!=ExecutionStatus::Unknown || e.actualStart.isValid() || e.actualFinish.isValid() ||
           e.resumeAt.isValid() || !e.actualWorkIntervals.isEmpty() || !e.actualOccupancy.isEmpty() ||
           e.completedQuantity || e.remainingDurationMinutes)
            useActual=true;
    }
    for(const auto &d:input->model.dependencies){
        for(const auto &a:input->model.tasks)
            if(a.id==d.predecessor || a.id==d.successor){
                if(a.processTemplateId)useProcess.insert(*a.processTemplateId);
            }
    }
    for(const auto &r:doc.records()){
        const auto section=r.at.section;
        if(section=="MATERIAL_DEMANDS"){
            const int n=value(r,"@material").mid(1).toInt();
            if(n)useMaterial.insert(n);
        }else if(section=="ACTUAL_CONSUMPTION"){
            const int n=value(r,"@material").mid(1).toInt();
            if(n)useMaterial.insert(n);
            useActual=true;
        }else if(section=="DELIVERIES"){
            const int n=value(r,"@id").mid(1).toInt();
            if(n)useMaterial.insert(n);
        }else if(section=="ACTUALS" || section=="ACTUAL_WORK" || section=="ACTUAL_OCCUPANCY"){
            useActual=true;
        }else if(section=="SPACE_STATE" || section=="SPACE_CONDITIONS" || section=="SPACE_EFFECTS"){
            const int n=value(r,"@resource").mid(1).toInt();
            if(n)useSpace.insert(n);
        }else if(section=="PATH_NODES" || section=="PATH_SEGMENTS" || section=="ROUTES"){
            const int n=value(r,"@id").mid(1).toInt();
            if(n && defSpace.contains(n))useSpace.insert(n);
        }else if(section=="PROCESSES" || section=="WORK_STEPS" || section=="STEP_LINKS"){
            const int n=value(r,"@process").mid(1).toInt();
            if(n)useProcess.insert(n);
        }
    }
    auto boundOnly=[&](const QSet<int> &defs,const QSet<int> &used){
        QSet<int> out;for(int id:used)if(defs.isEmpty() || defs.contains(id) || true)out.insert(id);
        return out;
    };
    const QSet<int> usedCrew=boundOnly(defCrew,useCrew), usedEquipment=boundOnly(defEquipment,useEquipment);
    const QSet<int> usedSpace=boundOnly(defSpace,useSpace), usedMaterial=boundOnly(defMaterial,useMaterial);
    const QSet<int> usedProcess=boundOnly(defProcess,useProcess);
    QSet<int> unboundCrew=defCrew,unboundEquipment=defEquipment,unboundSpace=defSpace,
        unboundMaterial=defMaterial,unboundProcess=defProcess;
    for(int id:usedCrew)unboundCrew.remove(id);
    for(int id:usedEquipment)unboundEquipment.remove(id);
    for(int id:usedSpace)unboundSpace.remove(id);
    for(int id:usedMaterial)unboundMaterial.remove(id);
    for(int id:usedProcess)unboundProcess.remove(id);

    // Set-up facts: calendar exceptions, resource calendar exceptions, space
    // confirmed states. Definitions alone do not count as use.
    int calendarExceptions=int(input->model.calendar.exceptions.size())+int(input->catalog.exceptions.size());
    int resourceCalendar=0;
    if(input->model.availableResources)
        for(const auto &r:*input->model.availableResources)
            resourceCalendar+=int(r.availabilityExceptions.size())+int(r.dailyCapacity.size());
    int spaceStates=0;
    for(const auto &r:doc.records()){
        if(r.at.section=="SPACE_STATE")++spaceStates;
        if(r.at.section=="PATH_NODES" || r.at.section=="PATH_SEGMENTS" || r.at.section=="ROUTES")++resourceCalendar;
    }

    QStringList parts;
    QStringList used;
    if(!usedCrew.isEmpty())used<<"班组 "+idsText(usedCrew);
    if(!usedEquipment.isEmpty())used<<"设备 "+idsText(usedEquipment);
    if(!usedProcess.isEmpty())used<<"工序 "+idsText(usedProcess);
    if(!usedSpace.isEmpty())used<<"空间 "+idsText(usedSpace);
    if(!usedMaterial.isEmpty())used<<"材料 "+idsText(usedMaterial);
    if(useActual)used<<"施工实绩";
    if(!used.isEmpty())parts<<"工程已使用 "+used.join("、");

    QStringList unbound;
    if(!unboundCrew.isEmpty())unbound<<"班组 "+idsText(unboundCrew);
    if(!unboundEquipment.isEmpty())unbound<<"设备 "+idsText(unboundEquipment);
    if(!unboundProcess.isEmpty())unbound<<"工序 "+idsText(unboundProcess);
    if(!unboundSpace.isEmpty())unbound<<"空间 "+idsText(unboundSpace);
    if(!unboundMaterial.isEmpty())unbound<<"材料 "+idsText(unboundMaterial);
    if(!unbound.isEmpty())parts<<"已定义未绑定 "+unbound.join("、");

    QStringList settings;
    if(calendarExceptions)settings<<QString("日历例外 %1 项").arg(calendarExceptions);
    if(resourceCalendar)settings<<QString("资源/路径设置 %1 项").arg(resourceCalendar);
    if(spaceStates)settings<<QString("空间状态 %1 项").arg(spaceStates);
    if(!settings.isEmpty())parts<<"已设置 "+settings.join("、");

    if(current){
        if(currentResultValid()){
            const int pending=int(current->pending.size());
            const int conflicts=int(current->conflicts.size());
            if(pending || conflicts){
                QStringList limit;
                if(pending)limit<<QString("%1 项待排").arg(pending);
                if(conflicts){
                    const auto first=current->conflicts.first();
                    QString code=first.isEmpty()?"约束":first.first().code;
                    limit<<QString("%1（%2 项）").arg(code).arg(conflicts);
                }
                parts<<"本次限制 "+limit.join("、");
            }else parts<<"本次限制 无（当前结果有效）";
        }else if(current->stale || !current->inputDigest.isEmpty()){
            parts<<"结果已过期，限制原因未更新";
        }else parts<<"结果来源无效，不推断限制原因";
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
    ++counters.depthApplies;
    const Features features = editingDepth.features();
    auto allowedFor=[&](const QString &page){
        if(temporaryView.active && page==temporaryView.targetPage)
            return QStringList{temporaryView.targetSubpage};
        return visibleSubpages(page,features);
    };

    // Work area tabs: keep all eight registered pages; hide by stable route so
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
bool PflWindow::beginTemporaryView(const QString &page,const QString &subpage,Feature required,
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
    if(!focusObject.isEmpty())
        QTimer::singleShot(0,this,[this,focusObject]{
            if(auto *field=findChild<QWidget *>(focusObject))field->setFocus();
        });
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
    navigate(page,sub);
    if(saved.returnTaskId>0 && taskRows.contains(saved.returnTaskId)){
        auto *item=taskRows.value(saved.returnTaskId);
        for(auto *ancestor=item->parent();ancestor;ancestor=ancestor->parent())ancestor->setExpanded(true);
        rows->setCurrentItem(item);
        rows->scrollToItem(item);
    }
    if(!saved.returnFocus.isEmpty())
        QTimer::singleShot(0,this,[this,saved]{
            if(auto *field=findChild<QWidget *>(saved.returnFocus))field->setFocus();
        });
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
    slider->setMinimumWidth(320);
    slider->setAppliedValue(int(editingDepth.sliderValue()));
    slider->setCustomMode(editingDepth.custom);
    auto *current = new QLabel(editingDepthCurrentText(), popup);
    current->setObjectName("editingDepthCompactCurrent");
    current->setTextFormat(Qt::PlainText);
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
        const auto &preset = editingDepthPreset(static_cast<EditingDepth>(value));
        current->setText("预览 " + editingDepthDisplayName(preset.depth));
        current->setToolTip(QString("%1\n新增：%2").arg(preset.summary, preset.additions.join("、")));
        slider->setAccessibleDescription(QString("预览 %1：%2。松开应用，Esc 取消。")
            .arg(editingDepthDisplayName(preset.depth), preset.summary));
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
    popup->resize(380, 170);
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
    const Features features = editingDepth.features();
    QStringList rows;
    for(const auto &module : editingModules()){
        const bool available = (module.features & features) == module.features ||
            (features & module.features) != Feature::None;
        const bool complete = (module.features & ~features) == Feature::None;
        if(complete) continue;
        rows << QString("· %1（%2 起）：%3%4").arg(module.title, editingDepthDisplayName(module.preset),
            module.description, available ? "（已部分开启）" : "");
    }
    QMessageBox box(this);
    box.setObjectName("editingDepthMoreSettings");
    box.setWindowTitle("更多设置");
    box.setIcon(QMessageBox::Information);
    box.setText("当前编辑深度未显示以下模块。它们仍参与排程计算。");
    box.setInformativeText(rows.isEmpty() ? "当前已显示全部可选模块。" : rows.join("\n"));
    auto *apply = rows.isEmpty() ? nullptr : box.addButton("打开自定义…", QMessageBox::ActionRole);
    box.addButton("关闭", QMessageBox::RejectRole);
    box.exec();
    if(apply && box.clickedButton() == apply) openEditingDepthCustomDialog();
}
}
