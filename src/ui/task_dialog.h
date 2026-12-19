#pragma once
#include <QDialog>
#include <functional>
#include "planforge/model.h"
#include "planforge/project_settings.h"
#include "planforge/templates.h"
#include "planforge/text/project_document.h"
#include "editing_depth.h"
#include "navigation_target.h"
#include <QPointer>
class QLineEdit;
class QComboBox;
class QSpinBox;
class QDoubleSpinBox;
class QCheckBox;
class QFormLayout;
class QDateTimeEdit;
class QDateEdit;
class QPlainTextEdit;
class QListWidget;
class QLabel;
class QTabWidget;
class QTreeWidget;
class QTableWidget;
class QPushButton;

// Categorized object-level task/event property editor. All related edits are kept on a
// private staged document and committed with the task in one ProjectDocument transaction.
using pf::ui::SummaryNavigationItem;
class TaskDialog:public QDialog {
    Q_OBJECT
public:
    void showFieldEvidence(const QJsonObject &row);
    void beginReport(bool complete);
    struct Options {
        QVector<pf::Activity> tasks;
        QVector<pf::Resource> resources;
        QVector<pf::TradeDefinition> trades;
        QVector<pf::ProcessTemplate> processes;
        QVector<int> descendants;
        QTime dayStart;
        pf::text::ProjectDocument::SummaryInfo summary;
        const pf::text::ProjectDocument *document=nullptr;
        int predictedMethod=0;
        int provisionalTaskId=0;
        // Ordinary editing-depth feature set. Defaults to full depth so direct
        // dialog users keep every page; PflWindow passes the active set.
        pf::ui::Features features = pf::ui::presetFeatures(pf::ui::EditingDepth::L5);
        // Related-record editors reuse the shared business form in the owning window.
        std::function<bool(QWidget *,const pf::text::ProjectDocument &,const QString &,std::optional<pf::text::Record>,QVector<pf::text::ProjectDocument::Change> &,const QString &,bool)> batchRelated;
        std::function<void(QWidget *,const QString &,const QString &)> locateRelated;
        std::function<QString(const pf::Activity &)> conditionSummaryProvider;
        std::function<QVector<SummaryNavigationItem>(const pf::Activity &)> summaryItemsProvider;
    };
    void setConditionItems(const QVector<SummaryNavigationItem> &items);
    void resumeAfterNavigation();
    TaskDialog(const Options &options,pf::Activity task,QWidget *parent=nullptr,bool lockParent=false);
    void enableResourceCreation(std::function<void(QString)> create);
    void setSchedule(const QString &state,const QStringList &details);
    void setConditionSummary(const QString &summary,const QVector<SummaryNavigationItem> &items={});
    void appendResourceCandidates(const QVector<pf::Resource> &resources);
    pf::Activity task() const;
    QVector<int> resourceIds() const;
    bool applyTradeToChildren() const;
    bool editsSplitTotal() const;
    bool syncCrew() const;
    bool syncResources() const;
    bool syncProcess() const;
    bool isSummary() const {return summary_;}
    QVector<pf::text::ProjectDocument::Change> relatedPlan(const pf::text::Document &records,const QString &taskKey) const;
    void focusError(const pf::text::Diagnostic &error);
    void selectCategory(const QString &focus);
    std::function<bool()> commit;
    void adoptCommit(int assignedId);
signals:
    void navigationRequested(const pf::ui::NavigationTarget &target);
private:
    struct ActualWorkRow {
        std::optional<pf::text::Record> before;
        QDateTimeEdit *start=nullptr;
        QDateTimeEdit *finish=nullptr;
        bool removed=false;
    };
    void buildMethods();
    void refreshMethods();
    void editMethodEquipment();
    void removeMethod();
    pf::text::Document methodRecords(const QString &taskKey) const;
    QMap<int,QVector<pf::ResourceRequirement>> equipmentByMethod_;
    QTableWidget *methods_=nullptr;
    QPushButton *methodToggle_=nullptr,*equipmentButton_=nullptr;
    QWidget *methodPanel_=nullptr;
    QComboBox *methodPolicy_=nullptr,*methodTarget_=nullptr,*actualMethod_=nullptr;
    // Exact overrides survive filtered fields until the user edits them.
    pf::ExecutionMode materialized_;
    bool methodsChanged_=false,expandedMethods_=false;
    pf::Activity original_;
    Options options_;
    pf::text::Document originalRows_;
    QVector<pf::text::ProjectDocument::Change> pending_;
    int nextTemporaryLine_=-1;
    pf::text::Document relatedRows(const QString &section) const;
    void stage(const QString &section,std::optional<pf::text::Record> original={},bool incoming=false,bool remove=false);
    QString provisionalOwner_;
    bool summary_=false;
    QCheckBox *distribute_=nullptr,*syncCrew_=nullptr,*syncResources_=nullptr;
    QPushButton *restoreDuration_=nullptr;
    bool convertingEstimate_=false;
    int manualDuration_=0;
    QTabWidget *categoryTabs_=nullptr;
    QLabel *taskContext_=nullptr;
    QLabel *relatedNotice_=nullptr;
    QLabel *applyStatus_=nullptr;
    QLineEdit *name_;
    QComboBox *type_,*trade_,*calendar_,*eventStatus_,*process_,*occupancy_,*parent_,*durationUnit_;
    QComboBox *mode_,*crewOccupancy_;
    QComboBox *crewEditor_=nullptr;
    QComboBox *period_;
    QLineEdit *quantity_,*unit_,*productivity_;
    QDoubleSpinBox *efficiency_;
    QLabel *forecast_;
    QLabel *syncPreview_=nullptr;
    QLabel *resourceNote_=nullptr;
    QLabel *efficiencySummary_=nullptr,*scheduleOptionsSummary_=nullptr,*workHoursLabel_=nullptr;
    QCheckBox *syncProcess_;
    QCheckBox *efficiencyAdvanced_=nullptr,*moreSchedule_=nullptr;
    QFormLayout *form_=nullptr; // duration & productivity page
    QFormLayout *basicForm_=nullptr,*resourceForm_=nullptr,*spaceForm_=nullptr,*materialForm_=nullptr,*actualForm_=nullptr,*resultForm_=nullptr;
    QList<QWidget *> productionRows_;
    QList<QWidget *> durationOnlyRows_;
    QWidget *durationPanel_=nullptr;
    QString previousCalendarToken_;
    QString priorPolicyToken_;
    QString modeSelection_;
    QString crewPolicySelection_;
    int periodMultiplier_=1;
    bool rebuildingMode_=false;
    QLabel *typeSummary_=nullptr,*modeSummary_=nullptr,*modeDetails_=nullptr;
    QWidget *modeSummaryPanel_=nullptr;
    QPushButton *modeDetailsButton_=nullptr;
    QLabel *requirementHint_=nullptr;
    void rebuildProductionModeModel();
    void rebuildCrewPolicyModel(const QString &select = QString());
    void rebuildDurationUnitModel();
    void rebuildTaskTypeVisibility();
    bool lastQuantityMode_=false;
    bool productionApplyFailed_=false;
    int savedDurationMinutes_=0;
    QTime dayStart_;
    QSpinBox *priority_;
    QDoubleSpinBox *duration_,*traffic_;
    QLabel *resultState_,*crewRequirement_;
    QPlainTextEdit *resultDetails_;
    int durationFactor_=480;
    double initialTraffic_=1;
    QCheckBox *noisy_,*earliestEnabled_,*applyTrade_,*advanced_;
    QFormLayout *quickForm_;
    QComboBox *crewPolicy_;
    QPushButton *crewLink_=nullptr,*relationLink_=nullptr,*resourceLink_=nullptr;
    QPushButton *spaceLink_=nullptr,*materialLink_=nullptr,*actualLink_=nullptr;
    void refreshSummaries();
    QLabel *quantityHint_=nullptr;
    bool policyChosen_=false;
    QDateTimeEdit *earliest_;
    QDateTimeEdit *eventTime_;
    QPlainTextEdit *notes_;
    QLabel *eventStatusLabel_=nullptr,*eventTimeLabel_=nullptr;
    QListWidget *spaces_,*resources_;
    // resource requirement detail
    QTableWidget *requirementTable_=nullptr;
    QMap<int,QString> resourceKeys_;
    QMap<int,QString> resourceNames_;
    bool buildingRequirements_=false;
    QMap<int,bool> reqDirty_;
    QMap<int,QString> reqDemand_;
    QMap<int,pf::OccupancyMode> reqOccupancy_;
    QMap<int,int> reqPhase_;
    QMap<int,QString> reqRelease_;
    // Per-resource stable drafts so switching occupancy mode is reversible.
    QMap<int,int> reqStartMinutes_;
    QMap<int,int> reqFinishMinutes_;
    QMap<int,QString> reqReleaseEvent_;
    QString requirementFocusKey_;
    int requirementFocusColumn_=-1;
    void rebuildRequirementTable();
    bool validReleaseEvent(const QString &key) const;
    QStringList releaseEventKeys() const;
    void refreshRequirementEventOptions();
    void syncRequirementColumns();
    bool locateRequirementRow(const QString &resourceKey,int column,const QString &fieldHint={});
    void captureRequirementFocus();
    void restoreRequirementFocus();
    QWidget *requirementCell(const QString &resourceKey,int column) const;
    bool confirmRequirementParameterRemoval(const QString &taskKey,const pf::text::Document &records);
    QString materialSearchBackup_;
    QString materialSearchTempKey_;
    bool materialSearchTemporary_=false;
    void restoreMaterialSearchIfNeeded(const QString &keepKey={});
    void reportFormLocateIssue(const QString &message);
    void selectExactTreeRow(QTreeWidget *tree,const QString &rowKey,bool &ok,int &matches);
    bool locateRequirementInForm(const QString &resourceKey,int column,const QString &fieldHint,const QString &group,const QString &rowLabel);
    // dependency editor
    struct DependencyRow {
        bool incoming=false;
        bool derived=false;
        QString otherKey,otherName;
        double lagDays=0;
        pf::LagCalendar calendar=pf::LagCalendar::CalendarDay;
        QString category;
        QString sourceLabel;
        pf::text::Record record;
        QString ruleSection,ruleId;
    };
    QVector<DependencyRow> dependencyRows_;
    QTreeWidget *dependencyTree_=nullptr;
    QLineEdit *dependencySearch_=nullptr;
    QPushButton *addPrereq_=nullptr,*addSucc_=nullptr,*editDependency_=nullptr,*removeDependency_=nullptr,*locateDependency_=nullptr;
    void refreshDependencies();
    // material demands
    QVector<pf::text::Record> materialRows_;
    QTreeWidget *materialTree_=nullptr;
    QLineEdit *materialSearch_=nullptr;
    QPushButton *addMaterial_=nullptr,*editMaterial_=nullptr,*removeMaterial_=nullptr;
    void refreshMaterials();
    // space conditions/effects
    QVector<pf::text::Record> conditionRows_,effectRows_;
    QTreeWidget *conditionTree_=nullptr,*effectTree_=nullptr;
    void refreshSpaceRelated();
    // actuals
    QLabel *supply_=nullptr;
    bool dateConfirmed_=false;
    QDateEdit *actualDate_=nullptr;
    QComboBox *actualStatus_=nullptr,*actualCrew_=nullptr;
    QCheckBox *actualStartEnabled_=nullptr,*actualFinishEnabled_=nullptr,*actualResumeEnabled_=nullptr;
    QDateTimeEdit *actualStart_=nullptr,*actualFinish_=nullptr,*actualResume_=nullptr;
    QLineEdit *actualCompleted_=nullptr,*actualRemaining_=nullptr;
    QTableWidget *actualWorkTable_=nullptr;
    QVector<ActualWorkRow> actualWorkRows_;
    QVector<pf::text::Record> removedActualWork_;
    QVector<pf::text::Record> occupancyRows_;
    QTreeWidget *occupancyTree_=nullptr;
    QWidget *actualStartRow_=nullptr,*actualFinishRow_=nullptr,*actualResumeRow_=nullptr;
    QWidget *actualWorkButtons_=nullptr,*actualOccupancyButtons_=nullptr;
    QLabel *actualHint_=nullptr,*actualWorkLabel_=nullptr,*actualOccupancyLabel_=nullptr;
    QLabel *actualWorkSummary_=nullptr,*actualOccupancySummary_=nullptr,*actualValidationNotice_=nullptr;
    QPushButton *addActualWorkButton_=nullptr,*removeActualWorkButton_=nullptr;
    QPushButton *addActualOccupancyButton_=nullptr,*editActualOccupancyButton_=nullptr,*removeActualOccupancyButton_=nullptr;
    bool actualWorkExpanded_=false,actualOccupancyExpanded_=false;
    QPushButton *actualRestoreStatusButton_=nullptr;
    bool actualValid_=true;
    void refreshActualState();
    pf::ExecutionStatus initialActualStatus_=pf::ExecutionStatus::Unknown;
    bool initialHasActualStart_=false,initialHasActualFinish_=false,initialHasResume_=false;
    QDateTime initialActualStart_,initialActualFinish_,initialResume_;
    QString initialCompleted_,initialRemaining_,initialCrew_;
    void addCategoryPage(QWidget *page,const QString &title);
    void buildBasicPage();
    void buildDurationPage();
    void buildResourcePage();
    void buildSpacePage();
    void buildDependencyPage();
    void buildMaterialPage();
    void buildActualPage();
    void buildResultPage();
    void applyFeatureVisibility();
    bool hasFeature(pf::ui::Feature feature) const { return features_.testFlag(feature); }
    pf::ui::Features features_;
    QWidget *earliestRow_=nullptr;
    QPushButton *prerequisiteButton_=nullptr;
    QLabel *usageSummary_=nullptr;
    QWidget *summaryBlock_=nullptr,*summaryLinks_=nullptr;
    QLabel *summaryTempNotice_=nullptr;
    QVector<SummaryNavigationItem> summaryItems_;
    QSet<int> temporaryTabs_;
    QList<QPair<QFormLayout*,QWidget*>> temporaryRows_;
    QPointer<QWidget> lastSummaryFocus_;
    QString lastSummaryKey_;
    QString conditionSummary_;
    bool conditionSummarySet_=false;
    void rebuildSummaryLinks();
    bool locateSummaryItem(const SummaryNavigationItem &item);
    void activateSummaryItem(const SummaryNavigationItem &item);
    void revealTemporaryRow(QFormLayout *form,QWidget *row);
    void selectTreeLike(QTreeWidget *tree,const QString &key);
    void revealTemporaryTab(int index);
    bool productionRowBusinessAllowed(QWidget *row) const;
    bool temporaryRowBusinessAllowed(QWidget *row) const;
    bool temporaryTabBusinessAllowed(int index) const;
    bool hasSelectedAccess() const;
    QWidget *conditionButtons_=nullptr,*effectButtons_=nullptr,*resourceCreationPanel_=nullptr;
    QLabel *spaceHint_=nullptr,*resourcePhaseHint_=nullptr;
    void refreshTaskContext();
    void refreshSpaceConditions();
    void refreshSpaceEffects();
    void refreshActualOccupancy();
    void appendActualWorkRow(const QDateTime &start,const QDateTime &finish,const std::optional<pf::text::Record> &before={});
    QString ownerKey() const;
    bool relatedAvailable() const {return !summary_;}

    void noteRelatedPending();
    void updateType();
    void updateProduction();
    bool productionForecast(int &minutes,QString &message) const;
    bool productionValidation(QString &field,QString &message) const;
    void focusProductionField(const QString &field);
    void refreshScheduleRowVisibility();
    void save();
    void applyOnly();
    bool commitEdits(bool closeAfter);
};
