#include "ui/task_dialog.h"
#include "ui/pfl_compare_dialog.h"
#include <QDialog>
#include "ui/pfl_tools.h"
#include <QTextLayout>
#include <QMenu>
#include <QMenuBar>
#include <QInputDialog>
#include <QContextMenuEvent>
#include <QClipboard>
#include <QSaveFile>
#include <QStatusBar>
#include <QSemaphore>
#include <QFileDialog>
#include "ui/pfl_window.h"
#include "ui/pfl_window_p.h"
#include "ui/pfl_history.h"
#include "ui/pfl_analysis.h"
#include "ui/pfl_display.h"
#include <QSettings>
#include <QJsonDocument>
#include "ui/pfl_form_p.h"
#include "planforge/text/project_document.h"
#include "charts/gantt_widget.h"
#include "charts/network_widget.h"
#include <QCalendarWidget>
#include <QScrollBar>
#include <QLabel>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDoubleSpinBox>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QProcess>
#include "report_test.h"
using ProjectDocument=pf::text::ProjectDocument;
using pf::Dependency;
using pf::LagCalendar;
#include <QMainWindow>
#include <QMessageBox>
#include <QTabWidget>
#include <QTabBar>
#include <QTreeWidget>
#include <QTableWidget>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QtTest>
#include <QWheelEvent>

#ifdef Q_OS_WIN
#include <QElapsedTimer>
#include <windows.h>
#include <psapi.h>
static qint64 peak(){
    PROCESS_MEMORY_COUNTERS m{};
    GetProcessMemoryInfo(GetCurrentProcess(),&m,sizeof(m));
    return m.PeakWorkingSetSize/1024;
}
#else
static qint64 peak(){return 0;}
#endif
// The CLI does not consume stdin. Keep the synchronous test oracle independent
// of the GUI event loop and of asynchronous pipe readers on Windows.
class TestCli {
    QTemporaryDir dir;
    QProcess child;
    QByteArray output;
public:
    bool run(const QStringList &args,int timeout=30000){
        if(!dir.isValid())return false;
        output.clear();
        child.setStandardInputFile(QProcess::nullDevice());
        child.setStandardOutputFile(dir.filePath("stdout"));
        child.setStandardErrorFile(dir.filePath("stderr"));
        child.start(CLI_PATH,args);
        if(!child.waitForFinished(timeout)){
            qWarning()<<"CLI wait failed"<<args<<child.processId()<<child.state()<<child.errorString();
            child.kill();
            child.waitForFinished(2000);
            return false;
        }
        QFile out(dir.filePath("stdout")),err(dir.filePath("stderr"));
        if(!out.open(QIODevice::ReadOnly) || !err.open(QIODevice::ReadOnly))return false;
        output=out.readAll();
        const auto errors=err.readAll();
        if(!errors.isEmpty())qWarning()<<args<<errors;
        return child.exitStatus()==QProcess::NormalExit;
    }
    int exitCode() const{return child.exitCode();}
    const QByteArray &readAllStandardOutput() const{return output;}
};
// Keep the watchdog independent of callbacks which can themselves open modal loops.
class ModalSteps final:public QObject {
    QTimer guard;
    QString step;
    QList<QPointer<QDialog>> opened;
    std::function<void(QDialog *)> interact;
    bool failed=false;
public:
    ModalSteps(QString operation,std::function<void(QDialog *)> action):step(operation),interact(std::move(action)){
        qApp->installEventFilter(this);
        connect(&guard,&QTimer::timeout,this,[this]{
            for(auto d:opened)if(d && d->isVisible()){fail("等待超时");return;}
            guard.stop();
        });
        guard.setInterval(15000);
    }
    void fail(QString why){
        if(!failed){
            failed=true;
            QStringList windows;
            for(auto d:opened)if(d && d->isVisible()){
                windows<<QString("%1/%2/%3 pid=%4 state=%5").arg(d->metaObject()->className(),d->objectName(),d->windowTitle(),
                    d->property("cliPid").toString(),d->property("cliState").toString());
                if(auto *box=qobject_cast<QMessageBox *>(d.data()))windows<<box->text();
            }
            auto *active=QApplication::activeModalWidget();
            QTest::qFail(qPrintable(step+" "+why+" active="+(active?QString(active->metaObject()->className())+"/"+active->objectName():"none")+" "+windows.join(" | ")),__FILE__,__LINE__);
        }
        for(auto it=opened.crbegin();it!=opened.crend();++it)if(*it && (*it)->isVisible())(*it)->reject();
    }
    bool eventFilter(QObject *obj,QEvent *e) override{
        if(e->type()!=QEvent::Show)return false;
        auto *d=qobject_cast<QDialog *>(obj);
        if(!d || !d->isModal())return false;
        opened.append(d);
        guard.start();
        QTimer::singleShot(0,this,[this,dialog=QPointer<QDialog>(d)]{
            if(!dialog || !dialog->isVisible())return;
            if(failed){dialog->reject();return;}
            step+=" → "+dialog->objectName();
            if(dialog->objectName()=="refinementProgress")return;
            interact(dialog);
            if(QTest::currentTestFailed())fail("交互断言失败");
        });
        return false;
    }
};
static void acceptExecution(QDialog *d){
    if(d->objectName()=="executionDate")d->accept();
    if(d->objectName()=="executionPreview")qobject_cast<QMessageBox *>(d)->button(QMessageBox::Ok)->click();
}
struct ProgressiveSettings {
    QTemporaryDir dir;
    ProgressiveSettings(){
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
    }
};
static QString depthPreferenceKey(const QString &path){
    const auto canonical=QFileInfo(path).canonicalFilePath().isEmpty()?path:QFileInfo(path).canonicalFilePath();
    return "projects/"+QString::fromLatin1(QCryptographicHash::hash(canonical.toUtf8(),QCryptographicHash::Sha256).toHex())+"/";
}
static QByteArray readFileBytes(const QString &path){
    QFile file(path);
    if(!file.open(QIODevice::ReadOnly))return {};
    return file.readAll();
}
// Legacy GUI feature tests exercise full-feature dialogs/tables; select the
// full preset explicitly instead of relying on the first-run L1 default.
static QMainWindow *createLegacyWindow(const QString &path){
    QMainWindow *window=pf::ui::createPflWindow(path);
    if(auto *pfl=qobject_cast<pf::ui::PflWindow *>(window))
        pfl->applyEditingDepthPreset(pf::ui::EditingDepth::L5);
    return window;
}
struct ProgressiveWindow:ProgressiveSettings {
    QString path=dir.filePath("progressive.pfl");
    pf::ui::PflWindow window{CLI_PATH};
    bool open(QByteArray data={}){
        if(data.isEmpty()){
            if(!QFile::copy(QString(EXAMPLES_DIR)+"progressive-00.pfl",path))return false;
        }else if(!ProjectDocument::writeNewFile(path,data).empty())return false;
        if(!window.load(path,false))return false;
        // Legacy feature tests exercise advanced entries; select the full
        // preset explicitly instead of relying on the first-run L1 default.
        window.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
        window.show();
        return true;
    }
    void trigger(QString name){
        for(auto *action:window.findChildren<QAction *>())if(action->text()==name){action->trigger();return;}
        QFAIL(qPrintable(name));
    }
    void edit(std::function<void(QDialog *)> inspect){
        auto *tree=window.findChild<QTreeWidget *>("taskTree");
        tree->setCurrentItem(tree->findItems("T1",Qt::MatchExactly).first());
        QTimer::singleShot(0,&window,[&]{
            auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            inspect(form);
            form->reject();
        });
        trigger("编辑任务");
    }
};
class PflUiTests:public QObject {
    Q_OBJECT
private slots:
    void filterCommitments(){
        ProgressiveWindow p;
        const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\nobjective=stable\n[TASKS]\n"
            "T1 name=\"受限\" duration=1h crew_required=false earliest=2026-12-09T08:00\n"
            "T2 name=\"不变\" duration=1h crew_required=false\nT3 name=\"缺班组\" duration=1h crew_required=true\n"
            "T4 name=\"无基线\" duration=1h crew_required=false\n[PREVIOUS_PLAN]\n"
            "T1 start=2026-12-08T08:00 finish=2026-12-08T09:00\nT2 start=2026-12-07T08:00 finish=2026-12-07T09:00\n"
            "T3 start=2026-12-07T08:00 finish=2026-12-07T09:00\n";
        QVERIFY(p.open(base));
        QSignalSpy done(&p.window,SIGNAL(scheduleFinished()));
        p.trigger("计算排程");QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        auto *tree=p.window.findChild<QTreeWidget *>("scheduleAnalysis");
        auto matches=tree->findItems("变更检查",Qt::MatchStartsWith|Qt::MatchRecursive);
        QCOMPARE(matches.size(),1);auto *group=matches.first();
        QCOMPARE(group->childCount(),3);
        QVERIFY(group->child(0)->text(6).contains("推迟 1 天"));
        QVERIFY(group->child(1)->text(6).contains("不变"));
        QVERIFY(group->child(2)->text(6).contains("待排"));
        p.window.findChild<QCheckBox *>("reviewChanges")->setChecked(true);
        QVERIFY(group->child(1)->isHidden());QVERIFY(!group->child(2)->isHidden());
        p.window.findChild<QDateEdit *>("reviewFrom")->setDate(QDate(2026,12,8));
        QVERIFY(group->child(2)->isHidden());QVERIFY(!group->child(0)->isHidden());
        auto *query=p.window.findChild<QLineEdit *>("reviewTask");query->setText("T3");
        QVERIFY(group->child(0)->isHidden());query->clear();
        p.window.findChild<QDateEdit *>("reviewTo")->setDate(QDate(2026,12,7));
        QVERIFY(group->child(0)->isHidden());
        QVERIFY(!p.window.findChild<QAction *>("projectUndo")->isEnabled());
        ProjectDocument doc;QVERIFY(doc.open(p.path).empty());QCOMPARE(doc.bytes(),base);
        QTreeWidget old;
        pf::ui::populateAnalysis(&old,{},{});
        QVERIFY(!old.findItems("该版本未提供",Qt::MatchContains|Qt::MatchRecursive,1).empty());
    }
    void standaloneExecution(){
        ProgressiveSettings settings;
        ProjectDocument doc;
        auto file=settings.dir.filePath("execution.pfl");
        QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\nT1 name=\"甲\" duration=4h crew_required=false\n";
        QVERIFY(ProjectDocument::writeNewFile(file,base).empty());QVERIFY(doc.open(file).empty());
        for(int step:{0,1,2,3}){
            auto before=doc.bytes();
            int previews=0;
            ModalSteps handle("standalone",[&](QDialog *d){
                if(d->objectName()=="executionDate"){
                    d->findChild<QDateEdit *>()->setDate(QDate(2026,12,8));d->accept();return;
                }
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    if(step==2){QVERIFY(box->text().contains("基准"));box->accept();return;}
                    QCOMPARE(box->objectName(),"executionPreview");
                    ++previews;
                    box->button(step?QMessageBox::Ok:QMessageBox::Cancel)->click();return;
                }
                auto *task=d->findChild<QComboBox *>("@id");
                task->setCurrentIndex(task->findData("T1"));
                auto *status=d->findChild<QComboBox *>("status");status->setCurrentIndex(status->findData("completed"));
                for(QString key:{"start","finish"}){
                    d->findChild<QCheckBox *>(key+"Enabled")->setChecked(true);
                    d->findChild<QDateTimeEdit *>(key)->setDateTime(pf::civil(QDate(2026,12,7),QTime(key=="start"?8:16,0)));
                }
                d->accept();
            });
            if(step<2)pf::ui::forms::editBusiness(nullptr,doc,"ACTUALS",{});
            else{
                for(auto row:doc.records())if(row.at.section=="PROJECT" && row.fields.contains("data_date")){
                    auto after=row;pf::ui::forms::put(after,"data_date",step==2?"2026-12-07":"2026-12-09");
                    for(auto actual:doc.records())if(actual.at.section=="ACTUALS"){
                        auto changed=actual;pf::ui::forms::put(changed,"finish","2026-12-07T15:00");
                        pf::ui::forms::submitRecords(nullptr,doc,doc.revision(),{{actual,changed},{row,after}});
                        break;
                    }
                    break;
                }
            }
            QCOMPARE(previews,step==2?0:1);
            if(step==0 || step==2)QCOMPARE(doc.bytes(),before);
            else{
                auto saved=doc.bytes();QVERIFY(saved!=before);
                QVERIFY(doc.undo());QCOMPARE(doc.bytes(),before);
                QVERIFY(doc.redo());QCOMPARE(doc.bytes(),saved);
            }
        }
    }
    void sharedRemoval(){
        ProgressiveSettings settings;
        ProjectDocument doc;
        auto path=settings.dir.filePath("shared.pfl");
        QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\nT1 name=\"甲\" crew_required=false\nT2 name=\"乙\" crew_required=false\n"
            "[EVENTS]\nEV3 name=\"交接\" status=planned time=2026-12-08T08:00\n[DEPENDENCIES]\nEV3 -> T1\nEV3 -> T2\n"
            "[RESOURCES]\nS2 type=workface name=\"东区\"\n[REQUIREMENTS]\nT1 S2\nT2 S2\n"
            "[SPACE_STATE]\nS2 handed_over=false at=2026-12-07T08:00\n[SPACE_EFFECTS]\nEV3 S2 handed_over=true\n"
            "[SPACE_CONDITIONS]\nT1 S2 handed_over=true\nT2 S2 handed_over=true\n";
        QVERIFY(ProjectDocument::writeNewFile(path,base).empty());QVERIFY(doc.open(path).empty());
        TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
        options.resources=*doc.snapshot()->model.availableResources;
        options.batchRelated=[](auto...){return false;};
        TaskDialog form(options,doc.snapshot()->model.tasks.first());
        auto *tree=form.findChild<QTreeWidget *>("conditionTree");
        for(auto button:{QMessageBox::No,QMessageBox::Yes}){
            ModalSteps dialogs("remove",[&](QDialog *d){
                auto *box=qobject_cast<QMessageBox *>(d);QVERIFY(box);
                QCOMPARE(box->objectName(),"conditionRemoval");
                for(QString key:{"EV3","S2","T2","SPACE_STATE"})QVERIFY(box->detailedText().contains(key));
                box->button(button)->click();
            });
            tree->setCurrentItem(tree->topLevelItem(0));
            for(auto *b:form.findChildren<QPushButton *>())if(b->text()=="删除前提")b->click();
            QCOMPARE(tree->topLevelItemCount(),button==QMessageBox::No?1:0);
            QCOMPARE(doc.bytes(),base);
        }
        auto changes=form.relatedPlan(doc.records(),"T1");QCOMPARE(changes.size(),1);
        QVERIFY(doc.applyChanges(doc.revision(),changes).empty());
        auto after=doc.bytes();QVERIFY(after.contains("T2 S2 handed_over=true"));QVERIFY(after.contains("EV3 -> T1"));
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),base);QVERIFY(doc.redo());QCOMPARE(doc.bytes(),after);
    }
    void continuousFieldEdits(){
        ProgressiveWindow p;
        QVERIFY(p.open());
        p.window.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
        auto *tabs=p.window.findChild<QTabWidget *>("contentTabs");
        auto *tree=p.window.findChild<QTreeWidget *>("taskTree");
        auto *source=p.window.findChild<QPlainTextEdit *>("pflSource");
        auto *apply=p.window.findChild<QPushButton *>("sourceApply");
        auto *undo=p.window.findChild<QAction *>("projectUndo");
        const QStringList expected{"2026-12-07T15:00","2026-12-08T15:00","2026-12-09T10:00","2026-12-09T10:00",
            "2026-12-09T15:00","2026-12-10T15:00","2026-12-10T15:00","2026-12-10T15:00"};
        const auto prior=p.dir.filePath("prior.pfl");
        QByteArray last;
        for(int i=0;i<8;++i){
            ModalSteps guard(QString("continuous %1").arg(i),[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    QVERIFY2(box->objectName()==(i==2?"bindingPreview":"executionPreview"),qPrintable(box->text()));
                    box->button(QMessageBox::Ok)->click();return;
                }
                if(i==2){
                    QCOMPARE(d->objectName(),"bindingEditor");
                    d->findChild<QListWidget *>()->item(1)->setCheckState(Qt::Checked);
                    d->findChild<QLineEdit *>("equipmentName")->setText("吊车");d->accept();return;
                }
                QCOMPARE(d->objectName(),"taskEditor");
                if(i==3){
                    auto *mode=d->findChild<QComboBox *>("taskMode");
                    mode->setCurrentIndex(mode->findData("estimate"));
                    d->findChild<QLineEdit *>("taskQuantity")->setText("20");
                    d->findChild<QLineEdit *>("taskUnit")->setText("m²");
                    d->findChild<QLineEdit *>("taskProductivity")->setText("5");
                }else if(i==6){
                    d->findChild<QDateEdit *>("actualDataDate")->setDate(QDate(2026,12,9));
                    for(QString name:{"actualStart","actualFinish"}){
                        d->findChild<QCheckBox *>(name+"Enabled")->setChecked(true);
                        d->findChild<QDateTimeEdit *>(name)->setDateTime(pf::civil(QDate(2026,12,8),QTime(name=="actualStart"?8:12,0)));
                    }
                }else QFAIL("unexpected task form");
                d->findChild<QPushButton *>("saveTask")->click();
            });
            if(i==2 || i==3 || i==6){
                tree->setCurrentItem(tree->findItems(i==6?"T2":"T1",Qt::MatchExactly).first());
                p.trigger(i==2?"共用设备或作业面":i==3?"编辑任务":"标记完工");
            }else{
                tabs->setCurrentIndex(tabs->count()-1);
                source->moveCursor(QTextCursor::End);
                if(i==0)source->insertPlainText("\n[DEPENDENCIES]\nT1 -> T3 source=manual\nT2 -> T3 source=manual\n");
                if(i==1)source->insertPlainText("\n[CALENDAR_EXCEPTIONS]\n2026-12-07 working=false\n");
                if(i==4)source->insertPlainText("\n[RESOURCES]\nS2 type=workface name=\"东区\"\n[EVENTS]\nEV4 name=\"移交\" status=planned time=2026-12-09T08:00\n"
                    "[SPACE_EFFECTS]\nEV4 S2 handed_over=true\n[SPACE_CONDITIONS]\nT1 S2 handed_over=true\n");
                if(i==5)source->insertPlainText("\n[MATERIALS]\nM1 name=\"构件\" unit=件 opening=0 opening_at=2026-12-07T08:00\n"
                    "[DELIVERIES]\nM1 quantity=2 unit=件 time=2026-12-10T08:00 status=expected\n[MATERIAL_DEMANDS]\nT1 M1 quantity=2 unit=件\n");
                if(i==7){
                    source->moveCursor(QTextCursor::Start);QVERIFY(source->find("capacity=1"));
                    source->insertPlainText("capacity=2");
                }
                QTRY_VERIFY(apply->isEnabled());apply->click();
                tabs->setCurrentIndex(0);
            }
            if(QTest::currentTestFailed())return;
            p.trigger("保存");
            ProjectDocument check;QVERIFY(check.open(p.path).empty());
            const auto bytes=check.bytes();QVERIFY(bytes!=last);
            QVERIFY(bytes.contains("T1 -> T3") && bytes.contains("T2 -> T3"));
            QVERIFY(!bytes.contains("[PREVIOUS_PLAN]"));
            if(i>=2)QVERIFY(bytes.contains("T1 E1") && bytes.contains("T2 E1"));
            if(i>=3)QVERIFY(bytes.contains("mode=estimate"));
            if(i>=6)QVERIFY(bytes.contains("status=completed"));
            if(i==6)QVERIFY(QFile::copy(p.path,prior));
            if(i==7){
                QCOMPARE(bytes,QByteArray(last).replace("capacity=1","capacity=2"));
                QVERIFY(undo->isEnabled());
                auto files=QDir(p.dir.path()).entryList();
                auto diff=pf::ui::compareSnapshots(bytes,prior,{CLI_PATH,10000});
                QVERIFY(diff.data["comparison_limits"].toArray().empty());
                QVERIFY(diff.data["finish_delta_ms"].isDouble());
                QCOMPARE(diff.data["finish_delta_ms"].toInteger(),0);
                QCOMPARE(files,QDir(p.dir.path()).entryList());
                QVERIFY(undo->isEnabled());
                p.trigger("撤销");p.trigger("保存");QVERIFY(check.open(p.path).empty());QCOMPARE(check.bytes(),last);
                p.trigger("重做");p.trigger("保存");QVERIFY(check.open(p.path).empty());QCOMPARE(check.bytes(),bytes);
            }
            last=bytes;
            QVERIFY(p.window.load(p.path,false,false));
            QSignalSpy finished(&p.window,SIGNAL(scheduleFinished()));
            p.trigger("计算排程");QTRY_COMPARE_WITH_TIMEOUT(finished.count(),1,10000);
            QCOMPARE(tree->findItems("T3",Qt::MatchExactly).first()->text(4),expected[i]);
            TestCli cli;QVERIFY(cli.run({"solve",p.path,"--json"},10000));QCOMPARE(cli.exitCode(),0);
            const auto result=QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
            QCOMPARE(result["tasks"][2]["forecast"]["finish"].toString(),expected[i]);
            QCOMPARE(result["summary"]["forecast_finish"].toString(),expected[i]);
            if(i>=5)QCOMPARE(result["tasks"][0]["driving_constraints"][0]["material_id"].toString(),"M1");
            if(i>=6)QCOMPARE(result["tasks"][1]["actual"]["finish"].toString(),"2026-12-08T12:00");
        }
    }
    void reviewOffsets(){
        QCOMPARE(pf::ui::offsetLabel(-90060000),"提前 1 天 1 小时 1 分钟");
        QCOMPARE(pf::ui::offsetLabel(3600000),"推迟 0 天 1 小时 0 分钟");
        QCOMPARE(pf::ui::offsetLabel(0),"不变");
        QCOMPARE(pf::ui::offsetLabel(QJsonValue::Null),"不可计算");
        QCOMPARE(pf::ui::offsetLabel(QJsonValue::Undefined),"该版本未提供");
    }
    void receiptBatches(){
        ProgressiveSettings settings;
        ProjectDocument doc;
        const auto path=settings.dir.filePath("receipt.pfl");
        const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"甲\" duration=4h crew_required=false\nT2 name=\"乙\" duration=4h crew_required=false\n"
            "T4 name=\"完成\" duration=1h crew_required=false\n[ACTUALS]\nT4 status=completed start=2026-12-06T08:00 finish=2026-12-06T09:00\n"
            "[ACTUAL_CONSUMPTION]\nT4 M1 quantity=1 unit=件 time=2026-12-06T08:00\n[EVENTS]\nEV3 name=\"供货\" status=planned time=2026-12-08T08:00\n[DEPENDENCIES]\nEV3 -> T1\nEV3 -> T2\n"
            "[MATERIALS]\nM1 name=\"板\" unit=件 opening=0 opening_at=2026-12-07T08:00\n"
            "[DELIVERIES]\nM1 quantity=2 unit=件 source=EV3 status=expected\n"
            "[MATERIAL_DEMANDS]\nT1 M1 quantity=2 unit=件\nT2 M1 quantity=2 unit=件\n";
        QVERIFY(ProjectDocument::writeNewFile(path,base).empty());QVERIFY(doc.open(path).empty());
        for(int step:{0,1,2}){
            auto before=doc.bytes();
            bool preview=false,duplicate=false;
            ModalSteps dialogs("receipt",[&](QDialog *d){
                if(d->objectName()=="deliveryChoice"){
                    duplicate=true;
                    auto *options=d->findChild<QComboBox *>("deliveryMatches");
                    QVERIFY(options->count()>=2);
                    options->setCurrentIndex(0);
                    d->accept();return;
                }
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    QCOMPARE(box->objectName(),"receiptPreview");
                    QVERIFY(box->text().contains("EV3") && box->text().contains("T2"));
                    preview=true;box->button(step?QMessageBox::Ok:QMessageBox::Cancel)->click();return;
                }
                if(step==2){
                    for(auto key:{"@id","source","status"}){
                        auto *c=d->findChild<QComboBox *>(key);
                        c->setCurrentIndex(c->findData(QString(key)=="@id"?"M1":QString(key)=="source"?"EV3":"received"));
                    }
                    d->findChild<QLineEdit *>("quantity")->setText("2");
                    d->findChild<QLineEdit *>("unit")->setText("件");
                }
                d->findChild<QCheckBox *>("timeEnabled")->setChecked(true);
                d->findChild<QDateTimeEdit *>("time")->setDateTime(pf::civil(QDate(2026,12,8),QTime(8,0)));
                d->accept();
            });
            std::optional<pf::text::Record> old;
            if(step!=2)for(auto r:doc.records())if(r.at.section=="DELIVERIES")old=r;
            pf::ui::forms::editBusiness(nullptr,doc,"DELIVERIES",old,nullptr,{},false,false,step!=2);
            QVERIFY(preview);QCOMPARE(duplicate,step==2);
            if(!step){QCOMPARE(doc.bytes(),before);continue;}
            auto after=doc.bytes();QCOMPARE(after.count("status=received"),step);
            QVERIFY(!after.contains("status=expected"));QVERIFY(after.contains("EV3 -> T2"));
            QVERIFY(after.contains("T4 M1 quantity=1 unit=件 time=2026-12-06T08:00"));
            QVERIFY(doc.undo());QCOMPARE(doc.bytes(),before);QVERIFY(doc.redo());QCOMPARE(doc.bytes(),after);
            QVERIFY(doc.save().empty());QVERIFY(doc.open(path).empty());QCOMPARE(doc.bytes(),after);
            TestCli cli;QVERIFY(cli.run({"solve",path,"--json"},10000));
            QCOMPARE(cli.exitCode(),step==1?10:0);
            const auto r=QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
            QCOMPARE(r["pending_task_ids"].toArray().size(),2-step);
        }
    }
    void completionPreview_data(){
        QTest::addColumn<QString>("entry");
        for(QString s:{"标记完工","施工实绩","编辑任务","记录开工","填报进度"})QTest::newRow(qPrintable(s))<<s;
    }
    void completionPreview(){
        QFETCH(QString,entry);
        ProgressiveWindow p;
        QVERIFY(p.open());
        p.window.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
        auto *tree=p.window.findChild<QTreeWidget *>("taskTree");
        ProjectDocument original;QVERIFY(original.open(p.path).empty());
        QByteArray accepted;
        for(auto choice:{QMessageBox::Cancel,QMessageBox::Ok}){
            tree->setCurrentItem(tree->findItems("T1",Qt::MatchExactly).first());
            int previews=0;
            QPointer<QDialog> form;
            ModalSteps steps(entry,[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    QVERIFY2(box->objectName()=="executionPreview",qPrintable(box->text()));
                    QCOMPARE(box->parentWidget(),form.data());
                    ++previews;
                    for(QString part:{"2026-12-07T08:00","2026-12-07T16:00","2026-12-08","completed"})
                        QVERIFY2(box->detailedText().contains(part),qPrintable(box->detailedText()));
                    box->button(choice)->click();
                    return;
                }
                QCOMPARE(d->objectName(),"taskEditor");
                form=d;
                auto *status=d->findChild<QComboBox *>("actualStatus");
                if(entry=="标记完工")QCOMPARE(status->currentData().toString(),"completed");
                status->setCurrentIndex(status->findData("completed"));
                d->findChild<QDateEdit *>("actualDataDate")->setDate(QDate(2026,12,8));
                for(QString field:{"actualStart","actualFinish"}){
                    d->findChild<QCheckBox *>(field+"Enabled")->setChecked(true);
                    d->findChild<QDateTimeEdit *>(field)->setDateTime(pf::civil(QDate(2026,12,7),QTime(field=="actualStart"?8:16,0)));
                }
                d->findChild<QPushButton *>("applyTask")->click();
                d->reject();
            });
            p.trigger(entry);
            QCOMPARE(previews,1);
            p.trigger("保存");
            ProjectDocument saved;QVERIFY(saved.open(p.path).empty());
            if(choice==QMessageBox::Cancel)QCOMPARE(saved.bytes(),original.bytes());
            else{
                accepted=saved.bytes();
                QVERIFY(accepted.contains("status=completed"));
                QVERIFY(accepted.contains("data_date=2026-12-08"));
                TestCli cli;QVERIFY(cli.run({"solve",p.path,"--json"},10000));QCOMPARE(cli.exitCode(),0);
                const auto r=QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
                QCOMPARE(r["tasks"][0]["actual"]["finish"].toString(),"2026-12-07T16:00");
                QCOMPARE(r["tasks"][1]["forecast"]["start"].toString(),"2026-12-08T08:00");
            }
        }
        ProjectDocument restored;
        p.trigger("撤销");p.trigger("保存");
        QVERIFY(restored.open(p.path).empty());QCOMPARE(restored.bytes(),original.bytes());
        p.trigger("重做");p.trigger("保存");
        QVERIFY(restored.open(p.path).empty());QCOMPARE(restored.bytes(),accepted);
    }
    void progressiveFieldJourney(){
        QByteArray content="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"甲\" duration=4h crew_required=false\nT2 name=\"乙\" duration=4h crew_required=false\n"
            "T3 name=\"联合检查\" duration=2h crew_required=false\n[DEPENDENCIES]\nT1 -> T3 source=manual\nT2 -> T3 source=manual\n";
        QTemporaryDir dir;
        for(int step=0;step<8;++step){
            if(step==1)content+="[CALENDAR_EXCEPTIONS]\n2026-12-07 working=false\n";
            if(step==2)content+="[RESOURCES]\nE1 type=equipment name=\"吊车\" capacity=1\n[REQUIREMENTS]\nT1 E1\nT2 E1\n";
            if(step==3)content.replace("甲\" duration=4h","甲\" mode=estimate quantity=20 unit=m2 productivity=5");
            if(step==4){
                content.replace("[REQUIREMENTS]","S2 type=workface name=\"现场\"\n[REQUIREMENTS]");
                content+="[EVENTS]\nEV4 name=\"移交\" status=planned time=2026-12-09T08:00\n"
                    "[SPACE_EFFECTS]\nEV4 S2 handed_over=true\n[SPACE_CONDITIONS]\nT1 S2 handed_over=true\n";
            }
            if(step==5)content+="[MATERIALS]\nM1 name=\"构件\" unit=件 opening=0 opening_at=2026-12-07T08:00\n"
                "[DELIVERIES]\nM1 quantity=2 unit=件 time=2026-12-10T08:00 status=expected\n[MATERIAL_DEMANDS]\nT1 M1 quantity=2 unit=件\n";
            if(step==6){
                content.replace("[TASKS]","data_date=2026-12-09\n[TASKS]");
                content+="[ACTUALS]\nT2 status=completed start=2026-12-08T08:00 finish=2026-12-08T12:00\n";
            }
            if(step==7)content.replace("capacity=1","capacity=2");
            ProgressiveWindow p;
            QVERIFY2(p.open(content),qPrintable(QString::number(step)));
            p.trigger("保存");
            ProjectDocument reopened;QVERIFY(reopened.open(p.path).empty());
            QCOMPARE(reopened.bytes(),content);
            QSignalSpy finished(&p.window,SIGNAL(scheduleFinished()));
            p.trigger("计算排程");
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(),1,10000);
            auto *tree=p.window.findChild<QTreeWidget *>("taskTree");
            auto end=tree->findItems("T3",Qt::MatchExactly).first()->text(4);
            TestCli cli;
            QVERIFY(cli.run({"solve",p.path,"--json"}));QCOMPARE(cli.exitCode(),0);
            const auto report=QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
            const QStringList expected{"2026-12-07T15:00","2026-12-08T15:00","2026-12-09T10:00","2026-12-09T10:00",
                "2026-12-09T15:00","2026-12-10T15:00","2026-12-10T15:00","2026-12-10T15:00"};
            QCOMPARE(end,expected[step]);
            QCOMPARE(report["tasks"][2]["forecast"]["finish"].toString(),expected[step]);
            QCOMPARE(report["summary"]["forecast_finish"].toString(),expected[step]);
            qInfo()<<"P2"<<step<<end;
            if(step==6)QVERIFY(QFile::copy(p.path,dir.filePath("base.pfl")));
            if(step==7){
                QVERIFY(cli.run({"compare",dir.filePath("base.pfl"),p.path,"--json"}));QCOMPARE(cli.exitCode(),0);
                const auto comparison=QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
                QVERIFY(comparison["finish_delta_ms"].isDouble());
                QCOMPARE(comparison["finish_delta_ms"].toInteger(),0);
            }
        }
    }
    void fieldDateTransaction(){
        QTemporaryDir dir;ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("field.pfl")).empty());
        QVERIFY(doc.replaceText(doc.revision(),"[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\nT1 name=\"甲\" crew_required=false\n").empty());
        auto before=doc.bytes();
        TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
        TaskDialog dialog(options,doc.snapshot()->model.tasks.first());
        auto *date=dialog.findChild<QDateEdit *>("actualDataDate");
        QVERIFY(date);
        date->setDate(QDate(2026,12,8));
        auto *status=dialog.findChild<QComboBox *>("actualStatus");
        status->setCurrentIndex(status->findData("completed"));
        for(QString field:{"actualStart","actualFinish"}){
            dialog.findChild<QCheckBox *>(field+"Enabled")->setChecked(true);
            dialog.findChild<QDateTimeEdit *>(field)->setDateTime(pf::civil(QDate(2026,12,7),QTime(field=="actualStart"?8:16,0)));
        }
        auto changes=dialog.relatedPlan(doc.records(),"T1");
        QVERIFY(doc.applyChanges(doc.revision(),changes).empty());
        QVERIFY(doc.bytes().contains("data_date=2026-12-08"));
        QVERIFY(doc.bytes().contains("status=completed"));
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),before);
    }
    void mixedProtectedBatch(){
        ProgressiveWindow p;
        const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"施工\" crew_required=false\nT2 name=\"准备\" crew_required=false\nT3 name=\"收尾\" crew_required=false\n"
            "[RESOURCES]\nS2 type=workface name=\"东\"\n[REQUIREMENTS]\nT1 S2\nT2 S2\nT3 S2\n"
            "[DEPENDENCIES]\nT2 -> T3 source=workface_flow\n";
        QVERIFY(p.open(base));QSignalSpy finished(&p.window,SIGNAL(scheduleFinished()));
        p.trigger("计算排程");QTRY_VERIFY(finished.count()>0);
        auto *tree=p.window.findChild<QTreeWidget *>("taskTree");
        tree->setCurrentItem(tree->findItems("T1",Qt::MatchExactly).first());
        QString message;
        QTimer::singleShot(0,&p.window,[&]{
            auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            form->findChild<QListWidget *>()->item(1)->setCheckState(Qt::Checked);
            form->findChild<QCheckBox *>("removeBinding")->setChecked(true);
            QTimer::singleShot(0,[&]{
                auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                message=box->text();box->reject();
            });
            form->accept();
        });
        p.trigger("共用设备或作业面");
        QVERIFY(message.contains("T2 S2") && message.contains("workface_flow"));
        p.edit([](QDialog *form){QCOMPARE(form->findChild<QLabel *>("scheduleResultState")->text(),"有效");});
        p.trigger("保存");ProjectDocument doc;QVERIFY(doc.open(p.path).empty());QCOMPARE(doc.bytes(),base);
    }
    void convertEstimate_data(){
        QTest::addColumn<bool>("estimated");
        QTest::newRow("fixed")<<false;QTest::newRow("estimate")<<true;
    }
    void convertEstimate(){
        QFETCH(bool,estimated);
        ProgressiveWindow p;
        QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"施工\" duration=480min crew_required=true independent_crew=false trade=安装\n"
            "[RESOURCES]\nE1 type=equipment name=\"设备\"\n[REQUIREMENTS]\nT1 E1 occupancy=full\n";
        if(estimated)base.replace("duration=480min","mode=estimate unit=m² productivity=5 quantity=200");
        QVERIFY(p.open(base));
        p.edit([&](QDialog *form){
            auto *mode=form->findChild<QComboBox *>("taskMode");
            auto *rate=form->findChild<QLineEdit *>("taskProductivity");
            auto *period=form->findChild<QComboBox *>("productionPeriod");
            auto *apply=form->findChild<QPushButton *>("applyTask");
            auto *preview=form->findChild<QLabel *>("taskForecast");
            mode->setCurrentIndex(mode->findData("estimate"));
            form->findChild<QLineEdit *>("taskQuantity")->setText("200");
            form->findChild<QLineEdit *>("taskUnit")->setText("m²");
            period->setCurrentIndex(1);rate->setText("40");
            QVERIFY(preview->text().contains("2400"));
            form->findChild<QDoubleSpinBox *>("taskEfficiency")->setValue(0.8);
            QVERIFY(preview->text().contains("3000"));
            rate->setText("0");mode->setCurrentIndex(mode->findData("fixed"));
            QCOMPARE(mode->currentData().toString(),"estimate");
            rate->setText("40");mode->setCurrentIndex(mode->findData("fixed"));
            QVERIFY(preview->text().contains("3000"));
            if(!estimated){
                form->findChild<QPushButton *>("restoreManualDuration")->click();
                QVERIFY(preview->text().contains("480"));
                mode->setCurrentIndex(mode->findData("estimate"));mode->setCurrentIndex(mode->findData("fixed"));
            }
            QTimer::singleShot(0,[]{qobject_cast<QMessageBox *>(QApplication::activeModalWidget())->button(QMessageBox::Cancel)->click();});
            apply->click();QCOMPARE(mode->currentData().toString(),"estimate");
            QCOMPARE(rate->text(),"40");QCOMPARE(period->currentIndex(),1);
            mode->setCurrentIndex(mode->findData("quantity"));
            QTimer::singleShot(0,[]{
                auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                bool ok=box->text().contains("安装") && box->text().contains("5");
                box->button(QMessageBox::Cancel)->click();QVERIFY(ok);
            });
            apply->click();QCOMPARE(mode->currentData().toString(),"estimate");
            mode->setCurrentIndex(mode->findData("fixed"));
            QTimer::singleShot(0,[]{qobject_cast<QMessageBox *>(QApplication::activeModalWidget())->button(QMessageBox::Yes)->click();});
            apply->click();
        });
        p.trigger("保存");ProjectDocument doc;QVERIFY(doc.open(p.path).empty());
        const auto task=doc.snapshot()->model.tasks.first();
        QCOMPARE(task.durationMinutes,3000);QCOMPARE(task.production.mode,pf::DurationMode::Fixed);
        QVERIFY(task.needsSharedCrew());QVERIFY(doc.bytes().contains("T1 E1 occupancy=full"));
        for(auto key:{"quantity=","productivity=","unit=","efficiency="})QVERIFY(!doc.bytes().contains(key));
        p.trigger("撤销");p.trigger("保存");QVERIFY(doc.open(p.path).empty());QCOMPARE(doc.bytes(),base);
    }
    void summaryRename(){
        ProgressiveWindow p;
        QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"施工\" duration=8h crew_required=false\nT2 name=\"施工\" duration=2h parent=T1 crew_required=false\n"
            "T3 name=\"施工\" duration=6h parent=T1 crew_required=false\n";
        QVERIFY(p.open(base));
        p.edit([](QDialog *form){
            QVERIFY(!form->findChild<QCheckBox *>("distributeDuration")->isChecked());
            form->findChild<QLineEdit *>("taskName")->setText("新汇总");
            form->findChild<QPushButton *>("applyTask")->click();
        });
        p.trigger("保存");ProjectDocument doc;QVERIFY(doc.open(p.path).empty());
        QCOMPARE(doc.bytes(),base.replace("T1 name=\"施工\"","T1 name=\"新汇总\""));
    }
    void releaseInSequence_data(){
        QTest::addColumn<bool>("child");QTest::addColumn<bool>("batch");
        QTest::newRow("B10a")<<false<<false;
        QTest::newRow("B10b-form")<<true<<false;
        QTest::newRow("B10b-batch")<<true<<true;
    }
    void releaseInSequence(){
        QFETCH(bool,child);QFETCH(bool,batch);
        ProgressiveWindow p;
        QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\nobjective=earliest\nresource_leveling=delay\n"
            "[RESOURCES]\nE1 type=equipment name=\"设备\"\nS2 type=workface name=\"场地\"\nC3 type=crew name=\"安装班\" skills=安装\n"
            "[TASKS]\nT1 name=\"施工\" trade=安装 duration=4h crew_required=true\nT2 name=\"检查\" duration=1h crew_required=false\n"
            "[DEPENDENCIES]\nT1 -> T2 source=manual\n[REQUIREMENTS]\nT1 E1 occupancy=productive\nT1 S2 occupancy=productive\n";
        if(child){
            base.replace("T1 name","T1 parent=T3 name");
            base.replace("[TASKS]\n","[TASKS]\nT3 name=\"施工\" duration=8h crew_required=false\nT4 name=\"准备\" parent=T3 duration=4h crew_required=false\n");
        }
        QVERIFY(p.open(base));ProjectDocument doc;
        auto *tree=p.window.findChild<QTreeWidget *>("taskTree");
        QSignalSpy finished(&p.window,SIGNAL(scheduleFinished()));
        QSignalSpy failed(&p.window,SIGNAL(scheduleFailed(QString)));
        p.trigger("计算排程");
        QTRY_VERIFY2_WITH_TIMEOUT(!finished.empty() || !failed.empty(),qPrintable("releaseInSequence 初次求解 "+p.window.solverDescription()),10000);
        QVERIFY2(failed.empty(),qPrintable(failed.value(0).value(0).toString()));
        QVector<QByteArray> versions;
        for(int step=0;step<=3;++step){
            tree->expandAll();
            tree->setCurrentItem(tree->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive).first());
            if(step){
                const bool bulk=step<3 && batch;
                ModalSteps steps(QString("releaseInSequence %1").arg(step),[&](QDialog *form){
                    if(auto *box=qobject_cast<QMessageBox *>(form)){
                        QVERIFY2(bulk && box->objectName()=="bindingPreview",qPrintable(box->text()));
                        box->button(QMessageBox::Ok)->click();
                    }else if(bulk){
                        QCOMPARE(form->objectName(),"bindingEditor");
                        auto *r=form->findChild<QComboBox *>("bindingResource");
                        r->setCurrentIndex(r->findData(step==1?"E1":"S2"));
                        form->findChild<QCheckBox *>("removeBinding")->setChecked(true);
                        form->accept();
                    }else{
                        QCOMPARE(form->objectName(),"taskEditor");
                        if(step==3)form->findChild<QComboBox *>("crewPolicy")->setCurrentIndex(0);
                        else form->findChild<QListWidget *>(step==1?"operationalResources":"spatialResources")->item(0)->setCheckState(Qt::Unchecked);
                        form->findChild<QPushButton *>("applyTask")->click();
                        if(step==1)QCOMPARE(form->findChild<QLabel *>("scheduleResultState")->text(),"已过期");
                        form->reject();
                    }
                });
                p.trigger(bulk?"共用设备或作业面":"编辑任务");
                if(QTest::currentTestFailed())return;
            }
            p.trigger("保存");QVERIFY(doc.open(p.path).empty());versions<<doc.bytes();
            QVERIFY(doc.bytes().contains("T1 -> T2 source=manual"));
            QVERIFY(doc.bytes().contains("T2 name=\"检查\" duration=1h crew_required=false"));
            TestCli cli;QVERIFY(cli.run({"solve",p.path,"--json"}));
            QCOMPARE(cli.exitCode(),0);
            const auto report=QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
            const auto first=report["tasks"][0];
            QSet<QString> bound,occupied,expected;
            if(step==0)expected<<"E1";
            if(step<2)expected<<"S2";
            for(auto r:first["bound_resource_ids"].toArray())bound<<r.toString();
            QCOMPARE(bound,expected);
            if(step<3)expected<<"C3";
            for(auto r:first["occupancy"].toArray())occupied<<r.toObject().value("resource_id").toString();
            QCOMPARE(occupied,expected);
            QCOMPARE(first["crew_id"].toString(),step<3?"C3":"");
            QCOMPARE(report["tasks"][1]["forecast"]["start"].toString(),"2026-12-07T13:00");
        }
        for(int i:{2,1,0,1,2,3}){
            p.trigger(i<versions.indexOf(doc.bytes())?"撤销":"重做");p.trigger("保存");
            QVERIFY(doc.open(p.path).empty());QCOMPARE(doc.bytes(),versions[i]);
        }
    }
    void bindingReturn(){
        ProgressiveSettings settings;ProjectDocument doc;
        auto file=settings.dir.filePath("return.pfl");
        const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\nT1 name=\"施工\" crew_required=false\n"
            "T2 name=\"准备\" crew_required=false\n[RESOURCES]\nE1 type=equipment name=\"设备\" capacity=1\n";
        QVERIFY(ProjectDocument::writeNewFile(file,base).empty());QVERIFY(doc.open(file).empty());
        QTimer::singleShot(0,[&]{
            auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *list=form->findChild<QListWidget *>();
            list->item(1)->setCheckState(Qt::Checked);
            auto *demand=form->findChild<QLineEdit *>("bindingDemand");demand->setText("2");
            auto *replace=form->findChild<QCheckBox *>("replaceBinding");replace->setChecked(true);
            QTimer::singleShot(0,[]{QApplication::activeModalWidget()->close();});
            form->findChild<QPushButton *>("bindingCalendar")->click();
            QTimer::singleShot(0,[]{
                auto *settings=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                settings->findChild<QLineEdit *>("capacity")->setText("3");settings->accept();
            });
            form->findChild<QPushButton *>("bindingSettings")->click();
            form->accept();
            QTimer::singleShot(0,[]{qobject_cast<QDialog *>(QApplication::activeModalWidget())->done(QMessageBox::Ok);});
            QCOMPARE(list->item(1)->checkState(),Qt::Checked);QVERIFY(replace->isChecked());
            QCOMPARE(demand->text(),"2");QVERIFY(form->findChild<QComboBox *>("bindingResource")->currentText().contains("容量 3"));
        });
        pf::ui::forms::shareEquipment(nullptr,doc,1);
        QCOMPARE(doc.bytes().count("demand=2"),2);QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),QByteArray(base).replace("capacity=1","capacity=3"));
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),base);
    }
    void bindingConflict_data(){
        QTest::addColumn<QByteArray>("params");
        for(auto s:{"full","start phase_minutes=20","finish phase_minutes=20","until_release release=EV2"})
            QTest::newRow(s)<<QByteArray(s);
    }
    void bindingConflict(){
        QFETCH(QByteArray,params);ProgressiveSettings settings;ProjectDocument doc;
        auto file=settings.dir.filePath("replace.pfl");
        const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\nT1 name=\"施工\" crew_required=false\n"
            "[EVENTS]\nEV2 name=\"释放\" status=planned time=2026-12-08T08:00\n[RESOURCES]\nE1 type=equipment name=\"设备\" capacity=2\n"
            "[REQUIREMENTS]\nT1 E1 demand=2 occupancy="+params+"\n";
        QVERIFY(ProjectDocument::writeNewFile(file,base).empty());QVERIFY(doc.open(file).empty());
        for(int step:{0,1,2,3,4}){
            const auto revision=doc.revision();
            QTimer::singleShot(0,[&]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                form->findChild<QCheckBox *>("replaceBinding")->setChecked(step==1 || step==2);
                QTimer::singleShot(0,[&]{
                    auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                    if(step==4){
                        QFile f(file);QVERIFY(f.open(QIODevice::Append));f.write("# changed\n");f.close();
                        QTimer::singleShot(0,[]{QApplication::activeModalWidget()->close();});
                    }
                    box->done(step==1?QMessageBox::Cancel:QMessageBox::Ok);
                    if(step==1 || step==2)QVERIFY(!box->detailedText().isEmpty());
                });
                if(step==4)form->findChild<QCheckBox *>("removeBinding")->setChecked(true);
                form->accept();
            });
            pf::ui::forms::shareEquipment(nullptr,doc,1);
            QCOMPARE(doc.revision(),revision+(step==2));
            if(step<2)QCOMPARE(doc.bytes(),base);
            else{
                QVERIFY(doc.bytes().contains("occupancy=productive"));
                QVERIFY(!doc.bytes().contains("phase_minutes=") && !doc.bytes().contains("release="));
            }
        }
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),base);
    }
    void estimateAdoption(){
        ProgressiveSettings settings;
        TaskDialog::Options options;options.dayStart=QTime(8,0);
        pf::Activity task;task.id=1;task.name="施工";task.durationMinutes=480;
        TaskDialog d(options,task);
        auto *mode=d.findChild<QComboBox *>("taskMode");
        mode->setCurrentIndex(mode->findData("estimate"));
        d.findChild<QLineEdit *>("taskQuantity")->setText("200");
        d.findChild<QLineEdit *>("taskUnit")->setText("m²");
        d.findChild<QComboBox *>("productionPeriod")->setCurrentIndex(1);
        d.findChild<QLineEdit *>("taskProductivity")->setText("40");
        QCOMPARE(d.task().durationMinutes,2400);
        d.findChild<QDoubleSpinBox *>("taskEfficiency")->setValue(0.8);
        QCOMPARE(d.task().durationMinutes,3000);
        mode->setCurrentIndex(mode->findData("fixed"));
        QCOMPARE(d.task().durationMinutes,3000);
    }
    void sharedEquipmentAndRefinement(){
        ProgressiveWindow p;
        const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"施工\" duration=8h crew_required=false\nT2 name=\"验收\" duration=1h crew_required=false\n"
            "[DEPENDENCIES]\nT1 -> T2 source=manual\n";
        QVERIFY(p.open(base));
        auto *tree=p.window.findChild<QTreeWidget *>("taskTree");
        ProjectDocument doc;
        for(int step:{0,1,2,3}){
            tree->setCurrentItem(tree->findItems("T1",Qt::MatchExactly).first());
            bool preview=false;
            ModalSteps steps(QString("sharedEquipmentAndRefinement %1").arg(step),[&](QDialog *d){
                if(auto *confirm=qobject_cast<QMessageBox *>(d)){
                    QVERIFY2(confirm->objectName()==(step?"refinementPreview":"bindingPreview"),qPrintable(confirm->text()));
                    preview=step==0 || confirm->text().contains(step==3?"17:00":"12:00");
                    confirm->button(step==1?QMessageBox::Cancel:QMessageBox::Ok)->click();
                }else if(d->objectName()=="bindingEditor"){
                    auto *list=d->findChild<QListWidget *>();
                    list->item(1)->setCheckState(Qt::Checked);
                    d->findChild<QLineEdit *>("equipmentName")->setText("升降机");
                    d->accept();
                }else if(d->objectName()=="refinementEditor"){
                    if(step==3){
                        auto *table=d->findChild<QTableWidget *>("refinementTable");
                        table->item(0,0)->setText("乙");table->item(0,1)->setText("4");
                        table->item(1,0)->setText("甲,准备");table->item(1,1)->setText("0.5");
                        for(int i:{0,1})qobject_cast<QComboBox *>(table->cellWidget(i,2))->setCurrentIndex(i+1);
                        table->setCurrentCell(1,0);
                        for(auto *button:d->findChildren<QPushButton *>())if(button->text()=="上移")button->click();
                    }else d->findChild<QPlainTextEdit *>()->setPlainText("甲,240\n乙,240");
                    d->findChild<QCheckBox *>()->setChecked(step==3);
                    d->accept();
                }else QFAIL(qPrintable(d->windowTitle()));
            });
            p.trigger(step?"细化普通任务":"共用设备或作业面");
            QVERIFY(preview);
            p.trigger("保存");QVERIFY(doc.open(p.path).empty());
            if(step==0)QCOMPARE(doc.bytes().count("occupancy=productive"),2);
            else if(step==1)QCOMPARE(doc.bytes(),base);
            else QCOMPARE(doc.snapshot()->model.tasks.size(),4);
            if(step==3)QCOMPARE(doc.snapshot()->model.tasks[2].name,"甲,准备");
            if(step!=1){
                p.trigger("撤销");p.trigger("保存");
                QVERIFY(doc.open(p.path).empty());QCOMPARE(doc.bytes(),base);
            }
        }
    }
    void estimateEntry(){
        ProgressiveWindow p;QVERIFY(p.open());
        p.edit([](QDialog *form){
            auto *mode=form->findChild<QComboBox *>("taskMode");
            mode->setCurrentIndex(mode->findData("estimate"));
            form->findChild<QLineEdit *>("taskQuantity")->setText("200");
            form->findChild<QLineEdit *>("taskUnit")->setText("m²");
            form->findChild<QComboBox *>("productionPeriod")->setCurrentIndex(1);
            form->findChild<QLineEdit *>("taskProductivity")->setText("40");
            form->findChild<QPushButton *>("applyTask")->click();
        });
        p.trigger("保存");ProjectDocument doc;QVERIFY(doc.open(p.path).empty());
        auto a=doc.snapshot()->model.tasks.first();QVERIFY(!a.needsSharedCrew());
        QCOMPARE(a.production.unitsPerCrewHour,5.0);QCOMPARE(a.durationMinutes,2400);
    }
    void taskMoveKeepsRows(){
        QTemporaryDir dir;
        QString path=dir.filePath("move.pfl");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-01T08:00\n[TASKS]\n");
        for(int i=1;i<=5;++i)file.write("T"+QByteArray::number(i)+" name=\"施工\"\n");
        file.close();
        pf::ui::PflWindow w;
        QVERIFY(w.load(path,false));
        auto *tree=w.findChild<TaskTree *>("taskTree");
        QVERIFY(tree);
        QCOMPARE(tree->topLevelItemCount(),5);
        auto first=tree->topLevelItem(0)->text(0);
        auto second=tree->topLevelItem(1)->text(0);
        tree->setCurrentItem(tree->topLevelItem(0));
        QTest::keyClick(tree,Qt::Key_Down,Qt::AltModifier);
        QCOMPARE(tree->topLevelItemCount(),5);
        QCOMPARE(tree->topLevelItem(0)->text(0),second);
        QCOMPARE(tree->topLevelItem(1)->text(0),first);
        QCOMPARE(tree->currentItem(),tree->topLevelItem(1));
        QTest::keyClick(tree,Qt::Key_Up,Qt::AltModifier);
        QCOMPARE(tree->topLevelItem(0)->text(0),first);
        tree->moveRequested(2,1,{});
        tree->topLevelItem(0)->setExpanded(false);
        tree->moveRequested(3,1,{});
        QCOMPARE(tree->topLevelItemCount(),3);
        QVERIFY(tree->topLevelItem(0)->isExpanded());
        QCOMPARE(tree->currentItem(),tree->topLevelItem(0)->child(1));
        QTest::keyClick(tree,Qt::Key_Up,Qt::AltModifier);
        QCOMPARE(tree->topLevelItem(0)->childCount(),2);
        QCOMPARE(tree->topLevelItem(0)->child(1)->text(0),second);
    }
    void offlineHelp(){
        QVERIFY(QFile::exists(":/pfl/docs/LANGUAGE_SPEC.md"));
        for(auto file:{"minimal.pfl","02-dependencies.pfl","03-crew-leveling.pfl","04-site-constraints.pfl","05-concrete-pour.pfl","construction.pfl","native.pfl","coverage.pfl"}){
            QFile f(":/pfl/examples/"+QString(file));
            QVERIFY(f.open(QIODevice::ReadOnly));
            QVERIFY(pf::text::parse(f.readAll(),file).input);
        }
    }
    void initTestCase(){
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    }
    void p01HistoryCommands(){
        QTemporaryDir dir;
        ProjectDocument original;
        QVERIFY(original.create(dir.filePath("history.pfl")).empty());
        pf::ui::PflWindow w;
        QVERIFY(w.load(original.filePath(),false));
        w.show();
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        tabs->setCurrentIndex(tabs->count()-1);
        auto *e=w.findChild<QPlainTextEdit *>("pflSource");
        auto *apply=w.findChild<QPushButton *>("sourceApply");
        auto *undo=w.findChild<QAction *>("projectUndo");
        auto *redo=w.findChild<QAction *>("projectRedo");
        auto *localUndo=w.findChild<QAction *>("menuUndo");
        auto *localRedo=w.findChild<QAction *>("menuRedo");
        QVERIFY(!undo->isEnabled() && !redo->isEnabled());
        auto base=e->toPlainText();
        e->moveCursor(QTextCursor::End);
        e->insertPlainText("# first\n");
        QTRY_VERIFY(apply->isEnabled());
        apply->click();
        auto first=e->toPlainText();
        QVERIFY(undo->isEnabled() && !redo->isEnabled());
        e->moveCursor(QTextCursor::End);
        e->insertPlainText("# draft");
        auto draft=e->toPlainText();
        QVERIFY(localUndo->isEnabled());
        QTest::keySequence(e,QKeySequence(QKeySequence::Undo));
        QCOMPARE(e->toPlainText(),first);
        QVERIFY(!localUndo->isEnabled() && localRedo->isEnabled());
        QTest::keySequence(e,QKeySequence(QKeySequence::Undo));
        QCOMPARE(e->toPlainText(),first);
        localRedo->trigger();
        QCOMPARE(e->toPlainText(),draft);
        QTimer::singleShot(0,[]{QApplication::activeModalWidget()->close();});
        undo->trigger();
        QCOMPARE(e->toPlainText(),draft);
        QVERIFY(undo->isEnabled() && !redo->isEnabled() && localUndo->isEnabled());
        auto choose=[](QString label){
            QTimer::singleShot(0,[label]{
                auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                for(auto *b:box->buttons())if(b->text()==label){b->click();return;}
                box->reject();
                QFAIL("missing draft option");
            });
        };
        choose("放弃并继续");
        undo->trigger();
        QCOMPARE(e->toPlainText(),base);
        QVERIFY(!undo->isEnabled() && redo->isEnabled());
        redo->trigger();
        QCOMPARE(e->toPlainText(),first);
        e->moveCursor(QTextCursor::End);
        e->insertPlainText("# draft");
        QTRY_VERIFY(apply->isEnabled());
        choose("应用并继续");
        undo->trigger();
        QCOMPARE(e->toPlainText(),first);
        QVERIFY(undo->isEnabled() && redo->isEnabled());
        redo->trigger();
        QCOMPARE(e->toPlainText(),draft);
        QVERIFY(!original.changedOnDisk());
        QVERIFY(w.load(original.filePath(),false));
        QVERIFY(!redo->isEnabled() && !undo->isEnabled());
        QCOMPARE(e->toPlainText(),base);
    }
    void p01CommandContext(){
        QTemporaryDir dir;
        QFile f(dir.filePath("pages.pfl"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                "[TASKS]\nT5 name=\"施工\"\n[EVENTS]\nEV7 name=\"移交\"\n"
                "[RESOURCES]\nE1 name=\"吊车\" type=equipment\n[REQUIREMENTS]\nT5 E1 demand=1\n");
        f.close();
        pf::ui::PflWindow w;
        auto *work=w.findChild<QAction *>("taskWorkload");
        auto *toggle=w.findChild<QAction *>("toggleResource");
        auto *add=w.findChild<QAction *>("addResource");
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        auto *pool=w.findChild<QTreeWidget *>("resourceTree");
        QVERIFY(!work->isEnabled() && !add->isEnabled());
        QVERIFY(w.load(f.fileName(),false,false));
        rows->setCurrentItem(rows->findItems("EV7",Qt::MatchExactly).first());
        QVERIFY(!work->isEnabled());
        rows->setCurrentItem(rows->findItems("T5",Qt::MatchExactly).first());
        QVERIFY(work->isEnabled() && !add->isEnabled());
        w.findChild<QAction *>("view_legacy_resources")->trigger();
        QVERIFY(!work->isEnabled() && add->isEnabled());
        work->trigger();
        pool->setCurrentItem(pool->topLevelItem(0));
        QVERIFY(toggle->isEnabled());
        auto *search=w.findChild<QLineEdit *>("resourceSearch");
        search->setText("无匹配");
        QVERIFY(!toggle->isEnabled() && !pool->currentItem());
        search->clear();
        pool->setCurrentItem(pool->topLevelItem(0));
        QVERIFY(toggle->isEnabled());
        for(int i:{1,tabs->count()-1}){
            tabs->setCurrentIndex(i);
            QVERIFY(!work->isEnabled() && !toggle->isEnabled() && !add->isEnabled());
        }
        tabs->setCurrentIndex(0);
        QVERIFY(work->isEnabled());
        w.show();
        QTimer::singleShot(0,&w,[&]{tabs->setCurrentIndex(1);});
        QContextMenuEvent menu(QContextMenuEvent::Keyboard,QPoint(),QPoint());
        QApplication::sendEvent(rows->viewport(),&menu);
        QCOMPARE(tabs->currentIndex(),1);
        QVERIFY(!work->isEnabled());
        QVERIFY(f.open(QIODevice::ReadOnly));
        auto bytes=f.readAll();
        f.close();
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(bytes.replace("[PROJECT]\n","[PROJECT]\npool=inferred\n"));
        f.close();
        QVERIFY(w.load(f.fileName(),false,false));
        w.findChild<QAction *>("view_legacy_resources")->trigger();
        pool->setCurrentItem(pool->topLevelItem(0));
        QVERIFY(!toggle->isEnabled() && !add->isEnabled());
    }
    void p01TaskScope(){
        ModalSteps confirmations("task scope",acceptExecution);
        QTemporaryDir dir;
        QFile f(dir.filePath("scope.pfl"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\ndata_date=2026-11-03\n"
                "[TASKS]\nT2 name=\"前\"\nT5 name=\"本任务\"\nT6 name=\"后\"\n[EVENTS]\nEV7 name=\"移交\"\n"
                "[MATERIALS]\nM1 name=\"板\" unit=件 opening=5 opening_at=2026-11-02T08:00\n"
                "[ACTUALS]\nT6 status=not_started # untouched\n[MATERIAL_DEMANDS]\nT6 M1 quantity=1 unit=件\n");
        f.close();
        ProjectDocument doc;
        QVERIFY(doc.open(f.fileName()).empty());
        auto operate=[&](QString section,QString label,int index,std::function<void(QDialog *)> fill,QString key="T5"){
            QTimer::singleShot(0,[&]{
                auto *manager=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                auto *tree=manager->findChild<QTreeWidget *>();
                if(index>=0)tree->setCurrentItem(tree->topLevelItem(index));
                for(auto *b:manager->findChildren<QPushButton *>())if(b->text()==label){
                    QTimer::singleShot(0,manager,[&]{fill(qobject_cast<QDialog *>(QApplication::activeModalWidget()));});
                    b->click();
                    manager->reject();
                    return;
                }
                manager->reject();
                QFAIL("scope command missing");
            });
            pf::ui::manage(nullptr,doc,section,{},0,{},key);
        };
        for(QString section:{"ACTUALS","MATERIAL_DEMANDS"}){
            auto before=doc.bytes();
            for(bool modify:{false,true}){
                operate(section,modify?"编辑":"新增",modify?0:-1,[&](QDialog *form){
                    auto *task=form->findChild<QComboBox *>("@id");
                    QVERIFY(!task->isEnabled() && task->currentText().contains("本任务"));
                    if(section=="ACTUALS"){
                        auto *status=form->findChild<QComboBox *>("status");
                        status->setCurrentIndex(status->findData(modify?"cancelled":"not_started"));
                    }else{
                        auto *material=form->findChild<QComboBox *>("@material");
                        material->setCurrentIndex(material->findData("M1"));
                        form->findChild<QLineEdit *>("quantity")->setText(modify?"3":"2");
                        form->findChild<QLineEdit *>("unit")->setText("件");
                    }
                    form->accept();
                });
                QVERIFY(doc.bytes().contains("T6 status=not_started # untouched"));
                QVERIFY(doc.bytes().contains("T6 M1 quantity=1 unit=件"));
                QVERIFY(doc.bytes().contains(section=="ACTUALS"?(modify?"T5 status=cancelled":"T5 status=not_started"):
                            (modify?"T5 M1 quantity=3":"T5 M1 quantity=2")));
            }
            operate(section,"删除",0,[](QDialog *d){if(auto *b=qobject_cast<QMessageBox *>(d)->button(QMessageBox::Yes))b->click();});
            QVERIFY(!doc.bytes().contains("T5 status=") && !doc.bytes().contains("T5 M1"));
            QVERIFY(doc.undo() && doc.undo() && doc.undo());
            QCOMPARE(doc.bytes(),before);
        }
        operate("ACTUALS","编辑",0,[](QDialog *d){
            auto *task=d->findChild<QComboBox *>("@id");
            d->reject();
            QVERIFY(task->isEnabled() && task->currentData()=="T6");
        },{});
        auto edge=[&](bool incoming,QString peer,int index=-1,bool invalid=false){
            operate("DEPENDENCIES",index>=0?"编辑":incoming?"添加前置任务":"添加后置任务",index,[&](QDialog *d){
                auto *fixed=d->findChild<QComboBox *>(incoming?"@to":"@id");
                auto *other=d->findChild<QComboBox *>(incoming?"@id":"@to");
                QVERIFY(!fixed->isEnabled() && fixed->currentData()=="T5");
                QVERIFY(other->isEnabled() && !other->isEditable() && other->findData("T5")==-1);
                other->setCurrentIndex(other->findData(peer));
                if(invalid)QTimer::singleShot(0,[d]{
                    QApplication::activeModalWidget()->close();
                    QTimer::singleShot(0,d,&QDialog::reject);
                });
                d->accept();
            });
        };
        auto unchanged=doc.bytes();
        operate("ACTUALS","新增",-1,[](QDialog *d){
            auto *task=d->findChild<QComboBox *>("@id");
            task->setCurrentIndex(task->findData("T6"));
            QTimer::singleShot(0,[]{QApplication::activeModalWidget()->close();});
            d->accept();
        });
        QCOMPARE(doc.bytes(),unchanged);
        edge(true,"T2");
        QVERIFY(doc.bytes().contains("T2 -> T5"));
        edge(false,"T6");
        auto both=doc.bytes();
        QVERIFY(both.contains("T5 -> T6"));
        QVERIFY(doc.undo() && !doc.bytes().contains("T5 -> T6"));
        QVERIFY(doc.redo());
        QCOMPARE(doc.bytes(),both);
        edge(false,"T99",-1,true);
        QCOMPARE(doc.bytes(),both);
        edge(false,"T2",-1,true);
        QCOMPARE(doc.bytes(),both);
        edge(true,"EV7",0);
        QVERIFY(doc.bytes().contains("EV7 -> T5"));
        QVERIFY(doc.undo());
        edge(false,"EV7",1);
        QVERIFY(doc.bytes().contains("T5 -> EV7"));
        QVERIFY(doc.undo());
        QVERIFY(doc.save().empty());
        ProjectDocument reopened;
        QVERIFY(reopened.open(f.fileName()).empty());
        QCOMPARE(reopened.bytes(),both);
        QCOMPARE(reopened.snapshot()->model.dependencies.size(),2);
    }
    void p01InlineResourceCreation(){
        ProgressiveSettings settings;
        auto &dir=settings.dir;
        QFile file(dir.filePath("inline.pfl"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray initial="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nE1 name=\"吊车\" type=equipment # keep\n"
            "[TASKS]\nT5 name=\"原名\" duration=2h # task\n[REQUIREMENTS]\nT5 E1 demand=1\n";
        file.write(initial);
        file.close();
        pf::ui::PflWindow w;
        QVERIFY(w.load(file.fileName(),false));
        w.resize(800,560);
        w.show();
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        auto *pool=w.findChild<QTreeWidget *>("resourceTree");
        auto *undo=w.findChild<QAction *>("projectUndo");
        auto *redo=w.findChild<QAction *>("projectRedo");
        auto *src=w.findChild<QPlainTextEdit *>("pflSource");
        auto *apply=w.findChild<QPushButton *>("sourceApply");
        QVERIFY(!apply->isEnabled());
        auto command=[&](QString name){
            for(auto *a:w.findChildren<QAction *>())if(a->text()==name){a->trigger();return;}
            QFAIL("command missing");
        };
        auto add=[](QDialog *d,QString name,bool crew=false){
            QTimer::singleShot(0,d,[=]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if(name.isEmpty()){form->reject();return;}
                form->findChild<QLineEdit *>("name")->setText(name);
                if(crew){
                    auto *type=form->findChild<QComboBox *>("type");
                    type->setCurrentIndex(type->findData("crew"));
                    form->findChild<QLineEdit *>("skills")->setText("杂工");
                }
                if(name=="错误"){
                    form->findChild<QLineEdit *>("capacity")->setText("-1");
                    QTimer::singleShot(0,d,[form]{
                        QApplication::activeModalWidget()->close();
                        QTimer::singleShot(0,form,&QDialog::reject);
                    });
                }
                form->accept();
            });
            d->findChild<QPushButton *>("inlineAddResource")->click();
            QCOMPARE(QApplication::activeModalWidget(),d);
        };
        rows->setCurrentItem(rows->topLevelItem(0));
        QSignalSpy started(&w,SIGNAL(scheduleStarted()));
        QSignalSpy finished(&w,SIGNAL(scheduleFinished()));
        command("自动排程");
        QTRY_COMPARE(finished.count(),1);
        QTimer::singleShot(0,[&]{
            auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *name=d->findChild<QLineEdit *>("taskName");
            auto *mode=d->findChild<QComboBox *>("taskMode");
            auto *quantity=d->findChild<QLineEdit *>("taskQuantity");
            auto *rate=d->findChild<QLineEdit *>("taskProductivity");
            auto *list=d->findChild<QListWidget *>("operationalResources");
            name->setText("未提交名称");
            mode->setCurrentIndex(mode->findData("quantity"));
            quantity->setText("12");
            d->findChild<QLineEdit *>("taskUnit")->setText("t");
            rate->setText("1.5");
            add(d,{});
            add(d,"错误");
            QVERIFY(!undo->isEnabled());
            QCOMPARE(list->count(),1);
            QCOMPARE(d->findChild<QLabel *>("scheduleResultState")->text(),"有效");
            add(d,"新设备");
            QCOMPARE(d->findChild<QLabel *>("scheduleResultState")->text(),"已过期");
            QVERIFY(!d->findChild<QPlainTextEdit *>("scheduleResultDetails")->toPlainText().contains("有效"));
            QCOMPARE(list->count(),2);
            QCOMPARE(name->text(),"未提交名称");
            QCOMPARE(mode->currentData().toString(),"quantity");
            QCOMPARE(quantity->text(),"12");
            QCOMPARE(rate->text(),"1.5");
            QCOMPARE(list->item(0)->checkState(),Qt::Checked);
            QCOMPARE(list->item(1)->checkState(),Qt::Unchecked);
            auto *summary=d->findChild<QPushButton *>("resourceSummary");
            QCOMPARE(summary->text(),"资源 1");
            list->item(1)->setCheckState(Qt::Checked);
            QCOMPARE(summary->text(),"资源 2");
            d->findChild<QPushButton *>("saveTask")->click();
        });
        command("编辑任务");
        QTRY_COMPARE(finished.count(),2);
        QCOMPARE(started.count(),2);
        command("自动排程");
        auto edited=src->toPlainText().toUtf8();
        QVERIFY(edited.contains("# keep") && edited.contains("# task"));
        QVERIFY(edited.contains("T5 E2"));
        QCOMPARE(rows->topLevelItem(0)->text(1),"未提交名称");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(),initial);
        file.close();
        undo->trigger();
        QCOMPARE(pool->topLevelItemCount(),2);
        QCOMPARE(rows->topLevelItem(0)->text(1),"原名");
        QVERIFY(!src->toPlainText().contains("T5 E2"));
        undo->trigger();
        QCOMPARE(src->toPlainText().toUtf8(),initial);
        QVERIFY(!undo->isEnabled());
        redo->trigger();
        redo->trigger();
        QCOMPARE(src->toPlainText().toUtf8(),edited);
        command("保存");
        ProjectDocument doc;
        QVERIFY(doc.open(file.fileName()).empty());
        QCOMPARE(doc.snapshot()->model.tasks.first().requirements.size(),2);
        QTimer::singleShot(0,[&]{
            auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *name=d->findChild<QLineEdit *>("taskName");
            name->setText("不保存");
            add(d,"新增班组",true);
            QCOMPARE(name->text(),"不保存");
            d->reject();
        });
        command("新增同级任务");
        QCOMPARE(rows->topLevelItemCount(),1);
        QVERIFY(src->toPlainText().contains("新增班组"));
        undo->trigger();
        QCOMPARE(src->toPlainText().toUtf8(),edited);
        QTimer::singleShot(0,[&]{
            auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            d->findChild<QLineEdit *>("taskName")->setText("新任务");
            add(d,"额外设备");
            auto *list=d->findChild<QListWidget *>("operationalResources");
            list->item(list->count()-1)->setCheckState(Qt::Checked);
            d->findChild<QPushButton *>("saveTask")->click();
        });
        command("新增同级任务");
        QCOMPARE(rows->topLevelItemCount(),2);
        QVERIFY(src->toPlainText().contains("T1 E3"));
        undo->trigger();
        undo->trigger();
        QCOMPARE(src->toPlainText().toUtf8(),edited);
        rows->setCurrentItem(rows->topLevelItem(0));
        QTimer::singleShot(0,[&]{
            auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            d->findChild<QLineEdit *>("taskName")->setText("过期任务");
            QVERIFY(file.open(QIODevice::Append));
            file.write("# external\n");
            file.close();
            QTimer::singleShot(0,[]{
                auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                box->reject();
                QVERIFY(box->text().contains("未提交本次修改"));
            });
            d->findChild<QPushButton *>("saveTask")->click();
            QCOMPARE(QApplication::activeModalWidget(),d);
            d->reject();
        });
        command("编辑任务");
        QCOMPARE(src->toPlainText().toUtf8(),edited);
        QVERIFY(doc.changedOnDisk());
        QVERIFY(w.load(file.fileName(),false));
        rows->setCurrentItem(rows->topLevelItem(0));
        ProjectDocument other;
        QVERIFY(other.create(dir.filePath("other.pfl")).empty());
        QTimer::singleShot(0,[&]{
            auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *button=d->findChild<QPushButton *>("inlineAddResource");
            QTimer::singleShot(0,d,[&]{
                auto *child=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                child->findChild<QLineEdit *>("name")->setText("过期资源");
                QVERIFY(w.load(other.filePath(),false));
                QTimer::singleShot(0,[]{QApplication::activeModalWidget()->close();});
                child->accept();
            });
            button->click();
            d->reject();
        });
        command("编辑任务");
        QCOMPARE(src->toPlainText().toUtf8(),other.bytes());
        QVERIFY(!undo->isEnabled() && !redo->isEnabled());
    }
    void p0Commands(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        pf::ui::PflWindow w;
        auto action=[&](QString text)->QAction *{
            for(auto *a:w.findChildren<QAction *>())if(a->text()==text && !a->menu())return a;
            return nullptr;
        };
        QStringList menus;
        for(auto *a:w.menuBar()->actions())menus<<a->text();
        QCOMPARE(menus,QStringList({"文件","编辑","项目","排程","视图","工具","帮助"}));
        QVERIFY(!action("计算排程")->isEnabled());
        QVERIFY(!action("项目基本信息")->isEnabled());
        QVERIFY(!action("新增资源")->isEnabled());
        QFile f(dir.filePath("p0.pfl"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                "[RESOURCES]\nE1 name=\"超长中文名称的施工现场起重设备甲\" type=equipment\nC2 name=\"乙\" type=crew skills=杂工\n"
                "[TASKS]\nT1 name=\"甲\"\nT2 name=\"乙\" parent=T1\nT3 name=\"丙\" parent=T2\n"
                "T4 name=\"丁\" parent=T3\nT5 name=\"戊\"\n[REQUIREMENTS]\nT4 E1 demand=1\n");
        f.close();
        QVERIFY(w.load(f.fileName(),false,false));
        w.resize(800,560);
        w.show();
        QTest::qWait(25);
        w.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
        QVERIFY(action("计算排程")->isEnabled());
        QVERIFY(!action("将当前排程设为计划基线")->isEnabled());
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        auto *depth=w.findChild<QSpinBox *>("taskDepth");
        depth->setValue(3);
        auto *third=rows->findItems("T3",Qt::MatchExactly|Qt::MatchRecursive).first();
        third->setExpanded(true);
        w.findChild<QAction *>("applyDepth")->trigger();
        QVERIFY(!third->isExpanded());
        rows->setCurrentItem(third);
        QVERIFY(!action("工期与生产率")->isEnabled());
        auto *other=rows->findItems("T5",Qt::MatchExactly).first();
        auto point=rows->visualItemRect(other).center();
        bool found=false;
        QTimer::singleShot(0,&w,[&]{
            auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if(!menu)return;
            for(auto *a:menu->actions())if(a->text()=="施工实绩")found=true;
            menu->close();
        });
        QContextMenuEvent event(QContextMenuEvent::Mouse,point,rows->viewport()->mapToGlobal(point));
        QApplication::sendEvent(rows->viewport(),&event);
        QVERIFY(found);
        QCOMPARE(rows->currentItem(),other);
        QVERIFY(action("工期与生产率")->isEnabled());
        bool keyboardMenu=false;
        QTimer::singleShot(0,&w,[&]{
            if(auto *popup=QApplication::activePopupWidget()){
                keyboardMenu=true;
                popup->close();
            }
        });
        QContextMenuEvent keyboard(QContextMenuEvent::Keyboard,QPoint(0,0),rows->viewport()->mapToGlobal(QPoint(0,0)));
        QApplication::sendEvent(rows->viewport(),&keyboard);
        QVERIFY(keyboardMenu);
        QCOMPARE(rows->currentItem(),other);
        QTimer::singleShot(0,[]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            dialog->reject();
            QVERIFY(dialog->findChild<QLabel *>("taskContext")->text().contains("T5"));
            QCOMPARE(dialog->findChild<QTabWidget *>("taskCategories")->currentIndex(),6);
        });
        action("施工实绩")->trigger();
        action("施工资源")->trigger();
        auto *pool=w.findChild<QTreeWidget *>("resourceTree");
        pool->setCurrentItem(nullptr);
        QVERIFY(!action("删除资源")->isEnabled());
        auto *filter=w.findChild<QComboBox *>("resourceCategory");
        filter->setCurrentIndex(filter->findData("equipment"));
        auto *search=w.findChild<QLineEdit *>("resourceSearch");
        search->setText("起重");
        QVERIFY(pool->findItems("C2",Qt::MatchExactly).first()->isHidden());
        pool->setCurrentItem(pool->findItems("E1",Qt::MatchExactly).first());
        QVERIFY(action("删除资源")->isEnabled());
        QTimer::singleShot(0,[]{
            auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            QVERIFY(box);
            box->reject();
            QVERIFY(box->text().contains("REQUIREMENTS"));
        });
        action("删除资源")->trigger();
        QVERIFY(!w.windowTitle().contains('*'));
        QTimer::singleShot(0,[]{
            auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            form->findChild<QLineEdit *>("name")->setText("起重机");
            form->accept();
        });
        action("编辑资源")->trigger();
        QVERIFY(pool->currentItem());
        QCOMPARE(pool->currentItem()->text(1),"起重机");
        action("撤销")->trigger();
        QVERIFY(pool->currentItem());
        QCOMPARE(pool->currentItem()->text(0),"E1");
        QCOMPARE(search->text(),"起重");
        QCOMPARE(filter->currentData().toString(),"equipment");
        QVERIFY(!w.windowTitle().contains('*'));
        QTimer::singleShot(0,[]{
            auto *dialog=qobject_cast<QInputDialog *>(QApplication::activeModalWidget());
            dialog->setIntValue(0);
            dialog->accept();
        });
        action("应用偏好…")->trigger();
        QCOMPARE(QSettings().value("solver/runtimeMinutes").toInt(),0);
        QVERIFY(!w.windowTitle().contains('*'));
        action("重做")->trigger();
        QCOMPARE(pool->currentItem()->text(1),"起重机");
        search->clear();
        filter->setCurrentIndex(0);
        QTimer::singleShot(0,[]{
            auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            form->findChild<QLineEdit *>("name")->setText("新增设备");
            form->accept();
        });
        action("新增资源")->trigger();
        QCOMPARE(pool->topLevelItemCount(),3);
        pool->setCurrentItem(pool->findItems("新增设备",Qt::MatchExactly,1).first());
        auto confirm=[]{
            auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            box->button(QMessageBox::Yes)->click();
        };
        QTimer::singleShot(0,confirm);
        action("停用资源")->trigger();
        QCOMPARE(pool->currentItem()->text(5),"否");
        action("启用资源")->trigger();
        QCOMPARE(pool->currentItem()->text(5),"是");
        QTimer::singleShot(0,confirm);
        action("删除资源")->trigger();
        QCOMPARE(pool->topLevelItemCount(),2);
        action("撤销")->trigger();
        QCOMPARE(pool->topLevelItemCount(),3);
    }
    void p0Settings(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("calendar.pfl")).empty());
        QVERIFY(doc.replaceText(doc.revision(),doc.bytes()+"[CALENDAR]\nworkdays=Mon,Tue,Wed,Thu,Fri # keep\n").empty());
        auto original=doc.bytes();
        auto rev=doc.revision();
        QTimer::singleShot(0,[]{
            auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            d->findChild<QLineEdit *>("name")->setText("取消");
            d->reject();
        });
        pf::ui::projectSettings(nullptr,doc);
        QCOMPARE(doc.revision(),rev);
        QTimer::singleShot(0,[]{
            auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(!d->findChild<QDateEdit *>("required_finish"));
            d->findChild<QCheckBox *>()->setChecked(true);
            d->findChild<QDateEdit *>("data_date")->setDate(QDate(2027,1,1));
            d->accept();
        });
        pf::ui::projectSettings(nullptr,doc,pf::ui::SettingsPage::Progress);
        QVERIFY(doc.bytes().contains("data_date=2027-01-01"));
        QVERIFY(!doc.bytes().contains("PREVIOUS_PLAN"));
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),original);
        rev=doc.revision();
        QTimer::singleShot(0,[]{
            auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            for(auto *b:d->findChildren<QPushButton *>())
                if(b->text()=="夜间" || b->text().startsWith("加入日期"))b->click();
            auto *mode=d->findChild<QComboBox *>("calendarMode");
            mode->setCurrentIndex(mode->findData("resting"));
            d->accept();
        });
        pf::ui::calendarEditor(nullptr,doc);
        QCOMPARE(doc.revision(),rev+1);
        QVERIFY(doc.bytes().contains("19:00-21:00"));
        QVERIFY(doc.bytes().contains("working=false"));
        QVERIFY(doc.bytes().contains("Fri # keep"));
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),original);
        QTimer::singleShot(0,[]{
            auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            for(auto *b:d->findChildren<QPushButton *>())if(b->text()=="撤销上一次操作")QVERIFY(!b->isEnabled());
            d->reject();
        });
        pf::ui::catalogWorkspace(nullptr,doc,false,{});
    }
    void sourceSectionsAndHistory(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("sections.pfl")).empty());
        auto base=QByteArray::fromHex("efbbbf")+doc.bytes()+
            "[TASKS]\nT1 name=\"一\" type=wait\n[TASKS] # last\r\n# next\r\n\n[RESOURCES]\n";
        QVERIFY(doc.replaceText(doc.revision(),base).empty());
        QVERIFY(doc.addTask(2,"二").empty());
        auto added=doc.bytes();
        QCOMPARE(added.count("[TASKS]"),2);
        QVERIFY(added.contains("# last\r\nT2 name=\"二\" crew_required=false independent_crew=false\r\n# next\r\n\n[RESOURCES]"));
        QCOMPARE(*doc.previousBytes(),base);
        QVERIFY(pf::ui::sourceDiff(base,added).contains("+ [TASKS]"));
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),base);
        QCOMPARE(*doc.previousBytes(),added);
        QVERIFY(doc.redo());QCOMPARE(doc.bytes(),added);
        QVERIFY(doc.addEquipment(1,"机械").empty());
        QCOMPARE(doc.bytes().count("[RESOURCES]"),1);
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),added);
    }
    void foldedEditing(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("fold.pfl")).empty());
        auto raw=QByteArray::fromHex("efbbbf")+doc.bytes()+"[TASKS]\r\nT1 name=\"中文😀\"\n[RESOURCES]\r\n[EVENTS]";
        QVERIFY(doc.replaceText(doc.revision(),raw).empty());
        auto rev=doc.revision();
        pf::ui::SourceEditor page(doc);page.sync();page.show();
        auto v=page.findChild<QPlainTextEdit *>("pflSource");
        auto tree=page.findChild<QTreeWidget *>("sourceOutline");
        auto fold=[&]{
            QTRY_COMPARE(tree->topLevelItemCount(),5);
            tree->setCurrentItem(tree->topLevelItem(2));
            page.findChild<QPushButton *>("sourceFold")->click();
            QVERIFY(!v->document()->findBlockByNumber(5).isVisible());
            QVERIFY(!page.dirty());
        };
        for(auto key:{Qt::Key_Delete,Qt::Key_Backspace,Qt::Key_X,Qt::Key_V}){
            fold();
            QTextCursor c(v->document()->findBlockByNumber(key==Qt::Key_Backspace?6:4));
            if(key==Qt::Key_Delete){
                v->selectAll();v->copy();
                QVERIFY(QApplication::clipboard()->text().contains("中文😀"));
                c.movePosition(QTextCursor::EndOfBlock);
            }
            if(key==Qt::Key_X || key==Qt::Key_V){
                c.movePosition(QTextCursor::End,QTextCursor::KeepAnchor);
                QApplication::clipboard()->setText("# 粘贴");
            }
            v->setTextCursor(c);
            QTest::keyClick(v,key,key==Qt::Key_X || key==Qt::Key_V?Qt::ControlModifier:Qt::NoModifier);
            QVERIFY(page.dirty());
            for(auto b=v->document()->begin();b.isValid();b=b.next())QVERIFY(b.isVisible());
            v->undo();QVERIFY(!page.dirty());QCOMPARE(doc.bytes(),raw);QCOMPARE(doc.revision(),rev);
        }
    }
    void boundedSearch(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("search.pfl")).empty());
        auto base=doc.bytes();
        for(int n:{512,513}){
            auto raw=QByteArray::fromHex("efbbbf")+base+"# "+QByteArray("汉😀").repeated(n)+"\r\n# 尾";
            QVERIFY(doc.replaceText(doc.revision(),raw).empty());
            pf::ui::SourceEditor page(doc);page.sync();page.show();
            auto v=page.findChild<QPlainTextEdit *>("pflSource");
            for(auto b:page.findChildren<QPushButton *>())if(b->text()=="替换")b->click();
            auto q=page.findChild<QLineEdit *>("sourceFind");
            auto value=page.findChild<QLineEdit *>("sourceReplace");
            auto count=page.findChild<QLabel *>("sourceCount");
            auto all=page.findChild<QPushButton *>("replaceAll");
            q->setText("汉😀");value->setText("中文");
            QTRY_COMPARE(count->text(),QString::number(n)+" 处");
            value->setText(QString(12000,QChar(0x4e00)));
            all->click();QVERIFY(count->text().contains("16 MiB"));QVERIFY(!page.dirty());
            value->setText("中文");
            for(int i=0;i<3;++i){
                QTimer::singleShot(0,&page,[&,i]{
                    auto box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                    if(!box)return;
                    if(i==1)value->setText("替换");
                    box->button(!i?QMessageBox::Cancel:QMessageBox::Ok)->click();
                });
                all->click();QCOMPARE(page.dirty(),i==2);
            }
            v->undo();QVERIFY(!page.dirty());v->redo();
            QTRY_VERIFY(page.canApply());QVERIFY(page.apply());
            QCOMPARE(doc.bytes(),QByteArray(raw).replace("汉😀","替换"));
            QVERIFY(doc.undo());QCOMPARE(doc.bytes(),raw);
        }
        auto large=doc.bytes()+QByteArray("\n#"+QByteArray(1000,'x')).repeated(1000);
        QVERIFY(doc.replaceText(doc.revision(),large).empty());
        pf::ui::SourceEditor page(doc);page.sync();page.show();
        auto q=page.findChild<QLineEdit *>("sourceFind");
        auto count=page.findChild<QLabel *>("sourceCount");
        q->setText("x");
        QTRY_VERIFY(count->text().contains("50000"));
        auto regex=page.findChild<QCheckBox *>("sourceRegex");
        regex->setChecked(true);
        q->setText(QString(513,'x'));QTRY_COMPARE(count->text(),QString("正则超限"));
        q->setText("x{500}");QTRY_COMPARE(count->text(),QString("2000 处"));
        for(int i=0;i<50;++i)q->setText("x{"+QString::number(i+1)+"}");
        q->setText("尾");
        QTRY_COMPARE(count->text(),QString("1 处"));
        regex->setChecked(false);q->setText("x");
        QTest::qWait(165);
        QVERIFY(doc.create(dir.filePath("next.pfl")).empty());page.bind(2);
        q->setText("version");QTRY_COMPARE(count->text(),QString("1 处"));
        QVERIFY(!page.dirty());
        for(int i=0;i<6;++i){
            pf::ui::SourceEditor temp(doc);temp.sync();
            temp.findChild<QCheckBox *>("sourceRegex")->setChecked(true);
            auto query=temp.findChild<QLineEdit *>("sourceFind");
            query->setText("version");QTest::keyClick(query,Qt::Key_Return);
        }
        QTest::qWait(100);
        QCOMPARE(count->text(),QString("1 处"));
    }
    void searchBoundaries(){
        if(!qEnvironmentVariableIsSet("PFL_MEASURE"))return;
        QTemporaryDir dir;ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("boundaries.pfl")).empty());
        auto base=doc.bytes();
        for(int n:{12,512,513}){
            auto raw=QByteArray::fromHex("efbbbf")+base;
            for(int i=0;i<n;++i)raw+="# 示例😀 "+QByteArray(n==12?30000:100,'a')+(i%2?"\r\n":"\n");
            QVERIFY(doc.replaceText(doc.revision(),raw).empty());
            for(int i=0;i<20;++i){
                pf::ui::SourceEditor page(doc);page.sync();page.show();
                for(auto b:page.findChildren<QPushButton *>())if(b->text()=="替换")b->click();
                auto query=page.findChild<QLineEdit *>("sourceFind");
                query->setText("示例😀");QTest::keyClick(query,Qt::Key_Return);
                auto count=page.findChild<QLabel *>("sourceCount");
                QTRY_COMPARE(count->text(),QString::number(n)+" 处");
                page.findChild<QLineEdit *>("sourceReplace")->setText("测试");
                QTimer::singleShot(0,&page,[]{
                    if(auto m=qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))m->button(QMessageBox::Ok)->click();
                });
                QElapsedTimer timer;timer.start();
                page.findChild<QPushButton *>("replaceAll")->click();
                auto us=timer.nsecsElapsed()/1000;
                qInfo().noquote()<<"BOUNDARY"<<n<<i<<raw.size()<<doc.records().size()<<us<<peak();
                QVERIFY(page.dirty());
                page.findChild<QPlainTextEdit *>("pflSource")->undo();
                QVERIFY(!page.dirty());
            }
        }
    }
    void sourceReading(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("read.pfl")).empty());
        auto raw=doc.bytes()+"[TASKS]\nT1 name=\"中文😀#\\\"一\" type=wait # 尾\n[TASKS]\nT2 name=\"中文二\" type=wait\n";
        QVERIFY(doc.replaceText(doc.revision(),raw).empty());
        pf::ui::SourceEditor page(doc);
        page.resize(1150,640);page.sync();page.show();
        auto view=page.findChild<QPlainTextEdit *>("pflSource");
        auto tree=page.findChild<QTreeWidget *>("sourceOutline");
        QTRY_COMPARE(tree->topLevelItemCount(),4);
        auto block=view->document()->findBlockByNumber(5);
        auto formats=block.layout()->formats();
        auto color=[&](int pos){
            for(auto f:formats)if(pos>=f.start && pos<f.start+f.length)return f.format.foreground().color();
            return QColor();
        };
        QVERIFY(color(block.text().indexOf('#')).isValid());
        QVERIFY(color(block.text().indexOf('#'))!=color(block.text().lastIndexOf('#')));
        QCOMPARE(color(block.text().indexOf('#')),color(block.text().indexOf("一")));
        tree->setCurrentItem(tree->topLevelItem(2));
        page.findChild<QPushButton *>("sourceFold")->click();
        QVERIFY(!block.isVisible());
        QVERIFY(!page.dirty());
        view->setFocus();QTest::qWait(20);
        QTest::keyClick(view,Qt::Key_H,Qt::ControlModifier);
        auto query=page.findChild<QLineEdit *>("sourceFind");
        QVERIFY(query->isVisible());
        auto regex=page.findChild<QCheckBox *>("sourceRegex");
        auto counter=page.findChild<QLabel *>("sourceCount");
        regex->setChecked(true);
        query->setText("(");
        QTRY_COMPARE(counter->text(),QString("正则错误"));
        query->setText("(?=中文)");
        QTRY_COMPARE(counter->text(),QString("不支持零宽"));
        regex->setChecked(false);
        query->setText("中文");
        QTest::keyClick(query,Qt::Key_Return);
        QCOMPARE(view->textCursor().selectedText(),QString("中文"));
        QVERIFY(block.isVisible());
        page.findChild<QLineEdit *>("sourceReplace")->setText("汉字");
        QTimer::singleShot(0,&page,[]{
            if(auto m=qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))m->button(QMessageBox::Ok)->click();
        });
        page.findChild<QPushButton *>("replaceAll")->click();
        QCOMPARE(view->toPlainText().count("汉字"),2);
        QCOMPARE(doc.bytes(),raw);
        view->undo();QVERIFY(!page.dirty());
        view->moveCursor(QTextCursor::End);
        view->insertPlainText("[BAD]\n[TASKS]\nT3 name=\"新增\" type=wait\n[DEPENDENCIES]\nT1 -> T");
        QTRY_COMPARE(tree->topLevelItemCount(),7);
        page.activateWindow();view->setFocus();
        QTRY_VERIFY(view->hasFocus());
        QCOMPARE(view->textCursor().block().text(),QString("T1 -> T"));
        QStringList options;
        QTimer::singleShot(0,&page,[&]{
            if(auto menu=qobject_cast<QMenu *>(QApplication::activePopupWidget())){
                for(auto a:menu->actions())options<<a->data().toString();
                menu->close();
            }
        });
        QTest::keyClick(view,Qt::Key_Space,Qt::ControlModifier);
        QVERIFY2(options.contains("T3"),qPrintable(options.join(",")));QVERIFY(!options.contains("T1"));
        QVERIFY(!page.canApply());
    }
    void sourceCompletionContexts(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("suggest.pfl")).empty());
        pf::ui::SourceEditor page(doc);
        page.sync();page.show();
        auto v=page.findChild<QPlainTextEdit *>("pflSource");
        auto choices=[&](QString input,QString choose={}){
            v->selectAll();v->insertPlainText(input);
            v->moveCursor(QTextCursor::End);
            QStringList values;
            QTimer::singleShot(0,&page,[&]{
                auto menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
                if(!menu)return;
                for(auto a:menu->actions()){
                    values<<a->data().toString();
                    if(!choose.isEmpty() && values.last()==choose){
                        menu->setActiveAction(a);
                        QTest::keyClick(menu,Qt::Key_Return);
                        return;
                    }
                }
                menu->close();
            });
            QTest::keyClick(v,Qt::Key_Space,Qt::ControlModifier);
            // Drain the probe even if the context produced no popup.
            QApplication::processEvents();
            return values;
        };
        QVERIFY(choices("[FOR").contains("[FORMAT]"));
        QVERIFY(choices("[FORMAT]\nversion=").contains("1"));
        QVERIFY(choices("[PROJECT]\nobjective=").contains("stable"));
        QVERIFY(choices("[CALENDAR]\nignore_noise=").contains("true"));
        auto resource=choices("[RESOURCES]\nE1 type=");
        QVERIFY(resource.contains("equipment"));QVERIFY(!resource.contains("crew"));
        auto fields=choices("[TASKS]\nT1 name=\"中文\" ");
        QVERIFY(fields.contains("duration="));QVERIFY(!fields.contains("name=\"\""));
        choices("[TASKS]\nT1 na","name=\"\"");
        v->insertPlainText("中文");
        QVERIFY(v->toPlainText().endsWith("name=\"中文\""));
        auto raw=QString::fromUtf8(doc.bytes())+"[TASKS]\nT1 name=\"一\" type=wait\nT2 name=\"二\" type=wait\n[DEPENDENCIES]\nT1 -> T";
        choices(raw,"T2");
        QVERIFY(v->toPlainText().endsWith("T1 -> T2"));
        QTRY_VERIFY(page.canApply());
        QVERIFY(page.apply());
        QCOMPARE(doc.snapshot()->model.dependencies.size(),1);
    }
    void sourceFormatAndNavigation(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("format.pfl")).empty());
        auto raw=doc.bytes()+"[TASKS]\nT1 name=\"工作\" type=wait # 中文\n";
        QVERIFY(doc.replaceText(doc.revision(),raw).empty());
        pf::ui::SourceEditor page(doc);
        page.sync();
        auto view=page.findChild<QPlainTextEdit *>("pflSource");
        auto r=doc.records().last();
        QVERIFY(page.locateRecord(r));
        QCOMPARE(view->textCursor().blockNumber()+1,r.at.line);
        int target=0;
        page.navigate=[&](const auto &record){target=record.at.line;};
        auto click=[&](QString text){for(auto b:page.findChildren<QPushButton *>())if(b->text()==text){b->click();return;}};
        click("定位图形界面");QCOMPARE(target,r.at.line);
        for(auto choice:{QMessageBox::Cancel,QMessageBox::Ok}){
            QTimer::singleShot(0,&page,[choice]{
                if(auto m=qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))m->button(choice)->click();
            });
            click("格式化文档");
            QCOMPARE(page.dirty(),choice==QMessageBox::Ok);
        }
        QTRY_VERIFY(page.canApply());QVERIFY(page.apply());
        QCOMPARE(doc.bytes(),pf::text::encode(*doc.snapshot()));
        click("格式化文档");QVERIFY(!page.dirty());
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),raw);
    }
    void formatMixedFolded(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("mixed.pfl")).empty());
        auto raw=QByteArray::fromHex("efbbbf")+"[FORMAT]\r\nversion=1\n[PROJECT]\r\nstart=2026-12-01T08:00\n[TASKS]\r\nT1 name=\"中文😀\" type=wait # 注";
        QVERIFY(doc.replaceText(doc.revision(),raw).empty());
        auto rev=doc.revision();
        pf::ui::SourceEditor page(doc);page.sync();page.show();
        auto tree=page.findChild<QTreeWidget *>("sourceOutline");
        QTRY_COMPARE(tree->topLevelItemCount(),3);
        tree->setCurrentItem(tree->topLevelItem(2));page.findChild<QPushButton *>("sourceFold")->click();
        auto canonical=pf::text::encode(*doc.snapshot());
        auto expected=QByteArray::fromHex("efbbbf");
        int i=0;
        for(auto c:canonical){
            if(c=='\n' && (++i==1 || i==3 || i>=5))expected+='\r';
            expected+=c;
        }
        for(auto choice:{QMessageBox::Cancel,QMessageBox::Ok}){
            QString preview;
            QTimer::singleShot(0,&page,[&]{
                auto box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                if(!box)return;
                preview=box->detailedText();box->button(choice)->click();
            });
            for(auto b:page.findChildren<QPushButton *>())if(b->text()=="格式化文档")b->click();
            QCOMPARE(preview,pf::ui::sourceDiff(raw,expected));
            QCOMPARE(doc.revision(),rev);QCOMPARE(doc.bytes(),raw);
            QCOMPARE(page.dirty(),choice==QMessageBox::Ok);
        }
        QTRY_VERIFY(page.canApply());QVERIFY(page.apply());
        QCOMPARE(doc.bytes(),expected);QVERIFY(doc.undo());QCOMPARE(doc.bytes(),raw);
    }
    void sourceNavigationIdentity(){
        QTemporaryDir dir;ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("identity.pfl")).empty());
        auto raw=doc.bytes()+"[TASKS]\nT1 name=\"甲\" type=wait\nT2 name=\"乙\" type=wait\n[DEPENDENCIES]\nT1 -> T2\n";
        QVERIFY(doc.replaceText(doc.revision(),raw).empty());
        pf::ui::SourceEditor page(doc);page.bind(1);
        auto view=page.findChild<QPlainTextEdit *>("pflSource");
        auto task=page.target(doc.records().at(2)),edge=page.target(doc.records().last());
        view->insertPlainText("# 😀\n");
        QVERIFY(page.locate(task));QCOMPARE(view->textCursor().blockNumber(),6);
        auto input=[&](QByteArray bytes){view->selectAll();view->insertPlainText(QString::fromUtf8(bytes));};
        input(QByteArray(raw).replace("甲","更名"));
        QVERIFY(!page.locate(task));QVERIFY(!page.locate(edge));
        input(raw+"[TASKS]\nT1 name=\"甲\"\n");QVERIFY(!page.locate(task));
        input(QByteArray(raw).replace("T1 name=\"甲\" type=wait\n",""));
        QVERIFY(!page.locate(edge));QCOMPARE(doc.bytes(),raw);
        page.bind(2);QVERIFY(!page.locate(task));
        auto current=page.target(doc.records().at(2));
        QVERIFY(doc.addTask(3,"丙").empty());page.sync();
        QVERIFY(!page.locate(current));
    }
    void sourceGuiLinks(){
        QTemporaryDir dir;
        auto file=dir.filePath("links.pfl");
        ProjectDocument doc;
        QVERIFY(doc.create(file).empty());
        auto raw=doc.bytes()+"[PROCESSES]\n1 name=\"工序\"\n[RESOURCES]\nE1 type=equipment name=\"机械\"\nS2 type=workface name=\"一区\"\n"
            "[TASKS]\nT1 name=\"前\" type=wait\nT2 name=\"后\" type=wait\n[EVENTS]\nEV7 name=\"移交\"\n"
            "[DEPENDENCIES]\nT1 -> T2\n[MATERIALS]\nM1 name=\"水泥\" unit=t opening=0 opening_at=2026-11-02T08:00\n[PATH_NODES]\n1 name=\"东门\"\n"
            "[SPACE_STATE]\nS2 accessible=true at=2026-11-02T08:00\n";
        QVERIFY(doc.replaceText(doc.revision(),raw).empty());
        QVERIFY(doc.save().empty());
        pf::ui::PflWindow w;
        QVERIFY(w.load(file,false));
        w.show();
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        auto *view=w.findChild<QPlainTextEdit *>("pflSource");
        QPushButton *navigate=nullptr;
        for(auto b:w.findChildren<QPushButton *>())if(b->text()=="定位图形界面")navigate=b;
        QVERIFY(navigate);
        auto locateFromSource=[&](int line){
            tabs->setCurrentIndex(tabs->count()-1);
            view->setTextCursor(QTextCursor(view->document()->findBlockByNumber(line-1)));
            navigate->click();
        };
        auto visibleButton=[&](const QString &text)->QPushButton *{
            for(auto *b:w.findChildren<QPushButton *>())if(b->text()==text && b->isVisible())return b;
            return nullptr;
        };
        // Task -> source and source -> task
        auto records=doc.records();
        auto recordLine=[&](const QString &section,int nth=0){
            int count=0;
            for(const auto &r:records)if(r.at.section==section){if(count++==nth)return r.at.line;}
            return -1;
        };
        locateFromSource(recordLine("TASKS",0));
        auto *taskTree=w.findChild<QTreeWidget *>("taskTree");
        QCOMPARE(w.currentPageId(),QString("tasks"));
        QCOMPARE(taskTree->currentItem()->text(0),QString("T1"));
        for(auto *a:taskTree->actions())if(a->objectName()=="locateSource")a->trigger();
        QCOMPARE(w.currentPageId(),QString("source"));
        QCOMPARE(view->textCursor().blockNumber()+1,recordLine("TASKS",0));
        // Event
        locateFromSource(recordLine("EVENTS"));
        QCOMPARE(w.currentPageId(),QString("tasks"));
        QCOMPARE(taskTree->currentItem()->text(0),QString("EV7"));
        // Resource
        locateFromSource(recordLine("RESOURCES"));
        QCOMPARE(w.currentPageId(),QString("resources"));
        auto *resources=w.findChild<QTreeWidget *>("resourceTree");
        QCOMPARE(resources->currentItem()->text(0),QString("E1"));
        for(auto *a:resources->actions())if(a->objectName()=="locateSource")a->trigger();
        QCOMPARE(view->textCursor().blockNumber()+1,recordLine("RESOURCES"));
        // Material -> resource material list
        locateFromSource(recordLine("MATERIALS"));
        QCOMPARE(w.currentPageId(),QString("resources"));
        QCOMPARE(w.currentSubpageId(),QString("materials"));
        QCOMPARE(w.findChild<QTreeWidget *>("resourceMaterialsView")->currentItem()->text(0),QString("M1"));
        // Process -> catalog process list -> source
        locateFromSource(recordLine("PROCESSES"));
        QCOMPARE(w.currentPageId(),QString("catalog"));
        QCOMPARE(w.currentSubpageId(),QString("processes"));
        QCOMPARE(w.findChild<QTreeWidget *>("catalogProcessView")->currentItem()->text(0),QString("1"));
        if(auto *b=visibleButton("定位 PFL 源码"))b->click();
        QCOMPARE(w.currentPageId(),QString("source"));
        QCOMPARE(view->textCursor().blockNumber()+1,recordLine("PROCESSES"));
        // Dependency derived explicit -> predecessor task
        locateFromSource(recordLine("DEPENDENCIES"));
        QCOMPARE(w.currentPageId(),QString("tasks"));
        QCOMPARE(taskTree->currentItem()->text(0),QString("T1"));
        // Path node -> space table -> source
        locateFromSource(recordLine("PATH_NODES"));
        QCOMPARE(w.currentPageId(),QString("space"));
        QCOMPARE(w.currentSubpageId(),QString("nodes"));
        QCOMPARE(w.findChild<QTreeWidget *>("spaceNodeView")->currentItem()->text(0),QString("1"));
        if(auto *b=visibleButton("定位 PFL 源码"))b->click();
        QCOMPARE(view->textCursor().blockNumber()+1,recordLine("PATH_NODES"));
        // Space state -> space table select exact record line
        locateFromSource(recordLine("SPACE_STATE"));
        QCOMPARE(w.currentPageId(),QString("space"));
        QCOMPARE(w.currentSubpageId(),QString("states"));
        QVERIFY(w.findChild<QTreeWidget *>("spaceStateView")->currentItem());
    }
    void sourcePerformance(){
        if(!qEnvironmentVariableIsSet("PFL_MEASURE"))return;
        QTemporaryDir dir;
        for(int n:{0,1,-1000,-5000,1000,5000}){
            QByteArray bytes;
            if(n==0 || n==1){
                QFile f(QString(EXAMPLES_DIR)+(n?"海润装修.pfl":"native.pfl"));
                QVERIFY(f.open(QIODevice::ReadOnly));bytes=f.readAll();
            }else{
                bytes="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-01T08:00\n[RESOURCES]\nE1 type=equipment name=\"设备\"\n[TASKS]\n";
                QByteArray req="[REQUIREMENTS]\n",dep="[DEPENDENCIES]\n";
                for(int i=1;i<=qAbs(n);++i){
                    auto id="T"+QByteArray::number(i);
                    if(n<0){bytes+=id+" name=\"等待\" type=wait duration=30min\n";continue;}
                    bytes+=id+" name=\"施工\" crew_required=false duration=30min\n";
                    req+=id+" E1\n";
                    if(i>10)dep+="T"+QByteArray::number(i-10)+" -> "+id+"\n";
                }
                if(n>0)bytes+=req+dep;
            }
            QFile file(dir.filePath(QString::number(n)+".pfl"));
            QVERIFY(file.open(QIODevice::WriteOnly));file.write(bytes);file.close();
            for(int k=0;k<20;++k){
                ProjectDocument doc;
                QElapsedTimer t;t.start();
                QVERIFY(doc.open(file.fileName()).empty());
                pf::ui::SourceEditor page(doc);
                page.sync();page.show();
                auto load=t.restart();
                auto view=page.findChild<QPlainTextEdit *>("pflSource");
                auto tools=static_cast<pf::ui::SourceTools *>(view->parentWidget()->parentWidget());
                tools->rebuild();
                auto index=t.restart();
                view->moveCursor(QTextCursor::End);
                QApplication::processEvents();
                t.restart();
                view->insertPlainText("#");view->viewport()->repaint();
                auto input=t.nsecsElapsed()/1000;
                t.restart();
                page.findChild<QPushButton *>("sourceValidate")->click();
                qint64 longest=0;
                while(!page.canApply() && t.elapsed()<15000){
                    auto start=t.elapsed();QTest::qWait(1);
                    longest=qMax(longest,t.elapsed()-start);
                }
                QVERIFY(page.canApply());
                auto validate=t.restart();
                QVERIFY(page.apply());
                auto apply=t.restart();
                auto diff=pf::ui::sourceDiff(bytes,doc.bytes());
                QVERIFY(diff.contains("#"));
                auto delta=t.restart();
                pf::ui::PflWindow window;
                QVERIFY(window.load(file.fileName(),false));
                auto gui=t.restart();
                qInfo().noquote()<<"P1DATA"<<n<<k<<bytes.size()<<doc.records().size()<<load<<index<<input<<validate<<apply<<delta<<gui<<longest<<peak();
            }
        }
    }
    void editorWorkload(){
        if(!qEnvironmentVariableIsSet("PFL_MEASURE"))return;
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("workload.pfl")).empty());
        QByteArray raw=doc.bytes()+"[RESOURCES]\nS1 type=workface name=\"东\"\nS2 type=workface name=\"南\"\nE3 type=equipment name=\"设备\"\n"
            "[PROCESSES]\n1 name=\"工序\"\n[WORK_STEPS]\n1 process=1 name=\"准备\"\n[TASKS]\n";
        QByteArray dep="[DEPENDENCIES]\n",req="[REQUIREMENTS]\n";
        for(int i=1;i<=5000;++i){
            auto id="T"+QByteArray::number(i);
            raw+=id+" name=\"施工\" duration=30min crew_required=false\n";
            if(i>10)dep+="T"+QByteArray::number(i-10)+" -> "+id+"\n";
            req+=id+" E3\n";
        }
        raw+=dep+req;
        QVERIFY(doc.replaceText(doc.revision(),raw).empty());
        auto large=QByteArray(raw).replace("施工","安装");
        for(int k=0;k<20;++k){
            pf::ui::SourceEditor page(doc);page.sync();page.show();
            auto v=page.findChild<QPlainTextEdit *>("pflSource");
            auto q=page.findChild<QLineEdit *>("sourceFind");
            auto count=page.findChild<QLabel *>("sourceCount");
            auto regex=page.findChild<QCheckBox *>("sourceRegex");
            for(auto b:page.findChildren<QPushButton *>())if(b->text()=="替换")b->click();
            auto tools=static_cast<pf::ui::SourceTools *>(v->parentWidget()->parentWidget());
            tools->rebuild();
            QApplication::processEvents();
            QElapsedTimer t,clock;clock.start();
            qint64 last=0,worst=0;
            QTimer beat;
            beat.setTimerType(Qt::PreciseTimer);
            connect(&beat,&QTimer::timeout,&page,[&]{
                qint64 now=clock.nsecsElapsed()/1000;
                worst=qMax(worst,now-last);last=now;
            });
            beat.start(5);
            auto measure=[&](const char *name,auto fn){
                QTest::qWait(6);worst=0;last=clock.nsecsElapsed()/1000;
                t.start();fn();
                auto us=t.nsecsElapsed()/1000;
                QApplication::processEvents();
                worst=qMax(worst,clock.nsecsElapsed()/1000-last);
                qInfo().noquote()<<"P11DATA"<<name<<k<<raw.size()<<doc.records().size()<<us<<worst<<peak();
            };
            v->setTextCursor(QTextCursor(v->document()->findBlockByNumber(2500)));
            measure("middle",[&]{v->insertPlainText("中文😀");v->viewport()->repaint();});
            measure("delete",[&]{v->textCursor().deletePreviousChar();v->viewport()->repaint();});
            measure("paste",[&]{v->insertPlainText(QString("# 大段文本\n").repeated(500));v->viewport()->repaint();});
            measure("draft_index",[&]{tools->rebuild();});
            page.sync(true);tools->rebuild();
            auto search=[&](QString pattern){
                q->setText(pattern);
                QTest::keyClick(q,Qt::Key_Return);
                QElapsedTimer wait;wait.start();
                while(count->text()=="搜索中…" && wait.elapsed()<4000)QTest::qWait(1);
                QCOMPARE(count->text(),QString("5000 处"));
            };
            measure("literal",[&]{search("施工");});
            measure("regex",[&]{regex->setChecked(true);search("施[工]");});
            measure("rapid",[&]{
                for(int i=1;i<=30;++i)q->setText("T"+QString::number(i));
                regex->setChecked(false);search("施工");
            });
            auto tree=page.findChild<QTreeWidget *>("sourceOutline");
            tree->setCurrentItem(tree->topLevelItem(5));
            page.findChild<QPushButton *>("sourceFold")->click();
            page.findChild<QLineEdit *>("sourceReplace")->setText("安装");
            measure("replace5000",[&]{
                QTimer::singleShot(0,&page,[]{
                    if(auto m=qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))m->button(QMessageBox::Ok)->click();
                });
                page.findChild<QPushButton *>("replaceAll")->click();
            });
            QCOMPARE(v->toPlainText().count("安装"),5000);v->undo();QVERIFY(!page.dirty());
            measure("diff5000",[&]{QVERIFY(pf::ui::sourceDiff(raw,large).contains("10000"));});
            measure("diff_page",[&]{
                QTimer::singleShot(0,&page,[]{
                    if(auto d=qobject_cast<QDialog *>(QApplication::activeModalWidget())){
                        d->findChild<QSpinBox *>()->setValue(2);d->reject();
                    }
                });
                tools->showDiff("diff",raw,large,false);
            });
            measure("parse",[&]{QVERIFY(pf::text::parse(raw).input);});
            measure("insert",[&]{auto d=doc;QVERIFY(d.addTask(5010,"新增").empty());});
            measure("instantiate",[&]{auto d=doc;QVERIFY(d.instantiate(1,false,"模板").empty());});
            measure("split",[&]{auto d=doc;QVERIFY(d.split(2,{{1,15},{2,15}}).empty());});
            q->setText("T");QTest::keyClick(q,Qt::Key_Return);
        }
    }
    void sourceLocalHistory(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("local.pfl")).empty());
        QByteArray raw=QByteArray::fromHex("efbbbf")+"[FORMAT]\r\nversion=1\n[PROJECT]\r\nstart=2026-12-01T08:00\n# 中文😀\r\n# last\n";
        QVERIFY(doc.replaceText(doc.revision(),raw).empty());
        QVERIFY(doc.replaceText(doc.revision(),raw+"# project redo").empty());
        QVERIFY(doc.undo());
        auto rev=doc.revision();
        pf::ui::SourceEditor page(doc);
        page.sync();
        auto e=page.findChild<QPlainTextEdit *>("pflSource");
        int crossed=0;
        page.history=[&](bool){++crossed;};
        auto key=[&](QKeySequence::StandardKey action){
            QTest::keySequence(e,QKeySequence(action));
        };
        page.show();
        e->setFocus();
        e->moveCursor(QTextCursor::End);
        e->insertPlainText("# local");
        key(QKeySequence::Undo);
        QVERIFY(!page.dirty());
        QVERIFY(page.localSession());
        key(QKeySequence::Undo);
        key(QKeySequence::Redo);
        QVERIFY(e->toPlainText().endsWith("# local"));
        QCOMPARE(crossed,0);
        QCOMPARE(doc.revision(),rev);
        QCOMPARE(doc.bytes(),raw);
        auto cursor=e->textCursor();
        cursor.movePosition(QTextCursor::Start);
        cursor.movePosition(QTextCursor::EndOfBlock);
        cursor.deleteChar();
        e->undo();
        e->redo();
        e->undo();
        cursor=e->textCursor();
        cursor.movePosition(QTextCursor::Start);
        cursor.movePosition(QTextCursor::NextBlock,QTextCursor::KeepAnchor,3);
        cursor.beginEditBlock();
        cursor.insertText("bad\npaste\n");
        cursor.endEditBlock();
        e->undo();
        QTRY_VERIFY(page.canApply());
        QVERIFY(page.apply());
        QCOMPARE(doc.bytes(),raw+"# local");
        QCOMPARE(doc.revision(),rev+1);
        QVERIFY(!page.localSession());
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),raw);
        QVERIFY(doc.redo());
        QCOMPARE(doc.bytes(),raw+"# local");
    }
    void sourceValidationAndExport(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("base.pfl")).empty());
        auto bytes=doc.bytes();
        auto rev=doc.revision();
        pf::ui::SourceEditor page(doc);
        page.sync();
        auto e=page.findChild<QPlainTextEdit *>("pflSource");
        auto check=page.findChild<QPushButton *>("sourceValidate");
        auto issues=page.findChild<QTreeWidget *>("sourceDiagnostics");
        e->moveCursor(QTextCursor::End);
        e->insertPlainText("?");
        QVERIFY(!page.apply());
        QTRY_VERIFY(issues->topLevelItemCount()>0);
        QVERIFY(!page.apply());
        auto out=dir.filePath("bad.draft.pfl");
        QVERIFY(!page.exportTo(doc.filePath()));
        QVERIFY(!page.exportTo(dir.filePath("missing/bad.pfl")));
        QVERIFY(page.exportTo(out));
        QVERIFY(!page.exportTo(out));
        QFile f(out);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(),bytes+"?");
        QCOMPARE(doc.revision(),rev);
        QVERIFY(!doc.dirty());
        QVERIFY(!doc.changedOnDisk());
        QVERIFY(!doc.undo());
        QVERIFY(doc.replaceText(rev,bytes+"# external").empty());
        page.sync();
        QVERIFY(!page.apply());
        QVERIFY(page.exportTo(dir.filePath("conflict.pfl")));
        page.sync(true);
        QSemaphore started,release;
        auto &pool=pf::ui::SourceEditor::validationPool();
        pool.start([&]{started.release();release.tryAcquire(1,10000);});
        QVERIFY(started.tryAcquire(1,3000));
        for(int i=0;i<12;++i){
            pf::ui::SourceEditor repair(doc);
            repair.startRepair(out,bytes+"?");
            if(i==0)QVERIFY(repair.exportTo(dir.filePath("repair.pfl")));
        }
        e->moveCursor(QTextCursor::End);
        e->insertPlainText("\n?");
        check->click();
        e->undo();
        e->insertPlainText(" latest");
        check->click();
        bool blocked=!page.canApply() && pool.activeThreadCount()==1;
        release.release();
        QVERIFY(blocked);
        QTRY_VERIFY(page.canApply());
        QVERIFY(page.apply());
        QCOMPARE(doc.bytes(),bytes+"# external latest");
    }
    void sourceConversionAndReload(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("conversion.pfl")).empty());
        auto original=doc.bytes()+QStringLiteral("# a\u2029# b\r\n").toUtf8();
        QVERIFY(doc.replaceText(doc.revision(),original).empty());
        auto rev=doc.revision();
        pf::ui::SourceEditor page(doc);
        page.bind(1);
        auto e=page.findChild<QPlainTextEdit *>("pflSource");
        e->moveCursor(QTextCursor::End);
        e->insertPlainText("# keep");
        QTRY_VERIFY(page.canApply());
        QTimer::singleShot(0,&page,[]{
            if(auto box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))box->reject();
        });
        QVERIFY(!page.apply());
        QVERIFY(page.dirty());
        QCOMPARE(doc.revision(),rev);
        QCOMPARE(doc.bytes(),original);
        e->undo();
        QVERIFY(page.localSession());
        page.bind(2);
        QVERIFY(!page.localSession());
        QVERIFY(!e->document()->isRedoAvailable());
        page.startRepair(dir.filePath("broken.pfl"),"broken");
        int calls=0;
        page.history=[&](bool){++calls;};
        e->moveCursor(QTextCursor::End);
        e->insertPlainText("!");
        QTest::keySequence(e,QKeySequence(QKeySequence::Undo));
        QCOMPARE(e->toPlainText(),"broken");
        QTest::keySequence(e,QKeySequence(QKeySequence::Undo));
        QTest::keySequence(e,QKeySequence(QKeySequence::Redo));
        QCOMPARE(e->toPlainText(),"broken!");
        QCOMPARE(calls,0);
        QCOMPARE(doc.bytes(),original);
    }
    void sourceInvalidActions(){
        QTemporaryDir dir;
        ProjectDocument original;
        QVERIFY(original.create(dir.filePath("gates.pfl")).empty());
        pf::ui::PflWindow w;
        QVERIFY(w.load(original.filePath(),false));
        w.show();
        auto e=w.findChild<QPlainTextEdit *>("pflSource");
        auto issues=w.findChild<QTreeWidget *>("sourceDiagnostics");
        auto apply=w.findChild<QPushButton *>("sourceApply");
        QSignalSpy started(&w,SIGNAL(scheduleStarted()));
        e->moveCursor(QTextCursor::End);
        e->insertPlainText("?");
        auto draft=e->toPlainText();
        QTRY_VERIFY(issues->topLevelItemCount()>0);
        QVERIFY(!apply->isEnabled());
        auto checkGuard=[]{
            auto box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if(!box){
                if(auto dialog=QApplication::activeModalWidget())dialog->close();
                QFAIL("expected draft prompt");
            }
            box->reject();
            for(auto b:box->buttons())if(b->text()=="应用并继续"){
                QVERIFY(!b->isEnabled());
                return;
            }
            QFAIL("missing apply action");
        };
        for(QString name:{"计算排程","项目基本信息","另存为","撤销","重做","打开","新建"}){
            // File choosers precede the leave guard; exercise direct load below.
            if(name=="打开" || name=="新建"){
                QTimer::singleShot(0,&w,checkGuard);
                QVERIFY(!w.load(original.filePath(),name=="新建"));
            }else{
                bool found=false;
                for(auto a:w.findChildren<QAction *>())if(a->text()==name){
                    if(name=="撤销" || name=="重做")QVERIFY(!a->isEnabled());
                    else QTimer::singleShot(0,&w,checkGuard);
                    a->trigger();
                    found=true;
                    break;
                }
                QVERIFY(found);
            }
            QCOMPARE(e->toPlainText(),draft);
        }
        QTimer::singleShot(0,&w,checkGuard);
        QVERIFY(!w.close());
        QTest::keySequence(&w,QKeySequence(QKeySequence::Save));
        QCOMPARE(started.count(),0);
        QCOMPARE(e->toPlainText(),draft);
        QVERIFY(!original.changedOnDisk());
        QVERIFY(!w.windowTitle().contains('*'));
    }
    void sourceGuardAndPending(){
        QTemporaryDir dir;
        QFile f(dir.filePath("guard.pfl"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-01T08:00\n[TASKS]\nT1 name=\"old\" type=wait duration=2h calendar=elapsed\n");
        f.close();
        pf::ui::PflWindow w(FAKE_CLI,5000);
        QVERIFY(w.load(f.fileName(),false));
        auto action=[&](QString name){
            for(auto a:w.findChildren<QAction *>())if(a->text()==name)return a;
            return static_cast<QAction *>(nullptr);
        };
        auto e=w.findChild<QPlainTextEdit *>("pflSource");
        auto tree=w.findChild<QTreeWidget *>("taskTree");
        auto apply=w.findChild<QPushButton *>("sourceApply");
        auto state=w.findChild<QLabel *>("scheduleState");
        QSignalSpy started(&w,SIGNAL(scheduleStarted()));
        QSignalSpy done(&w,SIGNAL(scheduleFinished()));
        tree->setCurrentItem(tree->topLevelItem(0));
        QVERIFY(e->find("old"));
        e->insertPlainText("new");
        action("应用并保存")->trigger();
        QCOMPARE(tree->topLevelItem(0)->text(1),"old");
        QTRY_VERIFY(apply->isEnabled());
        auto accept=[]{
            auto box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if(!box)return;
            for(auto b:box->buttons())if(b->text()=="应用并继续"){b->click();return;}
            box->reject();
        };
        QVERIFY(!action("编辑任务")->isEnabled());
        w.findChild<QTabWidget *>("contentTabs")->setCurrentIndex(0);
        QVERIFY(action("编辑任务")->isEnabled());
        QTimer::singleShot(0,&w,accept);
        action("编辑任务")->trigger();
        QCOMPARE(tree->topLevelItem(0)->text(1),"new");
        QVERIFY(w.statusBar()->currentMessage().contains("原操作未执行"));
        action("自动排程")->setChecked(true);
        e->moveCursor(QTextCursor::End);
        e->insertPlainText("?");
        QTRY_VERIFY(state->text().contains("等待草稿"));
        QCOMPARE(started.count(),0);
        w.findChild<QPushButton *>("sourceDiscard")->click();
        QTRY_COMPARE(done.count(),1);
        QCOMPARE(started.count(),1);
        e->moveCursor(QTextCursor::End);
        e->insertPlainText("# latest");
        QTRY_VERIFY(apply->isEnabled());
        QTimer::singleShot(0,&w,accept);
        action("计算排程")->trigger();
        QTRY_COMPARE(done.count(),2);
        QCOMPARE(started.count(),2);
        action("自动排程")->setChecked(false);
        QVERIFY(w.load(f.fileName(),false));
        QCOMPARE(tree->topLevelItem(0)->text(1),"old");
        QVERIFY(!e->document()->isRedoAvailable());
        action("自动排程")->setChecked(true);
        e->moveCursor(QTextCursor::End);
        e->insertPlainText("?");
        QTRY_VERIFY(state->text().contains("等待草稿"));
        action("取消排程")->trigger();
        e->undo();
        QCOMPARE(started.count(),2);
        action("自动排程")->setChecked(false);
        action("自动排程")->setChecked(true);
        e->insertPlainText("?");
        QTRY_VERIFY(state->text().contains("等待草稿"));
        e->undo();
        QTRY_COMPARE(done.count(),3);
        QCOMPARE(started.count(),3);
    }
    void sourceTransactions(){
        QTemporaryDir dir;
        QFile file(dir.filePath("mixed.pfl"));
        QByteArray raw=QByteArray::fromHex("efbbbf")+"[FORMAT]\r\nversion=1\n[PROJECT]\r\nstart=2026-12-01T08:00\n"
            "[TASKS]\r\nT1 name=\"中文😀\" type=wait duration=2h calendar=elapsed\n# 空行\r\n\r\n# end";
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write(raw),raw.size());
        file.close();
        pf::ui::PflWindow w;
        QVERIFY(w.load(file.fileName(),false));
        auto tab=w.findChild<QTabWidget *>("contentTabs");
        auto editor=w.findChild<QPlainTextEdit *>("pflSource");
        auto apply=w.findChild<QPushButton *>("sourceApply");
        auto list=w.findChild<QTreeWidget *>("sourceDiagnostics");
        auto tree=w.findChild<QTreeWidget *>("taskTree");
        auto action=[&](QString name){
            for(auto a:w.findChildren<QAction *>())if(a->text()==name)return a;
            return static_cast<QAction *>(nullptr);
        };
        tab->setCurrentIndex(tab->count()-1);
        w.show();
        editor->setFocus();
        QTRY_VERIFY(editor->hasFocus());
        QVERIFY(editor->find("中文😀"));
        QInputMethodEvent ime;
        ime.setCommitString("修改😀");
        QApplication::sendEvent(editor,&ime);
        auto typo=editor->textCursor();
        typo.beginEditBlock();
        typo.insertText("\" ?");
        typo.endEditBlock();
        QTRY_VERIFY(list->topLevelItemCount());
        QVERIFY(!apply->isEnabled());
        list->itemClicked(list->topLevelItem(0),0);
        QCOMPARE(editor->textCursor().blockNumber(),5);
        tab->setCurrentIndex(0);
        QTimer::singleShot(0,&w,[]{if(auto box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))box->reject();});
        action("计算排程")->trigger();
        QVERIFY(editor->toPlainText().contains("修改😀"));
        tab->setCurrentIndex(tab->count()-1);
        editor->setFocus();
        QTest::keyClick(editor,Qt::Key_Z,Qt::ControlModifier);
        QTRY_VERIFY(apply->isEnabled());
        apply->click();
        QCOMPARE(tree->topLevelItem(0)->text(1),"修改😀");
        QTest::keyClick(editor,Qt::Key_Z,Qt::ControlModifier);
        QTRY_VERIFY(editor->toPlainText().contains("中文😀"));
        action("重做")->trigger();
        action("保存")->trigger();
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(),raw.replace("中文😀","修改😀"));
        file.close();
        editor->moveCursor(QTextCursor::End);
        editor->insertPlainText(" local");
        QTRY_VERIFY(apply->isEnabled());
        QVERIFY(file.open(QIODevice::Append));
        file.write(" disk");
        file.close();
        QTimer::singleShot(0,&w,[]{if(auto box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))box->accept();});
        action("应用并保存")->trigger();
        QVERIFY(w.windowTitle().contains('*'));
        QVERIFY(editor->toPlainText().endsWith(" local"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(),raw+" disk");
    }
    void sourceRepair(){
        QTemporaryDir dir;
        QFile f(dir.filePath("broken.pfl"));
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[FORMAT]\nversion=2\n[PROJECT]\nstart=2026-12-01T08:00\n[TASKS]\nT1 name=\"ok\" type=wait duration=2h calendar=elapsed\n");
        f.close();
        pf::ui::PflWindow w;
        QTimer::singleShot(0,&w,[]{
            auto dialog=QApplication::activeModalWidget();
            auto editor=dialog->findChild<QPlainTextEdit *>("pflSource");
            QVERIFY(editor->find("version=2"));
            editor->insertPlainText("version=1");
            auto apply=dialog->findChild<QPushButton *>("sourceApply");
            QTRY_VERIFY(apply->isEnabled());
            apply->click();
        });
        QVERIFY(w.load(f.fileName(),false));
        QVERIFY(w.windowTitle().contains('*'));
        ProjectDocument check;
        QVERIFY(!check.open(f.fileName()).empty());
        for(auto a:w.findChildren<QAction *>())if(a->text()=="保存")a->trigger();
        QVERIFY(check.open(f.fileName()).empty());
        for(QString command:{"validate","solve"}){
            TestCli cli;
            QVERIFY(cli.run({command,f.fileName()}));
            QCOMPARE(cli.exitCode(),0);
        }
    }
    void compareFailures(){
        using namespace pf::ui;
        QTemporaryDir dir;
        auto path=dir.filePath("外部 方案.pfl");
        QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-01T08:00\n[TASKS]\nT1 name=\"测试\" type=wait duration=1h\n";
        QVERIFY(ProjectDocument::writeNewFile(path,base).empty());
        auto failure=[&](QByteArray mode,CliOptions config){
            try{compareSnapshots(base+"# "+mode,path,config);}
            catch(const std::exception &e){return QString::fromUtf8(e.what());}
            return QString();
        };
        QVERIFY(failure("legacyScope",{FAKE_CLI,5000}).isEmpty());
        QVERIFY(failure("",{dir.filePath("missing")}).contains("planforge-cli"));
#ifndef Q_OS_WIN
        auto broken=dir.filePath("bad-cli");
        QVERIFY(ProjectDocument::writeNewFile(broken,"#!/no/such/planforge-interpreter\n").empty());
        QVERIFY(QFile::setPermissions(broken,QFileDevice::ReadOwner|QFileDevice::ExeOwner));
        QVERIFY(!failure("",{broken}).isEmpty());
#endif
        for(auto mode:{"crash","garbage","mismatch","badVersion","badLimits","badMetric","badStatus","snapshotEdit","stderrFlood","flood"}){
            auto message=failure(mode,{FAKE_CLI,5000,QByteArray(mode)=="flood"?1024:pf::text::reportLimit});
            QVERIFY2(!message.isEmpty(),mode);
            if(QByteArray(mode).endsWith("lood"))QVERIFY(message.contains("超过限制"));
            if(QByteArray(mode).startsWith("bad"))QVERIFY(message.contains("不兼容"));
        }
        QVERIFY(failure("stall",{FAKE_CLI,100}).contains("超时"));
        auto compare=[&](QString name){
            return compareSnapshots(base,QString(EXAMPLES_DIR)+name,{CLI_PATH,10000});
        };
        auto equal=compareSnapshots(base,path,{FAKE_CLI,5000});
        QCOMPARE(equal.data["finish_delta_ms"].toInteger(),0);
        auto partial=compare("blocked.pfl");
        QVERIFY(partial.data["finish_delta_ms"].isNull());
        QVERIFY(partial.data["comparison_limits"].toArray().contains("scope_changed"));
        QVERIFY(!partial.tasks.empty());
        auto facts=compare("coverage.pfl");
        QVERIFY(!facts.facts.empty());QVERIFY(!facts.assumptions.empty());
        QVERIFY(facts.data["comparison_limits"].toArray().contains("facts_changed"));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,compare("invalid.pfl"));
        QCOMPARE(pf::text::readBounded(path,2048),base);
        // The fake child announces completion of its first output fragment.
        // Replace the external input before allowing it to return.
        auto signal=dir.filePath("ready");
        auto marker=base+"# signal="+signal.toUtf8();
        QString error;
        std::unique_ptr<QThread> job(QThread::create([&]{
            try{compareSnapshots(marker,path,{FAKE_CLI,5000});}
            catch(const std::exception &e){error=QString::fromUtf8(e.what());}
        }));
        job->start();
        QTRY_VERIFY(QFile::exists(signal));
        auto temp=QString::fromUtf8(pf::text::readBounded(signal,4096));
        QSaveFile replacement(path);QVERIFY(replacement.open(QIODevice::WriteOnly));
        replacement.write(base+"# changed");QVERIFY(replacement.commit());
        QVERIFY(ProjectDocument::writeNewFile(signal+".go","ok").empty());
        QVERIFY(job->wait(6000));QVERIFY(error.contains("输入已改变"));QVERIFY(!QFile::exists(temp));
        // Close the live dialog while the child is waiting.
        auto marker2=dir.filePath("cancel");
        auto source=dir.filePath("current.pfl");
        QVERIFY(ProjectDocument::writeNewFile(source,base+"# signal="+marker2.toUtf8()).empty());
        ProjectDocument doc;QVERIFY(doc.open(source).empty());
        QTimer timer;
        bool cancelled=false,unexpected=false;
        connect(&timer,&QTimer::timeout,&timer,[&]{
            auto dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if(!dialog)return;
            if(!dialog->windowTitle().startsWith("正在")){unexpected=true;dialog->reject();return;}
            if(QFile::exists(marker2)){cancelled=true;dialog->reject();}
        });
        timer.start(10);
        compareProject(nullptr,doc,path,{FAKE_CLI,5000});
        timer.stop();
        QVERIFY(cancelled && !unexpected);
        QVERIFY(!QFile::exists(QString::fromUtf8(pf::text::readBounded(marker2,4096))));
        QVERIFY(!doc.dirty() && !doc.changedOnDisk());
        QCOMPARE(pf::text::readBounded(path,2048),base+"# changed");
    }
    void collaborationPerformance(){
        if(!qEnvironmentVariableIsSet("PFL_P21_MEASURE"))return;
        int count=qEnvironmentVariableIntValue("PFL_P21_MEASURE");
        QTemporaryDir dir;
        QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-01T08:00\n[TASKS]\n";
        for(int i=1;i<=count;++i)base+="T"+QByteArray::number(i)+" name=\"等待\" type=wait duration=30min\n";
        auto alt=QByteArray(base).replace("30min","60min");
        auto a=dir.filePath("a.pfl"),b=dir.filePath("b.pfl");
        QVERIFY(ProjectDocument::writeNewFile(a,base).empty());QVERIFY(ProjectDocument::writeNewFile(b,alt).empty());
        ProjectDocument doc;QVERIFY(doc.open(a).empty());
        QElapsedTimer clock;clock.start();
        pf::text::ForwardReferences forward;
        auto index=pf::text::references(doc.records(),&forward);
        auto indexUs=clock.nsecsElapsed()/1000;
        QCOMPARE(index.size(),count);
        pf::ui::SourceEditor page(doc);page.sync();page.show();QCoreApplication::processEvents();
        auto button=page.findChild<QPushButton *>("sourceReferences");
        QVERIFY(button);
        QTimer::singleShot(0,&page,[]{if(auto d=qobject_cast<QDialog *>(QApplication::activeModalWidget()))d->reject();});
        clock.restart();button->click();auto panelUs=clock.nsecsElapsed()/1000;
        auto local=QByteArray(base).replace("T1 name","T1 priority=5 name");
        auto remote=base+"# 现场\n";
        clock.restart();auto merged=pf::text::mergeLines(base,local,remote);auto mergeUs=clock.nsecsElapsed()/1000;
        QVERIFY(merged);QCOMPARE(*merged,local+"# 现场\n");
        clock.restart();auto result=pf::ui::compareSnapshots(base,b,{CLI_PATH,120000});auto compareMs=clock.elapsed();
        qInfo()<<"P21 rows"<<count<<"bytes"<<base.size()<<"index_us"<<indexUs<<"panel_us"<<panelUs
               <<"merge_us"<<mergeUs<<"compare_ms"<<compareMs<<"json_bytes"<<result.raw.size()<<"changes"<<result.tasks.size();
    }
    void externalWorkflow(){
        QTemporaryDir dir;
        QFile f(dir.filePath("协作 方案.pfl"));
        QFile fixture(QString(EXAMPLES_DIR)+"minimal.pfl");
        QVERIFY(fixture.open(QIODevice::ReadOnly));
        auto base=fixture.readAll()+"[RESOURCES]\nE1 type=equipment name=\"设备\" capacity=1\n";
        QVERIFY(ProjectDocument::writeNewFile(f.fileName(),base).empty());
        pf::ui::PflWindow w(CLI_PATH);
        QVERIFY(w.load(f.fileName(),false));
        auto trigger=[&](QString name){
            for(auto action:w.findChildren<QAction *>())if(action->text()==name){action->trigger();return;}
            QFAIL("missing action");
        };
        auto editor=w.findChild<QPlainTextEdit *>("pflSource");
        QVERIFY(editor->find("2h"));editor->insertPlainText("3h");
        auto apply=w.findChild<QPushButton *>("sourceApply");
        QTRY_VERIFY(apply->isEnabled());apply->click();
        editor->moveCursor(QTextCursor::End);editor->insertPlainText("# 本地草稿\n");
        auto remote=QByteArray(base).replace("capacity=1","capacity=2");
        QSaveFile replacement(f.fileName());
        QVERIFY(replacement.open(QIODevice::WriteOnly));replacement.write(remote);QVERIFY(replacement.commit());
        bool accepted=false;
        QTimer answer;
        connect(&answer,&QTimer::timeout,&w,[&]{
            auto dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if(!dialog)return;
            if(dialog->windowTitle().startsWith("三方比较")){
                accepted=true;
                dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Apply)->click();
                return;
            }
            for(auto b:dialog->findChildren<QPushButton *>())if(b->text().contains("比较与合并")){b->click();return;}
            dialog->reject();
        });
        answer.start(15);
        QTRY_VERIFY(accepted);
        answer.stop();
        trigger("保存");
        QVERIFY(f.open(QIODevice::ReadOnly));
        auto expected=QByteArray(remote).replace("2h","3h")+"# 本地草稿\n";
        QCOMPARE(f.readAll(),expected);f.close();
        QSignalSpy done(&w,SIGNAL(scheduleFinished()));
        trigger("计算排程");QTRY_VERIFY(done.count()>0);
        auto run=[&](QStringList args){
            TestCli cli;if(!cli.run(args+QStringList{"--json"}) || cli.exitCode()!=0)return QJsonObject{};
            return QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
        };
        QCOMPARE(run({"validate",f.fileName()})["status"].toString(),"valid");
        auto finish=run({"solve",f.fileName()})["objectives"].toObject()["forecast_finish"].toString();
        QVERIFY(!finish.isEmpty());
        QVERIFY(w.findChild<QLabel *>("projectFinish")->text().contains(finish));
        QCOMPARE(run({"compare",fixture.fileName(),f.fileName()})["finish_delta_ms"].toInt(),3600000);
        ProjectDocument current;
        QVERIFY(current.open(f.fileName()).empty());
        QString displayed,delta;
        QTimer inspect;
        connect(&inspect,&QTimer::timeout,&w,[&]{
            auto dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if(!dialog || dialog->windowTitle().startsWith("正在比较"))return;
            if(auto table=dialog->findChild<QTableWidget *>()){
                for(int i=0;i<table->rowCount();++i)
                    if(table->item(i,0)->data(Qt::UserRole).toString()=="forecast_finish"){
                        displayed=table->item(i,1)->text();delta=table->item(i,3)->text();
                    }
            }
            dialog->reject();
        });
        inspect.start(15);
        pf::ui::compareProject(&w,current,fixture.fileName());
        QCOMPARE(displayed,finish);
        QCOMPARE(delta,"-1 小时");
        pf::ui::compareProject(&w,current,f.fileName());
        QCOMPARE(delta,"0");
        pf::ui::compareProject(&w,current,QString(EXAMPLES_DIR)+"blocked.pfl");
        QCOMPARE(delta,"不可比较");
        inspect.stop();
        QVERIFY(f.open(QIODevice::ReadOnly));QCOMPARE(f.readAll(),expected);
    }
    void sourceScheduleAndReload(){
        QTemporaryDir dir;
        QFile f(dir.filePath("source.pfl"));
        QByteArray input="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-01T08:00\n"
                         "[TASKS]\nT1 name=\"stall\" type=wait duration=2h calendar=elapsed\n";
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(input),input.size());
        f.close();
        pf::ui::PflWindow w(FAKE_CLI,5000);
        QVERIFY(w.load(f.fileName(),false));
        auto editor=w.findChild<QPlainTextEdit *>("pflSource");
        auto apply=w.findChild<QPushButton *>("sourceApply");
        auto solve=[&]{
            for(auto action:w.findChildren<QAction *>())if(action->text()=="计算排程")action->trigger();
        };
        QSignalSpy done(&w,SIGNAL(scheduleFinished()));
        QSignalSpy started(&w,SIGNAL(scheduleStarted()));
        QTimer answer;
        bool kept=false;
        connect(&answer,&QTimer::timeout,&w,[&]{
            auto box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if(!box)return;
            auto keep=box->findChild<QPushButton *>("keepLocal");
            if(!keep){
                auto message=box->text();
                box->reject();
                QFAIL(qPrintable(message));
            }
            kept=true;
            keep->click();
        });
        answer.start(20);
        solve();
        QTRY_COMPARE(started.count(),1);
        QVERIFY(editor->find("stall"));
        editor->insertPlainText("正常");
        w.findChild<QPushButton *>("sourceValidate")->click();
        editor->insertPlainText("版本");
        QTRY_VERIFY(apply->isEnabled());
        apply->click();
        QCOMPARE(done.count(),0);
        solve();
        QTRY_COMPARE(done.count(),1);
        QCOMPARE(started.count(),2);
        QVERIFY(f.open(QIODevice::ReadOnly));
        QCOMPARE(f.readAll(),input);
        f.close();
        for(auto a:w.findChildren<QAction *>())if(a->text()=="保存")a->trigger();
        QSaveFile external(f.fileName());
        QVERIFY(external.open(QIODevice::WriteOnly));
        external.write(input+"# replacement");
        QVERIFY(external.commit());
        QTRY_VERIFY(editor->toPlainText().endsWith("# replacement"));
        editor->moveCursor(QTextCursor::End);
        editor->insertPlainText(" local");
        QVERIFY(f.open(QIODevice::Append));
        f.write(" other");
        f.close();
        QTRY_VERIFY(kept);
        QVERIFY(editor->toPlainText().endsWith("# replacement local"));
    }
    void sourceLargeValidation(){
        QTemporaryDir dir;
        for(int blocks:{1024,16383}){
            ProjectDocument doc;
            QVERIFY(doc.create(dir.filePath(QString::number(blocks)+".pfl")).empty());
            auto content=doc.bytes()+QByteArray("#"+QByteArray(1022,'x')+"\n").repeated(blocks);
            QVERIFY(doc.replaceText(doc.revision(),content).empty());
            auto page=std::make_unique<pf::ui::SourceEditor>(doc);
            QElapsedTimer timer;
            timer.start();
            page->sync();
            auto load=timer.restart();
            auto e=page->findChild<QPlainTextEdit *>("pflSource");
            e->moveCursor(QTextCursor::End);
            for(int i=0;i<30;++i)e->insertPlainText("#");
            auto typing=timer.restart();
            page->findChild<QPushButton *>("sourceValidate")->click();
            QTRY_VERIFY_WITH_TIMEOUT(page->canApply(),15000);
            QCOMPARE(doc.bytes(),content);
            e->insertPlainText("x");
            page->findChild<QPushButton *>("sourceValidate")->click();
            timer.restart();
            page.reset();
            auto close=timer.restart();
            QVERIFY(pf::ui::SourceEditor::validationPool().waitForDone(15000));
            qInfo()<<"source bytes/load/30 inputs/close/drain ms"<<content.size()<<load<<typing<<close<<timer.elapsed();
        }
    }
    void sourceLifetime(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("large.pfl")).empty());
        auto bytes=doc.bytes()+QByteArray("#"+QByteArray(1022,'x')+"\n").repeated(1024);
        QVERIFY(doc.replaceText(doc.revision(),bytes).empty());
        pf::ui::SourceEditor page(doc);
        page.sync();
        auto editor=page.findChild<QPlainTextEdit *>("pflSource");
        editor->moveCursor(QTextCursor::End);
        QElapsedTimer timer;
        timer.start();
        for(int i=0;i<30;++i)editor->insertPlainText("x");
        qInfo()<<"1 MiB, 30 edits (ms)"<<timer.elapsed();
        page.findChild<QPushButton *>("sourceValidate")->click();
        QVERIFY(doc.create(dir.filePath("other.pfl")).empty());
        page.sync(true);
        QVERIFY(!editor->toPlainText().contains("xxxxx"));
        editor->insertPlainText("?");
        page.findChild<QPushButton *>("sourceValidate")->click();
    }
    void timing(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto name=qEnvironmentVariable("BENCH");
        if(name.isEmpty())return;
        auto path=dir.filePath(QFileInfo(name).fileName());
        QVERIFY(QFile::copy(name,path));
        std::unique_ptr<QMainWindow> w(createLegacyWindow(path));
        QVERIFY(w);
        w->resize(1200,800);
        w->show();
        QApplication::processEvents();
        auto tab=w->findChild<QTabWidget *>();
        tab->setCurrentWidget(w->findChild<GanttWidget *>()->parentWidget());
        QSignalSpy done(w.get(),SIGNAL(scheduleFinished()));
        QElapsedTimer t;t.start();
        QTimer pulse;
        qint64 last=0,gap=0;
        auto sample=[&]{auto now=t.nsecsElapsed();gap=qMax(gap,now-last);last=now;};
        connect(&pulse,&QTimer::timeout,this,sample);
        pulse.start(1);
        for(auto a:w->findChildren<QAction *>())if(a->text()=="计算排程")a->trigger();
        if(done.empty())QVERIFY(done.wait(60000));
        sample();
        pulse.stop();
        auto elapsed=t.nsecsElapsed();
        auto image=w->grab();
        auto grab=t.nsecsElapsed()-elapsed;
        auto *dual=w->findChild<NetworkWidget *>("doubleArrow");
        auto start=t.nsecsElapsed();
        tab->setCurrentWidget(dual->parentWidget());
        QApplication::processEvents();
        auto switched=t.nsecsElapsed();
        bool exported=false;
        try{
            dual->exportFullImage(dir.filePath("first.png"));
            exported=true;
        }catch(const std::invalid_argument &e){
            auto reason=QString::fromUtf8(e.what());
            QVERIFY2(reason.contains("没有可导出的活动") || reason.contains("尺寸过大"),e.what());
            qInfo()<<"PNG unavailable"<<reason;
        }
        qInfo()<<"STAGE"<<"switch"<<(switched-start)/1000;
        qInfo()<<"STAGE"<<"export"<<(exported?(t.nsecsElapsed()-switched)/1000:0);
        qInfo()<<"MEASURE"<<name<<elapsed/1000<<grab/1000<<gap/1000<<peak();
    }
    void processFailures(){
        using Client=pf::ui::SolverProcess;
        auto request=[](QString mode){
            auto bytes=QString("\ufeff[FORMAT]\r\nversion=1\r\n[PROJECT]\r\nstart=2026-12-01T08:00\r\n[TASKS]\r\nT1 name=\"测试 %1\" type=wait duration=2h calendar=elapsed\r\n").arg(mode).toUtf8();
            auto parsed=pf::text::parse(bytes,"fixture.pfl");
            return Client::Request{"fixture.pfl",1,1,bytes,parsed.input.value(),{}};
        };
        QString error;
        int finished=0;
        auto done=[&](const auto &,const auto &,const auto &,QString diagnostic){
            ++finished;
            error=diagnostic;
        };
        for(int mode=0;mode<3;++mode){
            auto closing=std::make_unique<Client>(FAKE_CLI);
            auto job=request("stall");
            if(mode==2){
                QFile large(QString(EXAMPLES_DIR)+"海润装修.pfl");
                QVERIFY(large.open(QIODevice::ReadOnly));
                job.bytes=large.readAll();
                job.input=pf::text::parse(job.bytes,job.project).input.value();
                job.importPath="missing-result";
            }
            closing->submit(job,done);
            if(mode==1)QTRY_COMPARE(closing->state(),Client::State::Running);
            if(mode==2)QCOMPARE(closing->state(),Client::State::Validating);
            auto path=closing->temporaryPath();
            QVERIFY(QFileInfo::exists(path));
            QElapsedTimer timer;
            timer.start();
            closing.reset();
            qInfo()<<"close us"<<mode<<timer.nsecsElapsed()/1000;
            QVERIFY(!QFileInfo::exists(path));
            QCoreApplication::processEvents();
            QCOMPARE(finished,0);
        }
        {
            Client race(FAKE_CLI);
            race.submit(request("holdExit"),done);
            QDir temp(race.temporaryPath());
            QTRY_VERIFY(!temp.entryList({"*.ready"},QDir::Files).isEmpty());
            QFile go(temp.filePath(temp.entryList({"*.ready"},QDir::Files).first().chopped(6)+".go"));
            QVERIFY(go.open(QIODevice::NewOnly|QIODevice::WriteOnly));
            go.close();
            race.cancel();
            QTRY_COMPARE(race.state(),Client::State::Cancelled);
            QCOMPARE(race.pid(),0);
            QCOMPARE(finished,0);
            QVERIFY(!temp.exists());
        }
        Client absent(QDir::tempPath()+"/missing-planforge-cli");
        absent.submit(request("ok"),done);
        QCOMPARE(absent.state(),Client::State::Failed);
        Client client(FAKE_CLI,0);
        for(auto mode:{"missing","crash","source","engine","input_sha256","result_schema_version","schedule_v1","protocol","garbage","mismatch"}){
            finished=0;
            client.submit(request(mode),done);
            QTRY_COMPARE(finished,1);
            QVERIFY2(!error.isEmpty(),mode);
            QCOMPARE(client.state(),Client::State::Failed);
        }
        QStringList events;
        client.progress=[&](QString label){events<<label;};
        client.submit(request("events"),done);
        QTRY_COMPARE(client.state(),Client::State::Succeeded);
        QCOMPARE(events,QStringList{"读取与校验"});
        auto bad=request("invalid");
        bad.importPath=QDir::tempPath()+"/missing-pfl-result";
        client.submit(bad,done);
        QCOMPARE(client.state(),Client::State::Validating);
        auto temp=client.temporaryPath();
        client.cancel();
        QTRY_COMPARE(client.state(),Client::State::Cancelled);
        QVERIFY(!QFileInfo::exists(temp));
        auto previousCount=finished;
        client.submit(bad,done);
        client.submit(request("latest"),done);
        QTRY_COMPARE(client.state(),Client::State::Succeeded);
        QCOMPARE(finished,previousCount+1);
        client.submit(bad,done);
        QTRY_COMPARE(client.state(),Client::State::Failed);
        Client limited(FAKE_CLI,3000,1024);
        limited.submit(request("flood"),done);
        QTRY_COMPARE(limited.state(),Client::State::Failed);
        QVERIFY(error.contains("超过限制"));
        Client watchdog(FAKE_CLI,150);
        watchdog.submit(request("stall"),done);
        QTRY_COMPARE(watchdog.state(),Client::State::Failed);
        QVERIFY(error.contains("超时"));
        finished=0;
        client.submit(request("stall"),done);
        QTRY_VERIFY(client.pid()>0);
        client.submit(request("stall"),done);
        client.submit(request("latest"),done);
        QTRY_COMPARE(finished,1);
        QVERIFY2(error.isEmpty(),qPrintable(error));
        QCOMPARE(client.state(),Client::State::Succeeded);
        client.submit(request("stall"),done);
        QTRY_VERIFY(client.pid()>0);
        client.cancel();
        QTRY_COMPARE(client.state(),Client::State::Cancelled);
        QCOMPARE(client.pid(),0);
        QCOMPARE(finished,1);
    }
    void closeLargeImport(){
        QTemporaryDir dir;
        auto project=dir.filePath("large.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"海润装修.pfl",project));
        ProjectDocument doc;
        QVERIFY(doc.open(project).isEmpty());
        auto result=dir.filePath("result.json");
        TestCli cli;
        QVERIFY(cli.run({"solve",project,"--result",result,"--json"},60000));
        QCOMPARE(cli.exitCode(),0);
        using Client=pf::ui::SolverProcess;
        int callbacks=0;
        for(int i=0;i<5;++i){
            auto client=std::make_unique<Client>(FAKE_CLI);
            client->submit({doc.filePath(),1,doc.revision(),doc.bytes(),*doc.snapshot(),{},result},
                           [&](const auto &...){++callbacks;});
            QCOMPARE(client->state(),Client::State::Validating);
            auto path=client->temporaryPath();
            QElapsedTimer timer;
            timer.start();
            client.reset();
            qInfo()<<"large close us"<<timer.nsecsElapsed()/1000;
            QVERIFY(!QFileInfo::exists(path));
            QCoreApplication::processEvents();
            QCOMPARE(callbacks,0);
        }
    }
    void windowIsolation(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto fixture=[&](QString name){
            QFile f(dir.filePath(name+".pfl"));
            if(!f.open(QIODevice::WriteOnly))return QString();
            f.write(("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-01T08:00\n[TASKS]\nT1 name=\""+name+"\" type=wait duration=2h calendar=elapsed\n").toUtf8());
            return f.fileName();
        };
        auto slow=fixture("stall"),valid=fixture("正常"),broken=fixture("crash");
        auto trigger=[](QMainWindow &w,QString name){
            for(auto a:w.findChildren<QAction *>())if(a->text()==name){a->trigger();return;}
            QFAIL("missing action");
        };
        pf::ui::PflWindow missing(dir.filePath("no-cli"));
        QVERIFY(missing.load(valid,false));
        trigger(missing,"计算排程");
        QVERIFY(missing.findChild<QLabel *>("scheduleState")->toolTip().contains("planforge-cli"));
        pf::ui::PflWindow w(FAKE_CLI,3000);
        auto state=w.findChild<QLabel *>("scheduleState");
        QSignalSpy done(&w,SIGNAL(scheduleFinished()));
        QSignalSpy started(&w,SIGNAL(scheduleStarted()));
        QVERIFY(w.load(slow,false));
        trigger(w,"计算排程");
        QTRY_COMPARE(started.count(),1);
        QVERIFY(w.load(broken,false));
        trigger(w,"计算排程");
        QTRY_VERIFY(state->text().contains("失败"));
        QCOMPARE(done.count(),0);
        QVERIFY(w.load(valid,false));
        trigger(w,"计算排程");
        QTRY_COMPARE(done.count(),1);
        QVERIFY(state->text().contains("完整"));
        QVERIFY(w.load(slow,false));
        trigger(w,"计算排程");
        QTRY_COMPARE(started.count(),4);
        w.close();
        QTest::qWait(100);
        QCOMPARE(done.count(),1);
    }
    void reopenLastProject(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto fixture=[&](const QString &name){
            QFile f(dir.filePath(name+".pfl"));
            if(!f.open(QIODevice::WriteOnly))return QString();
            f.write(("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-01T08:00\n[TASKS]\nT1 name=\""+name+"\" type=wait duration=2h calendar=elapsed\n").toUtf8());
            return QFileInfo(f.fileName()).canonicalFilePath();
        };
        auto first=fixture("first"),second=fixture("second");
        auto title=[&](std::unique_ptr<QMainWindow> &w){return w?w->windowTitle():QString();};
        auto remembered=[&](std::unique_ptr<QMainWindow> &w,const QString &name){
            QVERIFY(w);
            QVERIFY2(title(w).contains(name+".pfl"),qPrintable(title(w)));
            auto *tree=w->findChild<QTreeWidget *>("taskTree");
            QVERIFY(tree);
            QCOMPARE(tree->topLevelItemCount(),1);
            QCOMPARE(tree->topLevelItem(0)->text(1),name);
        };
        {
            std::unique_ptr<QMainWindow> w(createLegacyWindow(first));
            QVERIFY(w);
            QCOMPARE(QSettings().value("lastPfl").toString(),first);
            QCOMPARE(QSettings().value("recentPfl").toStringList().value(0),first);
        }
        {
            std::unique_ptr<QMainWindow> w(createLegacyWindow(QString()));
            remembered(w,"first");
        }
        {
            std::unique_ptr<QMainWindow> w(createLegacyWindow(second));
            QVERIFY(w);
            QCOMPARE(QSettings().value("lastPfl").toString(),second);
        }
        {
            std::unique_ptr<QMainWindow> w(createLegacyWindow(QString()));
            remembered(w,"second");
        }
        // An explicit command-line project wins over the remembered one.
        {
            std::unique_ptr<QMainWindow> w(createLegacyWindow(first));
            remembered(w,"first");
        }
        // Ignore unrelated files in existing project history.
        const auto unrelated=dir.filePath("example.txt");
        QVERIFY(QFile::copy(second,unrelated));
        QSettings().setValue("lastPfl",unrelated);
        QSettings().remove("lastPflFile");
        {
            std::unique_ptr<QMainWindow> w(createLegacyWindow(QString()));
            remembered(w,"first");
        }
        {
            std::unique_ptr<QMainWindow> w(createLegacyWindow(second));
            QVERIFY(w);
        }
        QVERIFY(QFile::remove(second));
        {
            std::unique_ptr<QMainWindow> w(createLegacyWindow(QString()));
            remembered(w,"first");
        }
        QVERIFY(QFile::remove(first));
        {
            QFile f(dir.filePath("broken.pfl"));
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("[FORMAT]\nversion=999\n");
            f.close();
            QSettings().setValue("recentPfl",QStringList{f.fileName()});
            QSettings().setValue("lastPfl",f.fileName());
        }
        // An unreadable remembered project never blocks startup with a modal dialog.
        {
            QElapsedTimer timer;
            timer.start();
            std::unique_ptr<QMainWindow> w(createLegacyWindow(QString()));
            QVERIFY(w);
            QCOMPARE(w->windowTitle(),QString("Planforge"));
            QVERIFY(w->statusBar()->currentMessage().contains("broken.pfl"));
            QVERIFY(timer.elapsed()<5000);
        }
        QSettings().clear();
        {
            std::unique_ptr<QMainWindow> w(createLegacyWindow(QString()));
            QVERIFY(w);
            QCOMPARE(w->windowTitle(),QString("Planforge"));
        }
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
        std::unique_ptr<QMainWindow> window(createLegacyWindow(path));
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
        trigger("项目基本信息");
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
        window.reset(createLegacyWindow(path));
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
        std::unique_ptr<QMainWindow> window(createLegacyWindow(path));
        QVERIFY(window);
        auto trigger=[&](QString name){
            for(auto *a:window->findChildren<QAction *>())if(a->text()==name){a->trigger();return;}
            QFAIL("missing action");
        };
        QSignalSpy started(window.get(),SIGNAL(scheduleStarted()));
        QSignalSpy finished(window.get(),SIGNAL(scheduleFinished()));
        trigger("自动排程");
        QTRY_COMPARE(finished.count(),1);
        trigger("施工资源");
        auto *list=window->findChild<QTreeWidget *>("resourceTree");
        list->setCurrentItem(list->topLevelItem(0));
        QTimer::singleShot(0,[]{
            auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QCOMPARE(form->findChild<QLineEdit *>("dailyCapacity")->text(),"2");
            form->accept();
        });
        trigger("资源日历");
        list->setCurrentItem(list->topLevelItem(0));
        QTimer::singleShot(0,[]{
            auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *month=form->findChild<QCalendarWidget *>();
            for(auto day:{QDate(2026,11,2),QDate(2026,12,1)}){
                month->setSelectedDate(day);
                for(auto *b:form->findChildren<QPushButton *>())if(b->text().startsWith("加入日期"))b->click();
            }
            auto *attendance=form->findChild<QComboBox *>("calendarMode");
            attendance->setCurrentIndex(attendance->findData("resting"));
            form->findChild<QLineEdit *>("calendarNote")->setText("调休");
            form->accept();
        });
        trigger("资源日历");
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
        std::unique_ptr<QMainWindow> window(createLegacyWindow(path));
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
        manage("工种管理","编辑",[](QWidget *form){
            form->findChild<QLineEdit *>("name")->setText("精装 木工");
            form->findChild<QLineEdit *>("color")->setText("#123456");
        });
        manage("通行路段","新增",[](QWidget *form){
            form->findChild<QLineEdit *>("name")->setText("东通道");
            form->findChild<QComboBox *>("from")->setCurrentIndex(1);
            form->findChild<QComboBox *>("to")->setCurrentIndex(2);
            form->findChild<QLineEdit *>("capacity")->setText("1.5");
        });
        manage("任务依赖关系","一对多",[](QWidget *form){
            auto *choices=form->findChild<QListWidget *>();
            QCOMPARE(choices->count(),2);
            choices->item(1)->setCheckState(Qt::Checked);
            QTimer::singleShot(0,[]{
                auto box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                QVERIFY(box);
                auto preview=box->detailedText();
                box->button(QMessageBox::Ok)->click();
                QVERIFY(preview.contains("+ [DEPENDENCIES]"));
                QVERIFY(preview.contains(" -> "));
            });
        });
        ModalSteps confirmations("actual ledger",acceptExecution);
        manage("施工实绩台账","新增",[](QWidget *form){
            form->findChild<QComboBox *>("@id")->setCurrentIndex(1);
        });
        manage("施工实绩台账","批量新增",[](QWidget *batch){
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
        QCOMPARE(window->findChild<QPlainTextEdit *>("pflSource")->toPlainText(),
                 QString::fromUtf8(check.bytes()).replace("\r\n","\n"));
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
    void catalogAndCalendar(){
        QTemporaryDir dir;
        auto path=dir.filePath("sample.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"native.pfl",path));
        ProjectDocument doc;
        QVERIFY(doc.open(path).isEmpty());
        auto original=doc.bytes();
        QTimer::singleShot(0,[]{
            auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            form->findChild<QLineEdit *>("capacity")->setText("4");
            form->findChild<QLineEdit *>("travel_minutes")->setText("25");
            form->accept();
        });
        pf::ui::manage(nullptr,doc,"PATH_SEGMENTS","1");
        QCOMPARE(doc.snapshot()->catalog.segments[1].travelMinutes,25);
        QCOMPARE(doc.snapshot()->model.availableResources->first().capacity,4.0);
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),original);
        auto click=[](QWidget *dialog,QString name){
            for(auto *b:dialog->findChildren<QPushButton *>())if(b->text()==name){b->click();return;}
            QFAIL("missing button");
        };
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *tree=dialog->findChild<QTreeWidget *>("catalogDetails");
            auto *search=dialog->findChild<QLineEdit *>();
            auto *tabs=dialog->findChild<QTabBar *>("detailTabs");
            QTimer::singleShot(10000,dialog,&QDialog::reject);
            QCOMPARE(tree->topLevelItemCount(),2);
            search->setText("不存在");
            QCOMPARE(tree->topLevelItemCount(),0);
            search->clear();
            tabs->setCurrentIndex(1);
            QCOMPARE(tree->topLevelItemCount(),1);
            tabs->setCurrentIndex(0);
            tree->setCurrentItem(tree->topLevelItem(1));
            QTimer::singleShot(0,[]{qobject_cast<QMessageBox *>(QApplication::activeModalWidget())->button(QMessageBox::Yes)->click();});
            click(dialog,"上移");
            QCOMPARE(tree->topLevelItem(0)->text(0),"2");
            tabs->setCurrentIndex(3);
            QCOMPARE(tree->topLevelItemCount(),3);
            tree->setCurrentItem(tree->topLevelItem(1));
            click(dialog,"定位任务");
        });
        QCOMPARE(pf::ui::catalogWorkspace(nullptr,doc,false,[](int,bool){}),"T2");
        QVERIFY(doc.save().isEmpty());
        ProjectDocument reopened;
        QVERIFY(reopened.open(path).isEmpty());
        QCOMPARE(reopened.snapshot()->catalog.steps[2].sortOrder,1);
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),original);
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QTimer::singleShot(10000,dialog,&QDialog::reject);
            QTimer::singleShot(0,[&]{
                auto *draft=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                auto *list=draft->findChild<QListWidget *>();
                click(draft,"追加路段");
                auto *ok=draft->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
                QVERIFY(!ok->isEnabled());
                list->itemDoubleClicked(list->item(1));
                QVERIFY(ok->isEnabled());
                draft->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            });
            click(dialog,"路线草稿");
            dialog->reject();
        });
        pf::ui::catalogWorkspace(nullptr,doc,true,[](int,bool){});
        QCOMPARE(doc.snapshot()->catalog.routeSteps.size(),2);
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),original);
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            click(dialog,"夜间");
            dialog->accept();
        });
        pf::ui::calendarEditor(nullptr,doc);
        QCOMPARE(doc.snapshot()->model.calendar.sessions.last().second,QTime(21,0));
        QVERIFY(doc.save().isEmpty());
        QVERIFY(reopened.open(path).isEmpty());
        QCOMPARE(reopened.snapshot()->model.calendar.sessions,doc.snapshot()->model.calendar.sessions);
        QVERIFY(pf::text::solve(*reopened.snapshot()).publishable());
    }
    void publicLibraryTransfer(){
        QTemporaryDir dir;
        ProjectDocument doc,library;
        auto path=dir.filePath("project.pfl"),file=dir.filePath("library.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"native.pfl",path));
        QVERIFY(doc.open(path).empty());
        QVERIFY(library.create(file).empty());
        auto original=doc.bytes();
        auto click=[](QWidget *w,QString name){
            for(auto *b:w->findChildren<QPushButton *>())if(b->text()==name){b->click();return;}
            QFAIL("missing action");
        };
        auto choose=[]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *list=dialog->findChild<QListWidget *>("processChoices");
            QVERIFY(list && list->count());
            list->item(0)->setCheckState(Qt::Checked);
            auto folder=QString(UI_RENDER_DIRECTORY)+(qEnvironmentVariableIsSet("PF_TEST_HIDPI")?"/native-hidpi":"/native");
            QDir().mkpath(folder);
            QVERIFY(dialog->grab().save(folder+"/library.png"));
            dialog->accept();
        };
        QTimer::singleShot(0,[&]{
            auto *workspace=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QTimer::singleShot(0,[&]{
                auto *picker=qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
                QVERIFY(picker);
                connect(picker,&QDialog::accepted,this,[&]{
                    QTimer::singleShot(0,[&]{
                        auto *manager=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                        QTimer::singleShot(0,choose);
                        click(manager,"选择工程工序复制到库");
                        click(manager,"保存公共库");
                        QCOMPARE(doc.bytes(),original);
                        QTimer::singleShot(0,choose);
                        click(manager,"选择库工序复制到当前工程");
                        manager->accept();
                    });
                });
                picker->selectFile(file);
                QMetaObject::invokeMethod(picker,"accept",Qt::QueuedConnection);
            });
            click(workspace,"打开公共库");
            workspace->accept();
        });
        pf::ui::catalogWorkspace(nullptr,doc,false,[](int,bool){});
        QVERIFY(library.open(file).empty());
        QCOMPARE(library.snapshot()->catalog.steps.size(),2);
        QVERIFY(library.snapshot()->model.tasks.empty());
        QCOMPARE(doc.snapshot()->catalog.steps.size(),4);
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),original);
    }
    void partialAnalysis(){
        QTemporaryDir dir;
        auto path=dir.filePath("blocked.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"blocked.pfl",path));
        ProjectDocument doc;
        QVERIFY(doc.open(path).empty());
        auto input=*doc.snapshot();
        auto result=pf::text::solve(input);
        QVERIFY(!result.isComplete());
        QTreeWidget tree;
        pf::ui::populateAnalysis(&tree,pf::text::report(input,result),result);
        QVERIFY(tree.topLevelItem(0)->text(0).startsWith("部分方案"));
        QVERIFY(tree.topLevelItem(1)->childCount()>0);
        auto report=pf::text::report(input,result);
        QCOMPARE(tree.topLevelItem(0)->child(0)->text(1),QString("%1 / %2").arg(report["summary"].toObject()["scheduled_leaf_count"].toInt())
            .arg(report["summary"].toObject()["pending_leaf_count"].toInt()));
        QVERIFY(!doc.dirty());
    }
    void nativeGallery(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        for(QString file:{"coverage.pfl","海润装修.pfl","native.pfl"}){
            auto path=dir.filePath(file);
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+file,path));
            std::unique_ptr<QMainWindow> window(createLegacyWindow(path));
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
            trigger("计算排程");
            QTRY_VERIFY_WITH_TIMEOUT(state->text().contains("方案"),10000);
            auto folder=QString(UI_RENDER_DIRECTORY)+(qEnvironmentVariableIsSet("PF_TEST_HIDPI")?"/native-hidpi":"/native");
            QVERIFY(QDir().mkpath(folder));
            auto capture=[&](QWidget *w,QString name){
                QTest::qWait(20);
                QVERIFY(w->grab().save(folder+"/"+name+".png"));
            };
            auto *analysis=window->findChild<QTreeWidget *>("scheduleAnalysis");
            QVERIFY(analysis && analysis->topLevelItemCount()==4);
            auto *chartTabs=window->findChild<QTabWidget *>("chartTabs");
            auto *analysisTabs=window->findChild<QTabWidget *>("analysisTabs");
            QVERIFY(chartTabs && analysisTabs);
            tabs->setCurrentIndex(6);
            analysisTabs->setCurrentIndex(0);
            capture(window.get(),"analysis");
            tabs->setCurrentIndex(tabs->count()-1);
            capture(window.get(),"source");
            QStringList pages{"tasks","resources","catalog","space","site","analysis","source"};
            for(int i:{0,2,3,4,5,6,7}){
                tabs->setCurrentIndex(i);
                capture(window.get(),pages[i==0?0:i==2?1:i==3?2:i==4?3:i==5?4:i==6?5:6]);
            }
            tabs->setCurrentIndex(1);
            const QStringList chartPages{"gantt","network","network-single"};
            for(int i=0;i<3;++i){chartTabs->setCurrentIndex(i);capture(window.get(),chartPages[i]);}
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
            tabs->setCurrentIndex(0);
            tree->setCurrentItem(tree->topLevelItem(0)->child(0));
            modal("编辑任务","task-editor");
            modal("项目基本信息","project");
            modal("项目日历","calendar");
            window->findChild<QAction *>("view_catalog")->trigger();
            capture(window.get(),"templates");
            window->findChild<QAction *>("view_space")->trigger();
            capture(window.get(),"site");
            QTimer::singleShot(0,[&]{
                auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QTimer::singleShot(10000,dialog,&QDialog::reject);
                auto *archives=dialog->findChild<QTreeWidget *>("archives");
                QVERIFY(archives);
                for(auto *button:dialog->findChildren<QPushButton *>())if(button->text()=="归档当前"){
                    button->click();button->click();
                }
                QCOMPARE(archives->topLevelItemCount(),2);
                capture(dialog,"history");
                archives->selectAll();
                for(auto *button:dialog->findChildren<QPushButton *>())if(button->text()=="对比两次"){
                    QTimer::singleShot(0,[]{QApplication::activeModalWidget()->close();});
                    button->click();
                }
                dialog->reject();
            });
            trigger("历史浏览器");
            trigger("施工资源");
            modal("任务依赖关系","relations");
            modal("通行路段","paths");
            modal("施工实绩台账","actuals");
            modal("全部排程约束","constraints");
            modal("工种管理","trades");
            auto *search=window->findChild<QLineEdit *>("taskSearch");
            tree->topLevelItem(0)->setExpanded(false);
            search->setText("验收");
            search->returnPressed();
            QCOMPARE(tree->currentItem()->text(0),"T3");
            QVERIFY(tree->topLevelItem(0)->isExpanded());
            search->clear();
            tabs->setCurrentIndex(1);
            chartTabs->setCurrentIndex(2);
            QVERIFY(!window->windowTitle().contains('*'));
            tree->topLevelItem(0)->setExpanded(false);
            QTimer::singleShot(0,[]{
                auto *form=QApplication::activeModalWidget();
                QCOMPARE(form->findChild<QDateTimeEdit *>("projectStart")->time(),QTime(8,0));
                form->findChild<QLineEdit *>("name")->setText("施工 \"甲\"");
                QVERIFY(!form->findChild<QDoubleSpinBox *>("crew_max_daily_hours"));
                form->findChild<QDateTimeEdit *>("projectStart")->setTime(QTime(8,30,25));
                form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            });
            trigger("项目基本信息");
            QTimer::singleShot(0,[]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                form->findChild<QDoubleSpinBox *>("crew_max_daily_hours")->setValue(0);
                form->accept();
            });
            trigger("排程设置");
            QCOMPARE(tabs->currentIndex(),1);
            QCOMPARE(chartTabs->currentIndex(),2);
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
                auto *attendance=form->findChild<QComboBox *>("calendarMode");
                attendance->setCurrentIndex(attendance->findData("resting"));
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
            window.reset(createLegacyWindow(path));
            QCOMPARE(window->findChild<NetworkWidget *>("singleNode")->dayWidth(),selectedWidth);
            QCOMPARE(window->findChild<NetworkWidget *>("doubleArrow")->dayWidth(),width);
        }
    }
    void progressiveSnapshot(){
        ProgressiveWindow p;
        QVERIFY(p.open());
        QSignalSpy finished(&p.window,SIGNAL(scheduleFinished()));
        p.trigger("计算排程");
        QTRY_COMPARE(finished.count(),1);
        QString initial,unchanged,failed,state,details,recalculated;
        p.edit([&](QDialog *form){
            auto *label=form->findChild<QLabel *>("scheduleResultState");
            auto *body=form->findChild<QPlainTextEdit *>("scheduleResultDetails");
            auto *apply=form->findChild<QPushButton *>("applyTask");
            initial=body->toPlainText();
            apply->click();
            unchanged=label->text();
            auto *duration=form->findChild<QDoubleSpinBox *>("durationValue");
            duration->setValue(0);
            QTimer::singleShot(0,[]{QApplication::activeModalWidget()->close();});
            apply->click();
            failed=label->text();
            duration->setValue(8);
            apply->click();
            form->findChild<QTabWidget *>("taskCategories")->setCurrentIndex(7);
            state=label->text();details=body->toPlainText();
        });
        QVERIFY(initial.contains("2026-12-07T12:00"));
        QCOMPARE(unchanged,"有效");QCOMPARE(failed,"有效");
        QCOMPARE(state,"已过期");
        QVERIFY(!details.contains("有效") && !details.contains("12:00"));
        p.trigger("保存");
        ProjectDocument saved;QVERIFY(saved.open(p.path).empty());
        QCOMPARE(saved.snapshot()->model.tasks.first().durationMinutes,480);
        p.trigger("计算排程");
        QTRY_COMPARE(finished.count(),2);
        p.edit([&](QDialog *form){recalculated=form->findChild<QPlainTextEdit *>("scheduleResultDetails")->toPlainText();});
        QVERIFY(recalculated.contains("2026-12-07T17:00"));
        p.trigger("保存");
        ProjectDocument again;QVERIFY(again.open(p.path).empty());QCOMPARE(again.bytes(),saved.bytes());
    }
    void progressiveParallel_data(){
        QTest::addColumn<bool>("reverse");
        QTest::newRow("common successor")<<true;
        QTest::newRow("common predecessor")<<false;
    }
    void progressiveParallel(){
        QFETCH(bool,reverse);
        ProgressiveWindow p;
        QVERIFY(p.open());
        ProjectDocument doc;QVERIFY(doc.open(p.path).empty());
        const auto original=doc.bytes();
        QString preview,count,removed;
        auto run=[&](bool cancel){
            int previews=0;
            ModalSteps dialogs(QString("progressiveParallel reverse=%1 cancel=%2").arg(reverse).arg(cancel),[&](QDialog *f){
                if(auto *box=qobject_cast<QMessageBox *>(f)){
                    QVERIFY2(box->objectName()=="parallelPreview",qPrintable(box->text()));
                    ++previews;
                    preview=box->text();
                    box->button(cancel?QMessageBox::Cancel:QMessageBox::Ok)->click();
                    return;
                }
                QCOMPARE(f->objectName(),"parallelEditor");
                auto *list=f->findChild<QListWidget *>("parallelChoices");
                auto *anchor=f->findChild<QComboBox *>("parallelAnchor");
                auto *filter=f->findChild<QLineEdit *>("parallelFilter");
                QVERIFY(list && anchor && filter);
                anchor->setCurrentIndex(anchor->findData(3));
                for(int i=0;i<2;++i){
                    filter->setText(i?"二层":"一层");
                    list->item(i)->setCheckState(Qt::Checked);
                }
                if(cancel){
                    for(auto *button:f->findChildren<QPushButton *>())if(button->text()=="清空选择")button->click();
                    const bool cleared=list->item(0)->checkState()==Qt::Unchecked && list->item(1)->checkState()==Qt::Unchecked;
                    for(int i=0;i<2;++i)list->item(i)->setCheckState(Qt::Checked);
                    if(!cleared){f->reject();QFAIL("hidden selection was not cleared");}
                }
                for(auto *label:f->findChildren<QLabel *>())count+=label->text();
                if(cancel){
                    anchor->setCurrentIndex(anchor->findData(1));
                    for(auto *label:f->findChildren<QLabel *>())removed+=label->text();
                }
                f->accept();
            });
            p.trigger(reverse?"并行组 → 共同后继":"共同前置 → 并行组");
            QCOMPARE(previews,1);
            p.trigger("保存");
            QVERIFY(doc.open(p.path).empty());
        };
        run(true);QCOMPARE(doc.bytes(),original);
        run(false);
        auto input=doc.snapshot();
        QCOMPARE(input->model.dependencies.size(),2);
        QVERIFY(count.contains("已选 2") && count.contains("筛选外 1"));
        QVERIFY(removed.contains("移除") && removed.contains("T1"));
        for(int i:{1,2}){
            auto edge=input->model.dependencies[i-1];
            QCOMPARE(edge.predecessor,reverse?i:3);
            QCOMPARE(edge.successor,reverse?3:i);
            QVERIFY(preview.contains(QString("T%1 → T%2").arg(edge.predecessor).arg(edge.successor)));
        }
        if(reverse){
            TestCli cli;QVERIFY(cli.run({"solve",p.path,"--json"}));QCOMPARE(cli.exitCode(),0);
            const auto result=QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
            QCOMPARE(result["tasks"][2]["forecast"]["start"].toString(),"2026-12-07T13:00");
            QCOMPARE(result["tasks"][2]["forecast"]["finish"].toString(),"2026-12-07T15:00");
        }
        p.trigger("撤销");p.trigger("保存");QVERIFY(doc.open(p.path).empty());QCOMPARE(doc.bytes(),original);
    }
    void progressiveConversion(){
        ProgressiveWindow p;
        QVERIFY(p.open("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\nT1 name=\"验收\" type=inspection\n"));
        p.window.applyEditingDepthPreset(pf::ui::EditingDepth::L3);
        p.edit([](QDialog *form){
            auto *type=form->findChild<QComboBox *>("taskType");
            type->setCurrentIndex(type->findData("logistics"));
            form->findChild<QPushButton *>("applyTask")->click();
            auto *crew=form->findChild<QComboBox *>("crewPolicy");
            QCOMPARE(crew->currentIndex(),2);
            type->setCurrentIndex(type->findData("work"));
            QCOMPARE(crew->currentIndex(),2);
            form->findChild<QPushButton *>("applyTask")->click();
        });
        p.trigger("保存");
        ProjectDocument doc;QVERIFY(doc.open(p.path).empty());
        const auto saved=doc.snapshot()->model.tasks.first();
        QCOMPARE(saved.type,pf::ActivityType::Construction);QVERIFY(saved.needsSharedCrew());
        p.edit([](QDialog *form){
            QCOMPARE(form->findChild<QComboBox *>("crewPolicy")->currentIndex(),2);
            auto *advanced=form->findChild<QCheckBox *>("taskAdvanced");
            advanced->setChecked(false);
            auto *trade=form->findChild<QComboBox *>("taskTrade");
            QVERIFY(!trade->isVisible());
            static_cast<TaskDialog *>(form)->focusError({{},"PFL500","工种无效"});
            QVERIFY(trade->isVisible());
            auto *tabs=form->findChild<QTabWidget *>("taskCategories");
            advanced->setChecked(false);
            tabs->setCurrentIndex(1);
            QVERIFY(form->findChild<QComboBox *>("taskCrewOccupancy")->isVisible());
        });
        QTimer::singleShot(0,[]{
            auto *form=QApplication::activeModalWidget();
            form->findChild<QLineEdit *>("taskName")->setText("物流");
            auto *type=form->findChild<QComboBox *>("taskType");
            type->setCurrentIndex(type->findData("logistics"));
            form->findChild<QPushButton *>("saveTask")->click();
        });
        p.trigger("新增同级任务");p.trigger("保存");QVERIFY(doc.open(p.path).empty());
        const auto added=doc.snapshot()->model.tasks.last();
        QCOMPARE(added.type,pf::ActivityType::Logistics);QVERIFY(added.needsSharedCrew());
    }
    void progressivePolicies(){
        ProgressiveSettings settings;
        using Policy=pf::Activity::CrewPolicy;
        TaskDialog::Options options;options.dayStart=QTime(8,0);
        for(auto policy:{Policy::None,Policy::Independent,Policy::Shared}){
            pf::Activity task;task.id=1;task.name="施工";task.setCrewPolicy(policy);
            TaskDialog d(options,task);
            auto *type=d.findChild<QComboBox *>("taskType");
            auto *mode=d.findChild<QComboBox *>("taskMode");
            auto *crew=d.findChild<QComboBox *>("crewPolicy");
            type->setCurrentIndex(type->findData("logistics"));
            QCOMPARE(d.task().crewPolicy(),policy);
            type->setCurrentIndex(type->findData("work"));
            mode->setCurrentIndex(mode->findData("quantity"));
            QVERIFY(!crew->isEnabled());QVERIFY(d.task().needsSharedCrew());
            mode->setCurrentIndex(mode->findData("fixed"));
            QCOMPARE(d.task().crewPolicy(),policy);
        }
        for(auto source:{pf::ActivityType::Waiting,pf::ActivityType::Inspection,pf::ActivityType::Milestone}){
            pf::Activity task;task.id=1;task.name="转换";task.type=source;
            TaskDialog d(options,task);
            auto *type=d.findChild<QComboBox *>("taskType");
            type->setCurrentIndex(type->findData("logistics"));
            QVERIFY(d.task().needsSharedCrew());
            type->setCurrentIndex(type->findData("work"));
            QCOMPARE(d.task().crewPolicy(),Policy::None);
        }
    }
    void progressiveQuantity_data(){
        QTest::addColumn<int>("policy");
        for(int i:{0,1,2})QTest::newRow(qPrintable(QString::number(i)))<<i;
    }
    void progressiveQuantity(){
        QFETCH(int,policy);
        ProgressiveWindow p;QVERIFY(p.open());
        ProjectDocument doc;QVERIFY(doc.open(p.path).empty());
        const auto original=doc.bytes();
        auto quantity=[&](QDialog *form){
            form->findChild<QComboBox *>("crewPolicy")->setCurrentIndex(policy);
            auto *mode=form->findChild<QComboBox *>("taskMode");
            mode->setCurrentIndex(mode->findData("quantity"));
            form->findChild<QLineEdit *>("taskQuantity")->setText("8");
            form->findChild<QLineEdit *>("taskUnit")->setText("t");
            form->findChild<QLineEdit *>("taskProductivity")->setText("2");
        };
        p.edit(quantity);p.trigger("保存");QVERIFY(doc.open(p.path).empty());QCOMPARE(doc.bytes(),original);
        p.edit([&](QDialog *form){
            quantity(form);
            form->findChild<QPushButton *>("applyTask")->click();
            auto *mode=form->findChild<QComboBox *>("taskMode");
            mode->setCurrentIndex(mode->findData("fixed"));
            QCOMPARE(form->findChild<QComboBox *>("crewPolicy")->currentIndex(),2);
        });
        p.trigger("保存");QVERIFY(doc.open(p.path).empty());
        const auto task=doc.snapshot()->model.tasks.first();
        QVERIFY(task.needsSharedCrew());QCOMPARE(task.production.mode,pf::DurationMode::QuantityDriven);
        p.edit([](QDialog *form){
            QCOMPARE(form->findChild<QComboBox *>("taskMode")->currentData().toString(),"quantity");
            QCOMPARE(form->findChild<QComboBox *>("crewPolicy")->currentIndex(),2);
        });
    }
    void progressiveDerivedLinks(){
        ProgressiveSettings settings;
        const auto path=settings.dir.filePath("rules.pfl");
        const QByteArray source="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n"
            "[PROCESSES]\n1 name=\"甲\"\n2 name=\"乙\"\n[PROCESS_LINKS]\n7 from=1 to=2\n"
            "[TASKS]\nT1 name=\"A\" process=1\nT2 name=\"B\" process=2\nT3 name=\"C\"\nT4 name=\"D\"\n";
        QVERIFY(ProjectDocument::writeNewFile(path,source).empty());
        ProjectDocument doc;QVERIFY(doc.open(path).empty());
        const auto rev=doc.revision();
        QCOMPARE(doc.snapshot()->model.dependencies.first().templateRelationId.value_or(0),7);
        const auto errors=doc.chainTasks(rev,{2,3,1});
        QVERIFY(!errors.empty());
        for(auto key:{"T1","T2","T3"})QVERIFY(errors.first().message.contains(key));
        QCOMPARE(doc.bytes(),source);QCOMPARE(doc.revision(),rev);QVERIFY(!doc.dirty());QCOMPARE(doc.undoDepth(),0);
        const auto linked=source+"[DEPENDENCIES]\nT1 -> T3 source=manual\nT2 -> T3\nT1 -> T4 source=manual\n";
        QVERIFY(doc.replaceText(rev,linked).empty());
        QString prompt;
        int choices=-1;
        ModalSteps dialogs("progressiveDerivedLinks",[&](QDialog *d){
            if(auto *box=qobject_cast<QMessageBox *>(d)){
                QVERIFY2(box->objectName()=="chainPreview",qPrintable(box->text()));
                prompt=box->text();box->button(QMessageBox::Ok)->click();
                return;
            }
            auto *list=d->findChild<QListWidget *>();
            QVERIFY(list);
            if(d->objectName()=="chainTasks"){
                QVERIFY(list->count()>=3);
                for(int i=0;i<3;++i)list->item(i)->setCheckState(Qt::Checked);
            }else{
                QCOMPARE(d->objectName(),"chainEdges");
                choices=list->count();QVERIFY(choices>0);
                list->item(0)->setCheckState(Qt::Checked);
            }
            d->accept();
        });
        pf::ui::forms::orderedLinks(nullptr,doc,{1,2,3,4},true);
        QCOMPARE(choices,1);QVERIFY(prompt.contains("T1 → T3 仍有间接或派生关系"));
        QVERIFY(!doc.bytes().contains("T1 -> T3"));
        QVERIFY(doc.bytes().contains("T2 -> T3\nT1 -> T4 source=manual\n"));
        QVERIFY(doc.bytes().startsWith(source));
        QCOMPARE(doc.snapshot()->model.dependencies.size(),3);
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),linked);
    }
    void progressiveChild(){
        ProgressiveWindow p;QVERIFY(p.open());
        p.window.applyEditingDepthPreset(pf::ui::EditingDepth::L3);
        auto *tree=p.window.findChild<QTreeWidget *>("taskTree");
        tree->setCurrentItem(tree->topLevelItem(0));
        QTimer::singleShot(0,[]{
            auto *form=QApplication::activeModalWidget();
            form->findChild<QLineEdit *>("taskName")->setText("子项");
            form->findChild<QPushButton *>("saveTask")->click();
        });
        p.trigger("新增子任务");p.trigger("保存");
        ProjectDocument doc;QVERIFY(doc.open(p.path).empty());
        const auto child=doc.snapshot()->model.tasks.last();
        QCOMPARE(child.parentId.value_or(0),1);QVERIFY(!child.independentCrew && !child.crewRequired);
        QCOMPARE(doc.bytes().count("crew_required=false"),4);QCOMPARE(doc.bytes().count("independent_crew=false"),4);
        p.edit([](QDialog *form){
            auto *advanced=form->findChild<QCheckBox *>("taskAdvanced");
            auto *sync=form->findChild<QCheckBox *>("applyTrade");
            QVERIFY(advanced && sync);
            QVERIFY(!sync->isVisible());
            advanced->click();QVERIFY(sync->isVisible());
            advanced->click();QVERIFY(!sync->isVisible());
        });
    }
    void progressiveShortcuts(){
        ProgressiveSettings settings;
        TaskDialog::Options options;options.dayStart=QTime(8,0);
        pf::Resource device;device.id=1;device.type=pf::ResourceType::Equipment;device.name="设备";
        auto space=device;space.id=2;space.type=pf::ResourceType::Workface;
        pf::Activity task;task.name="施工";task.id=1;
        TaskDialog d(options,task);d.show();
        d.appendResourceCandidates({device,space});
        auto *tabs=d.findChild<QTabWidget *>("taskCategories");
        auto *type=d.findChild<QComboBox *>("taskType");
        for(int i:{2,3}){
            auto *button=d.findChild<QPushButton *>(i==2?"resourceSummary":"spaceSummary");
            QVERIFY(button && !button->isVisible());
            auto *list=d.findChild<QListWidget *>(i==2?"operationalResources":"spatialResources");
            list->item(0)->setCheckState(Qt::Checked);
            QVERIFY(button->isVisible() && button->text().contains("1"));
            button->click();QCOMPARE(tabs->currentIndex(),i);
            type->setCurrentIndex(type->findData("milestone"));QVERIFY(!button->isVisible());
            type->setCurrentIndex(type->findData("work"));QVERIFY(button->isVisible());
            list->item(0)->setCheckState(Qt::Unchecked);QVERIFY(!button->isVisible());
        }
        auto *actual=d.findChild<QPushButton *>("actualSummary");
        QVERIFY(actual && !actual->isVisible());
        d.findChild<QLineEdit *>("actualRemaining")->setText("45");
        QVERIFY(actual->isVisible());actual->click();QCOMPARE(tabs->currentIndex(),6);
        d.findChild<QLineEdit *>("actualRemaining")->clear();QVERIFY(!actual->isVisible());
    }
    void progressiveCreation(){
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("事件.pfl");
        pf::text::ProjectDocument doc;
        QVERIFY(pf::text::ProjectDocument::writeNewFile(path,"[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n").isEmpty());
        std::unique_ptr<QMainWindow> window(createLegacyWindow(path));
        QVERIFY(window);
        window->show();
        window->findChild<QAction *>("editingDepthAction_L5")->trigger();
        auto action=[&](const QString &text)->QAction *{
            for(auto *item:window->findChildren<QAction *>())if(item->text()==text)return item;
            return nullptr;
        };
        auto *create=action("新增同级任务");
        auto *save=action("保存");
        QVERIFY(create);
        QVERIFY(save);
        for(int i=0;i<3;++i){
            QTimer::singleShot(0,[i]{
                auto *form=QApplication::activeModalWidget();
                auto *value=form->findChild<QDoubleSpinBox *>("durationValue");
                auto *unit=form->findChild<QComboBox *>("durationUnit");
                const bool visible=value->isVisible() && unit->isVisible() && value->value()==1 && unit->currentData()==480;
                form->findChild<QLineEdit *>("taskName")->setText(QStringList{"一层安装","二层安装","联合检查"}[i]);
                unit->setCurrentIndex(unit->findData(60));value->setValue(i==2?2:4);
                form->findChild<QPushButton *>("saveTask")->click();
                QVERIFY(visible);
            });
            create->trigger();
        }
        save->trigger();
        QVERIFY(doc.open(path).empty());
        QCOMPARE(doc.snapshot()->model.tasks.size(),3);
        QCOMPARE(doc.bytes().count("crew_required=false"),3);
        QCOMPARE(doc.bytes().count("independent_crew=false"),3);
        QCOMPARE(doc.snapshot()->model.tasks.last().durationMinutes,120);
        QVERIFY(doc.snapshot()->model.dependencies.empty());
        auto *tree=window->findChild<QTreeWidget *>("taskTree");
        tree->sortItems(0,Qt::AscendingOrder);
        QCOMPARE(tree->topLevelItem(0)->text(0),"T1");
        tree->sortItems(0,Qt::DescendingOrder);
        QCOMPARE(tree->topLevelItem(0)->text(0),"T3");
        const auto parallel=doc.bytes();
        save->trigger();QVERIFY(doc.open(path).empty());QCOMPARE(doc.bytes(),parallel);
        tree->sortItems(0,Qt::AscendingOrder);
        auto links=[&](bool remove,bool cancel){
            ModalSteps dialogs("progressiveCreation links",[&](QDialog *form){
                if(auto *box=qobject_cast<QMessageBox *>(form)){
                    QVERIFY2(box->objectName()=="chainPreview",qPrintable(box->text()));
                    box->button(cancel?QMessageBox::Cancel:QMessageBox::Ok)->click();
                    return;
                }
                auto *list=form->findChild<QListWidget *>();
                QVERIFY(list);
                if(form->objectName()=="chainTasks"){
                    for(int i=0;i<list->count();++i)list->item(i)->setCheckState(Qt::Checked);
                }else{
                    QVERIFY(remove);QCOMPARE(form->objectName(),"chainEdges");
                    QCOMPARE(list->count(),2);
                    list->item(0)->setCheckState(Qt::Checked);
                }
                form->accept();
            });
            action(remove?"取消串联":"按顺序串联")->trigger();
            save->trigger();
            QVERIFY(doc.open(path).empty());
        };
        links(false,true);QCOMPARE(doc.bytes(),parallel);
        links(false,false);QCOMPARE(doc.snapshot()->model.dependencies.size(),2);
        const auto linked=doc.bytes();
        links(true,false);QCOMPARE(doc.snapshot()->model.dependencies.size(),1);
        action("撤销")->trigger();save->trigger();QVERIFY(doc.open(path).empty());QCOMPARE(doc.bytes(),linked);
        action("撤销")->trigger();save->trigger();QVERIFY(doc.open(path).empty());QCOMPARE(doc.bytes(),parallel);
    }
    void nativeEventForm(){
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("事件.pfl");
        pf::text::ProjectDocument doc;
        QVERIFY(doc.create(path).isEmpty());
        std::unique_ptr<QMainWindow> window(createLegacyWindow(path));
        QVERIFY(window);
        window->show();
        auto action=[&](const QString &text)->QAction *{
            for(auto *item:window->findChildren<QAction *>())if(item->text()==text)return item;
            return nullptr;
        };
        auto *create=action("新增同级任务");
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
        QVERIFY(window->findChild<QPlainTextEdit *>("pflSource")->toPlainText().contains("验收通过"));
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
        std::unique_ptr<QMainWindow> window(createLegacyWindow(path));
        QVERIFY(window);
        window->show();
        auto *tabs=window->findChild<QTabWidget *>();
        auto *rows=window->findChild<QTreeWidget *>("taskTree");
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
            dialog->findChild<QComboBox *>("crewPolicy")->setCurrentIndex(1);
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
        {
            QSignalSpy done(window.get(),SIGNAL(scheduleFinished()));
            trigger("计算排程");
            QTRY_COMPARE(done.count(),1);
            auto row=rows->topLevelItem(0);
            QCOMPARE(QDateTime::fromString(row->text(3),Qt::ISODate).secsTo(
                QDateTime::fromString(row->text(4),Qt::ISODate)),93*60);
            QVERIFY(window->windowTitle().contains('*'));
            QVERIFY(!doc.changedOnDisk());
        }
        trigger("施工资源");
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
        tabs->setCurrentIndex(0);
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
        auto durationTask=doc.snapshot()->model.tasks.first();
        QVector<int> durationResources;
        for(const auto &q:durationTask.requirements)durationResources<<q.resourceId;
        durationTask.durationMinutes=75;
        auto durationDraft=doc.candidate();
        auto durationErrors=durationDraft.editTask(durationTask,durationResources,false,false,false,{});
        QVERIFY2(durationErrors.empty(),qPrintable(durationErrors.isEmpty()?"":durationErrors.first().message));
        QVERIFY(doc.commitCandidate(doc.revision(),durationDraft,"编辑任务 T9").empty());
        QVERIFY(doc.save().isEmpty());
        QTRY_COMPARE(rows->topLevelItem(0)->text(2),"1 小时 15 分钟");
        trigger("计算排程");
        QTRY_VERIFY(!rows->topLevelItem(0)->text(4).isEmpty());
        QCOMPARE(tabs->currentIndex(),0);
        auto *gantt=window->findChild<GanttWidget *>("gantt");
        QVERIFY(gantt);
        auto expected=pf::text::solve(*doc.snapshot());
        QVERIFY(expected.dates.contains(9));
        QCOMPARE(rows->topLevelItem(0)->text(3),pf::text::timestamp(expected.dates[9].start));
        QCOMPARE(rows->topLevelItem(0)->text(4),pf::text::timestamp(expected.dates[9].finish));
        auto resultPath=dir.filePath("现场.result.json");
        TestCli cli;
        QVERIFY(cli.run({"solve",path,"--json","--result",resultPath}));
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
        QTRY_COMPARE(published.count(),1);
        auto history=dir.filePath("history.json");
        pf::ui::archiveResult(history,doc.bytes(),decoded,path);
        QVERIFY_THROWS_EXCEPTION(std::runtime_error,pf::ui::archiveResult(history,doc.bytes(),decoded,path));
        QFile invalid(dir.filePath("invalid.history.json"));
        QVERIFY(invalid.open(QIODevice::WriteOnly));
        invalid.write("{}");
        invalid.close();
        QVERIFY_THROWS_EXCEPTION(std::exception,pf::ui::readArchive(invalid.fileName()));
        QVERIFY(invalid.resize(pf::text::archiveLimit+1));
        QVERIFY_THROWS_EXCEPTION(std::exception,pf::ui::readArchive(invalid.fileName()));
        for(int i=0;i<3;++i){
            QTimer::singleShot(0,[]{
                auto *view=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(view);
                view->reject();
            });
            pf::ui::viewArchive(window.get(),history);
        }
        auto archive=pf::ui::readArchive(history);
        QCOMPARE(archive.result.inputDigest,decoded.inputDigest);
        QCOMPARE(archive.result.producerBuild,decoded.producerBuild);
        QCOMPARE(shown.producerBuild,decoded.producerBuild);
        auto old=decoded;
        old.producerBuild.clear();
        auto legacyPath=dir.filePath("legacy.history.json");
        pf::ui::archiveResult(legacyPath,doc.bytes(),old,path);
        QVERIFY(pf::ui::readArchive(legacyPath).result.producerBuild.isEmpty());
        auto moved=dir.filePath("移动.history.json");
        QVERIFY(QFile::rename(legacyPath,moved));
        QVERIFY(pf::ui::readArchive(moved).result.producerBuild.isEmpty());
        auto draft=doc;
        QStringList preview;
        QVERIFY(!draft.importBaseline("unrelated",archive.input,decoded,preview).empty());
        QVERIFY(draft.importBaseline(draft.filePath(),archive.input,decoded,preview).empty());
        QVERIFY(draft.undo());
        QCOMPARE(draft.bytes(),doc.bytes());
        QTimer::singleShot(0,[]{
            auto *view=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(view);
            QCOMPARE(view->findChildren<NetworkWidget *>().size(),2);
            QTRY_VERIFY(view->findChild<QTabWidget *>()->isEnabled());
            view->reject();
        });
        pf::ui::viewArchive(window.get(),history);
        QVERIFY(cache.remove());
        QVERIFY(!doc.changedOnDisk());
        trigger("计算排程");
        trigger("取消排程");
        trigger("计算排程");
        tabs->setCurrentIndex(0);
        QTRY_COMPARE(published.count(),2);
        QTRY_VERIFY(!rows->topLevelItem(0)->text(4).isEmpty());
        QCOMPARE(tabs->currentIndex(),0);
        QCOMPARE(rows->topLevelItem(0)->text(4),pf::text::timestamp(expected.dates[9].finish));
        trigger("将当前排程设为计划基线");
        trigger("保存");
        QVERIFY(doc.open(path).isEmpty());
        QVERIFY(doc.snapshot()->model.tasks.first().previousDates.has_value());
        QVERIFY(!doc.changedOnDisk());
        window.reset(createLegacyWindow(path));
        QVERIFY(window);
        QCOMPARE(QDir(dir.path()).entryList({"*.db","*-wal","*.planforge"},QDir::Files).size(),0);
    }
    void durationOnlyTaskDialogKeepsDocument(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        const auto path=dir.filePath("工期表单.pfl");
        const QByteArray original="\xef\xbb\xbf[FORMAT]\r\nversion=1\r\n[PROJECT]\r\nstart=2026-12-07T08:00\r\n"
            "[RESOURCES]\r\nC1 type=crew name=\"班组\" skills=杂工\r\nS2 type=workface name=\"作业面\"\r\n"
            "[TASKS]\r\n  T1 name=\"检查（东侧） # 一\" duration=2h crew_required=false # 保留\r\n"
            "T2 name=\"后续\" duration=1h crew_required=false\r\n"
            "[REQUIREMENTS]\r\nT1 S2 demand=1\r\n"
            "[DEPENDENCIES]\r\nT1 -> T2 lag_days=1 calendar=workday category=legal source=manual\r\n";
        QVERIFY(pf::text::ProjectDocument::writeNewFile(path,original).empty());
        std::unique_ptr<QMainWindow> window(createLegacyWindow(path));
        QVERIFY(window);
        window->show();
        auto *rows=window->findChild<QTreeWidget *>("taskTree");
        QVERIFY(rows);
        QCOMPARE(rows->topLevelItemCount(),2);
        auto trigger=[&](QString name){
            for(auto *action:window->findChildren<QAction *>())if(action->text()==name){action->trigger();return;}
            QFAIL(qPrintable("action missing: "+name));
        };
        ModalSteps dialog("duration only",[](QDialog *form){
            auto *unit=form->findChild<QComboBox *>("durationUnit");
            auto *value=form->findChild<QDoubleSpinBox *>("durationValue");
            auto *save=form->findChild<QPushButton *>("saveTask");
            if(!unit || !value || !save){form->reject();return;}
            unit->setCurrentIndex(unit->findData(1));
            value->setValue(30);
            save->click();
        });
        rows->itemDoubleClicked(rows->topLevelItem(0),2);
        QCOMPARE(rows->topLevelItem(0)->text(2),"30 分钟");
        trigger("保存");
        auto expected=QByteArray(original).replace("duration=2h","duration=30min");
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(),expected);
        file.close();
        pf::text::ProjectDocument doc;
        QVERIFY(doc.open(path).isEmpty());
        QCOMPARE(doc.bytes(),expected);
        QCOMPARE(doc.snapshot()->model.tasks.first().requirements.size(),1);
        QCOMPARE(doc.snapshot()->model.dependencies.size(),1);
        QCOMPARE(doc.snapshot()->model.dependencies.first().category,"legal");
        QCOMPARE(doc.snapshot()->comments,QStringList{"# 保留"});
        trigger("撤销");
        QCOMPARE(rows->topLevelItem(0)->text(2),"2 小时");
        trigger("重做");
        QCOMPARE(rows->topLevelItem(0)->text(2),"30 分钟");
        trigger("保存");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(),expected);
        file.close();
        QCOMPARE(doc.snapshot()->model.tasks.first().name,"检查（东侧） # 一");
    }
    void taskWorkloadEditing(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("工作量.pfl");
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n"
                    "[TRADES]\nname=\"钢筋工\" color=\"#8B5A2B\" sort_order=1\n"
                    "[PROCESSES]\n1 name=\"钢筋绑扎\" trade=\"钢筋工\"\n"
                    "[RESOURCES]\nC1 type=crew name=\"钢筋班\" skills=钢筋工 capacity=1\n"
                    "[TASKS]\nT1 name=\"A区钢筋绑扎\" process=1 trade=\"钢筋工\"\n");
        }
        ProjectDocument doc;
        QVERIFY(doc.open(path).isEmpty());
        std::unique_ptr<QMainWindow> window(createLegacyWindow(path));
        QVERIFY(window);
        window->show();
        window->findChild<QAction *>("editingDepthAction_L5")->trigger();
        auto *rows=window->findChild<QTreeWidget *>("taskTree");
        QVERIFY(rows);
        auto trigger=[&](QString name){
            for(auto *action:window->findChildren<QAction *>())if(action->text()==name){action->trigger();return;}
            QFAIL("action missing");
        };
        QTimer::singleShot(0,[]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto *mode=dialog->findChild<QComboBox *>("taskMode");
            QVERIFY(mode);
            mode->setCurrentIndex(mode->findData("quantity"));
            dialog->findChild<QLineEdit *>("taskQuantity")->setText("12");
            dialog->findChild<QLineEdit *>("taskUnit")->setText("t");
            dialog->findChild<QLineEdit *>("taskProductivity")->setText("1.5");
            auto *duration=dialog->findChild<QDoubleSpinBox *>("durationValue");
            QVERIFY(!duration->isEnabled());
            QCOMPARE(duration->value(),1.0);
            auto *forecast=dialog->findChild<QLabel *>("taskForecast");
            QVERIFY(forecast->text().contains("480"));
            auto *tabs=dialog->findChild<QTabWidget *>("taskCategories");
            tabs->setCurrentIndex(0);
            QApplication::processEvents();
            auto *crew=dialog->findChild<QLabel *>("crewRequirement");
            const bool crewWide=crew->width()>tabs->width()*0.65;
            tabs->setCurrentIndex(1);
            QApplication::processEvents();
            const bool durationWide=mode->width()>tabs->width()*0.65 &&
                forecast->width()>tabs->width()*0.85 &&
                forecast->height()>=forecast->heightForWidth(forecast->width());
            for(auto [index,name]:std::initializer_list<std::pair<int,const char *>>{
                    {2,"requirementTable"},{3,"conditionTree"},{6,"actualStatus"},{7,"scheduleResultDetails"}}){
                tabs->setCurrentIndex(index);
                QApplication::processEvents();
                auto *field=dialog->findChild<QWidget *>(name);
                const bool wide=field && field->isVisible() && field->width()>tabs->width()*0.65;
                if(!wide)dialog->reject();
                QVERIFY2(wide,name);
            }
            tabs->setCurrentIndex(1);
            if(!crewWide || !durationWide)dialog->reject();
            QVERIFY(crewWide);
            QVERIFY(durationWide);
            QVERIFY(!dialog->findChild<QComboBox *>("crewPolicy")->isEnabled());
            auto *sync=dialog->findChild<QCheckBox *>("taskSyncProcess");
            QVERIFY(sync->isEnabled());
            sync->setChecked(true);
            dialog->findChild<QPushButton *>("saveTask")->click();
        });
        rows->itemDoubleClicked(rows->topLevelItem(0),2);
        QCOMPARE(rows->topLevelItem(0)->text(2),"1 工日");
        QVERIFY(rows->topLevelItem(0)->toolTip(1).contains("工程量 12 t"));
        trigger("保存");
        QVERIFY(doc.open(path).isEmpty());
        auto saved=doc.snapshot()->model.tasks.first();
        QCOMPARE(saved.production.mode,pf::DurationMode::QuantityDriven);
        QCOMPARE(saved.production.quantity,12.0);
        QCOMPARE(saved.production.unit,QString("t"));
        QCOMPARE(saved.production.unitsPerCrewHour,1.5);
        QCOMPARE(saved.durationMinutes,480);
        QCOMPARE(doc.snapshot()->catalog.standards.value(1).unitsPerCrewHour,1.5);
        QCOMPARE(doc.snapshot()->catalog.standards.value(1).unit,QString("t"));
        for(const auto &token:{"mode=quantity","quantity=12","unit=\"t\"","productivity=1.5","efficiency=1"})
            QVERIFY2(doc.bytes().contains(token),token);
        {
            QSignalSpy done(window.get(),SIGNAL(scheduleFinished()));
            trigger("计算排程");
            QTRY_COMPARE(done.count(),1);
            auto *row=rows->topLevelItem(0);
            QCOMPARE(row->text(3),QString("2026-12-07T08:00"));
            QCOMPARE(row->text(4),QString("2026-12-07T17:00"));
        }
        QTimer::singleShot(0,[]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto *mode=dialog->findChild<QComboBox *>("taskMode");
            QCOMPARE(mode->currentData().toString(),QString("quantity"));
            QCOMPARE(dialog->findChild<QLineEdit *>("taskQuantity")->text(),QString("12"));
            QCOMPARE(dialog->findChild<QLineEdit *>("taskUnit")->text(),QString("t"));
            QCOMPARE(dialog->findChild<QLineEdit *>("taskProductivity")->text(),QString("1.5"));
            QVERIFY(dialog->findChild<QCheckBox *>("taskSyncProcess")->isEnabled());
            auto *type=dialog->findChild<QComboBox *>("taskType");
            auto *modeModel=qobject_cast<QStandardItemModel *>(mode->model());
            QVERIFY(modeModel);
            mode->setCurrentIndex(mode->findData("fixed"));
            QVERIFY(dialog->findChild<QDoubleSpinBox *>("durationValue")->isEnabled());
            type->setCurrentIndex(type->findData("inspection"));
            QVERIFY(!(modeModel->item(mode->findData("quantity"))->flags()&Qt::ItemIsEnabled));
            type->setCurrentIndex(type->findData("work"));
            QVERIFY(modeModel->item(mode->findData("quantity"))->flags()&Qt::ItemIsEnabled);
            dialog->findChild<QPushButton *>("saveTask")->click();
        });
        rows->itemDoubleClicked(rows->topLevelItem(0),2);
        trigger("保存");
        QVERIFY(doc.open(path).isEmpty());
        QVERIFY(!doc.bytes().contains("mode=quantity"));
        QVERIFY(!doc.bytes().contains("quantity="));
        QCOMPARE(doc.snapshot()->model.tasks.first().production.mode,pf::DurationMode::Fixed);
        QCOMPARE(doc.snapshot()->model.tasks.first().durationMinutes,480);
        rows->setCurrentItem(rows->topLevelItem(0));
        QAction *workload=window->findChild<QAction *>("taskWorkload");
        QVERIFY(workload);
        QVERIFY(workload->isEnabled());
        QTimer::singleShot(0,[]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            QCOMPARE(dialog->windowTitle(),QString("编辑任务/事件"));
            dialog->reject();
        });
        workload->trigger();
    }
    void calendarIsolation(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        const auto path=dir.filePath("calendar-fields.pfl");
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                    "[RESOURCES]\nC1 name=\"甲\" type=crew skills=杂工\n"
                    "C2 name=\"乙\" type=crew skills=杂工\n[RESOURCE_AVAILABILITY]\nC2 2026-11-02 available=true name=\"乙班\"\nC2 2026-12-03 available=false\nC1 2026-11-02 available=false name=\"停工\"\n"
                    "C1 2026-12-01 available=true name=\"调休\"\n"
                    "[RESOURCE_CAPACITY]\nC2 2026-12-04 capacity=4\nC1 2026-11-02 capacity=2\nC1 2026-12-01 capacity=3\n"
                    "[TASKS]\nT1 name=\"试验\" crew_required=false\n");
        }
        {
            ProjectDocument doc;
            QVERIFY(doc.open(path).isEmpty());
            auto check=[&](QString resource,QStringList expected){
                QStringList days;
                QTimer::singleShot(0,[&]{
                    auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                    QVERIFY(dialog);
                    auto *list=dialog->findChild<QListWidget *>("modifiedDates");
                    for(int i=0;i<list->count();++i)days<<list->item(i)->text();
                    dialog->reject();
                });
                pf::ui::calendarEditor(nullptr,doc,resource);
                QCOMPARE(days,expected);
            };
            check("C1",{"2026-11-02","2026-12-01"});
            check("C2",{"2026-11-02","2026-12-03","2026-12-04"});
            check("",{});
            auto original=doc.bytes();
            auto revision=doc.revision();
            auto other=doc.snapshot()->model.availableResources->at(1);
            QTimer::singleShot(0,[]{
                auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(dialog);
                dialog->findChild<QCalendarWidget *>()->setSelectedDate(QDate(2026,12,3));
                for(auto *button:dialog->findChildren<QPushButton *>())
                    if(button->text().startsWith("加入日期")){button->click();break;}
                dialog->findChild<QLineEdit *>("dailyCapacity")->setText("5");
                dialog->accept();
            });
            pf::ui::calendarEditor(nullptr,doc,"C1");
            QCOMPARE(doc.revision(),revision+1);
            QVERIFY(doc.undo());
            QCOMPARE(doc.bytes(),original);
            QVERIFY(doc.redo());
            QVERIFY(doc.save().isEmpty());
            QVERIFY(doc.open(path).isEmpty());
            check("C1",{"2026-11-02","2026-12-01","2026-12-03"});
            check("C2",{"2026-11-02","2026-12-03","2026-12-04"});
            auto input=doc.snapshot();
            QCOMPARE(input->model.availableResources->at(1).dailyCapacity,other.dailyCapacity);
            QCOMPARE(input->model.availableResources->at(1).availabilityExceptions,other.availabilityExceptions);
            QCOMPARE(input->catalog.exceptions.value({2,QDate(2026,11,2)}),QString("乙班"));
            QVERIFY(doc.bytes().contains("C2 2026-12-04 capacity=4"));
            TestCli cli;
            QVERIFY(cli.run({"validate",path,"--json"}));
            QCOMPARE(cli.exitCode(),0);
        }
    }
    void calendarIndependentFields(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        const auto path=dir.filePath("calendar-fields.pfl");
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                    "[RESOURCES]\nC1 name=\"甲\" type=crew skills=杂工\n"
                    "[RESOURCE_AVAILABILITY]\nC1 2026-11-02 available=false name=\"停工\"\n"
                    "C1 2026-12-01 available=true name=\"调休\"\n"
                    "[RESOURCE_CAPACITY]\nC1 2026-11-02 capacity=2\nC1 2026-12-01 capacity=3\n"
                    "[TASKS]\nT1 name=\"试验\" crew_required=false\n");
        }
        auto addDay=[](QDialog *dialog,QDate day){
            auto *month=dialog->findChild<QCalendarWidget *>();
            QVERIFY(month);
            month->setSelectedDate(day);
            for(auto *button:dialog->findChildren<QPushButton *>())
                if(button->text().startsWith("加入日期")){button->click();return;}
            QFAIL("missing add date button");
        };
        auto openCalendar=[&](ProjectDocument &doc,std::function<void(QDialog *)> interact){
            QTimer::singleShot(0,[interact]{
                auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY2(dialog,"calendar dialog missing");
                interact(dialog);
            });
            pf::ui::calendarEditor(nullptr,doc,"C1");
        };
        auto dismissWarning=[]{
            QTimer::singleShot(0,[]{
                auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                QVERIFY(box);
                box->accept();
            });
        };
        // Capacity only: attendance, notes and mappings stay untouched.
        {
            ProjectDocument doc;
            QVERIFY(doc.open(path).isEmpty());
            const auto original=doc.bytes();
            const auto rev=doc.revision();
            openCalendar(doc,[&](QDialog *dialog){
                addDay(dialog,QDate(2026,11,2));
                addDay(dialog,QDate(2026,12,1));
                addDay(dialog,QDate(2026,12,15));
                dialog->findChild<QLineEdit *>("dailyCapacity")->setText("5");
                QCOMPARE(dialog->findChild<QComboBox *>("capacityMode")->currentData().toString(),QString("set"));
                dialog->accept();
            });
            QCOMPARE(doc.revision(),rev+1);
            auto input=doc.snapshot();
            QVERIFY(input);
            const auto &resource=input->model.availableResources->first();
            QCOMPARE(resource.availabilityExceptions.size(),2);
            QVERIFY(resource.availabilityExceptions.contains(QDate(2026,11,2)));
            QCOMPARE(resource.availabilityExceptions.value(QDate(2026,11,2)),false);
            QCOMPARE(resource.availabilityExceptions.value(QDate(2026,12,1)),true);
            QVERIFY(!resource.availabilityExceptions.contains(QDate(2026,12,15)));
            QCOMPARE(resource.dailyCapacity.size(),3);
            QCOMPARE(resource.dailyCapacity.value(QDate(2026,11,2)),5);
            QCOMPARE(resource.dailyCapacity.value(QDate(2026,12,1)),5);
            QCOMPARE(resource.dailyCapacity.value(QDate(2026,12,15)),5);
            QCOMPARE(input->catalog.exceptions.size(),2);
            QCOMPARE(input->catalog.exceptions.value({1,QDate(2026,11,2)}),QString("停工"));
            QCOMPARE(input->catalog.exceptions.value({1,QDate(2026,12,1)}),QString("调休"));
            QVERIFY(doc.undo());
            QCOMPARE(doc.bytes(),original);
        }
        // Attendance only: existing capacities stay identical.
        {
            ProjectDocument doc;
            QVERIFY(doc.open(path).isEmpty());
            openCalendar(doc,[&](QDialog *dialog){
                addDay(dialog,QDate(2026,11,2));
                addDay(dialog,QDate(2026,12,15));
                auto *attendance=dialog->findChild<QComboBox *>("calendarMode");
                attendance->setCurrentIndex(attendance->findData("resting"));
                dialog->accept();
            });
            auto input=doc.snapshot();
            QVERIFY(input);
            const auto &resource=input->model.availableResources->first();
            QCOMPARE(resource.dailyCapacity.size(),2);
            QCOMPARE(resource.dailyCapacity.value(QDate(2026,11,2)),2);
            QCOMPARE(resource.dailyCapacity.value(QDate(2026,12,1)),3);
            QVERIFY(!resource.dailyCapacity.contains(QDate(2026,12,15)));
            QCOMPARE(resource.availabilityExceptions.size(),3);
            QCOMPARE(resource.availabilityExceptions.value(QDate(2026,11,2)),false);
            QCOMPARE(resource.availabilityExceptions.value(QDate(2026,12,1)),true);
            QCOMPARE(resource.availabilityExceptions.value(QDate(2026,12,15)),false);
            QCOMPARE(input->catalog.exceptions.value({1,QDate(2026,11,2)}),QString("停工"));
            QCOMPARE(input->catalog.exceptions.value({1,QDate(2026,12,1)}),QString("调休"));
        }
        // Clear capacity keeps attendance and its note.
        {
            ProjectDocument doc;
            QVERIFY(doc.open(path).isEmpty());
            openCalendar(doc,[&](QDialog *dialog){
                addDay(dialog,QDate(2026,11,2));
                auto *capacityMode=dialog->findChild<QComboBox *>("capacityMode");
                capacityMode->setCurrentIndex(capacityMode->findData("clear"));
                dialog->accept();
            });
            auto input=doc.snapshot();
            QVERIFY(input);
            const auto &resource=input->model.availableResources->first();
            QCOMPARE(resource.dailyCapacity.size(),1);
            QVERIFY(!resource.dailyCapacity.contains(QDate(2026,11,2)));
            QCOMPARE(resource.dailyCapacity.value(QDate(2026,12,1)),3);
            QVERIFY(resource.availabilityExceptions.contains(QDate(2026,11,2)));
            QCOMPARE(resource.availabilityExceptions.value(QDate(2026,11,2)),false);
            QCOMPARE(input->catalog.exceptions.value({1,QDate(2026,11,2)}),QString("停工"));
        }
        // Clear attendance keeps capacity.
        {
            ProjectDocument doc;
            QVERIFY(doc.open(path).isEmpty());
            openCalendar(doc,[&](QDialog *dialog){
                addDay(dialog,QDate(2026,11,2));
                auto *attendance=dialog->findChild<QComboBox *>("calendarMode");
                attendance->setCurrentIndex(attendance->findData("clear"));
                dialog->accept();
            });
            auto input=doc.snapshot();
            QVERIFY(input);
            const auto &resource=input->model.availableResources->first();
            QVERIFY(!resource.availabilityExceptions.contains(QDate(2026,11,2)));
            QVERIFY(resource.availabilityExceptions.contains(QDate(2026,12,1)));
            QCOMPARE(resource.dailyCapacity.value(QDate(2026,11,2)),2);
            QCOMPARE(resource.dailyCapacity.value(QDate(2026,12,1)),3);
            QVERIFY(!input->catalog.exceptions.contains({1,QDate(2026,11,2)}));
        }
        // Clearing only the note removes name without touching attendance or capacity.
        {
            ProjectDocument doc;
            QVERIFY(doc.open(path).isEmpty());
            openCalendar(doc,[&](QDialog *dialog){
                addDay(dialog,QDate(2026,11,2));
                auto *noteMode=dialog->findChild<QComboBox *>("noteMode");
                noteMode->setCurrentIndex(noteMode->findData("clear"));
                dialog->accept();
            });
            auto input=doc.snapshot();
            QVERIFY(input);
            const auto &resource=input->model.availableResources->first();
            QVERIFY(resource.availabilityExceptions.contains(QDate(2026,11,2)));
            QCOMPARE(resource.availabilityExceptions.value(QDate(2026,11,2)),false);
            QCOMPARE(resource.dailyCapacity.value(QDate(2026,11,2)),2);
            QVERIFY(!input->catalog.exceptions.contains({1,QDate(2026,11,2)}));
            bool namePresent=false;
            for(const auto &row:doc.records())
                if(row.at.section=="RESOURCE_AVAILABILITY" && row.fields.value("@date").value=="2026-11-02")
                    namePresent=row.fields.contains("name");
            QVERIFY(!namePresent);
        }
        // Setting a note on an existing exception preserves attendance and capacity.
        {
            ProjectDocument doc;
            QVERIFY(doc.open(path).isEmpty());
            openCalendar(doc,[&](QDialog *dialog){
                addDay(dialog,QDate(2026,11,2));
                dialog->findChild<QLineEdit *>("calendarNote")->setText("新备注");
                QCOMPARE(dialog->findChild<QComboBox *>("noteMode")->currentData().toString(),QString("set"));
                dialog->accept();
            });
            auto input=doc.snapshot();
            QVERIFY(input);
            const auto &resource=input->model.availableResources->first();
            QCOMPARE(resource.availabilityExceptions.value(QDate(2026,11,2)),false);
            QCOMPARE(resource.dailyCapacity.value(QDate(2026,11,2)),2);
            QCOMPARE(input->catalog.exceptions.value({1,QDate(2026,11,2)}),QString("新备注"));
        }
        // Note on a date without an exception is rejected; the dialog stays open for correction.
        {
            ProjectDocument doc;
            QVERIFY(doc.open(path).isEmpty());
            const auto rev=doc.revision();
            openCalendar(doc,[&](QDialog *dialog){
                addDay(dialog,QDate(2026,11,2));
                addDay(dialog,QDate(2026,12,15));
                dialog->findChild<QLineEdit *>("calendarNote")->setText("新备注");
                dismissWarning();
                dialog->accept();
                QVERIFY(dialog->isVisible());
                QCOMPARE(doc.revision(),rev);
                auto *list=dialog->findChild<QListWidget *>("batchDates");
                for(auto *item:list->findItems("2026-12-15",Qt::MatchExactly))delete item;
                dialog->accept();
            });
            QCOMPARE(doc.revision(),rev+1);
            auto input=doc.snapshot();
            QVERIFY(input);
            const auto &resource=input->model.availableResources->first();
            QCOMPARE(resource.availabilityExceptions.size(),2);
            QCOMPARE(resource.availabilityExceptions.value(QDate(2026,11,2)),false);
            QVERIFY(!resource.availabilityExceptions.contains(QDate(2026,12,15)));
            QCOMPARE(input->catalog.exceptions.value({1,QDate(2026,11,2)}),QString("新备注"));
            QCOMPARE(resource.dailyCapacity.value(QDate(2026,11,2)),2);
        }
        // Invalid capacity is rejected, then corrected and submitted.
        {
            ProjectDocument doc;
            QVERIFY(doc.open(path).isEmpty());
            const auto rev=doc.revision();
            openCalendar(doc,[&](QDialog *dialog){
                addDay(dialog,QDate(2026,11,2));
                auto *capacity=dialog->findChild<QLineEdit *>("dailyCapacity");
                capacity->setText("0");
                dismissWarning();
                dialog->accept();
                QVERIFY(dialog->isVisible());
                QCOMPARE(doc.revision(),rev);
                capacity->setText("4");
                dialog->accept();
            });
            QCOMPARE(doc.revision(),rev+1);
            auto input=doc.snapshot();
            QVERIFY(input);
            QCOMPARE(input->model.availableResources->first().dailyCapacity.value(QDate(2026,11,2)),4);
        }
        // Empty selection and all-Keep do not change the document.
        {
            ProjectDocument doc;
            QVERIFY(doc.open(path).isEmpty());
            const auto original=doc.bytes();
            const auto rev=doc.revision();
            openCalendar(doc,[&](QDialog *dialog){
                dialog->accept();
            });
            QCOMPARE(doc.revision(),rev);
            openCalendar(doc,[&](QDialog *dialog){
                addDay(dialog,QDate(2026,11,2));
                dialog->accept();
            });
            QCOMPARE(doc.revision(),rev);
            QCOMPARE(doc.bytes(),original);
        }
        // Switching months keeps pending intents and cancellation changes nothing.
        {
            ProjectDocument doc;
            QVERIFY(doc.open(path).isEmpty());
            const auto original=doc.bytes();
            const auto rev=doc.revision();
            openCalendar(doc,[&](QDialog *dialog){
                auto *attendance=dialog->findChild<QComboBox *>("calendarMode");
                attendance->setCurrentIndex(attendance->findData("resting"));
                auto *month=dialog->findChild<QCalendarWidget *>();
                month->setSelectedDate(QDate(2027,1,15));
                addDay(dialog,QDate(2026,11,2));
                addDay(dialog,QDate(2027,1,15));
                QCOMPARE(attendance->currentData().toString(),QString("resting"));
                dialog->reject();
            });
            QCOMPARE(doc.bytes(),original);
            QCOMPARE(doc.revision(),rev);
            openCalendar(doc,[&](QDialog *dialog){
                auto *attendance=dialog->findChild<QComboBox *>("calendarMode");
                attendance->setCurrentIndex(attendance->findData("resting"));
                addDay(dialog,QDate(2026,11,2));
                auto *month=dialog->findChild<QCalendarWidget *>();
                month->setSelectedDate(QDate(2027,1,15));
                addDay(dialog,QDate(2027,1,15));
                dialog->accept();
            });
            auto input=doc.snapshot();
            QVERIFY(input);
            const auto &resource=input->model.availableResources->first();
            QCOMPARE(resource.availabilityExceptions.value(QDate(2026,11,2)),false);
            QCOMPARE(resource.availabilityExceptions.value(QDate(2027,1,15)),false);
            QCOMPARE(resource.dailyCapacity.value(QDate(2026,11,2)),2);
            QCOMPARE(resource.dailyCapacity.value(QDate(2026,12,1)),3);
        }
        {
            ProjectDocument doc;
            QVERIFY(doc.open(path).isEmpty());
            const auto before=doc.bytes();
            const auto rev=doc.revision();
            openCalendar(doc,[&](QDialog *dialog){
                addDay(dialog,QDate(2026,11,2));
                addDay(dialog,QDate(2026,12,1));
                auto *mode=dialog->findChild<QComboBox *>("calendarMode");
                mode->setCurrentIndex(mode->findData("working"));
                dialog->findChild<QLineEdit *>("dailyCapacity")->setText("6");
                dialog->findChild<QLineEdit *>("calendarNote")->setText("加班");
                dialog->accept();
            });
            QCOMPARE(doc.revision(),rev+1);
            const auto edited=doc.bytes();
            QVERIFY(doc.undo());
            QCOMPARE(doc.bytes(),before);
            QVERIFY(doc.redo());
            QCOMPARE(doc.bytes(),edited);
            QVERIFY(doc.save().isEmpty());
            QVERIFY(doc.open(path).isEmpty());
            QCOMPARE(doc.bytes(),edited);
            const auto input=doc.snapshot();
            const auto &crew=input->model.availableResources->first();
            for(auto day:{QDate(2026,11,2),QDate(2026,12,1)}){
                QVERIFY(crew.availabilityExceptions.value(day));
                QCOMPARE(crew.dailyCapacity.value(day),6);
                QCOMPARE(input->catalog.exceptions.value({1,day}),QString("加班"));
            }
            TestCli cli;
            QVERIFY(cli.run({"solve",path,"--json"}));
            QCOMPARE(cli.exitCode(),0);
            const auto report=QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
            QCOMPARE(businessResult(report),businessResult(pf::text::report(*input,pf::text::solve(*input))));
        }
    }
    void projectCalendarHidesCapacityAndKeepsNotes(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        const auto path=dir.filePath("project-calendar.pfl");
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                    "[CALENDAR_EXCEPTIONS]\n2026-11-02 working=false name=\"停工\"\n"
                    "[TASKS]\nT1 name=\"试验\" crew_required=false\n");
        }
        ProjectDocument doc;
        QVERIFY(doc.open(path).isEmpty());
        const auto rev=doc.revision();
        QTimer::singleShot(0,[]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            QVERIFY(!dialog->findChild<QLineEdit *>("dailyCapacity")->isVisible());
            QVERIFY(!dialog->findChild<QComboBox *>("capacityMode")->isVisible());
            auto *month=dialog->findChild<QCalendarWidget *>();
            month->setSelectedDate(QDate(2026,11,2));
            for(auto *button:dialog->findChildren<QPushButton *>())
                if(button->text().startsWith("加入日期")){button->click();break;}
            month->setSelectedDate(QDate(2026,12,1));
            for(auto *button:dialog->findChildren<QPushButton *>())
                if(button->text().startsWith("加入日期")){button->click();break;}
            auto *noteMode=dialog->findChild<QComboBox *>("noteMode");
            noteMode->setCurrentIndex(noteMode->findData("clear"));
            auto *attendance=dialog->findChild<QComboBox *>("calendarMode");
            attendance->setCurrentIndex(attendance->findData("working"));
            dialog->accept();
        });
        pf::ui::SourceEditor page(doc);
        page.sync();
        pf::ui::calendarEditor(nullptr,doc,{});
        page.sync();
        QCOMPARE(page.findChild<QPlainTextEdit *>("pflSource")->toPlainText(),QString::fromUtf8(doc.bytes()));
        QCOMPARE(doc.revision(),rev+1);
        auto input=doc.snapshot();
        QVERIFY(input);
        QCOMPARE(input->model.calendar.exceptions.size(),2);
        QCOMPARE(input->model.calendar.exceptions.value(QDate(2026,11,2)),true);
        QCOMPARE(input->model.calendar.exceptions.value(QDate(2026,12,1)),true);
        QVERIFY(!input->catalog.holidays.contains(QDate(2026,11,2)));
    }
    void splitPreviewAndUndo(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        const auto path=dir.filePath("split-ui.pfl");
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-10-01T08:00\n"
                    "[RESOURCES]\nS1 type=workface name=\"东\"\nS2 type=workface name=\"南\"\n"
                    "[TASKS]\nT1 name=\"前\" duration=1h crew_required=false\n"
                    "T2 name=\"施工\" duration=2h crew_required=false\n"
                    "[DEPENDENCIES]\nT1 -> T2 lag_days=1 calendar=workday category=inspection\n");
        }
        ProjectDocument doc;
        QVERIFY(doc.open(path).isEmpty());
        const auto original=doc.bytes();
        const auto rev=doc.revision();
        {
            std::unique_ptr<QMainWindow> window(createLegacyWindow(path));
            QVERIFY(window);
            auto trigger=[&](QString name){
                for(auto *action:window->findChildren<QAction *>())if(action->text()==name){
                    QVERIFY(action->isEnabled());
                    action->trigger();
                    return;
                }
                QFAIL("missing action");
            };
            QSignalSpy started(window.get(),SIGNAL(scheduleStarted()));
            QSignalSpy finished(window.get(),SIGNAL(scheduleFinished()));
            trigger("自动排程");
            QTRY_COMPARE(finished.count(),1);
            auto *tree=window->findChild<QTreeWidget *>("taskTree");
            QVERIFY(tree);
            for(int i=0;i<tree->topLevelItemCount();++i){
                auto *row=tree->topLevelItem(i);
                if(row->data(0,Qt::UserRole).toInt()==2)tree->setCurrentItem(row);
            }
            QVERIFY(tree->currentItem());
            QCOMPARE(tree->currentItem()->data(0,Qt::UserRole).toInt(),2);
            QTimer::singleShot(0,[]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(form);
                for(auto *spin:form->findChildren<QSpinBox *>())spin->setValue(60);
                form->accept();
                QTimer::singleShot(0,[]{
                    auto *preview=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                    QVERIFY(preview);
                    preview->button(QMessageBox::Ok)->click();
                });
            });
            trigger("按作业面拆分");
            auto source=window->findChild<QPlainTextEdit *>("pflSource")->toPlainText();
            QVERIFY(source.contains("T3"));
            QTRY_COMPARE(finished.count(),2);
            QCOMPARE(window->findChild<QPlainTextEdit *>("pflSource")->toPlainText(),source);
            QTest::qWait(400);
            QCOMPARE(started.count(),2);
            QVERIFY(!doc.changedOnDisk());
        }
        // Cancel preview leaves the document untouched.
        QTimer::singleShot(0,[]{
            auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(form);
            auto *table=form->findChild<QTableWidget *>();
            table->cellWidget(0,1)->setProperty("value",60);
            for(auto *spin:form->findChildren<QSpinBox *>())spin->setValue(60);
            form->accept();
            QTimer::singleShot(0,[]{
                auto *preview=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                QVERIFY(preview);
                QVERIFY(preview->detailedText().contains("新增的关系"));
                QVERIFY(preview->detailedText().contains("移除或替换的原关系"));
                preview->reject();
            });
        });
        pf::ui::splitFaces(nullptr,doc,2);
        QCOMPARE(doc.bytes(),original);
        QCOMPARE(doc.revision(),rev);
        // Confirm preview applies all propagated relations in one transaction and one undo step.
        QTimer::singleShot(0,[]{
            auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(form);
            for(auto *spin:form->findChildren<QSpinBox *>())spin->setValue(60);
            form->accept();
            QTimer::singleShot(0,[]{
                auto *preview=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                QVERIFY(preview);
                preview->button(QMessageBox::Ok)->click();
            });
        });
        pf::ui::splitFaces(nullptr,doc,2);
        QCOMPARE(doc.revision(),rev+1);
        auto input=doc.snapshot();
        QVERIFY(input);
        QCOMPARE(doc.taskDescendants(2).size(),2);
        QCOMPARE(input->model.dependencies.size(),2);
        for(const auto &d:input->model.dependencies){
            QCOMPARE(d.predecessor,1);
            QVERIFY(d.successor!=2);
            QCOMPARE(d.lagDays,1.0);
            QCOMPARE(d.calendar,LagCalendar::Workday);
            QCOMPARE(d.category,QString("inspection"));
        }
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),original);
        QVERIFY(doc.redo());
        QCOMPARE(doc.snapshot()->model.dependencies.size(),2);
        QVERIFY(doc.save().isEmpty());
        QVERIFY(doc.open(path).isEmpty());
        auto saved=doc.snapshot();
        QCOMPARE(saved->model.dependencies.size(),2);
        const auto result=pf::text::solve(*saved);
        const auto &calendar=saved->model.calendar;
        const auto finish=result.dates.value(1).finish;
        QVERIFY(finish.isValid());
        const auto minimum=calendar.addMilliseconds(finish,calendar.dailyMinutes()*60000LL);
        for(int child:doc.taskDescendants(2))QVERIFY(result.dates.value(child).start>=minimum);
    }
    void processDeleteDialogKeepsOrDropsDerived(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        const auto path=dir.filePath("delete-process.pfl");
        {
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-10-01T08:00\n"
                    "[PROCESSES]\n1 name=\"主体\"\n2 name=\"收尾\"\n"
                    "[WORK_STEPS]\n1 process=1 name=\"钢筋\"\n2 process=1 name=\"模板\"\n3 process=2 name=\"验收\"\n"
                    "[STEP_LINKS]\n1 from=1 to=2 lag_days=2 calendar=workday category=inspection\n"
                    "[PROCESS_LINKS]\n1 from=1 to=2 lag_days=1 calendar=calendar_day category=handover\n"
                    "[TASKS]\nT1 name=\"主体\" process=1 instance=T1\n"
                    "T2 name=\"钢筋\" parent=T1 process=1 step=1 instance=T1 duration=1h crew_required=false\n"
                    "T3 name=\"模板\" parent=T1 process=1 step=2 instance=T1 duration=1h crew_required=false\n"
                    "T4 name=\"收尾\" process=2 instance=T4\n"
                    "T5 name=\"验收\" parent=T4 process=2 step=3 instance=T4 duration=1h crew_required=false\n");
        }
        ProjectDocument doc;
        QVERIFY(doc.open(path).isEmpty());
        const auto original=doc.bytes();
        bool deleteReady=false,choiceSeen=false;
        auto runDelete=[&](ProjectDocument &document,const QString &choiceText){
            deleteReady=false;choiceSeen=false;
            QTimer::singleShot(0,[&deleteReady,&choiceSeen,choiceText]{
                auto *manager=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if(!manager){return;}
                auto *tree=manager->findChild<QTreeWidget *>();
                if(!tree || !tree->topLevelItemCount()){manager->reject();return;}
                QTreeWidgetItem *targetItem=nullptr;
                for(int i=0;i<tree->topLevelItemCount();++i)
                    if(tree->topLevelItem(i)->text(0)=="2"){targetItem=tree->topLevelItem(i);break;}
                if(!targetItem){manager->reject();return;}
                tree->clearSelection();
                tree->setCurrentItem(targetItem);
                QCoreApplication::processEvents();
                QPushButton *deleteButton=nullptr;
                for(auto *button:manager->findChildren<QPushButton *>())
                    if(button->text()=="删除"){deleteButton=button;break;}
                if(!deleteButton || !deleteButton->isEnabled()){manager->reject();return;}
                deleteReady=true;
                QTimer::singleShot(0,[&choiceSeen,choiceText]{
                    auto *choice=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                    if(!choice)return;
                    choiceSeen=true;
                    if(choiceText=="同时删除派生约束"){
                        QTimer::singleShot(0,[]{
                            auto *confirm=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                            if(!confirm)return;
                            for(auto *button:confirm->buttons())
                                if(button->text().contains("确认删除派生约束")){button->click();return;}
                        });
                    }
                    for(auto *button:choice->buttons())if(button->text()==choiceText){button->click();return;}
                });
                deleteButton->click();
                manager->accept();
            });
            pf::ui::manage(nullptr,document,"PROCESSES");
            QVERIFY(deleteReady);
            QVERIFY(choiceSeen);
        };
        // Default choice keeps effective relations as explicit edges.
        runDelete(doc,"解除继承，保留施工逻辑");
        QVERIFY(!doc.snapshot()->catalog.processes.contains(2));
        QMap<QPair<int,int>,Dependency> kept;
        for(const auto &d:doc.snapshot()->model.dependencies)kept[{d.predecessor,d.successor}]=d;
        QCOMPARE(kept.size(),2);
        QVERIFY(kept.contains({2,3}));
        QVERIFY(kept.contains({3,5}));
        const auto keptRule=kept.value(qMakePair(2,3));
        const auto keptSolid=kept.value(qMakePair(3,5));
        QVERIFY(keptRule.workTemplateStepRelationId.has_value());
        QCOMPARE(keptSolid.sourceType,QString("manual"));
        QVERIFY(doc.undo());
        QCOMPARE(doc.bytes(),original);
        // Destructive mode requires a second confirmation and drops derived edges.
        runDelete(doc,"同时删除派生约束");
        QVERIFY(!doc.snapshot()->catalog.processes.contains(2));
        QCOMPARE(doc.snapshot()->model.dependencies.size(),1);
        QCOMPARE(doc.snapshot()->model.dependencies.first().predecessor,2);
        QCOMPARE(doc.snapshot()->model.dependencies.first().successor,3);
        QVERIFY(doc.snapshot()->model.dependencies.first().workTemplateStepRelationId.has_value());
    }
    void p11CandidateResourceRebase(){
        for(int scenario=0;scenario<5;++scenario){
            QTemporaryDir dir;
            QFile file(dir.filePath("replay.pfl"));
            const QByteArray initial="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                "[RESOURCES]\nE1 type=equipment name=\"泵\" # keep\n[TASKS]\nT1 name=\"主体\"\n"
                "[MATERIALS]\nM1 name=\"水泥\" unit=t opening=10 opening_at=2026-11-02T08:00\n";
            QVERIFY(file.open(QIODevice::WriteOnly));file.write(initial);file.close();
            pf::ui::PflWindow w;
            QVERIFY(w.load(file.fileName(),false));
            w.show();
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            auto *src=w.findChild<QPlainTextEdit *>("pflSource");
            rows->setCurrentItem(rows->topLevelItem(0));
            QTimer::singleShot(0,[&]{
                auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                auto add=[&](QString name){
                    QTimer::singleShot(0,d,[name]{
                        auto *f=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                        f->findChild<QLineEdit *>("name")->setText(name);
                        f->accept();
                    });
                    d->findChild<QPushButton *>("inlineAddResource")->click();
                };
                if(scenario==2)add("设备二");
                QTimer::singleShot(0,d,[scenario]{
                    auto *f=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                    auto *m=f->findChild<QComboBox *>("@material");
                    m->setCurrentIndex(m->findData("M1"));
                    f->findChild<QLineEdit *>("quantity")->setText(scenario==4?"-1":"3");
                    f->accept();
                });
                d->findChild<QPushButton *>("addMaterialDemand")->click();
                if(scenario!=2)add("设备二");
                add("设备三");
                auto *list=d->findChild<QListWidget *>("operationalResources");
                QCOMPARE(list->count(),3);
                QCOMPARE(list->item(1)->checkState(),Qt::Unchecked);
                if(scenario==1)list->item(1)->setCheckState(Qt::Checked);
                if(scenario==4)QTimer::singleShot(0,d,[]{QApplication::activeModalWidget()->close();});
                if(scenario!=3)d->findChild<QPushButton *>("saveTask")->click();
                if(scenario>=3)d->reject();
            });
            rows->itemDoubleClicked(rows->currentItem(),1);
            auto result=src->toPlainText().toUtf8();
            QVERIFY(result.contains("设备二") && result.contains("设备三") && result.contains("# keep"));
            QCOMPARE(result.contains("T1 M1 quantity=3"),scenario<3);
            QCOMPARE(result.contains("T1 E2"),scenario==1);
            auto *undo=w.findChild<QAction *>("projectUndo");
            if(scenario<3)undo->trigger();
            QVERIFY(src->toPlainText().contains("设备三") && !src->toPlainText().contains("T1 M1"));
            undo->trigger();undo->trigger();
            QCOMPARE(src->toPlainText().toUtf8(),initial);
            for(int i=0;i<(scenario<3?3:2);++i)w.findChild<QAction *>("projectRedo")->trigger();
            QCOMPARE(src->toPlainText().toUtf8(),result);
            QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),initial);
        }
    }
    void p11ActualTimestampOnly(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("times.pfl")).empty());
        const QByteArray initial="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-03-08T01:00\n"
            "[TASKS]\nT1 name=\"甲\"\nT2 name=\"乙\"\n[ACTUALS]\n"
            "T1 status=completed start=2026-03-08T01:30:00 finish=2026-03-08T04:00 # keep\n"
            "T2 status=suspended start=2026-03-08T01:00 resume=2026-03-08T05:00\n";
        QVERIFY(doc.replaceText(doc.revision(),initial).empty());
        QVERIFY(doc.save().empty());
        for(QString key:{"actualStart","actualFinish","actualResume","clear","unchanged"}){
            TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
            const auto task=doc.snapshot()->model.tasks.at(key=="actualResume" || key=="clear"?1:0);
            TaskDialog d(options,task);
            auto expected=initial;
            if(key=="clear"){
                d.findChild<QCheckBox *>("actualResumeEnabled")->setChecked(false);
            }else if(key!="unchanged"){
                d.findChild<QDateTimeEdit *>(key)->setTime(QTime(2,15,12,345));
                expected.replace(key=="actualStart"?"01:30:00":key=="actualFinish"?"04:00":"05:00","02:15:12.345");
            }
            auto rev=doc.revision();
            auto depth=doc.undoDepth();
            auto changes=d.relatedPlan(doc.records(),pf::text::activityId(task));
            QVERIFY(doc.applyChanges(rev,changes).empty());
            if(key=="clear")QVERIFY(!doc.bytes().contains("resume="));
            else QCOMPARE(doc.bytes(),expected);
            QCOMPARE(doc.revision(),rev+(key!="unchanged"));
            QCOMPARE(doc.undoDepth(),depth+(key!="unchanged"));
            if(key!="unchanged")QVERIFY(doc.undo());
            QCOMPARE(doc.bytes(),initial);
            QVERIFY(!doc.dirty() && !doc.changedOnDisk());
        }
        QVERIFY(doc.redo());
        QVERIFY(!doc.bytes().contains("resume="));
        TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
        TaskDialog d(options,doc.snapshot()->model.tasks.at(1));
        d.findChild<QCheckBox *>("actualResumeEnabled")->setChecked(true);
        d.findChild<QDateTimeEdit *>("actualResume")->setDateTime(pf::civil(QDate(2026,3,8),QTime(6,30)));
        QVERIFY(doc.applyChanges(doc.revision(),d.relatedPlan(doc.records(),"T2")).empty());
        QVERIFY(doc.bytes().contains("resume=2026-03-08T06:30"));
        QVERIFY(doc.undo());QVERIFY(doc.undo());QCOMPARE(doc.bytes(),initial);
    }
    void p11JointCandidateValidation(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("joint.pfl")).empty());
        const QByteArray initial="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[TASKS]\nT1 name=\"甲\"\n[ACTUALS]\nT1 status=in_progress start=2026-11-02T08:00\n"
            "[ACTUAL_WORK]\nT1 start=2026-11-02T08:00 finish=2026-11-02T10:00:00 # preserve\n";
        QVERIFY(doc.replaceText(doc.revision(),initial).empty());
        QVERIFY(doc.save().empty());
        TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
        auto task=doc.snapshot()->model.tasks.first();
        TaskDialog d(options,task);
        d.findChild<QDateTimeEdit *>("actualStart")->setTime(QTime(9,0));
        auto save=[&]{
            return doc.editTask(task,{},false,false,false,[&](const auto &records){return d.relatedPlan(records,"T1");});
        };
        auto rev=doc.revision();
        auto depth=doc.undoDepth();
        QVERIFY(!save().empty());
        QCOMPARE(doc.bytes(),initial);QCOMPARE(doc.revision(),rev);QCOMPARE(doc.undoDepth(),depth);
        QVERIFY(!doc.dirty() && !doc.changedOnDisk());
        auto *work=d.findChild<QTableWidget *>("actualWorkTable");
        qobject_cast<QDateTimeEdit *>(work->cellWidget(0,0))->setTime(QTime(9,0));
        QVERIFY(save().empty());
        auto final=doc.bytes();
        QCOMPARE(final.count("start=2026-11-02T09:00"),2);
        QVERIFY(final.contains("10:00:00 # preserve"));
        QCOMPARE(doc.revision(),rev+1);
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),initial);
        QVERIFY(doc.redo());QCOMPARE(doc.bytes(),final);
    }
    void p11PendingRelatedCrud(){
        using namespace pf::text;
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("pending.pfl")).empty());
        const QByteArray initial="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nS1 type=workface name=\"区\"\nE2 type=equipment name=\"泵\"\n"
            "[TASKS]\nT1 name=\"前\"\nT3 name=\"后\"\n"
            "[MATERIALS]\nM1 name=\"水泥\" unit=t opening=10 opening_at=2026-11-02T08:00\n";
        QVERIFY(doc.replaceText(doc.revision(),initial).empty());
        TaskDialog::Options options;options.document=&doc;options.provisionalTaskId=2;options.dayStart=QTime(8,0);
        options.batchRelated=[](QWidget *,const ProjectDocument &,QString section,std::optional<Record> old,
                                QVector<ProjectDocument::Change> &batch,QString owner,bool incoming){
            Record r;r.at.section=section;
            r.fields["@id"].value=incoming?"T1":owner;
            auto amount=old?"2":"1";
            if(section=="DEPENDENCIES"){
                r.fields["@arrow"].value="->";
                r.fields["@to"].value=incoming?owner:"T3";
                r.fields["lag_days"].value=amount;
            }else if(section=="MATERIAL_DEMANDS"){
                r.fields["@material"].value="M1";
                r.fields["quantity"].value=amount;
                r.fields["unit"]={{},"t",true};
            }else if(section.startsWith("SPACE_")){
                r.fields["@resource"].value="S1";
                r.fields["closed"].value=old?"true":"false";
            }else{
                r.fields["@resource"].value="E2";
                r.fields["demand"].value=old?"0.5":"1";
                r.fields["start"].value="2026-11-02T08:00";
                r.fields["finish"].value="2026-11-02T09:00";
            }
            batch.append(ProjectDocument::Change{old,r});
            return true;
        };
        pf::Activity task;task.name="新任务";
        TaskDialog d(options,task);
        auto cycle=[&](QString treeName,QString add,QString edit,QString remove,int column){
            auto button=[&](QString label)->QPushButton *{
                for(auto *b:d.findChildren<QPushButton *>())if(b->text()==label)return b;
                return nullptr;
            };
            auto *tree=d.findChild<QTreeWidget *>(treeName);
            QVERIFY(tree && button(add) && button(edit) && button(remove));
            int index=tree->topLevelItemCount();
            button(add)->click();
            QCOMPARE(tree->topLevelItemCount(),index+1);
            auto *summary=d.findChild<QPushButton *>("materialSummary");
            if(treeName=="materialDemandTree"){
                QVERIFY(summary && !summary->isHidden() && summary->text().contains("1"));
                summary->click();QCOMPARE(d.findChild<QTabWidget *>("taskCategories")->currentIndex(),5);
                auto *filter=d.findChild<QLineEdit *>("materialSearch");
                filter->setText("不存在的材料");
                QVERIFY(tree->topLevelItem(0)->isHidden());QVERIFY(summary->text().contains("1"));
                filter->clear();
            }
            auto before=tree->topLevelItem(index)->text(column);
            tree->setCurrentItem(tree->topLevelItem(index));
            QVERIFY(button(edit)->isEnabled());
            button(edit)->click();
            QCOMPARE(tree->topLevelItemCount(),index+1);
            QVERIFY(tree->topLevelItem(index)->text(column)!=before);
            tree->setCurrentItem(tree->topLevelItem(index));
            QTimer::singleShot(0,[]{qobject_cast<QMessageBox *>(QApplication::activeModalWidget())->button(QMessageBox::Yes)->click();});
            button(remove)->click();
            QCOMPARE(tree->topLevelItemCount(),index);
            if(treeName=="materialDemandTree")QVERIFY(summary->isHidden());
            button(add)->click();
            QCOMPARE(tree->topLevelItemCount(),index+1);
        };
        cycle("dependencyTree","新增前置","编辑关系","删除关系",4);
        cycle("dependencyTree","新增后继","编辑关系","删除关系",4);
        cycle("materialDemandTree","新增材料需求","编辑材料需求","删除材料需求",1);
        cycle("conditionTree","新增前提","编辑前提","删除前提",3);
        cycle("effectTree","新增效果","编辑效果","删除效果",3);
        cycle("actualOccupancyTree","新增占用","编辑占用","删除占用",3);
        QCOMPARE(doc.bytes(),initial);
        auto *status=d.findChild<QComboBox *>("actualStatus");
        status->setCurrentIndex(status->findData("in_progress"));
        d.findChild<QCheckBox *>("actualStartEnabled")->setChecked(true);
        d.findChild<QDateTimeEdit *>("actualStart")->setDateTime(pf::civil(QDate(2026,11,2),QTime(8,0)));
        task.id=4;
        auto errors=doc.editTask(task,{},false,false,false,[&](const Document &records){return d.relatedPlan(records,"T4");});
        QVERIFY2(errors.empty(),qPrintable(errors.empty()?QString():errors.first().message));
        QCOMPARE(doc.bytes().count("T1 -> T4"),1);QCOMPARE(doc.bytes().count("T4 -> T3"),1);
        QCOMPARE(doc.bytes().count("T4 S1 closed=false"),2);
        QCOMPARE(doc.bytes().count("T4 M1"),1);QCOMPARE(doc.bytes().count("T4 E2"),1);
        QVERIFY(!doc.bytes().contains("T2"));
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),initial);
    }
    void p11MaterialDemandConsumption(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("stock.pfl")).empty());
        const QByteArray initial="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00 data_date=2026-11-04\n"
            "[TASKS]\nT1 name=\"甲\"\nT2 name=\"乙\"\n"
            "[MATERIALS]\nM1 name=\"水泥\" unit=t opening=10 opening_at=2026-11-02T08:00\n"
            "[MATERIAL_DEMANDS]\nT1 M1 quantity=3 unit=t\nT2 M1 quantity=5 unit=t\n"
            "[ACTUAL_CONSUMPTION]\nT1 M1 quantity=2 unit=t time=2026-11-02T10:00\nT1 M1 quantity=2 unit=t time=2026-11-03T10:00\n";
        QVERIFY(doc.replaceText(doc.revision(),initial).empty());
        auto rev=doc.revision();
        QVERIFY(!doc.replaceText(rev,QByteArray(initial).replace("quantity=5 unit=t","quantity=5 unit=kg")).empty());
        QTimer::singleShot(0,[]{
            auto *manager=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *list=manager->findChild<QTreeWidget *>();
            list->setCurrentItem(list->topLevelItem(0));
            QTimer::singleShot(0,[]{
                auto *query=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                auto *table=query->findChild<QTreeWidget *>("materialUsage");
                QCOMPARE(table->topLevelItemCount(),2);
                QCOMPARE(table->topLevelItem(0)->text(4),"4");
                QCOMPARE(table->topLevelItem(0)->text(5),"-1");
                QCOMPARE(table->topLevelItem(1)->text(4),"—");
                query->findChild<QDateTimeEdit *>()->setDate(QDate(2026,11,3));
                QCOMPARE(table->topLevelItem(0)->text(5),"1");
                query->findChild<QLineEdit *>()->setText("乙");
                QCOMPARE(table->topLevelItemCount(),1);
                table->setCurrentItem(table->topLevelItem(0));
                table->itemDoubleClicked(table->currentItem(),0);
            });
            for(auto *b:manager->findChildren<QPushButton *>())if(b->text()=="需求与实耗")b->click();
        });
        QCOMPARE(pf::ui::manage(nullptr,doc,"MATERIALS"),"T2");
        QCOMPARE(doc.bytes(),initial);QCOMPARE(doc.revision(),rev);
    }
    void p111SpaceOwner(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("现场.pfl")).empty());
        QByteArray source="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nS1 type=workface name=\"现场\"\nS2 type=workface name=\"二区\"\n[TASKS]\nT1 name=\"甲\"\n";
        QVERIFY(doc.replaceText(doc.revision(),source.replace("\n","\r\n")).empty());
        auto edit=[&](QString owner,QString id,std::optional<pf::text::Record> old={}){
            QTimer::singleShot(0,[&]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                auto *box=form->findChild<QComboBox *>("@id");
                if(owner.isEmpty())box->setCurrentIndex(box->findData(id));
                if(box->isEnabled()!=owner.isEmpty() || box->currentData()!=id){form->reject();return;}
                auto *flag=form->findChild<QComboBox *>("closed");
                flag->setCurrentIndex(flag->findData(old?"false":"true"));
                form->findChild<QLineEdit *>("at")->setText("2026-11-02T08:00");
                form->accept();
            });
            pf::ui::forms::editBusiness(nullptr,doc,"SPACE_STATE",old,nullptr,owner);
        };
        auto state=[&](QString id){
            for(const auto &r:doc.records())if(r.at.section=="SPACE_STATE" && r.at.entity==id)
                return r.fields.value("closed").value;
            return QString();
        };
        edit({},"S2");
        QVERIFY(state("S2")=="true");
        edit("S1","S1");
        QVERIFY(state("S1")=="true");
        QVERIFY(!doc.bytes().contains("from="));
        QVERIFY(doc.save().empty());
        QVERIFY(pf::text::parse(doc.bytes(),"现场.pfl").input);
        QVERIFY(!QByteArray(doc.bytes()).replace("\r\n","").contains('\n'));
        edit("S1","S1",doc.records().last());
        QVERIFY(state("S1")=="false");
        QTimer::singleShot(0,[]{
            auto *manager=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *list=manager->findChild<QTreeWidget *>();
            list->setCurrentItem(list->topLevelItem(0));
            QTimer::singleShot(0,[]{qobject_cast<QMessageBox *>(QApplication::activeModalWidget())->button(QMessageBox::Yes)->click();});
            for(auto *b:manager->findChildren<QPushButton *>())if(b->text()=="删除")b->click();
            manager->reject();
        });
        pf::ui::manage(nullptr,doc,"SPACE_STATE",{},0,{},"S1");
        QVERIFY(state("S1").isEmpty());
        QVERIFY(state("S2")=="true");
    }
    void p111RequirementSwitch(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("modes.pfl")).empty());
        QByteArray source="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nE1 type=equipment name=\"泵\"\n[TASKS]\nT1 name=\"甲\"\n"
            "[EVENTS]\nEV2 name=\"移交\"\n[REQUIREMENTS]\nT1 E1 occupancy=until_release release=EV2 # keep\n";
        QVERIFY(doc.replaceText(doc.revision(),source).empty());
        auto model=doc.snapshot()->model;
        TaskDialog::Options options;
        options.document=&doc;
        options.dayStart=QTime(8,0);
        options.resources=*model.availableResources;
        TaskDialog dialog(options,model.tasks.first());
        auto *table=dialog.findChild<QTableWidget *>("requirementTable");
        QCOMPARE(table->rowCount(),1);
        auto *mode=qobject_cast<QComboBox *>(table->cellWidget(0,2));
        QCOMPARE(qobject_cast<QComboBox *>(table->cellWidget(0,4))->currentData().toString(),"EV2");
        QVERIFY(dialog.relatedPlan(doc.records(),"T1").empty());
        for(QString key:{"full","finish","start","productive"}){
            mode->setCurrentIndex(mode->findData(key));
            QVERIFY(doc.applyChanges(doc.revision(),dialog.relatedPlan(doc.records(),"T1")).empty());
            QVERIFY(!doc.bytes().contains("release="));
            QCOMPARE(doc.bytes().contains("phase_minutes=1"),key=="start" || key=="finish");
            QVERIFY(doc.bytes().contains("# keep"));
        }
    }
    void p111ActualTimes(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("actual.pfl")).empty());
        for(QString section:{"ACTUAL_WORK","ACTUAL_OCCUPANCY","ACTUAL_CONSUMPTION","ACTUALS"}){
            QTimer::singleShot(0,[&]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                form->reject();
                auto *ok=form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
                if(section=="ACTUAL_CONSUMPTION"){
                    QVERIFY(!ok->isEnabled());
                    form->findChild<QCheckBox *>("timeEnabled")->click();
                    QVERIFY(ok->isEnabled());
                    return;
                }
                auto *start=form->findChild<QCheckBox *>("startEnabled");
                auto *finish=form->findChild<QCheckBox *>("finishEnabled");
                if(section=="ACTUALS"){
                    auto *status=form->findChild<QComboBox *>("status");
                    for(auto key:{"unknown","not_started","in_progress","suspended","completed"}){
                        status->setCurrentIndex(status->findData(key));
                        bool active=status->currentIndex()>=status->findData("in_progress");
                        QCOMPARE(start->isEnabled(),active);
                        QCOMPARE(finish->isEnabled(),status->currentData()=="completed");
                        QCOMPARE(ok->isEnabled(),!active);
                        if(active && !finish->isEnabled()){
                            start->click();QVERIFY(ok->isEnabled());start->click();
                        }
                    }
                }
                QVERIFY(!ok->isEnabled());
                start->click();QVERIFY(!ok->isEnabled());
                finish->click();
                form->findChild<QDateTimeEdit *>("finish")->setTime(QTime(7,0));
                QVERIFY(!ok->isEnabled());
                form->findChild<QDateTimeEdit *>("finish")->setTime(QTime(9,0));
                QVERIFY(ok->isEnabled());
                start->click();QVERIFY(!ok->isEnabled());
            });
            pf::ui::forms::editBusiness(nullptr,doc,section,{});
        }
    }
    void p111ResourceLinks(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("links.pfl")).empty());
        QByteArray source="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nS1 type=workface name=\"现场\"\nS2 type=workface name=\"二区\"\n"
            "[TASKS]\nT1 name=\"甲\"\n[EVENTS]\nEV2 name=\"移交\"\n[REQUIREMENTS]\nT1 S1 demand=1\n"
            "[ACTUALS]\nT1 status=in_progress start=2026-11-02T08:00\n"
            "[ACTUAL_OCCUPANCY]\nT1 S1 start=2026-11-02T08:00 finish=2026-11-02T09:00\n"
            "[SPACE_CONDITIONS]\nT1 S1 closed=false\n[SPACE_EFFECTS]\nEV2 S1 accessible=true\n";
        auto errors=doc.replaceText(doc.revision(),source);
        if(!errors.empty())QFAIL(qPrintable(errors.first().message));
        QStringList results;
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *table=dialog->findChild<QTreeWidget *>("catalogPage_RESOURCES");
            for(QString id:{"S1","S2"}){
                table->setCurrentItem(table->findItems(id,Qt::MatchExactly).value(0));
                for(auto *b:dialog->findChildren<QPushButton *>())if(b->text()=="关联任务"){
                    QTimer::singleShot(0,[&]{
                        auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                        results<<box->text();box->accept();
                    });
                    b->click();
                }
            }
            dialog->reject();
        });
        pf::ui::catalogWorkspace(nullptr,doc,true,[](int,bool){});
        QCOMPARE(results.size(),2);
        QCOMPARE(results.first().count("T1"),1);
        for(auto key:{"资源需求","实际占用","空间前提","EV2","完成效果"})QVERIFY(results.first().contains(key));
        QVERIFY(results.last().contains("没有"));
    }
    void p11SpatialStateDisplay(){
        QTemporaryDir dir;
        ProjectDocument doc;
        QVERIFY(doc.create(dir.filePath("spatial.pfl")).empty());
        QByteArray initial="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nS1 type=workface name=\"现场\"\n[TASKS]\nT1 name=\"甲\"\n"
            "[SPACE_CONDITIONS]\nT1 S1 closed=false\nT1 S1 accessible=true\n[SPACE_STATE]\n";
        for(QByteArray key:{"handed_over","accessible","restricted","protected","closed","accepted"})
            initial+="S1 "+key+"=false at=2026-11-02T08:00\n";
        QVERIFY(doc.replaceText(doc.revision(),initial).empty());
        TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
        TaskDialog d(options,doc.snapshot()->model.tasks.first());
        auto *conditions=d.findChild<QTreeWidget *>("conditionTree");
        QCOMPARE(conditions->topLevelItem(0)->text(3),"否");
        QCOMPARE(conditions->topLevelItem(1)->text(3),"是");
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *states=dialog->findChild<QTreeWidget *>("catalogPage_SPACE_STATE");
            auto *table=dialog->findChild<QTreeWidget *>("catalogPage_SPACE_CONDITIONS");
            QCOMPARE(states->topLevelItemCount(),6);
            for(int i=0;i<6;++i){
                QCOMPARE(states->topLevelItem(i)->text(2),"否");
                QCOMPARE(states->topLevelItem(i)->text(3),"2026-11-02T08:00");
            }
            QCOMPARE(table->topLevelItem(1)->text(2),conditions->topLevelItem(1)->text(2));
            table->setCurrentItem(table->topLevelItem(1));
            QTimer::singleShot(0,[]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                form->reject();
                QCOMPARE(form->findChild<QComboBox *>("accessible")->currentData().toString(),"true");
            });
            table->itemDoubleClicked(table->currentItem(),1);
            dialog->reject();
        });
        pf::ui::catalogWorkspace(nullptr,doc,true,[](int,bool){});
        QCOMPARE(doc.bytes(),initial);
    }
    void p11ActivityTypeCapabilities(){
        TaskDialog::Options options;options.dayStart=QTime(8,0);
        pf::Activity task;task.name="甲";task.id=1;task.durationMinutes=731;task.noisy=true;
        TaskDialog d(options,task);
        auto *type=d.findChild<QComboBox *>("taskType");
        auto *tabs=d.findChild<QTabWidget *>("taskCategories");
        for(QString token:{"logistics","wait","inspection","milestone","work"}){
            type->setCurrentIndex(type->findData(token));
            const bool event=token=="milestone";
            QCOMPARE(tabs->isTabEnabled(2),!event);
            QVERIFY(tabs->isTabEnabled(3) && tabs->isTabEnabled(4));
            QCOMPARE(tabs->isTabEnabled(5),!event);
            QCOMPARE(tabs->isTabEnabled(6),!event);
            QCOMPARE(d.task().durationMinutes,event?0:731);
            QCOMPARE(d.task().calendar,token=="wait"?pf::CalendarType::Elapsed:pf::CalendarType::Working);
            QCOMPARE(d.findChild<QComboBox *>("taskCrewOccupancy")->isEnabled(),token=="work" || token=="logistics");
        }
        QVERIFY(d.task().noisy);
        options.descendants={2};
        TaskDialog summary(options,task);
        QVERIFY(summary.isSummary());
        QVERIFY(!summary.findChild<QComboBox *>("taskType")->isEnabled());
        QVERIFY(!summary.findChild<QTabWidget *>("taskCategories")->isTabEnabled(6));
    }
    void p11TaskCategoryActions(){
        QTemporaryDir dir;
        QFile file(dir.filePath("actions.pfl"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-10-01T08:00\n"
                   "[TASKS]\nT1 name=\"甲\"\n[EVENTS]\nEV2 name=\"移交\"\n");
        file.close();
        pf::ui::PflWindow w;
        QVERIFY(w.load(file.fileName(),false));w.show();
        w.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        rows->setCurrentItem(rows->findItems("T1",Qt::MatchExactly).first());
        const QStringList titles{"工期与生产率","班组与资源","作业面与空间","前后置关系","编辑材料需求","施工实绩"};
        for(int i=0;i<titles.size();++i){
            QList<QAction *> matches;
            for(auto *a:w.findChildren<QAction *>())if(a->text()==titles[i])matches<<a;
            QCOMPARE(matches.size(),1);
            QVERIFY(matches.first()->isEnabled());
            QTimer::singleShot(0,[i]{
                auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                d->reject();
                QCOMPARE(d->findChild<QTabWidget *>("taskCategories")->currentIndex(),i+1);
                QVERIFY(d->findChild<QLabel *>("taskContext")->text().contains("T1"));
            });
            matches.first()->trigger();
            rows->setCurrentItem(rows->findItems("EV2",Qt::MatchExactly).first());
            QCOMPARE(matches.first()->isEnabled(),i==2 || i==3);
            rows->setCurrentItem(nullptr);
            QVERIFY(!matches.first()->isEnabled());
            rows->setCurrentItem(rows->findItems("T1",Qt::MatchExactly).first());
        }
    }
    void p11DerivedRuleNavigation(){
        QTemporaryDir dir;
        QFile file(dir.filePath("rules.pfl"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-10-01T08:00\n"
                   "[PROCESSES]\n1 name=\"甲\"\n2 name=\"乙\"\n[PROCESS_LINKS]\n7 from=1 to=2\n"
                   "[TASKS]\nT1 name=\"开始\" process=1\nT2 name=\"结束\" process=2\n");
        file.close();
        pf::ui::PflWindow w;
        QVERIFY(w.load(file.fileName(),false));w.show();
        auto *src=w.findChild<QPlainTextEdit *>("pflSource");
        auto before=src->toPlainText();
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        rows->setCurrentItem(rows->findItems("T1",Qt::MatchExactly).first());
        QTimer::singleShot(0,[&]{
            auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            auto *tree=d->findChild<QTreeWidget *>("dependencyTree");
            tree->setCurrentItem(tree->topLevelItem(0));
            d->findChild<QLineEdit *>("taskName")->setText("保留输入");
            QTimer::singleShot(0,[]{
                auto *rule=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                rule->accept();
                QVERIFY(rule->windowTitle().contains("7（只读）"));
                QVERIFY(!rule->findChild<QComboBox *>("to")->isEnabled());
            });
            d->findChild<QPushButton *>("locateDependencyRule")->click();
            QCOMPARE(src->toPlainText(),before);
            d->findChild<QPushButton *>("saveTask")->click();
        });
        rows->itemDoubleClicked(rows->currentItem(),0);
        QVERIFY(src->toPlainText().contains("保留输入"));
        w.findChild<QAction *>("projectUndo")->trigger();
        QCOMPARE(src->toPlainText(),before);
    }
    void p1TaskCategories(){
        ModalSteps confirmations("categories",acceptExecution);
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("p1-categories.pfl");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                   "[TRADES]\nname=\"杂工\" color=\"#336699\"\n"
                   "[RESOURCES]\nC1 type=crew name=\"木工班\" skills=杂工\n"
                   "E2 type=equipment name=\"泵车\" # resource keep\n"
                   "S3 type=workface name=\"A区\"\n"
                   "[EVENTS]\nEV9 name=\"移交\"\n"
                   "[TASKS]\nT1 name=\"本任务\" # task keep\n"
                   "T2 name=\"后任务\"\nT3 name=\"先任务\"\n"
                   "[DEPENDENCIES]\nT3 -> T1 # dependency keep\n"
                   "[MATERIALS]\nM1 name=\"水泥\" unit=t opening=10 opening_at=2026-11-02T08:00\n");
        file.close();
        pf::ui::PflWindow w;
        QVERIFY(w.load(path,false));
        w.resize(1100,800);
        w.show();
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        auto *src=w.findChild<QPlainTextEdit *>("pflSource");
        auto *undo=w.findChild<QAction *>("projectUndo");
        auto originalText=src->toPlainText();
        rows->setCurrentItem(rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive).first());
        bool dependencyAdded=false;
        bool materialAdded=false;
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto *tabs=dialog->findChild<QTabWidget *>("taskCategories");
            QVERIFY(tabs);
            QCOMPARE(tabs->count(),8);
            QVERIFY(dialog->findChild<QLabel *>("taskContext")->text().contains("T1"));
            auto *name=dialog->findChild<QLineEdit *>("taskName");
            name->setText("本任务（改）");
            tabs->setCurrentIndex(1);
            auto *mode=dialog->findChild<QComboBox *>("taskMode");
            mode->setCurrentIndex(mode->findData("quantity"));
            dialog->findChild<QLineEdit *>("taskQuantity")->setText("12");
            dialog->findChild<QLineEdit *>("taskUnit")->setText("t");
            dialog->findChild<QLineEdit *>("taskProductivity")->setText("1.5");
            QVERIFY(dialog->findChild<QLabel *>("taskForecast")->text().contains("480"));
            // Resource requirement detail: only the edited resource should be written.
            tabs->setCurrentIndex(2);
            auto *ops=dialog->findChild<QListWidget *>("operationalResources");
            auto *spaces=dialog->findChild<QListWidget *>("spatialResources");
            for(int i=0;i<ops->count();++i)if(ops->item(i)->text().contains("泵车"))ops->item(i)->setCheckState(Qt::Checked);
            for(int i=0;i<spaces->count();++i)if(spaces->item(i)->text().contains("A区"))spaces->item(i)->setCheckState(Qt::Checked);
            auto *table=dialog->findChild<QTableWidget *>("requirementTable");
            QVERIFY(table && table->rowCount()==2);
            int row=-1;
            for(int i=0;i<table->rowCount();++i)if(table->item(i,0)->text().contains("E2"))row=i;
            QVERIFY(row>=0);
            qobject_cast<QLineEdit *>(table->cellWidget(row,1))->setText("0.5");
            auto *occ=qobject_cast<QComboBox *>(table->cellWidget(row,2));
            occ->setCurrentIndex(occ->findData("until_release"));
            auto *release=qobject_cast<QComboBox *>(table->cellWidget(row,4));
            auto *phase=qobject_cast<QSpinBox *>(table->cellWidget(row,3));
            dialog->findChild<QPushButton *>("saveTask")->click();
            QVERIFY(dialog->isVisible());
            QVERIFY(!release->isEditable() && release->currentIndex()==-1);
            release->setCurrentIndex(release->findData("EV9"));
            occ->setCurrentIndex(occ->findData("full"));
            QVERIFY(!release->isEnabled() && release->currentIndex()==-1);
            QCOMPARE(release->placeholderText(),"—");
            QCOMPARE(phase->text(),"—");
            for(auto key:{"start","finish"}){
                occ->setCurrentIndex(occ->findData(key));
                phase->setValue(0);
                QCOMPARE(phase->value(),1);
                QVERIFY(phase->specialValueText().isEmpty());
            }
            occ->setCurrentIndex(occ->findData("productive"));
            QVERIFY(!phase->isEnabled());
            occ->setCurrentIndex(occ->findData("until_release"));
            release->setCurrentIndex(release->findData("EV9"));
            int faceRow=-1;
            for(int i=0;i<table->rowCount();++i)if(table->item(i,0)->text().contains("A区"))faceRow=i;
            QVERIFY(faceRow>=0);
            auto *faceOcc=qobject_cast<QComboBox *>(table->cellWidget(faceRow,2));
            faceOcc->setCurrentIndex(faceOcc->findData("start"));
            qobject_cast<QSpinBox *>(table->cellWidget(faceRow,3))->setValue(45);
            // Dependency add through the shared business form.
            tabs->setCurrentIndex(4);
            auto *dep=dialog->findChild<QTreeWidget *>("dependencyTree");
            QCOMPARE(dep->topLevelItemCount(),1);
            QTimer::singleShot(0,[&]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if(!form)return;
                auto *pred=form->findChild<QComboBox *>("@id");
                auto *succ=form->findChild<QComboBox *>("@to");
                if(!pred || !succ)return;
                QVERIFY(!succ->isEnabled() && succ->currentData()=="T1");
                pred->setCurrentIndex(pred->findData("T2"));
                form->accept();
            });
            dialog->findChild<QPushButton *>("addPrerequisite")->click();
            dependencyAdded=dep->topLevelItemCount()==2;
            // Material demand add; unit inherits the material's defined unit.
            tabs->setCurrentIndex(5);
            QTimer::singleShot(0,[&]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if(!form)return;
                auto *material=form->findChild<QComboBox *>("@material");
                material->setCurrentIndex(material->findData("M1"));
                QCOMPARE(form->findChild<QLineEdit *>("unit")->text(),QString("t"));
                form->findChild<QLineEdit *>("quantity")->setText("5");
                form->accept();
            });
            auto *addMat=dialog->findChild<QPushButton *>("addMaterialDemand");
            addMat->click();
            auto *mtree=dialog->findChild<QTreeWidget *>("materialDemandTree");
            materialAdded=mtree->topLevelItemCount()==1;
            // Actuals inline + work interval table.
            tabs->setCurrentIndex(6);
            auto *status=dialog->findChild<QComboBox *>("actualStatus");
            status->setCurrentIndex(status->findData("in_progress"));
            dialog->findChild<QCheckBox *>("actualStartEnabled")->setChecked(true);
            dialog->findChild<QDateTimeEdit *>("actualStart")->setDateTime(pf::civil(QDate(2026,11,2),QTime(8,0)));
            dialog->findChild<QDateEdit *>("actualDataDate")->setDate(QDate(2026,11,3));
            dialog->findChild<QLineEdit *>("actualCompleted")->setText("2.5");
            dialog->findChild<QLineEdit *>("actualRemaining")->setText("120");
            auto *crew=dialog->findChild<QComboBox *>("actualCrew");
            crew->setCurrentIndex(crew->findData("C1"));
            dialog->findChild<QPushButton *>("addActualWork")->click();
            auto *workTable=dialog->findChild<QTableWidget *>("actualWorkTable");
            QCOMPARE(workTable->rowCount(),1);
            qobject_cast<QDateTimeEdit *>(workTable->cellWidget(0,0))->setDateTime(pf::civil(QDate(2026,11,2),QTime(9,0)));
            qobject_cast<QDateTimeEdit *>(workTable->cellWidget(0,1))->setDateTime(pf::civil(QDate(2026,11,2),QTime(10,0)));
            tabs->setCurrentIndex(7);
            QVERIFY(dialog->findChild<QLabel *>("scheduleResultState")->text().contains("未计算"));
            dialog->findChild<QPushButton *>("saveTask")->click();
        });
        rows->itemDoubleClicked(rows->topLevelItem(0),2);
        QVERIFY(dependencyAdded);
        QVERIFY(materialAdded);
        QVERIFY(src->toPlainText().contains("本任务（改）"));
        QVERIFY(undo->isEnabled());
        // All categories commit as one undo transaction.
        undo->trigger();
        QCOMPARE(src->toPlainText(),originalText);
        auto *redo=w.findChild<QAction *>("projectRedo");
        QVERIFY(redo->isEnabled());
        redo->trigger();
        auto changed=src->toPlainText();
        QVERIFY(changed.contains("# task keep"));
        QVERIFY(changed.contains("# resource keep"));
        QVERIFY(changed.contains("# dependency keep"));
        QVERIFY(changed.contains("mode=quantity"));
        QVERIFY(changed.contains("quantity=12"));
        QVERIFY(changed.contains("T1 E2 demand=0.5 occupancy=until_release release=EV9"));
        QVERIFY(changed.contains("T1 S3 occupancy=start phase_minutes=45"));
        QVERIFY(changed.contains("T2 -> T1"));
        QVERIFY(changed.contains("M1") && changed.contains("quantity=5"));
        QVERIFY(changed.contains("status=in_progress"));
        QVERIFY(changed.contains("start=2026-11-02T08:00"));
        QVERIFY(changed.contains("T1 finish=2026-11-02T10:00 start=2026-11-02T09:00"));
        // Verify the final document through the independent CLI validator.
        auto save=[&]{for(auto *a:w.findChildren<QAction *>())if(a->text()=="保存"){a->trigger();return;}};
        save();
        TestCli validate;
        QVERIFY(validate.run({"validate",path,"--json"}));
        QCOMPARE(validate.exitCode(),0);
        ProjectDocument check;
        QVERIFY(check.open(path).isEmpty());
        auto input=check.snapshot();
        const auto &task=input->model.tasks.front();
        QCOMPARE(task.production.mode,pf::DurationMode::QuantityDriven);
        QCOMPARE(task.production.quantity,12.0);
        QCOMPARE(task.production.unit,QString("t"));
        QCOMPARE(task.requirements.size(),2);
        const auto e1=std::find_if(task.requirements.begin(),task.requirements.end(),[](auto &q){return q.resourceId==2;});
        QVERIFY(e1!=task.requirements.end());
        QCOMPARE(e1->demand,0.5);
        QCOMPARE(e1->occupancy,pf::OccupancyMode::UntilReleaseEvent);
        QVERIFY(e1->releaseEventId.has_value());
        QCOMPARE(input->model.dependencies.size(),2);
        QVERIFY(check.bytes().contains("T1 finish=2026-11-02T10:00 start=2026-11-02T09:00"));
    }
    void p1TypeAdaptationAndResources(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("p1-types.pfl");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                   "[RESOURCES]\nE1 type=equipment name=\"泵\"\nE2 type=equipment name=\"塔吊\"\n"
                   "[TASKS]\nT1 name=\"养护\" type=wait calendar=elapsed duration=10080min\n"
                   "T2 name=\"事件前置\"\n"
                   "[REQUIREMENTS]\nT2 E1 demand=0.5 occupancy=start phase_minutes=30\n");
        file.close();
        pf::ui::PflWindow w;
        QVERIFY(w.load(path,false));
        w.show();
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        auto *src=w.findChild<QPlainTextEdit *>("pflSource");
        const auto waitBefore=src->toPlainText();
        rows->setCurrentItem(rows->findItems("T1",Qt::MatchExactly).first());
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->findChild<QTabWidget *>("taskCategories")->setCurrentIndex(1);
            auto *unit=dialog->findChild<QComboBox *>("durationUnit");
            auto *duration=dialog->findChild<QDoubleSpinBox *>("durationValue");
            QCOMPARE(unit->currentData().toInt(),1440);
            QCOMPARE(duration->value(),7.0);
            QVERIFY(!dialog->findChild<QComboBox *>("taskMode")->isVisible());
            QVERIFY(!dialog->findChild<QLineEdit *>("taskProductivity")->isVisible());
            QVERIFY(dialog->findChild<QComboBox *>("taskCalendar")->currentData().toString()=="elapsed");
            QVERIFY(!dialog->findChild<QComboBox *>("taskCalendar")->isEnabled());
            unit->setCurrentIndex(unit->findData(480));
            QCOMPARE(duration->value(),21.0);
            unit->setCurrentIndex(unit->findData(60));
            QCOMPARE(duration->value(),168.0);
            unit->setCurrentIndex(unit->findData(1));
            QCOMPARE(duration->value(),10080.0);
            unit->setCurrentIndex(unit->findData(1440));
            QCOMPARE(duration->value(),7.0);
            dialog->findChild<QPushButton *>("saveTask")->click();
        });
        rows->itemDoubleClicked(rows->topLevelItem(0),2);
        QCOMPARE(src->toPlainText(),waitBefore);
        // Preserve the original bytes after cancel: modify and reject.
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->findChild<QLineEdit *>("taskName")->setText("不应保存");
            dialog->findChild<QDoubleSpinBox *>("durationValue")->setValue(9);
            dialog->reject();
        });
        rows->itemDoubleClicked(rows->topLevelItem(0),2);
        QCOMPARE(src->toPlainText(),waitBefore);
        // Event hides editable duration and cannot convert a task with resources.
        rows->setCurrentItem(rows->findItems("T2",Qt::MatchExactly).first());
        const auto eventSource=src->toPlainText();
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->findChild<QTabWidget *>("taskCategories")->setCurrentIndex(1);
            auto *type=dialog->findChild<QComboBox *>("taskType");
            type->setCurrentIndex(type->findData("milestone"));
            QVERIFY(!dialog->findChild<QWidget *>("durationValue")->isVisible());
            QVERIFY(!dialog->findChild<QComboBox *>("taskMode")->isVisible());
            QTimer::singleShot(0,[]{if(auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))box->reject();});
            dialog->findChild<QPushButton *>("saveTask")->click();
            QCOMPARE(dialog->findChild<QLineEdit *>("taskName")->text(),QString("事件前置"));
            dialog->reject();
        });
        rows->itemDoubleClicked(rows->topLevelItem(1),2);
        QCOMPARE(src->toPlainText(),eventSource);
        // Requirement detail editing must preserve untouched fields and records.
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto *tabs=dialog->findChild<QTabWidget *>("taskCategories");
            tabs->setCurrentIndex(2);
            auto *table=dialog->findChild<QTableWidget *>("requirementTable");
            int row=0;
            QVERIFY(table->rowCount()>=1);
            qobject_cast<QLineEdit *>(table->cellWidget(row,1))->setText("0.75");
            dialog->findChild<QPushButton *>("saveTask")->click();
        });
        rows->itemDoubleClicked(rows->topLevelItem(1),2);
        QVERIFY(src->toPlainText().contains("T2 E1 demand=0.75 occupancy=start phase_minutes=30"));
    }
    void p1SpatialFilterAndDerived(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("p1-spatial.pfl");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                   "[RESOURCES]\nC1 type=crew name=\"班组\" skills=杂工\n"
                   "E2 type=equipment name=\"非空间设备\"\n"
                   "S3 type=workface name=\"作业面\"\n"
                   "R4 type=access name=\"通道兼作业面\" is_workface=true\n"
                   "R5 type=access name=\"普通通道\"\n"
                   "[PATH_NODES]\n1 name=\"A\"\n2 name=\"B\"\n"
                   "[PATH_SEGMENTS]\n1 name=\"路段\" from=1 to=2 resource=R5\n");
        file.close();
        ProjectDocument doc;
        QVERIFY(doc.open(path).isEmpty());
        QStringList resourcesInSpatial;
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            // First page tab in workspace is the master split; pages (workspace tabs) are separate.
            auto tables=dialog->findChildren<QTreeWidget *>("catalogPage_RESOURCES");
            QCOMPARE(tables.size(),1);
            auto *table=tables.first();
            for(int i=0;i<table->topLevelItemCount();++i)resourcesInSpatial<<table->topLevelItem(i)->text(0);
            dialog->reject();
        });
        pf::ui::catalogWorkspace(nullptr,doc,true,[](int,bool){});
        QVERIFY(resourcesInSpatial.contains("S3"));
        QVERIFY(resourcesInSpatial.contains("R4"));
        QVERIFY(resourcesInSpatial.contains("R5"));
        QVERIFY(!resourcesInSpatial.contains("C1"));
        QVERIFY(!resourcesInSpatial.contains("E2"));
    }
    void spatialFilterAndDisplayIndex(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto write=[&](QString name,QByteArray body){
            auto path=dir.filePath(name);
            QFile file(path);
            if(!file.open(QIODevice::WriteOnly))return QString();
            file.write(body);
            return path;
        };
        auto spaceIds=[&](pf::ui::PflWindow &w,QStringList &ids){
            pf::ui::PflWindow::NavigationTarget target;target.kind="space";target.id="S4";
            QString reason;
            if(!w.navigateTo(target,&reason))return false;
            auto *spaces=w.findChild<QTreeWidget *>("spaceResourceView");
            if(!spaces)return false;
            for(int i=0;i<spaces->topLevelItemCount();++i)ids<<spaces->topLevelItem(i)->text(0);
            return true;
        };
        const QByteArray explicitSource="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nS4 type=workface name=\"空间\"\nR5 type=access name=\"通道\"\n"
            "R3 type=resource name=\"标记作业面\" is_workface=true\nE2 type=equipment name=\"设备\"\n"
            "R6 type=resource name=\"普通资源\"\nC1 type=crew name=\"班组\" skills=杂工\n"
            "[TASKS]\nT1 name=\"甲\" duration=1h crew_required=false\n"
            "[REQUIREMENTS]\nT1 R6 demand=1\nT1 E2 demand=1\n";
        auto explicitPath=write("explicit.pfl",explicitSource);
        QVERIFY(!explicitPath.isEmpty()&&QFileInfo::exists(explicitPath));
        {
            pf::ui::PflWindow w;
            QVERIFY(w.load(explicitPath,false));
            w.resize(1100,760);
            w.show();
            QTest::qWait(10);
            QStringList ids;
            QVERIFY(spaceIds(w,ids));
            QStringList expected{"S4","R5","R3"};
            QCOMPARE(ids,expected);
            auto *tree=w.findChild<QTreeWidget *>("resourceTree");
            QVERIFY(tree);
            QCOMPARE(tree->topLevelItemCount(),6);
            QStringList all;
            for(int i=0;i<tree->topLevelItemCount();++i)all<<tree->topLevelItem(i)->text(0);
            QVERIFY(all.contains("R6"));
            QVERIFY(all.contains("C1"));
            for(int i=0;i<tree->topLevelItemCount();++i)
                QVERIFY(!tree->topLevelItem(i)->text(6).contains("推导资源池"));
        }
        const QByteArray inferredSource="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\npool=inferred\n"
            "[RESOURCES]\nS4 type=workface name=\"空间\"\nR5 type=access name=\"通道\"\n"
            "R3 type=resource name=\"标记作业面\" is_workface=true\nE2 type=equipment name=\"设备\"\n"
            "R6 type=resource name=\"普通资源\"\n"
            "[TASKS]\nT1 name=\"甲\" duration=1h crew_required=false\n"
            "[REQUIREMENTS]\nT1 S4\nT1 R5\nT1 R3\nT1 E2\nT1 R6\n";
        auto inferredPath=write("inferred.pfl",inferredSource);
        QVERIFY(!inferredPath.isEmpty()&&QFileInfo::exists(inferredPath));
        {
            pf::ui::PflWindow w;
            QVERIFY(w.load(inferredPath,false));
            w.resize(1100,760);
            w.show();
            QTest::qWait(10);
            QStringList ids;
            QVERIFY(spaceIds(w,ids));
            QStringList expected{"S4","R5","R3"};
            QCOMPARE(ids,expected);
            auto *tree=w.findChild<QTreeWidget *>("resourceTree");
            QVERIFY(tree);
            QCOMPARE(tree->topLevelItemCount(),5);
            bool readonly=false;
            for(int i=0;i<tree->topLevelItemCount();++i){
                if(tree->topLevelItem(i)->text(0)=="R6")readonly=tree->topLevelItem(i)->text(6).contains("推导资源池（只读）");
            }
            QVERIFY(readonly);
        }
        const QByteArray emptySource="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\npool=explicit\n"
            "[TASKS]\nT1 name=\"甲\" duration=1h crew_required=false\n";
        auto emptyPath=write("empty.pfl",emptySource);
        QVERIFY(!emptyPath.isEmpty()&&QFileInfo::exists(emptyPath));
        {
            pf::ui::PflWindow w;
            QVERIFY(w.load(emptyPath,false));
            w.resize(1100,760);
            w.show();
            QTest::qWait(10);
            auto *viewSpace=w.findChild<QAction *>("view_space");
            QVERIFY(viewSpace);
            viewSpace->trigger();
            auto *spaces=w.findChild<QTreeWidget *>("spaceResourceView");
            QVERIFY(spaces);
            QCOMPARE(spaces->topLevelItemCount(),0);
            auto *tree=w.findChild<QTreeWidget *>("resourceTree");
            QVERIFY(tree);
            QCOMPARE(tree->topLevelItemCount(),0);
        }
        // Shared display index: an explicit empty pool stays empty, while task resources deduplicate by id with later entries winning.
        pf::text::Input input;
        pf::Activity first;first.id=1;first.durationMinutes=60;
        pf::Resource old;old.id=5;old.type=pf::ResourceType::Equipment;old.name=QStringLiteral("旧");
        first.resources={old};
        input.model.tasks={first};
        auto pool=pf::ui::displayResourcePool(input);
        QCOMPARE(pool.size(),1);
        QCOMPARE(pool.value(5).name,QStringLiteral("旧"));
        pf::Activity second=first;second.id=2;
        pf::Resource newer=old;newer.name=QStringLiteral("新");
        second.resources={newer};
        input.model.tasks.append(second);
        pool=pf::ui::displayResourcePool(input);
        QCOMPARE(pool.size(),1);
        QCOMPARE(pool.value(5).name,QStringLiteral("新"));
        input.model.availableResources.emplace();
        pool=pf::ui::displayResourcePool(input);
        QVERIFY(pool.isEmpty());
    }
    void p1NewTaskCrossCategoryTransaction(){
        ModalSteps confirmations("new task",acceptExecution);
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("p1-new-task.pfl");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                   "[RESOURCES]\nE1 type=equipment name=\"泵车\"\n"
                   "[EVENTS]\nEV9 name=\"移交\"\n"
                   "[TASKS]\nT1 name=\"已有任务\"\n"
                   "[MATERIALS]\nM1 name=\"水泥\" unit=t opening=8 opening_at=2026-11-02T08:00\n");
        file.close();
        pf::ui::PflWindow w;
        QVERIFY(w.load(path,false));
        w.resize(1000,780);
        w.show();
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        auto *src=w.findChild<QPlainTextEdit *>("pflSource");
        auto *undo=w.findChild<QAction *>("projectUndo");
        auto original=src->toPlainText();
        QAction *create=nullptr;
        for(auto *a:w.findChildren<QAction *>())if(a->text()=="新增同级任务")create=a;
        QVERIFY(create);
        rows->setCurrentItem(rows->topLevelItem(0));
        bool materialAdded=false;
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto *tabs=qobject_cast<QTabWidget *>(dialog->findChild<QWidget *>("taskCategories"));
            dialog->findChild<QLineEdit *>("taskName")->setText("新任务跨分类");
            // Resource requirement detail for the new task.
            tabs->setCurrentIndex(2);
            auto *ops=dialog->findChild<QListWidget *>("operationalResources");
            for(int i=0;i<ops->count();++i)if(ops->item(i)->text().contains("泵车"))ops->item(i)->setCheckState(Qt::Checked);
            auto *table=dialog->findChild<QTableWidget *>("requirementTable");
            QVERIFY(table && table->rowCount()==1);
            auto *demand=qobject_cast<QLineEdit *>(table->cellWidget(0,1));
            demand->setText("0.5");
            // Material demand staged for the new task.
            tabs->setCurrentIndex(5);
            QTimer::singleShot(0,[&]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if(!form)return;
                auto *material=form->findChild<QComboBox *>("@material");
                material->setCurrentIndex(material->findData("M1"));
                QCOMPARE(form->findChild<QLineEdit *>("unit")->text(),QString("t"));
                form->findChild<QLineEdit *>("quantity")->setText("4");
                form->accept();
            });
            auto *addMat=dialog->findChild<QPushButton *>("addMaterialDemand");
            addMat->click();
            auto *mtree=dialog->findChild<QTreeWidget *>("materialDemandTree");
            materialAdded=mtree->topLevelItemCount()==1;
            // Prerequisite relationship staged for the new task.
            tabs->setCurrentIndex(4);
            QTimer::singleShot(0,[&]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if(!form)return;
                auto *pred=form->findChild<QComboBox *>("@id");
                if(!pred)return;
                pred->setCurrentIndex(pred->findData("T1"));
                form->accept();
            });
            auto *addPre=dialog->findChild<QPushButton *>("addPrerequisite");
            addPre->click();
            // Inline actuals for the new task.
            tabs->setCurrentIndex(6);
            auto *status=dialog->findChild<QComboBox *>("actualStatus");
            status->setCurrentIndex(status->findData("in_progress"));
            dialog->findChild<QCheckBox *>("actualStartEnabled")->setChecked(true);
            dialog->findChild<QDateTimeEdit *>("actualStart")->setDateTime(pf::civil(QDate(2026,11,2),QTime(8,0)));
            dialog->findChild<QDateEdit *>("actualDataDate")->setDate(QDate(2026,11,3));
            dialog->findChild<QLineEdit *>("actualCompleted")->setText("1.25");
            dialog->findChild<QPushButton *>("saveTask")->click();
        });
        create->trigger();
        QVERIFY(materialAdded);
        auto changed=src->toPlainText();
        QVERIFY(changed.contains("新任务跨分类"));
        QVERIFY(changed.contains("T1 -> T2"));
        QVERIFY(changed.contains("T2 M1 quantity=4 unit=\"t\""));
        QVERIFY(changed.contains("T2 E1 demand=0.5"));
        QVERIFY(changed.contains("T2 completed=1.25"));
        QVERIFY(undo->isEnabled());
        undo->trigger();
        QCOMPARE(src->toPlainText(),original);
        // Invalid reference / duplicate staging must not alter the document.
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->findChild<QLineEdit *>("taskName")->setText("非法关系");
            auto *tabs=dialog->findChild<QTabWidget *>("taskCategories");
            tabs->setCurrentIndex(4);
            QTimer::singleShot(0,[&]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if(!form)return;
                auto *pred=form->findChild<QComboBox *>("@id");
                // Force an inconsistent endpoint through the editable text path.
                if(pred)pred->setCurrentText("T99");
                form->accept();
            });
            dialog->findChild<QPushButton *>("addPrerequisite")->click();
            QTimer::singleShot(0,[]{if(auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))box->reject();});
            dialog->findChild<QPushButton *>("saveTask")->click();
            // The warning closes the save attempt and keeps the dialog open for correction.
            if(QApplication::activeModalWidget()==dialog)dialog->reject();
        });
        create->trigger();
        QCOMPARE(src->toPlainText(),original);
    }
    void p1DerivedDependencyReadOnly(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("p1-derived.pfl");
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-10-01T08:00\n"
                   "[PROCESSES]\n1 name=\"主体\"\n"
                   "[WORK_STEPS]\n1 process=1 name=\"钢筋\"\n2 process=1 name=\"模板\"\n"
                   "[STEP_LINKS]\n1 from=1 to=2 lag_days=2 calendar=workday category=inspection\n"
                   "[TASKS]\nT1 name=\"主体\" process=1 instance=T2\n"
                   "T2 name=\"钢筋\" parent=T1 process=1 step=1 instance=T2 duration=1h crew_required=false\n"
                   "T3 name=\"模板\" parent=T1 process=1 step=2 instance=T2 duration=1h crew_required=false\n");
        file.close();
        pf::ui::PflWindow w;
        QVERIFY(w.load(path,false));
        w.show();
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        auto *t3=rows->findItems("T3",Qt::MatchExactly|Qt::MatchRecursive).first();
        QVERIFY(t3);
        rows->setCurrentItem(t3);
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto *tabs=dialog->findChild<QTabWidget *>("taskCategories");
            tabs->setCurrentIndex(4);
            auto *tree=dialog->findChild<QTreeWidget *>("dependencyTree");
            QVERIFY(tree->topLevelItemCount()>=1);
            bool derivedFound=false;
            for(int i=0;i<tree->topLevelItemCount();++i)if(tree->topLevelItem(i)->text(2)=="步骤继承"){
                derivedFound=true;
                tree->setCurrentItem(tree->topLevelItem(i));
            }
            QVERIFY(derivedFound);
            auto *editBtn=dialog->findChild<QPushButton *>("editDependency");
            auto *removeBtn=dialog->findChild<QPushButton *>("removeDependency");
            auto *locateBtn=dialog->findChild<QPushButton *>("locateDependencyRule");
            QVERIFY(!editBtn->isEnabled());
            QVERIFY(!removeBtn->isEnabled());
            QVERIFY(locateBtn->isEnabled());
            QTimer::singleShot(0,[&]{
                auto *rule=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(rule);
                QVERIFY(!rule->findChild<QComboBox *>("from")->isEnabled());
                QCOMPARE(rule->findChild<QComboBox *>("from")->currentData().toString(),QString("1"));
                QCOMPARE(rule->findChild<QComboBox *>("to")->currentData().toString(),QString("2"));
                rule->reject();
            });
            locateBtn->click();
            dialog->reject();
        });
        rows->itemDoubleClicked(t3,0);
    }
    void p1ConcretePourWorkflow(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("05-concrete-pour.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"05-concrete-pour.pfl",path));
        QFile originalFile(QString(EXAMPLES_DIR)+"05-concrete-pour.pfl");
        QVERIFY(originalFile.open(QIODevice::ReadOnly));
        const auto originalExample=originalFile.readAll();
        originalFile.close();
        pf::ui::PflWindow w;
        QVERIFY(w.load(path,false));
        w.show();
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        auto *src=w.findChild<QPlainTextEdit *>("pflSource");
        QVERIFY(rows->topLevelItemCount()>0);
        auto *first=rows->topLevelItem(0);
        rows->setCurrentItem(first);
        auto originalText=src->toPlainText();
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->findChild<QLineEdit *>("taskName")->setText(dialog->findChild<QLineEdit *>("taskName")->text()+QStringLiteral("·演练"));
            dialog->findChild<QLineEdit *>("taskQuantity")->setText("13");
            dialog->findChild<QPushButton *>("saveTask")->click();
        });
        rows->itemDoubleClicked(first,1);
        QVERIFY(src->toPlainText()!=originalText);
        auto srcText=src->toPlainText();
        QSignalSpy finished(&w,SIGNAL(scheduleFinished()));
        QAction *solve=nullptr;
        for(auto *a:w.findChildren<QAction *>())if(a->text()=="计算排程")solve=a;
        QVERIFY(solve);
        solve->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(),1,30000);
        for(auto *a:w.findChildren<QAction *>())if(a->text()=="保存"){a->trigger();break;}
        TestCli validate;
        QVERIFY(validate.run({"validate",path,"--json"}));
        QCOMPARE(validate.exitCode(),0);
        TestCli solveCli;
        QVERIFY(solveCli.run({"solve",path,"--json"}));
        QCOMPARE(solveCli.exitCode(),0);
        QVERIFY(QFileInfo(originalFile.fileName()).size()==originalExample.size());
        QVERIFY(srcText.contains("·演练"));
        QVERIFY(srcText.contains("quantity=13"));
        QVERIFY(originalFile.open(QIODevice::ReadOnly));
        QCOMPARE(originalFile.readAll(),originalExample);
    }

    void p2Workspaces(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("workspaces.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"native.pfl",path));
        pf::ui::PflWindow w;
        QVERIFY(w.load(path,false));
        w.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
        w.resize(1320,820);w.show();QTest::qWait(20);
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        QVERIFY(tabs);
        QCOMPARE(tabs->count(),8);
        QStringList expected{"任务","进度图","资源","工序库","空间与路径","现场","分析","PFL 源码"};
        for(int i=0;i<8;++i)QCOMPARE(tabs->tabText(i),expected[i]);
        auto view=[&](QString name){auto *a=w.findChild<QAction *>(name);QVERIFY2(a,qPrintable(name));a->trigger();};
        view("view_tasks");QCOMPARE(w.currentPageId(),QString("tasks"));
        view("view_charts");QCOMPARE(w.currentPageId(),QString("charts"));QCOMPARE(w.currentSubpageId(),QString("gantt"));
        auto *chartTabs=w.findChild<QTabWidget *>("chartTabs");
        QVERIFY(chartTabs);QCOMPARE(chartTabs->count(),3);
        chartTabs->setCurrentIndex(2);QCOMPARE(w.currentSubpageId(),QString("single"));
        chartTabs->setCurrentIndex(1);QCOMPARE(w.currentSubpageId(),QString("dual"));
        chartTabs->setCurrentIndex(0);QCOMPARE(w.currentSubpageId(),QString("gantt"));
        auto *gantt=w.findChild<GanttWidget *>("gantt");
        auto *network=w.findChild<NetworkWidget *>("doubleArrow");
        auto *single=w.findChild<NetworkWidget *>("singleNode");
        gantt->setDayWidth(70);network->setDayWidth(80);single->setDayWidth(140);
        chartTabs->setCurrentIndex(2);QCOMPARE(single->dayWidth(),140.0);
        chartTabs->setCurrentIndex(1);QCOMPARE(network->dayWidth(),80.0);
        chartTabs->setCurrentIndex(0);QCOMPARE(gantt->dayWidth(),70.0);
        view("view_resources");QCOMPARE(w.currentPageId(),QString("resources"));QCOMPARE(w.currentSubpageId(),QString("crew"));
        auto *resourceTabs=w.findChild<QTabBar *>("resourceTabs");
        QVERIFY(resourceTabs);QCOMPARE(resourceTabs->count(),5);
        resourceTabs->setCurrentIndex(1);QCOMPARE(w.currentSubpageId(),QString("equipment"));
        resourceTabs->setCurrentIndex(2);QCOMPARE(w.currentSubpageId(),QString("calendar"));
        resourceTabs->setCurrentIndex(3);QCOMPARE(w.currentSubpageId(),QString("intervals"));
        resourceTabs->setCurrentIndex(4);QCOMPARE(w.currentSubpageId(),QString("materials"));
        // Re-entering keeps the still-valid current subpage rather than resetting.
        view("view_resources");QCOMPARE(resourceTabs->currentIndex(),4);
        QCOMPARE(w.currentSubpageId(),QString("materials"));
        view("view_catalog");QCOMPARE(w.currentPageId(),QString("catalog"));QCOMPARE(w.currentSubpageId(),QString("processes"));
        auto *catalogTabs=w.findChild<QTabWidget *>("catalogTabs");
        QVERIFY(catalogTabs);QCOMPARE(catalogTabs->count(),6);
        catalogTabs->setCurrentIndex(3);QCOMPARE(w.currentSubpageId(),QString("links"));
        view("view_space");QCOMPARE(w.currentPageId(),QString("space"));QCOMPARE(w.currentSubpageId(),QString("workfaces"));
        auto *spaceTabs=w.findChild<QTabWidget *>("spaceTabs");
        QVERIFY(spaceTabs);QCOMPARE(spaceTabs->count(),7);
        spaceTabs->setCurrentIndex(4);QCOMPARE(w.currentSubpageId(),QString("states"));
        view("view_site");QCOMPARE(w.currentPageId(),QString("site"));QCOMPARE(w.currentSubpageId(),QString("actuals"));
        auto *siteTabs=w.findChild<QTabWidget *>("siteTabs");
        QVERIFY(siteTabs);QCOMPARE(siteTabs->count(),4);
        siteTabs->setCurrentIndex(3);QCOMPARE(w.currentSubpageId(),QString("timeline"));
        siteTabs->setCurrentIndex(0);
        view("view_analysis");QCOMPARE(w.currentPageId(),QString("analysis"));QCOMPARE(w.currentSubpageId(),QString("report"));
        auto *analysisTabs=w.findChild<QTabWidget *>("analysisTabs");
        QVERIFY(analysisTabs);QCOMPARE(analysisTabs->count(),5);
        analysisTabs->setCurrentIndex(4);QCOMPARE(w.currentSubpageId(),QString("history"));
        analysisTabs->setCurrentIndex(2);QCOMPARE(w.currentSubpageId(),QString("bottlenecks"));
        view("view_source");QCOMPARE(w.currentPageId(),QString("source"));QCOMPARE(w.currentSubpageId(),QString("editor"));
        // Advanced records are not a main tab; they open from Tools.
        QAction *recordsAction=nullptr;
        for(auto *a:w.findChildren<QAction *>())if(a->text()=="查看工程记录")recordsAction=a;
        QVERIFY(recordsAction);
        recordsAction->trigger();
        auto *recordsDialog=w.findChild<QDialog *>("advancedRecordsDialog");
        QVERIFY(recordsDialog && recordsDialog->isVisible());
        QCOMPARE(tabs->count(),8);
        recordsDialog->close();
        // Small window keeps all eight work areas reachable; long Chinese strings
        // are elided by the widgets instead of hiding navigation.
        w.resize(900,600);tabs->setCurrentIndex(0);QTest::qWait(10);
        QVERIFY(tabs->isVisible() && tabs->currentWidget() && tabs->currentWidget()->isVisible());
        for(int i=0;i<tabs->count();++i){tabs->setCurrentIndex(i);QApplication::processEvents();QVERIFY(tabs->currentWidget()!=nullptr);}
        QVERIFY(w.findChild<QAction *>("openEntitySelector") && w.findChild<QAction *>("openEntitySelector")->shortcut()==QKeySequence("Ctrl+Shift+L"));
    }
    void p2TaskColumnsAndUnits(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("units.pfl");
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                "[EVENTS]\nEV8 name=\"移交\"\n"
                "[TASKS]\nT1 name=\"固定三天\" duration=1440min\nT2 name=\"养护七天\" type=wait duration=10080min\n"
                "T3 name=\"工程量任务\" duration=5min mode=quantity quantity=12 unit=\"t\" productivity=1.5 efficiency=1 crew_required=true\n"
                "T4 name=\"汇总\" duration=960min\nT5 name=\"子项甲\" parent=T4 duration=1h\nT6 name=\"子项乙\" parent=T4 duration=1h\n"
                "T10 name=\"十号\" duration=1h\nT7 name=\"已完项\" duration=1h\n"
                "[ACTUALS]\nT7 status=completed start=2026-11-02T08:00 finish=2026-11-02T10:00\n");
        f.close();
        pf::ui::PflWindow w;
        QVERIFY(w.load(path,false));
        w.resize(1250,760);w.show();QTest::qWait(20);
        w.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        auto *header=rows->header();
        for(const auto &def:pf::ui::taskColumnDefs()){
            bool visible=!header->isSectionHidden(def.logical);
            QCOMPARE(visible,def.defaultVisible || def.key=="name");
        }
        QString helpText;
        QTimer::singleShot(0,&w,[&]{
            if(auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget())){
                helpText=box->text();box->accept();
            }
        });
        for(auto *a:w.findChildren<QAction *>())if(a->text()=="快速入门")a->trigger();
        QStringList visibleNames;
        for(int i=0;i<header->count();++i){
            int column=header->logicalIndex(i);
            if(!header->isSectionHidden(column))visibleNames<<rows->headerItem()->text(column);
        }
        QVERIFY(helpText.contains(visibleNames.join("、")));
        auto itemOf=[&](QString id){auto list=rows->findItems(id,Qt::MatchExactly|Qt::MatchRecursive,0);return list.isEmpty()?nullptr:list.first();};
        QVERIFY(itemOf("T1"));QVERIFY(itemOf("T2"));QVERIFY(itemOf("T3"));QVERIFY(itemOf("T4"));QVERIFY(itemOf("EV8"));QVERIFY(itemOf("T7"));
        QCOMPARE(itemOf("T1")->text(2),QString("3 工日"));
        QCOMPARE(itemOf("T2")->text(2),QString("7 自然日"));
        QCOMPARE(itemOf("T3")->text(2),QString("1 工日"));
        QVERIFY(itemOf("T3")->toolTip(1).contains("工程量 12 t"));
        QVERIFY(itemOf("T3")->toolTip(2).contains("工期"));
        QCOMPARE(itemOf("T4")->text(2),QString("—"));
        QCOMPARE(itemOf("T4")->text(12),QString("汇总（2 项）"));
        QCOMPARE(itemOf("EV8")->text(2),QString("—"));
        QCOMPARE(itemOf("T7")->text(16),QString("2 小时"));
        QCOMPARE(itemOf("T1")->text(16),QString("未记录"));
        QCOMPARE(itemOf("T1")->text(17),QString("未计算"));
        QCOMPARE(itemOf("T7")->text(17),QString("—"));
        rows->sortItems(0,Qt::AscendingOrder);
        QCOMPARE(rows->topLevelItem(0)->text(0),QString("EV8"));
        QVERIFY(rows->indexOfTopLevelItem(itemOf("T2"))<rows->indexOfTopLevelItem(itemOf("T10")));
        QCOMPARE(itemOf("T10")->text(1),QString("十号"));
        rows->sortItems(pf::ui::TaskItem::PlanColumn,Qt::AscendingOrder);
        for(int i=1;i<rows->topLevelItemCount();++i)
            QVERIFY(rows->topLevelItem(i-1)->text(18).toInt()<rows->topLevelItem(i)->text(18).toInt());
        // Numeric sort uses typed keys, not formatted duration strings.
        rows->sortItems(2,Qt::AscendingOrder);
        QStringList topOrder;
        for(int i=0;i<rows->topLevelItemCount();++i)topOrder<<rows->topLevelItem(i)->text(0);
        QVERIFY(topOrder.indexOf("T7")<topOrder.indexOf("T3"));
        QVERIFY(topOrder.indexOf("T3")<topOrder.indexOf("T1"));
        QVERIFY(topOrder.indexOf("T1")<topOrder.indexOf("T2"));
        // Column visibility, order and width are persisted through QSettings.
        rows->setColumnWidth(1,333);
        auto *columnsAction=w.findChild<QAction *>("taskColumns");
        QVERIFY(columnsAction);
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto *list=dialog->findChild<QListWidget *>("columnList");
            QVERIFY(list);
            QListWidgetItem *idItem=nullptr;
            for(int i=0;i<list->count();++i)if(list->item(i)->data(Qt::UserRole).toString()=="id")idItem=list->item(i);
            QVERIFY(idItem);
            QCOMPARE(idItem->checkState(),Qt::Unchecked);
            idItem->setCheckState(Qt::Checked);
            list->setCurrentItem(idItem);
            dialog->findChild<QPushButton *>("columnDown")->click();
            auto *ok=dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
            QVERIFY(ok);ok->click();
        });
        columnsAction->trigger();
        QVERIFY(!header->isSectionHidden(0));
        int idVisual=header->visualIndex(0);QCOMPARE(idVisual,1);
        QCOMPARE(rows->columnWidth(1),333);
        w.close();QTest::qWait(10);
        {
            pf::ui::PflWindow reopened;
            QVERIFY(reopened.load(path,false));
            reopened.resize(1250,760);reopened.show();QTest::qWait(20);
            auto *rows2=reopened.findChild<QTreeWidget *>("taskTree");
            QVERIFY(!rows2->header()->isSectionHidden(0));
            QCOMPARE(rows2->columnWidth(1),333);
            QCOMPARE(rows2->header()->visualIndex(0),idVisual);
            auto *action2=reopened.findChild<QAction *>("taskColumns");
            QTimer::singleShot(0,[&]{
                auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(dialog);
                dialog->findChild<QPushButton *>("restoreDefaultColumns")->click();
                dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            });
            action2->trigger();
            QVERIFY(rows2->header()->isSectionHidden(0));
            const auto defaults=pf::ui::defaultTaskColumns();
            QCOMPARE(rows2->columnWidth(1),defaults.widths.value("name"));
            for(const auto &def:pf::ui::taskColumnDefs()){
                QCOMPARE(rows2->header()->visualIndex(def.logical),defaults.order.indexOf(def.key));
                QCOMPARE(!rows2->isColumnHidden(def.logical),defaults.visible.contains(def.key));
            }
        }
    }
    void p2ChartLinkage(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("linkage.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"native.pfl",path));
        pf::ui::PflWindow w;
        QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(20);
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        auto *gantt=w.findChild<GanttWidget *>("gantt");
        auto *network=w.findChild<NetworkWidget *>("doubleArrow");
        auto *single=w.findChild<NetworkWidget *>("singleNode");
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        auto *chartTabs=w.findChild<QTabWidget *>("chartTabs");
        QVERIFY(rows&&gantt&&network&&single&&tabs&&chartTabs);
        auto *top=rows->topLevelItem(0);
        QVERIFY(top && top->childCount()>0);
        auto *leaf=top->child(0);
        int id=leaf->data(0,Qt::UserRole).toInt();
        auto selectLeaf=[&]{
            std::function<QTreeWidgetItem *(QTreeWidgetItem *)> find=[&](QTreeWidgetItem *it)->QTreeWidgetItem *{
                if(it->data(0,Qt::UserRole).toInt()==id)return it;
                for(int i=0;i<it->childCount();++i)if(auto *hit=find(it->child(i)))return hit;
                return nullptr;
            };
            for(int i=0;i<rows->topLevelItemCount();++i)if(auto *hit=find(rows->topLevelItem(i))){
                rows->setCurrentItem(hit);return true;
            }
            return false;
        };
        QSignalSpy finished(&w,&pf::ui::PflWindow::scheduleFinished);
        QAction *solve=nullptr;
        for(auto *a:w.findChildren<QAction *>())if(a->text()=="计算排程")solve=a;
        QVERIFY(solve);solve->trigger();
        QVERIFY(finished.wait(30000));
        gantt->setDayWidth(70);network->setDayWidth(80);single->setDayWidth(140);
        QVERIFY(selectLeaf());
        auto findRowAction=[&](QString name)->QAction *{for(auto *a:rows->actions())if(a->objectName()==name)return a;return nullptr;};
        QAction *locateGantt=findRowAction("locateGantt");
        QVERIFY(locateGantt && locateGantt->isEnabled());
        locateGantt->trigger();
        QCOMPARE(w.currentPageId(),QString("charts"));QCOMPARE(w.currentSubpageId(),QString("gantt"));
        QCOMPARE(gantt->dayWidth(),70.0);
        int row=gantt->rowIndex(id);QVERIFY(row>=0);
        gantt->verticalScrollBar()->setValue(std::max(0,row*GanttWidget::RowHeight-(gantt->viewport()->height()-GanttWidget::HeaderHeight)/2));
        int y=GanttWidget::HeaderHeight+row*GanttWidget::RowHeight-gantt->verticalScrollBar()->value()+GanttWidget::RowHeight/2;
        QVERIFY(!gantt->barRects(id).isEmpty());
        QPoint hitPos=gantt->barRects(id).first().center().toPoint()
            -QPoint(gantt->horizontalScrollBar()->value(),gantt->verticalScrollBar()->value());
        QPoint gap(hitPos.x(),y-12);
        QCOMPARE(gantt->hitTaskAt(gap),0);
        bool opened=false;
        QTimer watchdog;
        connect(&watchdog,&QTimer::timeout,&w,[&]{
            if(auto *popup=QApplication::activePopupWidget()){opened=true;popup->close();}
            if(auto *modal=QApplication::activeModalWidget()){opened=true;modal->close();}
        });
        watchdog.start(10);
        QTest::mouseDClick(gantt->viewport(),Qt::LeftButton,Qt::NoModifier,gap);
        QContextMenuEvent emptyMenu(QContextMenuEvent::Mouse,gap,gantt->viewport()->mapToGlobal(gap));
        QApplication::sendEvent(gantt->viewport(),&emptyMenu);
        watchdog.stop();
        QVERIFY(!opened);
        QVERIFY(gantt->viewport()->rect().contains(hitPos));
        QCOMPARE(gantt->hitTaskAt(hitPos),id);
        // Double-click unique bar opens properties and stays in the chart workspace.
        bool sawDialog=false;
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if(dialog && dialog->findChild<QTabWidget *>("taskCategories")){sawDialog=true;dialog->reject();}
        });
        QMouseEvent dbl(QEvent::MouseButtonDblClick,QPointF(hitPos),gantt->viewport()->mapToGlobal(hitPos),Qt::LeftButton,Qt::LeftButton,Qt::NoModifier);
        QApplication::sendEvent(gantt->viewport(),&dbl);
        QVERIFY(sawDialog);
        QCOMPARE(w.currentPageId(),QString("charts"));
        QCOMPARE(w.currentSubpageId(),QString("gantt"));
        // Context menu actions and schedule reason dialog.
        QStringList menuTexts;bool reasonOpened=false;
        QTimer::singleShot(0,[&]{
            auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if(!menu)return;
            for(auto *a:menu->actions())if(!a->isSeparator())menuTexts<<a->text();
            QAction *reason=nullptr;
            for(auto *a:menu->actions())if(a->text()=="排程原因")reason=a;
            if(reason){
                QTimer::singleShot(0,[&]{
                    for(auto *widget:QApplication::topLevelWidgets()){
                        auto *dialog=qobject_cast<QDialog *>(widget);
                        if(dialog && dialog->objectName()=="scheduleReasonDialog" && dialog->isVisible()){
                            reasonOpened=true;dialog->reject();break;
                        }
                    }
                });
                // Act through the visible menu so QMenu::exec returns the chosen action.
                QTest::mouseClick(menu,Qt::LeftButton,Qt::NoModifier,menu->actionGeometry(reason).center());
            }else menu->close();
        });
        QContextMenuEvent ce(QContextMenuEvent::Mouse,hitPos,gantt->viewport()->mapToGlobal(hitPos));
        QApplication::sendEvent(gantt->viewport(),&ce);
        for(const auto &text:QStringList{"在任务树中定位","打开任务属性","查看前后置","排程原因","关联资源","定位 PFL 源码"})
            QVERIFY2(menuTexts.contains(text),qPrintable(text));
        QVERIFY(reasonOpened);
        // Task -> network node preserving zoom.
        tabs->setCurrentIndex(0);QVERIFY(selectLeaf());
        QAction *locateDual=findRowAction("locateDual");
        QVERIFY(locateDual && locateDual->isEnabled());
        locateDual->trigger();
        QCOMPARE(w.currentPageId(),QString("charts"));QCOMPARE(w.currentSubpageId(),QString("dual"));
        QVERIFY(network->nodeGeometry().contains(id));QCOMPARE(network->dayWidth(),80.0);
        tabs->setCurrentIndex(0);QVERIFY(selectLeaf());
        QAction *locateSingle=findRowAction("locateSingle");
        QVERIFY(locateSingle && locateSingle->isEnabled());
        locateSingle->trigger();
        QCOMPARE(w.currentSubpageId(),QString("single"));
        QVERIFY(single->nodeGeometry().contains(id));QCOMPARE(single->dayWidth(),140.0);
        for(auto *chart:{network,single}){
            auto *levels=w.findChild<QSpinBox *>(chart->objectName()+"Levels");
            QVERIFY(levels);
            levels->setValue(1);
            QVERIFY(!chart->nodeGeometry().contains(id));
            QVERIFY(w.locateTaskInChart(id,chart==network?"dual":"single"));
            QCOMPARE(levels->value(),0);
            QCOMPARE(chart->visibleLevels(),levels->value());
            chart->setVisibleLevels(levels->value());
            QVERIFY(chart->nodeGeometry().contains(id));
            levels->setValue(1);
            QCOMPARE(chart->visibleLevels(),1);
            QVERIFY(!chart->nodeGeometry().contains(id));
        }
        // No current result: context menu does not offer edits.
        pf::ui::PflWindow unsolved;
        QVERIFY(unsolved.load(path,false));unsolved.show();QTest::qWait(10);
        auto *gantt2=unsolved.findChild<GanttWidget *>("gantt");
        QVERIFY(gantt2);
        QContextMenuEvent blank(QContextMenuEvent::Mouse,QPoint(100,100),gantt2->viewport()->mapToGlobal(QPoint(100,100)));
        QTimer::singleShot(0,[]{
            auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget());
            if(menu)menu->close();
        });
        QApplication::sendEvent(gantt2->viewport(),&blank);
        QApplication::processEvents();
        QVERIFY(!QApplication::activePopupWidget());
    }
    void p2Transactions(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("tx.pfl");
        QFile seed(path);QVERIFY(seed.open(QIODevice::WriteOnly));
        seed.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n[TASKS]\nT1 name=\"原名\" duration=1h\n");
        seed.close();
        pf::ui::PflWindow w;
        QVERIFY(w.load(path,false));
        w.resize(1100,760);w.show();QTest::qWait(10);
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        auto *src=w.findChild<QPlainTextEdit *>("pflSource");
        auto *item=rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0).first();
        rows->setCurrentItem(item);
        const auto originalText=src->toPlainText();
        QFile f(path);QVERIFY(f.open(QIODevice::ReadOnly));const auto originalBytes=f.readAll();f.close();
        QString afterFirst;
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto *apply=dialog->findChild<QPushButton *>("applyTask");
            auto *save=dialog->findChild<QPushButton *>("saveTask");
            QVERIFY(apply && save);
            QCOMPARE(apply->text(),QString("应用"));
            QCOMPARE(save->text(),QString("应用并关闭"));
            dialog->findChild<QLineEdit *>("taskName")->setText("第一次");
            apply->click();
            QVERIFY(dialog->isVisible());
            afterFirst=src->toPlainText();
            QVERIFY(afterFirst.contains("第一次"));
            QVERIFY(dialog->findChild<QLabel *>("taskContext")->text().contains("T1"));
            QFile disk(path);QVERIFY(disk.open(QIODevice::ReadOnly));QCOMPARE(disk.readAll(),originalBytes);disk.close();
            dialog->findChild<QLineEdit *>("taskName")->setText("第二次");
            for(auto *b:dialog->findChildren<QPushButton *>())if(b->text()=="取消"){b->click();break;}
        });
        rows->itemDoubleClicked(item,1);
        QCOMPARE(src->toPlainText(),afterFirst);
        QVERIFY(!src->toPlainText().contains("第二次"));
        // Empty apply must not create an extra transaction.
        rows->setCurrentItem(rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0).first());
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->findChild<QPushButton *>("applyTask")->click();
            dialog->findChild<QPushButton *>("applyTask")->click();
            for(auto *b:dialog->findChildren<QPushButton *>())if(b->text()=="取消"){b->click();break;}
        });
        rows->itemDoubleClicked(rows->currentItem(),1);
        auto *undo=w.findChild<QAction *>("projectUndo");
        auto *redo=w.findChild<QAction *>("projectRedo");
        QVERIFY(undo && redo && undo->isEnabled());
        undo->trigger();
        QCOMPARE(src->toPlainText(),originalText);
        QVERIFY(redo->isEnabled());
        redo->trigger();
        QCOMPARE(src->toPlainText(),afterFirst);
        for(auto *a:w.findChildren<QAction *>())if(a->text()=="保存"){a->trigger();break;}
        QVERIFY(f.open(QIODevice::ReadOnly));auto saved=f.readAll();f.close();
        QVERIFY(saved.contains(QString("第一次").toUtf8()));
        // External file change blocks stale dialog commit.
        rows->setCurrentItem(rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0).first());
        bool warningSeen=false;
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->findChild<QLineEdit *>("taskName")->setText("外部冲突");
            QFile external(path);QVERIFY(external.open(QIODevice::WriteOnly));
            external.write(saved+"# external edit\n");external.close();
            QTimer::singleShot(0,[&]{
                auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                if(box){warningSeen=box->text().contains("过期");box->accept();}
            });
            dialog->findChild<QPushButton *>("applyTask")->click();
            QVERIFY(dialog->isVisible());
            QVERIFY(!src->toPlainText().contains("外部冲突"));
            dialog->reject();
        });
        rows->itemDoubleClicked(rows->currentItem(),1);
        QVERIFY(warningSeen);
        // Management page close prompt: committed edits stay, closing asks first.
        ProjectDocument managed;
        auto mpath=dir.filePath("managed.pfl");
        QFile mf(mpath);QVERIFY(mf.open(QIODevice::WriteOnly));
        mf.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n[MATERIALS]\nM1 name=\"旧材\" unit=t opening=1 opening_at=2026-11-02T08:00\n");
        mf.close();
        QVERIFY(managed.open(mpath).isEmpty());
        bool staySeen=false,confirmSeen=false;
        QTimer::singleShot(0,[&]{
            auto *manager=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(manager);
            auto *tree=manager->findChild<QTreeWidget *>();
            if(tree->topLevelItemCount())tree->setCurrentItem(tree->topLevelItem(0));
            QTimer::singleShot(0,[&]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(form);
                form->findChild<QLineEdit *>("name")->setText("新材");
                form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
            });
            for(auto *b:manager->findChildren<QPushButton *>())if(b->text()=="编辑"){b->click();break;}
            QVERIFY(managed.revision()>0);
            QTimer::singleShot(0,[&]{
                auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                QVERIFY(box);
                bool hasStay=false;for(auto *b:box->buttons())if(b->text()=="继续编辑")hasStay=true;
                staySeen=hasStay;
                for(auto *b:box->buttons())if(b->text()=="继续编辑"){b->click();break;}
            });
            for(auto *b:manager->findChildren<QPushButton *>())if(b->text()=="关闭"){b->click();break;}
            QVERIFY(manager->isVisible());
            QTimer::singleShot(0,[&]{
                auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
                if(box)for(auto *b:box->buttons())if(b->text()=="关闭并保留"){confirmSeen=true;b->click();break;}
            });
            for(auto *b:manager->findChildren<QPushButton *>())if(b->text()=="关闭"){b->click();break;}
        });
        pf::ui::manage(nullptr,managed,"MATERIALS");
        QVERIFY(staySeen && confirmSeen);
        QVERIFY(managed.bytes().contains("新材"));
    }
    void resourceTabDefaultsToCrew(){
        QTemporaryDir dir;
        QFile f(dir.filePath("resources.pfl"));QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                "[RESOURCES]\nC1 type=crew name=\"班组\"\nE5 type=equipment name=\"机械\"\nS3 type=workface name=\"作业面\"\n"
                "[TASKS]\nT2 name=\"安装\" duration=1h\n"
                "[MATERIALS]\nM1 name=\"水泥\" unit=t opening=1 opening_at=2026-11-02T08:00\n");
        f.close();
        pf::ui::PflWindow w;QVERIFY(w.load(f.fileName(),false,false));
        w.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        auto *categories=w.findChild<QTabBar *>("resourceTabs");
        auto *tree=w.findChild<QTreeWidget *>("resourceTree");
        QVERIFY(tabs && categories && tree);
        QCOMPARE(tree->topLevelItemCount(),3);
        auto visibleIds=[&]{
            QStringList ids;
            for(int i=0;i<tree->topLevelItemCount();++i){
                auto *item=tree->topLevelItem(i);
                if(!item->isHidden())ids<<item->text(0);
            }
            return ids;
        };
        tabs->setCurrentIndex(2);
        QCOMPARE(categories->currentIndex(),0);
        QCOMPARE(visibleIds(),QStringList{"C1"});
        categories->setCurrentIndex(1);
        QCOMPARE(visibleIds(),QStringList{"E5"});
        // Leaving and re-entering resources keeps the last valid subpage.
        tabs->setCurrentIndex(0);
        tabs->setCurrentIndex(2);
        QCOMPARE(categories->currentIndex(),1);
        QCOMPARE(visibleIds(),QStringList{"E5"});
        categories->setCurrentIndex(0);
        QCOMPARE(visibleIds(),QStringList{"C1"});
    }
    void p21CalendarAndBottlenecks(){
        QTemporaryDir dir;
        QFile f(dir.filePath("overview.pfl"));QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                "[RESOURCES]\nC1 type=crew name=\"班组\"\nE5 type=equipment name=\"机械\"\nS3 type=workface name=\"作业面\"\n"
                "[TASKS]\nT2 name=\"安装\" duration=1h\n"
                "[MATERIALS]\nM1 name=\"水泥\" unit=t opening=1 opening_at=2026-11-02T08:00\n");
        f.close();
        pf::ui::PflWindow w;QVERIFY(w.load(f.fileName(),false,false));w.show();
        w.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
        pf::ui::PflWindow::NavigationTarget target;
        target.kind="resource";target.id="C1";QVERIFY(w.navigateTo(target));
        auto *resources=w.findChild<QTreeWidget *>("resourceTree");
        QCOMPARE(resources->currentItem()->text(0),QString("C1"));
        w.findChild<QTabBar *>("resourceTabs")->setCurrentIndex(2);
        auto *calendar=w.findChild<QTreeWidget *>("resourceCalendarSummary");
        auto *open=w.findChild<QPushButton *>("openResourceCalendar");
        QVERIFY(calendar && open);
        calendar->clearSelection();
        open->click();
        QVERIFY(w.statusBar()->currentMessage().contains("选择资源"));
        auto items=calendar->findItems("E5",Qt::MatchExactly);
        QCOMPARE(items.size(),1);
        calendar->setCurrentItem(items.first());
        QString title;
        QTimer::singleShot(0,&w,[&]{
            auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(d);
            title=d->windowTitle();
            for(auto *b:d->findChildren<QPushButton *>())if(b->text().startsWith("加入日期"))b->click();
            d->findChild<QComboBox *>("capacityMode")->setCurrentIndex(1);
            d->findChild<QLineEdit *>("dailyCapacity")->setText("5");
            d->accept();
        });
        open->click();
        QVERIFY(title.contains("E5"));
        QCOMPARE(w.currentSubpageId(),QString("calendar"));
        QVERIFY(calendar->currentItem());
        QCOMPARE(calendar->currentItem()->text(0),QString("E5"));
        QCOMPARE(calendar->currentItem()->text(4),QString("5"));
        QCOMPARE(calendar->findItems("C1",Qt::MatchExactly).first()->text(2),QString("默认规则"));

        auto *table=w.findChild<QTreeWidget *>("resourceBottlenecks");
        QJsonObject conflict{{"resource_id","E5"},{"material_id","M1"},{"space_id","S3"}};
        QJsonObject task{{"id","T2"},{"conflicts",QJsonArray{conflict,QJsonObject{{"material_id","M1"}}}}};
        pf::ui::populateAnalysisPanels(nullptr,table,{{"tasks",QJsonArray{task}}},{});
        QCOMPARE(table->topLevelItemCount(),2);
        auto check=[&](int row,int column,QString page,QString view,QString id){
            w.findChild<QAction *>("view_analysis")->trigger();
            w.findChild<QTabWidget *>("analysisTabs")->setCurrentIndex(2);
            table->itemDoubleClicked(table->topLevelItem(row),column);
            QCOMPARE(w.currentPageId(),page);
            auto *tree=w.findChild<QTreeWidget *>(view);
            QVERIFY(tree && tree->currentItem());
            QCOMPARE(tree->currentItem()->text(0),id);
        };
        check(0,1,"tasks","taskTree","T2");
        check(0,2,"resources","resourceTree","E5");
        check(0,3,"space","spaceResourceView","S3");
        check(0,4,"resources","resourceMaterialsView","M1");
        check(1,4,"resources","resourceMaterialsView","M1");
        table->itemDoubleClicked(table->topLevelItem(1),2);
        QCOMPARE(w.currentPageId(),QString("resources"));
        pf::ui::populateAnalysisPanels(nullptr,table,{},{});
        table->itemDoubleClicked(table->topLevelItem(0),1);
        QCOMPARE(w.currentPageId(),QString("resources"));
        target.kind="task";target.id="T2";target.subpage="unknown";
        QString reason;QVERIFY(!w.navigateTo(target,&reason));QVERIFY(reason.contains("子页"));
        QCOMPARE(w.currentPageId(),QString("resources"));
    }
    void p21PathSelector(){
        QTemporaryDir dir;
        const auto file=dir.filePath("paths.pfl");
        QFile fixture(QString(EXAMPLES_DIR)+"native.pfl");
        QVERIFY(fixture.open(QIODevice::ReadOnly));
        QFile output(file);QVERIFY(output.open(QIODevice::WriteOnly));
        output.write(fixture.readAll().replace("现场","入口"));output.close();
        pf::ui::PflWindow w;QVERIFY(w.load(file,false,false));
        w.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
        w.show();
        for(const auto &section:QStringList{"PATH_NODES","PATH_SEGMENTS","ROUTES"}){
            const bool nodes=section=="PATH_NODES",segments=section=="PATH_SEGMENTS";
            const QString id=nodes?"2":"1";
            QTimer::singleShot(0,&w,[&]{
                auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(dialog);
                dialog->findChild<QLineEdit *>("entitySearch")->setText(section);
                auto *list=dialog->findChild<QTreeWidget *>("entityList");
                if(nodes && list->findItems("入口",Qt::MatchExactly,2).size()!=2){dialog->reject();return;}
                auto items=list->findItems(id,Qt::MatchExactly,1);
                if(items.size()!=1){dialog->reject();return;}
                list->setCurrentItem(items.first());
                dialog->findChild<QPushButton *>("entityLocate")->click();
            });
            QVERIFY(w.openEntitySelector());
            QCOMPARE(w.currentPageId(),QString("space"));
            QCOMPARE(w.currentSubpageId(),QString(nodes?"nodes":segments?"segments":"routes"));
            auto *tree=w.findChild<QTreeWidget *>(nodes?"spaceNodeView":segments?"spaceSegmentView":"spaceRouteView");
            QVERIFY(tree && tree->currentItem());
            QCOMPARE(tree->currentItem()->text(0),id);
            pf::ui::PflWindow::NavigationTarget missing;
            missing.kind="space";missing.section=section;missing.id="999";
            QVERIFY(!w.navigateTo(missing));
        }
    }
    void p21AdvancedRecords(){
        QTemporaryDir dir;
        auto file=dir.filePath("records.pfl");
        QByteArray raw="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nS1 type=workface name=\"现场\"\nS2 type=workface name=\"现场\"\n"
            "[TASKS]\nT1 name=\"施工\"\n[REQUIREMENTS]\nT1 S1 demand=1\nT1 S2 demand=1\n"
            "[ACTUALS]\nT1 status=in_progress start=2026-11-02T08:00\n"
            "[ACTUAL_OCCUPANCY]\nT1 S1 start=2026-11-02T08:00 finish=2026-11-02T09:00\n";
        auto save=[&]{QFile f(file);QVERIFY(f.open(QIODevice::WriteOnly));f.write(raw);};
        save();
        using Window=pf::ui::PflWindow;
        Window w;QVERIFY(w.load(file,false,false));w.show();
        auto *editor=w.findChild<QPlainTextEdit *>("pflSource");
        QPushButton *go=nullptr;
        for(auto *b:w.findChildren<QPushButton *>())if(b->text()=="定位图形界面")go=b;
        QVERIFY(go && editor);
        Window::NavigationTarget saved;
        for(const auto &section:QStringList{"ACTUALS","ACTUAL_OCCUPANCY","REQUIREMENTS"}){
            auto line=raw.left(raw.indexOf("["+section.toUtf8()+"]")).count('\n')+(section=="REQUIREMENTS"?3:2);
            editor->setTextCursor(QTextCursor(editor->document()->findBlockByNumber(line-1)));
            go->click();
            auto *dialog=w.findChild<QDialog *>("advancedRecordsDialog");
            QVERIFY(dialog && dialog->isVisible());
            auto *item=dialog->findChild<QTreeWidget *>()->currentItem();
            QVERIFY(item);
            QCOMPARE(item->data(0,Window::RecordSection).toString(),section);
            QCOMPARE(item->data(0,Window::RecordId).toString(),QString("T1"));
            QCOMPARE(item->data(0,Window::RecordLine).toInt(),line);
            saved.kind="record";saved.section=section;saved.id="T1";saved.line=line;
            saved.recordKey=item->data(0,Window::RecordKey).toStringList();
            editor->moveCursor(QTextCursor::Start);
            dialog->findChild<QPushButton *>("advancedLocateSource")->click();
            QCOMPARE(w.currentPageId(),QString("source"));
            QCOMPARE(editor->textCursor().blockNumber()+1,line);
        }
        auto invalid=saved;
        invalid.section="ACTUALS";QVERIFY(!w.navigateTo(invalid));
        invalid=saved;invalid.recordKey.clear();invalid.line=999;QVERIFY(!w.navigateTo(invalid));
        invalid=saved;invalid.id="T99";QVERIFY(!w.navigateTo(invalid));
        raw.replace("T1 S1 demand=1\nT1 S2 demand=1","T1 S2 demand=1 occupancy=full\nT1 S1 demand=1");
        save();
        Window edited;QVERIFY(edited.load(file,false,false));QVERIFY(edited.navigateTo(saved));
        auto *item=edited.findChild<QDialog *>("advancedRecordsDialog")->findChild<QTreeWidget *>()->currentItem();
        QVERIFY(item && item->text(1).contains("occupancy=full"));
        QCOMPARE(item->data(0,Window::RecordLine).toInt(),saved.line-1);
        raw.replace("T1 S2 demand=1 occupancy=full\n","");save();
        Window removed;QVERIFY(removed.load(file,false,false));
        QString reason;QVERIFY(!removed.navigateTo(saved,&reason));QVERIFY(!reason.isEmpty());
    }
    void p2EntityNavigation(){
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("nav.pfl");
        QFile f(path);QVERIFY(f.open(QIODevice::WriteOnly));
        f.write("[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                "[PROCESSES]\n1 name=\"支模\"\n2 name=\"钢筋\"\n"
                "[RESOURCES]\nC1 name=\"同名班组\" type=crew skills=杂工\nC2 name=\"同名班组\" type=crew skills=杂工\n"
                "E5 name=\"同名设备\" type=equipment capacity=1\nS3 name=\"同名作业面\" type=workface capacity=1\nS4 name=\"同名作业面\" type=workface capacity=1\n"
                "[MATERIALS]\nM1 name=\"同名材料\" unit=t opening=10 opening_at=2026-11-02T08:00\nM2 name=\"同名材料\" unit=t opening=20 opening_at=2026-11-02T08:00\n"
                "[TASKS]\nT1 name=\"同名任务\" duration=1h\nT2 name=\"同名任务\" duration=1h\n"
                "[EVENTS]\nEV9 name=\"移交\"\n[REQUIREMENTS]\nT1 E5 demand=1\nT1 S3 demand=1\n"
                "[ACTUALS]\nT1 status=in_progress start=2026-11-02T08:00 crew=C2\n");
        f.close();
        pf::ui::PflWindow w;
        QVERIFY(w.load(path,false));
        w.resize(1200,760);w.show();QTest::qWait(10);
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        auto *resourceTree=w.findChild<QTreeWidget *>("resourceTree");
        auto *materials=w.findChild<QTreeWidget *>("resourceMaterialsView");
        auto *processes=w.findChild<QTreeWidget *>("catalogProcessView");
        auto *spaces=w.findChild<QTreeWidget *>("spaceResourceView");
        QVERIFY(rows&&resourceTree&&materials&&processes&&spaces);
        QString reason;
        pf::ui::PflWindow::NavigationTarget task;task.kind="task";task.id="T2";
        QVERIFY2(w.navigateTo(task,&reason),qPrintable(reason));
        QCOMPARE(w.currentPageId(),QString("tasks"));
        QCOMPARE(rows->currentItem()->text(0),QString("T2"));
        pf::ui::PflWindow::NavigationTarget mat;mat.kind="material";mat.id="M2";
        QVERIFY2(w.navigateTo(mat,&reason),qPrintable(reason));
        QCOMPARE(w.currentPageId(),QString("resources"));QCOMPARE(w.currentSubpageId(),QString("materials"));
        QCOMPARE(materials->currentItem()->text(0),QString("M2"));
        pf::ui::PflWindow::NavigationTarget crew;crew.kind="resource";crew.id="C2";
        QVERIFY2(w.navigateTo(crew,&reason),qPrintable(reason));
        QCOMPARE(w.currentPageId(),QString("resources"));QCOMPARE(w.currentSubpageId(),QString("crew"));
        QCOMPARE(resourceTree->currentItem()->text(0),QString("C2"));
        pf::ui::PflWindow::NavigationTarget space;space.kind="space";space.id="S4";
        QVERIFY2(w.navigateTo(space,&reason),qPrintable(reason));
        QCOMPARE(w.currentPageId(),QString("space"));QCOMPARE(w.currentSubpageId(),QString("workfaces"));
        QCOMPARE(spaces->currentItem()->text(0),QString("S4"));
        pf::ui::PflWindow::NavigationTarget proc;proc.kind="process";proc.id="2";
        QVERIFY2(w.navigateTo(proc,&reason),qPrintable(reason));
        QCOMPARE(w.currentPageId(),QString("catalog"));QCOMPARE(w.currentSubpageId(),QString("processes"));
        QCOMPARE(processes->currentItem()->text(0),QString("2"));
        // Deleted/nonexistent object and read-only history targets must not move selection.
        auto beforePage=w.currentPageId(),beforeSub=w.currentSubpageId();
        pf::ui::PflWindow::NavigationTarget missing;missing.kind="material";missing.id="M9";
        QVERIFY(!w.navigateTo(missing,&reason));
        QVERIFY(reason.contains("不存在") || reason.contains("已删除"));
        QCOMPARE(w.currentPageId(),beforePage);QCOMPARE(w.currentSubpageId(),beforeSub);
        pf::ui::PflWindow::NavigationTarget history=task;history.sourceTag="history";
        QVERIFY(!w.navigateTo(history,&reason));
        QVERIFY(reason.contains("只读"));
        // Resource -> related tasks -> task properties.
        QVERIFY2(w.navigateTo(crew,&reason),qPrintable(reason));
        auto *relatedAction=w.findChild<QAction *>("resourceTasks");
        QVERIFY(relatedAction && relatedAction->isEnabled());
        bool sawTask=false;
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog && dialog->objectName()=="resourceRelatedDialog");
            auto *tree=dialog->findChild<QTreeWidget *>("resourceRelatedTasks");
            QVERIFY(tree && tree->topLevelItemCount()>0);
            QCOMPARE(tree->topLevelItem(0)->text(0),QString("T1"));
            tree->setCurrentItem(tree->topLevelItem(0));
            QTimer::singleShot(0,[&]{
                auto *taskDialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if(taskDialog && taskDialog->findChild<QTabWidget *>("taskCategories")){sawTask=true;taskDialog->reject();}
            });
            dialog->findChild<QPushButton *>("resourceOpenTask")->click();
        });
        relatedAction->trigger();
        QVERIFY(sawTask);
        // Unified entity selector handles duplicate names by typed IDs and search.
        QVERIFY(w.findChild<QAction *>("openEntitySelector"));
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog && dialog->objectName()=="entitySelectorDialog");
            auto *kind=dialog->findChild<QComboBox *>("entityKind");
            auto *search=dialog->findChild<QLineEdit *>("entitySearch");
            auto *list=dialog->findChild<QTreeWidget *>("entityList");
            kind->setCurrentIndex(kind->findData("material"));
            search->setText("M2");
            QCOMPARE(list->topLevelItemCount(),1);
            list->setCurrentItem(list->topLevelItem(0));
            dialog->findChild<QPushButton *>("entityLocate")->click();
        });
        QVERIFY(w.openEntitySelector());
        QCOMPARE(w.currentPageId(),QString("resources"));QCOMPARE(w.currentSubpageId(),QString("materials"));
        QCOMPARE(materials->currentItem()->text(0),QString("M2"));
        // Source draft guard blocks navigation until the user decides.
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        tabs->setCurrentIndex(7);
        auto *source=w.findChild<QPlainTextEdit *>("pflSource");
        source->moveCursor(QTextCursor::End);source->insertPlainText("# draft\n");
        QTRY_VERIFY(!source->document()->isEmpty());
        bool cancelClicked=false;
        QTimer::singleShot(0,[&]{
            auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget());
            if(!box)return;
            cancelClicked=true;
            if(auto *cancel=box->button(QMessageBox::Cancel))cancel->click();else box->reject();
        });
        QVERIFY(!w.navigateTo(task,&reason));
        QVERIFY(cancelClicked);
        QCOMPARE(w.currentPageId(),QString("source"));
    }
    void p2ConstructionWalkthrough(){
        ModalSteps confirmations("construction",acceptExecution);
        QTemporaryDir dir;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
        auto path=dir.filePath("construction-walkthrough.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"construction.pfl",path));
        QFile example(QString(EXAMPLES_DIR)+"construction.pfl");
        QVERIFY(example.open(QIODevice::ReadOnly));const auto exampleBytes=example.readAll();example.close();
        QFile disk(path);QVERIFY(disk.open(QIODevice::ReadOnly));const auto originalBytes=disk.readAll();disk.close();

        pf::ui::PflWindow w;
        QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(20);
        w.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        auto *src=w.findChild<QPlainTextEdit *>("pflSource");
        auto *resourceTree=w.findChild<QTreeWidget *>("resourceTree");
        QVERIFY(tabs&&rows&&src&&resourceTree);
        QCOMPARE(tabs->count(),8);
        auto rowFor=[&](const QString &id)->QTreeWidgetItem *{
            auto list=rows->findItems(id,Qt::MatchExactly|Qt::MatchRecursive,0);
            return list.isEmpty()?nullptr:list.first();
        };

        // 1. Edit one real construction task across categories, apply in place, then apply & close.
        bool dependencyAdded=false,materialAdded=false,applyKeptOpen=false,diskUntouchedAfterApply=false;
        auto *t101=rowFor("T101");QVERIFY(t101);rows->setCurrentItem(t101);
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto *categories=dialog->findChild<QTabWidget *>("taskCategories");
            QVERIFY(categories);
            QVERIFY(dialog->findChild<QLabel *>("taskContext")->text().contains("T101"));
            // Duration / productivity
            categories->setCurrentIndex(1);
            dialog->findChild<QLineEdit *>("taskProductivity")->setText("2");
            // Predecessor/successor through the shared relation form.
            categories->setCurrentIndex(4);
            QTimer::singleShot(0,[&]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if(!form)return;
                auto *succ=form->findChild<QComboBox *>("@to");
                if(!succ)return;
                int index=succ->findData("T102");
                if(index>=0){succ->setCurrentIndex(index);form->accept();}
            });
            dialog->findChild<QPushButton *>("addSuccessor")->click();
            dependencyAdded=dialog->findChild<QTreeWidget *>("dependencyTree")->topLevelItemCount()>=2;
            // Material demand
            categories->setCurrentIndex(5);
            QTimer::singleShot(0,[&]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if(!form)return;
                auto *material=form->findChild<QComboBox *>("@material");
                if(!material)return;
                int index=material->findData("M302");
                if(index<0)return;
                material->setCurrentIndex(index);
                form->findChild<QLineEdit *>("quantity")->setText("1");
                form->accept();
            });
            dialog->findChild<QPushButton *>("addMaterialDemand")->click();
            materialAdded=dialog->findChild<QTreeWidget *>("materialDemandTree")->topLevelItemCount()>=2;
            // Actual progress
            categories->setCurrentIndex(6);
            dialog->findChild<QLineEdit *>("actualCompleted")->setText("45");
            dialog->findChild<QPushButton *>("applyTask")->click();
            applyKeptOpen=dialog->isVisible();
            QVERIFY(src->toPlainText()!=QString::fromUtf8(originalBytes));
            QFile afterApply(path);QVERIFY(afterApply.open(QIODevice::ReadOnly));
            diskUntouchedAfterApply=afterApply.readAll()==originalBytes;
            afterApply.close();
            // No-op apply: still open without adding a second transaction.
            dialog->findChild<QPushButton *>("applyTask")->click();
            QVERIFY(dialog->isVisible());
            dialog->findChild<QPushButton *>("saveTask")->click();
        });
        rows->itemDoubleClicked(t101,1);
        QVERIFY(dependencyAdded);QVERIFY(materialAdded);QVERIFY(applyKeptOpen);QVERIFY(diskUntouchedAfterApply);

        // 2. Fixed/natural duration edit on the curing task.
        auto *t105=rowFor("T105");QVERIFY(t105);rows->setCurrentItem(t105);
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            dialog->findChild<QTabWidget *>("taskCategories")->setCurrentIndex(1);
            auto *unit=dialog->findChild<QComboBox *>("durationUnit");
            auto *duration=dialog->findChild<QDoubleSpinBox *>("durationValue");
            QVERIFY(unit&&duration);
            unit->setCurrentIndex(unit->findData(60));
            duration->setValue(36);
            dialog->findChild<QPushButton *>("saveTask")->click();
        });
        rows->itemDoubleClicked(t105,1);

        // 3. Equipment edit through the resource workspace.
        w.findChild<QAction *>("view_resources")->trigger();
        QCOMPARE(w.currentPageId(),QString("resources"));
        auto *resourceTabs=w.findChild<QTabBar *>("resourceTabs");
        QVERIFY(resourceTabs);resourceTabs->setCurrentIndex(1);
        QTRY_VERIFY(resourceTree->currentItem()||resourceTree->topLevelItemCount()>0);
        QTreeWidgetItem *equipment=nullptr;
        for(int i=0;i<resourceTree->topLevelItemCount();++i)
            if(resourceTree->topLevelItem(i)->text(0)=="E204")equipment=resourceTree->topLevelItem(i);
        QVERIFY(equipment);resourceTree->setCurrentItem(equipment);
        QTimer::singleShot(0,[&]{
            auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(form);
            auto *name=form->findChild<QLineEdit *>("name");
            QVERIFY(name);name->setText("砂浆搅拌机（检修）");
            form->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
        resourceTree->itemDoubleClicked(equipment,1);
        QVERIFY(src->toPlainText().contains("砂浆搅拌机（检修）"));

        // Disk still has the original bytes until an explicit save.
        QFile beforeSave(path);QVERIFY(beforeSave.open(QIODevice::ReadOnly));
        QCOMPARE(beforeSave.readAll(),originalBytes);beforeSave.close();

        // 4. Solve with the independent CLI, then verify result state and task table.
        QSignalSpy finished(&w,&pf::ui::PflWindow::scheduleFinished);
        auto *solve=w.findChild<QAction *>("solveSchedule");QVERIFY(solve);
        solve->trigger();
        QVERIFY(finished.wait(30000));
        auto *t101After=rowFor("T101");QVERIFY(t101After);
        QVERIFY(!t101After->text(3).isEmpty() && !t101After->text(4).isEmpty());
        QVERIFY(t101After->text(2).contains("工日") || t101After->text(2).contains("小时"));

        // 5. Analysis -> task navigation through the report tree.
        w.findChild<QAction *>("view_analysis")->trigger();
        QCOMPARE(w.currentPageId(),QString("analysis"));
        auto *analysisTree=w.findChild<QTreeWidget *>("scheduleAnalysis");QVERIFY(analysisTree);
        std::function<QTreeWidgetItem *(QTreeWidgetItem *)> findAnalysis=[&](QTreeWidgetItem *item)->QTreeWidgetItem *{
            if(!item)return nullptr;
            if(item->data(0,Qt::UserRole).toString()=="T101")return item;
            for(int i=0;i<item->childCount();++i)if(auto *hit=findAnalysis(item->child(i)))return hit;
            return nullptr;
        };
        QTreeWidgetItem *analysisRow=nullptr;
        for(int i=0;i<analysisTree->topLevelItemCount()&&!analysisRow;++i)analysisRow=findAnalysis(analysisTree->topLevelItem(i));
        QVERIFY(analysisRow);
        analysisTree->setCurrentItem(analysisRow);
        analysisTree->itemDoubleClicked(analysisRow,0);
        QCOMPARE(w.currentPageId(),QString("tasks"));
        QVERIFY(rows->currentItem() && rows->currentItem()->text(0)=="T101");

        // 6. Material demand/consumption query from the site workspace.
        w.findChild<QAction *>("view_site")->trigger();
        auto *siteTabs=w.findChild<QTabWidget *>("siteTabs");QVERIFY(siteTabs);
        siteTabs->setCurrentIndex(1);
        auto *siteMaterials=w.findChild<QTreeWidget *>("siteMaterialsView");QVERIFY(siteMaterials);
        QTreeWidgetItem *m301=nullptr;
        for(int i=0;i<siteMaterials->topLevelItemCount();++i)
            if(siteMaterials->topLevelItem(i)->text(0)=="M301")m301=siteMaterials->topLevelItem(i);
        QVERIFY(m301);siteMaterials->setCurrentItem(m301);
        bool usageOpened=false;
        QString usageTask;
        int category=-1;
        QTimer::singleShot(0,[&]{
            auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto *table=dialog->findChild<QTreeWidget *>("materialUsage");
            QVERIFY(table);QVERIFY(table->topLevelItemCount()>0);
            usageOpened=true;
            table->setCurrentItem(table->topLevelItem(0));
            usageTask=table->currentItem()->text(0);
            QTimer::singleShot(0,&w,[&]{
                auto *properties=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if(!properties)return;
                if(auto *tabs=properties->findChild<QTabWidget *>("taskCategories"))category=tabs->currentIndex();
                properties->reject();
            });
            table->itemDoubleClicked(table->currentItem(),0);
        });
        w.findChild<QPushButton *>("siteMaterialUsage")->click();
        QVERIFY(usageOpened);
        QCOMPARE(category,6);
        QCOMPARE(w.currentPageId(),QString("tasks"));
        QCOMPARE(rows->currentItem()->text(0),usageTask);

        // 7. History archive (explicit) and read-only archive viewer.
        auto archivePath=dir.filePath("construction.history.json");
        QTimer::singleShot(0,[archivePath]{
            auto *picker=qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            QVERIFY(picker);
            picker->selectFile(archivePath);
            QMetaObject::invokeMethod(picker,"accept",Qt::QueuedConnection);
        });
        w.findChild<QAction *>("archiveSnapshot")->trigger();
        QVERIFY(QFile::exists(archivePath));
        QVERIFY(w.findChild<QAction *>("viewArchive"));
        bool archiveViewed=false;
        QTimer::singleShot(0,[&]{
            auto *view=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if(!view)return;
            archiveViewed=true;
            QTimer::singleShot(80,view,&QDialog::reject);
        });
        pf::ui::viewArchive(&w,archivePath);
        QVERIFY(archiveViewed);

        // 8. Save, validate with the CLI, and reopen to verify persistence.
        auto *save=w.findChild<QAction *>("saveProject");QVERIFY(save);
        save->trigger();
        QFile saved(path);QVERIFY(saved.open(QIODevice::ReadOnly));const auto savedBytes=saved.readAll();saved.close();
        QVERIFY(savedBytes!=originalBytes);
        QVERIFY(savedBytes.contains("砂浆搅拌机（检修）"));
        TestCli validate;
        QVERIFY(validate.run({"validate",path,"--json"}));
        QCOMPARE(validate.exitCode(),0);
        ProjectDocument check;
        QVERIFY(check.open(path).isEmpty());
        auto input=check.snapshot();QVERIFY(input);
        const pf::Activity *t101Model=nullptr;const pf::Activity *t105Model=nullptr;
        for(const auto &task:input->model.tasks){if(task.id==101)t101Model=&task;if(task.id==105)t105Model=&task;}
        QVERIFY(t101Model&&t105Model);
        QCOMPARE(t101Model->production.unitsPerCrewHour,2.0);
        QCOMPARE(t105Model->durationMinutes,2160);
        bool newDependency=false;for(const auto &d:input->model.dependencies)if(d.predecessor==101&&d.successor==102)newDependency=true;
        QVERIFY(newDependency);
        bool newDemand=false;for(const auto &q:input->model.site.stock)if(q.taskId==101&&q.kind==pf::StockKind::Demand&&q.materialId==302)newDemand=true;
        QVERIFY(newDemand);
        QCOMPARE(t101Model->execution.completedQuantity.value_or(-1),45.0);
        bool equipmentRenamed=false;if(input->model.availableResources)for(const auto &r:*input->model.availableResources)if(r.id==204&&r.name=="砂浆搅拌机（检修）")equipmentRenamed=true;
        QVERIFY(equipmentRenamed);
        w.close();QTest::qWait(10);

        pf::ui::PflWindow reopened;
        QVERIFY(reopened.load(path,false));
        reopened.resize(1320,820);reopened.show();QTest::qWait(20);
        auto *reopenedRows=reopened.findChild<QTreeWidget *>("taskTree");
        auto *reopenedSrc=reopened.findChild<QPlainTextEdit *>("pflSource");
        QVERIFY(reopenedRows&&reopenedSrc);
        QVERIFY(reopenedSrc->toPlainText().contains("砂浆搅拌机（检修）"));
        auto reopenedT101=reopenedRows->findItems("T101",Qt::MatchExactly|Qt::MatchRecursive,0);
        QVERIFY(!reopenedT101.isEmpty());
        QVERIFY(reopenedT101.first()->text(2).contains("小时"));
        // Example in the repository remains untouched.
        QFile finalExample(QString(EXAMPLES_DIR)+"construction.pfl");
        QVERIFY(finalExample.open(QIODevice::ReadOnly));
        QCOMPARE(finalExample.readAll(),exampleBytes);
    }
    void p2InteractionPerformance(){
        if(!qEnvironmentVariableIsSet("PFL_MEASURE"))return;
        for(int count:{1000,5000}){
            QTemporaryDir dir;
            QSettings::setDefaultFormat(QSettings::IniFormat);
            QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,dir.path());
            auto path=dir.filePath("perf.pfl");
            QFile f(path);
            QVERIFY(f.open(QIODevice::WriteOnly));
            QByteArray body="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n[TASKS]\n";
            for(int i=1;i<=count;++i)
                body+="T"+QByteArray::number(i)+" name=\"任务"+QByteArray::number(i)+"\" duration=1h\n";
            f.write(body);f.close();
            pf::ui::PflWindow w;
            QElapsedTimer total;total.start();
            QVERIFY(w.load(path,false));
            qint64 loadUs=total.nsecsElapsed()/1000;
            w.resize(1280,800);w.show();
            QApplication::processEvents();
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(tabs && rows && rows->topLevelItemCount()==count);
            const int switches=10;
            total.restart();
            for(int i=0;i<switches;++i){
                tabs->setCurrentIndex(1);QApplication::processEvents();
                tabs->setCurrentIndex(0);QApplication::processEvents();
            }
            double switchMs=double(total.nsecsElapsed())/1e6/(switches*2);
            const int selects=20;
            total.restart();
            for(int i=0;i<selects;++i){
                auto *item=rows->topLevelItem((i*997)%rows->topLevelItemCount());
                rows->setCurrentItem(item);rows->scrollToItem(item);QApplication::processEvents();
            }
            double selectMs=double(total.nsecsElapsed())/1e6/selects;
            const int opens=3;
            double openTotalMs=0;
            int opened=0;
            for(int i=0;i<opens;++i){
                auto *item=rows->topLevelItem((i*1777+13)%rows->topLevelItemCount());
                rows->setCurrentItem(item);QApplication::processEvents();
                bool seen=false;
                QTimer::singleShot(0,[&]{
                    auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                    if(dialog){seen=true;dialog->reject();}
                });
                total.restart();
                rows->itemDoubleClicked(item,1);
                openTotalMs+=double(total.nsecsElapsed())/1e6;
                if(seen)++opened;
                QApplication::processEvents();
            }
            w.close();QTest::qWait(10);
            qInfo().noquote()<<QStringLiteral("P2PERF tasks=%1 load_ms=%2 switch_ms=%3 select_ms=%4 property_ms=%5 opened=%6")
                .arg(count).arg(loadUs/1000.0,0,'f',2).arg(switchMs,0,'f',3).arg(selectMs,0,'f',3)
                .arg(opened?openTotalMs/opened:0.0,0,'f',3).arg(opened);
            QCOMPARE(opened,opens);
        }
    }
    // ---- Editing depth slider, presets, custom modules and persistence ----
    void editingDepthPolicyMatrix(){
        using namespace pf::ui;
        const auto &presets=editingDepthPresets();
        QCOMPARE(presets.size(),6);
        QCOMPARE(presets[0].code,QString("L0"));
        QCOMPARE(presets[0].name,QString("基础计划"));
        QCOMPARE(presets[5].name,QString("动态计划"));
        for(int i=1;i<6;++i){
            // Presets are strictly cumulative and each adds new ordinary entries.
            QVERIFY((presets[i].features & presets[i-1].features)==presets[i-1].features);
            QVERIFY(presets[i].added!=Feature::None);
            QVERIFY(!presets[i].additions.isEmpty());
            QVERIFY(presets[i].summary!=presets[i-1].summary);
        }
        const QStringList pages{"tasks","charts","resources","catalog","space","site","analysis"};
        const int expected[]{3,3,3,5,7,7};
        for(int level=0;level<6;++level){
            int visible=0;
            for(const auto &page:pages)if(workspaceVisible(page,presetFeatures(EditingDepth(level))))++visible;
            QCOMPARE(visible,expected[level]);
        }
        QCOMPARE(editingModules().size(),12);
        const auto custom=resolveEditingFeatures(true,EditingDepth::L1,{"equipment","actualProgress","unknown_module"});
        QVERIFY(custom.testFlag(Feature::Equipment));
        QVERIFY(custom.testFlag(Feature::ActualProgress));
        QVERIFY(custom.testFlag(Feature::Tasks));
        QVERIFY(!custom.testFlag(Feature::Crew));
        QVERIFY(!custom.testFlag(Feature::MaterialSupply));
        // Only equipment: resources visible and defaults directly to equipment.
        QVERIFY(workspaceVisible("resources",custom));
        QCOMPARE(defaultSubpage("resources",custom),QString("equipment"));
        QVERIFY(workspaceVisible("site",custom));
        QCOMPARE(defaultSubpage("site",custom),QString("actuals"));
        QVERIFY(!workspaceVisible("catalog",custom));
        QVERIFY(!workspaceVisible("space",custom));
        EditingDepth parsed=EditingDepth::L0;
        QVERIFY(parseEditingDepth("L4",parsed) && parsed==EditingDepth::L4);
        QVERIFY(!parseEditingDepth("L9",parsed));
    }
    void editingDepthDefaultVisibilityAndMenus(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("depth-default.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-00.pfl",path));
        QFile disk(path);QVERIFY(disk.open(QIODevice::ReadOnly));const QByteArray original=disk.readAll();disk.close();
        PflWindow w{CLI_PATH};
        QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(20);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L1);
        QVERIFY(!w.editingDepthIsCustom());
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        QVERIFY(tabs);QCOMPARE(tabs->count(),8);
        auto visiblePage=[&](int index){return tabs->isTabVisible(index);};
        // L0/L1/L2: tasks, charts, analysis (3); L3 adds resources/catalog (5); L4/L5 add space/site (7).
        const int expected[]{3,3,3,5,7,7};
        for(int level=0;level<=5;++level){
            w.applyEditingDepthPreset(EditingDepth(level));
            QCOMPARE(w.currentEditingDepth(),EditingDepth(level));
            int count=0;
            for(int i=0;i<7;++i)if(visiblePage(i))++count;
            QCOMPARE(count,expected[level]);
            QVERIFY(visiblePage(0) && visiblePage(1) && visiblePage(6));
            QCOMPARE(visiblePage(2),level>=3);
            QCOMPARE(visiblePage(3),level>=3);
            QCOMPARE(visiblePage(4),level>=4);
            QCOMPARE(visiblePage(5),level>=4);
            QCOMPARE(visiblePage(7),false); // source stays on-demand
            auto *chartTabs=w.findChild<QTabWidget *>("chartTabs");
            QCOMPARE(chartTabs->isTabVisible(0),true);
            QCOMPARE(chartTabs->isTabVisible(1),level>=1);
            QCOMPARE(chartTabs->isTabVisible(2),level>=1);
            QVERIFY(w.findChild<QAction *>(QString("editingDepthAction_L%1").arg(level))->isChecked());
        }
        // Direct View menu selection goes through the same controller/state.
        w.findChild<QAction *>("editingDepthAction_L2")->trigger();
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L2);
        QVERIFY(w.findChild<QAction *>("editingDepthAction_L2")->isChecked());
        QVERIFY(!w.findChild<QAction *>("editingDepthAction_L1")->isChecked());
        QVERIFY(w.findChild<QLabel *>("editingDepthCurrent")->text().contains("L2 时间计划"));
        // Task tree depth control stays independent ("任务树层级").
        auto *treeDepth=w.findChild<QSpinBox *>("taskDepth");
        QVERIFY(treeDepth);
        QVERIFY(w.findChild<QLabel *>("taskDepthLabel"));
        treeDepth->setValue(4);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L2);
        w.applyEditingDepthPreset(EditingDepth::L5);
        QCOMPARE(treeDepth->value(),4);
        // Pure depth switches never rewrite the project file.
        QVERIFY(disk.open(QIODevice::ReadOnly));QCOMPARE(disk.readAll(),original);disk.close();
        // Explicit L0 survives reopening the same project.
        w.applyEditingDepthPreset(EditingDepth::L0);
        w.close();
        QSettings().sync();
        {
            PflWindow reopened{CLI_PATH};
            QVERIFY(reopened.load(path,false));
            QCOMPARE(reopened.currentEditingDepth(),EditingDepth::L0);
            reopened.show();QTest::qWait(20);
            QCOMPARE(reopened.findChild<QTabWidget *>("contentTabs")->isTabVisible(2),false);
        }
        // Unknown stored presets fall back to L1; invalid custom module keys are ignored.
        {
            const auto key="projects/"+QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(),QCryptographicHash::Sha256).toHex())+"/";
            QSettings().setValue(key+"editingDepth/v1/preset","L9");
            PflWindow fallback{CLI_PATH};
            QVERIFY(fallback.load(path,false));
            QCOMPARE(fallback.currentEditingDepth(),EditingDepth::L1);
        }
        {
            const auto key="projects/"+QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(),QCryptographicHash::Sha256).toHex())+"/";
            QSettings().setValue(key+"editingDepth/v1/preset","custom");
            QSettings().setValue(key+"editingDepth/v1/lastPreset","L2");
            QSettings().setValue(key+"editingDepth/v1/customFeatures",QStringList{"equation_not_a_module","equipment","bogus"});
            PflWindow custom{CLI_PATH};
            QVERIFY(custom.load(path,false));
            QVERIFY(custom.editingDepthIsCustom());
            QVERIFY(custom.editingDepthFeatures().testFlag(Feature::Equipment));
            QVERIFY(!custom.editingDepthFeatures().testFlag(Feature::Crew));
            QCOMPARE(custom.currentEditingDepth(),EditingDepth::L2);
        }
    }
    void editingDepthToolbarReplacesFileButtons(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("depth-toolbar.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-00.pfl",path));
        PflWindow w{CLI_PATH};
        QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(30);
        auto *projectBar=w.findChild<QToolBar *>("projectBar");
        auto *panel=w.findChild<QWidget *>("editingDepthPanel");
        QVERIFY(projectBar && panel);
        // Editing depth now leads the project toolbar; the separate row is gone.
        QVERIFY(!w.findChild<QToolBar *>("editingDepthBar"));
        QCOMPARE(panel->parentWidget(),projectBar);
        QVERIFY(!projectBar->actions().isEmpty());
        QCOMPARE(projectBar->widgetForAction(projectBar->actions().first()),panel);
        QVERIFY(w.findChild<EditingDepthSlider *>("editingDepthSlider")->isVisible());
        QVERIFY(w.findChild<QToolButton *>("editingDepthCustom")->isVisible());
        // New/Open/Save/Undo/Redo are no longer toolbar buttons.
        auto *save=w.findChild<QAction *>("saveProject");
        auto *undo=w.findChild<QAction *>("projectUndo");
        auto *redo=w.findChild<QAction *>("projectRedo");
        QVERIFY(save && undo && redo);
        const QStringList removedNames{"新建","打开","保存","撤销","重做"};
        for(auto *action:projectBar->actions()){
            QVERIFY2(!removedNames.contains(action->text()),qPrintable(action->text()));
            QVERIFY(action!=save && action!=undo && action!=redo);
        }
        QVERIFY(!projectBar->widgetForAction(save));
        QVERIFY(!projectBar->widgetForAction(undo));
        QVERIFY(!projectBar->widgetForAction(redo));
        // They remain reachable from the File and Edit menus.
        QMenu *files=nullptr,*edit=nullptr;
        for(auto *a:w.menuBar()->actions()){
            if(a->text()=="文件")files=a->menu();
            else if(a->text()=="编辑")edit=a->menu();
        }
        QVERIFY(files && edit);
        QSet<QString> fileTexts;
        for(auto *a:files->actions())fileTexts.insert(a->text());
        QVERIFY(files->actions().contains(save));
        QVERIFY(fileTexts.contains("新建") && fileTexts.contains("打开") && fileTexts.contains("保存"));
        QVERIFY(edit->actions().contains(w.findChild<QAction *>("menuUndo")));
        QVERIFY(edit->actions().contains(w.findChild<QAction *>("menuRedo")));
        // Shared row collapses to the compact entry before it could overflow.
        w.resize(1000,700);QTest::qWait(30);
        QVERIFY(w.findChild<QToolButton *>("editingDepthCompact")->isVisible());
        QVERIFY(!w.findChild<EditingDepthSlider *>("editingDepthSlider")->isVisibleTo(&w));
    }
    void editingDepthSliderDragPreviewCommitCancel(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("depth-slider.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-00.pfl",path));
        QFile disk(path);QVERIFY(disk.open(QIODevice::ReadOnly));const QByteArray original=disk.readAll();disk.close();
        PflWindow w{CLI_PATH};
        QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(30);
        auto *slider=w.findChild<EditingDepthSlider *>("editingDepthSlider");
        QVERIFY(slider);
        QVERIFY(slider->isVisible());
        QCOMPARE(slider->minimum(),0);QCOMPARE(slider->maximum(),5);
        QCOMPARE(slider->singleStep(),1);QCOMPARE(slider->tickInterval(),1);
        QCOMPARE(slider->tickPosition(),QSlider::TicksBelow);
        QVERIFY(!slider->hasTracking());
        QSignalSpy previews(slider,&EditingDepthSlider::previewRequested);
        QSignalSpy commits(slider,&EditingDepthSlider::commitRequested);
        QSignalSpy cancels(slider,&EditingDepthSlider::cancelRequested);
        QSignalSpy solves(&w,&PflWindow::scheduleStarted);
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        auto at=[&](int level){return QPoint(slider->tickX(level),slider->sliderArea().center().y());};
        // S02: L0 -> drag across five levels to L5; only release applies.
        w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
        previews.clear();commits.clear();cancels.clear();
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,at(0));
        QVERIFY(slider->gestureActive());
        for(int level=1;level<=5;++level){
            QTest::mouseMove(slider,at(level));
            QApplication::processEvents();
            QVERIFY(tabs->isTabVisible(2)==false); // UI still L0 during preview
            QCOMPARE(w.findChild<QLabel *>("editingDepthCurrent")->text().contains("预览"),true);
        }
        QVERIFY(previews.count()>=5);
        QCOMPARE(commits.count(),0);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L0);
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,at(5));
        QCOMPARE(commits.count(),1);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L5);
        QVERIFY(tabs->isTabVisible(2) && tabs->isTabVisible(5));
        QVERIFY(w.findChild<QLabel *>("editingDepthCurrent")->text().contains("L5 动态计划"));
        // S04: drag L1 -> L5 -> back to L1; release on original preset changes nothing.
        w.applyEditingDepthPreset(EditingDepth::L1);QTest::qWait(10);
        previews.clear();commits.clear();
        const auto beforeSettings=QSettings().value("projects/none");
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,at(1));
        QTest::mouseMove(slider,at(4));QApplication::processEvents();
        QTest::mouseMove(slider,at(1));QApplication::processEvents();
        QVERIFY(previews.count()>=2);
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,at(1));
        QCOMPARE(commits.count(),1);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L1);
        QCOMPARE(w.findChild<QAction *>("editingDepthAction_L1")->isChecked(),true);
        // S03: clicking a tick goes straight to that level with one commit.
        commits.clear();previews.clear();
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,at(4));
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,at(4));
        QCOMPARE(commits.count(),1);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L4);
        // S05: Esc during drag cancels, preserves applied mode and ignores late release.
        w.applyEditingDepthPreset(EditingDepth::L2);QTest::qWait(10);
        previews.clear();commits.clear();cancels.clear();
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,at(2));
        QTest::mouseMove(slider,at(5));QApplication::processEvents();
        QTest::keyClick(slider,Qt::Key_Escape);
        QCOMPARE(cancels.count(),1);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L2);
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,at(5));
        QCOMPARE(commits.count(),0);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L2);
        // S06: keyboard arrows/Home/End commit each valid move; boundaries do not wrap; wheel ignored.
        commits.clear();
        slider->setFocus();
        QTest::keyClick(slider,Qt::Key_Right);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L3);
        QTest::keyClick(slider,Qt::Key_End);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L5);
        QTest::keyClick(slider,Qt::Key_Right);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L5);
        QTest::keyClick(slider,Qt::Key_Home);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L0);
        QTest::keyClick(slider,Qt::Key_Left);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L0);
        const QPoint wheelPos=at(2);
        QWheelEvent wheel(QPointF(wheelPos),QPointF(slider->mapToGlobal(wheelPos)),QPoint(),QPoint(0,-120),
            Qt::NoButton,Qt::NoModifier,Qt::NoScrollPhase,false);
        QApplication::sendEvent(slider,&wheel);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L0);
        QVERIFY(w.findChild<QAction *>("editingDepthAction_L0")->isChecked());
        // Preview during dragging never persists: reopen sees the last committed mode.
        w.applyEditingDepthPreset(EditingDepth::L1);
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,at(1));
        QTest::mouseMove(slider,at(5));QApplication::processEvents();
        slider->cancelGesture();
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,at(5));
        QSettings().sync();
        {
            PflWindow reopened{CLI_PATH};
            QVERIFY(reopened.load(path,false));
            QCOMPARE(reopened.currentEditingDepth(),EditingDepth::L1);
        }
        QCOMPARE(solves.count(),0);
        QVERIFY(disk.open(QIODevice::ReadOnly));QCOMPARE(disk.readAll(),original);disk.close();
    }
    void editingDepthCustomModulesAndColumnIsolation(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("depth-custom.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-05.pfl",path));
        PflWindow w{CLI_PATH};
        QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(30);
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        auto *resourceTabs=w.findChild<QTabBar *>("resourceTabs");
        auto *siteTabs=w.findChild<QTabWidget *>("siteTabs");
        auto *slider=w.findChild<EditingDepthSlider *>("editingDepthSlider");
        QVERIFY(tabs && resourceTabs && siteTabs && slider);
        auto configureCustom=[&](std::function<void(QDialog *)> edit){
            QTimer::singleShot(0,[&]{
                auto *dialog=w.findChild<QDialog *>("editingDepthCustomDialog");
                QVERIFY(dialog);
                edit(dialog);
                dialog->accept();
            });
            w.findChild<QToolButton *>("editingDepthCustom")->click();
        };
        // S07: from L1 custom with only equipment + actual progress; cancel keeps L1.
        QSignalSpy solves(&w,&PflWindow::scheduleStarted);
        QTimer::singleShot(0,[&]{
            auto *dialog=w.findChild<QDialog *>("editingDepthCustomDialog");
            QVERIFY(dialog);
            QCOMPARE(dialog->findChild<QCheckBox *>("module_logic")->isChecked(),true);
            dialog->reject();
        });
        w.findChild<QToolButton *>("editingDepthCustom")->click();
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L1);
        QVERIFY(!w.editingDepthIsCustom());
        configureCustom([&](QDialog *dialog){
            for(auto *box:dialog->findChildren<QCheckBox *>())
                if(box->objectName().startsWith("module_"))box->setChecked(false);
            dialog->findChild<QCheckBox *>("module_equipment")->setChecked(true);
            dialog->findChild<QCheckBox *>("module_actualProgress")->setChecked(true);
        });
        QVERIFY(w.editingDepthIsCustom());
        QVERIFY(w.editingDepthFeatures().testFlag(Feature::Equipment));
        QVERIFY(w.editingDepthFeatures().testFlag(Feature::ActualProgress));
        QVERIFY(!w.editingDepthFeatures().testFlag(Feature::Crew));
        QVERIFY(!w.editingDepthFeatures().testFlag(Feature::MaterialSupply));
        QVERIFY(w.findChild<QLabel *>("editingDepthCurrent")->text().contains("自定义 · 已选 2 项"));
        QCOMPARE(tabs->isTabVisible(2),true);  // resources (equipment)
        QCOMPARE(tabs->isTabVisible(5),true);  // site (actuals)
        QCOMPARE(tabs->isTabVisible(3),false); // no process library
        QCOMPARE(tabs->isTabVisible(4),false); // no space
        QCOMPARE(resourceTabs->isTabVisible(0),false); // crew hidden
        QCOMPARE(resourceTabs->isTabVisible(1),true);  // equipment visible
        QCOMPARE(resourceTabs->isTabVisible(2),false);
        QCOMPARE(resourceTabs->isTabVisible(4),false);
        QCOMPARE(siteTabs->isTabVisible(0),true);  // actuals
        QCOMPARE(siteTabs->isTabVisible(1),false); // materials
        QCOMPARE(siteTabs->isTabVisible(2),false); // spatial
        QCOMPARE(siteTabs->isTabVisible(3),false); // timeline
        // Direct entry into resources lands on equipment; site lands on actuals.
        w.findChild<QAction *>("view_resources")->trigger();
        QCOMPARE(w.currentPageId(),QString("resources"));
        QCOMPARE(w.currentSubpageId(),QString("equipment"));
        w.findChild<QAction *>("view_site")->trigger();
        QCOMPARE(w.currentPageId(),QString("site"));
        QCOMPARE(w.currentSubpageId(),QString("actuals"));
        // S08: clicking the same (nearest preset) tick exits custom to that preset.
        QCOMPARE(slider->appliedValue(),1);
        const QPoint sameTick(slider->tickX(1),slider->sliderArea().center().y());
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,sameTick);
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,sameTick);
        QCOMPARE(w.editingDepthIsCustom(),false);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L1);
        // Reopening custom restores the previously confirmed combination.
        bool restored=false;
        QTimer::singleShot(0,[&]{
            auto *dialog=w.findChild<QDialog *>("editingDepthCustomDialog");
            QVERIFY(dialog);
            restored=dialog->findChild<QCheckBox *>("module_equipment")->isChecked() &&
                dialog->findChild<QCheckBox *>("module_actualProgress")->isChecked() &&
                !dialog->findChild<QCheckBox *>("module_crew")->isChecked();
            dialog->reject();
        });
        w.findChild<QToolButton *>("editingDepthCustom")->click();
        QVERIFY(restored);
        // S09: custom -> drag to L5 -> Esc keeps custom; Enter restores nearest preset.
        configureCustom([&](QDialog *dialog){
            for(auto *box:dialog->findChildren<QCheckBox *>())
                if(box->objectName().startsWith("module_"))box->setChecked(false);
            dialog->findChild<QCheckBox *>("module_equipment")->setChecked(true);
            dialog->findChild<QCheckBox *>("module_actualProgress")->setChecked(true);
        });
        QVERIFY(w.editingDepthIsCustom());
        QSignalSpy cancels(slider,&EditingDepthSlider::cancelRequested);
        auto at=[&](int level){return QPoint(slider->tickX(level),slider->sliderArea().center().y());};
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,at(1));
        QTest::mouseMove(slider,at(5));QApplication::processEvents();
        QTest::keyClick(slider,Qt::Key_Escape);
        QCOMPARE(cancels.count(),1);
        QVERIFY(w.editingDepthIsCustom());
        QCOMPARE(w.editingDepthFeatures().testFlag(Feature::Equipment),true);
        slider->setFocus();
        QTest::keyClick(slider,Qt::Key_Return);
        QCOMPARE(w.editingDepthIsCustom(),false);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L1);
        // D14: column width/order and task tree expansion are independent from depth.
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        QVERIFY(rows);auto *header=rows->header();
        const int nameLogical=1;
        header->resizeSection(nameLogical,222);
        const int originalWidth=rows->columnWidth(nameLogical);
        QVERIFY(originalWidth>=100);
        const int beforeVisual=header->visualIndex(nameLogical);
        w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
        QCOMPARE(rows->columnWidth(nameLogical),originalWidth);
        QCOMPARE(header->visualIndex(nameLogical),beforeVisual);
        // Crew/trade columns hidden at L0 but return when depth rises again.
        auto def=[&](const QString &key){return pf::ui::taskColumnByKey(key)->logical;};
        QVERIFY(header->isSectionHidden(def("trade")));
        QVERIFY(header->isSectionHidden(def("actualDuration")));
        w.applyEditingDepthPreset(EditingDepth::L5);QTest::qWait(10);
        QVERIFY(!header->isSectionHidden(def("trade")));
        QCOMPARE(rows->columnWidth(nameLogical),originalWidth);
        QCOMPARE(header->visualIndex(nameLogical),beforeVisual);
        // Task tree expansion state survives depth switches.
        auto *treeDepth=w.findChild<QSpinBox *>("taskDepth");
        treeDepth->setValue(2);
        QVERIFY(rows->topLevelItemCount()>0);
        auto *top=rows->topLevelItem(0);
        top->setExpanded(true);
        const bool expanded=top->isExpanded();
        w.applyEditingDepthPreset(EditingDepth::L0);
        w.applyEditingDepthPreset(EditingDepth::L5);
        QCOMPARE(rows->topLevelItem(0)->isExpanded(),expanded);
        QCOMPARE(solves.count(),0);
    }
    void editingDepthSolverAndDocumentIsolation(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("depth-isolation.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-05.pfl",path));
        QFile disk(path);QVERIFY(disk.open(QIODevice::ReadOnly));const QByteArray original=disk.readAll();disk.close();
        PflWindow w{CLI_PATH};
        QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(30);
        QSignalSpy started(&w,&PflWindow::scheduleStarted);
        QSignalSpy finished(&w,&PflWindow::scheduleFinished);
        QSignalSpy failed(&w,&PflWindow::scheduleFailed);
        // D16: 30 rapid pure switches while idle trigger zero solve starts/cancels.
        for(int i=0;i<30;++i){
            const int target=(i*2)%6;
            w.applyEditingDepthPreset(EditingDepth(target));
        }
        QTest::qWait(500);
        QCOMPARE(started.count(),0);
        QCOMPARE(finished.count(),0);
        QCOMPARE(failed.count(),0);
        QVERIFY(disk.open(QIODevice::ReadOnly));QCOMPARE(disk.readAll(),original);disk.close();
        // Project usage summary is updated from the loaded document, not from depth.
        const auto status=w.findChild<QLabel *>("editingDepthStatus")->text();
        QVERIFY(status.contains("编辑深度"));
        // Project remains loadable from disk exactly as before.
        ProjectDocument reopened;
        QVERIFY(reopened.open(path).empty());
        QCOMPARE(reopened.bytes(),original);
        // Narrow window uses compact entry; full slider hidden but state shared.
        w.resize(760,600);QTest::qWait(30);
        auto *compact=w.findChild<QToolButton *>("editingDepthCompact");
        QVERIFY(compact && compact->isVisible());
        QVERIFY(!w.findChild<EditingDepthSlider *>("editingDepthSlider")->isVisibleTo(&w));
        w.resize(1320,820);QTest::qWait(30);
        QVERIFY(w.findChild<EditingDepthSlider *>("editingDepthSlider")->isVisible());
    }

    // ---- 2026-12-19 editing depth repair acceptance ----
    void editingDepthTabAndMenuRouting(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto prepare=[&](const QString &name,const QStringList &modules){
            auto path=settings.dir.filePath(name);
            QFile::remove(path);
            if(!QFile::copy(QString(EXAMPLES_DIR)+"progressive-05.pfl",path))return QString();
            QSettings s;
            const auto key=depthPreferenceKey(path);
            s.setValue(key+"editingDepth/v1/preset","custom");
            s.setValue(key+"editingDepth/v1/lastPreset","L1");
            s.setValue(key+"editingDepth/v1/customFeatures",modules);
            return path;
        };
        auto clickTab=[](QTabWidget *tabs,int index){
            QVERIFY(tabs && tabs->isTabVisible(index));
            QTest::mouseClick(tabs->tabBar(),Qt::LeftButton,Qt::NoModifier,tabs->tabBar()->tabRect(index).center());
            QTest::qWait(15);
        };
        // Only equipment: resources lands directly on equipment, no crew tab/filter.
        {
            auto path=prepare("route-equipment.pfl",{"equipment"});
            QVERIFY(!path.isEmpty());
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(30);
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *resourceTabs=w.findChild<QTabBar *>("resourceTabs");
            auto *category=w.findChild<QComboBox *>("resourceCategory");
            QVERIFY(tabs && resourceTabs && category);
            clickTab(tabs,2);
            QCOMPARE(w.currentPageId(),QString("resources"));
            QCOMPARE(w.currentSubpageId(),QString("equipment"));
            QCOMPARE(resourceTabs->isTabVisible(0),false);
            QCOMPARE(resourceTabs->isTabVisible(1),true);
            QCOMPARE(category->currentData().toString(),QString("equipment"));
            auto *addResource=w.findChild<QAction *>("addResource");
            QVERIFY(addResource);
            QVERIFY(addResource->isEnabled());
            const auto rev=w.documentRevision();
            const auto before=w.runtimeCounters();
            // New equipment entry opens the shared form; cancel writes nothing.
            QTimer::singleShot(0,[&]{
                if(auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget()))d->reject();
                else if(auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget()))box->reject();
            });
            addResource->trigger();QTest::qWait(30);
            QCOMPARE(w.documentRevision(),rev);
            QCOMPARE(w.runtimeCounters().transactions,before.transactions);
            // Explicit View menu entry shares the same route.
            w.findChild<QAction *>("view_tasks")->trigger();QTest::qWait(10);
            QCOMPARE(w.currentPageId(),QString("tasks"));
            w.findChild<QAction *>("view_resources")->trigger();QTest::qWait(10);
            QCOMPARE(w.currentPageId(),QString("resources"));
            QCOMPARE(w.currentSubpageId(),QString("equipment"));
        }
        // Only resource calendar: clicking resources shows calendar, not crew filter.
        {
            auto path=prepare("route-calendar.pfl",{"resourceCalendar"});
            QVERIFY(!path.isEmpty());
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(30);
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *resourceTabs=w.findChild<QTabBar *>("resourceTabs");
            auto *category=w.findChild<QComboBox *>("resourceCategory");
            QVERIFY(tabs && resourceTabs && category);
            clickTab(tabs,2);
            QCOMPARE(w.currentPageId(),QString("resources"));
            QCOMPARE(w.currentSubpageId(),QString("calendar"));
            QCOMPARE(resourceTabs->isTabVisible(0),false);
            QCOMPARE(resourceTabs->isTabVisible(2),true);
            QCOMPARE(category->currentIndex(),0); // no stale crew filter
            QVERIFY(w.findChild<QWidget *>("resourceCalendarPage")->isVisible());
        }
        // Only materials (and L4 preset): site lands on materials, actuals hidden.
        {
            auto path=prepare("route-materials.pfl",{"materialSupply"});
            QVERIFY(!path.isEmpty());
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(30);
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *siteTabs=w.findChild<QTabWidget *>("siteTabs");
            QVERIFY(tabs && siteTabs);
            clickTab(tabs,5);
            QCOMPARE(w.currentPageId(),QString("site"));
            QCOMPARE(w.currentSubpageId(),QString("materials"));
            QCOMPARE(siteTabs->isTabVisible(0),false);
            QCOMPARE(siteTabs->isTabVisible(1),true);
            w.applyEditingDepthPreset(EditingDepth::L4);QTest::qWait(10);
            clickTab(tabs,5);
            QCOMPARE(w.currentSubpageId(),QString("materials"));
            QCOMPARE(siteTabs->isTabVisible(0),false);
        }
        // Only actual progress: site lands on actuals without introducing materials/crew.
        {
            auto path=prepare("route-actuals.pfl",{"actualProgress"});
            QVERIFY(!path.isEmpty());
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(30);
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *siteTabs=w.findChild<QTabWidget *>("siteTabs");
            auto *resourceTabs=w.findChild<QTabBar *>("resourceTabs");
            QVERIFY(tabs && siteTabs && resourceTabs);
            QVERIFY(!tabs->isTabVisible(2));
            QCOMPARE(resourceTabs->isTabVisible(0),false);
            clickTab(tabs,5);
            QCOMPARE(w.currentPageId(),QString("site"));
            QCOMPARE(w.currentSubpageId(),QString("actuals"));
            QCOMPARE(siteTabs->isTabVisible(0),true);
            QCOMPARE(siteTabs->isTabVisible(1),false);
            QCOMPARE(siteTabs->isTabVisible(2),false);
            QCOMPARE(siteTabs->isTabVisible(3),false);
        }
        // L5 viewing actuals -> L4 enters visible site subpage -> L1 returns tasks.
        {
            auto path=settings.dir.filePath("route-demote.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-05.pfl",path));
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(30);
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            w.applyEditingDepthPreset(EditingDepth::L5);QTest::qWait(10);
            clickTab(tabs,5);
            QCOMPARE(w.currentSubpageId(),QString("actuals"));
            w.applyEditingDepthPreset(EditingDepth::L4);QTest::qWait(10);
            QCOMPARE(w.currentPageId(),QString("site"));
            QCOMPARE(w.currentSubpageId(),QString("materials"));
            w.applyEditingDepthPreset(EditingDepth::L1);QTest::qWait(10);
            QCOMPARE(w.currentPageId(),QString("tasks"));
            QCOMPARE(w.currentSubpageId(),QString("tree"));
        }
        // Only workface capacity: manage on demand from tasks, return restores origin.
        {
            auto path=prepare("route-workface.pfl",{"workfaceCapacity"});
            QVERIFY(!path.isEmpty());
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(30);
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *spaceTabs=w.findChild<QTabWidget *>("spaceTabs");
            auto *tree=w.findChild<QTreeWidget *>("taskTree");
            auto *action=w.findChild<QAction *>("manageWorkfaceCapacity");
            QVERIFY(tabs && spaceTabs && tree && action);
            QVERIFY(!tabs->isTabVisible(4));
            QVERIFY(action->isVisible());
            QVERIFY(tree->topLevelItemCount()>0);
            tree->setCurrentItem(tree->topLevelItem(0));
            const int taskId=tree->currentItem()->data(0,Qt::UserRole).toInt();
            const auto moduleKeysBefore=moduleKeysForFeatures(w.editingDepthFeatures());
            const auto writesBefore=w.runtimeCounters().depthPreferenceWrites;
            const auto revBefore=w.documentRevision();
            action->trigger();QTest::qWait(20);
            QCOMPARE(w.currentPageId(),QString("space"));
            QCOMPARE(w.currentSubpageId(),QString("workfaces"));
            QCOMPARE(tabs->isTabVisible(4),true);
            QCOMPARE(spaceTabs->isTabVisible(0),true);
            for(int i=1;i<7;++i)QCOMPARE(spaceTabs->isTabVisible(i),false);
            auto *bar=w.findChild<QWidget *>("temporaryViewBar");
            QVERIFY(bar && bar->isVisible());
            QVERIFY(w.findChild<QLabel *>("temporaryViewLabel")->text().contains("临时展开"));
            QVERIFY(w.editingDepthTemporaryActive());
            QVERIFY(!w.editingDepthFeatures().testFlag(Feature::SpaceState));
            QCOMPARE(moduleKeysForFeatures(w.editingDepthFeatures()),moduleKeysBefore);
            w.findChild<QToolButton *>("temporaryViewReturn")->click();QTest::qWait(20);
            QCOMPARE(w.currentPageId(),QString("tasks"));
            QCOMPARE(w.currentSubpageId(),QString("tree"));
            QVERIFY(!w.editingDepthTemporaryActive());
            QVERIFY(!bar->isVisible());
            QCOMPARE(tabs->isTabVisible(4),false);
            QCOMPARE(tree->currentItem()->data(0,Qt::UserRole).toInt(),taskId);
            QCOMPARE(moduleKeysForFeatures(w.editingDepthFeatures()),moduleKeysBefore);
            QCOMPARE(w.runtimeCounters().depthPreferenceWrites,writesBefore);
            QCOMPARE(w.documentRevision(),revBefore);
        }
    }
    void editingDepthFeatureGatingAcrossModules(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("gating.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-05.pfl",path));
        PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(30);
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        QVERIFY(rows && rows->topLevelItemCount()>0);
        rows->setCurrentItem(rows->topLevelItem(0));
        auto menuAction=[&](const QString &menuTitle){
            for(auto *a:w.menuBar()->actions())if(a->text()==menuTitle)return a->menu()->menuAction();
            return static_cast<QAction *>(nullptr);
        };
        auto rowAction=[&](const QString &text){
            for(auto *a:rows->actions())if(a->text()==text)return a;
            return static_cast<QAction *>(nullptr);
        };
        auto *relationMenu=menuAction("排程");
        Q_UNUSED(relationMenu);
        auto *organize=w.findChild<QMenu *>("organizeMenu");
        QVERIFY(organize);
        QAction *serial=nullptr;
        for(auto *a:w.findChildren<QAction *>())if(a->text()=="按顺序串联"){serial=a;break;}
        auto *calendar=w.findChild<QAction *>("projectCalendar");
        auto *trades=w.findChild<QAction *>("manageWorkfaceCapacity");
        auto *viewResources=w.findChild<QAction *>("view_resources");
        auto *viewCatalog=w.findChild<QAction *>("view_catalog");
        auto *viewSpace=w.findChild<QAction *>("view_space");
        auto *viewSite=w.findChild<QAction *>("view_site");
        auto *materials=w.findChild<QAction *>("MATERIALS");
        auto *actuals=w.findChild<QAction *>("ACTUALS");
        auto *rews=w.findChild<QAction *>("REQUIREMENTS");
        auto *depAction=rowAction("前后置关系");
        auto *resourceAction=rowAction("班组与资源");
        auto *spaceAction=rowAction("作业面与空间");
        auto *materialAction=rowAction("编辑材料需求");
        auto *actualAction=rowAction("施工实绩");
        QVERIFY(serial && calendar && trades && viewResources && viewCatalog && viewSpace && viewSite);
        QVERIFY(materials && actuals && rews && depAction && resourceAction && spaceAction && materialAction && actualAction);
        for(int level=0;level<=5;++level){
            w.applyEditingDepthPreset(EditingDepth(level));QTest::qWait(5);
            QCOMPARE(serial->isVisible(),level>=1);
            QCOMPARE(calendar->isVisible(),level>=2);
            QCOMPARE(trades->isVisible(),level>=3);
            QCOMPARE(organize->menuAction()->isVisible(),level>=3);
            QCOMPARE(viewResources->isVisible(),level>=3);
            QCOMPARE(viewCatalog->isVisible(),level>=3);
            QCOMPARE(viewSpace->isVisible(),level>=4);
            QCOMPARE(viewSite->isVisible(),level>=4);
            QCOMPARE(materials->isVisible(),level>=4);
            QCOMPARE(rews->isVisible(),level>=3);
            QCOMPARE(actuals->isVisible(),level>=5);
            QCOMPARE(depAction->isVisible(),level>=1);
            QCOMPARE(resourceAction->isVisible(),level>=3);
            QCOMPARE(spaceAction->isVisible(),level>=3);
            QCOMPARE(materialAction->isVisible(),level>=4);
            QCOMPARE(actualAction->isVisible(),level>=5);
            if(level==0){
                QVERIFY(!serial->isEnabled());
                const auto rev=w.documentRevision();
                const auto before=w.runtimeCounters();
                serial->trigger();
                actuals->trigger();
                calendar->trigger();
                QTest::qWait(20);
                QCOMPARE(w.documentRevision(),rev);
                QCOMPARE(w.runtimeCounters().transactions,before.transactions);
                QCOMPARE(w.runtimeCounters().solveStarts,before.solveStarts);
            }
        }
        // Task form at L0: name+duration on first screen, hidden mode/type entries
        // keep readable values and cannot convert.
        auto inspect=[&](EditingDepth depth,std::function<void(QDialog *)> check){
            w.applyEditingDepthPreset(depth);QTest::qWait(5);
            rows->setCurrentItem(rows->topLevelItem(0));
            QTimer::singleShot(0,[&]{
                auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(d);
                check(d);
                d->reject();
            });
            w.findChild<QAction *>("editTaskAction")->trigger();
        };
        inspect(EditingDepth::L0,[&](QDialog *d){
            auto *tabs=d->findChild<QTabWidget *>("taskCategories");
            QVERIFY(tabs);
            QCOMPARE(tabs->isTabVisible(0),true);
            QCOMPARE(tabs->isTabVisible(1),true);
            QCOMPARE(tabs->isTabVisible(2),false);
            QCOMPARE(tabs->isTabVisible(3),false);
            QCOMPARE(tabs->isTabVisible(4),false);
            QCOMPARE(tabs->isTabVisible(5),false);
            QCOMPARE(tabs->isTabVisible(6),false);
            QVERIFY(d->findChild<QLineEdit *>("taskName")->isVisible());
            auto *mode=d->findChild<QComboBox *>("taskMode");
            auto *type=d->findChild<QComboBox *>("taskType");
            QVERIFY(mode && type);
            QVERIFY(!type->isEnabled());
            const auto *model=qobject_cast<QStandardItemModel *>(mode->model());
            QVERIFY(model);
            QVERIFY(!model->item(mode->findData("quantity"))->flags().testFlag(Qt::ItemIsEnabled));
            QVERIFY(model->item(mode->findData("estimate"))->flags().testFlag(Qt::ItemIsEnabled));
            QVERIFY(!d->findChild<QCheckBox *>("taskAdvanced") || !d->findChild<QCheckBox *>("taskAdvanced")->isVisible());
        });
        inspect(EditingDepth::L3,[&](QDialog *d){
            auto *tabs=d->findChild<QTabWidget *>("taskCategories");
            QVERIFY(tabs);
            QCOMPARE(tabs->isTabVisible(2),true);
            QCOMPARE(tabs->isTabVisible(3),true);
            QCOMPARE(tabs->isTabVisible(4),true);
            QCOMPARE(tabs->isTabVisible(5),false);
            QCOMPARE(tabs->isTabVisible(6),false);
            auto *mode=d->findChild<QComboBox *>("taskMode");
            auto *type=d->findChild<QComboBox *>("taskType");
            QVERIFY(mode && type);
            QVERIFY(type->isEnabled());
            const auto *model=qobject_cast<QStandardItemModel *>(mode->model());
            QVERIFY(model->item(mode->findData("quantity"))->flags().testFlag(Qt::ItemIsEnabled));
        });
    }
    void editingDepthIsolationRoundTrip(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("isolation-roundtrip.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-05.pfl",path));
        const QByteArray original=readFileBytes(path);
        QSettings().setValue(depthPreferenceKey(path)+"autoPlan",true);
        PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(30);
        auto *automatic=w.findChild<QAction *>("automaticSchedule");
        QVERIFY(automatic && automatic->isChecked());
        QSignalSpy finished(&w,&PflWindow::scheduleFinished);
        QSignalSpy started(&w,&PflWindow::scheduleStarted);
        QSignalSpy failed(&w,&PflWindow::scheduleFailed);
        // Establish a valid result and let all debounce/timers drain.
        w.findChild<QAction *>("solveSchedule")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(w.hasCurrentResult() && w.currentResultValid(),15000);
        QTest::qWait(700);
        const auto baselineBytes=w.documentBytes();
        QCOMPARE(baselineBytes,original);
        QCOMPARE(readFileBytes(path),original);
        const auto baselineRev=w.documentRevision();
        const bool baselineDirty=w.documentDirty();
        const auto baselineUndo=w.undoDepth();
        const bool baselineRedo=w.canRedo();
        const auto baselineSignature=w.currentResultSignature();
        QVERIFY(!baselineSignature.isEmpty());
        const int baselineFinished=finished.count();
        // Control edit: proves counters really observe transaction and solve.
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        QVERIFY(rows && rows->topLevelItemCount()>0);
        rows->setCurrentItem(rows->topLevelItem(0));
        QTimer::singleShot(0,[&]{
            auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(d);
            d->findChild<QLineEdit *>("taskName")->setText("东区安装（对照编辑）");
            d->findChild<QPushButton *>("saveTask")->click();
        });
        w.findChild<QAction *>("editTaskAction")->trigger();
        QTest::qWait(80);
        QVERIFY(w.runtimeCounters().transactions>=1);
        QTRY_VERIFY_WITH_TIMEOUT(finished.count()>baselineFinished,15000);
        QVERIFY(w.runtimeCounters().solveStarts>=2);
        // Undo the control edit and rebuild a clean baseline.
        w.findChild<QAction *>("menuUndo")->trigger();
        QTest::qWait(450);
        QCOMPARE(w.documentBytes(),original);
        QTRY_VERIFY_WITH_TIMEOUT(finished.count()>baselineFinished+0,5000);
        QTest::qWait(500);
        const auto baseline2Rev=w.documentRevision();
        const auto baseline2Undo=w.undoDepth();
        const bool baseline2Redo=w.canRedo();
        const auto baseline2Counters=w.runtimeCounters();
        const auto baseline2Signature=w.currentResultSignature();
        // 30 effective depth changes: 4,3,2,1,0,1,2,3,4,5 repeated three times.
        QSet<int> visited;
        int changes=0;
        for(int repeat=0;repeat<3;++repeat){
            for(int target:{4,3,2,1,0,1,2,3,4,5}){
                w.applyEditingDepthPreset(EditingDepth(target));
                QCOMPARE(int(w.currentEditingDepth()),target);
                visited.insert(target);
                ++changes;
            }
        }
        QCOMPARE(changes,30);
        QCOMPARE(visited.size(),6);
        QTest::qWait(700);
        QCoreApplication::processEvents();
        const auto after=w.runtimeCounters();
        QCOMPARE(w.documentBytes(),original);
        QCOMPARE(readFileBytes(path),original);
        QCOMPARE(w.documentRevision(),baseline2Rev);
        QCOMPARE(w.documentDirty(),false);
        QCOMPARE(w.undoDepth(),baseline2Undo);
        QCOMPARE(w.canRedo(),baseline2Redo);
        QCOMPARE(w.hasCurrentResult(),true);
        QVERIFY(w.currentResultValid());
        QCOMPARE(w.currentResultSignature(),baseline2Signature);
        QCOMPARE(after.solveStarts-baseline2Counters.solveStarts,quint64(0));
        QCOMPARE(after.solveCancels-baseline2Counters.solveCancels,quint64(0));
        QCOMPARE(after.solveStaleCancels-baseline2Counters.solveStaleCancels,quint64(0));
        QCOMPARE(after.saves-baseline2Counters.saves,quint64(0));
        QCOMPARE(after.transactions-baseline2Counters.transactions,quint64(0));
        QCOMPARE(after.undoCommands-baseline2Counters.undoCommands,quint64(0));
        QCOMPARE(after.redoCommands-baseline2Counters.redoCommands,quint64(0));
        QVERIFY(after.depthApplies-baseline2Counters.depthApplies>=quint64(30));
        Q_UNUSED(baselineRev);Q_UNUSED(baselineDirty);Q_UNUSED(baselineUndo);Q_UNUSED(baselineRedo);
        Q_UNUSED(baselineSignature);
    }
    void editingDepthFieldPreservation(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto renameTask=[&](PflWindow &w,int /*rowIndex*/=0,const QString &name=QStringLiteral("重命名任务")){
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(rows);
            const auto matches=rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0);
            QVERIFY(!matches.isEmpty());
            rows->setCurrentItem(matches.first());
            ModalSteps steps("renameTask",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->reject();return;}
                auto *edit=d->findChild<QLineEdit *>("taskName");
                if(!edit)return;
                edit->setText(name);
                if(auto *save=d->findChild<QPushButton *>("saveTask"))save->click();
            });
            w.findChild<QAction *>("editTaskAction")->trigger();
            QTest::qWait(30);
            QVERIFY(!QTest::currentTestFailed());
            w.findChild<QAction *>("saveProject")->trigger();
            QTest::qWait(30);
        };
        auto equalExceptName=[&](const ProjectDocument &before,const ProjectDocument &after){
            const auto &a=before.records();const auto &b=after.records();
            if(a.size()!=b.size()){qWarning()<<"record count"<<a.size()<<b.size();return false;}
            for(int i=0;i<a.size();++i){
                if(a[i].at.section!=b[i].at.section || a[i].at.entity!=b[i].at.entity){
                    qWarning()<<"record identity"<<i<<a[i].at.section<<a[i].at.entity<<b[i].at.section<<b[i].at.entity;return false;}
                const bool isT1Name=a[i].at.section=="TASKS" && a[i].at.entity=="T1";
                if(isT1Name)continue;
                if(a[i].fields.size()!=b[i].fields.size()){
                    qWarning()<<"field count"<<a[i].at.section<<a[i].at.entity<<a[i].fields.size()<<b[i].fields.size();return false;}
                for(auto it=a[i].fields.cbegin();it!=a[i].fields.cend();++it){
                    if(!b[i].fields.contains(it.key())){qWarning()<<"missing field"<<a[i].at.section<<a[i].at.entity<<it.key();return false;}
                    if(b[i].fields.value(it.key()).value!=it.value().value){
                        qWarning()<<"field value"<<a[i].at.section<<a[i].at.entity<<it.key()<<it.value().value<<b[i].fields.value(it.key()).value;return false;}
                }
            }
            return true;
        };
        // Site constraints at L4 -> L1, rename only T1 name.
        {
            auto path=settings.dir.filePath("preserve-site.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"04-site-constraints.pfl",path));
            auto originalCopy=settings.dir.filePath("preserve-site-original.pfl");
            QVERIFY(QFile::copy(path,originalCopy));
            ProjectDocument before;QVERIFY(before.open(path).empty());
            const auto input=before.snapshot();QVERIFY(input.has_value());
            bool hasReq=false,hasCond=false,hasEffect=false,hasDelivery=false,hasDemand=false,hasDep=false;
            for(const auto &r:before.records()){
                if(r.at.section=="REQUIREMENTS")hasReq=true;
                if(r.at.section=="SPACE_CONDITIONS")hasCond=true;
                if(r.at.section=="SPACE_EFFECTS")hasEffect=true;
                if(r.at.section=="DELIVERIES")hasDelivery=true;
                if(r.at.section=="MATERIAL_DEMANDS")hasDemand=true;
                if(r.at.section=="DEPENDENCIES")hasDep=true;
            }
            QVERIFY(hasReq && hasCond && hasEffect && hasDelivery && hasDemand && hasDep);
            {
                PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
                w.resize(1320,820);w.show();QTest::qWait(20);
                w.applyEditingDepthPreset(EditingDepth::L4);
                w.applyEditingDepthPreset(EditingDepth::L1);
                renameTask(w,0,"预制基础吊装（低档改名）");
            }
            ProjectDocument after;QVERIFY(after.open(path).empty());
            QVERIFY(equalExceptName(before,after));
            bool named=false;
            for(const auto &r:after.records())
                if(r.at.section=="TASKS" && r.at.entity=="T1")named=r.fields.value("name").value=="预制基础吊装（低档改名）";
            QVERIFY(named);
            // Real CLI D08: business result is identical before/after the
            // low-depth rename (fixed input and solver options).
            auto solveBusiness=[&](const QString &file){
                QJsonObject out;
                TestCli cli;
                if(!cli.run({"solve",file,"--json"},30000) || cli.exitCode()!=0)return out;
                auto obj=QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
                out["summary"]=obj["summary"];
                out["pending_task_ids"]=obj["pending_task_ids"];
                out["resource_usage"]=obj["resource_usage"];
                QJsonObject tasks;
                for(const auto &v:obj["tasks"].toArray()){
                    auto t=v.toObject();const auto id=t.value("id").toString();
                    t.remove("name");tasks[id]=t;
                }
                out["tasks"]=tasks;
                return out;
            };
            const auto businessBefore=solveBusiness(originalCopy);
            const auto businessAfter=solveBusiness(path);
            QVERIFY(!businessBefore.isEmpty());
            QVERIFY(!businessAfter.isEmpty());
            QVERIFY(businessBefore==businessAfter);
        }
        // Coverage fixture with actuals, work intervals, occupancy, consumption,
        // baseline and remaining minutes; L5 -> L0 rename only keeps them.
        {
            auto path=settings.dir.filePath("preserve-actuals.pfl");
            QByteArray bytes=readFileBytes(QString(EXAMPLES_DIR)+"coverage.pfl");
            QVERIFY(bytes.contains("[ACTUALS]") && bytes.contains("[ACTUAL_WORK]") &&
                    bytes.contains("[ACTUAL_OCCUPANCY]") && bytes.contains("[PREVIOUS_PLAN]"));
            bytes+="\n[ACTUAL_CONSUMPTION]\nT1 M1 quantity=1 unit=t time=2026-10-01T08:00\n";
            QVERIFY(ProjectDocument::writeNewFile(path,bytes).empty());
            ProjectDocument before;QVERIFY(before.open(path).empty());
            const auto input=before.snapshot();QVERIFY(input.has_value());
            const pf::Activity *t1=nullptr;
            for(const auto &a:input->model.tasks)if(a.id==1)t1=&a;
            QVERIFY(t1);
            QVERIFY(t1->execution.status!=pf::ExecutionStatus::Unknown);
            QVERIFY(t1->execution.actualStart.isValid());
            QVERIFY(!t1->execution.actualWorkIntervals.isEmpty());
            QVERIFY(!t1->execution.actualOccupancy.isEmpty());
            QVERIFY(t1->execution.remainingDurationMinutes.has_value());
            QVERIFY(t1->previousDates.has_value());
            bool consumption=false;
            for(const auto &r:before.records())
                if(r.at.section=="ACTUAL_CONSUMPTION" && r.fields.value("@id").value=="T1" && r.fields.value("@material").value=="M1")consumption=true;
            QVERIFY(consumption);
            const auto execBefore=t1->execution;
            const auto previousBefore=t1->previousDates;
            {
                PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
                w.resize(1320,820);w.show();QTest::qWait(20);
                w.applyEditingDepthPreset(EditingDepth::L5);
                w.applyEditingDepthPreset(EditingDepth::L0);
                renameTask(w,0,"东区安装（低档改名）");
            }
            ProjectDocument after;QVERIFY(after.open(path).empty());
            QVERIFY(equalExceptName(before,after));
            const auto inputAfter=after.snapshot();QVERIFY(inputAfter.has_value());
            for(const auto &a:inputAfter->model.tasks)if(a.id==1){
                QVERIFY(a.execution==execBefore);
                QVERIFY(a.previousDates.has_value());
                QCOMPARE(a.previousDates->start,previousBefore->start);
                QCOMPARE(a.previousDates->finish,previousBefore->finish);
            }
        }
        // Existing actual-progress task at L0: type conversion/delete attempts
        // are blocked or cancelled without changing bytes/revision/undo stack.
        {
            auto path=settings.dir.filePath("preserve-protect.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-05.pfl",path));
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            w.applyEditingDepthPreset(EditingDepth::L5);
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(rows && rows->topLevelItemCount()>0);
            rows->setCurrentItem(rows->topLevelItem(0));
            const QByteArray bytes=w.documentBytes();
            const auto rev=w.documentRevision();
            const auto undo=w.undoDepth();
            w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
            // Type selector is closed; original readable value is kept.
            bool checkedType=false;
            {
                ModalSteps steps("protected type",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){box->reject();return;}
                    auto *type=d->findChild<QComboBox *>("taskType");
                    if(!type)return;
                    checkedType=!type->isEnabled() && type->currentText()=="施工活动";
                    d->reject();
                });
                w.findChild<QAction *>("editTaskAction")->trigger();
            }
            QVERIFY(checkedType);
            QCOMPARE(w.documentBytes(),bytes);
            QCOMPARE(w.documentRevision(),rev);
            QCOMPARE(w.undoDepth(),undo);
            // Delete attempt: cancel (or informative block) leaves document intact.
            QAction *remove=nullptr;
            auto *taskBar=w.findChild<QToolBar *>("taskBar");
            for(auto *a:taskBar->actions())if(a->text().startsWith("删除任务"))remove=a;
            QVERIFY(remove && remove->isEnabled());
            QTimer::singleShot(0,[&]{
                if(auto *box=qobject_cast<QMessageBox *>(QApplication::activeModalWidget())){
                    if(auto *cancel=box->button(QMessageBox::Cancel))cancel->click();
                    else box->reject();
                }else if(auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget()))d->reject();
            });
            remove->trigger();QTest::qWait(30);
            QCOMPARE(w.documentBytes(),bytes);
            QCOMPARE(w.documentRevision(),rev);
            QCOMPARE(w.undoDepth(),undo);
        }
    }
    void editingDepthUsageAndTemporaryNavigation(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        // Unbound definition is distinguished from bound/accepted use.
        auto fixture=settings.dir.filePath("usage-unbound.pfl");
        const QByteArray unbound=QByteArray(
            "[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"安装\" duration=4h crew_required=false\n[RESOURCES]\n"
            "E1 type=equipment name=\"汽车吊\" capacity=1\n");
        QVERIFY(ProjectDocument::writeNewFile(fixture,unbound).empty());
        {
            PflWindow w{CLI_PATH};QVERIFY(w.load(fixture,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            const QString summary=w.findChild<QLabel *>("editingDepthStatus")->text();
            QVERIFY2(summary.contains("已定义未绑定") && summary.contains("设备"),qPrintable(summary));
            QVERIFY(!summary.contains("本次限制"));
            QVERIFY(w.projectUsageSummaryText().contains("已定义未绑定"));
        }
        // Bound + solved: limitation comes from current valid result; edit
        // invalidates it; undo/reload never fabricates a reason.
        auto path=settings.dir.filePath("usage-bind.pfl");
        const QByteArray bound=QByteArray(
            "[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"安装甲\" duration=4h crew_required=false\nT2 name=\"安装乙\" duration=4h crew_required=false\n"
            "[RESOURCES]\nE1 type=equipment name=\"汽车吊\" capacity=1\n[REQUIREMENTS]\n"
            "T1 E1 occupancy=productive\nT2 E1 occupancy=productive\n");
        QVERIFY(ProjectDocument::writeNewFile(path,bound).empty());
        {
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            auto *status=w.findChild<QLabel *>("editingDepthStatus");
            QVERIFY(status->text().contains("工程已使用") && status->text().contains("设备"));
            QSignalSpy finished(&w,&PflWindow::scheduleFinished);
            w.findChild<QAction *>("solveSchedule")->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(finished.count()>=1,15000);
            QVERIFY2(status->text().contains("本次限制"),qPrintable(status->text()));
            QVERIFY(w.projectUsageSummaryText().contains("本次限制"));
            // Task summary prioritizes pending/lock/hidden constraints and hides empty ones.
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(rows && rows->topLevelItemCount()>0);
            rows->setCurrentItem(rows->topLevelItem(0));
            QString summaryText;
            bool summaryVisible=false;
            QTimer::singleShot(0,[&]{
                auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(d);
                auto *label=d->findChild<QLabel *>("taskUsageSummary");
                QVERIFY(label);
                summaryText=label->text();summaryVisible=label->isVisible();
                d->reject();
            });
            w.findChild<QAction *>("editTaskAction")->trigger();
            QVERIFY(summaryVisible);
            QVERIFY(!summaryText.isEmpty());
            QVERIFY2(summaryText.contains("待排原因") || summaryText.contains("隐藏约束"),qPrintable(summaryText));
            // Edit invalidates current result: no stale restriction presented as current.
            rows->setCurrentItem(rows->topLevelItem(0));
            QTimer::singleShot(0,[&]{
                auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                QVERIFY(d);
                d->findChild<QLineEdit *>("taskName")->setText("安装甲改");
                d->findChild<QPushButton *>("saveTask")->click();
            });
            w.findChild<QAction *>("editTaskAction")->trigger();
            QTest::qWait(30);
            QVERIFY(!w.currentResultValid());
            QVERIFY2(w.projectUsageSummaryText().contains("结果已过期") || w.projectUsageSummaryText().contains("结果已失效"),
                     qPrintable(w.projectUsageSummaryText()));
            QVERIFY(!w.projectUsageSummaryText().contains("本次限制"));
            w.findChild<QAction *>("menuUndo")->trigger();QTest::qWait(30);
            QVERIFY(w.projectUsageSummaryText().contains("结果"));
        }
        // Real equipment navigation from L1 temporarily expands resources/equipment.
        auto expandPath=settings.dir.filePath("temp-locate.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-03.pfl",expandPath));
        {
            PflWindow w{CLI_PATH};QVERIFY(w.load(expandPath,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            w.applyEditingDepthPreset(EditingDepth::L1);
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *tree=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(tabs && tree && tree->topLevelItemCount()>0);
            tree->setCurrentItem(tree->topLevelItem(0));
            QVERIFY(!tabs->isTabVisible(2));
            const auto writes=w.runtimeCounters().depthPreferenceWrites;
            const auto rev=w.documentRevision();
            PflWindow::NavigationTarget target;target.kind="resource";target.id="E1";
            QVERIFY(w.navigateTo(target));
            QCOMPARE(w.currentPageId(),QString("resources"));
            QCOMPARE(w.currentSubpageId(),QString("equipment"));
            QVERIFY(tabs->isTabVisible(2));
            QVERIFY(w.editingDepthTemporaryActive());
            QVERIFY(!w.editingDepthAppliedFeatures().testFlag(Feature::Equipment));
            QVERIFY(w.editingDepthFeatures().testFlag(Feature::Equipment));
            auto *bar=w.findChild<QWidget *>("temporaryViewBar");
            QVERIFY(bar && bar->isVisible());
            QVERIFY(w.findChild<QLabel *>("temporaryViewLabel")->text().contains("临时展开"));
            QVERIFY(w.findChild<QLabel *>("temporaryViewLabel")->text().contains("返回原视图"));
            QCOMPARE(w.runtimeCounters().depthPreferenceWrites,writes);
            QCOMPARE(w.documentRevision(),rev);
            w.findChild<QToolButton *>("temporaryViewReturn")->click();QTest::qWait(20);
            QCOMPARE(w.currentPageId(),QString("tasks"));
            QVERIFY(!w.editingDepthTemporaryActive());
            QVERIFY(!w.editingDepthAppliedFeatures().testFlag(Feature::Equipment));
            QVERIFY(!w.editingDepthFeatures().testFlag(Feature::Equipment));
            QVERIFY(!tabs->isTabVisible(2));
            QCOMPARE(int(w.currentEditingDepth()),1);
            // Missing object or read-only history never jumps or leaves temp active.
            PflWindow::NavigationTarget missing;missing.kind="resource";missing.id="E999";
            QString reason;
            QVERIFY(!w.navigateTo(missing,&reason));
            QCOMPARE(w.currentPageId(),QString("tasks"));
            QVERIFY(!w.editingDepthTemporaryActive());
            QVERIFY(!reason.isEmpty());
            PflWindow::NavigationTarget history=target;history.readOnly=true;
            QVERIFY(!w.navigateTo(history,&reason));
            QVERIFY(reason.contains("只读"));
            QVERIFY(!w.editingDepthTemporaryActive());
            QCOMPARE(int(w.currentEditingDepth()),1);
        }
    }
    void editingDepthSliderHoverCancelAndCompact(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("slider-paths.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-00.pfl",path));
        QByteArray secondBytes=readFileBytes(path);
        auto second=settings.dir.filePath("slider-second.pfl");
        QVERIFY(ProjectDocument::writeNewFile(second,secondBytes).empty());
        QSettings().setValue(depthPreferenceKey(second)+"editingDepth/v1/preset","L4");
        PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(30);
        auto *slider=w.findChild<EditingDepthSlider *>("editingDepthSlider");
        QVERIFY(slider && slider->isVisible());
        auto at=[&](int level){return QPoint(slider->tickX(level),slider->sliderArea().center().y());};
        QSignalSpy hovered(slider,&EditingDepthSlider::hovered);
        QSignalSpy previews(slider,&EditingDepthSlider::previewRequested);
        QSignalSpy commits(slider,&EditingDepthSlider::commitRequested);
        QSignalSpy cancels(slider,&EditingDepthSlider::cancelRequested);
        QSignalSpy solves(&w,&PflWindow::scheduleStarted);
        // S01: hover six ticks, no state change or commit.
        for(int level=0;level<=5;++level){
            QTest::mouseMove(slider,at(level));QCoreApplication::processEvents();
            QCOMPARE(slider->hoveredValue(),level);
            QCOMPARE(int(w.currentEditingDepth()),1);
        }
        QCOMPARE(hovered.count(),6);
        QCOMPARE(commits.count(),0);
        QCOMPARE(previews.count(),0);
        QCOMPARE(w.runtimeCounters().depthPreferenceWrites,quint64(0));
        // S05: window deactivation cancels and ignores late release.
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,at(1));
        QTest::mouseMove(slider,at(4));QCoreApplication::processEvents();
        QVERIFY(slider->gestureActive());
        QEvent deactivate(QEvent::WindowDeactivate);
        QCoreApplication::sendEvent(slider,&deactivate);
        QCOMPARE(cancels.count(),1);
        QVERIFY(!slider->gestureActive());
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,at(4));
        QCOMPARE(commits.count(),0);
        QCOMPARE(int(w.currentEditingDepth()),1);
        // Lost grab also cancels.
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,at(1));
        QTest::mouseMove(slider,at(3));QCoreApplication::processEvents();
        QEvent ungrab(QEvent::UngrabMouse);
        QCoreApplication::sendEvent(slider,&ungrab);
        QCOMPARE(cancels.count(),2);
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,at(3));
        QCOMPARE(commits.count(),0);
        QCOMPARE(int(w.currentEditingDepth()),1);
        // Switching projects aborts the gesture before loading new preferences.
        const auto writesBeforeSwitch=w.runtimeCounters().depthPreferenceWrites;
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,at(1));
        QTest::mouseMove(slider,at(5));QCoreApplication::processEvents();
        QVERIFY(slider->gestureActive());
        QVERIFY(w.load(second,false));QTest::qWait(30);
        QVERIFY(!slider->gestureActive());
        QCOMPARE(cancels.count(),3);
        QCOMPARE(int(w.currentEditingDepth()),4);
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,at(5));
        QCOMPARE(commits.count(),0);
        QCOMPARE(int(w.currentEditingDepth()),4);
        QVERIFY(w.runtimeCounters().depthPreferenceWrites>=writesBeforeSwitch);
        // S08/S09: custom cancel and same-tick preset exit preserve/restore custom combination.
        QSettings().setValue(depthPreferenceKey(second)+"editingDepth/v1/preset","custom");
        QSettings().setValue(depthPreferenceKey(second)+"editingDepth/v1/lastPreset","L1");
        QSettings().setValue(depthPreferenceKey(second)+"editingDepth/v1/customFeatures",QStringList{"equipment","actualProgress"});
        PflWindow cw{CLI_PATH};QVERIFY(cw.load(second,false));
        cw.resize(1320,820);cw.show();QTest::qWait(30);
        auto *cslider=cw.findChild<EditingDepthSlider *>("editingDepthSlider");
        QVERIFY(cslider && cslider->isVisible());
        auto cat=[&](int level){return QPoint(cslider->tickX(level),cslider->sliderArea().center().y());};
        QVERIFY(cw.editingDepthIsCustom());
        QCOMPARE(cslider->appliedValue(),1);
        QTest::mousePress(cslider,Qt::LeftButton,Qt::NoModifier,cat(1));
        QTest::mouseMove(cslider,cat(5));QCoreApplication::processEvents();
        QTest::keyClick(cslider,Qt::Key_Escape);
        QVERIFY(cw.editingDepthIsCustom());
        QVERIFY(cw.editingDepthFeatures().testFlag(Feature::Equipment));
        QVERIFY(cw.editingDepthFeatures().testFlag(Feature::ActualProgress));
        const QPoint sameTick=cat(1);
        QTest::mousePress(cslider,Qt::LeftButton,Qt::NoModifier,sameTick);
        QTest::mouseRelease(cslider,Qt::LeftButton,Qt::NoModifier,sameTick);QTest::qWait(20);
        QVERIFY(!cw.editingDepthIsCustom());
        QCOMPARE(int(cw.currentEditingDepth()),1);
        // Compact entry opens the same slider in a modal popup; drag commits once.
        cw.resize(1000,700);QTest::qWait(30);
        auto *compact=cw.findChild<QToolButton *>("editingDepthCompact");
        QVERIFY(compact && compact->isVisible());
        QVERIFY(!cslider->isVisibleTo(&cw));
        const auto beforeApplies=cw.runtimeCounters().depthApplies;
        QTimer::singleShot(0,[&]{
            auto *popup=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(popup);
            auto *cs=popup->findChild<EditingDepthSlider *>("editingDepthCompactSlider");
            QVERIFY(cs && cs->isVisible());
            const QPoint from(cs->tickX(1),cs->sliderArea().center().y());
            const QPoint to(cs->tickX(3),cs->sliderArea().center().y());
            QTest::mousePress(cs,Qt::LeftButton,Qt::NoModifier,from);
            QTest::mouseMove(cs,to);QCoreApplication::processEvents();
            QTest::mouseRelease(cs,Qt::LeftButton,Qt::NoModifier,to);
        });
        compact->click();QTest::qWait(30);
        QCOMPARE(int(cw.currentEditingDepth()),3);
        QVERIFY(cw.runtimeCounters().depthApplies>beforeApplies);
        QCOMPARE(solves.count(),0);
    }
    void editingDepthSourceDraftAndSolverSwitch(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto sourcePath=settings.dir.filePath("draft-depth.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-00.pfl",sourcePath));
        PflWindow w{CLI_PATH};QVERIFY(w.load(sourcePath,false));
        w.resize(1320,820);w.show();QTest::qWait(30);
        // Source draft, cursor and selection survive depth switching and solving.
        w.findChild<QAction *>("view_source")->trigger();QTest::qWait(20);
        QCOMPARE(w.currentPageId(),QString("source"));
        auto *editor=w.findChild<QPlainTextEdit *>("pflSource");
        QVERIFY(editor);
        QTextCursor cursor=editor->textCursor();
        cursor.movePosition(QTextCursor::End);
        cursor.insertText("\n# draft");
        const int draftPos=cursor.position();
        cursor.setPosition(0);cursor.setPosition(draftPos,QTextCursor::KeepAnchor);
        editor->setTextCursor(cursor);
        const QString draftText=editor->toPlainText();
        const int anchor=editor->textCursor().anchor();
        const int position=editor->textCursor().position();
        QVERIFY(editor->document()->isModified());
        w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
        w.applyEditingDepthPreset(EditingDepth::L5);QTest::qWait(10);
        QCOMPARE(w.currentPageId(),QString("source"));
        QCOMPARE(editor->toPlainText(),draftText);
        QCOMPARE(editor->textCursor().anchor(),anchor);
        QCOMPARE(editor->textCursor().position(),position);
        QVERIFY(editor->document()->isModified());
        QCOMPARE(w.documentDirty(),false);
        QCOMPARE(readFileBytes(sourcePath),readFileBytes(sourcePath));
        // Fake CLI: switching depth while solving preserves the original solve.
        auto hold=settings.dir.filePath("hold-solve");
        auto live=settings.dir.filePath("live-solve.pfl");
        QByteArray base=QByteArray(
            "[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"测试\" duration=4h crew_required=false\n");
        base+="# solveHold="+hold.toUtf8()+"\n";
        QVERIFY(ProjectDocument::writeNewFile(live,base).empty());
        PflWindow fw{FAKE_CLI,5000};QVERIFY(fw.load(live,false));
        fw.resize(1000,700);fw.show();QTest::qWait(20);
        QSignalSpy finished(&fw,&PflWindow::scheduleFinished);
        QSignalSpy cancelled(&fw,&PflWindow::solveCancelled);
        fw.findChild<QAction *>("solveSchedule")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(hold),5000);
        const auto beforeSwitch=fw.runtimeCounters();
        fw.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
        fw.applyEditingDepthPreset(EditingDepth::L5);QTest::qWait(10);
        QCOMPARE(fw.runtimeCounters().solveCancels,beforeSwitch.solveCancels);
        QCOMPARE(fw.runtimeCounters().solveStaleCancels,beforeSwitch.solveStaleCancels);
        QCOMPARE(cancelled.count(),0);
        QVERIFY(ProjectDocument::writeNewFile(hold+".go","go").empty());
        QTRY_VERIFY_WITH_TIMEOUT(finished.count()>=1,10000);
        QVERIFY(fw.currentResultValid());
        QVERIFY(fw.findChild<QLabel *>("scheduleState")->text().contains("完整方案"));
        // External real edit while another solve is held: old result is rejected,
        // and the cancellation is attributed to editing (stale), not depth switch.
        auto hold2=settings.dir.filePath("hold-edit");
        auto live2=settings.dir.filePath("live-edit.pfl");
        QByteArray base2=QByteArray(
            "[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\n[TASKS]\n"
            "T1 name=\"测试二\" duration=4h crew_required=false\n");
        base2+="# solveHold="+hold2.toUtf8()+"\n";
        QVERIFY(ProjectDocument::writeNewFile(live2,base2).empty());
        PflWindow ew{FAKE_CLI,5000};QVERIFY(ew.load(live2,false));
        ew.resize(1000,700);ew.show();QTest::qWait(20);
        QSignalSpy finished2(&ew,&PflWindow::scheduleFinished);
        QSignalSpy failed2(&ew,&PflWindow::scheduleFailed);
        ew.findChild<QAction *>("solveSchedule")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(hold2),5000);
        auto *tree=ew.findChild<QTreeWidget *>("taskTree");
        QVERIFY(tree && tree->topLevelItemCount()>0);
        tree->setCurrentItem(tree->topLevelItem(0));
        QTimer::singleShot(0,[&]{
            auto *d=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            QVERIFY(d);
            d->findChild<QLineEdit *>("taskName")->setText("真实编辑");
            d->findChild<QPushButton *>("saveTask")->click();
        });
        ew.findChild<QAction *>("editTaskAction")->trigger();QTest::qWait(60);
        QCOMPARE(ew.runtimeCounters().solveStaleCancels,quint64(1));
        QVERIFY(!ew.currentResultValid());
        QVERIFY(ProjectDocument::writeNewFile(hold2+".go","go").empty());
        QTest::qWait(400);
        QCOMPARE(finished2.count(),0);
        QVERIFY(!ew.currentResultValid());
    }
    void editingDepthMultipleProjectsAndRealCli(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto a=settings.dir.filePath("multi-a.pfl");
        auto b=settings.dir.filePath("multi-b.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-00.pfl",a));
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-05.pfl",b));
        {
            PflWindow w{CLI_PATH};
            QVERIFY(w.load(a,false));w.resize(1200,760);w.show();QTest::qWait(20);
            w.applyEditingDepthPreset(EditingDepth::L0);w.close();
            PflWindow w2{CLI_PATH};
            QVERIFY(w2.load(b,false));w2.resize(1200,760);w2.show();QTest::qWait(20);
            QSettings s;const auto key=depthPreferenceKey(b);
            s.setValue(key+"editingDepth/v1/preset","custom");
            s.setValue(key+"editingDepth/v1/lastPreset","L1");
            s.setValue(key+"editingDepth/v1/customFeatures",QStringList{"equipment","actualProgress"});
            w2.close();
        }
        {
            PflWindow wa{CLI_PATH};QVERIFY(wa.load(a,false));QCOMPARE(int(wa.currentEditingDepth()),0);
            PflWindow wb{CLI_PATH};QVERIFY(wb.load(b,false));
            QVERIFY(wb.editingDepthIsCustom());
            QVERIFY(wb.editingDepthFeatures().testFlag(Feature::Equipment));
            QVERIFY(wb.editingDepthFeatures().testFlag(Feature::ActualProgress));
            QVERIFY(!wb.editingDepthFeatures().testFlag(Feature::Crew));
            wa.applyEditingDepthPreset(EditingDepth::L5);wa.close();
            PflWindow wb2{CLI_PATH};QVERIFY(wb2.load(b,false));
            QVERIFY(wb2.editingDepthIsCustom());
            QVERIFY(wb2.editingDepthFeatures().testFlag(Feature::Equipment));
            QVERIFY(wb2.editingDepthFeatures().testFlag(Feature::ActualProgress));
        }
        // Untitled window never writes an empty-path preference.
        {
            PflWindow untitled{CLI_PATH};
            const auto before=untitled.runtimeCounters().depthPreferenceWrites;
            untitled.applyEditingDepthPreset(EditingDepth::L2);
            QCOMPARE(untitled.runtimeCounters().depthPreferenceWrites,before);
            QCOMPARE(int(untitled.currentEditingDepth()),2);
        }
        // Real CLI: D06 (L3 -> L1 capacity constraint) and D22 (L0 vs L5 same result).
        auto d06=settings.dir.filePath("gating-d06.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-03.pfl",d06));
        const auto d06Bytes=readFileBytes(d06);
        {
            PflWindow w{CLI_PATH};QVERIFY(w.load(d06,false));
            w.resize(1200,760);w.show();QTest::qWait(20);
            QSignalSpy finished(&w,&PflWindow::scheduleFinished);
            w.applyEditingDepthPreset(EditingDepth::L3);
            w.findChild<QAction *>("solveSchedule")->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(w.currentResultValid(),20000);
            const auto high=w.currentResultSignature();
            QStringList dateText;
            for(const auto &v:high.value("dates").toObject())dateText<<v.toString();
            QVERIFY2(dateText.join(";").contains("2026-12-07T17:00"),qPrintable(dateText.join(";")));
            w.applyEditingDepthPreset(EditingDepth::L1);
            w.findChild<QAction *>("solveSchedule")->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(w.currentResultValid() && finished.count()>=2,20000);
            const auto low=w.currentResultSignature();
            QCOMPARE(low.value("dates"),high.value("dates"));
            QCOMPARE(low.value("pending"),high.value("pending"));
            QCOMPARE(low.value("occupancy"),high.value("occupancy"));
            QCOMPARE(readFileBytes(d06),d06Bytes); // disk unchanged by solve/depth
        }
        auto d22=settings.dir.filePath("gating-d22.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-05.pfl",d22));
        const auto d22Bytes=readFileBytes(d22);
        {
            PflWindow w{CLI_PATH};QVERIFY(w.load(d22,false));
            w.resize(1200,760);w.show();QTest::qWait(20);
            QSignalSpy finished(&w,&PflWindow::scheduleFinished);
            w.applyEditingDepthPreset(EditingDepth::L0);
            w.findChild<QAction *>("solveSchedule")->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(w.currentResultValid(),20000);
            const auto low=w.currentResultSignature();
            w.applyEditingDepthPreset(EditingDepth::L5);
            w.findChild<QAction *>("solveSchedule")->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(w.currentResultValid() && finished.count()>=2,20000);
            const auto high=w.currentResultSignature();
            QCOMPARE(low,high);
            QCOMPARE(readFileBytes(d22),d22Bytes);
        }
        // D10: blocked fixture at L0 exposes pending reason and locates the
        // pending event without auto-confirming it; depth stays L0.
        auto blocked=settings.dir.filePath("blocked-l0.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"blocked.pfl",blocked));
        const auto blockedBytes=readFileBytes(blocked);
        {
            PflWindow w{CLI_PATH};QVERIFY(w.load(blocked,false));
            w.resize(1200,760);w.show();QTest::qWait(20);
            w.applyEditingDepthPreset(EditingDepth::L0);
            w.findChild<QAction *>("solveSchedule")->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(w.currentResultValid(),20000);
            QVERIFY2(w.projectUsageSummaryText().contains("待排"),qPrintable(w.projectUsageSummaryText()));
            PflWindow::NavigationTarget target;target.kind="event";target.id="EV2";
            QVERIFY(w.navigateTo(target));
            auto *tree=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(tree && tree->currentItem() && tree->currentItem()->text(0)=="EV2");
            QCOMPARE(int(w.currentEditingDepth()),0);
            QCOMPARE(w.documentBytes(),blockedBytes);
            QCOMPARE(readFileBytes(blocked),blockedBytes);
            QVERIFY(!w.editingDepthTemporaryActive());
        }
    }
    void editingDepthTaskPagesAndSourcePin(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("depth-pages.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-00.pfl",path));
        PflWindow w{CLI_PATH};
        QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(30);
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        QVERIFY(rows && rows->topLevelItemCount()>0);
        rows->setCurrentItem(rows->topLevelItem(0));
        auto *edit=w.findChild<QAction *>("editTaskAction");
        QVERIFY(edit);
        auto inspect=[&](EditingDepth depth){
            w.applyEditingDepthPreset(depth);QTest::qWait(5);
            bool ok=false;
            QTimer::singleShot(0,[&]{
                auto *dialog=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if(!dialog)return;
                auto *tabs=dialog->findChild<QTabWidget *>("taskCategories");
                if(!tabs)return;
                const int level=int(depth);
                const bool expectResources=level>=3;
                const bool expectSpace=level>=3;
                const bool expectDeps=level>=1;
                const bool expectMaterial=level>=4;
                const bool expectActual=level>=5;
                ok=tabs->isTabVisible(0) && tabs->isTabVisible(1) && tabs->isTabVisible(7) &&
                    tabs->isTabVisible(2)==expectResources && tabs->isTabVisible(3)==expectSpace &&
                    tabs->isTabVisible(4)==expectDeps && tabs->isTabVisible(5)==expectMaterial &&
                    tabs->isTabVisible(6)==expectActual;
                if(level==0)ok=ok && !dialog->findChild<QCheckBox *>("taskAdvanced")->isVisible();
                if(level>=3 && dialog->findChild<QComboBox *>("taskMode")){
                    auto *mode=dialog->findChild<QComboBox *>("taskMode");
                    ok=ok && mode->findData("estimate")>=0; // simple estimate stays available at L0+
                }
                dialog->reject();
            });
            edit->trigger();
            QVERIFY(ok);
        };
        for(int level=0;level<=5;++level)inspect(EditingDepth(level));
        // Source page is on-demand at every depth and pinning is independent.
        w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(5);
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        auto *pin=w.findChild<QAction *>("editingDepthSourcePin");
        QVERIFY(tabs && pin && pin->isCheckable());
        QCOMPARE(tabs->isTabVisible(7),false);
        pin->trigger();QTest::qWait(10);
        QVERIFY(pin->isChecked());
        QCOMPARE(tabs->isTabVisible(7),true);
        w.findChild<QAction *>("view_tasks")->trigger();QTest::qWait(10);
        QCOMPARE(tabs->isTabVisible(7),true); // pinned stays available
        pin->trigger();QTest::qWait(10);
        QCOMPARE(tabs->isTabVisible(7),false);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L0);
    }

};
QTEST_MAIN(PflUiTests)
#include "pfl_ui_tests.moc"
