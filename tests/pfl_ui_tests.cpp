#include "ui/pfl_window.h"
#include "planforge/text/project_document.h"
#include "charts/gantt_widget.h"
#include <QInputDialog>
#include <QMainWindow>
#include <QTabWidget>
#include <QTreeWidget>
#include <QtTest>

class PflUiTests:public QObject {
    Q_OBJECT
private slots:
    void nativeEditing(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("现场.pfl");
        pf::text::ProjectDocument doc;
        QVERIFY(doc.create(path).isEmpty());
        QVERIFY(doc.addTask(9,"检查").isEmpty());
        QVERIFY(doc.addEquipment(5,"吊车").isEmpty());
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
        QCOMPARE(rows->topLevelItemCount(),3);
        auto trigger=[&](QString name){
            for(auto *action:window->findChildren<QAction *>())if(action->text()==name){
                action->trigger();
                return;
            }
            QFAIL("action missing");
        };
        QTimer::singleShot(0,[]{
            auto *dialog=qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->setIntValue(93);
            dialog->accept();
        });
        rows->itemDoubleClicked(rows->topLevelItem(0),2);
        trigger("保存");
        QVERIFY(doc.open(path).isEmpty());
        QCOMPARE(doc.snapshot()->model.tasks.first().durationMinutes,93);
        QVERIFY(doc.setDuration(9,75).isEmpty());
        QVERIFY(doc.save().isEmpty());
        QTRY_COMPARE(rows->topLevelItem(0)->text(2),"75");
        trigger("重新排程");
        QTRY_COMPARE(tabs->currentIndex(),1);
        auto *gantt=qobject_cast<GanttWidget *>(tabs->widget(1));
        QVERIFY(gantt);
        auto expected=pf::text::solve(*doc.snapshot());
        QVERIFY(expected.dates.contains(9));
        QCOMPARE(rows->topLevelItem(0)->text(3),pf::text::timestamp(expected.dates[9].start));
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
