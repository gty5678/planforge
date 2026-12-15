#include "workface_fixtures.h"
#include <QtTest>
#include <QToolBar>
#include <QLayout>
#include <QDoubleSpinBox>
#include <QDateTimeEdit>
#include <QCompleter>
#include <QTabBar>
#include "ui/project_dialog.h"
#include "startup_options.h"
#include "project_file.h"
#include "cli/snapshot.h"
#include <QAction>
#include <QComboBox>
#include "charts/gantt_widget.h"
#include "charts/network_widget.h"
#include <QTabWidget>
#include <QDir>
#include <QDropEvent>
#include <QMimeData>
#include <QMouseEvent>
#include <QScrollBar>
#include <QLineEdit>
#include <QPushButton>
#include <QListWidget>
#include <QCalendarWidget>
#include <QTableWidget>
#include <QInputDialog>
#include <QMessageBox>
#include <QTabWidget>
#include <QSignalSpy>
#include <QScopeGuard>
#include <QSpinBox>
#include <QSlider>
#include <QTemporaryDir>
#include <QFileDialog>
#include <QTimer>
#include "ui/site_dialog.h"
#include <memory>
#include "window.h"
#include "ui/task_tree.h"
#include "ui/task_dialog.h"
#include <QDialogButtonBox>
#include "ui/appearance.h"
#include "ui/resource_dialogs.h"
#include "ui/crew_calendar.h"
#include <QCheckBox>
#include <QLabel>
#include "ui/relations_dialog.h"
#include "ui/template_library.h"
#include "ui/path_network.h"

class UiTests:public QObject {
    Q_OBJECT
private slots:
    void siteFormsSaveAndCancelWithoutPublishing(){
        QTemporaryDir dir;pf::Database db(dir.filePath("site.db"));auto settings=db.projectSettings();settings.autoRecalculate=false;db.updateSettings(settings);
        pf::Activity task;task.name="实绩录入";int id=db.addTask(task);Window window(db.path());auto *tree=window.findChild<TaskTree*>("taskTree");tree->setCurrentItem(tree->topLevelItem(0));
        for(auto name:{"execution","production","occupancy","siteConditions"}){
            auto *action=window.findChild<QAction*>(name);QVERIFY(action);QVERIFY(action->isEnabled());bool opened=false;
            QTimer::singleShot(0,[&]{auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());if(!dialog)return;
                opened=true;if(QString(name)=="execution"){dialog->findChild<QComboBox*>()->setCurrentIndex(1);dialog->findChild<QDialogButtonBox*>()->button(QDialogButtonBox::Save)->click();}
                else dialog->reject();});
            action->trigger();QVERIFY(opened);
        }
        QCOMPARE(db.task(id)->execution.status,pf::ExecutionStatus::NotStarted);QVERIFY(db.scheduleRuns().isEmpty());
    }
    void taskDragRequiresLeftButton_data() {
        QTest::addColumn<Qt::MouseButton>("button");
        QTest::newRow("left") << Qt::LeftButton;
        QTest::newRow("middle") << Qt::MiddleButton;
        QTest::newRow("right") << Qt::RightButton;
    }

    void taskDragRequiresLeftButton() {
        QFETCH(Qt::MouseButton, button);
        class DragProbe : public TaskTree {
        public:
            QTreeWidgetItem *draggedItem = nullptr;
        protected:
            void startDrag(Qt::DropActions) override { draggedItem = currentItem(); }
        } tree;
        auto *first = new QTreeWidgetItem(&tree, {QStringLiteral("任务 A")});
        auto *second = new QTreeWidgetItem(&tree, {QStringLiteral("任务 B")});
        tree.resize(300, 200);
        tree.show();
        tree.setCurrentItem(first);
        const QPoint origin = tree.visualItemRect(second).center();
        const QPoint destination = origin + QPoint(QApplication::startDragDistance() + 1, 0);

        QTest::mousePress(tree.viewport(), button, Qt::NoModifier, origin);
        QVERIFY(!tree.draggedItem);
        QMouseEvent move(QEvent::MouseMove, destination, tree.viewport()->mapToGlobal(destination),
                         Qt::NoButton, button, Qt::NoModifier);
        QApplication::sendEvent(tree.viewport(), &move);
        QTest::mouseRelease(tree.viewport(), button, Qt::NoModifier, destination);
        QCOMPARE(tree.draggedItem, button == Qt::LeftButton ? second : nullptr);
    }

    void bothNetworkTabsKeepIndependentControlsAndShareHistory() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));auto settings=db.projectSettings();settings.autoRecalculate=false;db.updateSettings(settings);Window window(db.path());auto *tabs=window.findChild<QTabWidget*>("contentTabs");QCOMPARE(tabs->count(),4);QCOMPARE(tabs->tabText(2),QStringLiteral("双代号时标网络图"));QCOMPARE(tabs->tabText(3),QStringLiteral("单代号时标网络图"));auto *single=window.findChild<NetworkWidget*>("singleNetworkView"),*dual=window.findChild<NetworkWidget*>("networkView");QVERIFY(single);QVERIFY(dual);QCOMPARE(single->style(),NetworkWidget::Style::SingleNode);QCOMPARE(dual->style(),NetworkWidget::Style::DoubleArrow);window.findChild<QSlider*>("singleNetworkZoom")->setValue(220);QCOMPARE(single->dayWidth(),220.0);QCOMPARE(dual->dayWidth(),160.0);window.findChild<QSlider*>("networkZoom")->setValue(120);QCOMPARE(single->dayWidth(),220.0);QCOMPARE(dual->dayWidth(),120.0);QVERIFY(window.findChild<QCheckBox*>("singleNetworkCriticalPath"));QVERIFY(window.findChild<QAction*>("exportSingleNetwork"));QVERIFY(db.scheduleRuns().isEmpty());
    }
    void taskDialogEditsIndependentCrew() {
        QTemporaryDir dir;
        pf::Database db(dir.filePath("schedule.db"));
        pf::Activity task;
        task.name="现场施工";
        const int id=db.addTask(task);
        TaskDialog dialog(db,*db.task(id));
        auto *independent=dialog.findChild<QCheckBox*>("independentCrew");
        QVERIFY(independent);
        QVERIFY(!independent->isHidden());
        QVERIFY(!independent->isChecked());
        independent->setChecked(true);
        QVERIFY(dialog.task().independentCrew);
        db.updateTask(id,dialog.task());

        TaskDialog reopened(db,*db.task(id));
        auto *saved=reopened.findChild<QCheckBox*>("independentCrew");
        QVERIFY(saved->isChecked());
        auto *type=reopened.findChild<QComboBox*>("taskType");
        type->setCurrentIndex(type->findData("milestone"));
        QVERIFY(saved->isHidden());
        QVERIFY(!reopened.task().independentCrew);
    }
    void fractionalMinuteInputUsesPythonTiesToEven() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));TaskDialog dialog(db,{});auto *unit=dialog.findChild<QComboBox*>("durationUnit");auto *value=dialog.findChild<QDoubleSpinBox*>("durationValue");unit->setCurrentIndex(unit->findData(1));
        for(const auto &[input,expected]:QVector<QPair<double,int>>{{5.5,6},{6.5,6},{7.5,8},{8.5,8}}){value->setValue(input);QCOMPARE(dialog.task().durationMinutes,expected);}
        dialog.findChild<QLineEdit*>("taskName")->setText("输入校验");value->setValue(4.9);bool warned=false;QTimer::singleShot(0,&dialog,[&]{if(auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){warned=true;box->accept();}});dialog.findChild<QPushButton*>("saveTask")->click();QCoreApplication::processEvents();QVERIFY(warned);QCOMPARE(dialog.result(),int(QDialog::Rejected));
    }
    void routeGeneratedRelationRemainsEditable() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));int a=db.addPathNode({0,"A"}),b=db.addPathNode({0,"B"}),c=db.addPathNode({0,"C"});pf::PathSegment segment;segment.name="AB";segment.fromNodeId=a;segment.toNodeId=b;int first=db.addPathSegment(segment);segment.name="BC";segment.fromNodeId=b;segment.toNodeId=c;int second=db.addPathSegment(segment);pf::RouteTemplate route;route.name="材料路线";int routeId=db.addRouteTemplate(route);db.addRouteTemplateStep({0,routeId,first,10});db.addRouteTemplateStep({0,routeId,second,10});db.createRouteInstance(routeId,"材料运输");auto relation=db.dependencies().first();QCOMPARE(relation.sourceType,QStringLiteral("route_template"));
        RelationsDialog dialog(db);dialog.findChild<QTableWidget*>("relationsTable")->selectRow(0);bool blocked=false;QTimer::singleShot(0,&dialog,[&]{if(auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){blocked=true;box->accept();}});dialog.findChild<QPushButton*>("editRelation")->click();QCoreApplication::processEvents();QVERIFY(!blocked);
        dialog.findChild<QDoubleSpinBox*>("relationLag")->setValue(2);dialog.findChild<QPushButton*>("saveRelation")->click();QVERIFY(dialog.changed());auto saved=db.dependencies().first();QCOMPARE(saved.id,relation.id);QCOMPARE(saved.lagDays,2.0);QCOMPARE(saved.sourceType,QStringLiteral("route_template"));
    }
    void transportNameDefaultsToRouteAndBlankCancels() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));pf::RouteTemplate route;route.name="东侧运输路线";db.addRouteTemplate(route);PathNetworkDialog dialog(db);QString offered;
        QTimer::singleShot(0,&dialog,[&]{auto *input=qobject_cast<QInputDialog*>(QApplication::activeModalWidget());if(!input)return;offered=input->textValue();input->setTextValue("   ");QTimer::singleShot(0,&dialog,[]{if(auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget()))box->accept();});input->accept();});dialog.findChild<QPushButton*>("createTransport")->click();QCoreApplication::processEvents();QCOMPARE(offered,route.name);QVERIFY(db.tasks().isEmpty());QVERIFY(!dialog.changed());
    }
    void operationPickerCreatesOneTaskEvenForLegacyTemplates_data() {
        QTest::addColumn<bool>("automatic");QTest::newRow("manual")<<false;QTest::newRow("automatic")<<true;
    }
    void operationPickerCreatesOneTaskEvenForLegacyTemplates() {
        QFETCH(bool,automatic);QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));auto settings=db.projectSettings();settings.autoRecalculate=automatic;db.updateSettings(settings);
        pf::Activity task;task.name="施工范围";int parent=db.addTask(task);
        pf::ProcessTemplate entry;entry.name="自流平";db.addProcessTemplate(entry);entry.name="标准作业";int templateId=db.addProcessTemplate(entry);pf::WorkTemplateStep step;step.templateId=templateId;step.name="施工步骤";db.addWorkTemplateStep(step);
        Window window(db.path());if(automatic){QTRY_VERIFY_WITH_TIMEOUT(!db.scheduleRuns().isEmpty(),5000);QTRY_VERIFY_WITH_TIMEOUT(!window.busy(),5000);}auto *tree=window.findChild<TaskTree*>("taskTree");tree->setCurrentItem(tree->topLevelItem(0));
        QStringList offered;
        QTimer::singleShot(0,&window,[&]{auto *input=qobject_cast<QInputDialog*>(QApplication::activeModalWidget());if(!input)return;auto *combo=input->findChild<QComboBox*>();if(combo)for(int i=0;i<combo->count();++i)offered.append(combo->itemText(i));input->setTextValue("标准作业");input->accept();QTimer::singleShot(0,&window,[]{auto *editor=dynamic_cast<TaskDialog*>(QApplication::activeModalWidget());QVERIFY(editor);editor->findChild<QLineEdit*>("taskName")->setText("一层标准作业");editor->findChild<QPushButton*>("saveTask")->click();});});
        window.findChild<QAction*>("fromTemplate")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(!window.busy(),5000);
        QCOMPARE(offered.size(),2);
        QVERIFY(offered.contains("自流平"));
        QVERIFY(offered.contains("标准作业"));
        QCOMPARE(db.tasks().size(),2);
        QVERIFY(db.directChildren(parent).isEmpty());
        const int id=tree->currentItem()->data(0,Qt::UserRole).toInt();
        const auto created=db.task(id);
        QVERIFY(created);
        QCOMPARE(created->name,QStringLiteral("一层标准作业"));
        QCOMPARE(created->processTemplateId,std::optional<int>(templateId));
        QVERIFY(db.directChildren(id).isEmpty());
        QCOMPARE(db.workTemplateSteps(templateId).size(),1);
    }
    void relationEditorRejectsCyclesBeforeSaving() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));pf::Activity task;task.name="A";int a=db.addTask(task);task.name="B";int b=db.addTask(task);task.name="C";int c=db.addTask(task);db.addDependency({a,b});int second=db.addDependency({b,c});
        RelationsDialog dialog(db);dialog.findChild<QAction*>("addSingleRelation")->trigger();auto *before=dialog.findChild<QComboBox*>("relationPredecessor"),*after=dialog.findChild<QComboBox*>("relationSuccessor");
        before->setCurrentIndex(before->findData(c));after->setCurrentIndex(after->findData(a));bool warned=false;
        auto dismiss=[&]{if(auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){warned=box->text().contains("循环");box->accept();}};
        QTimer::singleShot(0,&dialog,dismiss);dialog.findChild<QPushButton*>("saveRelation")->click();QCOMPARE(db.dependencies().size(),2);QVERIFY(warned);QVERIFY(!dialog.changed());
        auto *table=dialog.findChild<QTableWidget*>("relationsTable");table->selectRow(1);dialog.findChild<QPushButton*>("editRelation")->click();after->setCurrentIndex(after->findData(a));warned=false;
        QTimer::singleShot(0,&dialog,dismiss);dialog.findChild<QPushButton*>("saveRelation")->click();QVERIFY(warned);QCOMPARE(db.dependencies().last().id,second);QCOMPARE(db.dependencies().last().successor,c);
        after->setCurrentIndex(after->findData(c));dialog.findChild<QPushButton*>("saveRelation")->click();QVERIFY(dialog.changed());QCOMPARE(db.dependencies().size(),2);
    }
    void relationSearchUsesTaskNamesAndOffersCompletion() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));pf::Activity task;task.name="墙面施工";int a=db.addTask(task);task.name="现场验收";int b=db.addTask(task);db.addDependency({a,b});RelationsDialog dialog(db);
        auto *search=dialog.findChild<QLineEdit*>("relationsSearch");auto *table=dialog.findChild<QTableWidget*>("relationsTable");search->setText(" FS ");QVERIFY(table->isRowHidden(0));search->setText(" 墙面 ");QVERIFY(!table->isRowHidden(0));QVERIFY(search->completer());QCOMPARE(search->completer()->filterMode(),Qt::MatchContains);QCOMPARE(search->completer()->model()->rowCount(),2);
    }
    void relationEndpointsCanBeChosenFromTaskSearch() {
        QTemporaryDir dir;
        pf::Database db(dir.filePath("schedule.db"));
        pf::Activity task;
        task.name="其他任务";
        db.addTask(task);
        task.name="第一批门到场";
        task.type=pf::ActivityType::Milestone;
        int arrival=db.addTask(task);
        task.name="第1段门安装";
        task.type=pf::ActivityType::Construction;
        int installation=db.addTask(task);

        RelationsDialog dialog(db);
        dialog.show();
        auto *single = dialog.findChild<QAction*>("addSingleRelation");
        QVERIFY(single);
        QVERIFY(!dialog.findChild<QPushButton*>("saveRelation")->isVisible());
        single->trigger();
        auto *before=dialog.findChild<QComboBox*>("relationPredecessor");
        auto *after=dialog.findChild<QComboBox*>("relationSuccessor");
        auto *save=dialog.findChild<QPushButton*>("saveRelation");
        before->setEditText("门到");
        bool warned=false;
        QTimer::singleShot(0,&dialog,[&]{
            if(auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){
                warned=box->text().contains("选择前置任务");
                box->accept();
            }
        });
        save->click();
        QVERIFY(warned);
        QVERIFY(db.dependencies().isEmpty());

        const auto chooseMatch=[](QComboBox *combo,const QString &query){
            combo->lineEdit()->setFocus();
            combo->setEditText(query);
            auto *completer=combo->completer();
            completer->setCompletionPrefix(query);
            QCOMPARE(completer->completionCount(),1);
            completer->complete();
            auto *popup=completer->popup();
            QTRY_VERIFY(popup->isVisible());
            const auto match=popup->model()->index(0,0);
            QTest::mouseClick(popup->viewport(),Qt::LeftButton,Qt::NoModifier,popup->visualRect(match).center());
        };
        chooseMatch(before,"门到");
        QCOMPARE(before->currentData().toInt(),arrival);
        chooseMatch(after,"1段");
        QCOMPARE(after->currentData().toInt(),installation);

        save->click();
        const auto relations=db.dependencies();
        QCOMPARE(relations.size(),1);
        QCOMPARE(relations.first().predecessor,arrival);
        QCOMPARE(relations.first().successor,installation);
    }
    void batchSuccessorsPreviewAndSaveOnlySelectedNewRelations() {
        QTemporaryDir dir;
        pf::Database db(dir.filePath("schedule.db"));
        pf::Activity task;
        task.name = "门到场";
        task.type = pf::ActivityType::Milestone;
        const int arrival = db.addTask(task);
        task.type = pf::ActivityType::Construction;
        task.name = "门套安装";
        const int frame = db.addTask(task);
        task.name = "门安装";
        const int group = db.addTask(task);
        const auto segments = db.splitTaskByWorkfaces(group,workfaceSplits(db,5,96));

        pf::Dependency rule;
        rule.predecessor = arrival;
        rule.category = "material";
        auto existing = rule;
        existing.successor = segments[1];
        db.addDependency(existing);
        auto conflicting = rule;
        conflicting.successor = segments[2];
        conflicting.lagDays = 2;
        const int conflictingId = db.addDependency(conflicting);
        db.addDependency({segments[3], arrival});
        db.addDependency({frame, segments[0]});
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,
            db.addSuccessorDependencies(rule, {segments[0], segments[2]}));
        QCOMPARE(db.dependencies().size(), 4);

        RelationsDialog dialog(db);
        bool checkedPreview = false;
        QTimer::singleShot(0, &dialog, [&] {
            auto *batch = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if (!batch) return;
            // Close the dialog even when an assertion exits this callback early.
            QTimer::singleShot(1000, batch, &QDialog::reject);
            auto *before = batch->findChild<QComboBox*>("batchPredecessor");
            auto *after = batch->findChild<QComboBox*>("batchSuccessorGroup");
            auto *category = batch->findChild<QComboBox*>("batchRelationCategory");
            auto *targets = batch->findChild<QListWidget*>("batchSuccessorTasks");
            auto *preview = batch->findChild<QLabel*>("batchRelationPreview");
            QVERIFY(before && after && category && targets && preview);
            before->setCurrentIndex(before->findData(frame));
            category->setCurrentIndex(category->findData("material"));
            after->lineEdit()->setText("门");
            QCOMPARE(targets->count(), 0);
            after->lineEdit()->setText("门安装");
            QCOMPARE(targets->count(), 5);
            QVERIFY(targets->item(0)->text().contains("已有不同关系"));
            before->lineEdit()->setText("门到场");
            QVERIFY(preview->text().contains("新增 2 条，已有 1 条，冲突 2 条"));
            QVERIFY(targets->item(2)->text().contains("已有不同关系"));
            QVERIFY(targets->item(3)->text().contains("会形成循环"));
            targets->item(4)->setCheckState(Qt::Unchecked);
            QVERIFY(preview->text().contains("新增 1 条，已有 1 条，冲突 2 条"));
            auto *save = batch->findChild<QPushButton*>("saveBatchSuccessors");
            QVERIFY(save && save->isEnabled());
            checkedPreview = true;
            save->click();
        });
        dialog.findChild<QAction*>("addSuccessors")->trigger();
        QVERIFY(checkedPreview);
        QVERIFY(dialog.changed());
        const auto saved = db.dependencies();
        QCOMPARE(saved.size(), 5);
        QCOMPARE(saved[1].id, conflictingId);
        QCOMPARE(saved[1].lagDays, 2.0);
        QCOMPARE(saved.last().predecessor, arrival);
        QCOMPARE(saved.last().successor, segments[0]);
        QCOMPARE(saved.last().category, QStringLiteral("material"));
        QCOMPARE(db.addSuccessorDependencies(rule, {segments[0], segments[1]}), 0);
    }
    void relationBulkActionsProtectTemplateRulesAndRequireSingleEdit() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));pf::ProcessTemplate entry;entry.name="继承关系核对";int templateId=db.addProcessTemplate(entry);pf::WorkTemplateStep step;step.templateId=templateId;step.name="前置步骤";int a=db.addWorkTemplateStep(step);step.name="后续步骤";int b=db.addWorkTemplateStep(step);db.addWorkTemplateStepDependency(templateId,{a,b});db.createWorkTemplateInstance(templateId,"实例");db.syncWorkTemplateDependencies();pf::Activity task;task.name="手工前置";int x=db.addTask(task);task.name="手工后续";int y=db.addTask(task);db.addDependency({x,y});RelationsDialog dialog(db);auto *table=dialog.findChild<QTableWidget*>("relationsTable");QCOMPARE(table->rowCount(),2);table->selectAll();bool singleWarning=false;
        QTimer::singleShot(0,&dialog,[&]{if(auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){singleWarning=box->text().contains("只选择一行");box->accept();}});dialog.findChild<QPushButton*>("editRelation")->click();QCoreApplication::processEvents();QVERIFY(singleWarning);QCOMPARE(dialog.findChild<QPushButton*>("saveRelation")->text(),QStringLiteral("添加关系"));
        bool inheritedWarning=false;QTimer::singleShot(0,&dialog,[&]{if(auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){inheritedWarning=box->text().contains("模板");box->done(QMessageBox::Yes);}});dialog.findChild<QPushButton*>("deleteRelations")->click();QCoreApplication::processEvents();QVERIFY(inheritedWarning);QCOMPARE(db.dependencies().size(),2);QVERIFY(!dialog.changed());
    }
    void taskSearchJumpsThroughCollapsedMatchesAndUpdatesAfterRefresh() {
        QTemporaryDir dir;
        pf::Database db(dir.filePath("schedule.db"));
        auto settings = db.projectSettings();
        settings.autoRecalculate = false;
        db.updateSettings(settings);

        pf::Activity task;
        task.name = "施工区";
        const int root = db.addTask(task);
        task.parentId = root;
        task.name = "墙面";
        const int parent = db.addTask(task);
        task.parentId = parent;
        task.name = "QA 验收";
        const int first = db.addTask(task);
        task.parentId = root;
        task.name = "QA 验收";
        const int second = db.addTask(task);

        Window window(db.path());
        auto *tree = window.findChild<TaskTree *>("taskTree");
        auto *search = window.findChild<QLineEdit *>("taskSearch");
        auto *next = window.findChild<QPushButton *>("nextTaskMatch");
        auto *result = window.findChild<QLabel *>("taskSearchResult");
        QVERIFY(tree && search && next && result);
        tree->collapseAll();

        search->setText(" qa ");
        QCOMPARE(result->text(), QStringLiteral("找到 2 项任务"));
        QVERIFY(!tree->topLevelItem(0)->isExpanded());
        QVERIFY(tree->selectedItems().isEmpty());
        QTest::keyClick(search, Qt::Key_Return);
        QTRY_VERIFY(tree->currentItem());
        QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toInt(), first);
        QVERIFY(tree->currentItem()->isSelected());
        QVERIFY(tree->currentItem()->parent()->isExpanded());
        QVERIFY(tree->topLevelItem(0)->isExpanded());
        next->click();
        QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toInt(), second);
        next->click();
        QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toInt(), first);

        db.deleteTask(second);
        window.refresh();
        QCOMPARE(result->text(), QStringLiteral("找到 1 项任务"));
        next->click();
        QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toInt(), first);
        search->setText("无匹配");
        QCOMPARE(result->text(), QStringLiteral("未找到匹配任务"));
        QVERIFY(!next->isEnabled());
        QTest::keyClick(search, Qt::Key_Return);
        QCOMPARE(tree->currentItem()->data(0, Qt::UserRole).toInt(), first);
        search->clear();
        QVERIFY(result->text().isEmpty());
        QVERIFY(!next->isEnabled());

        window.resize(window.minimumSize());
        window.show();
        search->setText("无匹配");
        auto *collapse = window.findChild<QPushButton *>("collapseAllButton");
        QVERIFY(collapse);
        QCOMPARE(window.width(), window.minimumWidth());
        QVERIFY(search->geometry().left() > collapse->geometry().right());
        QVERIFY(qAbs(search->geometry().center().y() - collapse->geometry().center().y()) <= 1);
        QVERIFY(result->geometry().right() < tree->parentWidget()->width());
    }

    void treeDepthCanBeAppliedAgainAfterManualExpansion() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));auto settings=db.projectSettings();settings.autoRecalculate=false;db.updateSettings(settings);pf::Activity task;task.name="父级";int parent=db.addTask(task);task.name="子级";task.parentId=parent;db.addTask(task);Window window(db.path());auto *tree=window.findChild<TaskTree*>("taskTree");auto *depth=window.findChild<QComboBox*>("treeDepth");
        depth->setCurrentIndex(1);tree->topLevelItem(0)->setExpanded(true);depth->activated(1);QVERIFY(!tree->topLevelItem(0)->isExpanded());
    }
    void expansionDepthsAreRestoredPerProject() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        pf::Database db(dir.filePath("schedule.db"));
        pf::Database other(dir.filePath("other.db"));
        auto settings=db.projectSettings();
        settings.autoRecalculate=false;
        db.updateSettings(settings);
        other.updateSettings(settings);

        pf::Activity task;
        task.name="第一层";
        const int root=db.addTask(task);
        task.name="第二层";
        task.parentId=root;
        task.parentId=db.addTask(task);
        task.name="第三层";
        db.addTask(task);

        {
            Window window(db.path());
            auto *tree=window.findChild<TaskTree*>("taskTree");
            auto *chart=window.findChild<GanttWidget*>("ganttView");
            window.findChild<QComboBox*>("treeDepth")->setCurrentIndex(2);
            window.findChild<QAction*>("ganttCollapse")->trigger();
            window.findChild<QComboBox*>("networkDepth")->setCurrentIndex(1);
            window.findChild<QComboBox*>("singleNetworkDepth")->setCurrentIndex(3);
            QVERIFY(tree->topLevelItem(0)->isExpanded());
            QVERIFY(!tree->topLevelItem(0)->child(0)->isExpanded());
            QCOMPARE(chart->visibleRows().size(),1);

            tree->expandAll();
            chart->setCollapsed(root,false);
            window.refresh();
            QVERIFY(tree->topLevelItem(0)->child(0)->isExpanded());
            QCOMPARE(chart->visibleRows().size(),2);
        }

        Window reopened(db.path());
        auto *tree=reopened.findChild<TaskTree*>("taskTree");
        auto *chart=reopened.findChild<GanttWidget*>("ganttView");
        auto *treeDepth=reopened.findChild<QComboBox*>("treeDepth");
        auto *ganttDepth=reopened.findChild<QComboBox*>("ganttDepth");
        auto *networkDepth=reopened.findChild<QComboBox*>("networkDepth");
        auto *singleNetworkDepth=reopened.findChild<QComboBox*>("singleNetworkDepth");
        QCOMPARE(treeDepth->currentIndex(),2);
        QCOMPARE(ganttDepth->currentIndex(),1);
        QCOMPARE(networkDepth->currentIndex(),1);
        QCOMPARE(singleNetworkDepth->currentIndex(),3);
        QVERIFY(tree->topLevelItem(0)->isExpanded());
        QVERIFY(!tree->topLevelItem(0)->child(0)->isExpanded());
        QCOMPARE(chart->visibleRows().size(),1);

        reopened.openProject(other.path());
        QCOMPARE(treeDepth->currentIndex(),1);
        QCOMPARE(ganttDepth->currentIndex(),0);
        QCOMPARE(networkDepth->currentIndex(),0);
        QCOMPARE(singleNetworkDepth->currentIndex(),0);
        reopened.openProject(db.path());
        QCOMPARE(treeDepth->currentIndex(),2);
        QCOMPARE(ganttDepth->currentIndex(),1);
        QCOMPARE(networkDepth->currentIndex(),1);
        QCOMPARE(singleNetworkDepth->currentIndex(),3);
        QCOMPARE(chart->visibleRows().size(),1);

        const auto copy=dir.filePath("copy.planforge");
        reopened.saveProjectAs(copy);
        Window copied(copy);
        QCOMPARE(copied.findChild<QComboBox*>("treeDepth")->currentIndex(),2);
        QCOMPARE(copied.findChild<QComboBox*>("ganttDepth")->currentIndex(),1);
        QCOMPARE(copied.findChild<GanttWidget*>("ganttView")->visibleRows().size(),1);
    }
    void deleteConfirmationDefaultsToKeepingTheTask() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));auto settings=db.projectSettings();settings.autoRecalculate=false;db.updateSettings(settings);pf::Activity task;task.name="保留任务";int id=db.addTask(task);Window window(db.path());auto *tree=window.findChild<TaskTree*>("taskTree");tree->setCurrentItem(tree->topLevelItem(0));bool defaultsToNo=false;
        QTimer::singleShot(0,&window,[&]{if(auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){defaultsToNo=box->standardButton(box->defaultButton())==QMessageBox::No;QTest::keyClick(box,Qt::Key_Return);}});window.findChild<QAction*>("deleteTask")->trigger();QVERIFY(defaultsToNo);QVERIFY(db.task(id));
    }
    void spaceDoubleClickOpensTheResourceEditor() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));pf::Resource space;space.name="原作业面";space.type=pf::ResourceType::Workface;int id=db.addResource(space);PathNetworkDialog dialog(db);auto *table=dialog.findChild<QTableWidget*>("spacesTable");table->selectRow(0);bool opened=false;
        QTimer::singleShot(0,&dialog,[&]{auto *editor=qobject_cast<QDialog*>(QApplication::activeModalWidget());if(!editor)return;opened=true;editor->findChild<QLineEdit*>("resourceName")->setText("新作业面");editor->findChild<QPushButton*>("saveResource")->click();});table->cellDoubleClicked(0,0);
        QVERIFY(opened);QCOMPARE(db.spatialObjects().first().id,id);QCOMPARE(db.spatialObjects().first().name,QStringLiteral("新作业面"));
    }
    void crewWorkInitiallyShowsFirstWorkingDayAndTracksCalendarSelection() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));pf::Resource crew;crew.name="核对班组";crew.type=pf::ResourceType::Crew;crew.skills={"杂工"};int crewId=db.addResource(crew);QMap<int,pf::StoredScheduleResult> stored;
        for(int n=0;n<2;++n){pf::Activity task;task.name=QStringLiteral("任务%1").arg(n+1);int id=db.addTask(task);pf::StoredScheduleResult result;result.crewId=crewId;result.dates=pf::Span{pf::civil(QDate(2026,11,2+n),QTime(8,0)),pf::civil(QDate(2026,11,2+n),QTime(12,0))};result.productiveIntervals=QVector<pf::Span>{*result.dates};stored[id]=result;}db.saveSchedule(stored,"跨日计划");
        QTimer::singleShot(0,[&]{auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());QVERIFY(dialog);QTimer::singleShot(1000,dialog,&QDialog::reject);auto *dates=dialog->findChild<QCalendarWidget*>();auto *table=dialog->findChild<QTableWidget*>();QCOMPARE(dates->selectedDate(),QDate(2026,11,2));QCOMPARE(table->rowCount(),1);QCOMPARE(table->horizontalHeaderItem(1)->text(),QStringLiteral("星期"));QVERIFY(dialog->findChild<QLabel*>("crewWorkSummary"));QCOMPARE(table->item(0,4)->text(),QStringLiteral("任务1"));dates->setSelectedDate(QDate(2026,11,3));QCOMPARE(table->rowCount(),1);QCOMPARE(table->item(0,4)->text(),QStringLiteral("任务2"));dialog->findChild<QPushButton*>("showAllCrewWork")->click();QCOMPARE(table->rowCount(),2);QVERIFY(dialog->findChild<QLabel*>("crewWorkDaySummary")->text().contains("8 小时"));dialog->reject();});showCrewWork(db,crewId,nullptr);
    }
    void workfaceFlowPairsSixteenWorkfacesFromRelationsMenu() {
        QTemporaryDir dir;
        pf::Database db(dir.filePath("schedule.db"));
        const auto faces = workfaceSplits(db, 17, 480);
        pf::Activity task;
        task.name = "钢筋绑扎";
        const int before = db.addTask(task);
        task.name = "混凝土浇筑";
        const int after = db.addTask(task);
        db.splitTaskByWorkfaces(before, faces);
        QVector<pf::WorkfaceSplit> reversed;
        for (int i = 15; i >= 0; --i) reversed.append(faces[i]);
        db.splitTaskByWorkfaces(after, reversed);

        RelationsDialog relations(db);
        auto *action = relations.findChild<QAction *>("addWorkfaceFlow");
        QVERIFY(action);
        QTimer::singleShot(0, &relations, [&] {
            auto *dialog = relations.findChild<QDialog *>("workfaceFlowDialog");
            QVERIFY(dialog);
            QTimer::singleShot(1000, dialog, &QDialog::reject);
            auto *predecessor = dialog->findChild<QComboBox *>("workfaceFlowPredecessor");
            auto *successor = dialog->findChild<QComboBox *>("workfaceFlowSuccessor");
            auto *pairs = dialog->findChild<QTableWidget *>("workfaceFlowPairs");
            auto *save = dialog->findChild<QPushButton *>("saveWorkfaceFlow");
            QVERIFY(predecessor && successor && pairs && save);
            QVERIFY(!save->isEnabled());
            predecessor->setCurrentIndex(predecessor->findData(before));
            successor->setCurrentIndex(successor->findData(before));
            QVERIFY(!save->isEnabled());
            successor->setCurrentIndex(successor->findData(after));
            QCOMPARE(pairs->rowCount(), 17);
            QCOMPARE(pairs->item(16, 2)->text(), QStringLiteral("缺少后续任务"));
            QVERIFY(save->isEnabled());
            dialog->findChild<QSpinBox *>("workfaceFlowLag")->setValue(2);
            save->click();
        });
        action->trigger();

        QVERIFY(relations.changed());
        const auto dependencies = db.dependencies();
        QCOMPARE(dependencies.size(), 16);
        const auto matches = db.previewWorkfaceFlow(before, after);
        QHash<int, int> successors;
        for (const auto &match : matches)
            if (match.predecessor && match.successor) successors.insert(*match.predecessor, *match.successor);
        for (const auto &relation : dependencies) {
            QCOMPARE(relation.successor, successors.value(relation.predecessor));
            QCOMPARE(relation.lagDays, 2.0);
            QCOMPARE(relation.calendar, pf::LagCalendar::CalendarDay);
            QCOMPARE(relation.sourceType, QStringLiteral("workface_flow"));
        }
        QCOMPARE(relations.findChild<QTableWidget *>("relationsTable")->rowCount(), 16);
    }

    void workfaceFlowSkipsDuplicatesAndBlocksConflictingSaves() {
        QTemporaryDir dir;
        pf::Database db(dir.filePath("schedule.db"));
        const auto faces = workfaceSplits(db, 2, 480);
        pf::Activity task;
        task.name = "钢筋绑扎";
        const int before = db.addTask(task);
        task.name = "混凝土浇筑";
        const int after = db.addTask(task);
        const auto predecessors = db.splitTaskByWorkfaces(before, faces);
        const auto successors = db.splitTaskByWorkfaces(after, faces);
        const int existingId = db.addDependency({predecessors.first(), successors.first()});

        const auto openBatch = [&](bool hasNewPair) {
            RelationsDialog relations(db);
            auto *action = relations.findChild<QAction *>("addWorkfaceFlow");
            QVERIFY(action);
            QTimer::singleShot(0, &relations, [&] {
                auto *dialog = relations.findChild<QDialog *>("workfaceFlowDialog");
                QVERIFY(dialog);
                QTimer::singleShot(1000, dialog, &QDialog::reject);
                auto *predecessor = dialog->findChild<QComboBox *>("workfaceFlowPredecessor");
                auto *successor = dialog->findChild<QComboBox *>("workfaceFlowSuccessor");
                auto *lag = dialog->findChild<QSpinBox *>("workfaceFlowLag");
                auto *pairs = dialog->findChild<QTableWidget *>("workfaceFlowPairs");
                auto *save = dialog->findChild<QPushButton *>("saveWorkfaceFlow");
                QVERIFY(predecessor && successor && lag && pairs && save);
                predecessor->setCurrentIndex(predecessor->findData(before));
                successor->setCurrentIndex(successor->findData(after));
                lag->setValue(1);
                QCOMPARE(pairs->rowCount(), 2);
                QVERIFY(!save->isEnabled());
                QCOMPARE(pairs->item(0, 3)->text(), QStringLiteral("已有不同约束"));
                lag->setValue(0);
                QCOMPARE(pairs->item(0, 3)->text(), QStringLiteral("已有相同关系"));
                QCOMPARE(save->isEnabled(), hasNewPair);
                save->click();
                if (!hasNewPair) {
                    QVERIFY(dialog->isVisible());
                    dialog->reject();
                }
            });
            action->trigger();
            QCOMPARE(relations.changed(), hasNewPair);
        };
        openBatch(true);
        const auto saved = db.dependencies();
        QCOMPARE(saved.size(), 2);
        QCOMPARE(saved.first().id, existingId);
        openBatch(false);
        const auto repeated = db.dependencies();
        QCOMPARE(repeated.size(), 2);
        QCOMPARE(repeated.first().id, existingId);
        QCOMPARE(repeated.last().id, saved.last().id);
    }

    void splitDialogCreatesOnlyCheckedWorkfacesAndAddsSequenceFromRelations() {
        QTemporaryDir dir;
        pf::Database db(dir.filePath("schedule.db"));
        auto settings=db.projectSettings();
        settings.autoRecalculate=false;
        db.updateSettings(settings);
        const auto faces=workfaceSplits(db,3,480);
        pf::Resource access;
        access.name="共用通道";
        access.type=pf::ResourceType::Access;
        db.addResource(access);
        pf::Activity task;
        task.name="钢筋";
        const int group=db.addTask(task);

        Window window(db.path());
        auto *tree=window.findChild<TaskTree*>("taskTree");
        tree->setCurrentItem(tree->topLevelItem(0));
        QTimer::singleShot(0,&window,[&]{
            auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            QTimer::singleShot(1000,dialog,&QDialog::reject);
            auto *table=dialog->findChild<QTableWidget*>("workfaceSplitTable");
            auto *save=dialog->findChild<QPushButton*>("saveWorkfaceSplit");
            QVERIFY(table && save);
            QCOMPARE(table->rowCount(),3);
            QVERIFY(!save->isEnabled());
            table->item(0,0)->setCheckState(Qt::Checked);
            table->item(2,0)->setCheckState(Qt::Checked);
            auto *duration=qobject_cast<QDoubleSpinBox*>(table->cellWidget(2,1));
            QVERIFY(duration);
            duration->setValue(13);
            save->click();
        });
        window.findChild<QAction*>("splitTask")->trigger();
        const auto children=db.directChildren(group);
        QCOMPARE(children.size(),2);
        QCOMPARE(children[0].resources.first().id,faces[0].workfaceId);
        QCOMPARE(children[1].resources.first().id,faces[2].workfaceId);
        QCOMPARE(children[1].durationMinutes,780);
        QVERIFY(!window.findChild<QAction*>("createFlow"));
        bool checked=false;
        QTimer::singleShot(0,&window,[&]{
            auto *dialog=dynamic_cast<RelationsDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            QTimer::singleShot(1000,dialog,&QDialog::reject);
            dialog->findChild<QAction*>("addWorkfaceSequence")->trigger();
            auto *summary=dialog->findChild<QComboBox*>("workfaceSequenceSummary");
            auto *order=dialog->findChild<QListWidget*>("workfaceSequenceOrder");
            auto *save=dialog->findChild<QPushButton*>("saveRelation");
            QVERIFY(summary && order && save);
            QVERIFY(!save->isEnabled());
            summary->setCurrentIndex(summary->findData(group));
            QCOMPARE(order->count(),1);
            QCOMPARE(order->item(0)->text(),children[0].name+" → "+children[1].name);
            QVERIFY(save->isEnabled());
            save->click();
            QVERIFY(dialog->changed());
            checked=true;
            dialog->accept();
        });
        window.findChild<QAction*>("relations")->trigger();
        QVERIFY(checked);
        const auto relations=db.dependencies();
        QCOMPARE(relations.size(),1);
        QCOMPARE(relations.first().predecessor,children[0].id);
        QCOMPARE(relations.first().successor,children[1].id);
    }
    void manyToOneAddsSelectedPredecessorsAndSkipsCycles() {
        QTemporaryDir dir;
        pf::Database db(dir.filePath("schedule.db"));
        pf::Activity task;
        task.name="验收";
        const int group=db.addTask(task);
        const auto segments=db.splitTaskByWorkfaces(group,workfaceSplits(db,3,96));
        task.name="移交";
        task.type=pf::ActivityType::Milestone;
        const int handover=db.addTask(task);
        db.addDependency({handover,segments[2]});

        RelationsDialog dialog(db);
        bool checked=false;
        QTimer::singleShot(0,&dialog,[&]{
            auto *batch=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(batch);
            QTimer::singleShot(1000,batch,&QDialog::reject);
            auto *successor=batch->findChild<QComboBox*>("batchSuccessor");
            auto *scope=batch->findChild<QComboBox*>("batchPredecessorGroup");
            auto *tasks=batch->findChild<QListWidget*>("batchPredecessorTasks");
            auto *save=batch->findChild<QPushButton*>("saveBatchPredecessors");
            QVERIFY(successor && scope && tasks && save);
            successor->setCurrentIndex(successor->findData(handover));
            scope->setCurrentIndex(scope->findData(group));
            QCOMPARE(tasks->count(),3);
            QVERIFY(tasks->item(2)->text().contains("会形成循环"));
            QVERIFY(save->isEnabled());
            checked=true;
            save->click();
        });
        dialog.findChild<QAction*>("addPredecessors")->trigger();
        QVERIFY(checked);
        QVERIFY(dialog.changed());
        const auto relations=db.dependencies();
        QCOMPARE(relations.size(),3);
        for (int i=0;i<2;++i) {
            QCOMPARE(relations[i+1].predecessor,segments[i]);
            QCOMPARE(relations[i+1].successor,handover);
        }
    }
    void pythonMainWindowLayoutAndControlsArePreserved() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));auto settings=db.projectSettings();settings.autoRecalculate=false;db.updateSettings(settings);
        Window window(db.path());window.show();QTest::qWait(25);
        QVERIFY(window.findChildren<QToolBar*>().isEmpty());
        QCOMPARE(window.centralWidget()->layout()->contentsMargins(),QMargins(20,16,20,18));
        auto *recalculate=window.findChild<QPushButton*>("recalculateButton");QVERIFY(recalculate);QCOMPARE(recalculate->text(),QStringLiteral("重新排期"));QVERIFY(!recalculate->icon().isNull());
        for(const auto *name:{"projectSettingsButton","manageTradesButton","manageTemplatesButton","manageResourcesButton","managePathsButton","manageCalendarButton","addTaskButton","addChildButton","splitTaskButton","deleteTaskButton","relationsButton","constraintsButton","fromTemplateButton"}){
            auto *button=window.findChild<QPushButton*>(name);QVERIFY2(button,name);QCOMPARE(button->size(),QSize(38,38));QVERIFY(!button->icon().isNull());QVERIFY(!button->accessibleName().isEmpty());
        }
        QVERIFY(!window.findChild<QPushButton*>("addChildButton")->isEnabled());
        QVERIFY(window.findChild<QLabel*>("projectFinish")->text().startsWith("项目预计完成\n"));
        auto *tabs=window.findChild<QTabWidget*>("contentTabs");QVERIFY(tabs->documentMode());
        QVERIFY(window.findChild<QLabel*>("tradeLegend"));QVERIFY(window.findChild<QLabel*>("networkLegend"));QVERIFY(window.findChild<QLabel*>("deadlineStatus"));
    }
    void taskDurationUnitsPreserveMinutesAndOriginalFormControls() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));pf::Activity input;input.name="单位换算";input.durationMinutes=600;
        TaskDialog dialog(db,input);auto *value=dialog.findChild<QDoubleSpinBox*>("durationValue");auto *unit=dialog.findChild<QComboBox*>("durationUnit");QVERIFY(value);QVERIFY(unit);QCOMPARE(unit->count(),3);QCOMPARE(value->value(),10.0);
        unit->setCurrentIndex(unit->findData(480));QCOMPARE(value->value(),1.25);value->setValue(2.5);QCOMPARE(dialog.task().durationMinutes,1200);
        unit->setCurrentIndex(unit->findData(60));QCOMPARE(value->value(),20.0);unit->setCurrentIndex(unit->findData(1));QCOMPARE(value->value(),1200.0);value->setValue(5);
        for(int i=0;i<20;++i){unit->setCurrentIndex(unit->findData(480));unit->setCurrentIndex(unit->findData(60));unit->setCurrentIndex(unit->findData(1));}QCOMPARE(dialog.task().durationMinutes,5);
        QVERIFY(dialog.findChildren<QTabWidget*>().isEmpty());QVERIFY(dialog.findChild<QListWidget*>("spatialResources"));QVERIFY(dialog.findChild<QListWidget*>("operationalResources"));QVERIFY(dialog.findChild<QLabel*>("crewRequirement")->text().contains("杂工"));
        auto *occupancy=dialog.findChild<QComboBox*>("spatialOccupancy");occupancy->setCurrentIndex(occupancy->findData("reduce"));QVERIFY(dialog.findChild<QDoubleSpinBox*>("trafficReduction")->isEnabled());occupancy->setCurrentIndex(occupancy->findData("close"));QVERIFY(!dialog.findChild<QDoubleSpinBox*>("trafficReduction")->isEnabled());
        auto *type=dialog.findChild<QComboBox*>("taskType");type->setCurrentIndex(type->findData("milestone"));QCOMPARE(dialog.task().durationMinutes,0);QVERIFY(!unit->isEnabled());QVERIFY(!value->isEnabled());type->setCurrentIndex(type->findData("work"));QCOMPARE(dialog.task().durationMinutes,5);
    }
    void templateSelectorAndInheritedInstancePageFollowTheSelectedTemplate() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));pf::ProcessTemplate entry;entry.name="砌筑作业";int first=db.addProcessTemplate(entry);entry.name="涂装作业";int second=db.addProcessTemplate(entry);pf::WorkTemplateStep step;step.templateId=first;step.name="砌筑";db.addWorkTemplateStep(step);step.templateId=second;step.name="涂装";db.addWorkTemplateStep(step);int instance=db.createWorkTemplateInstance(first,"一层砌筑");
        TemplateLibraryDialog dialog(db);auto *tabs=dialog.findChild<QTabWidget*>("templateTabs");QCOMPARE(tabs->count(),3);QCOMPARE(tabs->tabText(1),QStringLiteral("工序衔接"));auto *selector=dialog.findChild<QComboBox*>("templateSelector");auto *instances=dialog.findChild<QTableWidget*>("templateInstances");selector->setCurrentIndex(selector->findData(first));QCOMPARE(instances->rowCount(),1);QCOMPARE(instances->item(0,0)->data(Qt::UserRole).toInt(),instance);QCOMPARE(instances->columnCount(),4);QVERIFY(tabs->tabText(2).contains("砌筑作业"));
        selector->setCurrentIndex(selector->findData(second));QCOMPARE(instances->rowCount(),0);QVERIFY(tabs->tabText(2).contains("涂装作业"));auto *templates=dialog.findChild<QTableWidget*>("templatesTable");for(int row=0;row<templates->rowCount();++row)if(templates->item(row,0)->data(Qt::UserRole).toInt()==first)templates->selectRow(row);QCOMPARE(selector->currentData().toInt(),first);QCOMPARE(instances->rowCount(),1);
        tabs->setCurrentIndex(1);
        QTimer::singleShot(0,[=]{
            auto *editor=QApplication::activeModalWidget();
            auto *before=editor->findChild<QComboBox*>("rulePredecessor");
            auto *after=editor->findChild<QComboBox*>("ruleSuccessor");
            before->setCurrentIndex(before->findData(first));
            after->setCurrentIndex(after->findData(second));
            editor->findChild<QPushButton*>("saveRecord")->click();
        });
        dialog.findChild<QPushButton*>("addTemplateRule")->click();
        const auto rules=db.processTemplateDependencies();
        QCOMPARE(rules.size(),1);
        QCOMPARE(rules.first().predecessor,first);
        QCOMPARE(rules.first().successor,second);
    }
    void originalProjectSettingsControlsKeepTheirValues() {
        pf::ProjectSettings settings;settings.autoRecalculate=false;settings.crewMaxConsecutiveDays=0;ProjectDialog dialog(settings);auto *limit=dialog.findChild<QCheckBox*>("limitConsecutiveDays");auto *days=dialog.findChild<QSpinBox*>("crewMaxConsecutiveDays");auto *mode=dialog.findChild<QComboBox*>("scheduleUpdateMode");QVERIFY(!limit->isChecked());QVERIFY(!days->isEnabled());QVERIFY(!dialog.settings().autoRecalculate);QCOMPARE(dialog.settings().crewMaxConsecutiveDays,0);limit->setChecked(true);days->setValue(4);mode->setCurrentIndex(0);QCOMPARE(dialog.settings().crewMaxConsecutiveDays,4);QVERIFY(dialog.settings().autoRecalculate);
    }
    void relationEditorAddsAndEditsInline() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));pf::Activity task;task.name="前序";int before=db.addTask(task);task.name="后续";int after=db.addTask(task);RelationsDialog dialog(db);dialog.findChild<QAction*>("addSingleRelation")->trigger();auto *a=dialog.findChild<QComboBox*>("relationPredecessor"),*b=dialog.findChild<QComboBox*>("relationSuccessor");a->setCurrentIndex(a->findData(before));b->setCurrentIndex(b->findData(after));dialog.findChild<QPushButton*>("saveRelation")->click();QCOMPARE(db.dependencies().size(),1);int id=db.dependencies().first().id;
        auto *table=dialog.findChild<QTableWidget*>("relationsTable");QCOMPARE(table->horizontalHeaderItem(0)->text(),QStringLiteral("来源"));table->selectRow(0);dialog.findChild<QPushButton*>("editRelation")->click();QVERIFY(!dialog.findChild<QComboBox*>("relationType"));dialog.findChild<QDoubleSpinBox*>("relationLag")->setValue(.5);dialog.findChild<QComboBox*>("relationCategory")->setCurrentIndex(1);dialog.findChild<QPushButton*>("saveRelation")->click();auto result=db.dependencies().first();QCOMPARE(result.id,id);QCOMPARE(result.lagDays,.5);QCOMPARE(result.category,QStringLiteral("material"));QVERIFY(dialog.changed());
    }
    void resourceCategoriesAndInlineTradesMatchThePythonWorkflow() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));pf::Resource resource;resource.name="施工班组";resource.type=pf::ResourceType::Crew;resource.skills={"杂工"};db.addResource(resource);resource.name="检测员";resource.type=pf::ResourceType::Inspector;db.addResource(resource);resource.name="运输设备";resource.type=pf::ResourceType::Equipment;db.addResource(resource);
        QTimer::singleShot(0,[]{auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());QVERIFY(dialog);auto *categories=dialog->findChild<QTabBar*>("resourceCategories");QCOMPARE(categories->count(),3);auto *table=dialog->findChild<QTableWidget*>("resourceTable");QCOMPARE(table->rowCount(),2);QCOMPARE(table->columnCount(),6);categories->setCurrentIndex(1);QCOMPARE(table->rowCount(),1);QCOMPARE(table->columnCount(),5);QCOMPARE(table->item(0,0)->text(),QStringLiteral("运输设备"));QVERIFY(!dialog->findChild<QPushButton*>("班组日历")->isVisible());dialog->reject();});QVERIFY(!manageResources(db,nullptr));
        QTimer::singleShot(0,[]{auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());QVERIFY(dialog);auto *name=dialog->findChild<QLineEdit*>("tradeName");name->setText("防水工");dialog->findChild<QPushButton*>("saveTrade")->click();auto *table=dialog->findChild<QTableWidget*>("tradesTable");for(int i=0;i<table->rowCount();++i)if(table->item(i,0)->text()=="防水工")table->selectRow(i);dialog->findChild<QPushButton*>("editTrade")->click();name->setText("防水施工");dialog->findChild<QPushButton*>("saveTrade")->click();dialog->reject();});QVERIFY(manageTrades(db,nullptr));bool found=false;for(const auto &trade:db.trades()){QVERIFY(trade.name!="防水工");found|=trade.name=="防水施工";}QVERIFY(found);
    }
    void materialDeliveriesCanBeManagedByBatch() {
        QTemporaryDir dir;
        const auto path=dir.filePath("schedule.db");
        pf::Database db(path);
        const auto earlier=pf::civil(QDate(2026,12,8),QTime(9,30));
        const auto later=earlier.addDays(1);
        bool finished=false;
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            // Close the outer modal even when a verification fails.
            const QScopeGuard close([&]{dialog->reject();});
            auto *categories=dialog->findChild<QTabBar*>("resourceCategories");
            QVERIFY(categories);
            QCOMPARE(categories->tabText(2),QStringLiteral("材料管理"));
            categories->setCurrentIndex(2);
            auto *table=dialog->findChild<QTableWidget*>("resourceTable");
            QCOMPARE(table->rowCount(),0);
            auto *add=dialog->findChild<QPushButton*>("新增");
            auto enterDelivery=[&](const QDateTime &arrival,double quantity){
                auto *editor=QApplication::activeModalWidget();
                editor->findChild<QLineEdit*>("materialName")->setText("钢筋");
                editor->findChild<QDateTimeEdit*>("materialArrival")->setDateTime(arrival);
                editor->findChild<QDoubleSpinBox*>("materialQuantity")->setValue(quantity);
                editor->findChild<QLineEdit*>("materialUnit")->setText("吨");
                editor->findChild<QPushButton*>("saveMaterialDelivery")->click();
            };
            QTimer::singleShot(0,[&]{enterDelivery(later,20);});
            add->click();
            QTimer::singleShot(0,[&]{enterDelivery(earlier,12.375);});
            add->click();
            QCOMPARE(table->rowCount(),2);
            QCOMPARE(table->item(0,1)->text(),QStringLiteral("2026-12-08 09:30"));
            QCOMPARE(table->item(0,2)->text(),QStringLiteral("12.375"));
            QCOMPARE(table->item(0,3)->text(),QStringLiteral("吨"));
            table->selectRow(0);
            QTimer::singleShot(0,[&]{enterDelivery(earlier,15.25);});
            dialog->findChild<QPushButton*>("编辑")->click();
            QCOMPARE(table->item(0,2)->text(),QStringLiteral("15.25"));
            table->selectRow(1);
            QTimer::singleShot(0,[]{
                auto *box=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());
                box->button(QMessageBox::Yes)->click();
            });
            dialog->findChild<QPushButton*>("删除")->click();
            QCOMPARE(table->rowCount(),1);
            finished=true;
        });
        QVERIFY(!manageResources(db,nullptr));
        QVERIFY(finished);
        pf::Database reopened(path);
        const auto deliveries=reopened.materialDeliveries();
        QCOMPARE(deliveries.size(),1);
        QCOMPARE(deliveries.first().name,QStringLiteral("钢筋"));
        QCOMPARE(deliveries.first().plannedArrival,earlier);
        QCOMPARE(deliveries.first().quantity,15.25);
        QCOMPARE(deliveries.first().unit,QStringLiteral("吨"));
        QVERIFY(reopened.operationalResources().isEmpty());
    }
    void spatialPageCreatesAndEditsSpaceDirectly() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));PathNetworkDialog dialog(db);dialog.show();
        QTimer::singleShot(0,[]{auto *editor=QApplication::activeModalWidget();QVERIFY(editor);editor->findChild<QLineEdit*>("resourceName")->setText("一层工作面");editor->findChild<QPushButton*>("saveResource")->click();});dialog.findChild<QPushButton*>("addSpace")->click();QCOMPARE(db.spatialObjects().size(),1);auto *table=dialog.findChild<QTableWidget*>("spacesTable");QCOMPARE(table->rowCount(),1);table->selectRow(0);
        QTimer::singleShot(0,[]{auto *editor=QApplication::activeModalWidget();QVERIFY(editor);editor->findChild<QLineEdit*>("resourceName")->setText("二层工作面");editor->findChild<QPushButton*>("saveResource")->click();});dialog.findChild<QPushButton*>("editSpace")->click();QCOMPARE(db.spatialObjects().first().name,QStringLiteral("二层工作面"));QVERIFY(dialog.changed());
    }
    void constraintOverviewFiltersByKindAndText() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));auto settings=db.projectSettings();settings.autoRecalculate=false;db.updateSettings(settings);pf::Activity task;task.name="待确认移交";task.type=pf::ActivityType::Milestone;task.durationMinutes=0;task.eventStatus=pf::EventStatus::Pending;db.addTask(task);Window window(db.path());
        QTimer::singleShot(0,[]{auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());QVERIFY(dialog);auto *table=dialog->findChild<QTableWidget*>("constraintTable");QVERIFY(table->rowCount()>0);auto *kind=dialog->findChild<QComboBox*>("constraintKind");kind->setCurrentIndex(kind->findData("state"));dialog->findChild<QLineEdit*>("constraintSearch")->setText("待确认移交");int shown=0;for(int row=0;row<table->rowCount();++row)if(!table->isRowHidden(row)){++shown;QCOMPARE(table->item(row,0)->data(Qt::UserRole).toString(),QStringLiteral("state"));}QVERIFY(shown>0);QCOMPARE(dialog->findChild<QLabel*>("constraintCount")->text(),QStringLiteral("找到 %1 条").arg(shown));dialog->reject();});window.findChild<QAction*>("constraints")->trigger();
    }
    void pythonUiRenderGallery() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));auto settings=db.projectSettings();settings.autoRecalculate=false;settings.planName="界面回归验证";settings.projectStart=QDate(2026,11,2);settings.requiredFinish=QDate(2026,11,6);db.updateSettings(settings);
        pf::Resource crew;crew.name="泥瓦一班";crew.type=pf::ResourceType::Crew;crew.skills={"泥瓦工"};db.addResource(crew);pf::Activity task;task.name="住宅施工";int parent=db.addTask(task);task.name="墙面施工";task.parentId=parent;task.trade="泥瓦工";task.durationMinutes=1440;int before=db.addTask(task);task.name="现场验收";task.type=pf::ActivityType::Inspection;task.durationMinutes=240;int after=db.addTask(task);db.addDependency({before,after,2});pf::SchedulingService(db).recalculate();
        QString folder=QStringLiteral(UI_RENDER_DIRECTORY)+"/parity";QDir().mkpath(folder);auto save=[&](QWidget &widget,const QString &name){widget.show();QTest::qWait(20);QVERIFY(widget.grab().save(folder+"/"+name+".png"));};
        Window window(db.path());window.resize(1320,820);auto *tabs=window.findChild<QTabWidget*>("contentTabs");QStringList names{"tasks","gantt","network","network-single"};for(int i=0;i<4;++i){tabs->setCurrentIndex(i);save(window,names[i]);}
        TaskDialog taskDialog(db,*db.task(before),&window);save(taskDialog,"task-editor");taskDialog.close();ProjectDialog project(settings,&window);save(project,"project");project.close();TemplateLibraryDialog templates(db,&window);save(templates,"templates");templates.close();RelationsDialog relations(db,&window);save(relations,"relations");relations.close();PathNetworkDialog paths(db,&window);save(paths,"paths");paths.close();
        auto captureModal=[&](const QString &name){QTimer::singleShot(0,[&,name]{auto *dialog=qobject_cast<QDialog*>(QApplication::activeModalWidget());QVERIFY(dialog);save(*dialog,name);dialog->reject();});};captureModal("actuals");QVERIFY(!editExecution(&window,db,before));captureModal("resources");QVERIFY(!manageResources(db,&window));captureModal("calendar");QVERIFY(!manageCalendar(db,&window));captureModal("trades");QVERIFY(!manageTrades(db,&window));captureModal("constraints");window.findChild<QAction*>("constraints")->trigger();
        int crewId=db.resources(pf::ResourceType::Crew).first().id;captureModal("crew-work");showCrewWork(db,crewId,&window);CrewCalendarDialog crewCalendar(db,crewId,&window);save(crewCalendar,"crew-calendar");crewCalendar.close();
    }
    void independentPflProjectKeepsPreferencesUntilPublication(){
        QTemporaryDir dir;QVERIFY(dir.isValid());
        auto parsed=pf::text::parse(R"pfl([FORMAT]
version=1
[PROJECT]
start=2026-12-01T08:00
[RESOURCES]
C1 type=crew name="甲" skills=杂工
C2 type=crew name="乙" skills=杂工
[TASKS]
T1 name="作业"
T2 name="检查" type=inspection
[DEPENDENCIES]
T1 -> T2 source=process_template lag_days=0.25 calendar=workday category=inspection
[PREVIOUS_PLAN]
T1 start=2026-10-01T08:00 finish=2026-10-01T17:00 crew=C2 intervals=[]
)pfl");
        QVERIFY(parsed.input);
        auto path=dir.filePath("首排偏好.planforge");
        pf::snapshot::importFile(*parsed.input,path,false,pf::snapshot::ImportPolicy::IndependentProject);
        pf::Database db(path);
        QVERIFY(db.scheduleRuns().isEmpty());
        const auto task=db.task(1).value();
        QCOMPARE(task.previousCrewId.value(),2);
        QVERIFY(task.previousProductiveIntervals && task.previousProductiveIntervals->isEmpty());
        QVERIFY(!task.execution.actualStart.isValid());
        const auto link=db.dependencies().first();
        QCOMPARE(link.sourceType,"manual");
        QCOMPARE(link.lagDays,0.25);
        QCOMPARE(link.calendar,pf::LagCalendar::Workday);
        QCOMPARE(link.category,"inspection");
        const auto saved=pf::SchedulingService(db).recalculate();
        QVERIFY(saved.runId>0);
        QCOMPARE(saved.result.crewAssignments.value(1),2);
        QCOMPARE(db.task(1)->previousDates->start.date(),QDate(2026,12,1));
        QCOMPARE(db.scheduleRuns().size(),1);
    }
    void pflGuiRoundTrip(){
        QTemporaryDir dir;QVERIFY(dir.isValid());
        const auto original=dir.filePath("原工程.planforge");
        const auto snapshot=dir.filePath("施工快照.pfl");
        const auto target=dir.filePath("新工程.planforge");
        pf::Database db(original);
        auto settings=db.projectSettings();settings.autoRecalculate=false;
        settings.projectStart=QDate(2026,12,1);settings.planName="住宅楼施工计划";db.updateSettings(settings);
        pf::Resource machine;machine.name="搅拌机";machine.type=pf::ResourceType::Equipment;
        const int rid=db.addResource(machine);
        pf::Activity a;a.name="一层施工";a.type=pf::ActivityType::Inspection;
        int root=db.addTask(a,{rid});
        a.parentId=root;a.name="基层检查";a.durationMinutes=480*30;
        int first=db.addTask(a,{rid});
        a.name="验收";a.durationMinutes=120;int second=db.addTask(a);
        db.addDependency({first,second});
        auto saved=pf::SchedulingService(db).recalculate();
        QVERIFY(saved.result.isComplete());
        Window window(original);window.show();
        auto *exportButton=window.findChild<QPushButton*>("exportPflButton");
        auto *importAction=window.findChild<QAction*>("importPfl");
        QVERIFY(exportButton && exportButton->isVisible() && importAction);
        const auto nativeDisabled=QApplication::testAttribute(Qt::AA_DontUseNativeDialogs);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
        auto restore=qScopeGuard([&]{QApplication::setAttribute(Qt::AA_DontUseNativeDialogs,nativeDisabled);});
        QString openPath=snapshot,error;
        bool confirmed=false,cancel=false;
        QTimer respond;
        QElapsedTimer timeout;timeout.start();
        connect(&respond,&QTimer::timeout,&window,[&]{
            auto *modal=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            if(!modal)return;
            if(timeout.elapsed()>10000){error="等待对话框超时 "+modal->windowTitle();modal->reject();return;}
            if(auto *file=qobject_cast<QFileDialog*>(modal)){
                const auto path=file->acceptMode()==QFileDialog::AcceptOpen?openPath:
                    file->defaultSuffix()=="pfl"?dir.filePath("施工快照"):target;
                auto *edit=file->findChild<QLineEdit*>("fileNameEdit");
                if(!edit){error="无法设置文件名";file->reject();return;}
                edit->setText(QDir::toNativeSeparators(path));
                QMetaObject::invokeMethod(file,"accept");
            }else if(auto *box=qobject_cast<QMessageBox*>(modal)){
                if(box->text()=="导入到独立新工程并打开？"){
                    confirmed=box->informativeText().contains("历史偏好");
                    if(!cancel)for(auto *button:box->buttons()){
                        if(box->buttonRole(button)==QMessageBox::AcceptRole){button->click();return;}
                    }
                }else error=box->text();
                box->reject();
            }
        });
        respond.start(30);
        QTest::mouseClick(exportButton,Qt::LeftButton);
        QVERIFY2(error.isEmpty(),qPrintable(error));QVERIFY(QFileInfo::exists(snapshot));
        QCOMPARE(window.database().path(),original);
        cancel=true;importAction->trigger();
        QVERIFY2(confirmed,qPrintable(error));QVERIFY(!QFileInfo::exists(target));
        QCOMPARE(window.database().path(),original);
        cancel=false;importAction->trigger();
        QVERIFY2(error.isEmpty(),qPrintable(error));
        QCOMPARE(window.database().path(),target);
        QVERIFY(window.database().scheduleRuns().isEmpty());
        auto activity=window.database().task(first).value();
        QVERIFY(activity.previousDates);QCOMPARE(*activity.previousDates,saved.result.dates[first]);
        QCOMPARE(activity.execution.status,pf::ExecutionStatus::Unknown);
        QCOMPARE(window.database().dependencies().size(),1);
        openPath=dir.filePath("错误.pfl");
        QFile invalid(openPath);QVERIFY(invalid.open(QIODevice::WriteOnly));
        invalid.write("[FORMAT]\nversion=2\n");invalid.close();
        importAction->trigger();
        QVERIFY2(error.contains("PFL100") && error.contains("第 2 行"),qPrintable(error));
        QCOMPARE(window.database().path(),target);
        respond.stop();
        QSignalSpy finished(&window,&Window::scheduleFinished);
        window.recalculate();
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(),1,10000);
        QVERIFY(finished.first().first().toBool());
        QCOMPARE(window.database().scheduleRuns().size(),1);
        QCOMPARE(db.scheduleRuns().size(),1);
        QCOMPARE(window.database().scheduleResults()[second].dates.value(),saved.result.dates[second]);
        auto *tree=window.findChild<TaskTree*>("taskTree");
        auto *gantt=window.findChild<GanttWidget*>("ganttView");
        QVERIFY(tree && gantt);
        auto *parent=tree->topLevelItem(0);QVERIFY(parent);
        QCOMPARE(parent->childCount(),2);
        parent->setExpanded(false);QVERIFY(!parent->isExpanded());
        parent->setExpanded(true);QVERIFY(parent->isExpanded());
        QDir().mkpath(UI_RENDER_DIRECTORY);
        QVERIFY(window.grab().save(QString(UI_RENDER_DIRECTORY)+"/pfl-import.png"));
        window.findChild<QTabWidget*>()->setCurrentIndex(1);
        QCoreApplication::processEvents();
        QVERIFY(gantt->isVisible());
        auto *bar=gantt->horizontalScrollBar();QVERIFY(bar->maximum()>0);
        bar->setValue(bar->maximum()/2);QVERIFY(bar->value()>0);
        QCoreApplication::processEvents();
        QVERIFY(window.grab().save(QString(UI_RENDER_DIRECTORY)+"/pfl-gantt.png"));
    }
    void projectFilesRoundTripAndFailedOpenPreservesCurrentProject() {
        QTemporaryDir dir;
        pf::Database source(dir.filePath("legacy.db"));
        auto settings=source.projectSettings();settings.autoRecalculate=false;settings.planName="工程甲";source.updateSettings(settings);
        pf::Activity task;task.name="基础施工";int id=source.addTask(task);
        source.saveCalendarException(QDate(2026,12,1),false,"休息");
        pf::StoredScheduleResult result;result.reason="历史结果";source.saveSchedule({{id,result}},"版本一");
        Window window(source.path());
        const auto project=dir.filePath("工程 甲.planforge");window.saveProjectAs(project);
        QCOMPARE(window.database().path(),project);
        QCOMPARE(window.database().tasks().first().name,task.name);
        QCOMPARE(window.database().projectSettings().planName,settings.planName);
        QCOMPARE(window.database().calendarExceptions().size(),1);
        QCOMPARE(window.database().scheduleRuns().size(),1);
        task.name="仅副本新增";window.database().addTask(task);QCOMPARE(source.tasks().size(),1);
        const auto fresh=dir.filePath("工程乙.planforge");window.newProject(fresh);QVERIFY(window.database().tasks().isEmpty());
        window.openProject(project);QCOMPARE(window.database().tasks().size(),2);
        const auto invalid=dir.filePath("invalid.db");QFile file(invalid);QVERIFY(file.open(QIODevice::WriteOnly));file.write("not a project");file.close();
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,window.openProject(invalid));QCOMPARE(window.database().path(),project);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,window.openProject(dir.filePath("missing.planforge")));
        QVERIFY(!QFileInfo::exists(dir.filePath("missing.planforge")));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,window.newProject(project));
        QVERIFY(window.findChild<QAction*>("openProject"));
    }
    void dataDirectorySelectsItsOwnDatabaseAndCanBeReopened() {
        QTemporaryDir dir;QVERIFY(dir.isValid());
        const auto dataDir=dir.filePath("带 空格/data");
        QCommandLineParser parser;pf::addProjectPathOptions(parser);
        QVERIFY(parser.parse({"planforge","--data-dir",dataDir}));
        const auto path=pf::projectDatabasePath(parser);
        QCOMPARE(path,QDir(dataDir).filePath("schedule.db"));
        {pf::Database db(path);pf::Activity task;task.name="数据目录持久化";db.addTask(task);}
        pf::Database reopened(path);QCOMPARE(reopened.tasks().size(),1);
        QCOMPARE(reopened.tasks().first().name,QStringLiteral("数据目录持久化"));
        QCommandLineParser relative;pf::addProjectPathOptions(relative);
        QVERIFY(relative.parse({"planforge","--data-dir",QDir::current().relativeFilePath(dataDir)}));
        QCOMPARE(pf::projectDatabasePath(relative),path);
    }
    void startupPathsPreserveDatabaseOptionAndRejectAmbiguity() {
        QCommandLineParser parser;pf::addProjectPathOptions(parser);
        QVERIFY(parser.parse({"planforge","--database","custom.db"}));
        QCOMPARE(pf::projectDatabasePath(parser),QDir::current().filePath("custom.db"));
        QVERIFY(parser.parse({"planforge","--data-dir","data","--database","custom.db"}));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, pf::projectDatabasePath(parser));
        QVERIFY(parser.parse({"planforge","--data-dir",""}));
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, pf::projectDatabasePath(parser));
        QVERIFY(parser.parse({"planforge"}));
        QCOMPARE(pf::projectDatabasePath(parser),QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath("data/schedule.db"));
    }
    void sameNameWorkfaceSummarySplitsTotalDuration() {
        QTemporaryDir dir;
        const auto path=dir.filePath("schedule.db");
        pf::Database db(path);
        auto settings=db.projectSettings();
        settings.autoRecalculate=false;
        db.updateSettings(settings);
        pf::Activity activity;
        activity.name="钢筋绑扎（施工）";
        const int summary=db.addTask(activity);
        const auto faces=workfaceSplits(db,3,120);
        const auto leaves=db.splitTaskByWorkfaces(summary,faces);
        const auto legacyName=db.task(leaves[1])->resources.first().name+" · 钢筋绑扎";
        db.session([&](pf::DatabaseSession &s){
            s.execute("UPDATE tasks SET name=? WHERE id=?",{"钢筋绑扎（旧标记 (203)）",leaves[0]});
            s.execute("UPDATE tasks SET name=? WHERE id=?",{legacyName,leaves[1]});
        });

        Window window(path);
        auto *tree=window.findChild<TaskTree*>("taskTree");
        auto *summaryItem=tree->topLevelItem(0);
        QCOMPARE(summaryItem->text(TaskTree::Name),QStringLiteral("钢筋绑扎"));
        QCOMPARE(summaryItem->child(0)->text(TaskTree::Name),db.task(leaves[0])->displayName());
        QVERIFY(summaryItem->child(0)->text(TaskTree::Name).endsWith(db.task(leaves[0])->resources.first().name));
        for(int id:leaves) QCOMPARE(db.task(id)->name,QStringLiteral("钢筋绑扎"));

        auto first=*db.task(leaves.first());
        first.durationMinutes=240;
        first.earliestStart=pf::civil(QDate(2026,11,3),QTime(8,0));
        db.updateTask(first.id,first);
        tree->setCurrentItem(summaryItem);
        QTimer::singleShot(0,&window,[]{
            auto *dialog=QApplication::activeModalWidget();
            QVERIFY(dialog);
            auto *duration=dialog->findChild<QDoubleSpinBox*>("durationValue");
            auto *unit=dialog->findChild<QComboBox*>("durationUnit");
            auto *save=dialog->findChild<QPushButton*>("saveTask");
            if(!duration || !unit || !save || !duration->isEnabled()) {
                qobject_cast<QDialog*>(dialog)->reject();
                QFAIL("Same-name summary duration must be editable");
            }
            QCOMPARE(duration->value(),1.0);
            unit->setCurrentIndex(unit->findData(1));
            duration->setValue(302);
            dialog->findChild<QLineEdit*>("taskName")->setText("钢筋施工（新名称）");
            dialog->findChild<QComboBox*>("taskTrade")->setCurrentIndex(1);
            save->click();
        });
        window.findChild<QAction*>("editTask")->trigger();
        QCOMPARE(db.task(summary)->durationMinutes,302);
        for(qsizetype i=0;i<leaves.size();++i) {
            const auto leaf=db.task(leaves[i]);
            QCOMPARE(leaf->durationMinutes,i<2?101:100);
            QCOMPARE(leaf->name,QStringLiteral("钢筋施工"));
            QCOMPARE(leaf->trade,db.task(summary)->trade);
            QCOMPARE(leaf->resources.first().id,faces[i].workfaceId);
        }
        QCOMPARE(db.task(first.id)->earliestStart.date(),first.earliestStart.date());

        first=*db.task(first.id);
        first.name="另一工序";
        db.updateTask(first.id,first);
        TaskDialog mixed(db,*db.task(summary));
        QVERIFY(!mixed.findChild<QDoubleSpinBox*>("durationValue")->isEnabled());
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument,db.updateTask(summary,*db.task(summary),std::nullopt,false,pf::Database::DurationEdit::SplitTotal));
    }
    void eventOnlySummaryCanBeRenamedWithoutChangingEvents() {
        QTemporaryDir dir;QVERIFY(dir.isValid());pf::Database db(dir.filePath("schedule.db"));
        pf::Activity root;root.name="审批流程";int parent=db.addTask(root);
        pf::Activity event;event.name="批准";event.type=pf::ActivityType::Milestone;event.durationMinutes=0;event.parentId=parent;event.eventStatus=pf::EventStatus::Pending;int child=db.addTask(event);
        TaskDialog dialog(db,*db.task(parent));
        QCOMPARE(dialog.task().durationMinutes,0);
        dialog.findChild<QLineEdit*>("taskName")->setText("批准流程");
        try{db.updateTask(parent,dialog.task());}catch(const std::exception &e){QFAIL(e.what());}
        dialog.findChild<QPushButton*>("saveTask")->click();QCOMPARE(dialog.result(),int(QDialog::Accepted));
        QCOMPARE(db.task(parent)->name,QStringLiteral("批准流程"));QCOMPARE(db.task(parent)->durationMinutes,0);
        QCOMPARE(db.task(child)->durationMinutes,0);QCOMPARE(db.task(child)->eventStatus,pf::EventStatus::Pending);
        QVERIFY(pf::SchedulingService(db).recalculate().result.dates.isEmpty());
    }
    void crewWorkLabelsInferredAndRecordedHistoricalIntervals() {
        QTemporaryDir directory;pf::Database db(directory.filePath("schedule.db"));pf::Resource crew;crew.name="历史班组";crew.type=pf::ResourceType::Crew;crew.skills={"杂工"};int crewId=db.addResource(crew);pf::Activity task;task.name="已有计划";int id=db.addTask(task);pf::StoredScheduleResult stored;stored.crewId=crewId;stored.dates=pf::Span{pf::civil(QDate(2026,11,2),QTime(8,0)),pf::civil(QDate(2026,11,2),QTime(17,0))};db.saveSchedule({{id,stored}},"旧时段格式");QTimer::singleShot(0,[]{auto *dialog=QApplication::activeModalWidget();QVERIFY(dialog);auto *source=dialog->findChild<QLabel*>("workIntervalsSource");QVERIFY(source);QVERIFY(source->text().contains("推算"));qobject_cast<QDialog*>(dialog)->accept();});showCrewWork(db,crewId,nullptr);
        stored.productiveIntervals=QVector<pf::Span>{{pf::civil(QDate(2026,11,2),QTime(8,0)),pf::civil(QDate(2026,11,2),QTime(12,0))},{pf::civil(QDate(2026,11,2),QTime(13,0)),pf::civil(QDate(2026,11,2),QTime(17,0))}};db.saveSchedule({{id,stored}},"精确时段格式");QTimer::singleShot(0,[]{auto *dialog=QApplication::activeModalWidget();QVERIFY(dialog);QVERIFY(dialog->findChild<QLabel*>("workIntervalsSource")->text().contains("精确记录"));QCOMPARE(dialog->findChild<QTableWidget*>()->rowCount(),2);qobject_cast<QDialog*>(dialog)->accept();});showCrewWork(db,crewId,nullptr);
    }
    void initTestCase(){configureApplicationAppearance(*qApp);}
    void manualModePersistsAndRetainsHierarchyState() {
        QTemporaryDir dir;QVERIFY(dir.isValid());QString path=dir.filePath("schedule.db");
        pf::Database db(path);auto settings=db.projectSettings();settings.autoRecalculate=false;settings.projectStart=QDate(2026,9,7);db.updateSettings(settings);
        pf::Activity root;root.name="汇总任务";int parent=db.addTask(root);
        pf::Activity child;child.name="子任务";child.parentId=parent;db.addTask(child);
        Window window(path);window.show();QTest::qWait(30);
        auto *tree=window.findChild<TaskTree*>("taskTree");QVERIFY(tree);QCOMPARE(tree->topLevelItemCount(),1);QCOMPARE(tree->topLevelItem(0)->childCount(),1);
        auto *addChild=window.findChild<QAction*>("addChild");QVERIFY(!addChild->isEnabled());tree->setCurrentItem(tree->topLevelItem(0));QVERIFY(addChild->isEnabled());
        tree->topLevelItem(0)->setExpanded(false);window.refresh();QVERIFY(!tree->topLevelItem(0)->isExpanded());
        QTest::keyClick(tree,Qt::Key_Escape);QVERIFY(tree->selectedItems().isEmpty());QVERIFY(!addChild->isEnabled());
        QTimer::singleShot(0,[]{auto *dialog=QApplication::activeModalWidget();QVERIFY(dialog);dialog->findChild<QLineEdit*>("taskName")->setText("持久化任务");dialog->findChild<QComboBox*>("durationUnit")->setCurrentIndex(2);dialog->findChild<QDoubleSpinBox*>("durationValue")->setValue(30);dialog->findChild<QPushButton*>("saveTask")->click();});
        window.findChild<QAction*>("addTask")->trigger();QCOMPARE(db.tasks().size(),3);QVERIFY(db.scheduleRuns().isEmpty());
        pf::Database reopened(path);QCOMPARE(reopened.tasks().last().name,QStringLiteral("持久化任务"));
    }
    void backgroundRecalculationPublishesOneVersion() {
        QTemporaryDir dir;QVERIFY(dir.isValid());QString path=dir.filePath("schedule.db");pf::Database db(path);
        auto settings=db.projectSettings();settings.autoRecalculate=false;db.updateSettings(settings);
        pf::Activity event;event.name="开工";event.type=pf::ActivityType::Milestone;event.durationMinutes=0;int id=db.addTask(event);
        Window window(path);window.show();QSignalSpy spy(&window,&Window::scheduleFinished);window.recalculate();QTRY_COMPARE_WITH_TIMEOUT(spy.count(),1,10000);QVERIFY(spy.first().first().toBool());QCOMPARE(db.scheduleRuns().size(),1);QVERIFY(db.scheduleResults().contains(id));QVERIFY(!window.busy());
        auto *tree=window.findChild<TaskTree*>("taskTree");QVERIFY(!tree->topLevelItem(0)->text(TaskTree::Start).isEmpty());
    }
    void eventEditorKeepsZeroDurationAndExplicitState() {
        QTemporaryDir dir;QVERIFY(dir.isValid());pf::Database db(dir.filePath("schedule.db"));pf::Activity input;input.name="材料到场";input.type=pf::ActivityType::Milestone;input.durationMinutes=0;input.eventStatus=pf::EventStatus::Pending;
        TaskDialog dialog(db,input);QVERIFY(!dialog.findChild<QDoubleSpinBox*>("durationValue")->isEnabled());QCOMPARE(dialog.task().durationMinutes,0);QCOMPARE(dialog.task().eventStatus,pf::EventStatus::Pending);QVERIFY(!dialog.task().eventTime.isValid());
        auto *type=dialog.findChild<QComboBox*>("taskType");type->setCurrentIndex(type->findData("inspection"));dialog.findChild<QComboBox*>("durationUnit")->setCurrentIndex(2);dialog.findChild<QDoubleSpinBox*>("durationValue")->setValue(10);QCOMPARE(dialog.task().eventStatus,pf::EventStatus::Derived);QCOMPARE(dialog.task().durationMinutes,10);
    }
    void ganttMilestonesAreOptionalInViewAndExport() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        pf::Database db(dir.filePath("schedule.db"));
        auto settings=db.projectSettings();
        settings.autoRecalculate=false;
        db.updateSettings(settings);
        pf::Activity task;
        task.name="主体养护";
        task.type=pf::ActivityType::Waiting;
        task.calendar=pf::CalendarType::Elapsed;
        const int taskId=db.addTask(task);
        pf::Activity event;
        event.name="主体完成";
        event.type=pf::ActivityType::Milestone;
        event.durationMinutes=0;
        const int eventId=db.addTask(event);
        db.addDependency({taskId,eventId});
        pf::SchedulingService(db).recalculate();

        Window window(db.path());
        auto *chart=window.findChild<GanttWidget*>("ganttView");
        auto *milestones=window.findChild<QCheckBox*>("ganttShowMilestones");
        auto *tree=window.findChild<TaskTree*>("taskTree");
        QVERIFY(chart);
        QVERIFY(milestones);
        QVERIFY(tree);
        QCOMPARE(tree->topLevelItemCount(),2);
        QVERIFY(!milestones->isChecked());
        QCOMPARE(chart->visibleRows().size(),1);
        QCOMPARE(chart->visibleRows().first().id,taskId);
        QVERIFY(chart->barRects(eventId).isEmpty());
        const auto path=dir.filePath("gantt.png");
        chart->exportFullImage(path);
        QCOMPARE(QImage(path).height(),GanttWidget::HeaderHeight+GanttWidget::RowHeight);

        milestones->click();
        QCOMPARE(chart->visibleRows().size(),2);
        QVERIFY(!chart->barRects(eventId).isEmpty());
        chart->exportFullImage(path);
        QCOMPARE(QImage(path).height(),GanttWidget::HeaderHeight+2*GanttWidget::RowHeight);

        milestones->click();
        QCOMPARE(chart->visibleRows().size(),1);
        QVERIFY(chart->barRects(eventId).isEmpty());
        QCOMPARE(tree->topLevelItemCount(),2);
    }
    void rendersScheduledTreeAndScrollableChart() {
        QTemporaryDir dir;QVERIFY(dir.isValid());QString path=dir.filePath("schedule.db");pf::Database db(path);auto p=db.projectSettings();p.autoRecalculate=false;p.planName="界面回归验证";p.projectStart=QDate(2026,11,2);p.requiredFinish=QDate(2026,11,6);db.updateSettings(p);
        pf::Resource crew;crew.name="泥瓦一班";crew.type=pf::ResourceType::Crew;crew.skills={"泥瓦工"};db.addResource(crew);pf::Activity root;root.name="住宅施工";int parent=db.addTask(root);pf::Activity child;child.parentId=parent;child.name="墙面施工";child.trade="泥瓦工";child.durationMinutes=1440;int before=db.addTask(child);child.name="现场验收";child.type=pf::ActivityType::Inspection;child.durationMinutes=240;int after=db.addTask(child);db.addDependency({before,after,2});pf::SchedulingService(db).recalculate();
        Window window(path);window.show();QTest::qWait(60);auto *tree=window.findChild<TaskTree*>("taskTree");auto *chart=window.findChild<GanttWidget*>("ganttView");QVERIFY(tree);QVERIFY(chart);window.findChild<QTabWidget*>("contentTabs")->setCurrentIndex(1);QTest::qWait(30);QCOMPARE(tree->topLevelItem(0)->text(TaskTree::Duration),QStringLiteral("8 自然日"));QVERIFY(chart->horizontalScrollBar()->maximum()>0);
        QDir().mkpath(QStringLiteral(UI_RENDER_DIRECTORY));QVERIFY(window.grab().save(QStringLiteral(UI_RENDER_DIRECTORY)+"/main-window.png"));
        int expandedItems=chart->visibleRows().size();tree->topLevelItem(0)->setExpanded(false);QCOMPARE(chart->visibleRows().size(),expandedItems);chart->setCollapsed(parent,true);QCOMPARE(chart->visibleRows().size(),1);chart->setCollapsed(parent,false);QCOMPARE(chart->visibleRows().size(),expandedItems);
        chart->horizontalScrollBar()->setValue(chart->horizontalScrollBar()->maximum());QVERIFY(chart->horizontalScrollBar()->value()>0);QVERIFY(window.grab().save(QStringLiteral(UI_RENDER_DIRECTORY)+"/scrolled-window.png"));
        auto *zoom=window.findChild<QSlider*>("ganttZoom");QVERIFY(zoom);zoom->setValue(400);QCOMPARE(chart->dayWidth(),100.0);chart->setDayWidth(101.25);QCOMPARE(zoom->value(),405);
        auto *depth=window.findChild<QComboBox*>("ganttDepth");depth->setCurrentIndex(1);QCOMPARE(chart->visibleRows().size(),1);window.findChild<QAction*>("ganttExpand")->trigger();QCOMPARE(depth->currentIndex(),0);QCOMPARE(chart->visibleRows().size(),expandedItems);window.findChild<QAction*>("ganttCollapse")->trigger();QCOMPARE(depth->currentIndex(),1);QCOMPARE(chart->visibleRows().size(),1);
    }
    void resourceManagerPersistsCrewCapabilities() {
        QTemporaryDir dir;QVERIFY(dir.isValid());pf::Database db(dir.filePath("schedule.db"));
        QTimer::singleShot(0,[]{auto *manager=QApplication::activeModalWidget();QVERIFY(manager);QTimer::singleShot(0,[manager]{auto *editor=QApplication::activeModalWidget();QVERIFY(editor);editor->findChild<QLineEdit*>("resourceName")->setText("界面创建班组");auto *skills=editor->findChild<QListWidget*>("resourceSkills");QVERIFY(skills);for(int i=0;i<skills->count();++i)if(skills->item(i)->text()=="泥瓦工")skills->item(i)->setCheckState(Qt::Checked);editor->findChild<QPushButton*>("saveResource")->click();QTimer::singleShot(0,[manager]{qobject_cast<QDialog*>(manager)->accept();});});manager->findChild<QPushButton*>("新增")->click();});
        QVERIFY(manageResources(db,nullptr));auto crews=db.resources(pf::ResourceType::Crew);QCOMPARE(crews.size(),1);QCOMPARE(crews.first().name,QStringLiteral("界面创建班组"));QCOMPARE(crews.first().skills,QStringList{"泥瓦工"});
    }
    void newProjectCanAddFirstCrewAndFinishRecalculation() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        pf::Database source(dir.filePath("source.db"));
        auto settings=source.projectSettings();
        settings.autoRecalculate=false;
        source.updateSettings(settings);
        Window window(source.path());
        window.show();
        window.newProject(dir.filePath("new.planforge"));
        auto *action=window.findChild<QAction*>("manageResources");
        QVERIFY(action && action->isEnabled());
        QSignalSpy completed(&window,&Window::scheduleFinished);

        QTimer dismissWarning;
        connect(&dismissWarning,&QTimer::timeout,&window,[]{
            if(auto *warning=qobject_cast<QMessageBox*>(QApplication::activeModalWidget())){
                QTest::qFail(qPrintable(warning->text()),__FILE__,__LINE__);
                warning->reject();
            }
        });
        dismissWarning.start(20);
        QTimer::singleShot(0,&window,[]{
            auto *manager=qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(manager);
            auto *add=manager->findChild<QPushButton*>("新增");
            QVERIFY(add);
            QTimer::singleShot(0,manager,[]{
                auto *editor=qobject_cast<QDialog*>(QApplication::activeModalWidget());
                QVERIFY(editor);
                auto closeEditor=qScopeGuard([editor]{if(editor->isVisible())editor->reject();});
                auto *name=editor->findChild<QLineEdit*>("resourceName");
                auto *skills=editor->findChild<QListWidget*>("resourceSkills");
                auto *save=editor->findChild<QPushButton*>("saveResource");
                QVERIFY(name && save);
                QVERIFY(skills && skills->count()>0);
                name->setText("新工程班组");
                save->click();
                QCOMPARE(QApplication::activeModalWidget(),editor);
                auto *error=editor->findChild<QLabel*>("resourceSaveError");
                QVERIFY(error && error->isVisible());
                QVERIFY(error->text().contains("工种"));
                skills->item(0)->setCheckState(Qt::Checked);
                save->click();
            });
            add->click();
            manager->accept();
        });
        action->trigger();

        QTRY_COMPARE_WITH_TIMEOUT(completed.count(),1,5000);
        QVERIFY(completed.first().first().toBool());
        QVERIFY(action->isEnabled());
        const auto crews=window.database().resources(pf::ResourceType::Crew);
        QCOMPARE(crews.size(),1);
        QCOMPARE(crews.first().name,QStringLiteral("新工程班组"));
    }
    void calendarAndRelationshipSearchUseStoredData() {
        QTemporaryDir dir;QVERIFY(dir.isValid());pf::Database db(dir.filePath("schedule.db"));
        QTimer::singleShot(0,[]{auto *dialog=QApplication::activeModalWidget();QVERIFY(dialog);dialog->findChild<QCalendarWidget*>()->setSelectedDate(QDate(2026,11,3));dialog->findChild<QLineEdit*>("calendarNote")->setText("停工说明");dialog->findChild<QPushButton*>("设为休息 / 停用日")->click();qobject_cast<QDialog*>(dialog)->accept();});
        QVERIFY(manageCalendar(db,nullptr));QCOMPARE(db.calendarExceptions().first().date,QDate(2026,11,3));QVERIFY(!db.calendarExceptions().first().working);QCOMPARE(db.calendarExceptions().first().name,QStringLiteral("停工说明"));
        pf::Activity task;task.name="砌筑";int first=db.addTask(task);task.name="养护";int second=db.addTask(task);task.name="验收";int third=db.addTask(task);db.addDependency({first,second});db.addDependency({second,third});RelationsDialog dialog(db);auto *table=dialog.findChild<QTableWidget*>("relationsTable");auto *search=dialog.findChild<QLineEdit*>("relationsSearch");QCOMPARE(table->rowCount(),2);search->setText("砌筑");QVERIFY(!table->isRowHidden(0));QVERIFY(table->isRowHidden(1));search->clear();QVERIFY(!table->isRowHidden(1));
    }
    void crewCalendarBatchesAcrossMonthsAndRestoresProjectRules() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));pf::Resource crew;crew.name="跨月班组";crew.type=pf::ResourceType::Crew;int crewId=db.addResource(crew);CrewCalendarDialog dialog(db,crewId);dialog.show();
        auto *calendar=dialog.findChild<QCalendarWidget*>("crewCalendar");auto *multiple=dialog.findChild<QCheckBox*>("multipleDates");auto *rest=dialog.findChild<QPushButton*>("crewRest");auto *work=dialog.findChild<QPushButton*>("crewWork");auto *restore=dialog.findChild<QPushButton*>("restoreCrewCalendar");auto *entries=dialog.findChild<QTableWidget*>("crewCalendarExceptions");auto *clear=dialog.findChild<QPushButton*>("clearSelectedDates");auto *note=dialog.findChild<QLineEdit*>("calendarNote");QVERIFY(calendar);QVERIFY(multiple->isChecked());QVERIFY(!dialog.changed());clear->click();QVERIFY(!rest->isEnabled());
        auto click=[&](QDate day){calendar->setSelectedDate(day);calendar->clicked(day);};click(QDate(2026,11,3));click(QDate(2026,12,1));click(QDate(2026,12,2));click(QDate(2026,12,2));note->setText("跨月调休");rest->click();QVERIFY(dialog.changed());QCOMPARE(entries->rowCount(),2);auto dates=db.crewCalendarExceptions(crewId);QCOMPARE(dates.size(),2);QCOMPARE(dates[0].date,QDate(2026,11,3));QCOMPARE(dates[1].date,QDate(2026,12,1));QVERIFY(!dates[0].working);QCOMPARE(dates[1].name,QStringLiteral("跨月调休"));QVERIFY(!rest->isEnabled());entries->cellDoubleClicked(0,0);QCOMPARE(calendar->selectedDate(),QDate(2026,11,3));
        click(QDate(2026,11,3));click(QDate(2026,12,1));restore->click();QVERIFY(db.crewCalendarExceptions(crewId).isEmpty());QVERIFY(restore->isEnabled());clear->click();multiple->setChecked(false);QVERIFY(work->isEnabled());calendar->setSelectedDate(QDate(2026,11,7));work->click();QVERIFY(db.crewCalendarExceptions(crewId).first().working);QVERIFY(dialog.findChild<QLabel*>("selectedDayStatus")->text().contains("但项目当天不施工"));
        QDir().mkpath(QStringLiteral(UI_RENDER_DIRECTORY));QVERIFY(dialog.grab().save(QStringLiteral(UI_RENDER_DIRECTORY)+"/crew-calendar.png"));restore->click();QVERIFY(db.crewCalendarExceptions(crewId).isEmpty());multiple->setChecked(true);QVERIFY(!rest->isEnabled());
        CrewCalendarDialog reopened(db,crewId);QVERIFY(!reopened.changed());QCOMPARE(reopened.findChild<QTableWidget*>("crewCalendarExceptions")->rowCount(),0);
    }
    void crewCalendarCapacityRecalculatesPreviouslySerialWorkfaces() {
        QTemporaryDir dir;
        pf::Database db(dir.filePath("schedule.db"));
        const QDate monday(2026,11,2);
        auto settings=db.projectSettings();
        settings.projectStart=monday;
        db.updateSettings(settings);
        pf::Resource crew;
        crew.name="施工班组";
        crew.type=pf::ResourceType::Crew;
        crew.skills={"杂工"};
        const int crewId=db.addResource(crew);
        pf::Activity task;
        task.name="墙面施工";
        task.trade="杂工";
        const int parent=db.addTask(task);
        const auto workfaces=db.splitTaskByWorkfaces(parent,workfaceSplits(db,3,480));
        pf::SchedulingService service(db);
        service.recalculate();
        const auto start=pf::civil(monday,QTime(8,0));
        const auto nextDay=pf::civil(monday.addDays(1),QTime(8,0));
        QCOMPARE(db.scheduleResults()[workfaces[1]].dates->start,nextDay);

        CrewCalendarDialog dialog(db,crewId);
        auto *calendar=dialog.findChild<QCalendarWidget*>("crewCalendar");
        dialog.findChild<QCheckBox*>("multipleDates")->setChecked(false);
        calendar->setSelectedDate(monday);
        dialog.findChild<QSpinBox*>("crewDailyCapacity")->setValue(2);
        dialog.findChild<QPushButton*>("crewWork")->click();
        QVERIFY(dialog.changed());
        QCOMPARE(dialog.findChild<QTableWidget*>("crewCalendarExceptions")->item(0,3)->text(),QStringLiteral("2"));
        {
            pf::Database reopened(db.path());
            QCOMPARE(reopened.resources(pf::ResourceType::Crew).first().dailyCapacity.value(monday),2);
        }
        service.recalculate();
        const auto results=db.scheduleResults();
        QCOMPARE(results[workfaces[0]].dates->start,start);
        QCOMPARE(results[workfaces[1]].dates->start,start);
        QCOMPARE(results[workfaces[2]].dates->start,nextDay);
        for (int id:workfaces) QCOMPARE(results[id].crewId,std::optional<int>(crewId));

        dialog.findChild<QPushButton*>("restoreCrewCalendar")->click();
        QVERIFY(db.resources(pf::ResourceType::Crew).first().dailyCapacity.isEmpty());
        service.recalculate();
        QCOMPARE(db.scheduleResults()[workfaces[1]].dates->start,nextDay);
    }
    void taskTreeShowsOriginalTaskDetails() {
        QTemporaryDir dir;pf::Database db(dir.filePath("schedule.db"));auto settings=db.projectSettings();settings.autoRecalculate=false;db.updateSettings(settings);pf::Activity summary;summary.name="混合工序";int root=db.addTask(summary);pf::Activity task;task.name="打孔";task.parentId=root;task.durationMinutes=35;task.trade="水电工";task.noisy=true;task.notes="保护墙面";int work=db.addTask(task);task.name="检查点";task.trade="杂工";task.noisy=false;task.type=pf::ActivityType::Milestone;task.durationMinutes=0;task.eventStatus=pf::EventStatus::Pending;db.addTask(task);
        Window window(dir.filePath("schedule.db"));auto *tree=window.findChild<TaskTree*>("taskTree");QCOMPARE(tree->columnCount(),14);auto *parent=tree->topLevelItem(0);QCOMPARE(parent->text(1),QStringLiteral("汇总任务（2项）"));QCOMPARE(parent->text(4),QStringLiteral("混合工种"));QVERIFY(parent->font(0).bold());QCOMPARE(parent->text(TaskTree::Duration),QStringLiteral("35分钟"));QTreeWidgetItem *activity=nullptr,*event=nullptr;for(int i=0;i<parent->childCount();++i){auto *item=parent->child(i);if(item->data(0,Qt::UserRole).toInt()==work)activity=item;else event=item;}QVERIFY(activity);QVERIFY(event);QCOMPARE(activity->text(1),QStringLiteral("施工"));QCOMPARE(activity->text(3),QStringLiteral("有"));QCOMPARE(activity->text(5),QStringLiteral("待计算"));QCOMPARE(activity->text(6),QStringLiteral("35分钟"));QCOMPARE(activity->text(13),QStringLiteral("保护墙面"));QCOMPARE(event->text(1),QStringLiteral("事件·待发生"));QCOMPARE(event->text(6),QStringLiteral("0（里程碑）"));parent->setExpanded(false);window.refresh();QCOMPARE(tree->topLevelItem(0)->text(1),QStringLiteral("汇总任务（2项）"));tree->topLevelItem(0)->setExpanded(true);window.show();QTest::qWait(25);QDir().mkpath(QStringLiteral(UI_RENDER_DIRECTORY));QVERIFY(window.grab().save(QStringLiteral(UI_RENDER_DIRECTORY)+"/task-table.png"));
    }
    void taskAndGanttRowsSortWithinHierarchyWithUndatedLast() {
        QTemporaryDir dir;auto path=dir.filePath("schedule.db");pf::Database db(path);auto settings=db.projectSettings();settings.autoRecalculate=false;settings.projectStart=QDate(2026,11,2);db.updateSettings(settings);pf::Resource crew;crew.name="排序验证班组";crew.type=pf::ResourceType::Crew;crew.skills={"杂工"};db.addResource(crew);pf::Activity task;task.name="待排汇总";int parent=db.addTask(task);task.parentId=parent;task.name="先录入的晚开始施工";task.earliestStart=pf::civil(QDate(2026,11,12),QTime(8,0));int late=db.addTask(task);task.name="后录入的早开始施工";task.earliestStart=pf::civil(QDate(2026,11,3),QTime(8,0));int early=db.addTask(task);task.name="未发生事件";task.type=pf::ActivityType::Milestone;task.durationMinutes=0;task.eventStatus=pf::EventStatus::Pending;int pending=db.addTask(task);task={};task.name="有日期的独立养护";task.type=pf::ActivityType::Waiting;task.calendar=pf::CalendarType::Elapsed;task.durationMinutes=60;int independent=db.addTask(task);pf::SchedulingService(db).recalculate();
        Window window(path);
        window.findChild<QCheckBox*>("ganttShowMilestones")->setChecked(true);
        auto *tree=window.findChild<TaskTree*>("taskTree");QCOMPARE(tree->topLevelItemCount(),2);QCOMPARE(tree->topLevelItem(0)->data(0,Qt::UserRole).toInt(),independent);auto *summary=tree->topLevelItem(1);QCOMPARE(summary->data(0,Qt::UserRole).toInt(),parent);QCOMPARE(summary->child(0)->data(0,Qt::UserRole).toInt(),early);QCOMPARE(summary->child(1)->data(0,Qt::UserRole).toInt(),late);QCOMPARE(summary->child(2)->data(0,Qt::UserRole).toInt(),pending);auto rows=window.findChild<GanttWidget*>("ganttView")->visibleRows();QVector<int> ids;for(auto row:rows)ids.append(row.id);QCOMPARE(ids,(QVector<int>{independent,parent,early,late,pending}));
    }
    void equalStartRowsPutPrerequisitesBeforeDependentSummaries_data() {
        QTest::addColumn<bool>("manualOrder");
        QTest::newRow("automatic order") << false;
        QTest::newRow("saved manual order") << true;
    }
    void equalStartRowsPutPrerequisitesBeforeDependentSummaries() {
        QFETCH(bool, manualOrder);
        QTemporaryDir dir;
        pf::Database db(dir.filePath("schedule.db"));
        auto settings = db.projectSettings();
        settings.autoRecalculate = false;
        db.updateSettings(settings);

        pf::Activity task;
        task.name = "灯具安装";
        const int installation = db.addTask(task);
        task.name = "独立任务";
        const int independent = db.addTask(task);
        task.name = "灯到场";
        task.type = pf::ActivityType::Milestone;
        const int arrival = db.addTask(task);
        task = {};
        task.parentId = installation;
        task.name = "首批安装";
        const int firstBatch = db.addTask(task);
        task.name = "第二批安装";
        const int secondBatch = db.addTask(task);
        db.addDependency({arrival, firstBatch});
        db.addDependency({arrival, secondBatch});
        if (manualOrder)
            db.moveTask(installation, std::nullopt, independent, {installation, independent, arrival});

        const auto start = pf::civil(settings.projectStart, QTime(9, 0));
        QMap<int, pf::StoredScheduleResult> results;
        results[arrival].dates = pf::Span{start, start};
        results[firstBatch].dates = pf::Span{start, start.addSecs(3600)};
        results[secondBatch].dates = pf::Span{start.addSecs(3600), start.addSecs(7200)};
        results[installation].dates = pf::Span{start, start.addSecs(7200)};
        results[independent].dates = results[firstBatch].dates;
        db.saveSchedule(results, "同一时间开工");

        Window window(db.path());
        auto *tree = window.findChild<TaskTree *>("taskTree");
        auto taskId = [](QTreeWidgetItem *item) { return item->data(0, Qt::UserRole).toInt(); };
        QVector<int> topLevel;
        for (int row = 0; row < tree->topLevelItemCount(); ++row)
            topLevel.append(taskId(tree->topLevelItem(row)));
        QCOMPARE(topLevel, (QVector<int>{arrival, installation, independent}));
        QCOMPARE(taskId(tree->topLevelItem(1)->child(0)), firstBatch);

        window.findChild<QCheckBox*>("ganttShowMilestones")->setChecked(true);
        auto *chart = window.findChild<GanttWidget *>("ganttView");
        QVector<int> chartRows;
        for (const auto &row : chart->visibleRows()) chartRows.append(row.id);
        QCOMPARE(chartRows, (QVector<int>{arrival, installation, firstBatch, secondBatch, independent}));
    }
    void taskMoveUpdatesScheduledRowsImmediately_data() {
        QTest::addColumn<bool>("automatic");
        QTest::newRow("manual") << false;
        QTest::newRow("automatic") << true;
    }
    void taskMoveUpdatesScheduledRowsImmediately() {
        QFETCH(bool,automatic);
        QTemporaryDir dir;
        pf::Database db(dir.filePath("schedule.db"));
        auto settings=db.projectSettings();
        settings.autoRecalculate=automatic;
        settings.projectStart=QDate(2026,11,2);
        db.updateSettings(settings);

        pf::Activity task;
        task.name="养护";
        task.type=pf::ActivityType::Waiting;
        task.calendar=pf::CalendarType::Elapsed;
        task.durationMinutes=60;
        task.earliestStart=pf::civil(QDate(2026,11,12),QTime(8,0));
        const int late=db.addTask(task);
        task.earliestStart=pf::civil(QDate(2026,11,3),QTime(8,0));
        const int early=db.addTask(task);
        task.earliestStart=pf::civil(QDate(2026,11,6),QTime(8,0));
        const int middle=db.addTask(task);
        pf::SchedulingService(db).recalculate();

        Window window(db.path());
        QSignalSpy finished(&window,&Window::scheduleFinished);
        if(automatic) QTRY_COMPARE(finished.count(),1);
        auto *tree=window.findChild<TaskTree*>("taskTree");
        auto *chart=window.findChild<GanttWidget*>("ganttView");
        auto treeOrder=[](TaskTree *view){
            QVector<int> ids;
            for(int i=0;i<view->topLevelItemCount();++i)
                ids.append(view->topLevelItem(i)->data(0,Qt::UserRole).toInt());
            return ids;
        };
        const auto oldDates=db.scheduleResults();
        const int initialRuns=db.scheduleRuns().size();
        QCOMPARE(treeOrder(tree),(QVector<int>{early,middle,late}));
        window.show();
        tree->setCurrentItem(tree->topLevelItem(1));
        // Synthetic drag events have no source widget. Use DragDrop mode so Qt
        // accepts them and computes the real drop indicator on the viewport.
        tree->setDragDropMode(QAbstractItemView::DragDrop);
        auto dropAt=[&](const QPoint &position) {
            const auto index=tree->currentIndex();
            const std::unique_ptr<QMimeData> mime(tree->model()->mimeData({index}));
            QDragEnterEvent enter(QPointF(position),Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(tree->viewport(),&enter);
            QDragMoveEvent move(QPointF(position),Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(tree->viewport(),&move);
            QVERIFY(move.isAccepted());
            QDropEvent drop(position,Qt::MoveAction,mime.get(),Qt::LeftButton,Qt::NoModifier);
            QApplication::sendEvent(tree->viewport(),&drop);
            QVERIFY(drop.isAccepted());
        };
        const QRect firstRow=tree->visualItemRect(tree->topLevelItem(0));
        dropAt(QPoint(40,firstRow.top()));
        const QVector<int> expected{middle,early,late};
        QTRY_COMPARE(treeOrder(tree),expected);
        QVector<int> chartOrder;
        for(const auto &row:chart->visibleRows()) chartOrder.append(row.id);
        QCOMPARE(chartOrder,expected);
        QCOMPARE(tree->currentItem(),tree->topLevelItem(0));
        QCOMPARE(tree->topLevelItem(0)->text(TaskTree::Start),
                 oldDates.value(middle).dates->start.toString("yyyy-MM-dd HH:mm"));
        QTRY_COMPARE(db.scheduleRuns().size(),initialRuns+1);
        QTRY_COMPARE(finished.count(),automatic?2:1);
        QVERIFY(finished.last().first().toBool());
        QCOMPARE(treeOrder(tree),expected);

        tree->setCurrentItem(tree->topLevelItem(0));
        const QRect lastRow=tree->visualItemRect(tree->topLevelItem(2));
        dropAt(QPoint(40,lastRow.center().y()));
        QTRY_COMPARE(finished.count(),(automatic?2:1)+1);
        QVERIFY(finished.last().first().toBool());
        QCOMPARE(db.scheduleRuns().size(),initialRuns+2);
        QCOMPARE(treeOrder(tree),(QVector<int>{early,late}));
        const auto *moved=tree->topLevelItem(1)->child(0);
        QVERIFY(moved);
        QCOMPARE(moved->data(0,Qt::UserRole).toInt(),middle);
        const auto newStart=db.scheduleResults().value(middle).dates->start;
        QVERIFY(newStart>oldDates.value(middle).dates->start);
        QCOMPARE(moved->text(TaskTree::Start),newStart.toString("yyyy-MM-dd HH:mm"));
        QCOMPARE(db.projectSettings().autoRecalculate,automatic);
    }
    void operationWithoutStepsCreatesOneWorkfaceTask() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        pf::Database db(dir.filePath("schedule.db"));
        const int operation=db.addProcessTemplate({0,"自流平","泥瓦工"});
        pf::Resource workface;
        workface.name="东区";
        workface.type=pf::ResourceType::Workface;
        const int face=db.addResource(workface);
        TemplateLibraryDialog library(db);
        library.show();

        QTimer::singleShot(0,[]{
            auto *editor=QApplication::activeModalWidget();
            QVERIFY(editor);
            auto *spaces=editor->findChild<QListWidget*>("spatialResources");
            QVERIFY(spaces);
            QCOMPARE(spaces->count(),1);
            spaces->item(0)->setCheckState(Qt::Checked);
            editor->findChild<QPushButton*>("saveTask")->click();
        });
        library.findChild<QPushButton*>("instantiateTemplate")->click();
        QVERIFY(library.createdTask());
        const auto tasks=db.tasks();
        QCOMPARE(tasks.size(),1);
        QCOMPARE(tasks.first().name,QStringLiteral("自流平"));
        QCOMPARE(tasks.first().processTemplateId,std::optional<int>(operation));
        QCOMPARE(tasks.first().trade,QStringLiteral("泥瓦工"));
        QCOMPARE(tasks.first().resources.size(),1);
        QCOMPARE(tasks.first().resources.first().id,face);
    }
    void templateLibraryPreservesLegacyInstancesOnDelete() {
        QTemporaryDir dir;QVERIFY(dir.isValid());pf::Database db(dir.filePath("schedule.db"));TemplateLibraryDialog library(db);library.show();
        QTimer::singleShot(0,[]{auto *editor=QApplication::activeModalWidget();QVERIFY(editor);editor->findChild<QLineEdit*>("templateName")->setText("验收标准作业");editor->findChild<QPushButton*>("saveRecord")->click();});
        library.findChild<QPushButton*>("addTemplate")->click();QCOMPARE(db.processTemplates().size(),1);int templateId=db.processTemplates().first().id;
        pf::WorkTemplateStep step;
        step.templateId=templateId;
        step.name="材料到场";
        step.type=pf::ActivityType::Milestone;
        step.eventStatus=pf::EventStatus::Pending;
        const int eventId=db.addWorkTemplateStep(step);
        step.name="现场验收";
        step.type=pf::ActivityType::Inspection;
        step.eventStatus=pf::EventStatus::Derived;
        step.durationMinutes=30;
        const int inspectionId=db.addWorkTemplateStep(step);
        db.addWorkTemplateStepDependency(templateId,{eventId,inspectionId});
        db.createWorkTemplateInstance(templateId,"一层验收作业");
        QCOMPARE(db.tasks().size(),3);
        auto saved=pf::SchedulingService(db).recalculate();QCOMPARE(saved.result.pendingTaskIds.size(),2);
        auto tasks=db.tasks();auto event=std::find_if(tasks.begin(),tasks.end(),[](const auto &t){return t.type==pf::ActivityType::Milestone;});QVERIFY(event!=tasks.end());auto occurred=*event;occurred.eventStatus=pf::EventStatus::Occurred;occurred.eventTime=pf::civil(QDate(2026,11,2),QTime(9,0));db.updateTask(event->id,occurred);QVERIFY(pf::SchedulingService(db).recalculate().result.isComplete());
        {auto settings=db.projectSettings();settings.autoRecalculate=false;db.updateSettings(settings);Window window(dir.filePath("schedule.db"));auto *tree=window.findChild<TaskTree*>("taskTree");QCOMPARE(tree->topLevelItem(0)->text(TaskTree::Template),QStringLiteral("模板实例 · 验收标准作业"));bool found=false;for(int i=0;i<tree->topLevelItem(0)->childCount();++i){auto *item=tree->topLevelItem(0)->child(i);if(item->text(TaskTree::Name)=="材料到场"){found=true;QCOMPARE(item->text(TaskTree::Template),QStringLiteral("继承步骤 · 验收标准作业 / 材料到场"));}}QVERIFY(found);}
        QDir().mkpath(QStringLiteral(UI_RENDER_DIRECTORY));QVERIFY(library.grab().save(QStringLiteral(UI_RENDER_DIRECTORY)+"/template-library.png"));
        QTimer::singleShot(0,[]{auto *question=qobject_cast<QMessageBox*>(QApplication::activeModalWidget());QVERIFY(question);question->button(QMessageBox::Yes)->click();});library.findChild<QPushButton*>("deleteTemplate")->click();QVERIFY(db.processTemplates().isEmpty());QCOMPARE(db.tasks().size(),3);QVERIFY(db.dependencies().isEmpty());
    }
    void pathNetworkCreatesRouteAndSegmentedTransport() {
        QTemporaryDir dir;QVERIFY(dir.isValid());pf::Database db(dir.filePath("schedule.db"));pf::Resource crew;crew.name="运输班";crew.type=pf::ResourceType::Crew;crew.skills={"杂工"};db.addResource(crew);PathNetworkDialog network(db);network.show();
        auto *tabs=network.findChild<QTabWidget*>();tabs->setCurrentIndex(1);
        for(const auto &name:QStringList{"A","B","C"}){QTimer::singleShot(0,[name]{auto *editor=QApplication::activeModalWidget();QVERIFY(editor);editor->findChild<QLineEdit*>("nodeName")->setText(name);editor->findChild<QPushButton*>("saveRecord")->click();});network.findChild<QPushButton*>("addPathNode")->click();}
        QCOMPARE(db.pathNodes().size(),3);tabs->setCurrentIndex(2);
        for(int index=0;index<2;++index){QTimer::singleShot(0,[index]{auto *editor=QApplication::activeModalWidget();QVERIFY(editor);auto *from=editor->findChild<QComboBox*>("segmentFrom"),*to=editor->findChild<QComboBox*>("segmentTo");from->setCurrentIndex(from->findText(index?"B":"A"));to->setCurrentIndex(to->findText(index?"C":"B"));editor->findChild<QLineEdit*>("segmentName")->setText(index?"B-C通道":"A-B通道");editor->findChild<QSpinBox*>("segmentMinutes")->setValue(index?10:15);editor->findChild<QPushButton*>("saveRecord")->click();});network.findChild<QPushButton*>("addPathSegment")->click();}
        QCOMPARE(db.pathSegments().size(),2);tabs->setCurrentIndex(3);QTimer::singleShot(0,[]{auto *editor=QApplication::activeModalWidget();QVERIFY(editor);editor->findChild<QLineEdit*>("routeName")->setText("材料运输路线");editor->findChild<QPushButton*>("saveRecord")->click();});network.findChild<QPushButton*>("addRoute")->click();QCOMPARE(db.routeTemplates().size(),1);int route=db.routeTemplates().first().id;
        for(int index=0;index<2;++index){QTimer::singleShot(0,[index]{auto *editor=QApplication::activeModalWidget();QVERIFY(editor);editor->findChild<QComboBox*>("routeStepSegment")->setCurrentIndex(index);editor->findChild<QPushButton*>("saveRecord")->click();});network.findChild<QPushButton*>("addRouteStep")->click();}
        QCOMPARE(db.routeTemplateSteps(route).size(),2);QTimer::singleShot(0,[]{auto *input=qobject_cast<QInputDialog*>(QApplication::activeModalWidget());QVERIFY(input);input->setTextValue("瓷砖运输");input->accept();});network.findChild<QPushButton*>("createTransport")->click();QVERIFY(network.createdTask());QVERIFY(network.changed());auto children=db.directChildren(*network.createdTask());QCOMPARE(children.size(),2);QCOMPARE(children[0].durationMinutes,15);QCOMPARE(children[1].durationMinutes,10);QCOMPARE(db.dependencies().size(),1);
        auto saved=pf::SchedulingService(db).recalculate();QVERIFY(saved.result.isComplete());QCOMPARE(saved.result.dates[children[0].id].finish,saved.result.dates[children[1].id].start);QCOMPARE(saved.result.crewAssignments.size(),2);
        QDir().mkpath(QStringLiteral(UI_RENDER_DIRECTORY));QVERIFY(network.grab().save(QStringLiteral(UI_RENDER_DIRECTORY)+"/path-network.png"));
    }
    void managerPublishesOneRecalculationWhenClosed() {
        QTemporaryDir dir;QVERIFY(dir.isValid());auto path=dir.filePath("schedule.db");pf::Database db(path);int templateId=db.addProcessTemplate({0,"验收模板"});pf::WorkTemplateStep step;step.templateId=templateId;step.name="验收";step.type=pf::ActivityType::Inspection;step.durationMinutes=30;db.addWorkTemplateStep(step);
        Window window(path);window.show();QSignalSpy spy(&window,&Window::scheduleFinished);QTRY_COMPARE_WITH_TIMEOUT(spy.count(),1,10000);
        QTimer::singleShot(0,[]{auto *library=QApplication::activeModalWidget();QVERIFY(library);QTimer::singleShot(0,[library]{auto *editor=dynamic_cast<TaskDialog*>(QApplication::activeModalWidget());QVERIFY(editor);editor->findChild<QLineEdit*>("taskName")->setText("批量修改后作业");editor->findChild<QPushButton*>("saveTask")->click();QTimer::singleShot(0,[library]{qobject_cast<QDialog*>(library)->accept();});});library->findChild<QPushButton*>("instantiateTemplate")->click();});
        window.findChild<QAction*>("manageTemplates")->trigger();QTRY_COMPARE_WITH_TIMEOUT(spy.count(),2,10000);QCOMPARE(db.scheduleRuns().size(),2);QCOMPARE(db.tasks().size(),1);QVERIFY(!db.scheduleResults().isEmpty());
        QTimer::singleShot(0,[]{qobject_cast<QDialog*>(QApplication::activeModalWidget())->accept();});window.findChild<QAction*>("managePaths")->trigger();QTest::qWait(30);QCOMPARE(spy.count(),2);QCOMPARE(db.scheduleRuns().size(),2);
    }
    void crewCalendarChangesPublishOnceAfterResourceManagerCloses() {
        QTemporaryDir dir;auto path=dir.filePath("schedule.db");pf::Database db(path);auto settings=db.projectSettings();settings.projectStart=QDate(2026,11,2);db.updateSettings(settings);pf::Resource crew;crew.name="调休班组";crew.type=pf::ResourceType::Crew;crew.skills={"杂工"};int crewId=db.addResource(crew);pf::Activity task;task.name="批量日历后的施工";int taskId=db.addTask(task);Window window(path);window.show();QSignalSpy finished(&window,&Window::scheduleFinished);QTRY_COMPARE_WITH_TIMEOUT(finished.count(),1,10000);QCOMPARE(db.scheduleResults()[taskId].dates->start.date(),QDate(2026,11,2));
        QTimer::singleShot(0,[&finished]{auto *resources=QApplication::activeModalWidget();QVERIFY(resources);resources->findChild<QTableWidget*>()->selectRow(0);QTimer::singleShot(0,[resources,&finished]{auto *editor=QApplication::activeModalWidget();QVERIFY(editor);editor->findChild<QPushButton*>("clearSelectedDates")->click();auto *calendar=editor->findChild<QCalendarWidget*>();for(auto day:{QDate(2026,11,2),QDate(2026,11,3)}){calendar->setSelectedDate(day);calendar->clicked(day);}editor->findChild<QLineEdit*>("calendarNote")->setText("统一调休");editor->findChild<QPushButton*>("crewRest")->click();QCOMPARE(finished.count(),1);qobject_cast<QDialog*>(editor)->accept();QTimer::singleShot(0,[resources,&finished]{QCOMPARE(finished.count(),1);qobject_cast<QDialog*>(resources)->accept();});});resources->findChild<QPushButton*>("班组日历")->click();});
        window.findChild<QAction*>("manageResources")->trigger();QTRY_COMPARE_WITH_TIMEOUT(finished.count(),2,10000);QCOMPARE(db.crewCalendarExceptions(crewId).size(),2);QCOMPARE(db.scheduleRuns().size(),2);QCOMPARE(db.scheduleResults()[taskId].dates->start.date(),QDate(2026,11,4));
        QTimer::singleShot(0,[]{auto *resources=QApplication::activeModalWidget();resources->findChild<QTableWidget*>()->selectRow(0);QTimer::singleShot(0,[resources]{qobject_cast<QDialog*>(QApplication::activeModalWidget())->accept();QTimer::singleShot(0,[resources]{qobject_cast<QDialog*>(resources)->accept();});});resources->findChild<QPushButton*>("班组日历")->click();});window.findChild<QAction*>("manageResources")->trigger();QTest::qWait(30);QCOMPARE(finished.count(),2);QCOMPARE(db.scheduleRuns().size(),2);
    }
};
QTEST_MAIN(UiTests)
#include "ui_tests.moc"

