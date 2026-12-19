#include "pfl_window_p.h"
#include "pfl_display.h"
#include "pfl_forms.h"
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

void PflWindow::updateProjectUsageSummary(){
    QStringList used;
    int highest = -1;
    auto note = [&](const QString &label, int depth){
        if(!used.contains(label)) used << label;
        highest = std::max(highest, depth);
    };
    const auto input = doc.snapshot();
    if(!input){
        projectUsageSummary.clear();
    }else{
        QSet<int> crewIds, equipmentIds;
        if(input->model.availableResources)
            for(const auto &r : *input->model.availableResources){
                if(r.type == ResourceType::Crew) crewIds.insert(r.id);
                else if(r.type == ResourceType::Equipment) equipmentIds.insert(r.id);
            }
        bool crew = false, equipment = false, material = false, actual = false, space = false, process = false;
        for(const auto &a : input->model.tasks){
            if(a.needsSharedCrew() || a.crewPolicy() != Activity::CrewPolicy::None) crew = true;
            for(const auto &r : a.resources){
                if(r.type == ResourceType::Crew) crew = true;
                else if(r.type == ResourceType::Equipment) equipment = true;
            }
            for(const auto &q : a.requirements){
                if(crewIds.contains(q.resourceId)) crew = true;
                if(equipmentIds.contains(q.resourceId)) equipment = true;
            }
            if(a.processTemplateId || a.workTemplateStepId || a.templateInstanceId) process = true;
            const auto &e = a.execution;
            if(e.status != ExecutionStatus::Unknown || e.actualStart.isValid() || e.actualFinish.isValid() ||
               e.resumeAt.isValid() || !e.actualWorkIntervals.isEmpty() ||
               !e.actualOccupancy.isEmpty() || e.actualCrewId || e.completedQuantity || e.remainingDurationMinutes)
                actual = true;
        }
        for(const auto &r : doc.records()){
            if(r.at.section == "MATERIALS" || r.at.section == "MATERIAL_DEMANDS" || r.at.section == "DELIVERIES")
                material = true;
            else if(r.at.section == "ACTUALS" || r.at.section == "ACTUAL_WORK" || r.at.section == "ACTUAL_CONSUMPTION" ||
                    r.at.section == "ACTUAL_OCCUPANCY")
                actual = true;
            else if(r.at.section == "SPACE_STATE" || r.at.section == "SPACE_CONDITIONS" || r.at.section == "SPACE_EFFECTS")
                space = true;
            else if(r.at.section == "PROCESSES" || r.at.section == "WORK_STEPS")
                process = true;
        }
        if(crew) note("班组", 3);
        if(equipment) note("设备", 3);
        if(process) note("工序", 3);
        if(space) note("空间", 4);
        if(material) note("材料", 4);
        if(actual) note("实绩", 5);
        if(used.isEmpty()) projectUsageSummary = "工程未声明高级模块";
        else projectUsageSummary = "工程已使用" + used.join("、") +
            (highest > 0 ? QString(" · 最高涉及 %1").arg(editingDepthDisplayName(static_cast<EditingDepth>(highest))) : QString());
    }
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
    const Features features = editingDepth.features();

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
            tabs->setTabVisible(index, visible);
        }
        if(chartTabs){
            QSignalBlocker inner(chartTabs);
            const bool networks = features.testFlag(Feature::NetworkCharts);
            if(chartTabs->count() >= 3){
                chartTabs->setTabVisible(0, true);
                chartTabs->setTabVisible(1, networks);
                chartTabs->setTabVisible(2, networks);
            }
        }
        if(resourceTabs){
            QSignalBlocker inner(resourceTabs);
            if(resourceTabs->count() >= 5){
                resourceTabs->setTabVisible(0, features.testFlag(Feature::Crew));
                resourceTabs->setTabVisible(1, features.testFlag(Feature::Equipment));
                resourceTabs->setTabVisible(2, features.testFlag(Feature::ResourceCalendar));
                resourceTabs->setTabVisible(3, features.testFlag(Feature::Crew));
                resourceTabs->setTabVisible(4, features.testFlag(Feature::MaterialSupply));
            }
        }
        if(spaceTabs){
            QSignalBlocker inner(spaceTabs);
            const QStringList names{"workfaces", "nodes", "segments", "routes", "states", "conditions", "effects"};
            const auto allowed = visibleSubpages("space", features);
            for(int i = 0; i < names.size() && i < spaceTabs->count(); ++i)
                spaceTabs->setTabVisible(i, allowed.contains(names[i]));
        }
        if(siteTabs){
            QSignalBlocker inner(siteTabs);
            const QStringList names{"actuals", "materials", "spatial", "timeline"};
            const auto allowed = visibleSubpages("site", features);
            for(int i = 0; i < names.size() && i < siteTabs->count(); ++i)
                siteTabs->setTabVisible(i, allowed.contains(names[i]));
        }
        if(catalogTabs){
            QSignalBlocker inner(catalogTabs);
            for(int i = 0; i < catalogTabs->count(); ++i) catalogTabs->setTabVisible(i, true);
        }
        if(analysisTabs){
            QSignalBlocker inner(analysisTabs);
            for(int i = 0; i < analysisTabs->count(); ++i) analysisTabs->setTabVisible(i, true);
        }
    }

    // Safe landing: keep the current page if still visible; keep a visible
    // subpage or choose the first visible subpage; otherwise fall back to tasks.
    QString page = activePage;
    QString sub = activeSubpage;
    if(page == "source"){
        // Source is on-demand at every depth and stays visible while viewed.
    }else if(page.isEmpty() || !workspaceVisible(page, features)){
        page = "tasks";
        sub = "tree";
    }else{
        const auto allowed = visibleSubpages(page, features);
        if(!allowed.contains(sub)){
            sub = defaultSubpage(page, features);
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
    updateEditingDepthWidgets();
    updateActions();
    if(updateTaskActions) updateTaskActions();
    if(persist) saveEditingDepthPreferences();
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
