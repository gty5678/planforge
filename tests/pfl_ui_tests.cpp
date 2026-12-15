#include <QDialog>
#include <QFileDialog>
#include "ui/pfl_window.h"
#include "ui/pfl_history.h"
#include "planforge/text/project_document.h"
#include "charts/gantt_widget.h"
#include "charts/network_widget.h"
#include <QCalendarWidget>
#include <QLabel>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QProcess>
#include "report_test.h"
#include <QMainWindow>
#include <QTabWidget>
#include <QTreeWidget>
#include <QTableWidget>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QtTest>

class PflUiTests:public QObject {
    Q_OBJECT
private slots:
    void initTestCase(){
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    }
    void largeProjectDebounce(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("临时副本.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"海润装修.pfl",path));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        auto original=file.readAll();
        file.close();
        std::unique_ptr<QMainWindow> window(pf::ui::createPflWindow(path));
        QVERIFY(window);
        window->resize(850,600);
        window->show();
        auto trigger=[&](QString name){
            for(auto *a:window->findChildren<QAction *>())if(a->text()==name){a->trigger();return;}
            QFAIL("missing action");
        };
        QSignalSpy started(window.get(),SIGNAL(scheduleStarted()));
        QVERIFY(started.isValid());
        QTimer::singleShot(0,[]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            dialog->findChild<QLineEdit *>("name")->setText("只在内存编辑");
            dialog->accept();
        });
        trigger("项目设置");
        QVERIFY(window->windowTitle().contains('*'));
        trigger("自动排程");
        trigger("撤销");
        trigger("重做");
        QCOMPARE(started.count(),0);
        QTRY_COMPARE_WITH_TIMEOUT(started.count(),1,4000);
        trigger("取消排程");
        QTest::qWait(400);
        QCOMPARE(started.count(),1);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(),original);
        window.reset(pf::ui::createPflWindow(path));
        QVERIFY(window);
        for(auto *a:window->findChildren<QAction *>())if(a->text()=="自动排程"){
            QVERIFY(a->isChecked());
            a->trigger();
        }
    }
    void crewBatch(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("crew.pfl");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                   "[RESOURCES]\nC1 name=\"甲\" type=crew skills=杂工\n"
                   "[RESOURCE_CAPACITY]\nC1 2026-11-02 capacity=2\n[TASKS]\nT1 name=\"试验\"\n");
        file.close();
        pf::text::ProjectDocument check;
        QVERIFY(check.open(path).isEmpty());
        auto original=check.bytes();
        std::unique_ptr<QMainWindow> window(pf::ui::createPflWindow(path));
        QVERIFY(window);
        auto trigger=[&](QString name){
            for(auto *a:window->findChildren<QAction *>())if(a->text()==name){a->trigger();return;}
            QFAIL("missing action");
        };
        QSignalSpy started(window.get(),SIGNAL(scheduleStarted()));
        QSignalSpy finished(window.get(),SIGNAL(scheduleFinished()));
        trigger("自动排程");
        QTRY_COMPARE(finished.count(),1);
        QTimer::singleShot(0,[&]{
            auto *manager=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *list=manager->findChild<QTreeWidget *>();
            list->setCurrentItem(list->topLevelItem(0));
            for(auto *button:manager->findChildren<QPushButton *>())if(button->text()=="资源日历"){
                QTimer::singleShot(0,[]{
                    auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                    QCOMPARE(form->findChild<QLineEdit *>("dailyCapacity")->text(),"2");
                    form->accept();
                });
                button->click();
                list->setCurrentItem(list->topLevelItem(0));
                QTimer::singleShot(0,[]{
                    auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                    auto *month=form->findChild<QCalendarWidget *>();
                    for(auto day:{QDate(2026,11,2),QDate(2026,12,1)}){
                        month->setSelectedDate(day);
                        for(auto *b:form->findChildren<QPushButton *>())if(b->text().startsWith("加入日期"))b->click();
                    }
                    form->findChild<QComboBox *>("calendarMode")->setCurrentIndex(1);
                    form->findChild<QLineEdit *>("calendarNote")->setText("调休");
                    form->accept();
                });
                button->click();
                QTest::qWait(360);
                QCOMPARE(started.count(),1);
            }
            manager->accept();
        });
        trigger("施工资源");
        QTRY_COMPARE(finished.count(),2);
        QCOMPARE(started.count(),2);
        trigger("保存");
        QVERIFY(check.open(path).isEmpty());
        auto snapshot=check.snapshot();
        QCOMPARE(snapshot->catalog.exceptions.size(),2);
        QCOMPARE(snapshot->model.availableResources->first().dailyCapacity.value(QDate(2026,11,2)),2);
        QCOMPARE(pf::text::solve(*snapshot).dates.value(1).start.date(),QDate(2026,11,3));
        trigger("撤销");
        trigger("保存");
        QVERIFY(check.open(path).isEmpty());
        QCOMPARE(check.bytes(),original);
    }
    void nativeBusinessForms(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("business.pfl");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[FORMAT]\n"
                   "version=1\n"
                   "[PROJECT]\n"
                   "start=2026-10-01T08:00\n"
                   "[TASKS]\n"
                   "T1 name=\"施工\" trade=\"木工\"\n"
                   "T2 name=\"检验\" crew_required=false\n"
                   "T3 name=\"验收\" crew_required=false\n"
                   "[TRADES]\n"
                   "name=\"木工\" color=\"#336699\"\n"
                   "[RESOURCES]\n"
                   "C1 type=crew name=\"班组\" skills=木工\n"
                   "[PATH_NODES]\n"
                   "1 name=\"东门\"\n"
                   "2 name=\"平台\"\n");
        file.close();
        std::unique_ptr<QMainWindow> window(pf::ui::createPflWindow(path));
        QVERIFY(window);
        auto trigger=[&](QString name){
            for(auto *a:window->findChildren<QAction *>())if(a->text()==name){a->trigger();return;}
            QFAIL("missing action");
        };
        auto manage=[&](QString title,QString operation,std::function<void(QWidget *)> fill){
            QTimer::singleShot(0,[=]{
                auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(dialog);
                auto *tree=dialog->findChild<QTreeWidget *>();
                if(tree->topLevelItemCount())tree->setCurrentItem(tree->topLevelItem(0));
                for(auto *button:dialog->findChildren<QPushButton *>())if(button->text()==operation){
                    QTimer::singleShot(0,[=]{
                        auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                        QVERIFY(form);
                        fill(form);
                        if(form->isVisible())form->accept();
                    });
                    button->click();
                    dialog->accept();
                    return;
                }
                dialog->reject();
                QFAIL("missing button");
            });
            trigger(title);
        };
        manage("工种与颜色","编辑",[](QWidget *form){
            form->findChild<QLineEdit *>("name")->setText("精装 木工");
            form->findChild<QLineEdit *>("color")->setText("#123456");
        });
        manage("通行路段","新增",[](QWidget *form){
            form->findChild<QLineEdit *>("name")->setText("东通道");
            form->findChild<QComboBox *>("from")->setCurrentIndex(1);
            form->findChild<QComboBox *>("to")->setCurrentIndex(2);
            form->findChild<QLineEdit *>("capacity")->setText("1.5");
        });
        manage("约束关系","一对多",[](QWidget *form){
            auto *choices=form->findChild<QListWidget *>();
            QCOMPARE(choices->count(),2);
            choices->item(1)->setCheckState(Qt::Checked);
        });
        manage("施工实绩","新增",[](QWidget *form){
            form->findChild<QComboBox *>("@id")->setCurrentIndex(1);
        });
        manage("施工实绩","批量新增",[](QWidget *batch){
            auto *add=batch->findChild<QPushButton *>("stageEntry");
            QVERIFY(add);
            for(int index:{2,3}){
                QTimer::singleShot(0,[index]{
                    auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                    form->findChild<QComboBox *>("@id")->setCurrentIndex(index);
                    form->accept();
                });
                add->click();
            }
            QCOMPARE(batch->findChild<QListWidget *>()->count(),2);
            batch->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
        manage("资源需求","新增",[](QWidget *form){
            form->findChild<QComboBox *>("@id")->setCurrentIndex(1);
            form->findChild<QComboBox *>("@resource")->setCurrentIndex(2);
            form->findChild<QLineEdit *>("demand")->setText("0.25");
            auto *phase=form->findChild<QComboBox *>("occupancy");
            phase->setCurrentIndex(phase->findData("start"));
            form->findChild<QLineEdit *>("phase_minutes")->setText("10");
        });
        trigger("保存");
        pf::text::ProjectDocument check;
        QVERIFY(check.open(path).isEmpty());
        auto input=check.snapshot();
        QCOMPARE(input->model.dependencies.size(),1);
        QCOMPARE(input->model.dependencies.first().successor,3);
        QCOMPARE(input->model.tasks.first().trade,"精装 木工");
        for(const auto &task:input->model.tasks)QCOMPARE(task.execution.status,pf::ExecutionStatus::NotStarted);
        QCOMPARE(input->model.tasks.first().requirements.first().demand,0.25);
        QCOMPARE(input->model.tasks.first().requirements.first().phaseMinutes,10);
        QCOMPARE(input->model.availableResources->first().skills.first(),"精装 木工");
        QCOMPARE(input->model.availableResources->last().capacity,1.5);
        QCOMPARE(input->catalog.segments.first().resourceId,2);
        QCOMPARE(input->catalog.trades.first().color,"#123456");
        trigger("撤销");
        trigger("保存");
        QVERIFY(check.open(path).isEmpty());
        QVERIFY(check.snapshot()->model.tasks.first().requirements.empty());
        trigger("撤销");
        trigger("保存");
        QVERIFY(check.open(path).isEmpty());
        auto after=check.snapshot();
        QCOMPARE(after->model.tasks.first().execution.status,pf::ExecutionStatus::NotStarted);
        QCOMPARE(after->model.tasks[1].execution.status,pf::ExecutionStatus::Unknown);
        QCOMPARE(after->model.tasks[2].execution.status,pf::ExecutionStatus::Unknown);
    }
    void nativeGallery(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        for(QString file:{"coverage.pf","海润装修.pfl","native.pfl"}){
            auto path=dir.filePath(file);
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+file,path));
            std::unique_ptr<QMainWindow> window(pf::ui::createPflWindow(path));
            QVERIFY(window);
            if(file!="native.pfl")continue;
            window->resize(1320,820);
            window->show();
            auto trigger=[&](QString name){
                for(auto *a:window->findChildren<QAction *>())if(a->text()==name){a->trigger();return;}
                QFAIL("action missing");
            };
            auto *tree=window->findChild<QTreeWidget *>("taskTree");
            auto *tabs=window->findChild<QTabWidget *>();
            auto *state=window->findChild<QLabel *>("scheduleState");
            QVERIFY(tree && tabs && state);
            trigger("重新排程");
            QTRY_VERIFY_WITH_TIMEOUT(state->text().contains("方案"),10000);
            auto folder=QString(UI_RENDER_DIRECTORY)+(qEnvironmentVariableIsSet("PF_TEST_HIDPI")?"/native-hidpi":"/native");
            QVERIFY(QDir().mkpath(folder));
            auto capture=[&](QWidget *w,QString name){
                QTest::qWait(20);
                QVERIFY(w->grab().save(folder+"/"+name+".png"));
            };
            QStringList pages{"tasks","gantt","network","network-single"};
            for(int i=0;i<pages.size();++i){
                tabs->setCurrentIndex(i);
                capture(window.get(),pages[i]);
            }
            auto *single=window->findChild<NetworkWidget *>("singleNode");
            auto *dual=window->findChild<NetworkWidget *>("doubleArrow");
            QVERIFY(single && dual);
            QCOMPARE(single->style(),NetworkWidget::Style::SingleNode);
            QCOMPARE(dual->style(),NetworkWidget::Style::DoubleArrow);
            auto width=dual->dayWidth();
            single->setDayWidth(width+40);
            QCOMPARE(dual->dayWidth(),width);
            QVERIFY(!single->links().isEmpty());
            single->exportFullImage(dir.filePath("single.png"));
            QVERIFY(!QImage(dir.filePath("single.png")).isNull());
            auto modal=[&](QString action,QString name){
                QTimer::singleShot(0,[&,name]{
                    auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                    QVERIFY(dialog);
                    capture(dialog,name);
                    dialog->reject();
                });
                trigger(action);
            };
            tree->setCurrentItem(tree->topLevelItem(0)->child(0));
            modal("编辑任务","task-editor");
            modal("项目设置","project");
            modal("项目日历","calendar");
            modal("工序库","templates");
            modal("施工资源","resources");
            modal("约束关系","relations");
            modal("通行路段","paths");
            modal("施工实绩","actuals");
            modal("约束总览","constraints");
            modal("工种与颜色","trades");
            auto *search=window->findChild<QLineEdit *>("taskSearch");
            tree->topLevelItem(0)->setExpanded(false);
            search->setText("验收");
            search->returnPressed();
            QCOMPARE(tree->currentItem()->text(0),"T3");
            QVERIFY(tree->topLevelItem(0)->isExpanded());
            search->clear();
            tabs->setCurrentWidget(single);
            QVERIFY(!window->windowTitle().contains('*'));
            tree->topLevelItem(0)->setExpanded(false);
            QTimer::singleShot(0,[]{
                auto *form=QApplication::activeModalWidget();
                QCOMPARE(form->findChild<QDateTimeEdit *>("projectStart")->time(),QTime(8,0));
                form->findChild<QLineEdit *>("name")->setText("施工 \"甲\"");
                form->findChild<QLineEdit *>("crew_max_daily_hours")->setText("none");
                form->findChild<QDateTimeEdit *>("projectStart")->setTime(QTime(8,30,25));
                form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            });
            trigger("项目设置");
            QCOMPARE(tabs->currentWidget(),single);
            QVERIFY(!tree->topLevelItem(0)->isExpanded());
            QVERIFY(!single->isEnabled());
            trigger("保存");
            pf::text::ProjectDocument doc;
            QVERIFY(doc.open(path).isEmpty());
            QCOMPARE(doc.snapshot()->name,"施工 \"甲\"");
            QVERIFY(!doc.snapshot()->options.crewMaxDailyHours);
            QCOMPARE(doc.snapshot()->model.projectStart.time(),QTime(8,30,25));
            auto before=doc.bytes();
            QTimer::singleShot(0,[]{
                auto *form=QApplication::activeModalWidget();
                auto *calendar=form->findChild<QCalendarWidget *>();
                for(int month:{10,11}){
                    calendar->setSelectedDate(QDate(2026,month,15));
                    for(auto *button:form->findChildren<QPushButton *>())
                        if(button->text().startsWith("加入日期"))button->click();
                }
                form->findChild<QComboBox *>()->setCurrentIndex(1);
                form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            });
            trigger("项目日历");
            trigger("保存");
            QVERIFY(doc.open(path).isEmpty());
            QCOMPARE(doc.snapshot()->model.calendar.exceptions.size(),3);
            trigger("撤销");
            trigger("保存");
            QVERIFY(doc.open(path).isEmpty());
            QCOMPARE(doc.bytes(),before);
            auto selectedWidth=single->dayWidth();
            window.reset(pf::ui::createPflWindow(path));
            QCOMPARE(window->findChild<NetworkWidget *>("singleNode")->dayWidth(),selectedWidth);
            QCOMPARE(window->findChild<NetworkWidget *>("doubleArrow")->dayWidth(),width);
        }
    }
    void nativeEventForm(){
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("事件.pfl");
        pf::text::ProjectDocument doc;
        QVERIFY(doc.create(path).isEmpty());
        std::unique_ptr<QMainWindow> window(pf::ui::createPflWindow(path));
        QVERIFY(window);
        window->show();
        auto action=[&](const QString &text)->QAction *{
            for(auto *item:window->findChildren<QAction *>())if(item->text()==text)return item;
            return nullptr;
        };
        auto *create=action("新增任务");
        auto *save=action("保存");
        QVERIFY(create);
        QVERIFY(save);
        QTimer::singleShot(0,[]{
            auto *form=QApplication::activeModalWidget();
            QVERIFY(form);
            form->findChild<QLineEdit *>("taskName")->setText("验收通过");
            auto *type=form->findChild<QComboBox *>("taskType");
            type->setCurrentIndex(type->findData("milestone"));
            auto *status=form->findChild<QComboBox *>("eventStatus");
            status->setCurrentIndex(status->findData("planned"));
            form->findChild<QDateTimeEdit *>("eventTime")->setDateTime(QDateTime(QDate(2026,12,16),QTime(10,30)));
            form->findChild<QPushButton *>("saveTask")->click();
        });
        create->trigger();
        save->trigger();
        QVERIFY(doc.open(path).isEmpty());
        const auto input=doc.snapshot();
        QCOMPARE(input->model.tasks.size(),1);
        const auto &event=input->model.tasks.first();
        QCOMPARE(pf::text::activityId(event),"EV1");
        QCOMPARE(event.eventStatus,pf::EventStatus::Planned);
        QCOMPARE(pf::text::timestamp(event.eventTime),"2026-12-16T10:30");
    }
    void nativeEditing(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("现场.pfl");
        pf::text::ProjectDocument doc;
        QVERIFY(doc.create(path).isEmpty());
        QVERIFY(doc.addTask(9,"检查").isEmpty());
        QVERIFY(doc.addEquipment(5,"吊车").isEmpty());
        pf::text::Record requirement;
        requirement.at.section="REQUIREMENTS";
        requirement.fields["@id"].value="T9";
        requirement.fields["@resource"].value="E5";
        requirement.fields["demand"].value="0.5";
        requirement.fields["occupancy"].value="productive";
        QVERIFY(doc.insertRecord(requirement).isEmpty());
        pf::text::Record crew;
        crew.at.section="RESOURCES";
        crew.fields["@id"].value="C6";
        crew.fields["type"].value="crew";
        crew.fields["name"]={{},"现场班组",true};
        crew.fields["skills"].value="杂工";
        QVERIFY(doc.insertRecord(crew).isEmpty());
        QVERIFY(doc.save().isEmpty());
        std::unique_ptr<QMainWindow> window(pf::ui::createPflWindow(path));
        QVERIFY(window);
        window->show();
        auto *tabs=window->findChild<QTabWidget *>();
        auto *rows=qobject_cast<QTreeWidget *>(tabs->widget(0));
        QCOMPARE(rows->topLevelItemCount(),1);
        auto trigger=[&](QString name){
            for(auto *action:window->findChildren<QAction *>())if(action->text()==name){
                action->trigger();
                return;
            }
            QFAIL("action missing");
        };
        QTimer::singleShot(0,[]{
            auto *dialog=QApplication::activeModalWidget();
            QVERIFY(dialog);
            auto *unit=dialog->findChild<QComboBox *>("durationUnit");
            unit->setCurrentIndex(unit->findData(1));
            dialog->findChild<QDoubleSpinBox *>("durationValue")->setValue(93);
            dialog->findChild<QLineEdit *>("taskName")->setText("设备检查（东侧）");
            dialog->findChild<QComboBox *>("taskTrade")->setEditText("安装工");
            dialog->findChild<QSpinBox *>("taskPriority")->setValue(82);
            dialog->findChild<QCheckBox *>("independentCrew")->setChecked(true);
            dialog->findChild<QCheckBox *>("taskNoisy")->setChecked(true);
            dialog->findChild<QPlainTextEdit *>("taskNotes")->setPlainText("通知现场班组\n准备检查记录");
            dialog->findChild<QCheckBox *>("earliestEnabled")->setChecked(true);
            dialog->findChild<QDateTimeEdit *>("earliestStart")->setDateTime(QDateTime(QDate(2026,12,15),QTime(9,15,30)));
            auto *resources=dialog->findChild<QListWidget *>("operationalResources");
            QCOMPARE(resources->item(0)->checkState(),Qt::Checked);
            dialog->findChild<QPushButton *>("saveTask")->click();
        });
        rows->itemDoubleClicked(rows->topLevelItem(0),2);
        QCOMPARE(rows->topLevelItem(0)->text(1),"设备检查（东侧）");
        trigger("撤销");
        QCOMPARE(rows->topLevelItem(0)->text(1),"检查");
        trigger("重做");
        QCOMPARE(rows->topLevelItem(0)->text(1),"设备检查（东侧）");
        auto *resourceTree=window->findChild<QTreeWidget *>("resourceTree");
        QVERIFY(resourceTree);
        auto equipment=resourceTree->findItems("E5",Qt::MatchExactly);
        QCOMPARE(equipment.size(),1);
        QTimer::singleShot(0,[]{
            auto *dialog=QApplication::activeModalWidget();
            QVERIFY(dialog);
            auto *name=dialog->findChild<QLineEdit *>("name");
            QVERIFY(name);
            name->setText("新吊车");
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
        resourceTree->itemDoubleClicked(equipment.first(),1);
        trigger("保存");
        QVERIFY(doc.open(path).isEmpty());
        QCOMPARE(doc.snapshot()->model.availableResources->first().name,"新吊车");
        const auto edited=doc.snapshot()->model.tasks.first();
        QCOMPARE(edited.durationMinutes,93);
        QCOMPARE(edited.name,"设备检查（东侧）");
        QCOMPARE(edited.trade,"安装工");
        QCOMPARE(edited.priority,82);
        QVERIFY(edited.independentCrew);
        QVERIFY(edited.noisy);
        QCOMPARE(edited.notes,"通知现场班组\n准备检查记录");
        QCOMPARE(pf::text::timestamp(edited.earliestStart),"2026-12-15T09:15:30");
        QCOMPARE(edited.requirements.size(),1);
        QCOMPARE(edited.requirements.first().demand,0.5);
        QCOMPARE(edited.requirements.first().occupancy,pf::OccupancyMode::ProductiveTime);
        QVERIFY(doc.setDuration(9,75).isEmpty());
        QVERIFY(doc.save().isEmpty());
        QTRY_COMPARE(rows->topLevelItem(0)->text(2),"75");
        trigger("重新排程");
        QTRY_VERIFY(!rows->topLevelItem(0)->text(4).isEmpty());
        QCOMPARE(tabs->currentIndex(),0);
        auto *gantt=qobject_cast<GanttWidget *>(tabs->widget(1));
        QVERIFY(gantt);
        auto expected=pf::text::solve(*doc.snapshot());
        QVERIFY(expected.dates.contains(9));
        QCOMPARE(rows->topLevelItem(0)->text(3),pf::text::timestamp(expected.dates[9].start));
        QCOMPARE(rows->topLevelItem(0)->text(4),pf::text::timestamp(expected.dates[9].finish));
        auto resultPath=dir.filePath("现场.result.json");
        QProcess cli;
        cli.start(CLI_PATH,{"solve",path,"--json","--result",resultPath});
        QVERIFY(cli.waitForFinished());
        QCOMPARE(cli.exitCode(),0);
        auto cliReport=QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
        QCOMPARE(businessResult(cliReport),businessResult(pf::text::report(*doc.snapshot(),expected)));
        QFile cache(resultPath);
        QVERIFY(cache.open(QIODevice::ReadOnly));
        auto decoded=pf::text::readResult(cache.readAll(),*doc.snapshot(),QFileInfo(path).canonicalFilePath());
        QCOMPARE(decoded.dates,expected.dates);
        auto choose=[](QString path){
            QTimer::singleShot(0,[path]{
                auto *picker=qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
                QVERIFY(picker);
                picker->selectFile(path);
                QMetaObject::invokeMethod(picker,"accept",Qt::QueuedConnection);
            });
        };
        auto exported=dir.filePath("窗口结果.json");
        choose(exported);
        trigger("保存结果");
        QFile guiResult(exported);
        QVERIFY(guiResult.open(QIODevice::ReadOnly));
        auto shown=pf::text::readResult(guiResult.readAll(),*doc.snapshot(),QFileInfo(path).canonicalFilePath());
        QCOMPARE(businessResult(cliReport),businessResult(pf::text::report(*doc.snapshot(),shown)));
        QSignalSpy published(window.get(),SIGNAL(scheduleFinished()));
        choose(resultPath);
        trigger("打开结果");
        QCOMPARE(published.count(),1);
        auto history=dir.filePath("history.json");
        pf::ui::archiveResult(history,doc.bytes(),decoded,path);
        QTimer::singleShot(0,[]{
            auto *view=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(view);
            QCOMPARE(view->findChildren<NetworkWidget *>().size(),2);
            view->reject();
        });
        pf::ui::viewArchive(window.get(),history);
        QVERIFY(cache.remove());
        QVERIFY(!doc.changedOnDisk());
        trigger("重新排程");
        trigger("取消排程");
        trigger("重新排程");
        tabs->setCurrentIndex(0);
        QTRY_COMPARE(published.count(),2);
        QTRY_VERIFY(!rows->topLevelItem(0)->text(4).isEmpty());
        QCOMPARE(tabs->currentIndex(),0);
        QCOMPARE(rows->topLevelItem(0)->text(4),pf::text::timestamp(expected.dates[9].finish));
        trigger("设为基准");
        trigger("保存");
        QVERIFY(doc.open(path).isEmpty());
        QVERIFY(doc.snapshot()->model.tasks.first().previousDates.has_value());
        QVERIFY(!doc.changedOnDisk());
        window.reset(pf::ui::createPflWindow(path));
        QVERIFY(window);
        QCOMPARE(QDir(dir.path()).entryList({"*.db","*-wal","*.planforge"},QDir::Files).size(),0);
    }
};
QTEST_MAIN(PflUiTests)
#include "pfl_ui_tests.moc"
