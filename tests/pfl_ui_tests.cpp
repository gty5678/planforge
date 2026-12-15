#include "ui/pfl_window.h"
#include "planforge/text/project_document.h"
#include "charts/gantt_widget.h"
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
            auto *table=dialog->findChild<QTableWidget *>();
            QVERIFY(table);
            for(int i=0;i<table->rowCount();++i)
                if(table->item(i,0)->text()=="name")table->item(i,1)->setText("新吊车");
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
        QVERIFY(cache.remove());
        QVERIFY(!doc.changedOnDisk());
        trigger("重新排程");
        trigger("取消排程");
        trigger("重新排程");
        tabs->setCurrentIndex(0);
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
