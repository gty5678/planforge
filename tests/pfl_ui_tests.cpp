#include "planforge/result_codec.h"
#include "ui/task_dialog.h"
#include "ui/appearance.h"
#include "ui/pfl_cli_process.h"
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
#include "ui/pfl_charts.h"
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
#include <QGroupBox>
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
#include <QToolTip>
#include <QHelpEvent>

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
        if(qEnvironmentVariableIsSet("PF_UI_TRACE"))qInfo()<<QDateTime::currentMSecsSinceEpoch()<<"modal"<<step<<d->windowTitle();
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
        // A synchronous transaction should not open a dialog in these fixtures.
        // Fail with the actual diagnostic instead of waiting for QtTest's watchdog.
        std::unique_ptr<ModalSteps> guard;
        if(name=="保存" || name=="撤销" || name=="重做"){
            guard=std::make_unique<ModalSteps>(name,[&](QDialog *dialog){
                auto *box=qobject_cast<QMessageBox *>(dialog);
                guard->fail("意外对话框 "+dialog->windowTitle()+" "+(box?box->text():dialog->objectName()));
            });
        }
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
namespace pf::ui {
class CliProcessTest {
    struct Delayed : QProcess {
        using QProcess::setProcessState;
    };
public:
    static void timeout(){
        CliProcess cli({CLI_PATH});
        auto *delayed=new Delayed;
        delayed->setParent(&cli);
        QPointer<QProcess> retired=delayed;
        cli.attach(delayed);
        delayed->setProcessState(QProcess::Starting);
        cli.active=true;
        QList<CliReply> replies;
        cli.completed=[&](CliReply r){replies.append(std::move(r));};
        QVERIFY(QMetaObject::invokeMethod(&cli.timer,"timeout",Qt::DirectConnection));
        QCOMPARE(replies.size(),1);
        QCOMPARE(replies.first().error,QString("CLI 启动超时"));
        cli.start({"schema","--json"});
        delayed->setProcessState(QProcess::NotRunning);
        delayed->start(CLI_PATH,{"schema","--json"});
        QTRY_VERIFY(retired.isNull());
        QTRY_COMPARE(replies.size(),2);
        QCOMPARE(replies.last().code,0);
    }
};
}
struct RenameCompare {
    bool ok=false;
    QString firstDiff;
};
// Field-level comparison for a low-depth task rename. Only the target task's
// name field may change; every other record/field/order/value must match.
static RenameCompare compareRenamedRecords(const pf::text::Document &before,const pf::text::Document &after,
                                           const QString &taskId,const QString &expectedName,
                                           const QString &taskSection="TASKS"){
    auto fail=[&](const QString &where,const QString &key,const QString &a,const QString &b){
        return RenameCompare{false,QStringLiteral("记录 %1 字段 %2 前=%3 后=%4").arg(where,key.isEmpty()?QStringLiteral("<结构>"):key,a,b)};
    };
    if(before.size()!=after.size())
        return fail("数量",{},QString::number(before.size()),QString::number(after.size()));
    int targetCount=0,nameHits=0;
    QString oldName;
    for(int i=0;i<before.size();++i){
        const auto &a=before.at(i),&b=after.at(i);
        const auto where=QString("%1(L%2) %3/%4").arg(i).arg(a.at.line).arg(a.at.section,a.at.entity);
        if(a.at.section!=b.at.section || a.at.entity!=b.at.entity)
            return fail(where,"记录身份",a.at.section+"/"+a.at.entity,b.at.section+"/"+b.at.entity);
        const bool target=a.at.section==taskSection && a.at.entity==taskId;
        if(target){++targetCount;oldName=a.fields.value("name").value;}
        for(auto it=a.fields.cbegin();it!=a.fields.cend();++it)
            if(!b.fields.contains(it.key()))
                return fail(where,it.key(),it.value().value,QStringLiteral("<字段已删除>"));
        for(auto it=b.fields.cbegin();it!=b.fields.cend();++it)
            if(!a.fields.contains(it.key()))
                return fail(where,it.key(),QStringLiteral("<新增字段>"),it.value().value);
        if(a.fields.size()!=b.fields.size())
            return fail(where,"<字段数量>",QString::number(a.fields.size()),QString::number(b.fields.size()));
        for(auto it=a.fields.cbegin();it!=a.fields.cend();++it){
            const auto &va=it.value().value;
            const auto &vb=b.fields.value(it.key()).value;
            if(va==vb)continue;
            if(target && it.key()=="name"){
                ++nameHits;
                if(vb!=expectedName)
                    return fail(where,it.key(),va,vb+QStringLiteral("（期望 %1）").arg(expectedName));
                continue;
            }
            return fail(where,it.key(),va,vb);
        }
    }
    if(targetCount!=1)
        return fail("目标任务 "+taskId,"<目标命中>",QString::number(targetCount),"1");
    if(nameHits!=1)
        return fail("目标任务 "+taskId,"name","0",QStringLiteral("实际变更 %1 次").arg(nameHits));
    if(oldName==expectedName)
        return fail("目标任务 "+taskId,"name",oldName,QStringLiteral("原名与期望新名称相同"));
    return RenameCompare{true,{}};
}
RenameCompare compareRenamedDocuments(const ProjectDocument &before,const ProjectDocument &after,
                                      const QString &taskId,const QString &expectedName,
                                      const QString &taskSection="TASKS"){
    return compareRenamedRecords(before.records(),after.records(),taskId,expectedName,taskSection);
}
static QJsonObject normalizedCliSolve(const QByteArray &output,int exitCode,const QStringList &requiredTaskIds,
                                      QString *reason){
    auto fail=[&](const QString &message){if(reason)*reason=message;return QJsonObject{};};
    if(exitCode!=0)return fail(QString("CLI 退出码 %1").arg(exitCode));
    QJsonParseError parse{};
    const auto parsed=QJsonDocument::fromJson(output,&parse);
    if(parse.error!=QJsonParseError::NoError || !parsed.isObject())return fail("CLI JSON 解析失败："+parse.errorString());
    const auto root=parsed.object();
    for(const QString &key:{"status","complete","tasks","pending_task_ids","resource_usage","summary","objectives","violations"})
        if(!root.contains(key))return fail("CLI JSON 缺少顶层字段："+key);
    if(!root.value("status").isString() || root.value("status").toString().isEmpty())return fail("CLI status 为空");
    if(!root.value("tasks").isArray() || !root.value("pending_task_ids").isArray() ||
       !root.value("resource_usage").isArray())return fail("CLI 关键结果不是数组");
    const auto tasks=root.value("tasks").toArray();
    if(tasks.isEmpty())return fail("CLI 任务数组为空");
    QSet<QString> ids;
    QJsonArray normalizedTasks;
    bool hasForecast=false;
    for(const auto &entry:tasks){
        if(!entry.isObject())return fail("CLI 任务项不是对象");
        const auto task=entry.toObject();
        const auto id=task.value("id").toString();
        if(id.isEmpty())return fail("CLI 任务缺少稳定 id");
        if(ids.contains(id))return fail("CLI 任务 id 重复："+id);
        ids.insert(id);
        for(const QString &key:{"name","kind","execution_status","forecast","crew_id","occupancy",
                                "material_reservations","pending","pending_reason","reason","conflicts"})
            if(!task.contains(key))return fail(QString("CLI 任务 %1 缺少字段 %2").arg(id,key));
        if(!task.value("forecast").isNull())hasForecast=true;
        QJsonObject normalized;
        for(const auto &key:{"id","kind","execution_status","event_status","forecast","crew_id",
                             "occupancy","material_reservations","pending","pending_reason","reason",
                             "conflicts","violations","historical_conflicts","materials","space_requirements",
                             "bound_resource_ids","constraints","driving_constraints"})
            if(task.contains(key))normalized.insert(key,task.value(key));
        normalizedTasks.append(normalized);
    }
    if(!requiredTaskIds.isEmpty()){
        const QSet<QString> expected(requiredTaskIds.cbegin(),requiredTaskIds.cend());
        if(ids!=expected)return fail(QStringLiteral("CLI 任务 ID 集合不符：%1").arg(QStringList(ids.cbegin(),ids.cend()).join(",")));
    }
    if(!hasForecast)return fail("CLI 没有任何任务的预测日期");
    for(const auto &entry:root.value("resource_usage").toArray()){
        if(!entry.isObject())return fail("CLI resource_usage 项不是对象");
        const auto usage=entry.toObject();
        for(const QString &key:{"resource_id","peak","load_hours","capacity_hours","binding_count","utilization","window"})
            if(!usage.contains(key))return fail("CLI resource_usage 缺少字段："+key);
    }
    QJsonObject out;
    out["status"]=root.value("status");
    out["complete"]=root.value("complete");
    out["tasks"]=normalizedTasks;
    QJsonArray pending=root.value("pending_task_ids").toArray();
    QStringList pendingIds;
    for(const auto &v:pending)pendingIds<<v.toString();
    pendingIds.sort();
    QJsonArray sortedPending;for(const auto &id:pendingIds)sortedPending.append(id);
    out["pending_task_ids"]=sortedPending;
    QJsonArray usage=root.value("resource_usage").toArray();
    QList<QJsonObject> usageRows;
    for(const auto &v:usage)usageRows<<v.toObject();
    std::sort(usageRows.begin(),usageRows.end(),[](const QJsonObject &a,const QJsonObject &b){
        return a.value("resource_id").toString()<b.value("resource_id").toString();
    });
    QJsonArray sortedUsage;for(const auto &row:usageRows)sortedUsage.append(row);
    out["resource_usage"]=sortedUsage;
    out["summary"]=root.value("summary");
    out["objectives"]=root.value("objectives");
    out["violations"]=root.value("violations");
    out["impossible"]=root.value("impossible");
    return out;
}
static QJsonObject runCliSolveNormalized(const QString &file,const QStringList &requiredTaskIds,QString *reason){
    TestCli cli;
    const bool finished=cli.run({"solve",file,"--json"},30000);
    if(!finished){if(reason)*reason="CLI 未正常结束";return {};}
    return normalizedCliSolve(cli.readAllStandardOutput(),cli.exitCode(),requiredTaskIds,reason);
}
static QJsonObject cliTaskReport(const QString &file,bool *ok=nullptr){
    if(ok)*ok=false;
    TestCli cli;
    if(!cli.run({"solve",file,"--json"},30000) || cli.exitCode()!=0)return {};
    QJsonParseError parse{};
    const auto root=QJsonDocument::fromJson(cli.readAllStandardOutput(),&parse).object();
    if(parse.error!=QJsonParseError::NoError)return {};
    const auto tasks=root.value("tasks").toArray();
    if(tasks.isEmpty() || !tasks.first().isObject())return {};
    if(ok)*ok=true;
    return tasks.first().toObject();
}
class PflUiTests:public QObject {
    Q_OBJECT
private slots:
    void legacySchedulePresentation(){
        for(QString name:{"minimal","07-task-modes"}){
            auto data=readFileBytes(QString(EXAMPLES_DIR)+name+".pfl");
            auto parsed=pf::text::parse(data);
            QVERIFY(parsed.input);
            const auto payload=readFileBytes(QString(EXAMPLES_DIR)+"../tests/fixtures/results/"+name+".b64");
            auto old=pf::decodeSchedule(QByteArray::fromBase64(payload));
            pf::ui::SolverProcess client(CLI_PATH);
            bool done=false;
            QString failure;
            client.submit({name+".pfl",1,1,data,*parsed.input,old},[&](const auto &,const auto &r,const auto &view,QString error){
                done=true;
                failure=error;
                if(!error.isEmpty())return;
                QCOMPARE(r.dates,old.dates);
                QCOMPARE(r.causes,old.causes);
                QCOMPARE(r.methods,old.methods);
                QVERIFY(view.report.value("search")["dropped_conflicts"].isNull());
            });
            QTRY_VERIFY_WITH_TIMEOUT(done,10000);
            QVERIFY2(failure.isEmpty(),qPrintable(failure));
        }
    }
    void methodOldCli(){
        auto data=readFileBytes(QString(EXAMPLES_DIR)+"07-task-modes.pfl");
        auto parsed=pf::text::parse(data);
        QVERIFY(parsed.input);
        pf::ui::SolverProcess old(FAKE_CLI,5000);
        QString failure;bool started=false;
        old.solveStarted=[&]{started=true;};
        old.submit({"methods.pfl",1,1,data,*parsed.input},[&](const auto &,const auto &,const auto &,QString error){failure=error;});
        QTRY_VERIFY_WITH_TIMEOUT(failure.contains("施工方式"),10000);
        QVERIFY(!started);
    }
    void elapsedSaveReopenSolve(){
        ProgressiveWindow p;
        QVERIFY(p.open(R"([FORMAT]
version=1
[PROJECT]
start=2026-11-06T16:00
objective=earliest
[TASKS]
T1 name="work" duration=119min calendar=elapsed crew_required=false
[EVENTS]
EV2 name="gate" status=derived calendar=elapsed
[DEPENDENCIES]
T1 -> EV2
)"));
        auto *editor=p.window.findChild<QPlainTextEdit *>("pflSource");
        QVERIFY(editor->find("119min"));
        editor->insertPlainText("120min");
        auto *apply=p.window.findChild<QPushButton *>("sourceApply");
        QTRY_VERIFY(apply->isEnabled());
        apply->click();
        p.trigger("保存");
        QVERIFY(readFileBytes(p.path).contains("120min"));
        pf::ui::PflWindow reopened(CLI_PATH);
        QVERIFY(reopened.load(p.path,false));
        QSignalSpy done(&reopened,SIGNAL(scheduleFinished()));
        for(auto *a:reopened.findChildren<QAction *>())if(a->text()=="计算排程")a->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        auto result=reopened.currentResultSignature();
        QVERIFY(result["valid"].toBool() && result["complete"].toBool());
        QVERIFY(result["dates"].toObject()["2"].toString().contains("18:00"));
    }
    void methodCli(){
        ProgressiveWindow p;
        QVERIFY(p.open(readFileBytes(QString(EXAMPLES_DIR)+"07-task-modes.pfl")));
        QSignalSpy done(&p.window,SIGNAL(scheduleFinished()));
        p.trigger("计算排程");
        QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
        auto result=p.window.currentResultSignature();
        QVERIFY(result["valid"].toBool());QVERIFY(result["complete"].toBool());
        auto occupancy=result["occupancy"].toObject()["1"].toObject();
        QVERIFY(occupancy.contains("2"));QVERIFY(!occupancy.contains("1"));
    }
    void methodInheritance(){
        using namespace pf::ui;
        for(int scenario:{0,1,2}){
            ProgressiveWindow p;
            QByteArray raw=R"([FORMAT]
version=1
[PROJECT]
start=2026-12-07T08:00
[TASKS]
T1 name="wall" duration=6h crew_required=false
[EXECUTION_MODES]
XM1 task=T1 name="first"
XM2 task=T1 name="second" duration=4h
)";
            if(scenario==2)raw.replace("first\"","first\" duration=6h");
            QVERIFY(p.open(raw));auto &w=p.window;
            w.applyEditingDepthPreset(EditingDepth::L3);
            w.applyEditingDepthPreset(EditingDepth::L2);
            const auto rev=w.documentRevision();const auto undo=w.undoDepth();
            auto *tree=w.findChild<QTreeWidget *>("taskTree");
            tree->setCurrentItem(tree->findItems("T1",Qt::MatchExactly).first());
            int previews=0;
            {
                ModalSteps steps("继承预览",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){
                        // Qt on macOS keeps QMessageBox::windowTitle() empty regardless of the constructor title.
                        const bool titleMatches=box->windowTitle()=="施工方式继承变更"
#ifdef Q_OS_MACOS
                            || box->windowTitle().isEmpty()
#endif
                            ;
                        if(scenario || !titleMatches || ++previews>2 ||
                           !box->text().contains("XM1") || !box->text().contains("360 → 120") || box->text().contains("XM2")){
                            steps.fail(box->text());return;
                        }
                        box->button(previews==1?QMessageBox::Cancel:QMessageBox::Ok)->click();return;
                    }
                    auto *save=d->findChild<QPushButton *>("saveTask");
                    if(!save){steps.fail(d->windowTitle());return;}
                    auto *duration=d->findChild<QDoubleSpinBox *>("durationValue");
                    if(scenario==1)d->findChild<QLineEdit *>("taskName")->setText("renamed");
                    else duration->setValue(2);
                    save->click();
                    if(scenario || !d->isVisible())return;
                    QCOMPARE(w.documentBytes(),raw);QCOMPARE(w.documentRevision(),rev);QCOMPARE(w.undoDepth(),undo);
                    QCOMPARE(duration->value(),2.);
                    d->findChild<QTabWidget *>("taskCategories")->setCurrentIndex(1);
                    d->findChild<QPushButton *>("executionModes")->click();
                    QCoreApplication::processEvents();
                    auto *table=d->findChild<QTableWidget *>("methodTable");
                    if(!table->isVisible() || d->focusWidget()!=table){steps.fail("方式表格未获得焦点");return;}
                    save->click();
                });
                w.findChild<QAction *>("editTaskAction")->trigger();
            }
            QCOMPARE(previews,scenario?0:2);
            QCOMPARE(w.currentEditingDepth(),EditingDepth::L2);
            QCOMPARE(w.undoDepth(),undo+1);
            auto saved=w.documentBytes();
            if(scenario==1)QVERIFY(saved.contains("renamed"));
            auto result=pf::text::solve(pf::text::parse(saved).input.value());
            QCOMPARE(result.methods.value(1),scenario?2:1);
            QCOMPARE(result.forecast.value(1).finish.time(),QTime(scenario?12:10,0));
            p.trigger("保存");QCOMPARE(readFileBytes(p.path),saved);
            ProjectDocument reopened;QVERIFY(reopened.open(p.path).empty());QCOMPARE(reopened.bytes(),saved);
            if(!scenario){
                QSignalSpy done(&w,SIGNAL(scheduleFinished()));
                p.trigger("计算排程");QTRY_COMPARE_WITH_TIMEOUT(done.count(),1,10000);
                QVERIFY(w.currentResultSignature()["complete"].toBool());
            }
            p.trigger("撤销");QCOMPARE(w.documentBytes(),raw);
            auto original=pf::text::solve(pf::text::parse(raw).input.value());
            QCOMPARE(original.methods.value(1),2);QCOMPARE(original.forecast.value(1).finish.time(),QTime(12,0));
        }
    }
    void methodMaterialization(){
        using namespace pf::ui;
        for(bool quantity:{false,true}){
            ProgressiveSettings settings;
            auto path=settings.dir.filePath("convert.pfl");
            QByteArray raw=R"([FORMAT]
version=1
[PROJECT]
start=2026-12-07T08:00
[RESOURCES]
C1 type=crew name="A" skills=A
C2 type=crew name="B" skills=B
E3 type=equipment name="common"
E4 type=equipment name="extra"
[TASKS]
T1 name="wall" trade=A mode=fixed duration=6h crew_required=true
[REQUIREMENTS]
T1 E3 demand=1 occupancy=productive
[EXECUTION_MODES]
XM1 task=T1 name="first"
XM2 task=T1 name="second" trade=B
[MODE_REQUIREMENTS]
XM2 E4 demand=1 occupancy=productive
)";
            if(quantity){
                raw.replace("mode=fixed duration=6h crew_required=true","mode=quantity quantity=1 unit=m2 productivity=100000 efficiency=0.0001");
                raw.replace("trade=B","efficiency=0.00005");
            }
            ProjectDocument doc;
            QVERIFY(ProjectDocument::writeNewFile(path,raw).empty());
            auto errors=doc.open(path);QVERIFY2(errors.empty(),qPrintable(errors.value(0).message));
            auto control=pf::text::solve(*doc.snapshot());
            QCOMPARE(control.crewAssignments.value(1),1);
            if(quantity)QCOMPARE(control.remainingMinutes.value(1),6);
            TaskDialog::Options options;options.dayStart=QTime(8,0);options.document=&doc;
            options.resources=*doc.snapshot()->model.availableResources;
            options.features=quantity?presetFeatures(EditingDepth::L3):moduleFeatures({"executionModes"});
            TaskDialog d(options,doc.snapshot()->model.tasks.first());
            d.findChild<QPushButton *>("executionModes")->click();
            auto *grid=d.findChild<QTableWidget *>("methodTable");
            grid->selectRow(0);
            QPushButton *remove=nullptr;
            for(auto *b:d.findChildren<QPushButton *>())if(b->text()=="删除 / 转普通任务")remove=b;
            QVERIFY(remove);
            int prompts=0;
            ModalSteps confirm("转换",[&](QDialog *dialog){
                auto *box=qobject_cast<QMessageBox *>(dialog);
                if(!box || !box->button(QMessageBox::Yes)){confirm.fail(dialog->windowTitle());return;}
                const auto expected=quantity?"效率 "+QString::number(0.00005,'g',17):QString("工种 B");
                if(!box->text().contains(expected)){confirm.fail(box->text());return;}
                box->button(++prompts==1?QMessageBox::No:QMessageBox::Yes)->click();
            });
            const auto rev=doc.revision();const auto undo=doc.undoDepth();
            remove->click();QCOMPARE(grid->rowCount(),2);
            QCOMPARE(doc.bytes(),raw);QCOMPARE(doc.revision(),rev);QCOMPARE(doc.undoDepth(),undo);
            remove->click();QCOMPARE(grid->rowCount(),0);
            errors=doc.editTask(d.task(),d.resourceIds(),false,false,false,[&](const auto &rows){return d.relatedPlan(rows,"T1");});
            QVERIFY2(errors.empty(),qPrintable(errors.value(0).message));
            QCOMPARE(doc.revision(),rev+1);QCOMPARE(doc.undoDepth(),undo+1);
            const auto saved=doc.bytes();
            QVERIFY(doc.undo());QCOMPARE(doc.bytes(),raw);
            QVERIFY(doc.redo());QCOMPARE(doc.bytes(),saved);
            QVERIFY(doc.save().empty());
            ProjectDocument reopened;QVERIFY(reopened.open(path).empty());QCOMPARE(reopened.bytes(),saved);
            const auto input=reopened.snapshot();const auto a=input->model.tasks.first();
            QVERIFY(a.methods.isEmpty());QCOMPARE(a.requirements.size(),2);
            QCOMPARE(a.requirements.first().resourceId,3);QCOMPARE(a.requirements.last().resourceId,4);
            auto result=pf::text::solve(*input);
            QVERIFY(result.isComplete());
            if(quantity){
                QCOMPARE(a.production.efficiency,0.00005);QCOMPARE(result.remainingMinutes.value(1),12);
            }else{
                QCOMPARE(a.trade,QString("B"));QCOMPARE(result.crewAssignments.value(1),2);
            }
        }
    }
    void methodConversionShortDuration(){
        using namespace pf::ui;
        auto fixture=[](int minutes){
            QByteArray raw=R"([FORMAT]
version=1
[PROJECT]
start=2026-12-07T08:00
[RESOURCES]
C1 type=crew name="A" skills=A
E3 type=equipment name="common"
E4 type=equipment name="extra"
[TASKS]
T1 name="wall" trade=A mode=fixed duration=6h crew_required=true
[REQUIREMENTS]
T1 E3 demand=1 occupancy=productive
[EXECUTION_MODES]
XM1 task=T1 name="first"
XM2 task=T1 name="second" trade=A duration=DURATION
[MODE_REQUIREMENTS]
XM2 E4 demand=1 occupancy=productive
)";
            raw.replace("DURATION",QByteArray::number(minutes)+"min");
            return raw;
        };
        for(int minutes:{1,2,4}){
            ProgressiveWindow p;
            const auto raw=fixture(minutes);
            QVERIFY(p.open(raw));
            auto &w=p.window;
            w.resize(1320,820);QTest::qWait(10);
            w.applyEditingDepthPreset(EditingDepth::L3);
            bool ok=false;
            const auto beforeCli=cliTaskReport(p.path,&ok);
            QVERIFY2(ok,"转换前真实 CLI 失败");
            QCOMPARE(beforeCli["method"].toString(),QString("XM2"));
            QCOMPARE(beforeCli["effective_minutes"].toInt(),minutes);
            QCOMPARE(beforeCli["forecast"].toObject().value("remaining_minutes").toInt(),minutes);
            const auto rev=w.documentRevision();const auto undo=w.undoDepth();
            auto *tree=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(tree);
            auto selectT1=[&]{
                const auto items=tree->findItems("T1",Qt::MatchExactly);
                QCOMPARE(items.size(),1);
                tree->setCurrentItem(items.first());
            };
            int conversionPrompts=0;
            {
                ModalSteps steps("取消转换与表单",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){
                        ++conversionPrompts;
                        const auto text=box->text();
                        if(!text.contains("保留 XM2 second") || !text.contains(QString("工期 %1 分钟").arg(minutes)) ||
                           !text.contains("E4")){
                            steps.fail(text);return;
                        }
                        box->button(conversionPrompts==1?QMessageBox::No:QMessageBox::Yes)->click();
                        return;
                    }
                    auto *save=d->findChild<QPushButton *>("saveTask");
                    if(!save){steps.fail(d->windowTitle());return;}
                    auto *tabs=d->findChild<QTabWidget *>("taskCategories");
                    tabs->setCurrentIndex(1);
                    auto *toggle=d->findChild<QPushButton *>("executionModes");
                    if(!toggle){steps.fail("缺少施工方式入口");return;}
                    toggle->click();
                    auto *grid=d->findChild<QTableWidget *>("methodTable");
                    if(!grid || grid->rowCount()!=2){steps.fail("施工方式表行数异常");return;}
                    grid->selectRow(0);
                    QPushButton *remove=nullptr;
                    for(auto *b:d->findChildren<QPushButton *>())if(b->text()=="删除 / 转普通任务")remove=b;
                    if(!remove){steps.fail("缺少转换按钮");return;}
                    remove->click();
                    if(grid->rowCount()!=2){steps.fail("取消转换仍移除了方式");return;}
                    QCOMPARE(w.documentBytes(),raw);QCOMPARE(w.documentRevision(),rev);QCOMPARE(w.undoDepth(),undo);
                    QCOMPARE(readFileBytes(p.path),raw);
                    grid->selectRow(0);
                    remove->click();
                    if(grid->rowCount()!=0){steps.fail("转换未清空方式表");return;}
                    QCOMPARE(w.documentBytes(),raw);
                    d->reject();
                });
                selectT1();
                w.findChild<QAction *>("editTaskAction")->trigger();
            }
            QCOMPARE(conversionPrompts,2);
            QCOMPARE(w.documentBytes(),raw);QCOMPARE(w.documentRevision(),rev);QCOMPARE(w.undoDepth(),undo);
            QCOMPARE(readFileBytes(p.path),raw);

            int confirmPrompts=0;
            bool converted=false;
            {
                ModalSteps steps("确认转换并保存",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){
                        ++confirmPrompts;
                        const auto text=box->text();
                        if(!text.contains("保留 XM2 second") || !text.contains(QString("工期 %1 分钟").arg(minutes)) ||
                           !text.contains("E4")){
                            steps.fail(text);return;
                        }
                        box->button(QMessageBox::Yes)->click();
                        return;
                    }
                    auto *save=d->findChild<QPushButton *>("saveTask");
                    if(!save){steps.fail(d->windowTitle());return;}
                    auto *tabs=d->findChild<QTabWidget *>("taskCategories");
                    tabs->setCurrentIndex(1);
                    d->findChild<QPushButton *>("executionModes")->click();
                    auto *grid=d->findChild<QTableWidget *>("methodTable");
                    grid->selectRow(0);
                    QPushButton *remove=nullptr;
                    for(auto *b:d->findChildren<QPushButton *>())if(b->text()=="删除 / 转普通任务")remove=b;
                    if(!remove){steps.fail("缺少转换按钮");return;}
                    auto *duration=d->findChild<QDoubleSpinBox *>("durationValue");
                    remove->click();
                    if(grid->rowCount()!=0){steps.fail("方式表未清空");return;}
                    QCOMPARE(duration->value(),double(minutes));
                    converted=true;
                    save->click();
                });
                selectT1();
                w.findChild<QAction *>("editTaskAction")->trigger();
            }
            QVERIFY(converted);QCOMPARE(confirmPrompts,1);
            QCOMPARE(w.documentRevision(),rev+1);QCOMPARE(w.undoDepth(),undo+1);
            const auto saved=w.documentBytes();
            QVERIFY(saved!=raw);
            p.trigger("保存");
            QCOMPARE(readFileBytes(p.path),saved);
            ProjectDocument reopened;
            QVERIFY(reopened.open(p.path).empty());
            QCOMPARE(reopened.bytes(),saved);
            for(const auto &row:reopened.records())
                QVERIFY(row.at.section!="EXECUTION_MODES" && row.at.section!="MODE_REQUIREMENTS" && row.at.section!="MODE_SELECTION");
            const auto input=reopened.snapshot();
            const auto a=input->model.tasks.first();
            QVERIFY(a.methods.isEmpty());QCOMPARE(a.durationMinutes,minutes);QCOMPARE(a.trade,QString("A"));
            QCOMPARE(a.production.mode,pf::DurationMode::Fixed);
            QCOMPARE(a.requirements.size(),2);
            QCOMPARE(a.requirements.first().resourceId,3);
            QCOMPARE(a.requirements.last().resourceId,4);
            ok=false;
            const auto afterCli=cliTaskReport(p.path,&ok);
            QVERIFY2(ok,"转换后真实 CLI 失败");
            QCOMPARE(afterCli["forecast"].toObject().value("remaining_minutes").toInt(),minutes);
            QVERIFY(afterCli["occupancy"]==beforeCli["occupancy"]);
            p.trigger("撤销");QCOMPARE(w.documentBytes(),raw);
            p.trigger("重做");QCOMPARE(w.documentBytes(),saved);
        }
        // Manual duration edits after conversion use the ordinary form rule.
        {
            ProgressiveWindow p;
            const auto raw=fixture(4);
            QVERIFY(p.open(raw));
            auto &w=p.window;
            w.resize(1320,820);QTest::qWait(10);
            w.applyEditingDepthPreset(EditingDepth::L3);
            auto *tree=w.findChild<QTreeWidget *>("taskTree");
            tree->setCurrentItem(tree->findItems("T1",Qt::MatchExactly).first());
            const auto rev=w.documentRevision();const auto undo=w.undoDepth();
            bool sawWarning=false;
            {
                ModalSteps steps("转换后手改工期",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){
                        const auto text=box->text();
                        if(text.contains("保留 XM2 second")){
                            box->button(QMessageBox::Yes)->click();return;
                        }
                        if(text.contains("至少为 5 分钟")){
                            sawWarning=true;box->button(QMessageBox::Ok)->click();return;
                        }
                        steps.fail(text);return;
                    }
                    auto *save=d->findChild<QPushButton *>("saveTask");
                    if(!save){steps.fail(d->windowTitle());return;}
                    d->findChild<QTabWidget *>("taskCategories")->setCurrentIndex(1);
                    d->findChild<QPushButton *>("executionModes")->click();
                    auto *grid=d->findChild<QTableWidget *>("methodTable");
                    grid->selectRow(0);
                    QPushButton *remove=nullptr;
                    for(auto *b:d->findChildren<QPushButton *>())if(b->text()=="删除 / 转普通任务")remove=b;
                    if(!remove){steps.fail("缺少转换按钮");return;}
                    remove->click();
                    QCOMPARE(grid->rowCount(),0);
                    auto *duration=d->findChild<QDoubleSpinBox *>("durationValue");
                    QCOMPARE(duration->value(),4.);
                    duration->setValue(3);
                    save->click();
                    if(d->isVisible())d->reject();
                });
                w.findChild<QAction *>("editTaskAction")->trigger();
            }
            QVERIFY(sawWarning);
            QCOMPARE(w.documentBytes(),raw);QCOMPARE(w.documentRevision(),rev);QCOMPARE(w.undoDepth(),undo);
        }
        // New ordinary tasks never get the conversion exception.
        {
            ProgressiveWindow p;
            QByteArray raw=R"([FORMAT]
version=1
[PROJECT]
start=2026-12-07T08:00
[TASKS]
T1 name="base" duration=1h crew_required=false
)";
            QVERIFY(p.open(raw));
            auto &w=p.window;
            w.resize(1320,820);QTest::qWait(10);
            const auto rev=w.documentRevision();const auto undo=w.undoDepth();
            for(int value:{0,1}){
                int warnings=0;
                {
                    ModalSteps steps("新建任务下限",[&](QDialog *d){
                        if(auto *box=qobject_cast<QMessageBox *>(d)){
                            ++warnings;
                            const auto text=box->text();
                            if(!text.contains("任务") || !text.contains("至少为 5 分钟")){steps.fail(text);return;}
                            box->button(QMessageBox::Ok)->click();return;
                        }
                        auto *save=d->findChild<QPushButton *>("saveTask");
                        if(!save){steps.fail(d->windowTitle());return;}
                        d->findChild<QLineEdit *>("taskName")->setText("新任务");
                        auto *unit=d->findChild<QComboBox *>("durationUnit");
                        unit->setCurrentIndex(unit->findData(1));
                        d->findChild<QDoubleSpinBox *>("durationValue")->setValue(value);
                        save->click();
                        if(d->isVisible())d->reject();
                    });
                    p.trigger("新增同级任务");
                }
                QCOMPARE(warnings,1);
                QCOMPARE(w.documentBytes(),raw);QCOMPARE(w.documentRevision(),rev);QCOMPARE(w.undoDepth(),undo);
            }
        }
    }
    void methodQuantityImpact(){
        using namespace pf::ui;
        auto fixture=[](bool inheritedProductivity){
            QByteArray raw=R"([FORMAT]
version=1
[PROJECT]
start=2026-12-07T08:00
[RESOURCES]
C1 type=crew name="A" skills=A
E2 type=equipment name="common"
E3 type=equipment name="extra"
[TASKS]
T1 name="wall" mode=quantity quantity=80 unit=m2 productivity=10 efficiency=1 crew_required=true trade=A
[REQUIREMENTS]
T1 E2 demand=1 occupancy=productive
[EXECUTION_MODES]
XM1 task=T1 name="slow" productivity=10
XM2 task=T1 name="fast" productivity=20
[MODE_REQUIREMENTS]
XM2 E3 demand=1 occupancy=productive
)";
            if(inheritedProductivity)raw.replace("XM1 task=T1 name=\"slow\" productivity=10","XM1 task=T1 name=\"slow\"");
            return raw;
        };
        for(bool inheritedProductivity:{false,true}){
            ProgressiveWindow p;
            const auto raw=fixture(inheritedProductivity);
            QVERIFY(p.open(raw));auto &w=p.window;
            w.resize(1320,820);QTest::qWait(10);
            auto configureCustom=[&](std::function<void(QDialog *)> edit){
                QTimer::singleShot(0,[&]{
                    auto *dialog=w.findChild<QDialog *>("editingDepthCustomDialog");
                    QVERIFY(dialog);
                    edit(dialog);
                    dialog->accept();
                });
                w.findChild<QToolButton *>("editingDepthCustom")->click();
            };
            configureCustom([](QDialog *dialog){
                for(auto *box:dialog->findChildren<QCheckBox *>())
                    if(box->objectName().startsWith("module_"))box->setChecked(false);
                dialog->findChild<QCheckBox *>("module_crew")->setChecked(true);
            });
            QVERIFY(w.editingDepthIsCustom());
            QVERIFY(w.editingDepthFeatures().testFlag(Feature::Crew));
            QVERIFY(!w.editingDepthFeatures().testFlag(Feature::ExecutionModes));
            auto checkLocked=[&](const QByteArray &bytes,const QString &label,int xm1,int xm2){
                for(int method:{1,2}){
                    const auto file=p.dir.filePath(label+QString::number(method)+".pfl");
                    const auto text=bytes+QString("\n[MODE_SELECTION]\nT1 policy=locked method=XM%1\n").arg(method).toUtf8();
                    QVERIFY(ProjectDocument::writeNewFile(file,text).empty());
                    bool ok=false;const auto report=cliTaskReport(file,&ok);
                    QVERIFY2(ok,qPrintable(label));
                    QCOMPARE(report["method"].toString(),QString("XM%1").arg(method));
                    QCOMPARE(report["effective_minutes"].toInt(),method==1?xm1:xm2);
                }
            };
            checkLocked(raw,"before",480,240);
            const auto rev=w.documentRevision();const auto undo=w.undoDepth();
            auto *tree=w.findChild<QTreeWidget *>("taskTree");
            tree->setCurrentItem(tree->findItems("T1",Qt::MatchExactly).first());
            int previews=0;
            {
                ModalSteps steps("工程量影响预览",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){
                        const auto text=box->text();
                        if(++previews==1){
                            if(!text.contains("XM1") || !text.contains("XM2") || !text.contains("80 → 160") ||
                               !text.contains("480 → 960") || !text.contains("240 → 480") ||
                               !text.contains("有效工时估算") || !text.contains("不等同排程完工时间")){
                                steps.fail(text);return;
                            }
                            box->button(QMessageBox::Cancel)->click();return;
                        }
                        if(previews==2){
                            if(!text.contains("80 → 160") || !text.contains("480 → 960") || !text.contains("240 → 480")){
                                steps.fail(text);return;
                            }
                            box->button(QMessageBox::Ok)->click();return;
                        }
                        steps.fail(text);return;
                    }
                    auto *save=d->findChild<QPushButton *>("saveTask");
                    if(!save){steps.fail(d->windowTitle());return;}
                    d->findChild<QTabWidget *>("taskCategories")->setCurrentIndex(1);
                    auto *quantity=d->findChild<QLineEdit *>("taskQuantity");
                    if(!quantity || !quantity->isVisible() || !quantity->isEnabled()){steps.fail("工程量不可编辑");return;}
                    QCOMPARE(quantity->text(),QString("80"));
                    quantity->setText("160");
                    save->click();
                    QCOMPARE(previews,1);
                    QCOMPARE(w.documentBytes(),raw);QCOMPARE(w.documentRevision(),rev);QCOMPARE(w.undoDepth(),undo);
                    QCOMPARE(readFileBytes(p.path),raw);
                    if(!quantity->isVisible() || !quantity->isEnabled()){steps.fail("取消后草稿不可修改");return;}
                    quantity->setText("161");
                    quantity->setText("160");
                    save->click();
                    if(d->isVisible()){steps.fail("确认后任务窗口未关闭");return;}
                });
                w.findChild<QAction *>("editTaskAction")->trigger();
            }
            QCOMPARE(previews,2);
            QVERIFY(w.editingDepthIsCustom());
            QVERIFY(!w.editingDepthFeatures().testFlag(Feature::ExecutionModes));
            QCOMPARE(w.documentRevision(),rev+1);QCOMPARE(w.undoDepth(),undo+1);
            const auto saved=w.documentBytes();
            QVERIFY(saved!=raw);QVERIFY(saved.contains("quantity=160"));
            p.trigger("保存");QCOMPARE(readFileBytes(p.path),saved);
            ProjectDocument reopened;QVERIFY(reopened.open(p.path).empty());
            QCOMPARE(reopened.bytes(),saved);
            const auto input=reopened.snapshot();
            const auto a=input->model.tasks.first();
            QCOMPARE(a.production.mode,pf::DurationMode::QuantityDriven);
            QCOMPARE(a.production.quantity,160.0);QCOMPARE(a.production.unit,QString("m2"));
            QCOMPARE(a.production.unitsPerCrewHour,10.0);QCOMPARE(a.production.efficiency,1.0);
            QCOMPARE(a.trade,QString("A"));
            QVERIFY(a.methods.contains(1)&&a.methods.contains(2));
            QCOMPARE(a.methods[1].name,QString("slow"));QCOMPARE(a.methods[2].name,QString("fast"));
            QCOMPARE(a.methods[1].productivity.has_value(),!inheritedProductivity);
            if(a.methods[1].productivity)QCOMPARE(*a.methods[1].productivity,10.0);
            QCOMPARE(a.methods[2].productivity.value(),20.0);
            QCOMPARE(a.requirements.size(),1);QCOMPARE(a.requirements.first().resourceId,2);
            QVERIFY(a.methods[1].requirements.isEmpty());
            QCOMPARE(a.methods[2].requirements.size(),1);QCOMPARE(a.methods[2].requirements.first().resourceId,3);
            checkLocked(saved,"after",960,480);
            p.trigger("撤销");QCOMPARE(w.documentBytes(),raw);
            p.trigger("重做");QCOMPARE(w.documentBytes(),saved);
        }
        // Unit-only edit displays the semantic unit change without converting the entered quantity.
        {
            ProgressiveWindow p;
            const auto raw=fixture(false);
            QVERIFY(p.open(raw));auto &w=p.window;
            w.resize(1320,820);QTest::qWait(10);
            QTimer::singleShot(0,[&]{
                auto *dialog=w.findChild<QDialog *>("editingDepthCustomDialog");
                QVERIFY(dialog);
                for(auto *box:dialog->findChildren<QCheckBox *>())
                    if(box->objectName().startsWith("module_"))box->setChecked(false);
                dialog->findChild<QCheckBox *>("module_crew")->setChecked(true);
                dialog->accept();
            });
            w.findChild<QToolButton *>("editingDepthCustom")->click();
            const auto rev=w.documentRevision();const auto undo=w.undoDepth();
            auto *tree=w.findChild<QTreeWidget *>("taskTree");
            tree->setCurrentItem(tree->findItems("T1",Qt::MatchExactly).first());
            int previews=0;
            {
                ModalSteps steps("单位影响预览",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){
                        const auto text=box->text();
                        ++previews;
                        if(!text.contains("XM1") || !text.contains("XM2") || !text.contains("单位 m2 → m3") ||
                           text.contains("80 →") || text.contains("有效工时估算")){
                            steps.fail(text);return;
                        }
                        box->button(previews==1?QMessageBox::Cancel:QMessageBox::Ok)->click();
                        return;
                    }
                    auto *save=d->findChild<QPushButton *>("saveTask");
                    if(!save){steps.fail(d->windowTitle());return;}
                    d->findChild<QLineEdit *>("taskUnit")->setText("m3");
                    save->click();
                    if(previews==1){
                        QCOMPARE(w.documentBytes(),raw);QCOMPARE(w.documentRevision(),rev);QCOMPARE(w.undoDepth(),undo);
                        QCOMPARE(d->findChild<QLineEdit *>("taskQuantity")->text(),QString("80"));
                        save->click();
                    }
                });
                w.findChild<QAction *>("editTaskAction")->trigger();
            }
            QCOMPARE(previews,2);
            const auto saved=w.documentBytes();
            p.trigger("保存");
            ProjectDocument reopened;QVERIFY(reopened.open(p.path).empty());
            const auto a=reopened.snapshot()->model.tasks.first();
            QCOMPARE(a.production.quantity,80.0);QCOMPARE(a.production.unit,QString("m3"));
            QVERIFY(a.methods.contains(1)&&a.methods.contains(2));
            QVERIFY(w.editingDepthIsCustom());
        }
        // Renaming does not trigger the new quantity/unit impact prompt.
        {
            ProgressiveWindow p;
            const auto raw=fixture(false);
            QVERIFY(p.open(raw));auto &w=p.window;
            w.resize(1320,820);QTest::qWait(10);
            QTimer::singleShot(0,[&]{
                auto *dialog=w.findChild<QDialog *>("editingDepthCustomDialog");
                QVERIFY(dialog);
                for(auto *box:dialog->findChildren<QCheckBox *>())
                    if(box->objectName().startsWith("module_"))box->setChecked(false);
                dialog->findChild<QCheckBox *>("module_crew")->setChecked(true);
                dialog->accept();
            });
            w.findChild<QToolButton *>("editingDepthCustom")->click();
            auto *tree=w.findChild<QTreeWidget *>("taskTree");
            tree->setCurrentItem(tree->findItems("T1",Qt::MatchExactly).first());
            int dialogs=0;
            ModalSteps steps("仅改名无提示",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){++dialogs;steps.fail(box->text());return;}
                auto *save=d->findChild<QPushButton *>("saveTask");
                if(!save){steps.fail(d->windowTitle());return;}
                d->findChild<QLineEdit *>("taskName")->setText("renamed");
                save->click();
            });
            w.findChild<QAction *>("editTaskAction")->trigger();
            QCOMPARE(dialogs,0);
            const auto saved=w.documentBytes();
            QVERIFY(saved.contains("renamed"));
            const auto a=pf::text::parse(saved).input.value().model.tasks.first();
            QVERIFY(a.methods.contains(1)&&a.methods.contains(2));
            QCOMPARE(a.production.quantity,80.0);QCOMPARE(a.production.unit,QString("m2"));
        }
    }
    void stepCalendarDraft(){
        using namespace pf::ui;
        using namespace pf::ui::forms;
        for(int scenario:{0,1,2}){
            QTemporaryDir dir;
            auto path=dir.filePath("calendar.pfl");
            QByteArray raw="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-04T15:00\n"
                "[RESOURCES]\nC1 type=crew name=\"crew\" skills=杂工\n[PROCESSES]\n1 name=\"P\"\n"
                "[WORK_STEPS]\n1 process=1 name=\"old\" type=work calendar=working duration_minutes=180\n";
            if(scenario==1)raw.replace("type=work","type=wait");
            ProjectDocument doc;
            QVERIFY(ProjectDocument::writeNewFile(path,raw).empty());QVERIFY(doc.open(path).empty());
            BusinessContext context;context.features=presetFeatures(EditingDepth::L3);
            int visits=0;
            ModalSteps steps("日历",[&](QDialog *d){
                auto *type=d->findChild<QComboBox *>("type");
                if(!type){steps.fail(d->windowTitle());return;}
                if(scenario!=1)type->setCurrentIndex(type->findData("wait"));
                if(scenario==0)type->setCurrentIndex(type->findData("work"));
                d->findChild<QLineEdit *>("name")->setText("new");
                if(++visits==1)d->reject();else d->accept();
            });
            for(int i=0;i<2;++i){
                QCOMPARE(doc.bytes(),raw);
                editBusiness(nullptr,doc,"WORK_STEPS",doc.records().last(),nullptr,{},false,false,false,context);
            }
            QCOMPARE(visits,2);QVERIFY(doc.bytes().contains("new"));
            QVERIFY(doc.bytes().contains(scenario==2?"calendar=elapsed":"calendar=working"));
            QVERIFY(doc.save().empty());
            ProjectDocument reopened;QVERIFY(reopened.open(path).empty());
            QCOMPARE(reopened.bytes(),doc.bytes());
            auto errors=reopened.instantiate(1,false,"实例");
            QVERIFY2(errors.empty(),qPrintable(errors.value(0).message));
            const auto result=pf::text::solve(*reopened.snapshot());
            QVERIFY(result.isComplete());
            QCOMPARE(result.objectives.finish.date(),QDate(2026,12,scenario==2?4:7));
            QCOMPARE(result.objectives.finish.time(),QTime(scenario==2?18:9,0));
        }
    }
    void methodTransaction(){
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("methods.pfl");
        QByteArray raw=R"([FORMAT]
version=1
[PROJECT]
start=2026-12-07T08:00
[RESOURCES]
E1 type=equipment name="吊机"
E2 type=equipment name="车辆"
[TASKS]
T1 name="运输" duration=6h crew_required=false # preserve
[REQUIREMENTS]
T1 E1 demand=1 occupancy=productive
)";
        ProjectDocument doc;
        QVERIFY(ProjectDocument::writeNewFile(path,raw).isEmpty());QVERIFY(doc.open(path).isEmpty());
        TaskDialog::Options options;options.dayStart=QTime(8,0);options.document=&doc;
        options.resources=*doc.snapshot()->model.availableResources;
        TaskDialog d(options,doc.snapshot()->model.tasks.first());
        auto *grid=d.findChild<QTableWidget *>("methodTable");
        d.findChild<QPushButton *>("executionModes")->click();
        grid->item(0,1)->setText("120");
        auto button=[&](QString text)->QPushButton *{
            for(auto *b:d.findChildren<QPushButton *>())if(b->text()==text)return b;
            return nullptr;
        };
        int selected=0;
        ModalSteps move("移动设备",[&](QDialog *dialog){
            if(auto *box=qobject_cast<QMessageBox *>(dialog)){
                box->button(QMessageBox::Yes)->click();return;
            }
            auto *table=dialog->findChild<QTableWidget *>();QVERIFY(table);
            table->item(selected,0)->setCheckState(Qt::Checked);
            dialog->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok)->click();
        });
        for(selected=0;selected<2;++selected){
            grid->selectRow(selected);
            button("编辑专属设备")->click();
        }
        QVERIFY(d.resourceIds().isEmpty());
        auto commit=[&]{
            return doc.editTask(d.task(),d.resourceIds(),false,false,false,[&](const auto &rows){return d.relatedPlan(rows,"T1");});
        };
        auto errors=commit();
        QVERIFY2(errors.empty(),errors.empty()?"":qPrintable(errors.first().message));
        auto a=doc.snapshot()->model.tasks.first();
        QCOMPARE(a.methods.size(),2);QVERIFY(a.requirements.isEmpty());
        QCOMPARE(a.methods[1].requirements.first().resourceId,1);
        QCOMPARE(a.methods[2].requirements.first().resourceId,2);
        QVERIFY(doc.bytes().contains("# preserve"));
        const auto withMethods=doc.bytes();
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),raw);
        QVERIFY(doc.redo());QCOMPARE(doc.bytes(),withMethods);
        d.adoptCommit(1);grid->selectRow(1);button("删除 / 转普通任务")->click();
        errors=commit();QVERIFY2(errors.empty(),errors.empty()?"":qPrintable(errors.first().message));
        a=doc.snapshot()->model.tasks.first();
        QVERIFY(a.methods.isEmpty());QCOMPARE(a.durationMinutes,120);
        QCOMPARE(a.requirements.size(),1);QCOMPARE(a.requirements.first().resourceId,1);
        QCOMPARE(a.requirements.first().occupancy,pf::OccupancyMode::ProductiveTime);
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),withMethods);
        auto started=withMethods+"[ACTUALS]\nT1 status=in_progress start=2026-12-07T08:00 remaining_minutes=60 actual_method=XM1\n";
        QVERIFY(doc.replaceText(doc.revision(),started).isEmpty());
        QVERIFY(!doc.replaceText(doc.revision(),started.replace("120min","125min")).isEmpty());
        QVERIFY(!doc.replaceText(doc.revision(),raw).isEmpty());
    }
    void methodDepth(){
        using namespace pf::ui;
        pf::Activity task;task.id=1;task.name="运输";
        TaskDialog::Options options;options.dayStart=QTime(8,0);
        for(int depth=0;depth<6;++depth){
            options.features=presetFeatures(EditingDepth(depth));
            QCOMPARE(options.features.testFlag(Feature::ExecutionModes),depth>=3);
            TaskDialog d(options,task);
            auto *toggle=d.findChild<QPushButton *>("executionModes");
            QVERIFY(toggle);QCOMPARE(toggle->isHidden(),depth<3);
            if(depth>=3){
                toggle->click();auto *grid=d.findChild<QTableWidget *>("methodTable");
                QCOMPARE(grid->rowCount(),2);
                QCOMPARE(grid->item(0,0)->text(),QString("原方案"));
                QCOMPARE(d.relatedPlan({},"T1").size(),2);
                d.reject();QVERIFY(task.methods.isEmpty());
            }
        }
        task.methods[1].name="原方案";task.methods[2].name="车辆";
        options.features=presetFeatures(EditingDepth::L2);
        TaskDialog low(options,task);
        auto *toggle=low.findChild<QPushButton *>("executionModes");
        QVERIFY(!toggle->isHidden());QVERIFY(toggle->text().contains("只读"));
        toggle->click();QVERIFY(low.relatedPlan({},"T1").isEmpty());
        options.features=moduleFeatures({"executionModes"});
        TaskDialog custom(options,task);
        custom.findChild<QPushButton *>("executionModes")->click();
        auto *grid=custom.findChild<QTableWidget *>("methodTable");
        QVERIFY(!grid->isColumnHidden(1));QVERIFY(grid->isColumnHidden(5));
        options.features=presetFeatures(EditingDepth::L5);
        task.actualMethod=2;task.execution.status=pf::ExecutionStatus::InProgress;
        task.execution.actualStart=pf::civil(QDate(2026,12,7),QTime(8,0));
        TaskDialog active(options,task);
        auto *actual=active.findChild<QComboBox *>("actualMethod");
        QVERIFY(!actual->isEnabled());QCOMPARE(actual->currentData().toString(),QString("XM2"));
        QVERIFY(!active.findChild<QTableWidget *>("methodTable")->isEnabled());
    }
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
                if(step==0 && previews>0){d->reject();return;}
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
            QCOMPARE(mode->currentData().toString(),"fixed");
            QCOMPARE(static_cast<TaskDialog *>(form)->task().durationMinutes,estimated?2400:480);
            mode->setCurrentIndex(mode->findData("estimate"));
            QCOMPARE(rate->text(),"0");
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
    void instanceDatesRoundTrip(){
        ProgressiveWindow p;
        QByteArray input=R"([FORMAT]
version=1
[PROJECT]
start=2026-12-07T08:00
[RESOURCES]
C1 type=crew name="甲" skills=杂工
C2 type=crew name="乙" skills=杂工
R3 type=access name="通道" capacity=2
E4 type=equipment name="吊机"
[PATH_NODES]
1 name="入口" type=entrance
2 name="现场" type=workface
[PATH_SEGMENTS]
1 name="进场" from=1 to=2 resource=R3
[ROUTES]
1 name="往返"
[ROUTE_STEPS]
1 route=1 segment=1 sort_order=1 duration_minutes=10
2 route=1 segment=1 reverse=true sort_order=2 duration_minutes=10
[PROCESSES]
1 name="双入口"
[WORK_STEPS]
1 process=1 name="钢筋" duration_minutes=60
2 process=1 name="模板" duration_minutes=60
[TASKS]
T1 name="原施工" duration=8h crew_required=false
[REQUIREMENTS]
T1 E4
)";
        QVERIFY(p.open(input));
        ProjectDocument doc;
        for(int row:{-1,0,1}){
            int dialogs=0;
            ModalSteps steps("实例创建",[&](QDialog *form){
                ++dialogs;
                if(auto *choice=qobject_cast<QInputDialog *>(form)){
                    auto *list=choice->findChild<QComboBox *>();
                    QVERIFY(list);
                    list->setCurrentIndex(row==1?1:0);
                    choice->accept();
                }else if(auto *box=qobject_cast<QMessageBox *>(form)){
                    QCOMPARE(box->text(),row==1?QString("确认创建 往返？"):QString("确认创建 双入口？"));
                    box->button(row<0?QMessageBox::Cancel:QMessageBox::Ok)->click();
                }else{
                    QCOMPARE(form->windowTitle(),QString("实例参数"));
                    auto *parents=form->findChild<QComboBox *>();
                    QVERIFY(parents && parents->findData(1)<0);
                    for(auto *check:form->findChildren<QCheckBox *>())
                        if(check->text()=="指定最早开始")check->setChecked(true);
                    auto *date=form->findChild<QDateTimeEdit *>();
                    QVERIFY(date && date->isEnabled());
                    date->setDate(QDate(2026,12,row==1?10:9));
                    form->accept();
                }
            });
            p.trigger("从工序或路线生成任务");
            QCOMPARE(dialogs,3);
            p.trigger("保存");
            QVERIFY(doc.open(p.path).empty());
            if(row<0)QCOMPARE(doc.bytes(),input);
        }
        QCOMPARE(doc.snapshot()->model.tasks.size(),7);
        TestCli cli;
        QVERIFY(cli.run({"solve",p.path,"--json"}));
        QCOMPARE(cli.exitCode(),0);
        auto tasks=QJsonDocument::fromJson(cli.readAllStandardOutput()).object()["tasks"].toArray();
        QMap<QString,QString> starts;
        for(QJsonValue task:tasks)starts[task["id"].toString()]=task["forecast"]["start"].toString();
        QCOMPARE(starts["T1"],"2026-12-07T08:00");
        QCOMPARE(starts["T3"],"2026-12-09T08:00");
        QCOMPARE(starts["T4"],"2026-12-09T08:00");
        QCOMPARE(starts["T6"],"2026-12-10T08:00");
        QCOMPARE(starts["T7"],"2026-12-10T08:10");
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
            const auto action=i<versions.indexOf(doc.bytes())?"撤销":"重做";
            auto trace=[&](const char *phase){
                const auto modal=QApplication::activeModalWidget();
                qInfo()<<QDateTime::currentMSecsSinceEpoch()<<i<<action<<phase
                       <<(modal?modal->windowTitle():QString())<<p.window.solverDescription();
            };
            trace("begin");
            p.trigger(action);
            trace("save");
            p.trigger("保存");
            trace("reopen");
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
        QFile spec(":/pfl/docs/LANGUAGE_SPEC.md");
        QVERIFY(spec.open(QIODevice::ReadOnly));
        QVERIFY(spec.size()>0);
        QVERIFY(!QDir(":/pfl/examples").exists());
        QDir levels(":/pfl/levels");
        const auto files=levels.entryList({"*.pfl"});
        QVERIFY(!files.empty());
        for(const auto &name:files){
            QFile file(levels.filePath(name));
            QVERIFY(file.open(QIODevice::ReadOnly));
            QVERIFY(file.readAll().contains("[TASKS]"));
        }
    }
    void initTestCase(){
        configureApplicationAppearance(*qApp);
        QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    }
    void projectExamplesLayouts(){
        QTemporaryDir root;
        QVERIFY(root.isValid());
        QDir dir(root.path());
        for(const auto *path:{"examples","build/macos/Planforge.app/Contents/MacOS","portable/data","portable/examples"})
            QVERIFY(dir.mkpath(path));
        const auto unbundled=dir.filePath("build/macos");
        const auto bundled=dir.filePath("build/macos/Planforge.app/Contents/MacOS");
        for(const auto &exeDir:{unbundled,bundled}){
            QCOMPARE(pf::ui::projectExamplesDirectory(exeDir,{}),dir.filePath("examples"));
            QCOMPARE(pf::ui::projectExamplesDirectory(exeDir,dir.filePath("portable/data")),dir.filePath("portable/examples"));
        }
    }
    void openProjectStartsInExamples(){
        ProgressiveWindow p;
        QVERIFY(p.open());
        QString initialDirectory;
        QTimer::singleShot(0,&p.window,[&]{
            auto *picker=qobject_cast<QFileDialog *>(QApplication::activeModalWidget());
            QVERIFY(picker);
            initialDirectory=picker->directory().canonicalPath();
            picker->reject();
        });
        p.trigger("打开");
        QCOMPARE(initialDirectory,QDir(EXAMPLES_DIR).canonicalPath());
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
        w.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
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
        w.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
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
    void startupTimeout(){pf::ui::CliProcessTest::timeout();}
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
        for(auto mode:{"crash","garbage","mismatch","badVersion","wrongBuild","swapSides","replayThird","badLimits","badMetric","badStatus","snapshotEdit","stderrFlood","flood"}){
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
                for(auto *a:window->findChildren<QAction *>())if(a->text()==name){
                    a->trigger();
                    if(name=="项目日历"){
                        auto *edit=window->findChild<QPushButton *>("editProjectCalendar");
                        QVERIFY(edit && edit->isVisible());
                        edit->click();
                    }
                    return;
                }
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
            tabs->setCurrentIndex(7);
            analysisTabs->setCurrentIndex(0);
            capture(window.get(),"analysis");
            tabs->setCurrentIndex(tabs->count()-1);
            capture(window.get(),"source");
            QStringList pages{"tasks","charts","calendar","resources","catalog","space","site","analysis","source"};
            for(int i:{0,2,3,4,5,6,7,8}){
                tabs->setCurrentIndex(i);
                capture(window.get(),pages[i]);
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
            auto *occupancy=form->findChild<QComboBox *>("taskCrewOccupancy");
            QVERIFY(!occupancy->isVisible()); // fixed duration hides production-only crew parameters
            auto *mode=form->findChild<QComboBox *>("taskMode");
            mode->setCurrentIndex(mode->findData("quantity"));
            QVERIFY(occupancy->isVisible());
            mode->setCurrentIndex(mode->findData("fixed"));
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
            QCOMPARE(form->findChild<QComboBox *>("crewPolicy")->currentData().toString(),"shared");
        });
        p.trigger("保存");QVERIFY(doc.open(p.path).empty());
        const auto task=doc.snapshot()->model.tasks.first();
        QVERIFY(task.needsSharedCrew());QCOMPARE(task.production.mode,pf::DurationMode::QuantityDriven);
        p.edit([](QDialog *form){
            QCOMPARE(form->findChild<QComboBox *>("taskMode")->currentData().toString(),"quantity");
            QCOMPARE(form->findChild<QComboBox *>("crewPolicy")->currentData().toString(),"shared");
            QCOMPARE(form->findChild<QComboBox *>("crewPolicy")->count(),1);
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
            // No bound resources: the empty requirement table is hidden, while the
            // binding list remains the visible wide control on the resources page.
            tabs->setCurrentIndex(2);
            QApplication::processEvents();
            QVERIFY(!dialog->findChild<QTableWidget *>("requirementTable")->isVisible());
            {
                auto *binding=dialog->findChild<QListWidget *>("operationalResources");
                const bool wide=binding && binding->isVisible() && binding->width()>tabs->width()*0.65;
                if(!wide)dialog->reject();
                QVERIFY2(wide,"operationalResources");
            }
            for(auto [index,name]:std::initializer_list<std::pair<int,const char *>>{
                    {3,"conditionTree"},{6,"actualStatus"},{7,"scheduleResultDetails"}}){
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
            mode->setCurrentIndex(mode->findData("fixed"));
            QVERIFY(dialog->findChild<QDoubleSpinBox *>("durationValue")->isEnabled());
            type->setCurrentIndex(type->findData("inspection"));
            QCOMPARE(mode->findData("quantity"),-1);
            QCOMPARE(mode->findData("physical"),-1);
            type->setCurrentIndex(type->findData("work"));
            QVERIFY(mode->findData("quantity")>=0);
            QVERIFY(mode->findData("physical")>=0);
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
            w.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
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
        cycle("actualOccupancyTree","添加实际占用","编辑占用","删除占用",3);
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
                auto *property=form->findChild<QComboBox *>("spaceProperty");
                auto *flag=form->findChild<QComboBox *>("spaceValue");
                QVERIFY(property && flag);
                property->setCurrentIndex(property->findData("closed"));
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
                QCOMPARE(form->findChild<QComboBox *>("spaceProperty")->currentData().toString(),"accessible");
                QCOMPARE(form->findChild<QComboBox *>("spaceValue")->currentData().toString(),"true");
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
        w.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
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
        w.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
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
        w.applyEditingDepthPreset(pf::ui::EditingDepth::L5);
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
        QCOMPARE(tabs->count(),9);
        QStringList expected{"任务","进度图","日历","资源","工序库","空间与路径","现场","分析","PFL 源码"};
        for(int i=0;i<tabs->count();++i)QCOMPARE(tabs->tabText(i),expected[i]);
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
        QCOMPARE(tabs->count(),9);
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
        tabs->setCurrentIndex(3);
        QCOMPARE(categories->currentIndex(),0);
        QCOMPARE(visibleIds(),QStringList{"C1"});
        categories->setCurrentIndex(1);
        QCOMPARE(visibleIds(),QStringList{"E5"});
        // Leaving and re-entering resources keeps the last valid subpage.
        tabs->setCurrentIndex(0);
        tabs->setCurrentIndex(3);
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
        tabs->setCurrentIndex(8);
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
        QCOMPARE(tabs->count(),9);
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
    void leafWorkfaceLabels(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("workface-labels.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"04-site-constraints.pfl",path));
        PflWindow w{CLI_PATH};
        QVERIFY(w.load(path,false));
        auto *tree=w.findChild<QTreeWidget *>("taskTree");
        QVERIFY(tree);
        const QString label="预制基础吊装 · 设备基础作业面";
        QCOMPARE(tree->topLevelItem(0)->text(1),label);
        QCOMPARE(tree->topLevelItem(1)->text(1),QString("安装质量验收"));
        ProjectDocument doc;
        QVERIFY(doc.open(path).empty());
        auto input=doc.snapshot();
        QVERIFY(input);
        auto data=prepareCharts(*input,{},{});
        const auto task=data.tasks.value(1);
        QCOMPARE(task.displayName(false,data.project.resourcePool),label);
        QCOMPARE(task.displayName(true,data.project.resourcePool),QString("预制基础吊装"));
        QCOMPARE(task.name,QString("预制基础吊装"));
    }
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
        QCOMPARE(editingModules().size(),13);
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
        QVERIFY(tabs);QCOMPARE(tabs->count(),9);
        auto visiblePage=[&](int index){return tabs->isTabVisible(index);};
        // Calendar appears at L2, resources/catalog at L3, space/site at L4.
        const int expected[]{3,3,4,6,8,8};
        for(int level=0;level<=5;++level){
            w.applyEditingDepthPreset(EditingDepth(level));
            QCOMPARE(w.currentEditingDepth(),EditingDepth(level));
            int count=0;
            for(int i=0;i<8;++i)if(visiblePage(i))++count;
            QCOMPARE(count,expected[level]);
            QVERIFY(visiblePage(0) && visiblePage(1) && visiblePage(7));
            QCOMPARE(visiblePage(2),level>=2);
            QCOMPARE(visiblePage(3),level>=3);
            QCOMPARE(visiblePage(4),level>=3);
            QCOMPARE(visiblePage(5),level>=4);
            QCOMPARE(visiblePage(6),level>=4);
            QVERIFY(visiblePage(8));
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
            QCOMPARE(reopened.findChild<QTabWidget *>("contentTabs")->isTabVisible(3),false);
        }
        // Unknown stored presets fall back to L1; invalid custom module keys are ignored.
        {
            const auto key=depthPreferenceKey(path);
            QSettings().setValue(key+"editingDepth/v1/preset","L9");
            PflWindow fallback{CLI_PATH};
            QVERIFY(fallback.load(path,false));
            QCOMPARE(fallback.currentEditingDepth(),EditingDepth::L1);
        }
        {
            const auto key=depthPreferenceKey(path);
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
        // Motion within one preset must move the painted thumb without changing the preview.
        const int spacing=at(1).x()-at(0).x();
        const auto start=slider->grab().toImage();
        const auto previewCount=previews.count();
        QTest::mouseMove(slider,at(0)+QPoint(spacing/3,0));
        const auto between=slider->grab().toImage();
        QVERIFY(between!=start);
        QCOMPARE(previews.count(),previewCount);
        QCOMPARE(commits.count(),0);
        for(int level=1;level<=5;++level){
            QTest::mouseMove(slider,at(level));
            QApplication::processEvents();
            QVERIFY(tabs->isTabVisible(3)==false); // UI still L0 during preview
            QVERIFY(w.findChild<QLabel *>("editingDepthCurrent")->text().contains("L0"));
        }
        QVERIFY(previews.count()>=5);
        QCOMPARE(commits.count(),0);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L0);
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,at(5));
        QCOMPARE(commits.count(),1);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L5);
        QVERIFY(tabs->isTabVisible(3) && tabs->isTabVisible(6));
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
        // S03: clicking a tick label, an endpoint or the track midpoint goes
        // straight to the nearest level with one effective change.
        commits.clear();previews.clear();
        const auto appliesBeforeLabel=w.runtimeCounters().depthApplies;
        const QPoint labelPoint(slider->tickX(4),slider->height()-6);
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,labelPoint);
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,labelPoint);
        QCOMPARE(commits.count(),1);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L4);
        QCOMPARE(w.runtimeCounters().depthApplies,appliesBeforeLabel+1);
        // L1 -> L0 via the endpoint.
        w.applyEditingDepthPreset(EditingDepth::L1);QTest::qWait(10);
        const auto appliesBeforeEndpoint=w.runtimeCounters().depthApplies;
        commits.clear();
        const QPoint endPoint(slider->tickX(0),slider->sliderArea().center().y());
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,endPoint);
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,endPoint);
        QCOMPARE(commits.count(),1);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L0);
        QCOMPARE(w.runtimeCounters().depthApplies,appliesBeforeEndpoint+1);
        // L0 -> L4 via the track between ticks L3 and L4.
        const auto appliesBeforeTrack=w.runtimeCounters().depthApplies;
        commits.clear();
        const int trackX=slider->tickX(3)+(slider->tickX(4)-slider->tickX(3))*3/4;
        const QPoint trackPoint(trackX,slider->sliderArea().center().y());
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,trackPoint);
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,trackPoint);
        QCOMPARE(commits.count(),1);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L4);
        QCOMPARE(w.runtimeCounters().depthApplies,appliesBeforeTrack+1);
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
        QVERIFY(tabs->isTabVisible(8));
        QVERIFY(!tabs->isTabVisible(2));
        QCOMPARE(tabs->isTabVisible(3),true);  // resources (equipment)
        QCOMPARE(tabs->isTabVisible(6),true);  // site (actuals)
        QCOMPARE(tabs->isTabVisible(4),false); // no process library
        QCOMPARE(tabs->isTabVisible(5),false); // no space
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
        {
            auto path=prepare("route-calendar.pfl",{"calendar"});
            QVERIFY(!path.isEmpty());
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(30);
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            clickTab(tabs,2);
            QCOMPARE(w.currentPageId(),QString("calendar"));
            QVERIFY(!tabs->isTabVisible(3));
            w.applyEditingDepthPreset(EditingDepth::L1);
            QVERIFY(!tabs->isTabVisible(2));
            QCOMPARE(w.currentPageId(),QString("tasks"));
            w.applyEditingDepthPreset(EditingDepth::L2);
            w.findChild<QAction *>("view_calendar")->trigger();
            QCOMPARE(w.currentPageId(),QString("calendar"));
        }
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
            clickTab(tabs,3);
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
            clickTab(tabs,3);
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
            clickTab(tabs,6);
            QCOMPARE(w.currentPageId(),QString("site"));
            QCOMPARE(w.currentSubpageId(),QString("materials"));
            QCOMPARE(siteTabs->isTabVisible(0),false);
            QCOMPARE(siteTabs->isTabVisible(1),true);
            w.applyEditingDepthPreset(EditingDepth::L4);QTest::qWait(10);
            clickTab(tabs,6);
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
            QVERIFY(!tabs->isTabVisible(3));
            QCOMPARE(resourceTabs->isTabVisible(0),false);
            clickTab(tabs,6);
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
            clickTab(tabs,6);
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
            QVERIFY(!tabs->isTabVisible(5));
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
            QCOMPARE(tabs->isTabVisible(5),true);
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
            QCOMPARE(tabs->isTabVisible(5),false);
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
            // Parent menu visibility is derived from its visible children;
            // ordinary task refinement stays available at every depth.
            QCOMPARE(organize->menuAction()->isVisible(),true);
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
            // L0 hides the task-type row entirely; existing special types keep a
            // read-only summary instead of a type switcher.
            QVERIFY(!type->isVisible());
            bool typeLabelVisible=false;
            for(auto *label:d->findChildren<QLabel *>())if(label->text()=="活动类型")typeLabelVisible=label->isVisible();
            QVERIFY(!typeLabelVisible);
            QCOMPARE(mode->findData("quantity"),-1);
            QCOMPARE(mode->findData("physical"),-1);
            QVERIFY(mode->findData("estimate")>=0);
            QVERIFY(mode->findData("fixed")>=0);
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
            QVERIFY(mode->findData("quantity")>=0);
            QVERIFY(mode->findData("physical")>=0);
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
        auto solverIdle=[&]{
            const auto description=w.solverDescription();
            const auto token=description.section("state=",1);
            bool ok=false;
            const int state=token.toInt(&ok);
            if(!ok)return false;
            return !(state>=1 && state<=4); // Starting/Running/Validating/Cancelling
        };
        // Establish a valid result and let initial debounce/timers drain.
        w.findChild<QAction *>("solveSchedule")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(w.hasCurrentResult() && w.currentResultValid() &&
                                 !w.currentResultSignature().isEmpty() && solverIdle(),15000);
        QTest::qWait(450);
        QCOMPARE(w.documentBytes(),original);
        QCOMPARE(readFileBytes(path),original);
        const auto baselineSignature=w.currentResultSignature();
        QVERIFY(!baselineSignature.isEmpty());
        // Control edit: proves counters really observe transaction and solve.
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        QVERIFY(rows && rows->topLevelItemCount()>0);
        rows->setCurrentItem(rows->topLevelItem(0));
        const int finishedBeforeControl=finished.count();
        {
            ModalSteps steps("isolation control edit",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->reject();return;}
                auto *name=d->findChild<QLineEdit *>("taskName");
                if(!name)return;
                name->setText(QString::fromUtf8("东区安装（对照编辑）"));
                if(auto *save=d->findChild<QPushButton *>("saveTask"))save->click();
            });
            w.findChild<QAction *>("editTaskAction")->trigger();
        }
        QTRY_VERIFY_WITH_TIMEOUT(finished.count()>finishedBeforeControl && w.currentResultValid() && solverIdle(),15000);
        QVERIFY(w.runtimeCounters().transactions>=1);
        QVERIFY(w.documentBytes()!=original);
        // Undo the control edit: wait only for THIS re-solve (the earlier
        // control-solve completion must not satisfy the wait condition).
        const int finishedBeforeUndo=finished.count();
        const auto countersBeforeUndo=w.runtimeCounters();
        w.findChild<QAction *>("menuUndo")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(finished.count()>finishedBeforeUndo && w.documentBytes()==original &&
                                 w.currentResultValid() && !w.currentResultSignature().isEmpty() && solverIdle(),15000);
        QVERIFY(w.runtimeCounters().solveStarts>countersBeforeUndo.solveStarts);
        QCOMPARE(w.documentBytes(),original);
        QCOMPARE(readFileBytes(path),original);
        // Clean baseline after the undo re-solve finished.
        const auto baseline2Rev=w.documentRevision();
        const auto baseline2Undo=w.undoDepth();
        const bool baseline2Redo=w.canRedo();
        const auto baseline2Counters=w.runtimeCounters();
        const auto baseline2Signature=w.currentResultSignature();
        QVERIFY(!baseline2Signature.isEmpty());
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
        QTest::qWait(450); // allow any debounce/posted timer to fire
        QCoreApplication::processEvents();
        auto assertDepthSwitchInvariant=[&](const PflWindow::RuntimeCounters &before){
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
            QCOMPARE(after.solveStarts-before.solveStarts,quint64(0));
            QCOMPARE(after.solveCancels-before.solveCancels,quint64(0));
            QCOMPARE(after.solveStaleCancels-before.solveStaleCancels,quint64(0));
            QCOMPARE(after.saves-before.saves,quint64(0));
            QCOMPARE(after.transactions-before.transactions,quint64(0));
            QCOMPARE(after.undoCommands-before.undoCommands,quint64(0));
            QCOMPARE(after.redoCommands-before.redoCommands,quint64(0));
        };
        assertDepthSwitchInvariant(baseline2Counters);
        QVERIFY(w.runtimeCounters().depthApplies-baseline2Counters.depthApplies>=quint64(30));
        // Separate L5 -> L0 -> L5 round trip.
        QCOMPARE(int(w.currentEditingDepth()),5);
        w.applyEditingDepthPreset(EditingDepth::L5);
        const auto beforeRound=w.runtimeCounters();
        w.applyEditingDepthPreset(EditingDepth::L0);
        QCOMPARE(int(w.currentEditingDepth()),0);
        w.applyEditingDepthPreset(EditingDepth::L5);
        QCOMPARE(int(w.currentEditingDepth()),5);
        QTest::qWait(450);
        QCoreApplication::processEvents();
        assertDepthSwitchInvariant(beforeRound);
        QVERIFY(w.runtimeCounters().depthApplies-beforeRound.depthApplies>=quint64(2));
        QVERIFY(started.count()>0);
        QCOMPARE(failed.count(),0);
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
        // ---- 01 comparator controls: only the target name may differ ----
        {
            auto path=settings.dir.filePath("compare-controls.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"04-site-constraints.pfl",path));
            ProjectDocument before;QVERIFY(before.open(path).empty());
            auto targetRecord=[](const pf::text::Document &doc,const QString &section,const QString &id)->const pf::text::Record *{
                for(const auto &r:doc)if(r.at.section==section && r.at.entity==id)return &r;
                return nullptr;
            };
            const auto *t1=targetRecord(before.records(),"TASKS","T1");
            QVERIFY(t1);
            QVERIFY(t1->fields.contains("name") && t1->fields.contains("duration") && t1->fields.contains("trade"));
            QVERIFY(!t1->fields.contains("notes"));
            const QString oldName=t1->fields.value("name").value;
            const QString newName=QStringLiteral("预制基础吊装（字段对照）");
            QVERIFY(oldName!=newName);
            auto renamed=before.records();
            QVERIFY(targetRecord(renamed,"TASKS","T1")!=nullptr);
            for(auto &r:renamed)if(r.at.section=="TASKS" && r.at.entity=="T1")r.fields["name"].value=newName;
            const auto positive=compareRenamedRecords(before.records(),renamed,"T1",newName);
            QVERIFY2(positive.ok,qPrintable(positive.firstDiff));
            // No rename at all must fail even though every field is equal.
            const auto untouched=compareRenamedRecords(before.records(),before.records(),"T1",newName);
            QVERIFY2(!untouched.ok,"完全未改名的文档不应通过改名比较");
            auto expectRejected=[&](const QString &label,const std::function<void(pf::text::Document &)> &mutate,
                                   const QString &expectedFragment){
                auto copy=renamed;
                mutate(copy);
                const auto result=compareRenamedRecords(before.records(),copy,"T1",newName);
                QVERIFY2(!result.ok,qPrintable(label+" 未被拒绝"));
                QVERIFY2(result.firstDiff.contains(expectedFragment),
                         qPrintable(label+" 首差异未指向 "+expectedFragment+"："+result.firstDiff));
            };
            // Target task duration and trade tampering.
            expectRejected("目标工期",[](pf::text::Document &doc){
                for(auto &r:doc)if(r.at.section=="TASKS" && r.at.entity=="T1")
                    r.fields["duration"].value=r.fields["duration"].value=="3h"?"2h":"3h";
            },"duration");
            expectRejected("目标工种",[](pf::text::Document &doc){
                for(auto &r:doc)if(r.at.section=="TASKS" && r.at.entity=="T1")
                    r.fields["trade"].value=r.fields["trade"].value=="焊工"?"起重":"焊工";
            },"trade");
            // Added and removed valid fields on the target record.
            expectRejected("目标新增字段",[](pf::text::Document &doc){
                for(auto &r:doc)if(r.at.section=="TASKS" && r.at.entity=="T1"){
                    pf::text::Field added;added.value=QStringLiteral("对照新增字段");added.quoted=true;
                    r.fields.insert("notes",added);
                }
            },"notes");
            expectRejected("目标删除字段",[](pf::text::Document &doc){
                for(auto &r:doc)if(r.at.section=="TASKS" && r.at.entity=="T1")r.fields.remove("trade");
            },"trade");
            // Another task's name must not change.
            expectRejected("其他任务名称",[](pf::text::Document &doc){
                for(auto &r:doc)if(r.at.section=="TASKS" && r.at.entity=="T2")
                    r.fields["name"].value=QStringLiteral("安装质量验收（篡改）");
            },"name");
            // Related record tampering must not change either.
            expectRejected("关联记录",[](pf::text::Document &doc){
                for(auto &r:doc)if(r.at.section=="REQUIREMENTS" && r.fields.contains("occupancy")){
                    r.fields["occupancy"].value=r.fields["occupancy"].value=="productive"?"full":"productive";
                    break;
                }
            },"occupancy");
            // Record order/identity is part of the comparison.
            expectRejected("记录顺序",[](pf::text::Document &doc){
                if(doc.size()>2)std::swap(doc[0],doc[1]);
            },"记录身份");
            // Wrong expected name is rejected even if only the name changed.
            const auto wrongName=compareRenamedRecords(before.records(),renamed,"T1",QStringLiteral("另一个名称"));
            QVERIFY(!wrongName.ok);
            QVERIFY(wrongName.firstDiff.contains("期望"));
        }
        // ---- D08: 04-site-constraints.pfl, L4 -> L1 rename and save/reopen ----
        auto verifySiteRename=[&](const QString &fileName,bool viaL4){
            auto path=settings.dir.filePath(fileName);
            QFile::remove(path);
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"04-site-constraints.pfl",path));
            auto originalCopy=settings.dir.filePath(fileName+".original.pfl");
            QFile::remove(originalCopy);
            QVERIFY(QFile::copy(path,originalCopy));
            ProjectDocument before;QVERIFY(before.open(path).empty());
            bool hasReq=false,hasCond=false,hasEffect=false,hasDelivery=false,hasDemand=false,hasDep=false;
            bool hasT1Name=false,hasT1Duration=false,hasT1Trade=false;
            for(const auto &r:before.records()){
                if(r.at.section=="REQUIREMENTS")hasReq=true;
                if(r.at.section=="SPACE_CONDITIONS")hasCond=true;
                if(r.at.section=="SPACE_EFFECTS")hasEffect=true;
                if(r.at.section=="DELIVERIES")hasDelivery=true;
                if(r.at.section=="MATERIAL_DEMANDS")hasDemand=true;
                if(r.at.section=="DEPENDENCIES")hasDep=true;
                if(r.at.section=="TASKS" && r.at.entity=="T1"){
                    hasT1Name=r.fields.contains("name");
                    hasT1Duration=r.fields.contains("duration");
                    hasT1Trade=r.fields.contains("trade");
                }
            }
            QVERIFY(hasReq && hasCond && hasEffect && hasDelivery && hasDemand && hasDep);
            QVERIFY(hasT1Name && hasT1Duration && hasT1Trade);
            const QString newName=QStringLiteral("预制基础吊装（低档改名）");
            {
                PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
                w.resize(1320,820);w.show();QTest::qWait(20);
                if(viaL4){
                    w.applyEditingDepthPreset(EditingDepth::L4);
                    w.applyEditingDepthPreset(EditingDepth::L1);
                }else w.applyEditingDepthPreset(EditingDepth::L0);
                renameTask(w,0,newName);
                QCOMPARE(w.documentDirty(),false);
            }
            ProjectDocument after;QVERIFY(after.open(path).empty());
            QCOMPARE(after.bytes(),readFileBytes(path));
            const auto compared=compareRenamedDocuments(before,after,"T1",newName);
            QVERIFY2(compared.ok,qPrintable(compared.firstDiff));
            bool named=false,keptDuration=false,keptTrade=false;
            for(const auto &r:after.records())if(r.at.section=="TASKS" && r.at.entity=="T1"){
                named=r.fields.value("name").value==newName;
                keptDuration=r.fields.value("duration").value==QStringLiteral("4h");
                keptTrade=r.fields.value("trade").value==QStringLiteral("起重");
            }
            QVERIFY(named && keptDuration && keptTrade);
            // Real CLI D08: validate structure/unique IDs, then compare dates,
            // pending, assignments, occupancy and reservations.
            QString beforeReason,afterReason;
            const auto beforeCli=runCliSolveNormalized(originalCopy,{"T1","T2","EV3","EV4"},&beforeReason);
            QVERIFY2(!beforeCli.isEmpty(),qPrintable(beforeReason));
            const auto afterCli=runCliSolveNormalized(path,{"T1","T2","EV3","EV4"},&afterReason);
            QVERIFY2(!afterCli.isEmpty(),qPrintable(afterReason));
            QVERIFY2(afterCli==beforeCli,
                     qPrintable(QString("CLI 结果变化：前=%1 后=%2")
                         .arg(QString::fromUtf8(QJsonDocument(beforeCli).toJson(QJsonDocument::Compact)),
                              QString::fromUtf8(QJsonDocument(afterCli).toJson(QJsonDocument::Compact)))));
        };
        verifySiteRename("preserve-site-l4-l1.pfl",true);
        verifySiteRename("preserve-site-l0.pfl",false);
        // ---- D09: coverage fixture with actuals/progress/consumption/baseline L5 -> L0 ----
        {
            auto path=settings.dir.filePath("preserve-actuals.pfl");
            QByteArray bytes=readFileBytes(QString(EXAMPLES_DIR)+"coverage.pfl");
            QVERIFY(bytes.contains("[ACTUALS]") && bytes.contains("[ACTUAL_WORK]") &&
                    bytes.contains("[ACTUAL_OCCUPANCY]") && bytes.contains("[PREVIOUS_PLAN]"));
            bytes+="\n[ACTUAL_CONSUMPTION]\nT1 M1 quantity=1 unit=t time=2026-10-01T08:00\n";
            QVERIFY(ProjectDocument::writeNewFile(path,bytes).empty());
            ProjectDocument before;QVERIFY(before.open(path).empty());
            bool hasActual=false,hasWork=false,hasOccupancy=false,hasConsumption=false,hasBaseline=false;
            for(const auto &r:before.records()){
                if(r.at.section=="ACTUALS" && r.at.entity=="T1")hasActual=true;
                if(r.at.section=="ACTUAL_WORK" && r.at.entity=="T1")hasWork=true;
                if(r.at.section=="ACTUAL_OCCUPANCY" && r.at.entity=="T1")hasOccupancy=true;
                if(r.at.section=="ACTUAL_CONSUMPTION" && r.at.entity=="T1")hasConsumption=true;
                if(r.at.section=="PREVIOUS_PLAN" && r.at.entity=="T1")hasBaseline=true;
            }
            QVERIFY(hasActual && hasWork && hasOccupancy && hasConsumption && hasBaseline);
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
            const auto execBefore=t1->execution;
            const auto previousBefore=t1->previousDates;
            const QString newName=QStringLiteral("东区安装（低档改名）");
            {
                PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
                w.resize(1320,820);w.show();QTest::qWait(20);
                w.applyEditingDepthPreset(EditingDepth::L5);
                w.applyEditingDepthPreset(EditingDepth::L0);
                renameTask(w,0,newName);
                QCOMPARE(w.documentDirty(),false);
            }
            ProjectDocument after;QVERIFY(after.open(path).empty());
            QCOMPARE(after.bytes(),readFileBytes(path));
            const auto compared=compareRenamedDocuments(before,after,"T1",newName);
            QVERIFY2(compared.ok,qPrintable(compared.firstDiff));
            const auto inputAfter=after.snapshot();QVERIFY(inputAfter.has_value());
            for(const auto &a:inputAfter->model.tasks)if(a.id==1){
                QCOMPARE(a.name,newName);
                QVERIFY(a.execution==execBefore);
                QVERIFY(a.previousDates.has_value());
                QCOMPARE(a.previousDates->start,previousBefore->start);
                QCOMPARE(a.previousDates->finish,previousBefore->finish);
                QCOMPARE(a.execution.actualStart,t1->execution.actualStart);
            }
        }
        // ---- Low-depth protection: actual-progress task cannot convert/delete ----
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
    void editingDepthNavigationRollback(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        // Fixture with equipment, crew, workface and material records.
        auto site=settings.dir.filePath("nav-site.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"04-site-constraints.pfl",site));
        const QByteArray siteBytes=readFileBytes(site);
        ProjectDocument siteDoc;QVERIFY(siteDoc.open(site).empty());
        QStringList e2Key,c1Key,s3Key;
        for(const auto &r:siteDoc.records())if(r.at.section=="RESOURCES"){
            if(r.at.entity=="E2")e2Key=PflWindow::navigationKey(r);
            if(r.at.entity=="C1")c1Key=PflWindow::navigationKey(r);
            if(r.at.entity=="S3")s3Key=PflWindow::navigationKey(r);
        }
        QVERIFY(!e2Key.isEmpty() && !c1Key.isEmpty() && !s3Key.isEmpty());
        // ---- R01: missing material at L1 and missing process at L0 ----
        {
            auto path=settings.dir.filePath("nav-r01.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-03.pfl",path));
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *tree=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(tabs && tree && tree->topLevelItemCount()>0);
            tree->setCurrentItem(tree->topLevelItem(0));
            w.applyEditingDepthPreset(EditingDepth::L1);QTest::qWait(10);
            const auto rev=w.documentRevision();
            PflWindow::NavigationTarget missingMaterial;missingMaterial.kind="material";missingMaterial.id="M999";
            QString reason;
            QVERIFY(!w.navigateTo(missingMaterial,&reason));
            QVERIFY(reason.contains("材料") && reason.contains("M999"));
            QCOMPARE(w.currentPageId(),QString("tasks"));
            QCOMPARE(w.currentSubpageId(),QString("tree"));
            QVERIFY(!w.editingDepthTemporaryActive());
            QCOMPARE(tabs->isTabVisible(3),false);
            QVERIFY(tree->currentItem() && tree->currentItem()->text(0)=="T1");
            w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
            const auto prefWrites=w.runtimeCounters().depthPreferenceWrites;
            PflWindow::NavigationTarget missingProcess;missingProcess.kind="process";missingProcess.id="P999";
            reason.clear();
            QVERIFY(!w.navigateTo(missingProcess,&reason));
            QVERIFY(reason.contains("工序") && reason.contains("P999"));
            QCOMPARE(w.currentPageId(),QString("tasks"));
            QVERIFY(!w.editingDepthTemporaryActive());
            QCOMPARE(w.documentRevision(),rev);
            QCOMPARE(w.runtimeCounters().depthPreferenceWrites,prefWrites);
        }
        // ---- R02: nested failure inside an existing temporary view keeps E1, filter and return target ----
        {
            auto path=settings.dir.filePath("nav-r02.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-03.pfl",path));
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            w.applyEditingDepthPreset(EditingDepth::L1);QTest::qWait(10);
            PflWindow::NavigationTarget e1;e1.kind="resource";e1.id="E1";
            QVERIFY2(w.navigateTo(e1),qPrintable(w.findChild<QLabel *>("editingDepthStatus")->text()));
            QVERIFY(w.editingDepthTemporaryActive());
            QCOMPARE(w.currentPageId(),QString("resources"));
            QCOMPARE(w.currentSubpageId(),QString("equipment"));
            auto *rv=w.findChild<QTreeWidget *>("resourceTree");
            QVERIFY(rv && rv->currentItem() && rv->currentItem()->text(0)=="E1");
            auto *search=w.findChild<QLineEdit *>("resourceSearch");
            auto *category=w.findChild<QComboBox *>("resourceCategory");
            QVERIFY(search && category);
            search->setText("E1");QTest::qWait(10);
            const int categoryBefore=category->currentIndex();
            const auto prefWrites=w.runtimeCounters().depthPreferenceWrites;
            const auto rev=w.documentRevision();
            const auto barText=w.findChild<QLabel *>("temporaryViewLabel")->text();
            // Invalid material and illegal subpage while in the E1 temporary view.
            PflWindow::NavigationTarget badMaterial;badMaterial.kind="material";badMaterial.id="M404";
            PflWindow::NavigationTarget badSub;badSub.kind="task";badSub.id="T1";badSub.subpage="bogusSubpage";
            QString reason;
            QVERIFY(!w.navigateTo(badMaterial,&reason));QVERIFY(!reason.isEmpty());
            QVERIFY(!w.navigateTo(badSub,&reason));QVERIFY(reason.contains("不支持的定位子页"));
            QVERIFY(w.editingDepthTemporaryActive());
            QCOMPARE(w.currentPageId(),QString("resources"));
            QCOMPARE(w.currentSubpageId(),QString("equipment"));
            QVERIFY(rv->currentItem() && rv->currentItem()->text(0)=="E1");
            QCOMPARE(search->text(),QString("E1"));
            QCOMPARE(category->currentIndex(),categoryBefore);
            QCOMPARE(w.findChild<QLabel *>("temporaryViewLabel")->text(),barText);
            QVERIFY(barText.contains("tasks/tree") || barText.contains("tasks"));
            QCOMPARE(w.documentRevision(),rev);
            QCOMPARE(w.runtimeCounters().depthPreferenceWrites,prefWrites);
        }
        // ---- R03: expansion succeeds but list cannot match the record -> rollback UI, zero transactions ----
        {
            auto path=settings.dir.filePath("nav-r03.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"04-site-constraints.pfl",path));
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            w.applyEditingDepthPreset(EditingDepth::L1);QTest::qWait(10);
            auto *tree=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(tree && tree->topLevelItemCount()>0);
            tree->setCurrentItem(tree->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive).first());
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *materialsView=w.findChild<QTreeWidget *>("resourceMaterialsView");
            QVERIFY(tabs && materialsView);
            int index=-1;
            for(int i=0;i<materialsView->topLevelItemCount();++i)
                if(materialsView->topLevelItem(i)->text(0)=="M1")index=i;
            QVERIFY(index>=0);
            delete materialsView->takeTopLevelItem(index);
            const QByteArray bytes=w.documentBytes();
            const auto rev=w.documentRevision();
            const auto undo=w.undoDepth();
            const auto prefWrites=w.runtimeCounters().depthPreferenceWrites;
            const auto before=w.runtimeCounters();
            PflWindow::NavigationTarget material;material.kind="material";material.id="M1";
            QString reason;
            QVERIFY(!w.navigateTo(material,&reason));
            QVERIFY(reason.contains("M1"));
            QCOMPARE(w.currentPageId(),QString("tasks"));
            QCOMPARE(w.currentSubpageId(),QString("tree"));
            QVERIFY(!w.editingDepthTemporaryActive());
            QCOMPARE(tabs->isTabVisible(3),false);
            QVERIFY(!w.findChild<QWidget *>("temporaryViewBar")->isVisible());
            QVERIFY(tree->currentItem() && tree->currentItem()->text(0)=="T1");
            QCOMPARE(w.documentBytes(),bytes);
            QCOMPARE(w.documentRevision(),rev);
            QCOMPARE(w.undoDepth(),undo);
            QCOMPARE(w.runtimeCounters().transactions,before.transactions);
            QCOMPARE(w.runtimeCounters().depthPreferenceWrites,prefWrites);
        }
        // ---- R04: RESOURCES records dispatch by real resource type ----
        {
            auto path=settings.dir.filePath("nav-r04.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"04-site-constraints.pfl",path));
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            w.applyEditingDepthPreset(EditingDepth::L1);QTest::qWait(10);
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *resourceTabs=w.findChild<QTabBar *>("resourceTabs");
            auto *rv=w.findChild<QTreeWidget *>("resourceTree");
            auto *spaceView=w.findChild<QTreeWidget *>("spaceResourceView");
            QVERIFY(tabs && resourceTabs && rv && spaceView);
            // Record-form target for equipment.
            {
                PflWindow::NavigationTarget target;target.kind="record";target.section="RESOURCES";
                target.id="E2";target.recordKey=e2Key;
                QString reason;QVERIFY2(w.navigateTo(target,&reason),qPrintable(reason));
                QCOMPARE(w.currentPageId(),QString("resources"));
                QCOMPARE(w.currentSubpageId(),QString("equipment"));
                QVERIFY(rv->currentItem() && rv->currentItem()->text(0)=="E2");
                QVERIFY(rv->isVisible());
                QVERIFY(w.editingDepthTemporaryActive());
                QVERIFY(!spaceView->isVisible());
                w.findChild<QToolButton *>("temporaryViewReturn")->click();QTest::qWait(15);
                QCOMPARE(w.currentPageId(),QString("tasks"));
                QVERIFY(!w.editingDepthTemporaryActive());
            }
            // Record-form target for crew.
            {
                PflWindow::NavigationTarget target;target.kind="record";target.section="RESOURCES";
                target.id="C1";target.recordKey=c1Key;
                QString reason;QVERIFY2(w.navigateTo(target,&reason),qPrintable(reason));
                QCOMPARE(w.currentPageId(),QString("resources"));
                QCOMPARE(w.currentSubpageId(),QString("crew"));
                QVERIFY(rv->currentItem() && rv->currentItem()->text(0)=="C1");
                QVERIFY(w.editingDepthTemporaryActive());
                QVERIFY(!spaceView->isVisible());
                w.findChild<QToolButton *>("temporaryViewReturn")->click();QTest::qWait(15);
            }
            // Record-form target for workface.
            {
                PflWindow::NavigationTarget target;target.kind="record";target.section="RESOURCES";
                target.id="S3";target.recordKey=s3Key;
                QString reason;QVERIFY2(w.navigateTo(target,&reason),qPrintable(reason));
                QCOMPARE(w.currentPageId(),QString("space"));
                QCOMPARE(w.currentSubpageId(),QString("workfaces"));
                QVERIFY(spaceView->currentItem() && spaceView->currentItem()->text(0)=="S3");
                QVERIFY(spaceView->isVisible());
                QVERIFY(w.editingDepthTemporaryActive());
                w.findChild<QToolButton *>("temporaryViewReturn")->click();QTest::qWait(15);
                QCOMPARE(w.currentPageId(),QString("tasks"));
                QVERIFY(!w.editingDepthTemporaryActive());
            }
            // A RESOURCES record for equipment must not be stolen by the space branch.
            {
                PflWindow::NavigationTarget equipmentOnly;equipmentOnly.kind="record";
                equipmentOnly.section="RESOURCES";equipmentOnly.id="E2";
                QString reason;QVERIFY2(w.navigateTo(equipmentOnly,&reason),qPrintable(reason));
                QCOMPARE(w.currentPageId(),QString("resources"));
                QCOMPARE(w.currentSubpageId(),QString("equipment"));
            }
        }
        // ---- R05: custom only-material mode locates material with no crew page ----
        {
            auto path=settings.dir.filePath("nav-r05.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"04-site-constraints.pfl",path));
            QSettings s;const auto key=depthPreferenceKey(path);
            s.setValue(key+"editingDepth/v1/preset","custom");
            s.setValue(key+"editingDepth/v1/lastPreset","L1");
            s.setValue(key+"editingDepth/v1/customFeatures",QStringList{"materialSupply"});
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            QVERIFY(w.editingDepthIsCustom());
            QVERIFY(w.editingDepthFeatures().testFlag(Feature::MaterialSupply));
            QVERIFY(!w.editingDepthFeatures().testFlag(Feature::Crew));
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *resourceTabs=w.findChild<QTabBar *>("resourceTabs");
            auto *materialsView=w.findChild<QTreeWidget *>("resourceMaterialsView");
            QVERIFY(tabs && resourceTabs && materialsView);
            QCOMPARE(tabs->isTabVisible(3),false);
            const auto prefWrites=w.runtimeCounters().depthPreferenceWrites;
            const auto rev=w.documentRevision();
            PflWindow::NavigationTarget material;material.kind="material";material.id="M1";
            QString reason;QVERIFY2(w.navigateTo(material,&reason),qPrintable(reason));
            QCOMPARE(w.currentPageId(),QString("resources"));
            QCOMPARE(w.currentSubpageId(),QString("materials"));
            QVERIFY(w.editingDepthTemporaryActive());
            QVERIFY(tabs->isTabVisible(3));
            QCOMPARE(resourceTabs->isTabVisible(0),false);
            QCOMPARE(resourceTabs->isTabVisible(1),false);
            QCOMPARE(resourceTabs->isTabVisible(2),false);
            QCOMPARE(resourceTabs->isTabVisible(3),false);
            QCOMPARE(resourceTabs->isTabVisible(4),true);
            QVERIFY(materialsView->currentItem() && materialsView->currentItem()->text(0)=="M1");
            QVERIFY(materialsView->isVisible());
            QCOMPARE(w.runtimeCounters().depthPreferenceWrites,prefWrites);
            QCOMPARE(w.documentRevision(),rev);
            w.findChild<QToolButton *>("temporaryViewReturn")->click();QTest::qWait(20);
            QCOMPARE(w.currentPageId(),QString("tasks"));
            QVERIFY(!w.editingDepthTemporaryActive());
            QVERIFY(w.editingDepthIsCustom());
            QCOMPARE(tabs->isTabVisible(3),false);
            QCOMPARE(w.runtimeCounters().depthPreferenceWrites,prefWrites);
            QCOMPARE(w.documentRevision(),rev);
        }
        // ---- R06: read-only, archive and stale records never jump or write preferences ----
        {
            auto path=settings.dir.filePath("nav-r06.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"04-site-constraints.pfl",path));
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
            auto *tree=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(tree && tree->topLevelItemCount()>0);
            tree->setCurrentItem(tree->topLevelItem(0));
            const auto prefWrites=w.runtimeCounters().depthPreferenceWrites;
            const auto rev=w.documentRevision();
            const auto bytes=w.documentBytes();
            for(const char *tag:{"history","archive"}){
                PflWindow::NavigationTarget ro;ro.kind="resource";ro.id="E2";ro.sourceTag=tag;
                QString reason;QVERIFY(!w.navigateTo(ro,&reason));
                QVERIFY(reason.contains("只读"));
                PflWindow::NavigationTarget ro2;ro2.kind="record";ro2.section="RESOURCES";ro2.id="C1";ro2.readOnly=true;
                reason.clear();QVERIFY(!w.navigateTo(ro2,&reason));
                QVERIFY(reason.contains("只读"));
            }
            PflWindow::NavigationTarget stale;stale.kind="material";stale.section="MATERIALS";
            stale.id="M1";stale.line=99999;
            QString reason;QVERIFY(!w.navigateTo(stale,&reason));
            QVERIFY(reason.contains("M1") || reason.contains("不存在"));
            PflWindow::NavigationTarget deletedSpace;deletedSpace.kind="space";deletedSpace.id="S999";
            deletedSpace.section="RESOURCES";
            reason.clear();QVERIFY(!w.navigateTo(deletedSpace,&reason));
            QVERIFY(reason.contains("S999"));
            QCOMPARE(w.currentPageId(),QString("tasks"));
            QCOMPARE(w.currentSubpageId(),QString("tree"));
            QVERIFY(!w.editingDepthTemporaryActive());
            QVERIFY(tree->currentItem() && tree->currentItem()->text(0)=="T1");
            QCOMPARE(w.documentRevision(),rev);
            QCOMPARE(w.documentBytes(),bytes);
            QCOMPARE(w.runtimeCounters().depthPreferenceWrites,prefWrites);
        }
        // ---- Return after the original object was deleted: prompt + safe page, no neighbor selection ----
        {
            auto path=settings.dir.filePath("nav-return-deleted.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"04-site-constraints.pfl",path));
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            w.applyEditingDepthPreset(EditingDepth::L1);QTest::qWait(10);
            auto *tree=w.findChild<QTreeWidget *>("taskTree");
            auto *t1=tree->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive).first();
            QVERIFY(t1);
            tree->setCurrentItem(t1);
            PflWindow::NavigationTarget e2;e2.kind="resource";e2.id="E2";
            QString reason;QVERIFY2(w.navigateTo(e2,&reason),qPrintable(reason));
            QVERIFY(w.editingDepthTemporaryActive());
            // Remove T1 through the PFL source editor; apply it as a real document transaction.
            w.findChild<QAction *>("view_source")->trigger();QTest::qWait(20);
            QCOMPARE(w.currentPageId(),QString("source"));
            auto *editor=w.findChild<QPlainTextEdit *>("pflSource");
            QVERIFY(editor);
            int deletedLines=0;
            for(int guard=0;guard<24;++guard){
                QTextBlock found;
                for(QTextBlock b=editor->document()->firstBlock();b.isValid();b=b.next()){
                    if(b.text().startsWith("T1 ")){found=b;break;}
                }
                if(!found.isValid())break;
                QTextCursor c(found);
                c.movePosition(QTextCursor::StartOfBlock);
                if(found.next().isValid())c.movePosition(QTextCursor::NextBlock,QTextCursor::KeepAnchor);
                else c.movePosition(QTextCursor::EndOfBlock,QTextCursor::KeepAnchor);
                c.removeSelectedText();
                ++deletedLines;
                QCoreApplication::processEvents();
            }
            QVERIFY2(deletedLines>=5,qPrintable(QString::number(deletedLines)));
            QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton *>("sourceApply")->isEnabled(),4000);
            w.findChild<QPushButton *>("sourceApply")->click();QTest::qWait(60);
            QVERIFY(!QTest::currentTestFailed());
            QVERIFY(tree->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive).isEmpty());
            // Returning must not silently select T2 (a neighbor row).
            w.findChild<QToolButton *>("temporaryViewReturn")->click();QTest::qWait(20);
            QVERIFY(!w.editingDepthTemporaryActive());
            QCOMPARE(w.currentPageId(),QString("tasks"));
            QVERIFY2(tree->currentItem()==nullptr,qPrintable(tree->currentItem()?tree->currentItem()->text(0):QString()));
            QVERIFY2(w.statusBar()->currentMessage().contains("原对象已删除"),qPrintable(w.statusBar()->currentMessage()));
        }
    }
    void editingDepthActionGatingCustom(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        const QByteArray site=readFileBytes(QString(EXAMPLES_DIR)+"04-site-constraints.pfl");
        const QByteArray gateBytes=site+QByteArray("\n[PROCESSES]\n1 name=\"吊装工序\" trade=起重\n"
                                                   "[ROUTES]\n1 name=\"汽车吊进场\"\n");
        auto prepare=[&](const QString &fileName,const QStringList &modules){
            auto path=settings.dir.filePath(fileName);
            QFile::remove(path);
            if(!ProjectDocument::writeNewFile(path,gateBytes).empty())return QString();
            QSettings s;const auto key=depthPreferenceKey(path);
            s.setValue(key+"editingDepth/v1/preset","custom");
            s.setValue(key+"editingDepth/v1/lastPreset","L1");
            s.setValue(key+"editingDepth/v1/customFeatures",modules);
            return path;
        };
        auto actionOf=[&](PflWindow &w,const QString &name)->QAction *{
            return w.findChild<QAction *>(name);
        };
        auto rowActionOf=[&](PflWindow &w,const QString &text)->QAction *{
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            if(!rows)return nullptr;
            for(auto *a:rows->actions())if(a->text()==text)return a;
            return nullptr;
        };
        struct Expect {
            QString name;QStringList modules;
            bool viewResources,viewCatalog,viewSpace,share,split,generate;
            bool contextResources,contextSpace,contextMaterial,contextActual,contextDeps;
        };
        const QList<Expect> cases{
            {"gate-equipment.pfl",{"equipment"},true,false,false,true,false,false,true,false,false,false,false},
            {"gate-crew.pfl",{"crew"},true,false,false,false,false,false,true,false,false,false,false},
            {"gate-workface.pfl",{"workfaceCapacity"},false,false,false,true,true,false,true,true,false,false,false},
            {"gate-process.pfl",{"processLibrary"},false,true,false,false,false,true,false,false,false,false,false},
            {"gate-route.pfl",{"transportPath"},false,false,true,false,false,true,false,true,false,false,false},
            {"gate-none.pfl",{},false,false,false,false,false,false,false,false,false,false,false}
        };
        for(const auto &c:cases){
            auto path=prepare(c.name,c.modules);
            QVERIFY(!path.isEmpty());
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            QVERIFY(w.editingDepthIsCustom());
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *taskBar=w.findChild<QToolBar *>("taskBar");
            QVERIFY(rows && tabs && taskBar && rows->topLevelItemCount()>0);
            rows->setCurrentItem(rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0).first());
            QTest::qWait(10);
            auto *viewResources=actionOf(w,"view_resources");
            auto *viewCatalog=actionOf(w,"view_catalog");
            auto *viewSpace=actionOf(w,"view_space");
            auto *organize=w.findChild<QMenu *>("organizeMenu");
            auto *refine=actionOf(w,"refineTask");
            auto *share=actionOf(w,"shareEquipment");
            auto *split=actionOf(w,"splitFaces");
            auto *flow=actionOf(w,"flowFaces");
            auto *generate=actionOf(w,"generateFromTemplate");
            auto *serial=actionOf(w,"serialTasks");
            auto *workface=actionOf(w,"manageWorkfaceCapacity");
            QVERIFY(viewResources && viewCatalog && viewSpace && organize && refine && share && split &&
                    flow && generate && serial && workface);
            QCOMPARE(viewResources->isVisible(),c.viewResources);
            QCOMPARE(viewCatalog->isVisible(),c.viewCatalog);
            QCOMPARE(viewSpace->isVisible(),c.viewSpace);
            QCOMPARE(refine->isVisible(),true);
            QCOMPARE(refine->isEnabled(),true); // leaf task refinement has no module prerequisite
            QCOMPARE(organize->menuAction()->isVisible(),true);
            QCOMPARE(share->isVisible(),c.share);
            QCOMPARE(share->isEnabled(),c.share);
            QCOMPARE(split->isVisible(),c.split);
            QCOMPARE(flow->isVisible(),c.split);
            QCOMPARE(flow->isEnabled(),false); // leaf task has no children to flow
            QCOMPARE(generate->isVisible(),c.generate);
            QCOMPARE(generate->isEnabled(),c.generate);
            QCOMPARE(serial->isVisible(),false);
            QCOMPARE(workface->isVisible(),c.split);
            QCOMPARE(rowActionOf(w,"班组与资源")->isVisible(),c.contextResources);
            QCOMPARE(rowActionOf(w,"作业面与空间")->isVisible(),c.contextSpace);
            QCOMPARE(rowActionOf(w,"编辑材料需求")->isVisible(),c.contextMaterial);
            QCOMPARE(rowActionOf(w,"施工实绩")->isVisible(),c.contextActual);
            QCOMPARE(rowActionOf(w,"前后置关系")->isVisible(),c.contextDeps);
            // Toolbar mirrors the action state (menu/toolbar/context share one gate).
            auto *organizeButton=qobject_cast<QToolButton *>(taskBar->widgetForAction(organize->menuAction()));
            if(organizeButton)QVERIFY(organizeButton->isVisible());
            auto *workfaceButton=qobject_cast<QToolButton *>(taskBar->widgetForAction(workface));
            if(workfaceButton)QCOMPARE(workfaceButton->isVisible(),c.split);
            // Context menu only exposes visible+enabled actions.
            {
                const auto point=rows->visualItemRect(rows->currentItem()).center();
                QStringList menuTexts;
                QTimer::singleShot(0,[&]{
                    if(auto *menu=qobject_cast<QMenu *>(QApplication::activePopupWidget())){
                        for(auto *a:menu->actions())if(!a->isSeparator())menuTexts<<a->text();
                        menu->close();
                    }
                });
                QContextMenuEvent event(QContextMenuEvent::Mouse,point,rows->viewport()->mapToGlobal(point));
                QApplication::sendEvent(rows->viewport(),&event);
                QVERIFY2(menuTexts.contains("细化普通任务"),qPrintable(menuTexts.join("|")));
                QCOMPARE(menuTexts.contains("班组与资源"),c.contextResources);
                QCOMPARE(menuTexts.contains("作业面与空间"),c.contextSpace);
                QCOMPARE(menuTexts.contains("编辑材料需求"),c.contextMaterial);
                QCOMPARE(menuTexts.contains("施工实绩"),c.contextActual);
                QCOMPARE(menuTexts.contains("前后置关系"),c.contextDeps);
                QCOMPARE(menuTexts.contains("共用设备或作业面"),c.share);
                QCOMPARE(menuTexts.contains("从工序或路线生成任务"),c.generate);
            }
            // Hidden actions cannot write even when triggered programmatically.
            const auto rev=w.documentRevision();const auto bytes=w.documentBytes();
            const auto pref=w.runtimeCounters().depthPreferenceWrites;
            const auto before=w.runtimeCounters();
            for(auto *a:{share,split,flow,generate,serial,workface,
                         rowActionOf(w,"班组与资源"),rowActionOf(w,"作业面与空间"),
                         rowActionOf(w,"编辑材料需求"),rowActionOf(w,"施工实绩"),
                         rowActionOf(w,"前后置关系")})
                if(a && !a->isEnabled())a->trigger();
            QTest::qWait(20);
            QCOMPARE(w.documentRevision(),rev);
            QCOMPARE(w.documentBytes(),bytes);
            QCOMPARE(w.runtimeCounters().transactions,before.transactions);
            QCOMPARE(w.runtimeCounters().depthPreferenceWrites,pref);
            QVERIFY(!QApplication::activeModalWidget());
        }
        // ---- No selected task, summary task, source (read-only) view, and depth roundtrip ----
        {
            auto path=settings.dir.filePath("gate-state.pfl");
            QFile::remove(path);
            const QByteArray stateBytes=readFileBytes(QString(EXAMPLES_DIR)+"progressive-05-refined.pfl")+
                QByteArray("\n[RESOURCES]\nE2 type=equipment name=\"汽车吊\" capacity=1\n"
                           "S3 type=workface name=\"基础作业面\"\n");
            QVERIFY(ProjectDocument::writeNewFile(path,stateBytes).empty());
            {
                QSettings s;const auto key=depthPreferenceKey(path);
                s.setValue(key+"editingDepth/v1/preset","custom");
                s.setValue(key+"editingDepth/v1/lastPreset","L1");
                s.setValue(key+"editingDepth/v1/customFeatures",QStringList{"equipment","workfaceCapacity"});
            }
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            auto *tree=rows;
            auto *refine=actionOf(w,"refineTask");
            auto *share=actionOf(w,"shareEquipment");
            auto *split=actionOf(w,"splitFaces");
            QVERIFY(rows && refine && share && split);
            // No selected task.
            rows->setCurrentItem(nullptr);QTest::qWait(10);
            QCOMPARE(refine->isEnabled(),false);
            QCOMPARE(share->isEnabled(),false);
            QCOMPARE(split->isEnabled(),false);
            const auto rev=w.documentRevision();const auto bytes=w.documentBytes();
            refine->trigger();share->trigger();split->trigger();QTest::qWait(10);
            QCOMPARE(w.documentRevision(),rev);QCOMPARE(w.documentBytes(),bytes);
            // Summary task: refine is disabled, split/flow availability follows real prerequisites.
            auto *summary=tree->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0).first();
            tree->setCurrentItem(summary);QTest::qWait(10);
            QCOMPARE(refine->isEnabled(),false);
            QCOMPARE(share->isEnabled(),false);
            auto *leaf=tree->findItems("T3",Qt::MatchExactly|Qt::MatchRecursive,0).first();
            QVERIFY(leaf!=nullptr);
            tree->setCurrentItem(leaf);QTest::qWait(10);
            QCOMPARE(refine->isEnabled(),true);
            QCOMPARE(share->isEnabled(),true);
            // Source page behaves as a read-only context for task actions.
            w.findChild<QAction *>("view_source")->trigger();QTest::qWait(15);
            QCOMPARE(w.currentPageId(),QString("source"));
            QCOMPARE(refine->isEnabled(),false);
            QCOMPARE(share->isEnabled(),false);
            QCOMPARE(split->isEnabled(),false);
            w.findChild<QAction *>("view_tasks")->trigger();QTest::qWait(15);
            QCOMPARE(w.currentPageId(),QString("tasks"));
            tree->setCurrentItem(leaf);QTest::qWait(10);
            QCOMPARE(refine->isEnabled(),true);
            // Refresh through depth roundtrip and a custom confirmation restores the same gates.
            w.applyEditingDepthPreset(EditingDepth::L1);QTest::qWait(10);
            QCOMPARE(actionOf(w,"shareEquipment")->isVisible(),false); // L1 has no equipment/workface
            QCOMPARE(actionOf(w,"serialTasks")->isVisible(),true);
            w.applyEditingDepthPreset(EditingDepth::L5);QTest::qWait(10);
            QCOMPARE(actionOf(w,"shareEquipment")->isVisible(),true);
            QCOMPARE(actionOf(w,"serialTasks")->isEnabled(),true);
            // Re-confirm the same custom combination via the dialog.
            QTimer::singleShot(0,[&]{
                auto *dialog=w.findChild<QDialog *>("editingDepthCustomDialog");
                QVERIFY(dialog);
                for(auto *box:dialog->findChildren<QCheckBox *>()){
                    if(!box->objectName().startsWith("module_"))continue;
                    box->setChecked(box->objectName()=="module_equipment" || box->objectName()=="module_spaceState");
                }
                dialog->accept();
            });
            w.findChild<QToolButton *>("editingDepthCustom")->click();
            QVERIFY(w.editingDepthIsCustom());
            tree->setCurrentItem(leaf);QTest::qWait(10);
            QCOMPARE(actionOf(w,"shareEquipment")->isVisible(),true);
            QCOMPARE(actionOf(w,"serialTasks")->isVisible(),false);
        }
        // ---- Mixed dialogs only show options allowed by the custom depth ----
        {
            // Equipment only: share dialog lists equipment but no workface or new-workface option.
            auto path=prepare("gate-dialog-equipment.pfl",{"equipment"});
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            rows->setCurrentItem(rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0).first());QTest::qWait(10);
            bool inspected=false;
            ModalSteps steps("share equipment options",[&](QDialog *d){
                auto *combo=d->findChild<QComboBox *>("bindingResource");
                if(!combo)return;
                QStringList items;for(int i=0;i<combo->count();++i)items<<combo->itemText(i)+"|"+combo->itemData(i).toString();
                const QString joined=items.join(";");
                inspected=joined.contains("E2") && joined.contains("新建设备") &&
                          !joined.contains("S3") && !joined.contains("workface");
                d->reject();
            });
            actionOf(w,"shareEquipment")->trigger();
            QVERIFY(inspected);
        }
        {
            // Workface only: share dialog lists workface S3 but not equipment E2 / new equipment.
            auto path=prepare("gate-dialog-workface.pfl",{"workfaceCapacity"});
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            rows->setCurrentItem(rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0).first());QTest::qWait(10);
            bool inspected=false;
            ModalSteps steps("share workface options",[&](QDialog *d){
                auto *combo=d->findChild<QComboBox *>("bindingResource");
                if(!combo)return;
                QStringList items;for(int i=0;i<combo->count();++i)items<<combo->itemText(i)+"|"+combo->itemData(i).toString();
                const QString joined=items.join(";");
                inspected=joined.contains("S3") && !joined.contains("E2") && !joined.contains("新建设备");
                d->reject();
            });
            actionOf(w,"shareEquipment")->trigger();
            QVERIFY(inspected);
        }
        for(const auto &pair:QList<QPair<QString,QStringList>>{
                {"gate-dialog-process.pfl",{"processLibrary"}},
                {"gate-dialog-route.pfl",{"transportPath"}}}){
            auto path=prepare(pair.first,pair.second);
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            rows->setCurrentItem(rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0).first());QTest::qWait(10);
            QStringList choices;bool inspected=false;
            ModalSteps steps("generate source options",[&](QDialog *d){
                auto *combo=d->findChild<QComboBox *>();
                if(!combo)return;
                for(int i=0;i<combo->count();++i)choices<<combo->itemText(i);
                inspected=true;
                d->reject();
            });
            actionOf(w,"generateFromTemplate")->trigger();
            const bool wantProcess=pair.second.contains("processLibrary");
            QVERIFY(inspected);
            if(wantProcess){
                QVERIFY2(choices.join("|").contains("作业 1 吊装工序"),qPrintable(choices.join("|")));
                QVERIFY2(!choices.join("|").contains("路线"),qPrintable(choices.join("|")));
            }else{
                QVERIFY2(choices.join("|").contains("路线 1 汽车吊进场"),qPrintable(choices.join("|")));
                QVERIFY2(!choices.join("|").contains("作业 "),qPrintable(choices.join("|")));
            }
        }
        {
            // Refinement table only offers resource columns whose module is open.
            auto path=prepare("gate-dialog-refine.pfl",{"equipment"});
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            rows->setCurrentItem(rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0).first());QTest::qWait(10);
            bool inspected=false;
            ModalSteps steps("refine columns",[&](QDialog *d){
                auto *table=d->findChild<QTableWidget *>("refinementTable");
                if(!table)return;
                QStringList headers;for(int i=0;i<table->columnCount();++i)headers<<table->horizontalHeaderItem(i)->text();
                const QString joined=headers.join("|");
                inspected=joined.contains("E2") && !joined.contains("S3");
                d->reject();
            });
            actionOf(w,"refineTask")->trigger();
            QVERIFY(inspected);
        }
    }
    void editingDepthMoreSettings(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto makeFixture=[&](const QString &fileName,const QStringList &modules)->QString{
            auto path=settings.dir.filePath(fileName);
            QFile::remove(path);
            if(!QFile::copy(QString(EXAMPLES_DIR)+"progressive-05.pfl",path))return {};
            if(!modules.isEmpty()){
                QSettings s;const auto key=depthPreferenceKey(path);
                s.setValue(key+"editingDepth/v1/preset","custom");
                s.setValue(key+"editingDepth/v1/lastPreset","L1");
                s.setValue(key+"editingDepth/v1/customFeatures",modules);
            }
            return path;
        };
        auto openMore=[&](PflWindow &w){w.findChild<QAction *>("editingDepthMore")->trigger();};
        // ---- L0: open, cancel, temporary open, return, explicit switch ----
        {
            auto path=makeFixture("more-l0.pfl",{});QVERIFY(!path.isEmpty());
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(rows && rows->topLevelItemCount()>0);
            rows->setCurrentItem(rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0).first());QTest::qWait(10);
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *slider=w.findChild<EditingDepthSlider *>("editingDepthSlider");
            QVERIFY(tabs && slider);
            int groups=0;bool hasPurpose=false,hasSwitch=false,hasEmpty=true;
            ModalSteps inspect("more L0",[&](QDialog *d){
                groups=d->findChildren<QGroupBox *>().size();
                auto *purpose=d->findChild<QLabel *>("morePurpose_equipment");
                hasPurpose=purpose && purpose->text().contains("用途") && purpose->text().contains("共用设备与容量");
                auto *sw=d->findChild<QPushButton *>("moreSwitch_equipment");
                hasSwitch=sw && sw->text().contains("切换至 L3");
                hasEmpty=d->findChild<QLabel *>("moreEmpty")!=nullptr;
                d->reject();
            });
            openMore(w);
            QVERIFY(groups>=10 && hasPurpose && hasSwitch && !hasEmpty);
            const auto writesAfterCancel=w.runtimeCounters().depthPreferenceWrites;
            const auto appliesAfterCancel=w.runtimeCounters().depthApplies;
            QCOMPARE(int(w.currentEditingDepth()),0);
            QVERIFY(!w.editingDepthTemporaryActive());
            QVERIFY(!w.editingDepthIsCustom());
            QCOMPARE(tabs->isTabVisible(3),false);
            // Temporary open equipment: lands resources/equipment with no long-term change.
            const auto rev=w.documentRevision();const auto bytes=w.documentBytes();
            ModalSteps temp("more temp open",[&](QDialog *d){
                auto *box=d->findChild<QPushButton *>("moreTemp_equipment");
                QVERIFY(box);
                box->click();
            });
            openMore(w);
            QCOMPARE(w.currentPageId(),QString("resources"));
            QCOMPARE(w.currentSubpageId(),QString("equipment"));
            QVERIFY(w.editingDepthTemporaryActive());
            QVERIFY(w.editingDepthFeatures().testFlag(Feature::Equipment));
            QVERIFY(!w.editingDepthAppliedFeatures().testFlag(Feature::Equipment));
            QVERIFY(w.findChild<QLabel *>("temporaryViewLabel")->text().contains("临时展开"));
            QCOMPARE(int(w.currentEditingDepth()),0);
            QCOMPARE(slider->appliedValue(),0);
            QVERIFY(w.findChild<QAction *>("editingDepthAction_L0")->isChecked());
            QVERIFY(!w.editingDepthIsCustom());
            QCOMPARE(w.runtimeCounters().depthPreferenceWrites,writesAfterCancel);
            QCOMPARE(w.documentRevision(),rev);QCOMPARE(w.documentBytes(),bytes);
            w.findChild<QToolButton *>("temporaryViewReturn")->click();QTest::qWait(15);
            QCOMPARE(w.currentPageId(),QString("tasks"));
            QVERIFY(!w.editingDepthTemporaryActive());
            QCOMPARE(tabs->isTabVisible(3),false);
            const auto appliesAfterTemp=w.runtimeCounters().depthApplies;
            // Explicit switch commits exactly once.
            ModalSteps sw("more switch",[&](QDialog *d){
                auto *box=d->findChild<QPushButton *>("moreSwitch_equipment");
                QVERIFY(box);
                box->click();
            });
            openMore(w);
            QCOMPARE(int(w.currentEditingDepth()),3);
            QVERIFY(!w.editingDepthIsCustom());
            QCOMPARE(w.runtimeCounters().depthApplies,appliesAfterTemp+1);
            QVERIFY(w.runtimeCounters().depthPreferenceWrites>=writesAfterCancel+1);
            QCOMPARE(slider->appliedValue(),3);
            QVERIFY(w.findChild<QAction *>("editingDepthAction_L3")->isChecked());
            QCOMPARE(tabs->isTabVisible(3),true);
            QVERIFY(!w.editingDepthTemporaryActive());
        }
        // ---- Custom mode: partial/complete items, cancel, temp open, switch, restart restores combo ----
        {
            auto path=makeFixture("more-custom.pfl",{"equipment","actualProgress"});QVERIFY(!path.isEmpty());
            {
                PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
                w.resize(1320,820);w.show();QTest::qWait(20);
                QVERIFY(w.editingDepthIsCustom());
                auto *rows=w.findChild<QTreeWidget *>("taskTree");
                auto *tabs=w.findChild<QTabWidget *>("contentTabs");
                auto *slider=w.findChild<EditingDepthSlider *>("editingDepthSlider");
                QVERIFY(rows && tabs && slider);
                rows->setCurrentItem(rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0).first());QTest::qWait(10);
                const auto writesBefore=w.runtimeCounters().depthPreferenceWrites;
                const auto appliesBefore=w.runtimeCounters().depthApplies;
                bool openChecked=false,missingGroup=false;
                ModalSteps inspect("more custom",[&](QDialog *d){
                    // Fully open modules are omitted; missing modules keep their entries.
                    openChecked=d->findChild<QGroupBox *>("moreGroup_equipment")==nullptr &&
                                d->findChild<QGroupBox *>("moreGroup_actualProgress")==nullptr;
                    missingGroup=d->findChild<QGroupBox *>("moreGroup_crew")!=nullptr &&
                                 d->findChild<QLabel *>("morePurpose_crew")!=nullptr;
                    d->reject();
                });
                openMore(w);
                QVERIFY(openChecked && missingGroup);
                QCOMPARE(w.runtimeCounters().depthPreferenceWrites,writesBefore);
                QCOMPARE(w.runtimeCounters().depthApplies,appliesBefore);
                // Temporary open crew from custom mode.
                const auto rev=w.documentRevision();
                ModalSteps temp("more custom temp",[&](QDialog *d){
                    auto *box=d->findChild<QPushButton *>("moreTemp_crew");
                    QVERIFY(box);
                    box->click();
                });
                openMore(w);
                QCOMPARE(w.currentPageId(),QString("resources"));
                QCOMPARE(w.currentSubpageId(),QString("crew"));
                QVERIFY(w.editingDepthTemporaryActive());
                QVERIFY(w.editingDepthIsCustom());
                QVERIFY(w.editingDepthFeatures().testFlag(Feature::Crew));
                QVERIFY(!w.editingDepthAppliedFeatures().testFlag(Feature::Crew));
                QCOMPARE(w.runtimeCounters().depthPreferenceWrites,writesBefore);
                QCOMPARE(w.documentRevision(),rev);
                w.findChild<QToolButton *>("temporaryViewReturn")->click();QTest::qWait(15);
                QCOMPARE(w.currentPageId(),QString("tasks"));
                QVERIFY(w.editingDepthIsCustom());
                QVERIFY(!w.editingDepthTemporaryActive());
                const auto appliesAfterTempCustom=w.runtimeCounters().depthApplies;
                // Explicit switch to L3 once; previous custom combination remains stored.
                ModalSteps sw("more custom switch",[&](QDialog *d){
                    auto *box=d->findChild<QPushButton *>("moreSwitch_crew");
                    QVERIFY(box);
                    box->click();
                });
                openMore(w);
                QCOMPARE(int(w.currentEditingDepth()),3);
                QVERIFY(!w.editingDepthIsCustom());
                QCOMPARE(w.runtimeCounters().depthApplies,appliesAfterTempCustom+1);
                QVERIFY(w.runtimeCounters().depthPreferenceWrites>=writesBefore+1);
                QCOMPARE(slider->appliedValue(),3);
                QVERIFY(w.findChild<QAction *>("editingDepthAction_L3")->isChecked());
                QVERIFY(!w.findChild<QAction *>("editingDepthActionCustom")->isChecked());
                // The previously confirmed custom combination is still restored.
                bool comboRestored=false;
                ModalSteps customInspect("custom combo preserved",[&](QDialog *d){
                    auto *eq=d->findChild<QCheckBox *>("module_equipment");
                    auto *act=d->findChild<QCheckBox *>("module_actualProgress");
                    auto *crew=d->findChild<QCheckBox *>("module_crew");
                    comboRestored=eq && act && crew && eq->isChecked() && act->isChecked() && !crew->isChecked();
                    d->reject();
                });
                w.findChild<QToolButton *>("editingDepthCustom")->click();
                QVERIFY(comboRestored);
                QCOMPARE(w.runtimeCounters().depthPreferenceWrites,writesBefore+1);
                w.close();
            }
            // Restart: explicit preset survives; custom combination still restorable.
            {
                PflWindow reopened{CLI_PATH};QVERIFY(reopened.load(path,false));
                reopened.resize(1320,820);reopened.show();QTest::qWait(20);
                QCOMPARE(int(reopened.currentEditingDepth()),3);
                QVERIFY(!reopened.editingDepthIsCustom());
                QCOMPARE(reopened.findChild<EditingDepthSlider *>("editingDepthSlider")->appliedValue(),3);
                bool comboRestored=false;
                ModalSteps customInspect("custom combo after restart",[&](QDialog *d){
                    auto *eq=d->findChild<QCheckBox *>("module_equipment");
                    auto *act=d->findChild<QCheckBox *>("module_actualProgress");
                    comboRestored=eq && act && eq->isChecked() && act->isChecked() &&
                                  !d->findChild<QCheckBox *>("module_crew")->isChecked();
                    d->reject();
                });
                reopened.findChild<QToolButton *>("editingDepthCustom")->click();
                QVERIFY(comboRestored);
            }
        }
        // ---- No target task prompt; entering the management page is enough; all-open empty state ----
        {
            auto path=makeFixture("more-state.pfl",{"equipment"});QVERIFY(!path.isEmpty());
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            auto *slider=w.findChild<EditingDepthSlider *>("editingDepthSlider");
            QVERIFY(rows && slider);
            rows->setCurrentItem(nullptr);QTest::qWait(10);
            const auto writesBefore=w.runtimeCounters().depthPreferenceWrites;
            QString prompt;
            ModalSteps promptStep("more no task",[&](QDialog *d){
                auto *box=d->findChild<QPushButton *>("moreTemp_actualProgress");
                QVERIFY(box);
                box->click();
                auto *status=d->findChild<QLabel *>("moreSettingsStatus");
                QVERIFY(status && status->isVisible());
                prompt=status->text();
                d->reject();
            });
            openMore(w);
            QVERIFY2(prompt.contains("选择") && prompt.contains("管理页"),qPrintable(prompt));
            QVERIFY(!w.editingDepthTemporaryActive());
            QCOMPARE(w.currentPageId(),QString("tasks"));
            QCOMPARE(w.runtimeCounters().depthPreferenceWrites,writesBefore);
            // Already in the module's management workspace: temporary open proceeds.
            w.findChild<QAction *>("view_resources")->trigger();QTest::qWait(10);
            // At custom equipment only, resources/equipment is visible; use more settings for crew
            // but resources page is the parent workspace of the crew landing page.
            ModalSteps tempPage("more parent page",[&](QDialog *d){
                auto *box=d->findChild<QPushButton *>("moreTemp_crew");
                QVERIFY(box);
                box->click();
            });
            openMore(w);
            QCOMPARE(w.currentPageId(),QString("resources"));
            QCOMPARE(w.currentSubpageId(),QString("crew"));
            QVERIFY(w.editingDepthTemporaryActive());
            w.findChild<QToolButton *>("temporaryViewReturn")->click();QTest::qWait(15);
            // All modules open: short empty state.
            w.applyEditingDepthPreset(EditingDepth::L5);QTest::qWait(10);
            bool emptyShown=false,noGroups=false;
            ModalSteps emptyStep("more empty",[&](QDialog *d){
                auto *empty=d->findChild<QLabel *>("moreEmpty");
                emptyShown=empty && empty->isVisible() && empty->text().contains("没有缺失模块");
                noGroups=d->findChildren<QGroupBox *>().isEmpty();
                d->reject();
            });
            openMore(w);
            QVERIFY(emptyShown && noGroups);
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
            QVERIFY2(status->text().contains("已绑定") && status->text().contains("设备"),qPrintable(status->text()));
            QSignalSpy finished(&w,&PflWindow::scheduleFinished);
            w.findChild<QAction *>("solveSchedule")->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(finished.count()>=1,15000);
            QVERIFY2(status->text().contains("本次无待排或冲突"),qPrintable(status->text()));
            QVERIFY2(w.projectUsageSummaryText().contains("限制：设备 E1 汽车吊"),qPrintable(w.projectUsageSummaryText()));
            QVERIFY(w.projectUsageSummaryText().contains("容量"));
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
            QVERIFY(!w.projectUsageSummaryText().contains("本次无待排或冲突"));
            QVERIFY(!w.projectUsageSummaryText().contains("容量限制"));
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
            QVERIFY(!tabs->isTabVisible(3));
            const auto writes=w.runtimeCounters().depthPreferenceWrites;
            const auto rev=w.documentRevision();
            PflWindow::NavigationTarget target;target.kind="resource";target.id="E1";
            QVERIFY(w.navigateTo(target));
            QCOMPARE(w.currentPageId(),QString("resources"));
            QCOMPARE(w.currentSubpageId(),QString("equipment"));
            QVERIFY(tabs->isTabVisible(3));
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
            QVERIFY(!tabs->isTabVisible(3));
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
    void editingDepthUsageSemantics(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("usage-crane.pfl");
        const QByteArray fixture=QByteArray(
            "[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00\nobjective=earliest\n"
            "[TASKS]\nT1 name=\"吊装甲\" duration=4h crew_required=false\n"
            "T2 name=\"吊装乙\" duration=4h crew_required=false\n"
            "[RESOURCES]\nE1 type=equipment name=\"汽车吊\" capacity=1\n");
        QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
        PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(20);
        w.applyEditingDepthPreset(EditingDepth::L5);QTest::qWait(10);
        QSignalSpy finished(&w,&PflWindow::scheduleFinished);
        // 1. Defined but unbound: distinct from bound objects, no fabricated limit.
        QString summary=w.projectUsageSummaryText();
        QVERIFY2(summary.contains("已定义未绑定：设备 E1 汽车吊"),qPrintable(summary));
        QVERIFY(!summary.contains("已绑定"));
        QVERIFY(!summary.contains("本次无待排或冲突"));
        QVERIFY(!summary.contains("本次限制"));
        QVERIFY(!summary.contains("容量限制"));
        QCOMPARE(w.runtimeCounters().solveStarts,quint64(0));
        // 2. Bind without invoking the solver: insert requirements in the source editor.
        w.findChild<QAction *>("view_source")->trigger();QTest::qWait(20);
        QCOMPARE(w.currentPageId(),QString("source"));
        auto *editor=w.findChild<QPlainTextEdit *>("pflSource");
        QVERIFY(editor);
        QTextCursor cursor=editor->textCursor();
        cursor.movePosition(QTextCursor::End);
        cursor.insertText("\n[REQUIREMENTS]\nT1 E1 occupancy=productive\nT2 E1 occupancy=productive\n");
        editor->setTextCursor(cursor);
        QTRY_VERIFY_WITH_TIMEOUT(w.findChild<QPushButton *>("sourceApply")->isEnabled(),4000);
        w.findChild<QPushButton *>("sourceApply")->click();QTest::qWait(60);
        QVERIFY(!QTest::currentTestFailed());
        QCOMPARE(w.runtimeCounters().solveStarts,quint64(0)); // summary never invokes the solver
        summary=w.projectUsageSummaryText();
        QVERIFY2(summary.contains("已绑定：设备 E1 汽车吊"),qPrintable(summary));
        QVERIFY2(!summary.contains("已定义未绑定"),qPrintable(summary));
        QVERIFY(!summary.contains("容量限制"));
        const auto boundBytes=w.documentBytes();
        // 3. Solve the serial single-crane scenario: no pending, but T2 binds on capacity.
        w.findChild<QAction *>("solveSchedule")->trigger();
        QTRY_VERIFY_WITH_TIMEOUT(w.currentResultValid() && finished.count()>=1,15000);
        summary=w.projectUsageSummaryText();
        QVERIFY2(summary.contains("本次无待排或冲突"),qPrintable(summary));
        QVERIFY2(summary.contains("限制：设备 E1 汽车吊") && summary.contains("容量"),qPrintable(summary));
        QVERIFY2(summary.contains("任务 T2"),qPrintable(summary));
        QVERIFY(!summary.contains("待排 1"));
        const auto validSignature=w.currentResultSignature();
        QVERIFY(validSignature.value("dates").toObject().value("2").toString().contains("17:00") ||
                validSignature.value("dates").toObject().value("2").toString().contains("13:00"));
        // 4. Edit invalidates the result: old evidence is no longer current.
        w.findChild<QAction *>("view_tasks")->trigger();QTest::qWait(15);
        QCOMPARE(w.currentPageId(),QString("tasks"));
        auto *tree=w.findChild<QTreeWidget *>("taskTree");
        QVERIFY(tree);
        const auto t2Items=tree->findItems("T2",Qt::MatchExactly|Qt::MatchRecursive,0);
        QVERIFY(!t2Items.isEmpty());
        tree->setCurrentItem(t2Items.first());
        {
            ModalSteps steps("invalidate result",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->reject();return;}
                auto *name=d->findChild<QLineEdit *>("taskName");
                if(!name)return;
                name->setText(QStringLiteral("吊装乙（修改）"));
                if(auto *save=d->findChild<QPushButton *>("saveTask"))save->click();
            });
            w.findChild<QAction *>("editTaskAction")->trigger();
        }
        QTest::qWait(50);
        QVERIFY2(!w.currentResultValid(),qPrintable(w.projectUsageSummaryText()));
        summary=w.projectUsageSummaryText();
        QVERIFY2(summary.contains("结果已过期"),qPrintable(summary));
        QVERIFY(!summary.contains("容量限制"));
        QVERIFY(!summary.contains("本次无待排或冲突"));
        QVERIFY(!summary.contains("待排 1"));
        // 5. Undo restores the document, never revives the old result as current evidence.
        w.findChild<QAction *>("menuUndo")->trigger();QTest::qWait(80);
        QCOMPARE(w.documentBytes(),boundBytes);
        summary=w.projectUsageSummaryText();
        QVERIFY2(summary.contains("已绑定：设备 E1 汽车吊"),qPrintable(summary));
        QVERIFY(!summary.contains("容量限制"));
        QVERIFY(!summary.contains("本次无待排或冲突"));
        // 6. Reload the same path: bound facts survive, no stale current result or fake limit.
        const auto bytesBeforeReload=w.documentBytes();
        w.findChild<QAction *>("saveProject")->trigger();QTest::qWait(30);
        QCOMPARE(readFileBytes(path),bytesBeforeReload);
        w.close();
        {
            PflWindow reopened{CLI_PATH};QVERIFY(reopened.load(path,false));
            reopened.resize(1320,820);reopened.show();QTest::qWait(20);
            QCOMPARE(reopened.documentBytes(),bytesBeforeReload);
            const auto reloaded=reopened.projectUsageSummaryText();
            QVERIFY2(reloaded.contains("已绑定：设备 E1 汽车吊"),qPrintable(reloaded));
            QVERIFY(!reloaded.contains("容量限制"));
            QVERIFY(!reloaded.contains("本次无待排或冲突"));
            QVERIFY(!reopened.hasCurrentResult());
            QSignalSpy done(&reopened,&PflWindow::scheduleFinished);
            reopened.findChild<QAction *>("solveSchedule")->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(reopened.currentResultValid() && done.count()>=1,15000);
            const auto fresh=reopened.projectUsageSummaryText();
            QVERIFY2(fresh.contains("本次无待排或冲突") && fresh.contains("限制：设备 E1 汽车吊"),
                     qPrintable(fresh));
        }
    }

    void editingDepthSliderPreviewDiff(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("preview-diff.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-05.pfl",path));
        const QByteArray bytes=readFileBytes(path);
        PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(30);
        auto *slider=w.findChild<EditingDepthSlider *>("editingDepthSlider");
        auto *current=w.findChild<QLabel *>("editingDepthCurrent");
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        QVERIFY(slider && current && tabs);
        auto at=[&](int level){return QPoint(slider->tickX(level),slider->sliderArea().center().y());};
        QSignalSpy commits(slider,&EditingDepthSlider::commitRequested);
        QSignalSpy solves(&w,&PflWindow::scheduleStarted);
        // ---- L1 -> L4: 时间、资源、现场 three groups of additions during drag ----
        w.applyEditingDepthPreset(EditingDepth::L1);QTest::qWait(10);
        const auto beforeApplies=w.runtimeCounters().depthApplies;
        const auto beforeWrites=w.runtimeCounters().depthPreferenceWrites;
        auto visiblePages=[&]{
            QSet<QString> pages;
            for(int i=0;i<tabs->count();++i)
                if(tabs->isTabVisible(i))pages.insert(tabs->tabText(i));
            return pages;
        };
        const QSet<QString> l1Pages{"任务","进度图","分析","PFL 源码"};
        const auto l4Pages=l1Pages | QSet<QString>{"日历","资源","工序库","空间与路径","现场"};
        QCOMPARE(visiblePages(),l1Pages);
        commits.clear();solves.clear();
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,at(1));
        QTest::mouseMove(slider,at(2));QCoreApplication::processEvents();
        QTest::mouseMove(slider,at(4));QCoreApplication::processEvents();
        QVERIFY(current->text().startsWith("L1"));
        QVERIFY(slider->accessibleDescription().contains("新增"));
        // Preview never applies, persists or solves.
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L1);
        QCOMPARE(visiblePages(),l1Pages);
        QCOMPARE(commits.count(),0);
        QCOMPARE(w.runtimeCounters().depthApplies,beforeApplies);
        QCOMPARE(w.runtimeCounters().depthPreferenceWrites,beforeWrites);
        QCOMPARE(solves.count(),0);
        QCOMPARE(w.documentBytes(),bytes);
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,at(4));
        QCOMPARE(commits.count(),1);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L4);
        QCOMPARE(w.runtimeCounters().depthApplies,beforeApplies+1);
        QCOMPARE(w.runtimeCounters().depthPreferenceWrites,beforeWrites+1);
        QCOMPARE(visiblePages(),l4Pages);
        QCOMPARE(solves.count(),0);
        // ---- L5 -> L1: explains that 实绩 etc. will collapse; conditions stay active ----
        w.applyEditingDepthPreset(EditingDepth::L5);QTest::qWait(10);
        const auto appliesL5=w.runtimeCounters().depthApplies;
        const auto writesL5=w.runtimeCounters().depthPreferenceWrites;
        commits.clear();
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,at(5));
        QTest::mouseMove(slider,at(1));QCoreApplication::processEvents();
        QVERIFY(current->text().startsWith("L5"));
        QVERIFY(slider->accessibleDescription().contains("收起"));
        QTest::keyClick(slider,Qt::Key_Escape);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L5);
        QCOMPARE(commits.count(),0);
        QCOMPARE(w.runtimeCounters().depthApplies,appliesL5);
        QCOMPARE(w.runtimeCounters().depthPreferenceWrites,writesL5);
        // ---- drag back to the original preset: no effective change and no extra commit/applies ----
        commits.clear();
        QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,at(5));
        QTest::mouseMove(slider,at(2));QCoreApplication::processEvents();
        QTest::mouseMove(slider,at(5));QCoreApplication::processEvents();
        QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,at(5));
        QCOMPARE(commits.count(),1); // slider gesture commit callback, controller sees no change
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L5);
        QCOMPARE(w.runtimeCounters().depthApplies,appliesL5);
        QCOMPARE(w.runtimeCounters().depthPreferenceWrites,writesL5);
        // Late release after deactivation / lost grab / Esc never commits or applies.
        for(const QEvent::Type type:{QEvent::WindowDeactivate,QEvent::UngrabMouse}){
            commits.clear();
            QTest::mousePress(slider,Qt::LeftButton,Qt::NoModifier,at(5));
            QTest::mouseMove(slider,at(1));QCoreApplication::processEvents();
            QEvent cancel(type);QCoreApplication::sendEvent(slider,&cancel);
            QTest::mouseRelease(slider,Qt::LeftButton,Qt::NoModifier,at(1));
            QCOMPARE(commits.count(),0);
            QCOMPARE(w.currentEditingDepth(),EditingDepth::L5);
            QCOMPARE(w.runtimeCounters().depthApplies,appliesL5);
            QCOMPARE(w.runtimeCounters().depthPreferenceWrites,writesL5);
        }
        // ---- custom only actual progress -> L3 shows both additions and removals ----
        auto customPath=settings.dir.filePath("preview-custom.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-05.pfl",customPath));
        {
            QSettings s;const auto key=depthPreferenceKey(customPath);
            s.setValue(key+"editingDepth/v1/preset","custom");
            s.setValue(key+"editingDepth/v1/lastPreset","L1");
            s.setValue(key+"editingDepth/v1/customFeatures",QStringList{"actualProgress"});
        }
        PflWindow cw{CLI_PATH};QVERIFY(cw.load(customPath,false));
        cw.resize(1320,820);cw.show();QTest::qWait(20);
        QVERIFY(cw.editingDepthIsCustom());
        auto *cslider=cw.findChild<EditingDepthSlider *>("editingDepthSlider");
        auto *ccurrent=cw.findChild<QLabel *>("editingDepthCurrent");
        QVERIFY(cslider && ccurrent);
        auto cat=[&](int level){return QPoint(cslider->tickX(level),cslider->sliderArea().center().y());};
        QSignalSpy ccommits(cslider,&EditingDepthSlider::commitRequested);
        QSignalSpy csolves(&cw,&PflWindow::scheduleStarted);
        const auto cwApplies=cw.runtimeCounters().depthApplies;
        const auto cwWrites=cw.runtimeCounters().depthPreferenceWrites;
        const auto cwBytes=cw.documentBytes();
        QTest::mousePress(cslider,Qt::LeftButton,Qt::NoModifier,cat(1));
        QTest::mouseMove(cslider,cat(3));QCoreApplication::processEvents();
        const QString ctext=ccurrent->text();
        QVERIFY(ctext.startsWith("自定义"));
        QVERIFY(cw.editingDepthIsCustom());
        QCOMPARE(cw.runtimeCounters().depthApplies,cwApplies);
        QCOMPARE(cw.runtimeCounters().depthPreferenceWrites,cwWrites);
        QCOMPARE(csolves.count(),0);
        QCOMPARE(cw.documentBytes(),cwBytes);
        QTest::keyClick(cslider,Qt::Key_Escape);
        QVERIFY(cw.editingDepthIsCustom());
        QCOMPARE(ccommits.count(),0);
        // ---- compact entry shares the same preview text and commits once on release ----
        cw.resize(1000,700);QTest::qWait(30);
        auto *compact=cw.findChild<QToolButton *>("editingDepthCompact");
        QVERIFY(compact && compact->isVisible());
        const auto compactApplies=cw.runtimeCounters().depthApplies;
        const auto compactWrites=cw.runtimeCounters().depthPreferenceWrites;
        const auto compactBytes=cw.documentBytes();
        bool previewOk=false,solvedOk=false;
        QTimer::singleShot(0,[&]{
            auto *popup=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if(!popup)return;
            auto *cs=popup->findChild<EditingDepthSlider *>("editingDepthCompactSlider");
            auto *clabel=popup->findChild<QLabel *>("editingDepthCompactCurrent");
            if(!cs || !clabel)return;
            QTest::qWait(20);
            const QPoint from(cs->tickX(1),cs->sliderArea().center().y());
            const QPoint to(cs->tickX(4),cs->sliderArea().center().y());
            QTest::mousePress(cs,Qt::LeftButton,Qt::NoModifier,from);
            QTest::mouseMove(cs,to);QCoreApplication::processEvents();
            const QString ptext=clabel->text();
            previewOk=ptext==ctext;
            solvedOk=cs->gestureActive() && cw.editingDepthIsCustom();
            QTest::mouseRelease(cs,Qt::LeftButton,Qt::NoModifier,to);
        });
        compact->click();QTest::qWait(30);
        QVERIFY(previewOk);
        QVERIFY(solvedOk);
        QVERIFY(!cw.editingDepthIsCustom());
        QCOMPARE(cw.currentEditingDepth(),EditingDepth::L4);
        QCOMPARE(cw.runtimeCounters().depthApplies,compactApplies+1);
        QCOMPARE(cw.runtimeCounters().depthPreferenceWrites,compactWrites+1);
        QCOMPARE(csolves.count(),0);
        QCOMPARE(cw.documentBytes(),compactBytes);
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
        // Neither movement nor delayed tooltip events should show text.
        const QPoint hoverPos=at(2);
        QTest::mouseMove(slider,hoverPos);QCoreApplication::processEvents();
        QVERIFY(!QToolTip::isVisible());
        QHelpEvent help(QEvent::ToolTip,hoverPos,slider->mapToGlobal(hoverPos));
        QCoreApplication::sendEvent(slider,&help);
        QVERIFY(help.isAccepted());
        QVERIFY(!QToolTip::isVisible());
        QCOMPARE(slider->hoveredValue(),2);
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
        const auto sourceOriginal=readFileBytes(sourcePath);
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
        const auto draftRev=w.documentRevision();
        const auto draftTransactions=w.runtimeCounters().transactions;
        w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
        w.applyEditingDepthPreset(EditingDepth::L5);QTest::qWait(10);
        QCOMPARE(w.currentPageId(),QString("source"));
        QCOMPARE(editor->toPlainText(),draftText);
        QCOMPARE(editor->textCursor().anchor(),anchor);
        QCOMPARE(editor->textCursor().position(),position);
        QVERIFY(editor->document()->isModified());
        QCOMPARE(w.documentDirty(),false);
        // The unapplied source draft never enters the document or the file.
        QCOMPARE(w.documentBytes(),sourceOriginal);
        QCOMPARE(readFileBytes(sourcePath),sourceOriginal);
        QCOMPARE(w.documentRevision(),draftRev);
        QCOMPARE(w.runtimeCounters().transactions,draftTransactions);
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
    void editingDepthTaskPagesAndSourceVisibility(){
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
        // Real L0 operation: pick the simple estimate mode and save without raising depth.
        {
            w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(5);
            rows->setCurrentItem(rows->topLevelItem(0));
            bool estimateWorked=false;
            ModalSteps steps("L0 estimate save",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->reject();return;}
                if(d->objectName()!="taskEditor")return;
                auto *mode=d->findChild<QComboBox *>("taskMode");
                auto *quantity=d->findChild<QLineEdit *>("taskQuantity");
                auto *unit=d->findChild<QLineEdit *>("taskUnit");
                auto *productivity=d->findChild<QLineEdit *>("taskProductivity");
                auto *period=d->findChild<QComboBox *>("productionPeriod");
                auto *forecast=d->findChild<QLabel *>("taskForecast");
                QVERIFY(mode && quantity && unit && productivity && period && forecast);
                d->findChild<QTabWidget *>("taskCategories")->setCurrentIndex(1);
                mode->setCurrentIndex(mode->findData("estimate"));
                quantity->setText("200");
                unit->setText(QString::fromUtf8("m²"));
                period->setCurrentIndex(1);
                productivity->setText("40");
                QVERIFY(quantity->isVisible() && unit->isVisible() && productivity->isVisible());
                QVERIFY(forecast->isVisible() && forecast->text().contains("2400"));
                estimateWorked=true;
                d->findChild<QPushButton *>("saveTask")->click();
            });
            edit->trigger();
            QVERIFY(estimateWorked);
            QCOMPARE(w.documentRevision(),2);
            w.findChild<QAction *>("saveProject")->trigger();QTest::qWait(20);
            ProjectDocument doc;QVERIFY(doc.open(path).empty());
            const auto snapshot=doc.snapshot();
            QVERIFY(snapshot && !snapshot->model.tasks.empty());
            const auto &saved=snapshot->model.tasks.first();
            QCOMPARE(saved.production.mode,pf::DurationMode::Estimate);
            QCOMPARE(saved.production.quantity,200.0);
            QCOMPARE(saved.production.unitsPerCrewHour,5.0);
            QCOMPARE(saved.production.efficiency,1.0);
            QCOMPARE(saved.durationMinutes,2400);
            QCOMPARE(int(w.currentEditingDepth()),0);
            w.findChild<QAction *>("menuUndo")->trigger();
            QTest::qWait(10);
        }
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        QVERIFY(tabs);
        for(auto depth:{EditingDepth::L0,EditingDepth::L1,EditingDepth::L2,
                        EditingDepth::L3,EditingDepth::L4,EditingDepth::L5}){
            w.applyEditingDepthPreset(depth);
            QVERIFY(tabs->isTabVisible(8));
            tabs->setCurrentIndex(8);
            QCOMPARE(w.currentPageId(),QString("source"));
            tabs->setCurrentIndex(0);
            QCOMPARE(w.currentPageId(),QString("tasks"));
            QVERIFY(tabs->isTabVisible(8));
        }
    }

    void editingDepthSummaryNavigation(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("summary-nav.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-03.pfl",path));
        const QString preferenceKey=depthPreferenceKey(path);
        QSettings().setValue(preferenceKey+"autoPlan",true);
        PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(30);
        w.applyEditingDepthPreset(EditingDepth::L1);QTest::qWait(20);
        auto *automatic=w.findChild<QAction *>("automaticSchedule");
        QVERIFY(automatic && automatic->isChecked());
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        QVERIFY(rows && rows->topLevelItemCount()>0);
        const auto t1Items=rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0);
        QVERIFY(!t1Items.isEmpty());
        rows->setCurrentItem(t1Items.first());
        auto *editTask=w.findChild<QAction *>("editTaskAction");
        QVERIFY(editTask && editTask->isEnabled());
        QSignalSpy finished(&w,&PflWindow::scheduleFinished);
        // Let the initial automatic solve settle so every later start is observable.
        QTRY_VERIFY_WITH_TIMEOUT(w.currentResultValid() && w.currentResultSignature().value("dates").toObject().contains("1"),20000);
        QTest::qWait(50);
        const auto baselineSignature=w.currentResultSignature();
        const int baselineFinished=finished.count();
        const auto baseCounters=w.runtimeCounters();
        const auto baseRev=w.documentRevision();
        const auto baseUndo=w.undoDepth();
        const auto baseBytes=w.documentBytes();
        QVERIFY2(baselineSignature.value("dates").toObject().value("2").toString().contains("2026-12-07T17:00"),
                 qPrintable(QString::fromUtf8(QJsonDocument(baselineSignature).toJson(QJsonDocument::Compact))));
        // ---- Round 1: real summary control click -> temporary E1 -> cancel ----
        {
            QTimer watchdog;watchdog.setSingleShot(true);
            QObject::connect(&watchdog,&QTimer::timeout,[&]{
                for(auto *wgt:QApplication::topLevelWidgets())if(auto *dlg=qobject_cast<QDialog *>(wgt))dlg->reject();
                QFAIL("summary view round timed out");
            });
            watchdog.start(10000);
            int stage=0;
            ModalSteps steps("summary-view",[&](QDialog *d){
                if(stage!=0)return;
                QVERIFY2(d->objectName()=="taskEditor",qPrintable(d->objectName()));
                auto *links=d->findChild<QWidget *>("taskSummaryLinks");
                QVERIFY(links && links->isVisible());
                auto *button=d->findChild<QPushButton *>("summaryLink_resource_E1_requirementTable");
                QVERIFY2(button,"missing E1 summary control");
                QVERIFY(button->isVisible());
                QCOMPARE(button->focusPolicy(),Qt::StrongFocus);
                QVERIFY2(button->accessibleName().contains("定位条件"),qPrintable(button->accessibleName()));
                auto *nameEdit=d->findChild<QLineEdit *>("taskName");
                QVERIFY(nameEdit);
                const QString draftName=QString::fromUtf8("一层安装（未提交草稿）");
                nameEdit->setText(draftName);
                stage=1;
                QTest::mouseClick(button,Qt::LeftButton);
                // Clicking the real control suspends the modal form and shows E1.
                QVERIFY2(!d->isVisible(),"task dialog should be suspended while viewing E1");
                QCOMPARE(w.currentPageId(),QString("resources"));
                QCOMPARE(w.currentSubpageId(),QString("equipment"));
                QVERIFY(w.editingDepthTemporaryActive());
                auto *bar=w.findChild<QWidget *>("temporaryViewBar");
                auto *label=w.findChild<QLabel *>("temporaryViewLabel");
                QVERIFY(bar && bar->isVisible());
                QVERIFY(label && label->text().contains("临时展开"));
                auto *pool=w.findChild<QTreeWidget *>("resourceTree");
                QVERIFY(pool && pool->isVisible());
                QVERIFY(pool->currentItem() && pool->currentItem()->text(0)=="E1");
                QVERIFY(pool->currentItem()->isSelected());
                QCOMPARE(w.runtimeCounters().solveStarts,baseCounters.solveStarts);
                QCOMPARE(w.runtimeCounters().transactions,baseCounters.transactions);
                QCOMPARE(w.runtimeCounters().saves,baseCounters.saves);
                QCOMPARE(w.runtimeCounters().depthPreferenceWrites,baseCounters.depthPreferenceWrites); // temporary view never writes long-term depth
                QCOMPARE(w.documentRevision(),baseRev);
                QCOMPARE(w.documentBytes(),baseBytes);
                QCOMPARE(w.currentEditingDepth(),EditingDepth::L1);
                QVERIFY(!w.editingDepthIsCustom());
                stage=2;
                auto *back=w.findChild<QToolButton *>("temporaryViewReturn");
                QVERIFY(back && back->isVisible());
                back->click();
                QVERIFY2(d->isVisible(),"task dialog should resume after returning");
                QCOMPARE(w.currentPageId(),QString("tasks"));
                QCOMPARE(w.currentSubpageId(),QString("tree"));
                QVERIFY(!w.editingDepthTemporaryActive());
                QVERIFY(rows->currentItem());
                QCOMPARE(rows->currentItem()->data(0,Qt::UserRole).toInt(),1);
                QCOMPARE(nameEdit->text(),draftName);
                QCOMPARE(w.documentBytes(),baseBytes);
                QCOMPARE(w.runtimeCounters().transactions,baseCounters.transactions);
                QCoreApplication::processEvents();
                QVERIFY2(QApplication::focusWidget()==button || d->focusWidget()==button,
                         "focus should return to the clicked summary control");
                d->reject(); // cancel the task form: draft is not committed
            });
            editTask->trigger();
            watchdog.stop();
            if(QTest::currentTestFailed())return;
        }
        QCOMPARE(w.runtimeCounters().transactions,baseCounters.transactions);
        QCOMPARE(w.runtimeCounters().saves,baseCounters.saves);
        QCOMPARE(w.runtimeCounters().solveStarts,baseCounters.solveStarts);
        QCOMPARE(w.documentRevision(),baseRev);
        QCOMPARE(w.undoDepth(),baseUndo);
        QCOMPARE(w.documentBytes(),baseBytes);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L1);
        QCOMPARE(w.editingDepthAppliedFeatures(),presetFeatures(EditingDepth::L1));
        // ---- Round 2: enter E1, really edit capacity 1->2, return, undo ----
        {
            QTimer watchdog;watchdog.setSingleShot(true);
            QObject::connect(&watchdog,&QTimer::timeout,[&]{
                for(auto *wgt:QApplication::topLevelWidgets())if(auto *dlg=qobject_cast<QDialog *>(wgt))dlg->reject();
                QFAIL("summary modify round timed out");
            });
            watchdog.start(10000);
            int stage=0;
            ModalSteps steps("summary-modify",[&](QDialog *d){
                if(stage==1){
                    // Resource edit form opened from the temporary workspace.
                    QVERIFY2(d->objectName()!="taskEditor",qPrintable(d->objectName()));
                    auto *name=d->findChild<QLineEdit *>("name");
                    auto *capacity=d->findChild<QLineEdit *>("capacity");
                    QVERIFY2(name && capacity,"resource edit form missing fields");
                    QCOMPARE(capacity->text(),QString("1"));
                    capacity->setText("2");
                    d->accept();
                    stage=3;
                    return;
                }
                if(stage!=0)return;
                QVERIFY2(d->objectName()=="taskEditor",qPrintable(d->objectName()));
                auto *button=d->findChild<QPushButton *>("summaryLink_resource_E1_requirementTable");
                QVERIFY(button && button->isVisible());
                stage=1;
                QTest::mouseClick(button,Qt::LeftButton);
                QVERIFY(!d->isVisible());
                QCOMPARE(w.currentPageId(),QString("resources"));
                QCOMPARE(w.currentSubpageId(),QString("equipment"));
                QVERIFY(w.editingDepthTemporaryActive());
                auto *pool=w.findChild<QTreeWidget *>("resourceTree");
                QVERIFY(pool && pool->currentItem() && pool->currentItem()->text(0)=="E1");
                // Modify the located equipment itself; this is one real transaction.
                auto *edit=w.findChild<QAction *>("editResource");
                QVERIFY2(edit && edit->isEnabled(),"editResource should be available in temporary equipment view");
                QVERIFY(edit->isVisible());
                edit->trigger();
                if(QTest::currentTestFailed())return;
                // The resource form completed inside its own modal loop.
                QCOMPARE(w.documentRevision(),baseRev+1);
                QCOMPARE(w.runtimeCounters().transactions,baseCounters.transactions+1);
                QCOMPARE(w.undoDepth(),baseUndo+1);
                QVERIFY2(w.documentBytes().contains("capacity=2"),qPrintable(QString::fromUtf8(w.documentBytes())));
                QVERIFY(!d->isVisible());
                QVERIFY(w.editingDepthTemporaryActive());
                QCOMPARE(w.currentPageId(),QString("resources"));
                QCOMPARE(w.currentSubpageId(),QString("equipment"));
                auto *refreshed=w.findChild<QTreeWidget *>("resourceTree");
                QVERIFY(refreshed && refreshed->currentItem() && refreshed->currentItem()->text(0)=="E1");
                QCOMPARE(refreshed->currentItem()->text(3),QString("2"));
                auto *back=w.findChild<QToolButton *>("temporaryViewReturn");
                QVERIFY(back && back->isVisible());
                stage=2;
                back->click();
                QVERIFY2(d->isVisible(),"task dialog should resume after editing E1");
                QCOMPARE(w.currentPageId(),QString("tasks"));
                QCOMPARE(w.currentSubpageId(),QString("tree"));
                QVERIFY(!w.editingDepthTemporaryActive());
                QVERIFY(rows->currentItem());
                QCOMPARE(rows->currentItem()->data(0,Qt::UserRole).toInt(),1);
                QCOMPARE(w.currentEditingDepth(),EditingDepth::L1);
                QVERIFY(!w.editingDepthIsCustom());
                QCOMPARE(w.editingDepthAppliedFeatures(),presetFeatures(EditingDepth::L1));
                QCOMPARE(w.runtimeCounters().depthPreferenceWrites,baseCounters.depthPreferenceWrites);
                d->reject();
            });
            editTask->trigger();
            watchdog.stop();
            if(QTest::currentTestFailed())return;
        }
        // Same automatic strategy reschedules the changed resource.
        QTRY_VERIFY_WITH_TIMEOUT(w.currentResultValid() && finished.count()>baselineFinished,20000);
        const auto changedSignature=w.currentResultSignature();
        QVERIFY2(changedSignature.value("dates").toObject().value("1").toString().contains("12:00"),
                 qPrintable(QString::fromUtf8(QJsonDocument(changedSignature).toJson(QJsonDocument::Compact))));
        QVERIFY(changedSignature.value("dates").toObject().value("2").toString().contains("12:00"));
        QVERIFY(changedSignature.value("dates").toObject().value("2").toString()!=baselineSignature.value("dates").toObject().value("2").toString());
        // One undo restores the original project; the preset/custom state stay put.
        w.findChild<QAction *>("menuUndo")->trigger();
        QTRY_COMPARE_WITH_TIMEOUT(w.documentBytes(),baseBytes,5000);
        QCOMPARE(w.undoDepth(),baseUndo);
        QCOMPARE(w.currentEditingDepth(),EditingDepth::L1);
        QVERIFY(!w.editingDepthIsCustom());
        QCOMPARE(w.editingDepthAppliedFeatures(),presetFeatures(EditingDepth::L1));
        QCOMPARE(w.runtimeCounters().depthPreferenceWrites,baseCounters.depthPreferenceWrites);
        QTRY_VERIFY_WITH_TIMEOUT(w.currentResultValid() && finished.count()>baselineFinished+1,20000);
        QCOMPARE(w.currentResultSignature().value("dates"),baselineSignature.value("dates"));
        QVERIFY(w.documentBytes().contains("capacity=1"));
        QVERIFY(!w.documentBytes().contains("capacity=2"));
    }

    void editingDepthSummaryCalendarAndValidation(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("summary-calendar.pfl");
        const QByteArray fixture=QByteArray(
            "[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-04T08:00\n"
            "[MATERIALS]\nM1 name=\"钢材\" unit=t opening=10 opening_at=2026-12-04T08:00\n"
            "[TASKS]\nT1 name=\"跨周末安装\" duration=2wd crew_required=false independent_crew=false\n"
            "T2 name=\"检查\" duration=4h crew_required=false independent_crew=false\n"
            "[MATERIAL_DEMANDS]\nT1 M1 quantity=5 unit=t\n");
        QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
        QSettings().setValue(depthPreferenceKey(path)+"autoPlan",true);
        PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(30);
        QSignalSpy finished(&w,&PflWindow::scheduleFinished);
        // Baseline schedule: 2 working days from Friday spans the weekend.
        QTRY_VERIFY_WITH_TIMEOUT(w.currentResultValid(),20000);
        const auto baselineSignature=w.currentResultSignature();
        QVERIFY2(baselineSignature.value("dates").toObject().value("1").toString().contains("2026-12-07T17:00"),
                 qPrintable(QString::fromUtf8(QJsonDocument(baselineSignature).toJson(QJsonDocument::Compact))));
        const int baselineFinished=finished.count();
        // ---- L2: add a working Saturday exception through the real calendar editor ----
        w.applyEditingDepthPreset(EditingDepth::L2);QTest::qWait(20);
        const auto beforeExceptionCounters=w.runtimeCounters();
        const auto beforeExceptionRev=w.documentRevision();
        {
            QTimer watchdog;watchdog.setSingleShot(true);
            QObject::connect(&watchdog,&QTimer::timeout,[&]{
                for(auto *wgt:QApplication::topLevelWidgets())if(auto *dlg=qobject_cast<QDialog *>(wgt))dlg->reject();
                QFAIL("calendar add timed out");
            });
            watchdog.start(10000);
            int stage=0;
            ModalSteps steps("calendar-add",[&](QDialog *d){
                if(stage!=0)return;
                stage=1;
                QVERIFY2(d->objectName()=="calendarDialog",qPrintable(d->objectName()));
                auto *month=d->findChild<QCalendarWidget *>();
                QVERIFY(month);
                QCOMPARE(month->selectedDate(),QDate(2026,12,5));
                QPushButton *add=nullptr;
                for(auto *b:d->findChildren<QPushButton *>())
                    if(b->text().startsWith(QStringLiteral("加入日期"))){add=b;break;}
                QVERIFY(add);
                add->click();
                auto *mode=d->findChild<QComboBox *>("calendarMode");
                QVERIFY(mode);
                QVERIFY(mode->findData("working")>=0);
                mode->setCurrentIndex(mode->findData("working"));
                auto *note=d->findChild<QLineEdit *>("calendarNote");
                QVERIFY(note);
                note->setText(QStringLiteral("周六补班"));
                d->accept();
            });
            w.findChild<QAction *>("projectCalendar")->trigger();
            QCOMPARE(w.currentPageId(),QString("calendar"));
            auto *month=w.findChild<QCalendarWidget *>("projectMonth");
            QVERIFY(month);
            month->setSelectedDate(QDate(2026,12,5));
            w.findChild<QPushButton *>("editProjectDate")->click();
            QVERIFY(!month->dateTextFormat(QDate(2026,12,5)).isEmpty());
            watchdog.stop();
            if(QTest::currentTestFailed())return;
        }
        QCOMPARE(w.documentRevision(),beforeExceptionRev+1);
        QCOMPARE(w.runtimeCounters().transactions,beforeExceptionCounters.transactions+1);
        QVERIFY2(w.documentBytes().contains("[CALENDAR_EXCEPTIONS]"),qPrintable(QString::fromUtf8(w.documentBytes())));
        QVERIFY2(w.documentBytes().contains("2026-12-05 name=\"周六补班\" working=true") ||
                 (w.documentBytes().contains("2026-12-05") && w.documentBytes().contains("working=true") &&
                  w.documentBytes().contains(QString::fromUtf8("周六补班").toUtf8())),
                 qPrintable(QString::fromUtf8(w.documentBytes())));
        QVERIFY(w.documentBytes().contains("duration=2wd"));
        // The exception takes effect with the original working-day duration unit.
        QTRY_VERIFY_WITH_TIMEOUT(w.currentResultValid() && finished.count()>baselineFinished,20000);
        const auto exceptionSignature=w.currentResultSignature();
        QVERIFY2(exceptionSignature.value("dates").toObject().value("1").toString().contains("2026-12-05T17:00"),
                 qPrintable(QString::fromUtf8(QJsonDocument(exceptionSignature).toJson(QJsonDocument::Compact))));
        const auto afterExceptionBytes=w.documentBytes();
        const auto afterExceptionRev=w.documentRevision();
        const auto afterExceptionUndo=w.undoDepth();
        const auto afterExceptionCounters=w.runtimeCounters();
        // ---- L0: duration unit/time basis and calendar exception from the task summary ----
        w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(20);
        QCOMPARE(int(w.currentEditingDepth()),0);
        QVERIFY(!w.editingDepthIsCustom());
        QCOMPARE(w.documentBytes(),afterExceptionBytes);
        const auto l0Counters=w.runtimeCounters();
        auto *rows=w.findChild<QTreeWidget *>("taskTree");
        QVERIFY(rows);
        const auto t1Items=rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0);
        QVERIFY(!t1Items.isEmpty());
        rows->setCurrentItem(t1Items.first());
        auto *editTask=w.findChild<QAction *>("editTaskAction");
        QVERIFY(editTask && editTask->isEnabled());
        // ---- Round A: click the real calendar-exception control, inspect, cancel ----
        {
            QTimer watchdog;watchdog.setSingleShot(true);
            QObject::connect(&watchdog,&QTimer::timeout,[&]{
                for(auto *wgt:QApplication::topLevelWidgets())if(auto *dlg=qobject_cast<QDialog *>(wgt))dlg->reject();
                QFAIL("calendar locate round timed out");
            });
            watchdog.start(10000);
            int stage=0;
            const auto base=w.runtimeCounters();
            ModalSteps steps("calendar-locate",[&](QDialog *d){
                if(stage==0){
                    QVERIFY2(d->objectName()=="taskEditor",qPrintable(d->objectName()));
                    // Workday unit and working-calendar time basis stay intact at L0.
                    auto *durationUnit=d->findChild<QComboBox *>("durationUnit");
                    auto *duration=d->findChild<QDoubleSpinBox *>("durationValue");
                    auto *calendar=d->findChild<QComboBox *>("taskCalendar");
                    QVERIFY(durationUnit && duration && calendar);
                    QCOMPARE(durationUnit->currentText(),QString::fromUtf8("工日"));
                    QCOMPARE(duration->value(),2.0);
                    QCOMPARE(calendar->currentText(),QString::fromUtf8("按工作日历累计"));
                    auto *tabs=d->findChild<QTabWidget *>("taskCategories");
                    QVERIFY(tabs);
                    QVERIFY(!tabs->isTabVisible(3));
                    auto *nameEdit=d->findChild<QLineEdit *>("taskName");
                    QVERIFY(nameEdit);
                    const QString draftName=QString::fromUtf8("跨周末安装（日历草稿）");
                    nameEdit->setText(draftName);
                    auto *button=d->findChild<QPushButton *>("summaryLink_calendarException_2026-12-05");
                    QVERIFY2(button,"missing calendar exception summary control");
                    QVERIFY(button->isVisible());
                    QVERIFY2(button->text().contains(QString::fromUtf8("日历例外 2026-12-05 上班 周六补班")),
                             qPrintable(button->text()));
                    stage=1;
                    // Keyboard activation of the focused summary control.
                    button->setFocus(Qt::OtherFocusReason);
                    QTest::keyClick(button,Qt::Key_Space);
                    if(QTest::currentTestFailed())return;
                    // Calendar dialog was opened and rejected; the modal task form resumed.
                    QVERIFY2(d->isVisible(),"task dialog should resume after closing calendar");
                    QCOMPARE(w.currentPageId(),QString("tasks"));
                    QCOMPARE(w.currentSubpageId(),QString("tree"));
                    QVERIFY(!w.editingDepthTemporaryActive());
                    QCOMPARE(nameEdit->text(),draftName);
                    QCOMPARE(w.documentBytes(),afterExceptionBytes);
                    QCOMPARE(w.documentRevision(),afterExceptionRev);
                    QCOMPARE(w.runtimeCounters().transactions,base.transactions);
                    QCOMPARE(w.runtimeCounters().saves,base.saves);
                    QCOMPARE(w.runtimeCounters().depthPreferenceWrites,base.depthPreferenceWrites);
                    QCOMPARE(w.currentEditingDepth(),EditingDepth::L0);
                    QVERIFY(!w.editingDepthIsCustom());
                    QCoreApplication::processEvents();
                    QVERIFY2(QApplication::focusWidget()==button || d->focusWidget()==button,
                             "focus should return to the clicked calendar summary control");
                    stage=99;
                    d->reject();
                }else if(stage==1){
                    // Real calendar dialog opened from the summary control.
                    stage=2;
                    QVERIFY2(d->objectName()=="calendarDialog",qPrintable(d->objectName()));
                    auto *month=d->findChild<QCalendarWidget *>();
                    auto *modified=d->findChild<QListWidget *>("modifiedDates");
                    auto *attendance=d->findChild<QLabel *>("currentAttendance");
                    auto *note=d->findChild<QLabel *>("currentNote");
                    QVERIFY(month && modified && attendance && note);
                    QCOMPARE(month->selectedDate(),QDate(2026,12,5));
                    QCOMPARE(modified->count(),1);
                    QVERIFY(modified->currentItem());
                    QCOMPARE(modified->currentItem()->text(),QString("2026-12-05"));
                    QCOMPARE(attendance->text(),QString::fromUtf8("上班"));
                    QCOMPARE(note->text(),QString::fromUtf8("周六补班"));
                    // Viewing the located exception never writes project state.
                    QCOMPARE(w.documentRevision(),afterExceptionRev);
                    QCOMPARE(w.documentBytes(),afterExceptionBytes);
                    QCOMPARE(w.runtimeCounters().transactions,base.transactions);
                    QCOMPARE(w.runtimeCounters().depthPreferenceWrites,base.depthPreferenceWrites);
                    QCOMPARE(w.currentEditingDepth(),EditingDepth::L0);
                    d->reject();
                    stage=3;
                }
            });
            editTask->trigger();
            watchdog.stop();
            if(QTest::currentTestFailed())return;
        }
        QCOMPARE(w.runtimeCounters().transactions,afterExceptionCounters.transactions);
        QCOMPARE(w.runtimeCounters().saves,afterExceptionCounters.saves);
        QCOMPARE(w.runtimeCounters().depthPreferenceWrites,l0Counters.depthPreferenceWrites);
        QCOMPARE(w.documentRevision(),afterExceptionRev);
        QCOMPARE(w.undoDepth(),afterExceptionUndo);
        QCOMPARE(w.documentBytes(),afterExceptionBytes);
        QCOMPARE(int(w.currentEditingDepth()),0);
        QVERIFY(!w.editingDepthIsCustom());
        // ---- Round B: hidden field reveal, invalid value, validation failure ----
        {
            QTimer watchdog;watchdog.setSingleShot(true);
            QObject::connect(&watchdog,&QTimer::timeout,[&]{
                for(auto *wgt:QApplication::topLevelWidgets())if(auto *dlg=qobject_cast<QDialog *>(wgt))dlg->reject();
                QFAIL("hidden field validation round timed out");
            });
            watchdog.start(10000);
            int stage=0;
            const auto base=w.runtimeCounters();
            const auto baseRev=w.documentRevision();
            const auto baseUndo=w.undoDepth();
            const auto baseBytes=w.documentBytes();
            ModalSteps steps("hidden-field-validation",[&](QDialog *d){
                if(stage==0){
                    QVERIFY2(d->objectName()=="taskEditor",qPrintable(d->objectName()));
                    auto *tabs=d->findChild<QTabWidget *>("taskCategories");
                    auto *tree=d->findChild<QTreeWidget *>("materialDemandTree");
                    QVERIFY(tabs && tree);
                    // Materials tab is hidden by the current depth.
                    QVERIFY(!tabs->isTabVisible(5));
                    QVERIFY(!tree->isVisible());
                    auto *link=d->findChild<QPushButton *>("summaryLink_material_M1_materialDemandTree");
                    QVERIFY2(link,"missing material demand summary control");
                    QVERIFY(link->isVisible());
                    QVERIFY2(link->toolTip().contains(QString::fromUtf8("临时展开")),qPrintable(link->toolTip()));
                    QVERIFY2(link->text().contains("M1"),qPrintable(link->text()));
                    auto *nameEdit=d->findChild<QLineEdit *>("taskName");
                    QVERIFY(nameEdit);
                    const QString draftName=QString::fromUtf8("跨周末安装（其他草稿保留）");
                    nameEdit->setText(draftName);
                    // In-form hidden field: temporarily reveal page/group/row and focus it.
                    QTest::mouseClick(link,Qt::LeftButton);
                    if(QTest::currentTestFailed())return;
                    QVERIFY(tabs->isTabVisible(5));
                    QCOMPARE(tabs->currentIndex(),5);
                    QVERIFY(tree->isVisible());
                    QVERIFY(tree->currentItem());
                    QCOMPARE(tree->currentItem()->data(0,Qt::UserRole).toString(),QString("M1"));
                    auto *notice=d->findChild<QLabel *>("summaryTempNotice");
                    QVERIFY(notice && notice->isVisible());
                    QVERIFY2(notice->text().contains(QString::fromUtf8("临时展开")) &&
                             notice->text().contains(QString::fromUtf8("材料需求")),qPrintable(notice->text()));
                    QCoreApplication::processEvents();
                    QVERIFY2(QApplication::focusWidget()==tree || d->focusWidget()==tree || tree->hasFocus(),
                             "hidden material row should receive focus after reveal");
                    QCOMPARE(nameEdit->text(),draftName);
                    QCOMPARE(w.documentRevision(),baseRev);
                    QCOMPARE(w.documentBytes(),baseBytes);
                    // Edit the hidden material demand row to an invalid quantity.
                    auto *editButton=d->findChild<QPushButton *>("editMaterialDemand");
                    QVERIFY(editButton && editButton->isEnabled() && editButton->isVisible());
                    stage=1;
                    QTest::mouseClick(editButton,Qt::LeftButton);
                    if(QTest::currentTestFailed())return;
                    QVERIFY(d->isVisible());
                    QCOMPARE(nameEdit->text(),draftName);
                    QVERIFY(tree->currentItem());
                    QCOMPARE(tree->currentItem()->data(0,Qt::UserRole).toString(),QString("M1"));
                    QCOMPARE(tree->currentItem()->text(1),QString("0"));
                    // Save must fail validation on the hidden field, then keep it visible/focused.
                    stage=2;
                    auto *save=d->findChild<QPushButton *>("saveTask");
                    QVERIFY(save);
                    QTest::mouseClick(save,Qt::LeftButton);
                    if(QTest::currentTestFailed())return;
                    QVERIFY2(d->isVisible(),"invalid draft must not close the task form");
                    QCOMPARE(w.documentRevision(),baseRev);
                    QCOMPARE(w.undoDepth(),baseUndo);
                    QCOMPARE(w.documentBytes(),baseBytes);
                    QCOMPARE(w.runtimeCounters().transactions,base.transactions);
                    QCOMPARE(w.runtimeCounters().saves,base.saves);
                    QCOMPARE(w.runtimeCounters().depthPreferenceWrites,base.depthPreferenceWrites);
                    QCOMPARE(nameEdit->text(),draftName);
                    QVERIFY(tabs->isTabVisible(5));
                    QCOMPARE(tabs->currentIndex(),5);
                    QVERIFY(tree->isVisible());
                    QVERIFY(tree->currentItem());
                    QCOMPARE(tree->currentItem()->data(0,Qt::UserRole).toString(),QString("M1"));
                    QCOMPARE(tree->currentItem()->text(1),QString("0"));
                    QVERIFY(notice->isVisible());
                    QVERIFY2(notice->text().contains(QString::fromUtf8("材料需求")),qPrintable(notice->text()));
                    QCoreApplication::processEvents();
                    QVERIFY2(QApplication::focusWidget()==tree || d->focusWidget()==tree || tree->hasFocus(),
                             "validation failure should focus the hidden target row");
                    stage=99;
                    d->reject(); // discard draft: still no transaction
                }else if(stage==1){
                    stage=10;
                    QVERIFY2(d->objectName()!="taskEditor","material demand editor was not opened");
                    auto *quantity=d->findChild<QLineEdit *>("quantity");
                    auto *unit=d->findChild<QLineEdit *>("unit");
                    QVERIFY2(quantity && unit,"material demand form is missing quantity/unit");
                    QCOMPARE(quantity->text(),QString("5"));
                    QCOMPARE(unit->text(),QString("t"));
                    quantity->setText("0");
                    d->accept();
                    stage=11;
                }else if(stage==2){
                    stage=20;
                    auto *box=qobject_cast<QMessageBox *>(d);
                    QVERIFY2(box,"validation warning message box expected");
                    QVERIFY2(box->text().contains(QString::fromUtf8("数量必须为正")),qPrintable(box->text()));
                    box->accept();
                    stage=21;
                }
            });
            editTask->trigger();
            watchdog.stop();
            if(QTest::currentTestFailed())return;
        }
        // Cancel/discard leaves the project and its transactions untouched.
        QCOMPARE(w.runtimeCounters().transactions,afterExceptionCounters.transactions);
        QCOMPARE(w.runtimeCounters().saves,afterExceptionCounters.saves);
        QCOMPARE(w.documentRevision(),afterExceptionRev);
        QCOMPARE(w.undoDepth(),afterExceptionUndo);
        QCOMPARE(w.documentBytes(),afterExceptionBytes);
        QCOMPARE(w.runtimeCounters().depthPreferenceWrites,l0Counters.depthPreferenceWrites);
        QCOMPARE(int(w.currentEditingDepth()),0);
        QVERIFY(!w.editingDepthIsCustom());
        QCOMPARE(w.editingDepthAppliedFeatures(),presetFeatures(EditingDepth::L0));
    }

    void editingDepthLowDepthScenarios(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        // ---- D03: new ordinary task at L0 with name + duration on first screen ----
        {
            auto path=settings.dir.filePath("low-depth-new.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-00.pfl",path));
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(rows && rows->topLevelItemCount()>0);
            rows->setCurrentItem(rows->topLevelItem(0));
            const auto before=w.runtimeCounters();
            const auto beforeRev=w.documentRevision();
            QSignalSpy finished(&w,&PflWindow::scheduleFinished);
            bool firstScreen=false,resourcesHidden=false,depsHidden=false;
            {
                ModalSteps steps("L0 new task",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){box->reject();return;}
                    auto *name=d->findChild<QLineEdit *>("taskName");
                    auto *duration=d->findChild<QDoubleSpinBox *>("durationValue");
                    auto *unit=d->findChild<QComboBox *>("durationUnit");
                    auto *tabs=d->findChild<QTabWidget *>("taskCategories");
                    QVERIFY(name && duration && unit && tabs);
                    firstScreen=name->isVisible() && duration->isVisible() && unit->isVisible();
                    resourcesHidden=!tabs->isTabVisible(2) && !tabs->isTabVisible(3) && !tabs->isTabVisible(5) && !tabs->isTabVisible(6);
                    depsHidden=!tabs->isTabVisible(4);
                    QCOMPARE(unit->currentText(),QString::fromUtf8("工日"));
                    name->setText(QString::fromUtf8("低档新增任务"));
                    duration->setValue(2.0);
                    auto *save=d->findChild<QPushButton *>("saveTask");
                    QVERIFY(save && save->isEnabled());
                    save->click();
                });
                w.findChild<QAction *>("addSiblingTask")->trigger();
                if(QTest::currentTestFailed())return;
            }
            QVERIFY(firstScreen);
            QVERIFY(resourcesHidden);
            QVERIFY(depsHidden);
            QCOMPARE(w.documentRevision(),beforeRev+1);
            QCOMPARE(w.runtimeCounters().transactions,before.transactions+1);
            QCOMPARE(w.runtimeCounters().solveStarts,before.solveStarts);
            QVERIFY2(w.documentBytes().contains("T4 ") && w.documentBytes().contains("name=\"低档新增任务\""),
                     qPrintable(QString::fromUtf8(w.documentBytes())));
            QVERIFY(w.documentBytes().contains("duration=960min") || w.documentBytes().contains("duration=2wd"));
            // Directly schedulable at L0 without resource/process setup.
            w.findChild<QAction *>("solveSchedule")->trigger();
            QTRY_VERIFY_WITH_TIMEOUT(w.currentResultValid() && finished.count()>0,20000);
            const auto signature=w.currentResultSignature();
            const auto dates=signature.value("dates").toObject();
            QVERIFY2(dates.contains("4") && !dates.value("4").toString().isEmpty(),
                     qPrintable(QString::fromUtf8(QJsonDocument(signature).toJson(QJsonDocument::Compact))));
            QVERIFY(signature.value("pending").toObject().isEmpty());
            QVERIFY(signature.value("valid").toBool());
            QCOMPARE(int(w.currentEditingDepth()),0);
        }
        // ---- D04: progressive-01 L1 -> L0 -> L1 relations remain effective/traceable ----
        {
            auto path=settings.dir.filePath("low-depth-deps.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-01.pfl",path));
            const auto original=readFileBytes(path);
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *chartTabs=w.findChild<QTabWidget *>("chartTabs");
            QVERIFY(rows && tabs && chartTabs);
            const auto t1Items=rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0);
            QVERIFY(!t1Items.isEmpty());
            rows->setCurrentItem(t1Items.first());
            QSignalSpy finished(&w,&PflWindow::scheduleFinished);
            auto solve=[&]()->QJsonObject{
                const int before=finished.count();
                w.findChild<QAction *>("solveSchedule")->trigger();
                QElapsedTimer timer;timer.start();
                while(!(w.currentResultValid() && finished.count()>before) && timer.elapsed()<20000)
                    QTest::qWait(10);
                if(!(w.currentResultValid() && finished.count()>before))return {};
                return w.currentResultSignature();
            };
            w.applyEditingDepthPreset(EditingDepth::L1);QTest::qWait(10);
            QVERIFY(w.editingDepthFeatures().testFlag(Feature::Dependencies));
            QVERIFY(w.editingDepthFeatures().testFlag(Feature::NetworkCharts));
            QCOMPARE(chartTabs->isTabVisible(0),true);
            QCOMPARE(chartTabs->isTabVisible(1),true);
            QCOMPARE(chartTabs->isTabVisible(2),true);
            auto *serial=w.findChild<QAction *>("serialTasks");
            QVERIFY(serial && serial->isVisible());
            bool depsVisibleL1=false,linkVisibleL1=false;
            {
                ModalSteps steps("D04 L1 deps",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){box->reject();return;}
                    auto *cat=d->findChild<QTabWidget *>("taskCategories");
                    auto *link=d->findChild<QPushButton *>("summaryLink_task_T1_dependencyTree");
                    if(cat)depsVisibleL1=cat->isTabVisible(4);
                    if(link){linkVisibleL1=link->isVisible();QVERIFY(link->text().contains(QString::fromUtf8("前后置关系")));}
                    d->reject();
                });
                w.findChild<QAction *>("editTaskAction")->trigger();
                if(QTest::currentTestFailed())return;
            }
            QVERIFY(depsVisibleL1 && linkVisibleL1);
            const auto sigL1=solve();
            QVERIFY(!sigL1.isEmpty());
            QVERIFY2(sigL1.value("dates").toObject().size()>=3,qPrintable(QString::fromUtf8(QJsonDocument(sigL1).toJson(QJsonDocument::Compact))));
            // L0 hides relation pages/tools, but existing edges still drive the schedule.
            w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
            QVERIFY(!w.editingDepthFeatures().testFlag(Feature::Dependencies));
            QCOMPARE(chartTabs->isTabVisible(1),false);
            QCOMPARE(chartTabs->isTabVisible(2),false);
            QVERIFY(!serial->isVisible());
            bool hiddenAtL0=false,revealedAtL0=false;
            QStringList depRow;
            {
                ModalSteps steps("D04 L0 deps",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){box->reject();return;}
                    auto *cat=d->findChild<QTabWidget *>("taskCategories");
                    auto *tree=d->findChild<QTreeWidget *>("dependencyTree");
                    auto *link=d->findChild<QPushButton *>("summaryLink_task_T1_dependencyTree");
                    QVERIFY(cat && tree && link);
                    hiddenAtL0=!cat->isTabVisible(4);
                    QTest::mouseClick(link,Qt::LeftButton);
                    if(QTest::currentTestFailed())return;
                    revealedAtL0=cat->isTabVisible(4) && cat->currentIndex()==4 && tree->isVisible();
                    for(int i=0;i<tree->topLevelItemCount();++i)
                        depRow<<tree->topLevelItem(i)->text(0)+" "+tree->topLevelItem(i)->text(1);
                    d->reject();
                });
                w.findChild<QAction *>("editTaskAction")->trigger();
                if(QTest::currentTestFailed())return;
            }
            QVERIFY(hiddenAtL0 && revealedAtL0);
            QVERIFY2(depRow.join("|").contains("T2"),qPrintable(depRow.join("|")));
            const auto sigL0=solve();
            QVERIFY(!sigL0.isEmpty());
            QCOMPARE(sigL0.value("dates"),sigL1.value("dates"));
            QCOMPARE(sigL0.value("pending"),sigL1.value("pending"));
            QCOMPARE(sigL0.value("occupancy"),sigL1.value("occupancy"));
            // Back to L1: entries return, relation data and project file are untouched.
            w.applyEditingDepthPreset(EditingDepth::L1);QTest::qWait(10);
            QCOMPARE(chartTabs->isTabVisible(1),true);
            QVERIFY(serial->isVisible());
            QCOMPARE(w.documentBytes(),original);
            QCOMPARE(readFileBytes(path),original);
            QCOMPARE(int(w.currentEditingDepth()),1);
        }
        // ---- D07: progressive-04 estimate edited at L0 keeps production fields ----
        {
            auto path=settings.dir.filePath("low-depth-estimate.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-04.pfl",path));
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(rows && rows->topLevelItemCount()>0);
            rows->setCurrentItem(rows->topLevelItem(0));
            bool fieldsOk=false,crewPolicyHidden=false;
            const int beforeRev=w.documentRevision();
            {
                ModalSteps steps("D07 estimate",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){box->reject();return;}
                    auto *mode=d->findChild<QComboBox *>("taskMode");
                    auto *quantity=d->findChild<QLineEdit *>("taskQuantity");
                    auto *unit=d->findChild<QLineEdit *>("taskUnit");
                    auto *productivity=d->findChild<QLineEdit *>("taskProductivity");
                    auto *efficiency=d->findChild<QDoubleSpinBox *>("taskEfficiency");
                    auto *crewPolicy=d->findChild<QComboBox *>("crewPolicy");
                    QVERIFY(mode && quantity && unit && productivity && efficiency && crewPolicy);
                    fieldsOk=mode->currentData().toString()=="estimate" &&
                        quantity->text()==QString("200") &&
                        unit->text()==QString::fromUtf8("m²") &&
                        productivity->text()==QString("5") &&
                        qFuzzyCompare(efficiency->value(),1.0);
                    crewPolicyHidden=!crewPolicy->isVisible();
                    QVERIFY(quantity->isEnabled() && unit->isEnabled() && productivity->isEnabled() && efficiency->isEnabled());
                    quantity->setText("220");
                    auto *save=d->findChild<QPushButton *>("saveTask");
                    QVERIFY(save && save->isEnabled());
                    save->click();
                });
                w.findChild<QAction *>("editTaskAction")->trigger();
                if(QTest::currentTestFailed())return;
            }
            QVERIFY(fieldsOk && crewPolicyHidden);
            QCOMPARE(w.documentRevision(),beforeRev+1);
            w.findChild<QAction *>("saveProject")->trigger();QTest::qWait(30);
            ProjectDocument saved;QVERIFY(saved.open(path).empty());
            const auto input=saved.snapshot();QVERIFY(input.has_value());
            const pf::Activity *t1=nullptr;
            for(const auto &a:input->model.tasks)if(a.id==1)t1=&a;
            QVERIFY(t1);
            QCOMPARE(t1->name,QString::fromUtf8("墙面施工"));
            QCOMPARE(t1->production.mode,pf::DurationMode::Estimate);
            QCOMPARE(t1->production.quantity,220.0);
            QCOMPARE(t1->production.unit,QString::fromUtf8("m²"));
            QCOMPARE(t1->production.unitsPerCrewHour,5.0);
            QCOMPARE(t1->production.efficiency,1.0);
            QCOMPARE(t1->durationMinutes,2640);
            QVERIFY(!t1->crewRequired);
            QVERIFY(!t1->independentCrew);
            QCOMPARE(int(w.currentEditingDepth()),0);
        }
        // ---- D15: uncommitted form draft cancels without any transaction ----
        {
            auto path=settings.dir.filePath("low-depth-draft.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-00.pfl",path));
            const auto original=readFileBytes(path);
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(rows && rows->topLevelItemCount()>0);
            rows->setCurrentItem(rows->topLevelItem(0));
            const auto beforeRev=w.documentRevision();
            const auto beforeUndo=w.undoDepth();
            const auto before=w.runtimeCounters();
            {
                ModalSteps steps("D15 draft cancel",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){box->reject();return;}
                    auto *name=d->findChild<QLineEdit *>("taskName");
                    auto *duration=d->findChild<QDoubleSpinBox *>("durationValue");
                    QVERIFY(name && duration);
                    name->setText(QString::fromUtf8("未提交草稿"));
                    duration->setValue(5.0);
                    d->reject();
                });
                w.findChild<QAction *>("editTaskAction")->trigger();
                if(QTest::currentTestFailed())return;
            }
            QCOMPARE(w.documentRevision(),beforeRev);
            QCOMPARE(w.undoDepth(),beforeUndo);
            QCOMPARE(w.documentBytes(),original);
            QCOMPARE(readFileBytes(path),original);
            QCOMPARE(w.runtimeCounters().transactions,before.transactions);
            QCOMPARE(w.runtimeCounters().saves,before.saves);
            QCOMPARE(w.runtimeCounters().solveStarts,before.solveStarts);
            // Reopen confirms original stored values are untouched.
            bool originalValues=false;
            {
                ModalSteps steps("D15 reopen",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){box->reject();return;}
                    auto *name=d->findChild<QLineEdit *>("taskName");
                    auto *duration=d->findChild<QDoubleSpinBox *>("durationValue");
                    QVERIFY(name && duration);
                    auto *unit=d->findChild<QComboBox *>("durationUnit");
                    originalValues=name->text()==QString::fromUtf8("一层安装") && qFuzzyCompare(duration->value(),4.0) &&
                        unit && unit->currentText()==QString::fromUtf8("小时");
                    d->reject();
                });
                w.findChild<QAction *>("editTaskAction")->trigger();
                if(QTest::currentTestFailed())return;
            }
            QVERIFY(originalValues);
        }
        // ---- Appendix manual-equivalent: custom only actual progress from L0 ----
        {
            auto path=settings.dir.filePath("low-depth-actual-custom.pfl");
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-00.pfl",path));
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.resize(1320,820);w.show();QTest::qWait(20);
            w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
            const auto writesBefore=w.runtimeCounters().depthPreferenceWrites;
            const auto revBefore=w.documentRevision();
            const auto bytesBefore=w.documentBytes();
            QTimer::singleShot(0,[&]{
                auto *dialog=w.findChild<QDialog *>("editingDepthCustomDialog");
                QVERIFY(dialog);
                auto *actual=dialog->findChild<QCheckBox *>("module_actualProgress");
                QVERIFY(actual);
                for(auto *box:dialog->findChildren<QCheckBox *>())
                    if(box->objectName().startsWith("module_"))box->setChecked(false);
                actual->setChecked(true);
                dialog->accept();
            });
            w.findChild<QToolButton *>("editingDepthCustom")->click();
            QVERIFY(w.editingDepthIsCustom());
            QVERIFY(w.editingDepthFeatures().testFlag(Feature::ActualProgress));
            QVERIFY(!w.editingDepthFeatures().testFlag(Feature::Crew));
            QVERIFY(!w.editingDepthFeatures().testFlag(Feature::Equipment));
            QVERIFY(!w.editingDepthFeatures().testFlag(Feature::MaterialSupply));
            auto *tabs=w.findChild<QTabWidget *>("contentTabs");
            auto *siteTabs=w.findChild<QTabWidget *>("siteTabs");
            QVERIFY(tabs && siteTabs);
            QVERIFY(tabs->isTabVisible(6));
            w.findChild<QAction *>("view_site")->trigger();QTest::qWait(10);
            QCOMPARE(w.currentPageId(),QString("site"));
            QCOMPARE(w.currentSubpageId(),QString("actuals"));
            QCOMPARE(siteTabs->isTabVisible(0),true);
            QCOMPARE(siteTabs->isTabVisible(1),false);
            QCOMPARE(siteTabs->isTabVisible(2),false);
            // Exit to L0, then reopen custom: the confirmed actual-only choice remains.
            w.applyEditingDepthPreset(EditingDepth::L0);QTest::qWait(10);
            QVERIFY(!w.editingDepthIsCustom());
            QCOMPARE(int(w.currentEditingDepth()),0);
            QVERIFY(!tabs->isTabVisible(6));
            bool retained=false;
            ModalSteps inspect("custom actual-only retained",[&](QDialog *d){
                auto *actual=d->findChild<QCheckBox *>("module_actualProgress");
                auto *crew=d->findChild<QCheckBox *>("module_crew");
                auto *materials=d->findChild<QCheckBox *>("module_materialSupply");
                retained=actual && crew && materials && actual->isChecked() &&
                         !crew->isChecked() && !materials->isChecked();
                d->reject();
            });
            w.findChild<QToolButton *>("editingDepthCustom")->click();
            QVERIFY(retained);
            QCOMPARE(w.documentRevision(),revBefore);
            QCOMPARE(w.documentBytes(),bytesBefore);
            QVERIFY(w.runtimeCounters().depthPreferenceWrites>writesBefore);
        }
    }
    void editingDepthCompareAcrossDepths(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("compare-depth.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-05.pfl",path));
        const auto original=readFileBytes(path);
        const QString alternative=QString(EXAMPLES_DIR)+"progressive-05-alt.pfl";
        const auto alternativeBytes=readFileBytes(alternative);
        PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(20);
        auto *tabs=w.findChild<QTabWidget *>("contentTabs");
        auto *viewSource=w.findChild<QAction *>("view_source");
        auto *compareAction=w.findChild<QAction *>("compareProjects");
        QVERIFY(tabs && viewSource && compareAction);
        const auto baseCounters=w.runtimeCounters();
        const auto baseRev=w.documentRevision();
        QJsonObject baselineData;
        QString baselineDiff;
        QString baselineBaseHash,baselineOtherHash;
        QByteArray baselineDataJson;
        for(int level=0;level<=5;++level){
            w.applyEditingDepthPreset(EditingDepth(level));QTest::qWait(10);
            QCOMPARE(int(w.currentEditingDepth()),level);
            // Source page reachable at every depth, without rewriting the project.
            QVERIFY2(viewSource->isVisible() && viewSource->isEnabled(),qPrintable(QString::number(level)));
            viewSource->trigger();QTest::qWait(10);
            QCOMPARE(w.currentPageId(),QString("source"));
            QVERIFY(tabs->isTabVisible(8));
            w.findChild<QAction *>("view_tasks")->trigger();QTest::qWait(10);
            QCOMPARE(w.currentPageId(),QString("tasks"));
            // Compare entry stays visible/enabled and opens the file picker at every depth.
            QVERIFY2(compareAction->isVisible() && compareAction->isEnabled(),qPrintable(QString::number(level)));
            bool rejected=false;
            QTimer watchdog;watchdog.setSingleShot(true);
            QObject::connect(&watchdog,&QTimer::timeout,[&]{
                for(auto *wgt:QApplication::topLevelWidgets())if(auto *dlg=qobject_cast<QDialog *>(wgt))dlg->reject();
            });
            watchdog.start(4000);
            QTimer::singleShot(0,[&]{
                if(auto *dlg=qobject_cast<QFileDialog *>(QApplication::activeModalWidget())){
                    rejected=true;dlg->reject();
                }else if(auto *dlg=qobject_cast<QDialog *>(QApplication::activeModalWidget())){
                    if(dlg->windowTitle().contains(QString::fromUtf8("比较"))){rejected=true;dlg->reject();}
                }
            });
            compareAction->trigger();QTest::qWait(20);
            watchdog.stop();
            QVERIFY2(rejected,qPrintable(QString("level %1 compare picker did not open").arg(level)));
            // Compare result itself is independent of the active editing depth.
            const auto report=compareSnapshots(w.documentBytes(),alternative,{CLI_PATH,5000});
            QVERIFY(!report.data.isEmpty());
            QVERIFY(!report.baseHash.isEmpty() && !report.otherHash.isEmpty());
            QCOMPARE(report.baseHash,QString::fromLatin1(QCryptographicHash::hash(original,QCryptographicHash::Sha256).toHex()));
            QCOMPARE(report.otherHash,QString::fromLatin1(QCryptographicHash::hash(alternativeBytes,QCryptographicHash::Sha256).toHex()));
            QVERIFY(!report.diff.isEmpty());
            auto normalized=[](QJsonObject data){
                for(const QString side:{"baseline","alternative"}){
                    auto object=data.value(side).toObject();
                    if(auto search=object.value("search").toObject(); !search.isEmpty()){
                        for(const QString key:{"elapsed_ms","finish_cost_ms"})if(search.contains(key))search[key]=0;
                        object["search"]=search;
                    }
                    data[side]=object;
                }
                return data;
            };
            const auto normalizedData=normalized(report.data);
            const auto json=QJsonDocument(normalizedData).toJson(QJsonDocument::Compact);
            if(level==0){
                baselineData=normalizedData;baselineDiff=report.diff;baselineBaseHash=report.baseHash;
                baselineOtherHash=report.otherHash;baselineDataJson=json;
            }else{
                QCOMPARE(json,baselineDataJson);
                QCOMPARE(report.diff,baselineDiff);
                QCOMPARE(report.baseHash,baselineBaseHash);
                QCOMPARE(report.otherHash,baselineOtherHash);
            }
            // Opening source/compare adds no project changes or transactions.
            QCOMPARE(w.documentBytes(),original);
            QCOMPARE(readFileBytes(path),original);
            QCOMPARE(w.documentRevision(),baseRev);
            QCOMPARE(w.runtimeCounters().transactions,baseCounters.transactions);
            QCOMPARE(w.runtimeCounters().saves,baseCounters.saves);
            QCOMPARE(w.runtimeCounters().solveStarts,baseCounters.solveStarts);
            QCOMPARE(w.documentDirty(),false);
            QVERIFY(!w.editingDepthTemporaryActive());
        }
        QVERIFY(!baselineData.isEmpty());
        // The fixture pair genuinely differs (capacity 1 vs 2 / objective), so
        // identical reports above are a real comparison rather than an empty diff.
        QVERIFY(baselineData.contains("baseline") && baselineData.contains("alternative"));
        QVERIFY(!baselineDiff.isEmpty());
        QCOMPARE(readFileBytes(path),original);
    }

    void editingDepthSliderGeometryAndAccessibility(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        auto path=settings.dir.filePath("slider-geometry.pfl");
        QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-00.pfl",path));
        PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
        w.resize(1320,820);w.show();QTest::qWait(30);
        auto *slider=w.findChild<EditingDepthSlider *>("editingDepthSlider");
        auto *current=w.findChild<QLabel *>("editingDepthCurrent");
        QVERIFY(slider && current && slider->isVisible());
        auto checkSpacing=[&](EditingDepthSlider *s,QVector<int> &ticks){
            ticks.clear();
            for(int level=0;level<=5;++level){
                const int x=s->tickX(level);
                QVERIFY2(x>=0 && x<s->width(),qPrintable(QString("tick %1 x=%2 width=%3").arg(level).arg(x).arg(s->width())));
                ticks<<x;
            }
            for(int level=1;level<6;++level)
                QVERIFY2(ticks[level]-ticks[level-1]>=10,
                         qPrintable(QString("ticks %1/%2 too close: %3/%4").arg(level-1).arg(level).arg(ticks[level-1]).arg(ticks[level])));
        };
        QVector<int> regularTicks;
        checkSpacing(slider,regularTicks);
        QCOMPARE(slider->accessibleName(),QString::fromUtf8("编辑深度"));
        QVERIFY2(slider->accessibleDescription().contains(QString::fromUtf8("逻辑计划")),
                 qPrintable(slider->accessibleDescription()));
        QVERIFY(current->accessibleName().contains(QString::fromUtf8("当前编辑深度")));
        QVERIFY(current->accessibleName().contains(QString::fromUtf8("逻辑计划")));
        // First and last ticks are hover-hit testable in a regular window.
        QSignalSpy hovered(slider,&EditingDepthSlider::hovered);
        const int y=slider->sliderArea().center().y();
        QTest::mouseMove(slider,QPoint(regularTicks.first(),y));QCoreApplication::processEvents();
        QCOMPARE(slider->hoveredValue(),0);
        QTest::mouseMove(slider,QPoint(regularTicks.last(),y));QCoreApplication::processEvents();
        QCOMPARE(slider->hoveredValue(),5);
        QVERIFY(hovered.count()>=2);
        QCOMPARE(int(w.currentEditingDepth()),1);
        // Keyboard reports the current mode through the same accessible text.
        slider->setFocus();
        QTest::keyClick(slider,Qt::Key_Home);QTest::qWait(10);
        QCOMPARE(int(w.currentEditingDepth()),0);
        QVERIFY(slider->accessibleDescription().contains(QString::fromUtf8("基础计划")));
        QVERIFY(current->accessibleName().contains(QString::fromUtf8("基础计划")));
        w.applyEditingDepthPreset(EditingDepth::L1);QTest::qWait(10);
        // Narrow window: compact entry remains reachable and opens a draggable popup.
        w.resize(1000,700);QTest::qWait(30);
        auto *compact=w.findChild<QToolButton *>("editingDepthCompact");
        QVERIFY(compact && compact->isVisible());
        QVERIFY(!slider->isVisibleTo(&w));
        QVERIFY2(compact->accessibleName().contains(QString::fromUtf8("当前编辑深度")) &&
                 compact->accessibleName().contains(QString::fromUtf8("打开六档滑条")),qPrintable(compact->accessibleName()));
        QVERIFY2(compact->text().contains(QString::fromUtf8("逻辑计划")),qPrintable(compact->text()));
        bool compactGeometryOk=false,popupLabelOk=false;
        const auto beforeApplies=w.runtimeCounters().depthApplies;
        QTimer::singleShot(0,[&]{
            auto *popup=qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if(!popup)return;
            auto *cs=popup->findChild<EditingDepthSlider *>("editingDepthCompactSlider");
            auto *label=popup->findChild<QLabel *>("editingDepthCompactCurrent");
            if(!cs || !label)return;
            QTest::qWait(20);
            QVector<int> ticks;
            for(int level=0;level<=5;++level)ticks<<cs->tickX(level);
            bool spaced=true;
            for(int level=0;level<=5;++level)spaced&=ticks[level]>=0 && ticks[level]<cs->width();
            for(int level=1;level<6;++level)spaced&=ticks[level]-ticks[level-1]>=10;
            compactGeometryOk=spaced;
            popupLabelOk=label->text().contains(QString::fromUtf8("逻辑计划")) &&
                cs->accessibleName()==QString::fromUtf8("编辑深度") &&
                cs->accessibleDescription().contains(QString::fromUtf8("逻辑计划"));
            const QPoint from(cs->tickX(1),cs->sliderArea().center().y());
            const QPoint to(cs->tickX(2),cs->sliderArea().center().y());
            QTest::mousePress(cs,Qt::LeftButton,Qt::NoModifier,from);
            QTest::mouseMove(cs,to);QCoreApplication::processEvents();
            QTest::mouseRelease(cs,Qt::LeftButton,Qt::NoModifier,to);
        });
        compact->click();QTest::qWait(40);
        QVERIFY(compactGeometryOk);
        QVERIFY(popupLabelOk);
        QCOMPARE(int(w.currentEditingDepth()),2);
        QCOMPARE(w.runtimeCounters().depthApplies,beforeApplies+1);
        QVERIFY(w.findChild<QToolButton *>("editingDepthCompact")->text().contains(QString::fromUtf8("时间计划")));
    }

    void formDisclosureRequirementDrafts(){
        using namespace pf::ui;
        QTemporaryDir dir;
        ProjectDocument doc;
        const auto path=dir.filePath("requirements-draft.pfl");
        const QByteArray initial="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nE1 type=equipment name=\"泵\"\nE2 type=equipment name=\"吊车\"\n"
            "[EVENTS]\nEV9 name=\"移交\" status=planned time=2026-11-03T08:00\n"
            "[TASKS]\nT1 name=\"甲\" duration=4h\n"
            "[REQUIREMENTS]\nT1 E1 demand=2 occupancy=start phase_minutes=60\n";
        QVERIFY(ProjectDocument::writeNewFile(path,initial).empty());
        QVERIFY(doc.open(path).empty());
        TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
        options.resources=*doc.snapshot()->model.availableResources;
        TaskDialog d(options,doc.snapshot()->model.tasks.first());
        d.show();QTest::qWait(10);
        auto *tabs=d.findChild<QTabWidget *>("taskCategories");
        tabs->setCurrentIndex(2);
        auto *table=d.findChild<QTableWidget *>("requirementTable");
        QCOMPARE(table->rowCount(),1);
        auto *modeBox=qobject_cast<QComboBox *>(table->cellWidget(0,2));
        auto *phase=qobject_cast<QSpinBox *>(table->cellWidget(0,3));
        auto *release=qobject_cast<QComboBox *>(table->cellWidget(0,4));
        QCOMPARE(modeBox->currentData().toString(),QString("start"));
        QCOMPARE(phase->value(),60);
        QVERIFY(!table->isColumnHidden(3));
        QVERIFY(table->isColumnHidden(4));
        // E1: start 60 -> full -> finish 15 -> start 60 -> finish 15 independently.
        modeBox->setCurrentIndex(modeBox->findData("full"));
        QVERIFY(phase->isHidden());
        QVERIFY(table->isColumnHidden(3));
        modeBox->setCurrentIndex(modeBox->findData("finish"));
        QVERIFY(!phase->isHidden() && phase->isEnabled());
        phase->setValue(15);
        modeBox->setCurrentIndex(modeBox->findData("start"));
        QCOMPARE(phase->value(),60);
        modeBox->setCurrentIndex(modeBox->findData("finish"));
        QVERIFY(!phase->isHidden());
        QCOMPARE(phase->value(),15);
        modeBox->setCurrentIndex(modeBox->findData("productive"));
        QVERIFY(phase->isHidden());
        modeBox->setCurrentIndex(modeBox->findData("start"));
        QCOMPARE(phase->value(),60);
        // E2: bind, until_release EV1 -> productive -> until_release restores EV1.
        auto *ops=d.findChild<QListWidget *>("operationalResources");
        for(int i=0;i<ops->count();++i)if(ops->item(i)->text().contains(QString::fromUtf8("吊车")))ops->item(i)->setCheckState(Qt::Checked);
        QCOMPARE(table->rowCount(),2);
        int rowE2=-1;
        for(int i=0;i<table->rowCount();++i)if(table->item(i,0)->text().contains("E2"))rowE2=i;
        QVERIFY(rowE2>=0);
        auto *mode2=qobject_cast<QComboBox *>(table->cellWidget(rowE2,2));
        auto *release2=qobject_cast<QComboBox *>(table->cellWidget(rowE2,4));
        auto *phase2=qobject_cast<QSpinBox *>(table->cellWidget(rowE2,3));
        mode2->setCurrentIndex(mode2->findData("until_release"));
        QVERIFY(!release2->isHidden() && !table->isColumnHidden(4));
        QVERIFY(phase2->isHidden());
        QCOMPARE(release2->count(),1);
        QCOMPARE(release2->itemData(0).toString(),QString("EV9"));
        release2->setCurrentIndex(0);
        // Rebuild table by toggling the other resource; E2 selection survives.
        int rowE1=-1;
        for(int i=0;i<table->rowCount();++i)if(table->item(i,0)->text().contains("E1"))rowE1=i;
        QVERIFY(rowE1>=0);
        for(int i=0;i<ops->count();++i)if(ops->item(i)->text().contains(QString::fromUtf8("泵")))ops->item(i)->setCheckState(Qt::Unchecked);
        QCOMPARE(table->rowCount(),1);
        for(int i=0;i<ops->count();++i)if(ops->item(i)->text().contains(QString::fromUtf8("泵")))ops->item(i)->setCheckState(Qt::Checked);
        QCOMPARE(table->rowCount(),2);
        // Add E2 again and confirm restored EV1.
        for(int i=0;i<ops->count();++i)if(ops->item(i)->text().contains(QString::fromUtf8("吊车")))ops->item(i)->setCheckState(Qt::Checked);
        QCOMPARE(table->rowCount(),2);
        rowE2=-1;
        for(int i=0;i<table->rowCount();++i)if(table->item(i,0)->text().contains("E2"))rowE2=i;
        QVERIFY(rowE2>=0);
        mode2=qobject_cast<QComboBox *>(table->cellWidget(rowE2,2));
        release2=qobject_cast<QComboBox *>(table->cellWidget(rowE2,4));
        QCOMPARE(mode2->currentData().toString(),QString("until_release"));
        QCOMPARE(release2->currentData().toString(),QString("EV9"));
        mode2->setCurrentIndex(mode2->findData("productive"));
        QVERIFY(release2->isHidden());
        mode2->setCurrentIndex(mode2->findData("until_release"));
        QCOMPARE(release2->currentData().toString(),QString("EV9"));
        // Mixed rows: one phase row + one release row shows both columns, while
        // each row hides its unrelated input.
        rowE1=-1;
        for(int i=0;i<table->rowCount();++i)if(table->item(i,0)->text().contains("E1"))rowE1=i;
        QVERIFY(rowE1>=0);
        auto *mode1=qobject_cast<QComboBox *>(table->cellWidget(rowE1,2));
        auto *phase1=qobject_cast<QSpinBox *>(table->cellWidget(rowE1,3));
        auto *release1=qobject_cast<QComboBox *>(table->cellWidget(rowE1,4));
        mode1->setCurrentIndex(mode1->findData("start"));
        QVERIFY(!table->isColumnHidden(3) && !table->isColumnHidden(4));
        QVERIFY(!phase1->isHidden() && release1->isHidden());
        QVERIFY(qobject_cast<QSpinBox *>(table->cellWidget(rowE2,3))->isHidden());
        QVERIFY(!qobject_cast<QComboBox *>(table->cellWidget(rowE2,4))->isHidden());
        QCOMPARE(qobject_cast<QComboBox *>(table->cellWidget(rowE2,2))->currentData().toString(),QString("until_release"));
        QCOMPARE(qobject_cast<QComboBox *>(table->cellWidget(rowE2,4))->currentData().toString(),QString("EV9"));
        // Commit: full replaces the old start 60 after explicit impact confirmation.
        mode1->setCurrentIndex(mode1->findData("full"));
        int commitCalls=0;
        const auto before=doc.bytes();
        d.commit=[&]{
            ++commitCalls;
            auto edited=d.task();edited.id=1;
            return doc.editTask(edited,d.resourceIds(),false,false,false,[&](const pf::text::Document &records){
                return d.relatedPlan(records,"T1");
            }).empty();
        };
        {
            ModalSteps steps("T01 cancel impact",[&](QDialog *box){
                auto *message=qobject_cast<QMessageBox *>(box);
                if(!message)return;
                QCOMPARE(message->objectName(),QString("requirementImpact"));
                QVERIFY(message->text().contains("phase_minutes=60"));
                message->button(QMessageBox::Cancel)->click();
            });
            d.findChild<QPushButton *>("saveTask")->click();
        }
        QCOMPARE(commitCalls,0);
        QCOMPARE(doc.bytes(),before);
        {
            ModalSteps steps("T01 accept impact",[&](QDialog *box){
                auto *message=qobject_cast<QMessageBox *>(box);
                if(!message)return;
                QCOMPARE(message->objectName(),QString("requirementImpact"));
                message->button(QMessageBox::Yes)->click();
            });
            d.findChild<QPushButton *>("saveTask")->click();
        }
        QCOMPARE(commitCalls,1);
        const auto after=doc.bytes();
        QVERIFY2(after.contains("T1 E1 demand=2 "),qPrintable(QString::fromUtf8(after)));
        QVERIFY2(after.contains("T1 E2 occupancy=until_release release=EV9"),
                 qPrintable(QString::fromUtf8(after)));
        QVERIFY(!after.contains("phase_minutes=60"));
        QVERIFY(!after.contains("occupancy=start"));
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),before);
    }

    void formDisclosureLocateAndValidation(){
        using namespace pf::ui;
        QTemporaryDir dir;
        ProjectDocument doc;
        const auto path=dir.filePath("locate-validation.pfl");
        const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nE1 type=equipment name=\"泵\"\nE2 type=equipment name=\"吊车\"\n"
            "S3 type=workface name=\"区\"\n"
            "[EVENTS]\nEV9 name=\"移交\" status=planned time=2026-11-03T08:00\n"
            "[TASKS]\nT1 name=\"甲\" duration=4h\n"
            "[MATERIALS]\nM1 name=\"钢材\" unit=t opening=10 opening_at=2026-11-02T08:00\n"
            "M2 name=\"木材\" unit=m opening=5 opening_at=2026-11-02T08:00\n"
            "[REQUIREMENTS]\nT1 E1 demand=1 occupancy=productive\n"
            "T1 E2 demand=2 occupancy=until_release release=EV9\n"
            "[MATERIAL_DEMANDS]\nT1 M1 quantity=2 unit=t\nT1 M2 quantity=3 unit=m\n"
            "[SPACE_CONDITIONS]\nT1 S3 closed=false\nT1 S3 accessible=true\n";
        QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
        QVERIFY(doc.open(path).empty());
        auto makeDialog=[&](Features features){
            TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
            options.features=features;
            options.resources=*doc.snapshot()->model.availableResources;
            return std::make_unique<TaskDialog>(options,doc.snapshot()->model.tasks.first());
        };
        // ---- T03: hidden L0 requirement page, diagnostic points to second row release editor ----
        {
            auto dialog=makeDialog(presetFeatures(EditingDepth::L0));
            dialog->show();QTest::qWait(10);
            pf::text::Diagnostic error;
            error.at.section="REQUIREMENTS";error.at.entity="T1";
            error.message="资源 2 定义或需求无效：release_event";
            dialog->focusError(error);
            QCoreApplication::processEvents();
            auto *tabs=dialog->findChild<QTabWidget *>("taskCategories");
            QCOMPARE(tabs->currentIndex(),2);
            QVERIFY(tabs->isTabVisible(2));
            auto *table=dialog->findChild<QTableWidget *>("requirementTable");
            QVERIFY(table->isVisible());
            QCOMPARE(table->currentRow(),1);
            QCOMPARE(table->currentColumn(),4);
            QVERIFY(table->currentRow()!=0);
            auto *release=qobject_cast<QComboBox *>(table->cellWidget(1,4));
            QVERIFY(release && release->isVisible());
            QCOMPARE(release->currentData().toString(),QString("EV9"));
            QVERIFY2(QApplication::focusWidget()==release || dialog->focusWidget()==release,
                     "focus should land on the second requirement release editor");
            // The dialog is still an L0 feature set; temporary reveal does not raise depth.
            QVERIFY(!dialog->findChild<QCheckBox *>("taskAdvanced")->isVisible());
            dialog->reject();
        }
        // ---- T03: editable mode missing release event stays open and focuses release box ----
        {
            const auto noEventPath=dir.filePath("no-event.pfl");
            ProjectDocument noEvent;
            QVERIFY(ProjectDocument::writeNewFile(noEventPath,
                "[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                "[RESOURCES]\nE1 type=equipment name=\"泵\"\n"
                "[TASKS]\nT1 name=\"甲\" duration=4h\n[REQUIREMENTS]\nT1 E1 demand=1 occupancy=productive\n").empty());
            QVERIFY(noEvent.open(noEventPath).empty());
            TaskDialog::Options options;options.document=&noEvent;options.dayStart=QTime(8,0);
            options.resources=*noEvent.snapshot()->model.availableResources;
            TaskDialog d(options,noEvent.snapshot()->model.tasks.first());
            d.show();QTest::qWait(10);
            auto *tabs=d.findChild<QTabWidget *>("taskCategories");
            tabs->setCurrentIndex(2);
            auto *table=d.findChild<QTableWidget *>("requirementTable");
            auto *mode=qobject_cast<QComboBox *>(table->cellWidget(0,2));
            mode->setCurrentIndex(mode->findData("until_release"));
            auto *release=qobject_cast<QComboBox *>(table->cellWidget(0,4));
            int calls=0;d.commit=[&]{++calls;return true;};
            d.findChild<QPushButton *>("saveTask")->click();
            QCOMPARE(calls,0);
            QVERIFY(release->isVisible());
            QCoreApplication::processEvents();
            QVERIFY2(QApplication::focusWidget()==release || d.focusWidget()==release,
                     qPrintable(QApplication::focusWidget()?QApplication::focusWidget()->objectName():"null"));
            auto *notice=d.findChild<QLabel *>("summaryTempNotice");
            QVERIFY(notice && notice->text().contains(QString::fromUtf8("释放事件")));
            d.reject();
        }
        // ---- T04: material filter hidden target, deleted target, duplicate space keys ----
        {
            auto dialog=makeDialog(presetFeatures(EditingDepth::L5));
            dialog->show();QTest::qWait(10);
            auto *tabs=dialog->findChild<QTabWidget *>("taskCategories");
            tabs->setCurrentIndex(5);
            auto *search=dialog->findChild<QLineEdit *>("materialSearch");
            auto *tree=dialog->findChild<QTreeWidget *>("materialDemandTree");
            search->setText(QString::fromUtf8("钢材"));
            QCOMPARE(tree->topLevelItemCount(),2);
            QVERIFY(tree->topLevelItem(1)->isHidden());
            SummaryNavigationItem link;
            link.label=QStringLiteral("材料 M2");link.category="materials";
            link.field="materialDemandTree";link.rowKey="M2";link.inForm=true;
            dialog->setConditionItems({link});
            QCoreApplication::processEvents();
            QPushButton *button=nullptr;
            for(auto *candidate:dialog->findChildren<QPushButton *>())
                if(candidate->property("inForm").toBool() && candidate->property("rowKey").toString()=="M2"){button=candidate;break;}
            QVERIFY(button);
            button->click();
            QCoreApplication::processEvents();
            QVERIFY(search->text().isEmpty());
            QVERIFY(tree->currentItem() && tree->currentItem()->data(0,Qt::UserRole).toString()=="M2" && !tree->currentItem()->isHidden());
            tabs->setCurrentIndex(0);QCoreApplication::processEvents();
            QCOMPARE(search->text(),QString::fromUtf8("钢材"));
            // Deleted / missing target reports and does not guess a row.
            SummaryNavigationItem gone=link;gone.rowKey="M9";
            dialog->setConditionItems({gone});QCoreApplication::processEvents();
            QPushButton *goneButton=nullptr;
            for(auto *candidate:dialog->findChildren<QPushButton *>())
                if(candidate->property("inForm").toBool() && candidate->property("rowKey").toString()=="M9"){goneButton=candidate;break;}
            QVERIFY(goneButton);
            goneButton->click();QCoreApplication::processEvents();
            QCOMPARE(tabs->currentIndex(),5);
            QVERIFY(!tree->currentItem());
            auto *notice=dialog->findChild<QLabel *>("summaryTempNotice");
            QVERIFY(notice && notice->text().contains(QString::fromUtf8("无法定位材料需求")));
            // Duplicate space conditions for the same resource use stable record keys.
            tabs->setCurrentIndex(3);
            auto *conditions=dialog->findChild<QTreeWidget *>("conditionTree");
            QCOMPARE(conditions->topLevelItemCount(),2);
            const auto key0=conditions->topLevelItem(0)->data(0,Qt::UserRole+1).toString();
            const auto key1=conditions->topLevelItem(1)->data(0,Qt::UserRole+1).toString();
            QVERIFY(!key0.isEmpty() && !key1.isEmpty() && key0!=key1);
            SummaryNavigationItem first,second;
            first.category="spatial";first.field="conditionTree";first.rowKey=key0;first.inForm=true;
            second=first;second.rowKey=key1;
            dialog->setConditionItems({first});QCoreApplication::processEvents();
            QPushButton *firstButton=nullptr;
            for(auto *candidate:dialog->findChildren<QPushButton *>())
                if(candidate->property("inForm").toBool() && candidate->property("rowKey").toString()==key0){firstButton=candidate;break;}
            QVERIFY(firstButton);firstButton->click();QCoreApplication::processEvents();
            QCOMPARE(conditions->currentItem(),conditions->topLevelItem(0));
            dialog->setConditionItems({second});QCoreApplication::processEvents();
            QPushButton *secondButton=nullptr;
            for(auto *candidate:dialog->findChildren<QPushButton *>())
                if(candidate->property("inForm").toBool() && candidate->property("rowKey").toString()==key1){secondButton=candidate;break;}
            QVERIFY(secondButton);secondButton->click();QCoreApplication::processEvents();
            QCOMPARE(conditions->currentItem(),conditions->topLevelItem(1));
            // Missing row key for duplicate resource reports ambiguity instead of first row.
            SummaryNavigationItem ambiguous;
            ambiguous.category="spatial";ambiguous.field="conditionTree";ambiguous.rowKey="S3";ambiguous.inForm=true;
            dialog->setConditionItems({ambiguous});QCoreApplication::processEvents();
            QPushButton *ambiguousButton=nullptr;
            for(auto *candidate:dialog->findChildren<QPushButton *>())
                if(candidate->property("inForm").toBool() && candidate->property("rowKey").toString()=="S3"){ambiguousButton=candidate;break;}
            QVERIFY(ambiguousButton);ambiguousButton->click();QCoreApplication::processEvents();
            QVERIFY(!conditions->currentItem());
            QVERIFY(notice->text().contains(QString::fromUtf8("无法唯一定位")));
            dialog->reject();
        }
        // ---- T04/T06: production validation distinguishes empty/invalid fields ----
        {
            auto dialog=makeDialog(presetFeatures(EditingDepth::L0));
            dialog->show();QTest::qWait(10);
            auto *mode=dialog->findChild<QComboBox *>("taskMode");
            auto *quantity=dialog->findChild<QLineEdit *>("taskQuantity");
            auto *unit=dialog->findChild<QLineEdit *>("taskUnit");
            auto *productivity=dialog->findChild<QLineEdit *>("taskProductivity");
            auto *forecast=dialog->findChild<QLabel *>("taskForecast");
            auto *period=dialog->findChild<QComboBox *>("productionPeriod");
            QVERIFY(dialog->findChild<QLineEdit *>("taskProductivity")->isHidden());
            mode->setCurrentIndex(mode->findData("estimate"));
            dialog->findChild<QTabWidget *>("taskCategories")->setCurrentIndex(1);
            QVERIFY(quantity->isVisible() && unit->isVisible() && productivity->isVisible());
            quantity->setText("200");unit->setText("");productivity->setText("40");period->setCurrentIndex(1);
            int calls=0;dialog->commit=[&]{++calls;return true;};
            dialog->findChild<QPushButton *>("saveTask")->click();
            QCOMPARE(calls,0);
            QCoreApplication::processEvents();
            QVERIFY2(QApplication::focusWidget()==unit || dialog->focusWidget()==unit,
                     "empty estimate unit should focus the unit editor");
            QVERIFY(forecast->text().contains(QString::fromUtf8("单位")));
            unit->setText(QString::fromUtf8("m²"));productivity->setText("abc");
            dialog->findChild<QPushButton *>("saveTask")->click();
            QCOMPARE(calls,0);
            QCoreApplication::processEvents();
            QVERIFY2(QApplication::focusWidget()==productivity || dialog->focusWidget()==productivity,
                     "invalid estimate productivity should focus the productivity editor");
            QVERIFY(forecast->text().contains(QString::fromUtf8("产量")));
            quantity->setText("");productivity->setText("40");
            dialog->findChild<QPushButton *>("saveTask")->click();
            QCOMPARE(calls,0);
            QCoreApplication::processEvents();
            QVERIFY(QApplication::focusWidget()==quantity || dialog->focusWidget()==quantity);
            quantity->setText("200");
            dialog->reject();
        }
    }

    void formDisclosureGenericAndResourceForms(){
        using namespace pf::ui;
        using namespace pf::ui::forms;
        QTemporaryDir dir;
        ProjectDocument doc;
        const auto path=dir.filePath("generic-forms.pfl");
        const QByteArray initial="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nE5 type=equipment name=\"旧泵\"\n[TASKS]\nT1 name=\"甲\" duration=4h\n";
        QVERIFY(ProjectDocument::writeNewFile(path,initial).empty());
        QVERIFY(doc.open(path).empty());
        BusinessContext context;
        context.allowedResourceTypes={"crew","equipment"};
        context.defaultResourceType="equipment";
        context.createResourceType="equipment";
        int formVisits=0;
        QString firstSkills,firstSkillsAfterSwitch;
        bool skillsHiddenWhenEquipment=false,typeHasOnlyAllowed=false;
        const auto revBefore=doc.revision();
        {
            ModalSteps steps("T05 resource rebase",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->button(QMessageBox::Ok)->click();return;}
                auto *name=d->findChild<QLineEdit *>("name");
                QVERIFY(name);
                ++formVisits;
                auto *type=d->findChild<QComboBox *>("type");
                auto *skills=d->findChild<QLineEdit *>("skills");
                auto *capacity=d->findChild<QLineEdit *>("capacity");
                QVERIFY(type && skills && capacity);
                if(formVisits==1){
                    QCOMPARE(type->currentData().toString(),QString("equipment"));
                    QCOMPARE(type->count(),2);
                    typeHasOnlyAllowed=true;
                    name->setText(QString::fromUtf8("临时班组"));
                    type->setCurrentIndex(type->findData("crew"));
                    QVERIFY(skills->isVisible());
                    skills->setText(QString::fromUtf8("杂工"));
                    firstSkills=skills->text();
                    capacity->setText("-1");
                    d->accept();
                }else{
                    // After failed submit the controls keep their draft; category changes back
                    // and hidden crew-only fields must not leak into the equipment record.
                    QCOMPARE(name->text(),QString::fromUtf8("临时班组"));
                    QCOMPARE(type->currentData().toString(),QString("crew"));
                    firstSkillsAfterSwitch=skills->text();
                    type->setCurrentIndex(type->findData("equipment"));
                    skillsHiddenWhenEquipment=!skills->isVisible();
                    capacity->setText("0");
                    d->accept();
                }
            });
            editBusiness(nullptr,doc,"RESOURCES",{},nullptr,{},false,false,false,context);
        }
        QVERIFY(typeHasOnlyAllowed);
        QCOMPARE(formVisits,2);
        QCOMPARE(firstSkills,QString::fromUtf8("杂工"));
        QCOMPARE(firstSkillsAfterSwitch,QString::fromUtf8("杂工"));
        QVERIFY(skillsHiddenWhenEquipment);
        QCOMPARE(doc.revision(),revBefore+1);
        QCOMPARE(doc.undoDepth(),1);
        const auto saved=doc.records();
        const pf::text::Record *created=nullptr;
        for(const auto &r:saved)if(r.at.section=="RESOURCES" && r.at.entity!="E5")created=&r;
        QVERIFY(created);
        QCOMPARE(created->at.entity,QString("E1"));
        QCOMPARE(value(*created,"type"),QString("equipment"));
        QCOMPARE(value(*created,"name"),QString::fromUtf8("临时班组"));
        QCOMPARE(value(*created,"capacity"),QString("0"));
        QVERIFY(!created->fields.contains("skills"));
        QVERIFY(!created->fields.contains("crew_demand"));
        QVERIFY(doc.undo());QCOMPARE(doc.bytes(),initial);
        // Crew-only context never preselects equipment.
        {
            BusinessContext crewOnly;
            crewOnly.allowedResourceTypes={"crew"};
            bool crewSelected=false,onlyCrew=false;
            QTimer::singleShot(0,[&]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if(!form)return;
                auto *type=form->findChild<QComboBox *>("type");
                if(type){crewSelected=type->currentData().toString()=="crew" && type->count()==1;onlyCrew=true;}
                form->reject();
            });
            editBusiness(nullptr,doc,"RESOURCES",{},nullptr,{},false,false,false,crewOnly);
            QVERIFY(crewSelected&&onlyCrew);
        }
        // Existing resource type is displayed read-only, not as an editable combo.
        {
            std::optional<pf::text::Record> existing;
            for(const auto &r:doc.records())if(r.at.section=="RESOURCES"&&r.at.entity=="E5")existing=r;
            QVERIFY(existing);
            bool labelOnly=false;
            QTimer::singleShot(0,[&]{
                auto *form=qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if(!form)return;
                labelOnly=form->findChild<QComboBox *>("type")==nullptr;
                form->reject();
            });
            editBusiness(nullptr,doc,"RESOURCES",existing,nullptr,{},false,false,false,context);
            QVERIFY(labelOnly);
        }
        // Stale revision is rejected and keeps only the external edit.
        {
            const auto beforeStale=doc.bytes();
            int visits=0;
            ModalSteps steps("T05 stale",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    QVERIFY(box->text().contains(QString::fromUtf8("未打开")) || box->text().contains(QString::fromUtf8("变化"))
                            || box->text().contains(QString::fromUtf8("已有")) || !box->text().isEmpty());
                    box->button(QMessageBox::Ok)->click();return;
                }
                auto *name=d->findChild<QLineEdit *>("name");
                if(!name)return;
                ++visits;
                if(visits==1){
                    name->setText(QString::fromUtf8("陈旧设备"));
                    QVERIFY(doc.replaceText(doc.revision(),doc.bytes()+"# external edit\n").empty());
                    d->accept();
                }else d->reject();
            });
            editBusiness(nullptr,doc,"RESOURCES",{},nullptr,{},false,false,false,context);
            QVERIFY(visits>=1);
            QCOMPARE(doc.bytes(),beforeStale+"# external edit\n");
            QVERIFY(!doc.bytes().contains(QString::fromUtf8("陈旧设备").toUtf8()));
        }
    }

    void formDisclosureModuleGating(){
        using namespace pf::ui;
        QTemporaryDir dir;
        ProjectDocument doc;
        const auto path=dir.filePath("modules.pfl");
        const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nE1 type=equipment name=\"泵\"\nS2 type=workface name=\"区\"\nR3 type=access name=\"通道\"\n"
            "[TASKS]\nT1 name=\"甲\" duration=4h\n"
            "[REQUIREMENTS]\nT1 E1 demand=1 occupancy=productive\nT1 R3 demand=1 occupancy=full\n";
        QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
        QVERIFY(doc.open(path).empty());
        auto dialogFor=[&](Features extra){
            TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
            options.features=presetFeatures(EditingDepth::L0)|extra;
            options.resources=*doc.snapshot()->model.availableResources;
            return std::make_unique<TaskDialog>(options,doc.snapshot()->model.tasks.first());
        };
        // Only phase occupancy: bound requirement table editable, no condition/effect/transport.
        {
            auto d=dialogFor(Feature::PhaseOccupancy);
            d->show();QTest::qWait(10);
            auto *tabs=d->findChild<QTabWidget *>("taskCategories");
            QVERIFY(tabs->isTabVisible(2) && tabs->isTabVisible(3));
            QVERIFY(!d->findChild<QTreeWidget *>("conditionTree")->isVisible());
            QVERIFY(!d->findChild<QTreeWidget *>("effectTree")->isVisible());
            QVERIFY(!d->findChild<QComboBox *>("spatialOccupancy")->isVisible());
            QVERIFY(!d->findChild<QDoubleSpinBox *>("trafficReduction")->isVisible());
            tabs->setCurrentIndex(2);
            QApplication::processEvents();
            auto *requirements=d->findChild<QTableWidget *>("requirementTable");
            QVERIFY(requirements->isVisible());
            QVERIFY(!d->findChild<QListWidget *>("operationalResources")->isVisible());
            QVERIFY(!d->findChild<QPushButton *>("inlineAddResource"));
            tabs->setCurrentIndex(3);QApplication::processEvents();
            auto *hint=d->findChild<QLabel *>("spaceModuleHint");
            QVERIFY(hint && hint->isVisible());
            QVERIFY(hint->text().contains(QString::fromUtf8("阶段占用")));
            d->reject();
        }
        // Only space state: conditions and effects visible, transport and spaces list hidden.
        {
            auto d=dialogFor(Feature::SpaceState);
            d->show();QTest::qWait(10);
            auto *tabs=d->findChild<QTabWidget *>("taskCategories");
            QVERIFY(tabs->isTabVisible(3));
            QVERIFY(!tabs->isTabVisible(2));
            tabs->setCurrentIndex(3);QApplication::processEvents();
            QVERIFY(d->findChild<QTreeWidget *>("conditionTree")->isVisible());
            QVERIFY(d->findChild<QTreeWidget *>("effectTree")->isVisible());
            QVERIFY(!d->findChild<QListWidget *>("spatialResources")->isVisible());
            QVERIFY(!d->findChild<QComboBox *>("spatialOccupancy")->isVisible());
            QVERIFY(!d->findChild<QComboBox *>("spatialOccupancy")->isVisible());
            d->reject();
        }
        // Only transport path: access impact shows for selected access resource; reduce only.
        {
            auto d=dialogFor(Feature::TransportPath);
            d->show();QTest::qWait(10);
            auto *tabs=d->findChild<QTabWidget *>("taskCategories");
            QVERIFY(tabs->isTabVisible(3));
            QVERIFY(!tabs->isTabVisible(2));
            tabs->setCurrentIndex(3);QApplication::processEvents();
            QVERIFY(!d->findChild<QTreeWidget *>("conditionTree")->isVisible());
            QVERIFY(!d->findChild<QTreeWidget *>("effectTree")->isVisible());
            auto *occupancy=d->findChild<QComboBox *>("spatialOccupancy");
            auto *traffic=d->findChild<QDoubleSpinBox *>("trafficReduction");
            // Allowed by the module but no access resource selected: visible,
            // disabled, with a readable prerequisite reason.
            auto *spatial=d->findChild<QListWidget *>("spatialResources");
            for(int i=0;i<spatial->count();++i)spatial->item(i)->setCheckState(Qt::Unchecked);
            QCoreApplication::processEvents();
            QVERIFY(occupancy->isVisible());
            QVERIFY(!occupancy->isEnabled());
            auto *spaceHint=d->findChild<QLabel *>("spaceModuleHint");
            QVERIFY(spaceHint && spaceHint->isVisible() && spaceHint->text().contains(QString::fromUtf8("请先选择通道资源")));
            for(int i=0;i<spatial->count();++i)if(spatial->item(i)->data(Qt::UserRole+2).toString()=="access")
                spatial->item(i)->setCheckState(Qt::Checked);
            QCoreApplication::processEvents();
            QVERIFY(occupancy->isEnabled());
            occupancy->setCurrentIndex(occupancy->findData("normal"));
            QVERIFY(occupancy->isVisible());
            QVERIFY(!traffic->isVisible());
            occupancy->setCurrentIndex(occupancy->findData("close"));
            QVERIFY(!traffic->isVisible());
            occupancy->setCurrentIndex(occupancy->findData("reduce"));
            QVERIFY(traffic->isVisible());
            traffic->setValue(0.35);
            occupancy->setCurrentIndex(occupancy->findData("normal"));
            QVERIFY(!traffic->isVisible());
            occupancy->setCurrentIndex(occupancy->findData("close"));
            occupancy->setCurrentIndex(occupancy->findData("reduce"));
            QVERIFY(traffic->isVisible());
            QVERIFY(qAbs(traffic->value()-0.35)<1e-9);
            d->reject();
        }
        // Workface only: spaces list visible, rules and traffic hidden.
        {
            auto d=dialogFor(Feature::WorkfaceCapacity);
            d->show();QTest::qWait(10);
            auto *tabs=d->findChild<QTabWidget *>("taskCategories");
            QVERIFY(tabs->isTabVisible(3));
            tabs->setCurrentIndex(3);QApplication::processEvents();
            QVERIFY(d->findChild<QListWidget *>("spatialResources")->isVisible());
            QVERIFY(!d->findChild<QTreeWidget *>("conditionTree")->isVisible());
            QVERIFY(!d->findChild<QComboBox *>("spatialOccupancy")->isVisible());
            d->reject();
        }
    }

    void formDisclosureActualAndDelivery(){
        using namespace pf::ui;
        using namespace pf::ui::forms;
        QTemporaryDir dir;
        ProjectDocument doc;
        const auto path=dir.filePath("actual-delivery.pfl");
        const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00 data_date=2026-11-04\n"
            "[RESOURCES]\nC1 type=crew name=\"班组\" skills=杂工\n"
            "[EVENTS]\nEV9 name=\"供货\" status=planned time=2026-11-04T08:00\n"
            "[TASKS]\nT1 name=\"甲\" duration=4h\n"
            "[MATERIALS]\nM1 name=\"钢材\" unit=t opening=10 opening_at=2026-11-02T08:00\n"
            "M2 name=\"木板\" unit=m opening=5 opening_at=2026-11-02T08:00\n";
        QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
        QVERIFY(doc.open(path).empty());
        // ---- T10 task actual state disclosure ----
        {
            TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
            options.resources=*doc.snapshot()->model.availableResources;
            TaskDialog d(options,doc.snapshot()->model.tasks.first());
            d.show();QTest::qWait(10);
            auto *tabs=d.findChild<QTabWidget *>("taskCategories");
            tabs->setCurrentIndex(6);QApplication::processEvents();
            auto *status=d.findChild<QComboBox *>("actualStatus");
            auto *startCheck=d.findChild<QCheckBox *>("actualStartEnabled");
            auto *startEdit=d.findChild<QDateTimeEdit *>("actualStart");
            auto *finishCheck=d.findChild<QCheckBox *>("actualFinishEnabled");
            auto *finishEdit=d.findChild<QDateTimeEdit *>("actualFinish");
            auto *resumeCheck=d.findChild<QCheckBox *>("actualResumeEnabled");
            auto *resumeEdit=d.findChild<QDateTimeEdit *>("actualResume");
            auto *completed=d.findChild<QLineEdit *>("actualCompleted");
            auto *remaining=d.findChild<QLineEdit *>("actualRemaining");
            auto *workTable=d.findChild<QTableWidget *>("actualWorkTable");
            auto *addWork=d.findChild<QPushButton *>("addActualWork");
            auto *notice=d.findChild<QLabel *>("actualValidationNotice");
            auto *restore=d.findChild<QPushButton *>("actualRestoreStatus");
            QVERIFY(status&&startCheck&&startEdit&&finishCheck&&finishEdit&&resumeCheck&&resumeEdit);
            QVERIFY(completed&&remaining&&workTable&&addWork&&notice&&restore);
            auto valid=[&]{return notice->text().isEmpty() || notice->isHidden();};
            // unknown: blank time/progress/tables stay hidden.
            QVERIFY(!startCheck->isVisible() && !finishCheck->isVisible() && !resumeCheck->isVisible());
            QVERIFY(!completed->isVisible() && !remaining->isVisible());
            QVERIFY(!workTable->isVisible() && !addWork->isVisible());
            QVERIFY(valid());
            // in_progress: actual start required; empty/invalid remaining explicit.
            status->setCurrentIndex(status->findData("in_progress"));
            QApplication::processEvents();
            QVERIFY(startCheck->isVisible() && !finishCheck->isVisible());
            QVERIFY(completed->isVisible() && remaining->isVisible());
            QVERIFY(!workTable->isVisible() && addWork->isVisible());
            QVERIFY(!valid());
            int commits=0;d.commit=[&]{++commits;return true;};
            d.findChild<QPushButton *>("saveTask")->click();
            QCOMPARE(commits,0);
            startCheck->setChecked(true);
            startEdit->setDateTime(pf::civil(QDate(2026,11,3),QTime(8,0)));
            remaining->setText("0");QApplication::processEvents();
            QVERIFY(!valid());
            remaining->setText("abc");QApplication::processEvents();
            QVERIFY(!valid());
            remaining->setText("120");QApplication::processEvents();
            QVERIFY(valid());
            completed->setText("0");QApplication::processEvents();
            QVERIFY(valid());
            // Out-of-bound actual time is rejected by instant validation.
            startEdit->setDateTime(pf::civil(QDate(2026,11,5),QTime(8,0)));QApplication::processEvents();
            QVERIFY(!valid() && notice->text().contains(QString::fromUtf8("基准")));
            startEdit->setDateTime(pf::civil(QDate(2026,11,3),QTime(8,0)));QApplication::processEvents();
            QVERIFY(valid());
            // suspended: optional resume cannot precede start.
            status->setCurrentIndex(status->findData("suspended"));QApplication::processEvents();
            QVERIFY(resumeCheck->isVisible() && finishCheck->isVisible()==false);
            resumeCheck->setChecked(true);
            resumeEdit->setDateTime(pf::civil(QDate(2026,11,3),QTime(7,0)));QApplication::processEvents();
            QVERIFY(!valid() && notice->text().contains(QString::fromUtf8("复工")));
            resumeEdit->setDateTime(pf::civil(QDate(2026,11,4),QTime(8,0)));QApplication::processEvents();
            QVERIFY(valid());
            // completed: finish required and not earlier than start; remaining conflicts.
            status->setCurrentIndex(status->findData("completed"));QApplication::processEvents();
            QVERIFY(finishCheck->isVisible());
            finishCheck->setChecked(true);
            finishEdit->setDateTime(pf::civil(QDate(2026,11,3),QTime(9,0)));QApplication::processEvents();
            QVERIFY(!valid()); // resume still checked conflicts with completed
            resumeCheck->setChecked(false);QApplication::processEvents();
            QVERIFY(!valid()); // remaining still set conflicts
            remaining->clear();QApplication::processEvents();
            QVERIFY(valid());
            finishEdit->setDateTime(pf::civil(QDate(2026,11,3),QTime(7,0)));QApplication::processEvents();
            QVERIFY(!valid() && notice->text().contains(QString::fromUtf8("早于")));
            finishEdit->setDateTime(pf::civil(QDate(2026,11,3),QTime(9,0)));QApplication::processEvents();
            QVERIFY(valid());
            // cancelled: existing start history allowed; finish/resume/remaining conflicts.
            status->setCurrentIndex(status->findData("cancelled"));QApplication::processEvents();
            QVERIFY(!valid());
            finishCheck->setChecked(false);QApplication::processEvents();
            QVERIFY(valid()); // start history preserved while cancelled
            QVERIFY(startCheck->isVisible() && startCheck->isChecked());
            QVERIFY(restore->isHidden());
            const auto changes=d.relatedPlan(doc.records(),"T1");
            const auto it=std::find_if(changes.cbegin(),changes.cend(),[](const ProjectDocument::Change &c){
                return c.after && c.after->at.section=="ACTUALS";
            });
            QVERIFY(it!=changes.cend());
            QCOMPARE(value(*it->after,"status"),QString("cancelled"));
            QVERIFY(value(*it->after,"start").startsWith("2026-11-03T08:00"));
            // Conflict state exposes restore entry and blocks commit until resolved.
            startEdit->setDateTime(pf::civil(QDate(2026,11,3),QTime(8,0)));QApplication::processEvents();
            status->setCurrentIndex(status->findData("not_started"));QApplication::processEvents();
            QVERIFY(!valid());
            QVERIFY(restore->isVisible());
            restore->click();QApplication::processEvents();
            QCOMPARE(status->currentData().toString(),QString("unknown"));
            QVERIFY(!valid()); // draft conflict remains until explicitly resolved
            startCheck->setChecked(false);
            completed->clear();QApplication::processEvents();
            QVERIFY(valid());
            d.reject();
        }
        // ---- T11 delivery three states, basis exclusivity and boundary ----
        const auto setDeliveryFields=[&](QDialog *d,const QString &material,const QString &qty){
            auto *m=d->findChild<QComboBox *>(QString("@id"));
            auto *q=d->findChild<QLineEdit *>("quantity");
            QVERIFY(m&&q);
            m->setCurrentIndex(m->findData(material));
            q->setText(qty);
        };
        {
            int visits=0;
            ModalSteps steps("T11 pending",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->button(QMessageBox::Ok)->click();return;}
                auto *status=d->findChild<QComboBox *>("status");
                auto *timeEnable=d->findChild<QCheckBox *>("timeEnabled");
                auto *source=d->findChild<QComboBox *>("source");
                auto *unit=d->findChild<QLineEdit *>("unit");
                QVERIFY(status&&timeEnable&&source&&unit);
                ++visits;
                if(visits>1){d->reject();return;}
                QCOMPARE(status->currentData().toString(),QString("pending"));
                QVERIFY(!timeEnable->isVisible());
                QVERIFY(source->isVisible());
                setDeliveryFields(d,"M1","2");
                QCOMPARE(unit->text(),QString("t"));
                d->accept();
            });
            editBusiness(nullptr,doc,"DELIVERIES",{});
            QCOMPARE(visits,1);
        }
        auto delivery=[&]()->const pf::text::Record *{
            for(const auto &r:doc.records())if(r.at.section=="DELIVERIES")return &r;
            return nullptr;
        };
        {
            const auto *pending=delivery();QVERIFY(pending);
            QCOMPARE(pending->at.entity,QString("M1"));
            QCOMPARE(value(*pending,"quantity"),QString("2"));
            QCOMPARE(value(*pending,"status"),QString("pending"));
            QCOMPARE(value(*pending,"unit"),QString("t"));
            QVERIFY(!pending->fields.contains("time") && !pending->fields.contains("source"));
        }
        // expected via time, then via source event; exactly one branch persisted.
        for(int mode=0;mode<2;++mode){
            std::optional<pf::text::Record> old;
            for(const auto &r:doc.records())if(r.at.section=="DELIVERIES")old=r;
            QVERIFY(old);
            ModalSteps steps(mode?"T11 expected source":"T11 expected time",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->button(QMessageBox::Ok)->click();return;}
                auto *status=d->findChild<QComboBox *>("status");
                auto *basis=d->findChild<QComboBox *>("deliveryTimeBasis");
                auto *timeEnable=d->findChild<QCheckBox *>("timeEnabled");
                auto *time=d->findChild<QDateTimeEdit *>("time");
                auto *source=d->findChild<QComboBox *>("source");
                auto *ok=d->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
                QVERIFY(status&&basis&&timeEnable&&time&&source&&ok);
                status->setCurrentIndex(status->findData("expected"));QApplication::processEvents();
                QVERIFY(basis->isVisible());
                QCOMPARE(basis->currentData().toString(),QString("time"));
                basis->setCurrentIndex(basis->findData(mode==0?"time":"source"));QApplication::processEvents();
                if(mode==0){
                    QVERIFY(timeEnable->isVisible() && !source->isVisible());
                    QVERIFY(!ok->isEnabled());
                    timeEnable->setChecked(true);
                    time->setDateTime(pf::civil(QDate(2026,11,4),QTime(8,0)));QApplication::processEvents();
                    QVERIFY(ok->isEnabled());
                }else{
                    QVERIFY(!timeEnable->isVisible() && source->isVisible());
                    QVERIFY(!ok->isEnabled());
                    source->setCurrentIndex(source->findData("EV9"));QApplication::processEvents();
                    QVERIFY(ok->isEnabled());
                }
                d->accept();
            });
            editBusiness(nullptr,doc,"DELIVERIES",old);
            const auto *expected=delivery();QVERIFY(expected);
            QCOMPARE(value(*expected,"status"),QString("expected"));
            if(mode==0){
                QCOMPARE(value(*expected,"time"),QString("2026-11-04T08:00"));
                QVERIFY(!expected->fields.contains("source"));
            }else{
                QCOMPARE(value(*expected,"source"),QString("EV9"));
                QVERIFY(!expected->fields.contains("time"));
            }
        }
        // received requires actual time within boundary, retains source.
        {
            std::optional<pf::text::Record> old;
            for(const auto &r:doc.records())if(r.at.section=="DELIVERIES")old=r;
            QVERIFY(old);
            bool lateRejected=false,okEnabled=false;
            ModalSteps steps("T11 received",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    if(box->objectName()=="receiptPreview"){box->button(QMessageBox::Ok)->click();return;}
                    box->button(QMessageBox::Ok)->click();return;
                }
                auto *status=d->findChild<QComboBox *>("status");
                auto *timeEnable=d->findChild<QCheckBox *>("timeEnabled");
                auto *time=d->findChild<QDateTimeEdit *>("time");
                auto *notice=d->findChild<QLabel *>();
                auto *ok=d->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
                QVERIFY(status&&timeEnable&&time&&ok);
                status->setCurrentIndex(status->findData("received"));QApplication::processEvents();
                QVERIFY(timeEnable->isVisible());
                QVERIFY(!ok->isEnabled());
                timeEnable->setChecked(true);
                time->setDateTime(pf::civil(QDate(2026,11,4),QTime(9,0)));QApplication::processEvents();
                lateRejected=!ok->isEnabled();
                time->setDateTime(pf::civil(QDate(2026,11,4),QTime(7,0)));QApplication::processEvents();
                okEnabled=ok->isEnabled();
                Q_UNUSED(notice);
                d->accept();
            });
            editBusiness(nullptr,doc,"DELIVERIES",old);
            QVERIFY(lateRejected && okEnabled);
            const auto *received=delivery();QVERIFY(received);
            QCOMPARE(value(*received,"status"),QString("received"));
            QCOMPARE(value(*received,"source"),QString("EV9"));
            QCOMPARE(value(*received,"time"),QString("2026-11-04T07:00"));
        }
        // Material demand unit follows master data; manual conflict prompts and restores.
        {
            ModalSteps steps("T11 material unit",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->button(QMessageBox::Ok)->click();return;}
                auto *material=d->findChild<QComboBox *>(QString("@material"));
                auto *unit=d->findChild<QLineEdit *>("unit");
                auto *qty=d->findChild<QLineEdit *>("quantity");
                auto *notice=d->findChild<QLabel *>("materialUnitNotice");
                auto *restore=d->findChild<QPushButton *>("restoreMaterialUnit");
                QVERIFY(material&&unit&&qty&&notice&&restore);
                material->setCurrentIndex(material->findData("M1"));QApplication::processEvents();
                QCOMPARE(unit->text(),QString("t"));
                material->setCurrentIndex(material->findData("M2"));QApplication::processEvents();
                QCOMPARE(unit->text(),QString("m"));
                unit->setText(QString::fromUtf8("件"));QApplication::processEvents();
                QVERIFY(notice->isVisible() && restore->isVisible());
                material->setCurrentIndex(material->findData("M1"));QApplication::processEvents();
                QCOMPARE(unit->text(),QString::fromUtf8("件")); // manual value is not silently overwritten
                QVERIFY(notice->isVisible() && notice->text().contains(QString("t")));
                restore->click();QApplication::processEvents();
                QCOMPARE(unit->text(),QString("t"));
                QVERIFY(notice->isHidden() && restore->isHidden());
                qty->setText("4");
                d->accept();
            });
            editBusiness(nullptr,doc,"MATERIAL_DEMANDS",{},nullptr,"T1");
            QVERIFY(doc.bytes().contains("T1 M1"));
            QVERIFY(doc.bytes().contains("quantity=4") && doc.bytes().contains("unit=\"t\""));
        }
    }

    void formDisclosureReceivedHistory(){
        using namespace pf::ui;
        using namespace pf::ui::forms;
        QTemporaryDir dir;
        ProjectDocument doc;
        const auto path=dir.filePath("received-history.pfl");
        const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00 data_date=2026-11-04\n"
            "[MATERIALS]\nM1 name=\"钢材\" unit=t opening=10 opening_at=2026-11-02T08:00\n"
            "[EVENTS]\nEV9 name=\"供货\" status=planned time=2026-11-04T08:00\n"
            "[DELIVERIES]\nM1 quantity=2 unit=t status=received time=2026-11-04T07:00 source=EV9\n";
        QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
        QVERIFY(doc.open(path).empty());
        const auto initial=doc.bytes();
        const auto rev=doc.revision();
        const auto undo=doc.undoDepth();
        auto delivery=[&]()->std::optional<pf::text::Record>{
            for(const auto &r:doc.records())if(r.at.section=="DELIVERIES")return r;
            return {};
        };
        // received -> pending: cancel stays in the form with draft and writes nothing.
        {
            int forms=0,impacts=0;
            ModalSteps steps("received pending cancel",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    QCOMPARE(box->objectName(),QString("receivedHistoryImpact"));
                    ++impacts;
                    QVERIFY2(box->text().contains("2026-11-04T07:00"),qPrintable(box->text()));
                    QVERIFY2(box->text().contains("time=2026-11-04T07:00"),qPrintable(box->text()));
                    box->button(QMessageBox::Cancel)->click();
                    return;
                }
                auto *status=d->findChild<QComboBox *>("status");
                if(!status)return;
                ++forms;
                if(forms==1){
                    QCOMPARE(status->currentData().toString(),QString("received"));
                    status->setCurrentIndex(status->findData("pending"));
                    d->accept();
                }else{
                    QCOMPARE(status->currentData().toString(),QString("pending"));
                    QVERIFY(!d->findChild<QCheckBox *>("timeEnabled")->isVisible());
                    d->reject();
                }
            });
            auto record=delivery();QVERIFY(record);
            editBusiness(nullptr,doc,"DELIVERIES",record);
            QCOMPARE(forms,2);QCOMPARE(impacts,1);
            QCOMPARE(doc.bytes(),initial);QCOMPARE(doc.revision(),rev);QCOMPARE(doc.undoDepth(),undo);
        }
        // received -> expected via source event: cancel also preserves history and draft.
        {
            int forms=0,impacts=0;
            ModalSteps steps("received expected cancel",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    QCOMPARE(box->objectName(),QString("receivedHistoryImpact"));
                    ++impacts;
                    QVERIFY(box->text().contains("2026-11-04T07:00"));
                    box->button(QMessageBox::Cancel)->click();
                    return;
                }
                auto *status=d->findChild<QComboBox *>("status");
                if(!status)return;
                auto *basis=d->findChild<QComboBox *>("deliveryTimeBasis");
                ++forms;
                if(forms==1){
                    status->setCurrentIndex(status->findData("expected"));
                    basis->setCurrentIndex(basis->findData("source"));
                    QCoreApplication::processEvents();
                    auto *ok=d->findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);
                    QVERIFY(ok && ok->isEnabled());
                    d->accept();
                }else{
                    QCOMPARE(status->currentData().toString(),QString("expected"));
                    QCOMPARE(basis->currentData().toString(),QString("source"));
                    d->reject();
                }
            });
            auto record=delivery();QVERIFY(record);
            editBusiness(nullptr,doc,"DELIVERIES",record);
            QCOMPARE(forms,2);QCOMPARE(impacts,1);
            QCOMPARE(doc.bytes(),initial);QCOMPARE(doc.revision(),rev);QCOMPARE(doc.undoDepth(),undo);
        }
        // Confirmed correction: save, reopen, undo restores the received history.
        {
            int forms=0,impacts=0;
            ModalSteps steps("received pending confirm",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    if(box->objectName()=="receivedHistoryImpact"){
                        ++impacts;
                        box->button(QMessageBox::Yes)->click();
                    }else box->button(QMessageBox::Ok)->click();
                    return;
                }
                auto *status=d->findChild<QComboBox *>("status");
                if(!status)return;
                ++forms;
                if(forms==1){
                    status->setCurrentIndex(status->findData("pending"));
                    d->accept();
                }else d->reject();
            });
            auto record=delivery();QVERIFY(record);
            editBusiness(nullptr,doc,"DELIVERIES",record);
            QCOMPARE(forms,1);QCOMPARE(impacts,1);
            QCOMPARE(doc.revision(),rev+1);QCOMPARE(doc.undoDepth(),undo+1);
            const auto corrected=doc.bytes();
            QVERIFY(corrected.contains("status=pending"));
            QVERIFY(!corrected.contains("time=2026-11-04T07:00"));
            QVERIFY(doc.save().empty());
            ProjectDocument reopened;QVERIFY(reopened.open(path).empty());
            QCOMPARE(reopened.bytes(),corrected);
            QVERIFY(doc.undo());
            QCOMPARE(doc.bytes(),initial);
            QVERIFY(doc.save().empty());
            ProjectDocument restored;QVERIFY(restored.open(path).empty());
            QCOMPARE(restored.bytes(),initial);
            QVERIFY(initial.contains("status=received time=2026-11-04T07:00 source=EV9"));
        }
    }

    void formDisclosureRetryAndLockedOwner(){
        using namespace pf::ui;
        using namespace pf::ui::forms;
        QTemporaryDir dir;
        ProjectDocument doc;
        const auto path=dir.filePath("path-retry.pfl");
        const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nR5 type=access name=\"通道A\" capacity=2 enabled=true available_from=2026-11-01\n"
            "[PATH_NODES]\n1 name=\"A\"\n2 name=\"B\"\n"
            "[PATH_SEGMENTS]\n1 name=\"路段\" from=1 to=2 resource=R5 travel_minutes=10\n";
        QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
        QVERIFY(doc.open(path).empty());
        const auto initial=doc.bytes();
        auto resourceFields=[&]()->std::optional<QMap<QString,pf::text::Field>>{
            for(const auto &r:doc.records())if(r.at.section=="RESOURCES" && r.at.entity=="R5")return r.fields;
            return {};
        };
        const auto accessBefore=resourceFields();QVERIFY(accessBefore);
        {
            std::optional<pf::text::Record> segment;
            for(const auto &r:doc.records())if(r.at.section=="PATH_SEGMENTS")segment=r;
            QVERIFY(segment);
            int visits=0,warnings=0;
            ModalSteps steps("path retry",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    ++warnings;
                    box->button(QMessageBox::Ok)->click();
                    return;
                }
                auto *enabled=d->findChild<QCheckBox *>("enabled");
                auto *travel=d->findChild<QLineEdit *>("travel_minutes");
                if(!enabled || !travel)return;
                ++visits;
                if(visits==1){
                    QVERIFY(enabled->isChecked());
                    QCOMPARE(travel->text(),QString("10"));
                    enabled->setChecked(false);
                    travel->setText("abc");
                    d->accept();
                }else{
                    QVERIFY(!enabled->isChecked());
                    QCOMPARE(travel->text(),QString("abc"));
                    enabled->setChecked(true);
                    travel->setText("25");
                    d->accept();
                }
            });
            const quint64 rev=doc.revision();const qsizetype undo=doc.undoDepth();
            editBusiness(nullptr,doc,"PATH_SEGMENTS",segment);
            QCOMPARE(visits,2);QCOMPARE(warnings,1);
            QCOMPARE(doc.revision(),rev+1);QCOMPARE(doc.undoDepth(),undo+1);
            const auto after=doc.bytes();
            QVERIFY(after.contains("travel_minutes=25"));
            auto input=doc.snapshot();QVERIFY(input);
            QCOMPARE(input->catalog.segments.first().travelMinutes,25);
            const auto accessAfter=resourceFields();QVERIFY(accessAfter);
            QCOMPARE(accessAfter->keys(),accessBefore->keys());
            for(auto key:accessBefore->keys())QCOMPARE(value(pf::text::Record{ {},*accessAfter },key),value(pf::text::Record{ {},*accessBefore },key));
            QVERIFY(doc.save().empty());
            ProjectDocument reopened;QVERIFY(reopened.open(path).empty());QCOMPARE(reopened.bytes(),after);
            QVERIFY(doc.undo());QCOMPARE(doc.bytes(),initial);
        }
        // New segment with a new access resource: failure keeps drafts and retry commits once.
        {
            int visits=0,warnings=0;
            ModalSteps steps("new path retry",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    ++warnings;
                    box->button(QMessageBox::Ok)->click();
                    return;
                }
                auto *name=d->findChild<QLineEdit *>("name");
                auto *travel=d->findChild<QLineEdit *>("travel_minutes");
                auto *capacity=d->findChild<QLineEdit *>("capacity");
                auto *from=d->findChild<QComboBox *>("from");
                auto *to=d->findChild<QComboBox *>("to");
                if(!name || !travel || !capacity || !from || !to)return;
                ++visits;
                if(visits==1){
                    name->setText(QString::fromUtf8("新路段"));
                    from->setCurrentIndex(std::max(0,from->findData("1")));
                    to->setCurrentIndex(std::max(0,to->findData("2")));
                    capacity->setText("3");
                    travel->setText("abc");
                    d->accept();
                }else{
                    QCOMPARE(name->text(),QString::fromUtf8("新路段"));
                    QCOMPARE(capacity->text(),QString("3"));
                    QCOMPARE(travel->text(),QString("abc"));
                    travel->setText("12");
                    d->accept();
                }
            });
            const quint64 rev=doc.revision();const qsizetype undo=doc.undoDepth();
            editBusiness(nullptr,doc,"PATH_SEGMENTS",{});
            QCOMPARE(visits,2);QCOMPARE(warnings,1);
            QCOMPARE(doc.revision(),rev+1);QCOMPARE(doc.undoDepth(),undo+1);
            auto input=doc.snapshot();QVERIFY(input);
            QVERIFY(input->catalog.segments.size()>=2);
            bool createdSegment=false;
            for(auto [id,seg]:input->catalog.segments.asKeyValueRange())if(seg.travelMinutes==12)createdSegment=true;
            QVERIFY(createdSegment);
            bool createdAccess=false;
            for(const auto &r:*input->model.availableResources)
                if(r.type==pf::ResourceType::Access && r.name==QString::fromUtf8("新路段") && std::abs(r.capacity-3.0)<1e-9)createdAccess=true;
            QVERIFY(createdAccess);
            QVERIFY(doc.undo());QCOMPARE(doc.bytes(),initial);
        }
        // Locked owner record: valid commit is one transaction; stale revision is rejected.
        {
            const auto lockedPath=dir.filePath("locked-owner.pfl");
            ProjectDocument locked;
            const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00 data_date=2026-11-03\n"
                "[TASKS]\nT1 name=\"甲\" duration=4h\n"
                "[ACTUALS]\nT1 status=in_progress start=2026-11-02T08:00\n"
                "[ACTUAL_WORK]\nT1 start=2026-11-02T08:00 finish=2026-11-02T09:00\n";
            QVERIFY(ProjectDocument::writeNewFile(lockedPath,base).empty());
            QVERIFY(locked.open(lockedPath).empty());
            auto workRecord=[&]()->std::optional<pf::text::Record>{
                for(const auto &r:locked.records())if(r.at.section=="ACTUAL_WORK")return r;
                return {};
            };
            std::optional<pf::text::Record> work=workRecord();QVERIFY(work);
            int visits=0,previews=0;
            ModalSteps steps("locked owner valid",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    if(box->objectName()=="executionPreview"){++previews;box->button(QMessageBox::Ok)->click();}
                    else box->button(QMessageBox::Ok)->click();
                    return;
                }
                auto *finish=d->findChild<QDateTimeEdit *>("finish");
                if(!finish)return;
                ++visits;
                finish->setDateTime(pf::civil(QDate(2026,11,2),QTime(8,30)));
                d->accept();
            });
            const quint64 rev=locked.revision();const qsizetype undo=locked.undoDepth();
            editBusiness(nullptr,locked,"ACTUAL_WORK",work,nullptr,"T1");
            QCOMPARE(visits,1);QCOMPARE(previews,1);
            QCOMPARE(locked.revision(),rev+1);QCOMPARE(locked.undoDepth(),undo+1);
            const auto committed=locked.bytes();
            QVERIFY(committed.contains("finish=2026-11-02T08:30"));
            QVERIFY(locked.undo());QCOMPARE(locked.bytes(),base);QVERIFY(locked.redo());
            // External revision change during a locked edit is rejected with a concrete reason.
            std::optional<pf::text::Record> current=workRecord();QVERIFY(current);
            const auto external=locked.bytes()+"# external edit\n";
            int staleVisits=0;
            QString staleReason;
            quint64 revAfterExternal=0;qsizetype undoAfterExternal=0;
            ModalSteps staleSteps("locked owner stale",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    staleReason=box->windowTitle()+"："+box->text();
                    box->button(QMessageBox::Ok)->click();
                    return;
                }
                auto *finish=d->findChild<QDateTimeEdit *>("finish");
                if(!finish)return;
                ++staleVisits;
                finish->setDateTime(pf::civil(QDate(2026,11,2),QTime(8,45)));
                QVERIFY(locked.replaceText(locked.revision(),external).empty());
                revAfterExternal=locked.revision();undoAfterExternal=locked.undoDepth();
                d->accept();
            });
            editBusiness(nullptr,locked,"ACTUAL_WORK",current,nullptr,"T1");
            QCOMPARE(staleVisits,1);
            QVERIFY2(staleReason.contains(QString::fromUtf8("任务范围")) && staleReason.contains(QString::fromUtf8("未提交")),qPrintable(staleReason));
            QCOMPARE(locked.bytes(),external);
            QCOMPARE(locked.revision(),revAfterExternal);
            QCOMPARE(locked.undoDepth(),undoAfterExternal);
            QVERIFY(!locked.bytes().contains("08:45"));
        }
    }

    void formDisclosureRequirementGenericDrafts(){
        using namespace pf::ui;
        using namespace pf::ui::forms;
        QTemporaryDir dir;
        ProjectDocument doc;
        const auto path=dir.filePath("requirement-generic.pfl");
        const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nE1 type=equipment name=\"泵\"\nE2 type=equipment name=\"吊车\"\n"
            "[EVENTS]\nEV9 name=\"移交\" status=planned time=2026-11-03T08:00\n"
            "[TASKS]\nT1 name=\"甲\" duration=4h\n"
            "[REQUIREMENTS]\nT1 E1 demand=2 occupancy=start phase_minutes=60\nT1 E2 demand=1\n";
        QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
        QVERIFY(doc.open(path).empty());
        const auto initial=doc.bytes();
        auto requirement=[&](const QString &resource)->std::optional<pf::text::Record>{
            for(const auto &r:doc.records())
                if(r.at.section=="REQUIREMENTS" && value(r,"@resource")==resource)return r;
            return {};
        };
        // Cancel impact confirmation returns to the form with all drafts intact.
        {
            int forms=0,impacts=0;
            ModalSteps steps("generic requirement cancel impact",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    QCOMPARE(box->objectName(),QString("requirementImpact"));
                    ++impacts;
                    QVERIFY(box->text().contains("phase_minutes=60"));
                    box->button(QMessageBox::Cancel)->click();
                    return;
                }
                auto *occupancy=d->findChild<QComboBox *>("occupancy");
                auto *phase=d->findChild<QLineEdit *>("phase_minutes");
                auto *release=d->findChild<QComboBox *>("release");
                auto *demand=d->findChild<QLineEdit *>("demand");
                if(!occupancy || !phase || !release || !demand)return;
                ++forms;
                if(forms==1){
                    QCOMPARE(occupancy->currentData().toString(),QString("start"));
                    QCOMPARE(phase->text(),QString("60"));
                    occupancy->setCurrentIndex(occupancy->findData("full"));
                    QVERIFY(!phase->isVisible());
                    occupancy->setCurrentIndex(occupancy->findData("finish"));
                    QVERIFY(phase->isVisible());
                    phase->setText("15");
                    occupancy->setCurrentIndex(occupancy->findData("start"));
                    QCOMPARE(phase->text(),QString("60"));
                    occupancy->setCurrentIndex(occupancy->findData("finish"));
                    QCOMPARE(phase->text(),QString("15"));
                    occupancy->setCurrentIndex(occupancy->findData("until_release"));
                    QVERIFY(release->isVisible());
                    release->setCurrentIndex(std::max(0,release->findData("EV9")));
                    occupancy->setCurrentIndex(occupancy->findData("productive"));
                    QVERIFY(!release->isVisible());
                    occupancy->setCurrentIndex(occupancy->findData("until_release"));
                    QCOMPARE(release->currentData().toString(),QString("EV9"));
                    demand->setText("3");
                    occupancy->setCurrentIndex(occupancy->findData("full"));
                    d->accept();
                }else{
                    QCOMPARE(occupancy->currentData().toString(),QString("full"));
                    QCOMPARE(demand->text(),QString("3"));
                    occupancy->setCurrentIndex(occupancy->findData("finish"));
                    QCOMPARE(phase->text(),QString("15"));
                    occupancy->setCurrentIndex(occupancy->findData("until_release"));
                    QCOMPARE(release->currentData().toString(),QString("EV9"));
                    occupancy->setCurrentIndex(occupancy->findData("start"));
                    QCOMPARE(phase->text(),QString("60"));
                    d->reject();
                }
            });
            auto record=requirement("E1");QVERIFY(record);
            const quint64 rev=doc.revision();const qsizetype undo=doc.undoDepth();
            editBusiness(nullptr,doc,"REQUIREMENTS",record);
            QCOMPARE(forms,2);QCOMPARE(impacts,1);
            QCOMPARE(doc.bytes(),initial);QCOMPARE(doc.revision(),rev);QCOMPARE(doc.undoDepth(),undo);
        }
        // Failed validation retries without cross-branch values; saving writes only current keys.
        {
            int forms=0,impacts=0,warnings=0;
            ModalSteps steps("generic requirement save",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    if(box->objectName()=="requirementImpact"){++impacts;box->button(QMessageBox::Yes)->click();}
                    else {++warnings;box->button(QMessageBox::Ok)->click();}
                    return;
                }
                auto *occupancy=d->findChild<QComboBox *>("occupancy");
                auto *phase=d->findChild<QLineEdit *>("phase_minutes");
                auto *release=d->findChild<QComboBox *>("release");
                auto *demand=d->findChild<QLineEdit *>("demand");
                if(!occupancy || !phase || !release || !demand)return;
                ++forms;
                if(forms==1){
                    occupancy->setCurrentIndex(occupancy->findData("full"));
                    occupancy->setCurrentIndex(occupancy->findData("finish"));
                    phase->setText("15");
                    occupancy->setCurrentIndex(occupancy->findData("start"));
                    QCOMPARE(phase->text(),QString("60"));
                    occupancy->setCurrentIndex(occupancy->findData("finish"));
                    QCOMPARE(phase->text(),QString("15"));
                    occupancy->setCurrentIndex(occupancy->findData("until_release"));
                    release->setCurrentIndex(std::max(0,release->findData("EV9")));
                    occupancy->setCurrentIndex(occupancy->findData("productive"));
                    occupancy->setCurrentIndex(occupancy->findData("until_release"));
                    QCOMPARE(release->currentData().toString(),QString("EV9"));
                    demand->setText("-1");
                    d->accept();
                }else{
                    QCOMPARE(occupancy->currentData().toString(),QString("until_release"));
                    QCOMPARE(release->currentData().toString(),QString("EV9"));
                    QCOMPARE(demand->text(),QString("-1"));
                    demand->setText("4");
                    d->accept();
                }
            });
            auto record=requirement("E1");QVERIFY(record);
            const quint64 rev=doc.revision();const qsizetype undo=doc.undoDepth();
            editBusiness(nullptr,doc,"REQUIREMENTS",record);
            QCOMPARE(forms,2);QCOMPARE(warnings,1);QCOMPARE(impacts,2);
            QCOMPARE(doc.revision(),rev+1);QCOMPARE(doc.undoDepth(),undo+1);
            const auto saved=doc.bytes();
            auto compact=saved;while(compact.contains("  "))compact.replace("  "," ");
            QVERIFY2(compact.contains("T1 E1 demand=4 occupancy=until_release release=EV9"),qPrintable(QString::fromUtf8(saved)));
            QVERIFY(!saved.contains("phase_minutes"));
            QVERIFY(doc.save().empty());
            ProjectDocument reopened;QVERIFY(reopened.open(path).empty());
            QCOMPARE(reopened.bytes(),saved);
            for(const auto &r:reopened.records())if(r.at.section=="REQUIREMENTS" && value(r,"@resource")=="E1"){
                QVERIFY(!r.fields.contains("phase_minutes"));
                QVERIFY(r.fields.contains("release"));
                QCOMPARE(value(r,"release"),QString("EV9"));
            }
            QVERIFY(doc.undo());QCOMPARE(doc.bytes(),initial);
        }
        // Legacy record without occupancy: unrelated edit must not materialize occupancy=full.
        {
            int forms=0;
            ModalSteps steps("generic requirement legacy",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->button(QMessageBox::Ok)->click();return;}
                auto *demand=d->findChild<QLineEdit *>("demand");
                auto *occupancy=d->findChild<QComboBox *>("occupancy");
                if(!demand || !occupancy)return;
                ++forms;
                if(forms==1){
                    QCOMPARE(occupancy->currentData().toString(),QString("full"));
                    demand->setText("5");
                    d->accept();
                }else d->reject();
            });
            auto record=requirement("E2");QVERIFY(record);
            const quint64 rev=doc.revision();const qsizetype undo=doc.undoDepth();
            editBusiness(nullptr,doc,"REQUIREMENTS",record);
            QCOMPARE(forms,1);
            QCOMPARE(doc.revision(),rev+1);QCOMPARE(doc.undoDepth(),undo+1);
            const auto saved=doc.bytes();
            QVERIFY2(saved.contains("T1 E2 demand=5"),qPrintable(QString::fromUtf8(saved)));
            QVERIFY2(!saved.contains("T1 E2 demand=5 occupancy="),qPrintable(QString::fromUtf8(saved)));
            QVERIFY(doc.undo());QCOMPARE(doc.bytes(),initial);
        }
    }

    void formDisclosureActualDateAndRetry(){
        using namespace pf::ui;
        using namespace pf::ui::forms;
        QTemporaryDir dir;
        ProjectDocument doc;
        const auto path=dir.filePath("actual-date.pfl");
        const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00 data_date=2026-12-07\n"
            "[TASKS]\nT1 name=\"甲\" duration=4h\n";
        QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
        QVERIFY(doc.open(path).empty());
        const auto initial=doc.bytes();
        auto makeDialog=[&]{
            TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
            options.resources=*doc.snapshot()->model.availableResources;
            auto d=std::make_unique<TaskDialog>(options,doc.snapshot()->model.tasks.first());
            d->commit=[&,raw=d.get()]{
                auto edited=raw->task();edited.id=1;
                return doc.editTask(edited,raw->resourceIds(),false,false,false,
                    [&](const pf::text::Document &records){return raw->relatedPlan(records,"T1");}).empty();
            };
            return d;
        };
        // Candidate data date 12/10 with actual start 12/09 commits together and undoes together.
        {
            auto dialog=makeDialog();
            dialog->show();QTest::qWait(10);
            dialog->findChild<QTabWidget *>("taskCategories")->setCurrentIndex(6);
            auto *status=dialog->findChild<QComboBox *>("actualStatus");
            auto *startEnabled=dialog->findChild<QCheckBox *>("actualStartEnabled");
            auto *start=dialog->findChild<QDateTimeEdit *>("actualStart");
            auto *date=dialog->findChild<QDateEdit *>("actualDataDate");
            auto *notice=dialog->findChild<QLabel *>("actualValidationNotice");
            QVERIFY(status&&startEnabled&&start&&date&&notice);
            status->setCurrentIndex(status->findData("in_progress"));
            startEnabled->setChecked(true);
            start->setDateTime(pf::civil(QDate(2026,12,9),QTime(8,0)));
            date->setDate(QDate(2026,12,10));
            QCoreApplication::processEvents();
            QVERIFY2(notice->text().isEmpty() || notice->isHidden(),qPrintable(notice->text()));
            const quint64 rev=doc.revision();const qsizetype undo=doc.undoDepth();
            dialog->findChild<QPushButton *>("saveTask")->click();
            QCOMPARE(doc.revision(),rev+1);QCOMPARE(doc.undoDepth(),undo+1);
            const auto saved=doc.bytes();
            QVERIFY2(saved.contains("data_date=2026-12-10"),qPrintable(QString::fromUtf8(saved)));
            QVERIFY2(saved.contains("start=2026-12-09T08:00"),qPrintable(QString::fromUtf8(saved)));
            QVERIFY(doc.undo());QCOMPARE(doc.bytes(),initial);
        }
        // Moving the candidate date earlier rejects a later actual start without writing date or actuals.
        {
            auto dialog=makeDialog();
            dialog->show();QTest::qWait(10);
            dialog->findChild<QTabWidget *>("taskCategories")->setCurrentIndex(6);
            auto *status=dialog->findChild<QComboBox *>("actualStatus");
            auto *startEnabled=dialog->findChild<QCheckBox *>("actualStartEnabled");
            auto *start=dialog->findChild<QDateTimeEdit *>("actualStart");
            auto *date=dialog->findChild<QDateEdit *>("actualDataDate");
            auto *notice=dialog->findChild<QLabel *>("actualValidationNotice");
            QVERIFY(status&&startEnabled&&start&&date&&notice);
            status->setCurrentIndex(status->findData("in_progress"));
            startEnabled->setChecked(true);
            start->setDateTime(pf::civil(QDate(2026,12,9),QTime(8,0)));
            date->setDate(QDate(2026,12,8));
            QCoreApplication::processEvents();
            QVERIFY(!notice->text().isEmpty() && notice->text().contains(QString::fromUtf8("基准")));
            const quint64 rev=doc.revision();const qsizetype undo=doc.undoDepth();
            dialog->findChild<QPushButton *>("saveTask")->click();
            QCOMPARE(doc.revision(),rev);QCOMPARE(doc.undoDepth(),undo);QCOMPARE(doc.bytes(),initial);
            // Original calendar session 08:00 remains the boundary for 12/10 itself.
            date->setDate(QDate(2026,12,10));
            start->setDateTime(pf::civil(QDate(2026,12,10),QTime(9,0)));
            QCoreApplication::processEvents();
            QVERIFY(!notice->text().isEmpty() && notice->text().contains(QString::fromUtf8("基准")));
            dialog->findChild<QPushButton *>("saveTask")->click();
            QCOMPARE(doc.revision(),rev);QCOMPARE(doc.bytes(),initial);
        }
        // Generic actual entry: validation failure and confirmation cancel return to the form;
        // stale external revision aborts without writing.
        {
            const auto actualPath=dir.filePath("actual-retry.pfl");
            ProjectDocument actualDoc;
            const QByteArray base="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00 data_date=2026-12-08\n"
                "[TASKS]\nT1 name=\"甲\" duration=4h\n"
                "[ACTUALS]\nT1 status=in_progress start=2026-12-07T08:00\n"
                "[ACTUAL_WORK]\nT1 start=2026-12-07T08:00 finish=2026-12-07T09:00\n"
                "T1 start=2026-12-07T10:00 finish=2026-12-07T11:00\n";
            QVERIFY(ProjectDocument::writeNewFile(actualPath,base).empty());
            QVERIFY(actualDoc.open(actualPath).empty());
            std::optional<pf::text::Record> firstWork;
            for(const auto &r:actualDoc.records())if(r.at.section=="ACTUAL_WORK"){firstWork=r;break;}
            QVERIFY(firstWork);
            int forms=0,previews=0,warnings=0;
            ModalSteps steps("generic actual retry",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    if(box->objectName()=="executionPreview"){
                        ++previews;
                        if(previews==1){
                            box->button(QMessageBox::Cancel)->click();
                            QCOMPARE(actualDoc.bytes(),base);
                        }else box->button(QMessageBox::Ok)->click();
                    }else{
                        ++warnings;
                        QVERIFY2(box->text().contains(QString::fromUtf8("实际工作区间")) ||
                                 box->text().contains(QString::fromUtf8("区间")),qPrintable(box->text()));
                        box->button(QMessageBox::Ok)->click();
                    }
                    return;
                }
                auto *finish=d->findChild<QDateTimeEdit *>("finish");
                if(!finish)return;
                ++forms;
                if(forms==1){
                    finish->setDateTime(pf::civil(QDate(2026,12,7),QTime(10,30)));
                    d->accept();
                }else if(forms==2){
                    QVERIFY(finish->dateTime()==pf::civil(QDate(2026,12,7),QTime(10,30)));
                    finish->setDateTime(pf::civil(QDate(2026,12,7),QTime(8,30)));
                    d->accept();
                }else{
                    QVERIFY(finish->dateTime()==pf::civil(QDate(2026,12,7),QTime(8,30)));
                    d->accept();
                }
            });
            const quint64 rev=actualDoc.revision();const qsizetype undo=actualDoc.undoDepth();
            editBusiness(nullptr,actualDoc,"ACTUAL_WORK",firstWork);
            QCOMPARE(forms,3);QCOMPARE(warnings,1);QCOMPARE(previews,2);
            QCOMPARE(actualDoc.revision(),rev+1);QCOMPARE(actualDoc.undoDepth(),undo+1);
            const auto updated=actualDoc.bytes();
            QVERIFY2(updated.contains("finish=2026-12-07T08:30"),qPrintable(QString::fromUtf8(updated)));
            QVERIFY(actualDoc.undo());QCOMPARE(actualDoc.bytes(),base);
            // Stale revision during generic actual edit is non-retryable.
            std::optional<pf::text::Record> current;
            for(const auto &r:actualDoc.records())if(r.at.section=="ACTUAL_WORK"){current=r;break;}
            QVERIFY(current);
            const auto external=actualDoc.bytes()+"# external\n";
            int staleVisits=0;
            QString staleReason;
            quint64 revAfterExternal=0;qsizetype undoAfterExternal=0;
            ModalSteps staleSteps("generic actual stale",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){
                    staleReason=box->text();
                    box->button(QMessageBox::Ok)->click();
                    return;
                }
                auto *finish=d->findChild<QDateTimeEdit *>("finish");
                if(!finish)return;
                ++staleVisits;
                finish->setDateTime(pf::civil(QDate(2026,12,7),QTime(8,45)));
                QVERIFY(actualDoc.replaceText(actualDoc.revision(),external).empty());
                revAfterExternal=actualDoc.revision();undoAfterExternal=actualDoc.undoDepth();
                d->accept();
            });
            editBusiness(nullptr,actualDoc,"ACTUAL_WORK",current);
            QCOMPARE(staleVisits,1);
            QVERIFY2(staleReason.contains(QString::fromUtf8("工程已变化")),qPrintable(staleReason));
            QCOMPARE(actualDoc.bytes(),external);
            QCOMPARE(actualDoc.revision(),revAfterExternal);QCOMPARE(actualDoc.undoDepth(),undoAfterExternal);
        }
    }

    void formDisclosureTemporaryAndDiagnostics(){
        using namespace pf::ui;
        using namespace pf::ui::forms;
        QTemporaryDir dir;
        ProjectDocument doc;
        const auto path=dir.filePath("temp-diagnostics.pfl");
        const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nE1 type=equipment name=\"泵\"\nS3 type=workface name=\"区\"\n"
            "[TASKS]\nT1 name=\"甲\" duration=4h\n"
            "[ACTUALS]\nT1 status=in_progress start=2026-11-02T08:00\n"
            "[ACTUAL_WORK]\nT1 start=2026-11-02T08:00 finish=2026-11-02T09:00\n"
            "T1 start=2026-11-02T10:00 finish=2026-11-02T11:00\n"
            "[ACTUAL_OCCUPANCY]\nT1 S3 start=2026-11-02T08:00 finish=2026-11-02T09:00\n"
            "T1 S3 start=2026-11-02T10:00 finish=2026-11-02T11:00\n"
            "[REQUIREMENTS]\nT1 E1 demand=1 occupancy=productive\n"
            "[SPACE_CONDITIONS]\nT1 S3 closed=false\nT1 S3 accessible=true\n";
        QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
        QVERIFY(doc.open(path).empty());
        const auto initial=doc.bytes();
        auto makeDialog=[&](Features features){
            TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
            options.features=features;
            options.resources=*doc.snapshot()->model.availableResources;
            return std::make_unique<TaskDialog>(options,doc.snapshot()->model.tasks.first());
        };
        // Production temporary reveal must respect current mode at L0 and L5.
        for(auto depth:{EditingDepth::L0,EditingDepth::L5}){
            auto dialog=makeDialog(presetFeatures(depth));
            dialog->show();QTest::qWait(10);
            dialog->findChild<QTabWidget *>("taskCategories")->setCurrentIndex(1);
            auto *mode=dialog->findChild<QComboBox *>("taskMode");
            auto *quantity=dialog->findChild<QLineEdit *>("taskQuantity");
            auto *unit=dialog->findChild<QLineEdit *>("taskUnit");
            auto *productivity=dialog->findChild<QLineEdit *>("taskProductivity");
            auto *period=dialog->findChild<QComboBox *>("productionPeriod");
            auto *efficiency=dialog->findChild<QDoubleSpinBox *>("taskEfficiency");
            auto *forecast=dialog->findChild<QLabel *>("taskForecast");
            QVERIFY(mode&&quantity&&unit&&productivity&&period&&efficiency&&forecast);
            // Fixed mode starts without production rows, including L5.
            QVERIFY(!mode->isVisible() || mode->isVisible());
            QVERIFY(!quantity->isVisible() && !unit->isVisible() && !productivity->isVisible());
            mode->setCurrentIndex(mode->findData("estimate"));
            quantity->setText("200");
            unit->setText("");
            period->setCurrentIndex(1);
            productivity->setText("40");
            int commits=0;
            dialog->commit=[&]{++commits;return true;};
            const quint64 rev=doc.revision();const qsizetype undo=doc.undoDepth();
            dialog->findChild<QPushButton *>("saveTask")->click();
            QCOMPARE(commits,0);
            QCoreApplication::processEvents();
            QVERIFY2(QApplication::focusWidget()==unit || dialog->focusWidget()==unit,
                     qPrintable(QApplication::focusWidget()?QApplication::focusWidget()->objectName():"null"));
            QVERIFY(forecast->text().contains(QString::fromUtf8("单位")));
            mode->setCurrentIndex(mode->findData("fixed"));
            QCoreApplication::processEvents();
            QCOMPARE(mode->currentData().toString(),QString("fixed"));
            QVERIFY(!quantity->isVisible() && !unit->isVisible() && !productivity->isVisible());
            QVERIFY(!period->isVisible() && !efficiency->isVisible() && !forecast->isVisible());
            for(auto *label:dialog->findChildren<QLabel *>()){
                const auto text=label->text();
                if(text==QString::fromUtf8("工程量") || text==QString::fromUtf8("单位") ||
                   text==QString::fromUtf8("产量周期") || text==QString::fromUtf8("产量") ||
                   text==QString::fromUtf8("效率") || text==QString::fromUtf8("共享班组占用"))
                    QVERIFY2(!label->isVisible(),qPrintable(text));
            }
            QVERIFY2(QApplication::focusWidget()==mode || dialog->focusWidget()==mode || mode->hasFocus(),
                     "focus should return to mode selector after hiding the failed field");
            const QList<QWidget *> hiddenFields{quantity,unit,productivity,period,efficiency,forecast};
            QWidget *focus=QApplication::focusWidget()?QApplication::focusWidget():static_cast<QWidget *>(dialog.get());
            for(int i=0;i<12;++i){
                QTest::keyClick(focus,Qt::Key_Tab);
                QCoreApplication::processEvents();
                focus=QApplication::focusWidget();
                if(!focus)break;
                QVERIFY2(!hiddenFields.contains(focus),"Tab must not land on hidden production fields");
                QVERIFY2(focus->isVisible(),"focused widget must be visible");
            }
            mode->setCurrentIndex(mode->findData("estimate"));
            QCoreApplication::processEvents();
            QVERIFY(quantity->isVisible() && unit->isVisible() && productivity->isVisible());
            QCOMPARE(quantity->text(),QString("200"));
            QCOMPARE(unit->text(),QString());
            QCOMPARE(productivity->text(),QString("40"));
            QCOMPARE(doc.bytes(),initial);QCOMPARE(doc.revision(),rev);QCOMPARE(doc.undoDepth(),undo);
            dialog->reject();
        }
        // Inapplicable production summary target is not unlocked in fixed mode.
        {
            auto dialog=makeDialog(presetFeatures(EditingDepth::L0));
            dialog->show();QTest::qWait(10);
            SummaryNavigationItem item;
            item.label=QStringLiteral("产量");item.category="duration";item.field="taskProductivity";item.inForm=true;
            dialog->setConditionItems({item});
            QCoreApplication::processEvents();
            QPushButton *button=nullptr;
            for(auto *candidate:dialog->findChildren<QPushButton *>())
                if(candidate->property("inForm").toBool() && candidate->property("targetField").toString()=="taskProductivity"){button=candidate;break;}
            QVERIFY(button);
            button->click();QCoreApplication::processEvents();
            auto *productivity=dialog->findChild<QLineEdit *>("taskProductivity");
            auto *mode=dialog->findChild<QComboBox *>("taskMode");
            QVERIFY(!productivity->isVisible());
            QVERIFY(QApplication::focusWidget()==mode || dialog->focusWidget()==mode);
            auto *notice=dialog->findChild<QLabel *>("summaryTempNotice");
            QVERIFY(notice && !notice->text().contains(QString::fromUtf8("临时展开：工期与生产率 / 产量行")));
            dialog->reject();
        }
        // Spatial summary item at L0 points at the second duplicate condition row and reveals the tree.
        {
            auto dialog=makeDialog(presetFeatures(EditingDepth::L0));
            dialog->show();QTest::qWait(10);
            auto *tabs=dialog->findChild<QTabWidget *>("taskCategories");
            auto *conditions=dialog->findChild<QTreeWidget *>("conditionTree");
            QVERIFY(tabs && conditions);
            QCOMPARE(conditions->topLevelItemCount(),2);
            QVERIFY(!tabs->isTabVisible(3));
            const auto key0=conditions->topLevelItem(0)->data(0,Qt::UserRole+1).toString();
            const auto key1=conditions->topLevelItem(1)->data(0,Qt::UserRole+1).toString();
            QVERIFY(!key0.isEmpty() && !key1.isEmpty() && key0!=key1);
            SummaryNavigationItem second;
            second.label=QStringLiteral("第二前提");second.category="spatial";second.field="conditionTree";
            second.rowKey=key1;second.inForm=true;
            dialog->setConditionItems({second});
            QCoreApplication::processEvents();
            QPushButton *button=nullptr;
            for(auto *candidate:dialog->findChildren<QPushButton *>())
                if(candidate->property("inForm").toBool() && candidate->property("rowKey").toString()==key1){button=candidate;break;}
            QVERIFY(button);
            button->click();QCoreApplication::processEvents();
            QVERIFY(tabs->isTabVisible(3));
            QCOMPARE(tabs->currentIndex(),3);
            QVERIFY(conditions->isVisible());
            QCOMPARE(conditions->currentItem(),conditions->topLevelItem(1));
            QVERIFY2(QApplication::focusWidget()==conditions || dialog->focusWidget()==conditions || conditions->hasFocus(),
                     "spatial condition tree should receive focus");
            auto *notice=dialog->findChild<QLabel *>("summaryTempNotice");
            QVERIFY(notice && notice->isVisible() && notice->text().contains(QString::fromUtf8("临时展开")));
            QVERIFY(!dialog->findChild<QPushButton *>("addCondition")->isVisible());
            QCOMPARE(doc.bytes(),initial);
            dialog->reject();
        }
        // ACTUAL_WORK / ACTUAL_OCCUPANCY diagnostics select the keyed row; missing key stays group-level.
        {
            const auto rows=doc.records();
            int workLine1=0,workLine2=0,occLine1=0,occLine2=0;
            for(const auto &r:rows){
                if(r.at.section=="ACTUAL_WORK"){if(!workLine1)workLine1=r.at.line;else workLine2=r.at.line;}
                if(r.at.section=="ACTUAL_OCCUPANCY"){if(!occLine1)occLine1=r.at.line;else occLine2=r.at.line;}
            }
            QVERIFY(workLine1>0 && workLine2>workLine1 && occLine1>0 && occLine2>occLine1);
            auto dialog=makeDialog(presetFeatures(EditingDepth::L5));
            dialog->show();QTest::qWait(10);
            auto *work=dialog->findChild<QTableWidget *>("actualWorkTable");
            auto *occ=dialog->findChild<QTreeWidget *>("actualOccupancyTree");
            QVERIFY(work && occ);
            QCOMPARE(work->rowCount(),2);
            QCOMPARE(occ->topLevelItemCount(),2);
            pf::text::Diagnostic error;
            error.at.section="ACTUAL_WORK";error.at.entity="T1";error.at.line=workLine2;
            error.message="实际工作区间须有序、不重叠且在实绩范围内";
            dialog->focusError(error);QCoreApplication::processEvents();
            QCOMPARE(work->currentRow(),1);
            pf::text::Diagnostic missingWork=error;missingWork.at.line=0;
            dialog->focusError(missingWork);QCoreApplication::processEvents();
            QVERIFY(work->currentRow()<0);
            QVERIFY(work->selectedItems().isEmpty());
            error.at.section="ACTUAL_OCCUPANCY";error.at.line=occLine2;
            error.message="实际区间须有序且不重叠";
            dialog->focusError(error);QCoreApplication::processEvents();
            QCOMPARE(occ->currentItem(),occ->topLevelItem(1));
            pf::text::Diagnostic missingOcc=error;missingOcc.at.line=0;
            dialog->focusError(missingOcc);QCoreApplication::processEvents();
            QVERIFY(!occ->currentItem());
            QVERIFY(occ->selectedItems().isEmpty());
            dialog->reject();
        }
    }

    void formDisclosureModuleAndActualTables(){
        using namespace pf::ui;
        using namespace pf::ui::forms;
        QTemporaryDir dir;
        ProjectDocument doc;
        const auto path=dir.filePath("module-options.pfl");
        const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nE1 type=equipment name=\"泵\"\nE2 type=equipment name=\"吊车\"\nE3 type=equipment name=\"塔吊\"\n"
            "[EVENTS]\nEV9 name=\"移交\" status=planned time=2026-11-03T08:00\n"
            "[TASKS]\nT1 name=\"甲\" duration=4h\n"
            "[REQUIREMENTS]\nT1 E1 demand=2 occupancy=start phase_minutes=60\nT1 E2 demand=1\n";
        QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
        QVERIFY(doc.open(path).empty());
        // L3: new bindings only offer full/productive; existing advanced mode stays readable and is not converted.
        {
            TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
            options.features=presetFeatures(EditingDepth::L3);
            options.resources=*doc.snapshot()->model.availableResources;
            TaskDialog d(options,doc.snapshot()->model.tasks.first());
            d.show();QTest::qWait(10);
            d.findChild<QTabWidget *>("taskCategories")->setCurrentIndex(2);
            auto *table=d.findChild<QTableWidget *>("requirementTable");
            QCOMPARE(table->rowCount(),2);
            int rowE1=-1,rowE2=-1;
            for(int i=0;i<table->rowCount();++i){
                if(table->item(i,0)->text().contains("E1"))rowE1=i;
                if(table->item(i,0)->text().contains("E2"))rowE2=i;
            }
            QVERIFY(rowE1>=0 && rowE2>=0);
            auto *mode2=qobject_cast<QComboBox *>(table->cellWidget(rowE2,2));
            QVERIFY(mode2);
            QCOMPARE(mode2->currentData().toString(),QString("full"));
            QVERIFY(mode2->findData("start")<0 && mode2->findData("finish")<0 && mode2->findData("until_release")<0);
            QCOMPARE(mode2->count(),2);
            // Existing start-phase configuration is a read-only summary at L3:
            // the normal option list does not contain start/finish/until_release,
            // and the raw value remains preserved on save.
            auto *summaryPanel=table->cellWidget(rowE1,2);
            QVERIFY(summaryPanel);
            QVERIFY(!qobject_cast<QComboBox *>(summaryPanel));
            auto *summaryLabel=summaryPanel->findChild<QLabel *>("requirementOccupancySummary");
            QVERIFY(summaryLabel && summaryLabel->text().contains(QString::fromUtf8("开始阶段占用")) &&
                    summaryLabel->text().contains("60"));
            auto *detailsButton=summaryPanel->findChild<QPushButton *>("requirementOccupancyDetails");
            QVERIFY(detailsButton);
            detailsButton->click();QCoreApplication::processEvents();
            auto *notice=d.findChild<QLabel *>("summaryTempNotice");
            QVERIFY(notice && notice->isVisible() && notice->text().contains(QString::fromUtf8("只读摘要")) &&
                    notice->text().contains("60"));
            auto *phase=qobject_cast<QSpinBox *>(table->cellWidget(rowE1,3));
            QVERIFY(phase && phase->value()==60);
            QVERIFY(table->isColumnHidden(3));
            auto *ops=d.findChild<QListWidget *>("operationalResources");
            for(int i=0;i<ops->count();++i)if(ops->item(i)->text().contains(QString::fromUtf8("塔吊")))ops->item(i)->setCheckState(Qt::Checked);
            QCOMPARE(table->rowCount(),3);
            int rowE3=-1;
            for(int i=0;i<table->rowCount();++i)if(table->item(i,0)->text().contains("E3"))rowE3=i;
            QVERIFY(rowE3>=0);
            auto *mode3=qobject_cast<QComboBox *>(table->cellWidget(rowE3,2));
            QCOMPARE(mode3->count(),2);
            QCOMPARE(mode3->currentData().toString(),QString("productive"));
            QVERIFY(mode3->findData("start")<0 && mode3->findData("finish")<0 && mode3->findData("until_release")<0);
            // Renaming only must preserve the existing advanced occupancy value.
            const auto before=doc.bytes();
            d.findChild<QLineEdit *>("taskName")->setText(QString::fromUtf8("乙"));
            d.commit=[&]{
                auto edited=d.task();edited.id=1;
                return doc.editTask(edited,d.resourceIds(),false,false,false,
                    [&](const pf::text::Document &records){return d.relatedPlan(records,"T1");}).empty();
            };
            d.findChild<QPushButton *>("saveTask")->click();
            const auto saved=doc.bytes();
            QVERIFY2(saved.contains("T1 name=\"乙\""),qPrintable(QString::fromUtf8(saved)));
            QVERIFY2(saved.contains("T1 E1 demand=2 occupancy=start phase_minutes=60"),qPrintable(QString::fromUtf8(saved)));
            QVERIFY2(!saved.contains("T1 E1 demand=2 occupancy=full"),qPrintable(QString::fromUtf8(saved)));
            QVERIFY(doc.undo());QCOMPARE(doc.bytes(),before);
        }
        // L3 + PhaseOccupancy offers all five occupancy modes for new and existing bindings.
        {
            TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
            options.features=presetFeatures(EditingDepth::L3)|Feature::PhaseOccupancy;
            options.resources=*doc.snapshot()->model.availableResources;
            TaskDialog d(options,doc.snapshot()->model.tasks.first());
            d.show();QTest::qWait(10);
            d.findChild<QTabWidget *>("taskCategories")->setCurrentIndex(2);
            auto *table=d.findChild<QTableWidget *>("requirementTable");
            auto *ops=d.findChild<QListWidget *>("operationalResources");
            for(int i=0;i<ops->count();++i)if(ops->item(i)->text().contains(QString::fromUtf8("塔吊")))ops->item(i)->setCheckState(Qt::Checked);
            QCOMPARE(table->rowCount(),3);
            for(int row=0;row<table->rowCount();++row){
                auto *mode=qobject_cast<QComboBox *>(table->cellWidget(row,2));
                QVERIFY(mode);
                QCOMPARE(mode->count(),5);
                for(auto code:{"full","productive","start","finish","until_release"})QVERIFY(mode->findData(code)>=0);
            }
            d.reject();
        }
        // Resource form: "more settings" never exposes is_workface for equipment/crew.
        {
            BusinessContext context;
            context.allowedResourceTypes={"equipment","crew","access"};
            context.defaultResourceType="equipment";
            int visits=0;
            bool hiddenEquipment=false,hiddenCrew=false,visibleAccess=false,hiddenAgain=false;
            ModalSteps steps("resource workface gating",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->button(QMessageBox::Ok)->click();return;}
                auto *name=d->findChild<QLineEdit *>("name");
                auto *type=d->findChild<QComboBox *>("type");
                auto *more=d->findChild<QCheckBox *>("resourceMoreSettings");
                auto *workface=d->findChild<QCheckBox *>("is_workface");
                if(!name || !type || !more || !workface)return;
                ++visits;
                QVERIFY(workface->isHidden());
                more->setChecked(true);
                hiddenEquipment=workface->isHidden();
                type->setCurrentIndex(type->findData("crew"));
                hiddenCrew=workface->isHidden();
                type->setCurrentIndex(type->findData("access"));
                visibleAccess=!workface->isHidden();
                workface->setChecked(true);
                type->setCurrentIndex(type->findData("equipment"));
                hiddenAgain=workface->isHidden();
                name->setText(QString::fromUtf8("设备X"));
                d->accept();
            });
            const auto rev=doc.revision();
            editBusiness(nullptr,doc,"RESOURCES",{},nullptr,{},false,false,false,context);
            QCOMPARE(visits,1);
            QVERIFY(hiddenEquipment && hiddenCrew && visibleAccess && hiddenAgain);
            QCOMPARE(doc.revision(),rev+1);
            auto input=doc.snapshot();QVERIFY(input);
            const pf::Resource *created=nullptr;
            for(const auto &r:*input->model.availableResources)if(r.name==QString::fromUtf8("设备X"))created=&r;
            QVERIFY(created);
            QCOMPARE(created->type,pf::ResourceType::Equipment);
            QVERIFY(!created->servesAsWorkface());
            // No is_workface field was written for the equipment record.
            bool hasField=false;
            for(const auto &r:doc.records())
                if(r.at.section=="RESOURCES" && value(r,"name")==QString::fromUtf8("设备X"))hasField=r.fields.contains("is_workface");
            QVERIFY(!hasField);
        }
    }

    void formDisclosureActualTablesAndSixStates(){
        using namespace pf::ui;
        using namespace pf::ui::forms;
        QTemporaryDir dir;
        ProjectDocument doc;
        const auto path=dir.filePath("actual-tables.pfl");
        const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00 data_date=2026-12-08\n"
            "[RESOURCES]\nS1 type=workface name=\"区\"\n"
            "[TASKS]\nT1 name=\"甲\" duration=4h\n"
            "[ACTUALS]\nT1 status=in_progress start=2026-12-07T08:00\n"
            "[ACTUAL_WORK]\nT1 start=2026-12-07T08:00 finish=2026-12-07T09:00\n"
            "[ACTUAL_OCCUPANCY]\nT1 S1 start=2026-12-07T08:00 finish=2026-12-07T09:00\n";
        QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
        QVERIFY(doc.open(path).empty());
        // Existing records show summaries and survive state round trips.
        {
            TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
            options.features=presetFeatures(EditingDepth::L5);
            options.resources=*doc.snapshot()->model.availableResources;
            TaskDialog d(options,doc.snapshot()->model.tasks.first());
            d.show();QTest::qWait(10);
            d.findChild<QTabWidget *>("taskCategories")->setCurrentIndex(6);
            auto *work=d.findChild<QTableWidget *>("actualWorkTable");
            auto *occ=d.findChild<QTreeWidget *>("actualOccupancyTree");
            auto *workSummary=d.findChild<QLabel *>("actualWorkSummary");
            auto *occSummary=d.findChild<QLabel *>("actualOccupancySummary");
            auto *status=d.findChild<QComboBox *>("actualStatus");
            QVERIFY(work&&occ&&workSummary&&occSummary&&status);
            QVERIFY(work->isVisible() && occ->isVisible());
            QVERIFY(workSummary->isVisible() && workSummary->text().contains("1"));
            QVERIFY(occSummary->isVisible() && occSummary->text().contains("1"));
            status->setCurrentIndex(status->findData("unknown"));QCoreApplication::processEvents();
            QVERIFY(work->rowCount()==1 && occ->topLevelItemCount()==1);
            status->setCurrentIndex(status->findData("in_progress"));QCoreApplication::processEvents();
            QVERIFY(work->rowCount()==1 && occ->topLevelItemCount()==1);
            QVERIFY(work->isVisible() && occ->isVisible());
            d.reject();
        }
        // Empty tables collapse independently; each add entry is keyboard reachable and focuses its first editor.
        {
            const auto emptyPath=dir.filePath("actual-empty.pfl");
            ProjectDocument emptyDoc;
            const QByteArray emptyBase="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00 data_date=2026-12-07\n"
                "[RESOURCES]\nS1 type=workface name=\"区\"\n[TASKS]\nT1 name=\"甲\" duration=4h\n"
                "[ACTUALS]\nT1 status=in_progress start=2026-12-07T08:00\n";
            QVERIFY(ProjectDocument::writeNewFile(emptyPath,emptyBase).empty());
            QVERIFY(emptyDoc.open(emptyPath).empty());
            TaskDialog::Options options;options.document=&emptyDoc;options.dayStart=QTime(8,0);
            options.features=presetFeatures(EditingDepth::L5);
            options.resources=*emptyDoc.snapshot()->model.availableResources;
            options.batchRelated=[](QWidget *,const ProjectDocument &,QString section,std::optional<pf::text::Record>,
                                    QVector<ProjectDocument::Change> &batch,QString owner,bool){
                pf::text::Record r;r.at.section=section;
                r.fields["@id"].value=owner;
                if(section=="ACTUAL_OCCUPANCY"){
                    r.fields["@resource"].value="S1";
                    r.fields["start"].value="2026-12-07T08:00";
                    r.fields["finish"].value="2026-12-07T09:00";
                }
                batch.append(ProjectDocument::Change{std::nullopt,r});
                return true;
            };
            TaskDialog d(options,emptyDoc.snapshot()->model.tasks.first());
            d.show();QTest::qWait(10);
            d.findChild<QTabWidget *>("taskCategories")->setCurrentIndex(6);
            auto *work=d.findChild<QTableWidget *>("actualWorkTable");
            auto *occ=d.findChild<QTreeWidget *>("actualOccupancyTree");
            auto *addWork=d.findChild<QPushButton *>("addActualWork");
            auto *addOcc=d.findChild<QPushButton *>("addActualOccupancy");
            auto *removeWork=d.findChild<QPushButton *>("removeActualWork");
            QVERIFY(work&&occ&&addWork&&addOcc&&removeWork);
            QVERIFY(!work->isVisible() && !occ->isVisible());
            QVERIFY(addWork->isVisible() && addOcc->isVisible());
            QCOMPARE(addWork->focusPolicy(),Qt::StrongFocus);
            QCOMPARE(addOcc->focusPolicy(),Qt::StrongFocus);
            QVERIFY(addWork->isEnabled() && addOcc->isEnabled());
            addWork->click();QCoreApplication::processEvents();
            QVERIFY(work->isVisible() && !occ->isVisible());
            QCOMPARE(work->rowCount(),1);
            QVERIFY(QApplication::focusWidget()==work->cellWidget(0,0) ||
                    d.focusWidget()==work->cellWidget(0,0));
            // Removing the only row collapses the work table again.
            work->setCurrentCell(0,0);
            removeWork->click();QCoreApplication::processEvents();
            QVERIFY(!work->isVisible());
            addOcc->click();QCoreApplication::processEvents();
            QVERIFY(occ->isVisible() && !work->isVisible());
            QCOMPARE(occ->topLevelItemCount(),1);
            QVERIFY(occ->currentItem()==occ->topLevelItem(0));
            QVERIFY(QApplication::focusWidget()==occ || d.focusWidget()==occ || occ->hasFocus());
            d.reject();
        }
        // Task dialog and generic form share immediate validation for six-state data.
        const auto statePath=dir.filePath("actual-six-states.pfl");
        ProjectDocument stateDoc;
        const QByteArray stateBase="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-12-07T08:00 data_date=2026-12-08\n"
            "[RESOURCES]\nS1 type=workface name=\"区\"\n[TASKS]\nT1 name=\"甲\" duration=4h\n";
        QVERIFY(ProjectDocument::writeNewFile(statePath,stateBase).empty());
        QVERIFY(stateDoc.open(statePath).empty());
        struct Case{QString state;bool start;bool finish;bool resume;QString startTime;QString finishTime;QString resumeTime;QString completed;QString remaining;QString crew;};
        const QVector<Case> cases{
            {"unknown",true,false,false,"2026-12-07T08:00",{} ,{},"0",{} ,{}},
            {"not_started",false,false,false,{} ,{} ,{} ,{},"30",{}},
            {"in_progress",true,false,false,"2026-12-07T08:00",{} ,{} ,{},"0",{}},
            {"suspended",true,false,true,"2026-12-07T08:00",{} ,"2026-12-07T09:00",{} ,{} ,{}},
            {"completed",true,true,false,"2026-12-07T08:00","2026-12-07T09:00",{},"0","30",{}},
            {"cancelled",true,false,false,"2026-12-07T08:00",{} ,{} ,{} ,{} ,{}}
        };
        for(const auto &c:cases){
            TaskDialog::Options options;options.document=&stateDoc;options.dayStart=QTime(8,0);
            options.resources=*stateDoc.snapshot()->model.availableResources;
            TaskDialog td(options,stateDoc.snapshot()->model.tasks.first());
            td.show();QTest::qWait(5);
            td.findChild<QTabWidget *>("taskCategories")->setCurrentIndex(6);
            auto *tStatus=td.findChild<QComboBox *>("actualStatus");
            tStatus->setCurrentIndex(tStatus->findData(c.state));
            auto *tStartEnabled=td.findChild<QCheckBox *>("actualStartEnabled");
            auto *tFinishEnabled=td.findChild<QCheckBox *>("actualFinishEnabled");
            auto *tResumeEnabled=td.findChild<QCheckBox *>("actualResumeEnabled");
            tStartEnabled->setChecked(c.start);
            tFinishEnabled->setChecked(c.finish);
            tResumeEnabled->setChecked(c.resume);
            if(c.start && !c.startTime.isEmpty())
                td.findChild<QDateTimeEdit *>("actualStart")->setDateTime(pf::civil(QDate::fromString(c.startTime.left(10),Qt::ISODate),QTime::fromString(c.startTime.mid(11),"HH:mm")));
            if(c.finish && !c.finishTime.isEmpty())
                td.findChild<QDateTimeEdit *>("actualFinish")->setDateTime(pf::civil(QDate::fromString(c.finishTime.left(10),Qt::ISODate),QTime::fromString(c.finishTime.mid(11),"HH:mm")));
            if(c.resume && !c.resumeTime.isEmpty())
                td.findChild<QDateTimeEdit *>("actualResume")->setDateTime(pf::civil(QDate::fromString(c.resumeTime.left(10),Qt::ISODate),QTime::fromString(c.resumeTime.mid(11),"HH:mm")));
            td.findChild<QLineEdit *>("actualCompleted")->setText(c.completed);
            td.findChild<QLineEdit *>("actualRemaining")->setText(c.remaining);
            if(!c.crew.isEmpty()){
                auto *crew=td.findChild<QComboBox *>("actualCrew");
                crew->setCurrentIndex(std::max(0,crew->findData(c.crew)));
            }
            QCoreApplication::processEvents();
            auto *tNotice=td.findChild<QLabel *>("actualValidationNotice");
            const QString taskError=(tNotice && tNotice->isVisible())?tNotice->text():QString();
            td.reject();

            // Generic entry with the same six-state data.
            QString genericError;
            ModalSteps steps("six-state generic "+c.state,[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->button(QMessageBox::Ok)->click();return;}
                auto *gStatus=d->findChild<QComboBox *>("status");
                auto *gStartEnabled=d->findChild<QCheckBox *>("startEnabled");
                auto *gFinishEnabled=d->findChild<QCheckBox *>("finishEnabled");
                auto *gResumeEnabled=d->findChild<QCheckBox *>("resumeEnabled");
                auto *gCompleted=d->findChild<QLineEdit *>("completed");
                auto *gRemaining=d->findChild<QLineEdit *>("remaining_minutes");
                auto *gCrew=d->findChild<QComboBox *>("crew");
                if(!gStatus || !gStartEnabled || !gFinishEnabled || !gResumeEnabled || !gCompleted || !gRemaining || !gCrew)return;
                auto *gTask=d->findChild<QComboBox *>("@id");
                if(gTask)gTask->setCurrentIndex(std::max(0,gTask->findData("T1")));
                gStatus->setCurrentIndex(gStatus->findData(c.state));
                gStartEnabled->setChecked(c.start);
                gFinishEnabled->setChecked(c.finish);
                gResumeEnabled->setChecked(c.resume);
                if(c.start && !c.startTime.isEmpty())
                    d->findChild<QDateTimeEdit *>("start")->setDateTime(pf::civil(QDate::fromString(c.startTime.left(10),Qt::ISODate),QTime::fromString(c.startTime.mid(11),"HH:mm")));
                if(c.finish && !c.finishTime.isEmpty())
                    d->findChild<QDateTimeEdit *>("finish")->setDateTime(pf::civil(QDate::fromString(c.finishTime.left(10),Qt::ISODate),QTime::fromString(c.finishTime.mid(11),"HH:mm")));
                if(c.resume && !c.resumeTime.isEmpty())
                    d->findChild<QDateTimeEdit *>("resume")->setDateTime(pf::civil(QDate::fromString(c.resumeTime.left(10),Qt::ISODate),QTime::fromString(c.resumeTime.mid(11),"HH:mm")));
                gCompleted->setText(c.completed);
                gRemaining->setText(c.remaining);
                if(!c.crew.isEmpty())gCrew->setCurrentIndex(std::max(0,gCrew->findData(c.crew)));
                QCoreApplication::processEvents();
                auto *hint=d->findChild<QLabel *>("actualTimeHint");
                genericError=hint?hint->text():QString();
                d->reject();
            });
            editBusiness(nullptr,stateDoc,"ACTUALS",{});
            QVERIFY2(taskError==genericError,qPrintable(QString("state=%1 task=%2 generic=%3").arg(c.state,taskError,genericError)));
            if(c.state=="unknown" && c.completed=="0")QVERIFY(taskError.contains(QString::fromUtf8("完成量")));
            if(c.state=="in_progress")QVERIFY(taskError.contains(QString::fromUtf8("剩余分钟")));
        }
    }

    void formDisclosureSingleModulesAndTypes(){
        using namespace pf::ui;
        struct Kind{const char *token;pf::ActivityType type;bool summary;};
        const QVector<Kind> kinds{
            {"work",pf::ActivityType::Construction,false},
            {"wait",pf::ActivityType::Waiting,false},
            {"milestone",pf::ActivityType::Milestone,false},
            {"summary",pf::ActivityType::Construction,true}
        };
        auto makeTask=[](const Kind &kind){
            pf::Activity task;task.id=1;task.name="甲";task.durationMinutes=kind.type==pf::ActivityType::Milestone?0:480;
            task.type=kind.type;task.calendar=kind.type==pf::ActivityType::Waiting?pf::CalendarType::Elapsed:pf::CalendarType::Working;
            if(kind.type==pf::ActivityType::Milestone){task.eventStatus=pf::EventStatus::Planned;}
            return task;
        };
        auto makeOptions=[&](bool summary){
            TaskDialog::Options options;options.dayStart=QTime(8,0);
            if(summary)options.descendants={2};
            return options;
        };
        // Only Calendar: waiting uses elapsed time, milestones show event time by status, summary hides production.
        {
            TaskDialog::Options base=makeOptions(false);
            base.features=alwaysFeatures()|moduleFeatures({"calendar"});
            for(const auto &kind:kinds){
                auto options=base;if(kind.summary)options.descendants={2};
                TaskDialog d(options,makeTask(kind));
                d.show();QTest::qWait(3);
                auto *tabs=d.findChild<QTabWidget *>("taskCategories");
                auto *cal=d.findChild<QComboBox *>("taskCalendar");
                auto *earliest=d.findChild<QCheckBox *>("earliestEnabled");
                auto *eventStatus=d.findChild<QComboBox *>("eventStatus");
                auto *eventTime=d.findChild<QDateTimeEdit *>("eventTime");
                auto *mode=d.findChild<QComboBox *>("taskMode");
                auto *quantity=d.findChild<QLineEdit *>("taskQuantity");
                auto *forecast=d.findChild<QLabel *>("taskForecast");
                auto *type=d.findChild<QComboBox *>("taskType");
                QVERIFY(tabs&&cal&&earliest&&eventStatus&&eventTime&&mode&&quantity&&forecast&&type);
                tabs->setCurrentIndex(0);QCoreApplication::processEvents();
                bool plannedEventShown=false,derivedEventHidden=false;
                if(kind.type==pf::ActivityType::Milestone){
                    eventStatus->setCurrentIndex(eventStatus->findData("planned"));QCoreApplication::processEvents();
                    plannedEventShown=eventStatus->isVisible() && eventTime->isVisible();
                    eventStatus->setCurrentIndex(eventStatus->findData("derived"));QCoreApplication::processEvents();
                    derivedEventHidden=!eventTime->isVisible();
                }
                tabs->setCurrentIndex(1);QCoreApplication::processEvents();
                if(kind.type==pf::ActivityType::Waiting){
                    QVERIFY(!cal->isVisible() && !mode->isVisible() && !quantity->isVisible());
                    QVERIFY(forecast->isVisible() && forecast->text().contains(QString::fromUtf8("等待")));
                    QCOMPARE(d.task().calendar,pf::CalendarType::Elapsed);
                }else if(kind.type==pf::ActivityType::Milestone){
                    QVERIFY(!cal->isVisible());
                    QVERIFY(!mode->isVisible() && !quantity->isVisible());
                    QVERIFY(plannedEventShown && derivedEventHidden);
                }else if(kind.summary){
                    QVERIFY(!type->isEnabled());
                    QVERIFY(!mode->isVisible() && !quantity->isVisible());
                    QVERIFY(d.isSummary());
                }else{
                    QVERIFY(cal->isVisible() && cal->isEnabled());
                    QVERIFY(earliest->isVisible());
                    QVERIFY(mode->isVisible() && !quantity->isVisible());
                    QCOMPARE(d.task().calendar,pf::CalendarType::Working);
                }
                QVERIFY(tabs->isTabVisible(0) && tabs->isTabVisible(1));
                d.reject();
            }
        }
        // Only Crew: work exposes trade/policy under advanced; waiting/milestone do not; summary stays non-production.
        {
            TaskDialog::Options base=makeOptions(false);
            base.features=alwaysFeatures()|moduleFeatures({"crew"});
            for(const auto &kind:kinds){
                auto options=base;if(kind.summary)options.descendants={2};
                TaskDialog d(options,makeTask(kind));
                d.show();QTest::qWait(3);
                auto *tabs=d.findChild<QTabWidget *>("taskCategories");
                auto *advanced=d.findChild<QCheckBox *>("taskAdvanced");
                auto *trade=d.findChild<QComboBox *>("taskTrade");
                auto *policy=d.findChild<QComboBox *>("crewPolicy");
                auto *process=d.findChild<QComboBox *>("processTemplate");
                auto *mode=d.findChild<QComboBox *>("taskMode");
                auto *quantity=d.findChild<QLineEdit *>("taskQuantity");
                QVERIFY(tabs&&advanced&&trade&&policy&&process&&mode&&quantity);
                tabs->setCurrentIndex(0);QCoreApplication::processEvents();
                QVERIFY(advanced->isVisible());
                advanced->setChecked(true);QCoreApplication::processEvents();
                QVERIFY(!process->isVisible());
                const bool tradeVisible=trade->isVisible(),policyVisible=policy->isVisible();
                tabs->setCurrentIndex(1);QCoreApplication::processEvents();
                if(kind.type==pf::ActivityType::Construction && !kind.summary){
                    QVERIFY(tradeVisible && policyVisible);
                    QVERIFY(mode->isVisible() && !quantity->isVisible());
                }else if(kind.type==pf::ActivityType::Waiting || kind.type==pf::ActivityType::Milestone){
                    QVERIFY(!tradeVisible && !policyVisible);
                    QVERIFY(!mode->isVisible() && !quantity->isVisible());
                }else{
                    QVERIFY(!mode->isVisible() && !quantity->isVisible());
                }
                d.reject();
            }
        }
        // Only Process library: process selector follows execution capability; production stays hidden in fixed mode.
        {
            TaskDialog::Options base=makeOptions(false);
            base.features=alwaysFeatures()|moduleFeatures({"processLibrary"});
            for(const auto &kind:kinds){
                auto options=base;if(kind.summary)options.descendants={2};
                TaskDialog d(options,makeTask(kind));
                d.show();QTest::qWait(3);
                auto *tabs=d.findChild<QTabWidget *>("taskCategories");
                auto *advanced=d.findChild<QCheckBox *>("taskAdvanced");
                auto *process=d.findChild<QComboBox *>("processTemplate");
                auto *sync=d.findChild<QCheckBox *>("taskSyncProcess");
                auto *trade=d.findChild<QComboBox *>("taskTrade");
                auto *mode=d.findChild<QComboBox *>("taskMode");
                auto *quantity=d.findChild<QLineEdit *>("taskQuantity");
                QVERIFY(tabs&&advanced&&process&&sync&&trade&&mode&&quantity);
                tabs->setCurrentIndex(0);QCoreApplication::processEvents();
                QVERIFY(advanced->isVisible());
                advanced->setChecked(true);QCoreApplication::processEvents();
                QVERIFY(!trade->isVisible());
                QVERIFY(!sync->isVisible());
                const bool processVisible=process->isVisible();
                tabs->setCurrentIndex(1);QCoreApplication::processEvents();
                if(kind.type==pf::ActivityType::Construction && !kind.summary){
                    QVERIFY(processVisible);
                    QVERIFY(mode->isVisible() && !quantity->isVisible());
                }else if(kind.type==pf::ActivityType::Waiting){
                    QVERIFY(processVisible);
                    QVERIFY(!mode->isVisible() && !quantity->isVisible());
                }else{
                    QVERIFY(!processVisible);
                    QVERIFY(!mode->isVisible() && !quantity->isVisible());
                }
                d.reject();
            }
        }
    }

    void formDisclosureGuiExamplesAndCli(){
        using namespace pf::ui;
        ProgressiveSettings settings;
        struct Example{QString file;int exitCode;};
        const QVector<Example> examples{{"progressive-03.pfl",0},{"04-site-constraints.pfl",0},
                                        {"construction.pfl",0},{"coverage.pfl",10}};
        auto normalized=[](const QByteArray &output,int exitCode){
            QJsonParseError parse{};
            const auto root=QJsonDocument::fromJson(output,&parse).object();
            QJsonObject out;
            out["exitCode"]=exitCode;
            out["parseError"]=int(parse.error);
            for(const auto &key:{"status","complete","diagnostics","resource_usage","violations","impossible"})
                if(root.contains(key))out[QString::fromLatin1(key)]=root.value(key);
            QJsonArray tasks;
            for(const auto &entry:root.value("tasks").toArray()){
                const auto task=entry.toObject();
                QJsonObject item;
                for(const auto &key:{"id","kind","execution_status","event_status","forecast","crew_id",
                                     "occupancy","bound_resource_ids","pending","pending_reason","reason"})
                    if(task.contains(key))item[QString::fromLatin1(key)]=task.value(key);
                tasks.append(item);
            }
            out["tasks"]=tasks;
            QStringList pending;
            for(const auto &v:root.value("pending_task_ids").toArray())pending<<v.toString();
            pending.sort();
            QJsonArray sorted;for(const auto &id:pending)sorted.append(id);
            out["pending_task_ids"]=sorted;
            return out;
        };
        auto runCli=[&](const QString &file)->QJsonDocument{
            TestCli cli;
            if(!cli.run({"solve",file,"--json"},30000))return {};
            QJsonObject root;
            root["exitCode"]=cli.exitCode();
            root["output"]=QString::fromUtf8(cli.readAllStandardOutput());
            return QJsonDocument(root);
        };
        auto cliResult=[&](const QString &file,int expectedExit){
            TestCli cli;
            const bool finished=cli.run({"solve",file,"--json"},30000);
            QJsonObject result;
            result["finished"]=finished;
            result["exitCode"]=cli.exitCode();
            result["normalized"]=normalized(cli.readAllStandardOutput(),cli.exitCode()).toVariantMap().isEmpty()
                ? QJsonObject{} : QJsonValue::fromVariant(normalized(cli.readAllStandardOutput(),cli.exitCode()).toVariantMap()).toObject();
            if(cli.exitCode()!=expectedExit)result["normalized"]=QJsonObject{};
            return result;
        };
        for(const auto &example:examples){
            const auto source=QString(EXAMPLES_DIR)+example.file;
            const auto path=settings.dir.filePath("gui-"+example.file);
            QFile::remove(path);
            QVERIFY(QFile::copy(source,path));
            const auto original=readFileBytes(path);
            QVERIFY(!original.isEmpty());
            {
                PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
                w.resize(1320,820);w.show();QTest::qWait(20);
                const auto baselineBytes=w.documentBytes();
                const auto baselineRev=w.documentRevision();
                const auto baselineUndo=w.undoDepth();
                const auto baselineCounters=w.runtimeCounters();
                for(auto depth:{EditingDepth::L0,EditingDepth::L2,EditingDepth::L3,EditingDepth::L5,EditingDepth::L1}){
                    w.applyEditingDepthPreset(depth);QTest::qWait(5);
                    QCOMPARE(w.documentBytes(),baselineBytes);
                    QCOMPARE(w.documentRevision(),baselineRev);
                    QCOMPARE(w.undoDepth(),baselineUndo);
                    QCOMPARE(w.runtimeCounters().transactions,baselineCounters.transactions);
                    QCOMPARE(w.runtimeCounters().saves,baselineCounters.saves);
                    QCOMPARE(w.runtimeCounters().solveStarts,baselineCounters.solveStarts);
                }
                w.applyEditingDepthPreset(EditingDepth::L5);QTest::qWait(10);
                auto *rows=w.findChild<QTreeWidget *>("taskTree");
                QVERIFY(rows && rows->topLevelItemCount()>0);
                const auto t1=rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0);
                rows->setCurrentItem(t1.isEmpty()?rows->topLevelItem(0):t1.first());
                bool dialogSeen=false,temporaryTried=false,temporaryRestored=false,handled=false;
                ModalSteps steps("examples "+example.file,[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){box->reject();return;}
                    if(d->objectName()!="taskEditor")return;
                    if(handled)return;
                    handled=true;
                    dialogSeen=true;
                    auto *name=d->findChild<QLineEdit *>("taskName");
                    if(!name)return;
                    const auto beforeName=name->text();
                    const auto beforeDuration=d->findChild<QDoubleSpinBox *>("durationValue")?d->findChild<QDoubleSpinBox *>("durationValue")->text():QString();
                    QPushButton *link=nullptr;
                    for(auto *button:d->findChildren<QPushButton *>())
                        if(button->property("inForm").isValid() && button->objectName().startsWith("summaryLink") &&
                           button->isVisible() && button->isEnabled()){link=button;break;}
                    if(link){
                        temporaryTried=true;
                        QTest::mouseClick(link,Qt::LeftButton);
                        QCoreApplication::processEvents();
                        if(!d->isVisible()){
                            auto *back=w.findChild<QToolButton *>("temporaryViewReturn");
                            if(back && back->isVisible())back->click();
                            QCoreApplication::processEvents();
                        }
                        temporaryRestored=d->isVisible() && name->text()==beforeName &&
                            (!d->findChild<QDoubleSpinBox *>("durationValue") ||
                             d->findChild<QDoubleSpinBox *>("durationValue")->text()==beforeDuration);
                    }
                    if(d->isVisible())d->reject();
                });
                auto *edit=w.findChild<QAction *>("editTaskAction");
                QVERIFY(edit && edit->isEnabled());
                edit->trigger();QTest::qWait(20);
                QVERIFY(dialogSeen);
                QVERIFY2(temporaryTried,qPrintable("each example must expose a real temporary-expand entry: "+example.file));
                QVERIFY2(temporaryRestored,"temporary expand/return must keep dialog inputs");
                QCOMPARE(w.documentBytes(),original);
                QCOMPARE(w.documentRevision(),baselineRev);
                QCOMPARE(w.undoDepth(),baselineUndo);
                QCOMPARE(w.runtimeCounters().transactions,baselineCounters.transactions);
                QCOMPARE(w.runtimeCounters().saves,baselineCounters.saves);
                QCOMPARE(w.runtimeCounters().solveStarts,baselineCounters.solveStarts);
            }
            QCOMPARE(readFileBytes(path),original);
            const auto originalCli=cliResult(source,example.exitCode);
            const auto copyCli=cliResult(path,example.exitCode);
            QVERIFY(originalCli.value("finished").toBool());
            QCOMPARE(originalCli.value("exitCode").toInt(),example.exitCode);
            QCOMPARE(copyCli.value("exitCode").toInt(),example.exitCode);
            QCOMPARE(copyCli.value("normalized").toObject(),originalCli.value("normalized").toObject());
        }
        // progressive-03 rename-only via real desktop entry, save/reopen, paired records and same-version CLI.
        {
            const auto path=settings.dir.filePath("gui-rename-progressive-03.pfl");
            const auto originalPath=settings.dir.filePath("gui-rename-progressive-03.orig.pfl");
            QFile::remove(path);QFile::remove(originalPath);
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-03.pfl",path));
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"progressive-03.pfl",originalPath));
            ProjectDocument before;QVERIFY(before.open(path).empty());
            const QString newName=QString::fromUtf8("一层安装（仅改名）");
            {
                PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
                w.resize(1320,820);w.show();QTest::qWait(20);
                w.applyEditingDepthPreset(EditingDepth::L5);QTest::qWait(10);
                auto *rows=w.findChild<QTreeWidget *>("taskTree");
                QVERIFY(rows && rows->topLevelItemCount()>0);
                const auto t1=rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0);
                QVERIFY(!t1.isEmpty());
                rows->setCurrentItem(t1.first());
                ModalSteps steps("rename progressive-03",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){box->reject();return;}
                    auto *name=d->findChild<QLineEdit *>("taskName");
                    if(!name)return;
                    name->setText(newName);
                    d->findChild<QPushButton *>("saveTask")->click();
                });
                w.findChild<QAction *>("editTaskAction")->trigger();
                QTest::qWait(30);
                w.findChild<QAction *>("saveProject")->trigger();
                QTest::qWait(30);
            }
            ProjectDocument after;QVERIFY(after.open(path).empty());
            QCOMPARE(after.bytes(),readFileBytes(path));
            const auto compared=compareRenamedDocuments(before,after,"T1",newName);
            QVERIFY2(compared.ok,qPrintable(compared.firstDiff));
            // Old constraints/default keys/identity/order are retained by the field comparator.
            bool hasRequirement=false,hasDefaultlessTask=false;
            for(const auto &r:after.records()){
                if(r.at.section=="REQUIREMENTS")hasRequirement=true;
                if(r.at.section=="TASKS" && r.at.entity=="T2" && !r.fields.contains("duration"))hasDefaultlessTask=true;
            }
            QVERIFY(hasRequirement);
            Q_UNUSED(hasDefaultlessTask);
            QString beforeReason,afterReason;
            const auto beforeCli=runCliSolveNormalized(originalPath,{},&beforeReason);
            QVERIFY2(!beforeCli.isEmpty(),qPrintable(beforeReason));
            const auto afterCli=runCliSolveNormalized(path,{},&afterReason);
            QVERIFY2(!afterCli.isEmpty(),qPrintable(afterReason));
            QVERIFY2(afterCli==beforeCli,
                     qPrintable(QString("progressive-03 仅改名 CLI 变化：%1")
                         .arg(QString::fromUtf8(QJsonDocument(afterCli).toJson(QJsonDocument::Compact)))));
            TestCli cli;QVERIFY(cli.run({"solve",path,"--json"},30000));QCOMPARE(cli.exitCode(),0);
            const auto root=QJsonDocument::fromJson(cli.readAllStandardOutput()).object();
            QJsonObject t1Forecast,t2Forecast;
            QStringList t1Resources,t2Resources;
            for(const auto &entry:root.value("tasks").toArray()){
                const auto task=entry.toObject();
                const auto id=task.value("id").toString();
                if(id=="T1"){t1Forecast=task.value("forecast").toObject();for(auto v:task.value("bound_resource_ids").toArray())t1Resources<<v.toString();}
                if(id=="T2"){t2Forecast=task.value("forecast").toObject();for(auto v:task.value("bound_resource_ids").toArray())t2Resources<<v.toString();}
            }
            QVERIFY(t1Forecast.value("start").isString() && t1Forecast.value("finish").isString());
            QVERIFY(t2Forecast.value("start").isString() && t2Forecast.value("finish").isString());
            const auto t1Start=QDateTime::fromString(t1Forecast.value("start").toString(),Qt::ISODate);
            const auto t1Finish=QDateTime::fromString(t1Forecast.value("finish").toString(),Qt::ISODate);
            const auto t2Start=QDateTime::fromString(t2Forecast.value("start").toString(),Qt::ISODate);
            const auto t2Finish=QDateTime::fromString(t2Forecast.value("finish").toString(),Qt::ISODate);
            QVERIFY(t1Start.isValid() && t1Finish.isValid() && t2Start.isValid() && t2Finish.isValid());
            QVERIFY2(t1Finish<=t2Start || t2Finish<=t1Start,"shared E1 tasks must not overlap");
            QVERIFY(t1Resources.contains("E1") && t2Resources.contains("E1"));
        }
        // 04-site-constraints.pfl real PFL occupancy change: only the targeted requirement changes.
        {
            const auto path=settings.dir.filePath("gui-occupancy-04.pfl");
            const auto originalPath=settings.dir.filePath("gui-occupancy-04.orig.pfl");
            QFile::remove(path);QFile::remove(originalPath);
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"04-site-constraints.pfl",path));
            QVERIFY(QFile::copy(QString(EXAMPLES_DIR)+"04-site-constraints.pfl",originalPath));
            ProjectDocument before;QVERIFY(before.open(path).empty());
            {
                PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
                w.resize(1320,820);w.show();QTest::qWait(20);
                w.applyEditingDepthPreset(EditingDepth::L5);QTest::qWait(10);
                auto *rows=w.findChild<QTreeWidget *>("taskTree");
                QVERIFY(rows && rows->topLevelItemCount()>0);
                const auto t1=rows->findItems("T1",Qt::MatchExactly|Qt::MatchRecursive,0);
                QVERIFY(!t1.isEmpty());
                rows->setCurrentItem(t1.first());
                bool changed=false;
                ModalSteps steps("occupancy progressive-04",[&](QDialog *d){
                    if(auto *box=qobject_cast<QMessageBox *>(d)){box->reject();return;}
                    if(d->objectName()!="taskEditor")return;
                    auto *tabs=d->findChild<QTabWidget *>("taskCategories");
                    auto *table=d->findChild<QTableWidget *>("requirementTable");
                    if(!tabs || !table)return;
                    tabs->setCurrentIndex(2);QCoreApplication::processEvents();
                    for(int i=0;i<table->rowCount();++i){
                        if(!table->item(i,0) || !table->item(i,0)->text().contains("E2"))continue;
                        auto *mode=qobject_cast<QComboBox *>(table->cellWidget(i,2));
                        if(!mode)continue;
                        QCOMPARE(mode->currentData().toString(),QString("productive"));
                        mode->setCurrentIndex(mode->findData("full"));
                        changed=true;
                        break;
                    }
                    d->findChild<QPushButton *>("saveTask")->click();
                });
                w.findChild<QAction *>("editTaskAction")->trigger();
                QTest::qWait(30);
                QVERIFY(changed);
                w.findChild<QAction *>("saveProject")->trigger();
                QTest::qWait(30);
            }
            ProjectDocument after;QVERIFY(after.open(path).empty());
            QCOMPARE(after.bytes(),readFileBytes(path));
            const auto a=before.records(),b=after.records();
            auto field=[](const pf::text::Record &r,const QString &key){return r.fields.value(key).value;};
            QCOMPARE(a.size(),b.size());
            int changedRecords=0;bool targetChanged=false;
            for(int i=0;i<a.size();++i){
                if(a.at(i).at.section!=b.at(i).at.section || a.at(i).at.entity!=b.at(i).at.entity){
                    QFAIL("occupancy change must preserve record identity and order");
                }
                bool same=a.at(i).fields.size()==b.at(i).fields.size();
                if(same)for(const auto &key:a.at(i).fields.keys())
                    if(!b.at(i).fields.contains(key) || field(a.at(i),key)!=field(b.at(i),key))same=false;
                if(same)continue;
                ++changedRecords;
                if(a.at(i).at.section=="REQUIREMENTS" && field(a.at(i),"@resource")=="E2"){
                    targetChanged=true;
                    QVERIFY(!b.at(i).fields.contains("occupancy"));
                    QCOMPARE(field(b.at(i),"@id"),field(a.at(i),"@id"));
                    QCOMPARE(field(a.at(i),"occupancy"),QString("productive"));
                }
            }
            QCOMPARE(changedRecords,1);
            QVERIFY(targetChanged);
            QVERIFY(after.bytes().contains("T1 S3 occupancy=full"));
            QString reason;
            QVERIFY2(!runCliSolveNormalized(originalPath,{},&reason).isEmpty(),qPrintable(reason));
            QVERIFY2(!runCliSolveNormalized(path,{},&reason).isEmpty(),qPrintable(reason));
        }
    }

    void unifiedDisclosureOptionRules(){
        using namespace pf::ui;
        pf::Activity work;work.id=1;work.name="甲";work.durationMinutes=480;work.type=pf::ActivityType::Construction;
        const auto caps=TaskCapabilities::forType(work.type,false);
        const auto base=alwaysFeatures();
        QCOMPARE(taskModeOption("fixed",base,caps,false).state,OptionState::Enabled);
        QCOMPARE(taskModeOption("estimate",base,caps,false).state,OptionState::Enabled);
        QCOMPARE(taskModeOption("physical",base,caps,false).state,OptionState::Hidden);
        QCOMPARE(taskModeOption("quantity",base,caps,false).state,OptionState::Hidden);
        const auto l2=presetFeatures(EditingDepth::L2);
        QCOMPARE(taskModeOption("physical",l2,caps,false).state,OptionState::Enabled);
        QCOMPARE(taskModeOption("quantity",l2,caps,false).state,OptionState::Hidden);
        const auto l3=presetFeatures(EditingDepth::L3);
        QCOMPARE(taskModeOption("quantity",l3,caps,false).state,OptionState::Enabled);
        const auto onlyEquipment=resolveEditingFeatures(true,EditingDepth::L1,{"equipment"});
        QCOMPARE(taskModeOption("quantity",onlyEquipment,caps,false).state,OptionState::Hidden);
        QCOMPARE(taskModeOption("physical",onlyEquipment,caps,false).state,OptionState::Hidden);
        const auto onlyCrew=resolveEditingFeatures(true,EditingDepth::L1,{"crew"});
        QCOMPARE(taskModeOption("quantity",onlyCrew,caps,false).state,OptionState::Enabled);
        QCOMPARE(taskModeOption("physical",onlyCrew,caps,false).state,OptionState::Hidden);
        const auto onlyTime=resolveEditingFeatures(true,EditingDepth::L1,{"calendar"});
        QCOMPARE(taskModeOption("physical",onlyTime,caps,false).state,OptionState::Enabled);
        QCOMPARE(taskModeOption("quantity",onlyTime,caps,false).state,OptionState::Hidden);
        pf::Activity inspected=work;inspected.type=pf::ActivityType::Inspection;
        const auto inspectedCaps=TaskCapabilities::forType(inspected.type,false);
        QCOMPARE(taskModeOption("fixed",l3,inspectedCaps,false).state,OptionState::Hidden);
        QCOMPARE(taskModeOption("estimate",l3,inspectedCaps,false).state,OptionState::Hidden);
        QCOMPARE(taskTypeOption(l2,caps,false).state,OptionState::Enabled);
        QCOMPARE(taskTypeOption(base,caps,false).state,OptionState::Hidden);
        QCOMPARE(durationUnitOption(1440,l3,false,false).state,OptionState::Hidden);
        QCOMPARE(durationUnitOption(1440,l3,false,true).state,OptionState::Enabled);
        QCOMPARE(durationUnitOption(1440,l3,true,false).state,OptionState::Enabled);
        QCOMPARE(requirementOccupancyOption("start",l3,true,true).state,OptionState::Hidden);
        QCOMPARE(requirementOccupancyOption("productive",l3,true,true).state,OptionState::Enabled);
        const auto l4=presetFeatures(EditingDepth::L4);
        QCOMPARE(requirementOccupancyOption("start",l4,true,true).state,OptionState::Enabled);
        const auto noEvent=requirementOccupancyOption("until_release",l4,true,false);
        QCOMPARE(noEvent.state,OptionState::Disabled);
        QCOMPARE(noEvent.reason,QString::fromUtf8("请先创建可用的释放事件"));
        QCOMPARE(requirementOccupancyOption("until_release",l4,true,true).state,OptionState::Enabled);
        const auto noAccess=spaceOccupancyOption("reduce",l4,caps,false);
        QCOMPARE(noAccess.state,OptionState::Disabled);
        QCOMPARE(noAccess.reason,QString::fromUtf8("请先选择通道资源"));
        QCOMPARE(spaceOccupancyOption("reduce",l4,caps,true).state,OptionState::Enabled);
        QCOMPARE(spaceOccupancyOption("reduce",l3,caps,true).state,OptionState::Hidden);
        ActualStateInput actual;actual.state="in_progress";actual.hasStart=true;
        auto vis=actualFieldVisibility(actual);
        QVERIFY(vis.start && vis.completed && vis.remaining && vis.crew && !vis.finish && !vis.resume);
        QVERIFY(actualStateConflicts(actual).isEmpty());
        actual.state="unknown";actual.hasCompleted=true;
        vis=actualFieldVisibility(actual);
        QVERIFY(vis.conflicts.contains(QString::fromUtf8("完成量")));
        QCOMPARE(workStepFieldOption("status","work").state,OptionState::Hidden);
        QCOMPARE(workStepFieldOption("status","milestone").state,OptionState::Enabled);
        QCOMPARE(workStepFieldOption("calendar","wait").state,OptionState::Hidden);
        QCOMPARE(sectionOption("ACTUALS",base).state,OptionState::Hidden);
        QCOMPARE(sectionOption("ACTUALS",std::nullopt).state,OptionState::Enabled);
        QCOMPARE(sectionOption("DELIVERIES",l4).state,OptionState::Enabled);
    }
    void unifiedDisclosureTaskFormModes(){
        using namespace pf::ui;
        pf::Activity task;task.id=1;task.name="甲";task.durationMinutes=480;
        task.type=pf::ActivityType::Construction;task.calendar=pf::CalendarType::Working;
        auto makeOptions=[&](Features features,bool summary=false){
            TaskDialog::Options options;options.features=features;options.dayStart=QTime(8,0);
            if(summary)options.descendants={2};
            return options;
        };
        auto modeKeys=[](QComboBox *mode){
            QStringList keys;
            for(int i=0;i<mode->count();++i)keys<<mode->itemData(i).toString();
            return keys;
        };
        // A01: L0/L1 new construction leaf task only exposes fixed/estimate;
        // L0 hides the type row, L1 allows type switching.
        {
            TaskDialog d0(makeOptions(presetFeatures(EditingDepth::L0)),task);
            d0.show();QTest::qWait(3);
            auto *mode=d0.findChild<QComboBox *>("taskMode");
            auto *type=d0.findChild<QComboBox *>("taskType");
            QVERIFY(mode&&type);
            QCOMPARE(modeKeys(mode),QStringList({"fixed","estimate"}));
            QVERIFY(!type->isVisible());
            bool labelVisible=false;
            for(auto *label:d0.findChildren<QLabel *>())if(label->text()=="活动类型")labelVisible=label->isVisible();
            QVERIFY(!labelVisible);
            d0.reject();
        }
        {
            TaskDialog d1(makeOptions(presetFeatures(EditingDepth::L1)),task);
            d1.show();QTest::qWait(3);
            auto *mode=d1.findChild<QComboBox *>("taskMode");
            auto *type=d1.findChild<QComboBox *>("taskType");
            QCOMPARE(modeKeys(mode),QStringList({"fixed","estimate"}));
            QVERIFY(type->isVisible()&&type->isEnabled());
            d1.reject();
        }
        // A02: L2 adds physical, L3 adds quantity; repeated type round trips do not duplicate entries.
        {
            TaskDialog d2(makeOptions(presetFeatures(EditingDepth::L2)),task);
            auto *mode2=d2.findChild<QComboBox *>("taskMode");
            QCOMPARE(modeKeys(mode2),QStringList({"fixed","estimate","physical"}));
            QCOMPARE(mode2->findData("quantity"),-1);
            d2.reject();
            TaskDialog d3(makeOptions(presetFeatures(EditingDepth::L3)),task);
            d3.show();QTest::qWait(3);
            auto *mode=d3.findChild<QComboBox *>("taskMode");
            auto *type=d3.findChild<QComboBox *>("taskType");
            QCOMPARE(modeKeys(mode),QStringList({"fixed","estimate","physical","quantity"}));
            type->setCurrentIndex(type->findData("inspection"));
            QCoreApplication::processEvents();
            QCOMPARE(mode->findData("quantity"),-1);
            QVERIFY(mode->isHidden());
            auto *duration=d3.findChild<QDoubleSpinBox *>("durationValue");
            QVERIFY(duration&&!duration->isHidden());
            type->setCurrentIndex(type->findData("work"));
            QCoreApplication::processEvents();
            QCOMPARE(mode->findData("quantity"),mode->count()-1);
            QCOMPARE(mode->count(),4);
            QCOMPARE(modeKeys(mode),QStringList({"fixed","estimate","physical","quantity"}));
            d3.reject();
        }
        // A03: custom modules use feature flags, not preset numbers.
        {
            auto check=[&](const QStringList &modules,const QStringList &expected){
                TaskDialog d(makeOptions(resolveEditingFeatures(true,EditingDepth::L1,modules)),task);
                auto *mode=d.findChild<QComboBox *>("taskMode");
                QCOMPARE(modeKeys(mode),expected);
                d.reject();
            };
            check({"crew"},{"fixed","estimate","quantity"});
            check({"calendar"},{"fixed","estimate","physical"});
            check({"equipment"},{"fixed","estimate"});
        }
        // A04: type journey hides inapplicable candidates/labels and restores drafts on return.
        {
            TaskDialog d(makeOptions(presetFeatures(EditingDepth::L5)),task);
            d.show();QTest::qWait(3);
            auto *type=d.findChild<QComboBox *>("taskType");
            auto *mode=d.findChild<QComboBox *>("taskMode");
            auto *quantity=d.findChild<QLineEdit *>("taskQuantity");
            auto *unit=d.findChild<QLineEdit *>("taskUnit");
            auto *productivity=d.findChild<QLineEdit *>("taskProductivity");
            auto *eventStatus=d.findChild<QComboBox *>("eventStatus");
            auto *eventTime=d.findChild<QDateTimeEdit *>("eventTime");
            auto *calendar=d.findChild<QComboBox *>("taskCalendar");
            auto *tabs=d.findChild<QTabWidget *>("taskCategories");
            QVERIFY(type&&mode&&quantity&&unit&&productivity&&eventStatus&&eventTime&&calendar&&tabs);
            mode->setCurrentIndex(mode->findData("quantity"));
            quantity->setText("5");unit->setText("t");productivity->setText("2");
            QVERIFY(!mode->isHidden()&&!quantity->isHidden());
            type->setCurrentIndex(type->findData("inspection"));QCoreApplication::processEvents();
            QVERIFY(mode->isHidden()&&quantity->isHidden()&&unit->isHidden()&&productivity->isHidden());
            QVERIFY(eventStatus->isHidden()&&eventTime->isHidden());
            type->setCurrentIndex(type->findData("wait"));QCoreApplication::processEvents();
            QVERIFY(mode->isHidden()&&quantity->isHidden()&&calendar->isHidden());
            QCOMPARE(d.task().type,pf::ActivityType::Waiting);
            QCOMPARE(d.task().calendar,pf::CalendarType::Elapsed);
            type->setCurrentIndex(type->findData("milestone"));QCoreApplication::processEvents();
            QVERIFY(mode->isHidden()&&quantity->isHidden());
            QVERIFY(!eventStatus->isHidden());
            eventStatus->setCurrentIndex(eventStatus->findData("planned"));QCoreApplication::processEvents();
            QVERIFY(!eventTime->isHidden());
            eventStatus->setCurrentIndex(eventStatus->findData("derived"));QCoreApplication::processEvents();
            QVERIFY(eventTime->isHidden());
            type->setCurrentIndex(type->findData("work"));QCoreApplication::processEvents();
            QCOMPARE(modeKeys(mode),QStringList({"fixed","estimate","physical","quantity"}));
            QCOMPARE(mode->currentData().toString(),QString("quantity"));
            QCOMPARE(quantity->text(),QString("5"));
            QCOMPARE(unit->text(),QString("t"));
            QCOMPARE(productivity->text(),QString("2"));
            QVERIFY(!quantity->isHidden()&&!mode->isHidden());
            d.reject();
            TaskDialog summary(makeOptions(presetFeatures(EditingDepth::L5),true),task);
            summary.show();QTest::qWait(3);
            auto *summaryType=summary.findChild<QComboBox *>("taskType");
            auto *summaryMode=summary.findChild<QComboBox *>("taskMode");
            auto *summaryLabel=summary.findChild<QLabel *>("taskTypeSummary");
            QVERIFY(summaryType->isHidden()&&summaryMode->isHidden());
            QVERIFY(summaryLabel&&summaryLabel->isVisible()&&summaryLabel->text().contains(QString::fromUtf8("汇总任务")));
            summary.reject();
        }
        // A05: natural-day candidate follows elapsed/waiting and unit changes preserve total minutes.
        {
            TaskDialog d(makeOptions(presetFeatures(EditingDepth::L5)),task);
            auto *unit=d.findChild<QComboBox *>("durationUnit");
            auto *duration=d.findChild<QDoubleSpinBox *>("durationValue");
            auto *calendar=d.findChild<QComboBox *>("taskCalendar");
            auto unitKeys=[&]{QStringList keys;for(int i=0;i<unit->count();++i)keys<<QString::number(unit->itemData(i).toInt());return keys;};
            QCOMPARE(unitKeys(),QStringList({"480","60","1"}));
            calendar->setCurrentIndex(calendar->findData("elapsed"));
            QCoreApplication::processEvents();
            QCOMPARE(unitKeys(),QStringList({"480","1440","60","1"}));
            unit->setCurrentIndex(unit->findData(1440));
            QCOMPARE(d.task().durationMinutes,480);
            unit->setCurrentIndex(unit->findData(60));
            QVERIFY(qAbs(duration->value()-8.0)<1e-9);
            QCOMPARE(d.task().durationMinutes,480);
            unit->setCurrentIndex(unit->findData(480));
            QVERIFY(qAbs(duration->value()-1.0)<1e-9);
            calendar->setCurrentIndex(calendar->findData("working"));
            QCoreApplication::processEvents();
            QCOMPARE(unitKeys(),QStringList({"480","60","1"}));
            QVERIFY(qAbs(duration->value()-1.0)<1e-9);
            QCOMPARE(d.task().durationMinutes,480);
            auto *type=d.findChild<QComboBox *>("taskType");
            type->setCurrentIndex(type->findData("wait"));
            QCoreApplication::processEvents();
            QCOMPARE(unitKeys(),QStringList({"480","1440","60","1"}));
            d.reject();
        }
    }
    void unifiedDisclosureRequirementsAndSpace(){
        using namespace pf::ui;
        using namespace pf::ui::forms;
        QTemporaryDir dir;
        const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
            "[RESOURCES]\nE1 type=equipment name=\"泵\"\nE2 type=equipment name=\"吊车\"\n"
            "[EVENTS]\nEV9 name=\"移交\" status=planned time=2026-11-03T08:00\n"
            "[TASKS]\nT1 name=\"甲\" duration=4h\n"
            "[REQUIREMENTS]\nT1 E1 demand=2 occupancy=start phase_minutes=60\nT1 E2 demand=1\n";
        // A06: low depth generic REQUIREMENTS matches TaskDialog option filtering and read-only summary.
        {
            ProjectDocument doc;const auto path=dir.filePath("generic-low.pfl");
            QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
            QVERIFY(doc.open(path).empty());
            BusinessContext context;context.features=presetFeatures(EditingDepth::L3);
            int seen=0;
            ModalSteps steps("generic low requirement",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->button(QMessageBox::Ok)->click();return;}
                auto *occupancy=d->findChild<QComboBox *>("occupancy");
                auto *summary=d->findChild<QLabel *>("occupancySummary");
                auto *details=d->findChild<QLabel *>("occupancyDetails");
                auto *detailsButton=d->findChild<QPushButton *>("occupancySummaryDetails");
                auto *demand=d->findChild<QLineEdit *>("demand");
                if(!occupancy||!summary||!details||!detailsButton||!demand)return;
                ++seen;
                QCOMPARE(occupancy->findData("start"),-1);
                QCOMPARE(occupancy->findData("finish"),-1);
                QCOMPARE(occupancy->findData("until_release"),-1);
                QCOMPARE(occupancy->count(),2);
                QVERIFY(!occupancy->isEnabled());
                QVERIFY2(summary->isVisible()&&summary->text().contains(QString::fromUtf8("开始阶段占用"))&&summary->text().contains("60"),
                         qPrintable(QString("visible=%1 text=%2").arg(summary->isVisible()).arg(summary->text())));
                QVERIFY(!details->isVisible());
                detailsButton->click();QCoreApplication::processEvents();
                QVERIFY(details->isVisible()&&details->text().contains("60")&&details->text().contains(QString::fromUtf8("只读")));
                demand->setText("3");
                d->accept();
            });
            auto record=[&]()->std::optional<pf::text::Record>{
                for(const auto &r:doc.records())if(r.at.section=="REQUIREMENTS"&&value(r,"@resource")=="E1")return r;
                return {};
            };
            editBusiness(nullptr,doc,"REQUIREMENTS",record(),nullptr,{},false,false,false,context);
            QCOMPARE(seen,1);
            const auto after=doc.snapshot()->model.tasks.first();
            const pf::ResourceRequirement *editedReq=nullptr;
            for(const auto &req:after.requirements)if(req.resourceId==1)editedReq=&req;
            QVERIFY(editedReq);
            QCOMPARE(editedReq->occupancy,pf::OccupancyMode::StartPhase);
            QCOMPARE(editedReq->phaseMinutes,60);
            QCOMPARE(editedReq->demand,3.0);
            QVERIFY(doc.undo());
        }
        // L3 + PhaseOccupancy exposes all five candidates in the generic form too.
        {
            ProjectDocument doc;const auto path=dir.filePath("generic-phase.pfl");
            QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
            QVERIFY(doc.open(path).empty());
            BusinessContext context;context.features=presetFeatures(EditingDepth::L3)|Feature::PhaseOccupancy;
            auto record=[&]()->std::optional<pf::text::Record>{
                for(const auto &r:doc.records())if(r.at.section=="REQUIREMENTS"&&value(r,"@resource")=="E1")return r;
                return {};
            };
            int seen=0;
            ModalSteps steps("generic phase requirement",[&](QDialog *d){
                auto *occupancy=d->findChild<QComboBox *>("occupancy");
                if(!occupancy)return;
                ++seen;
                QCOMPARE(occupancy->findData("full")>=0,true);
                QCOMPARE(occupancy->findData("productive")>=0,true);
                QCOMPARE(occupancy->findData("start")>=0,true);
                QCOMPARE(occupancy->findData("finish")>=0,true);
                QCOMPARE(occupancy->findData("until_release")>=0,true);
                QCOMPARE(occupancy->currentData().toString(),QString("start"));
                d->reject();
            });
            editBusiness(nullptr,doc,"REQUIREMENTS",record(),nullptr,{},false,false,false,context);
            QCOMPARE(seen,1);
        }
        // A07: no valid release event disables until_release with a visible reason; adding an event enables it.
        {
            const QByteArray noEvents="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                "[RESOURCES]\nE1 type=equipment name=\"泵\"\n[TASKS]\nT1 name=\"甲\" duration=4h\n"
                "[REQUIREMENTS]\nT1 E1 demand=1 occupancy=productive\n";
            ProjectDocument doc;const auto path=dir.filePath("no-release-event.pfl");
            QVERIFY(ProjectDocument::writeNewFile(path,noEvents).empty());
            QVERIFY(doc.open(path).empty());
            BusinessContext context;context.features=presetFeatures(EditingDepth::L4);
            auto record=[&]()->std::optional<pf::text::Record>{
                for(const auto &r:doc.records())if(r.at.section=="REQUIREMENTS")return r;
                return {};
            };
            int seen=0;
            ModalSteps steps("requirement no event",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->button(QMessageBox::Ok)->click();return;}
                auto *occupancy=d->findChild<QComboBox *>("occupancy");
                if(!occupancy)return;
                ++seen;
                const int idx=occupancy->findData("until_release");
                QVERIFY(idx>=0);
                auto *model=qobject_cast<QStandardItemModel *>(occupancy->model());
                QVERIFY(model&&model->item(idx));
                QVERIFY(!(model->item(idx)->flags()&Qt::ItemIsEnabled));
                auto *hint=d->findChild<QLabel *>("occupancyHint");
                QVERIFY(hint&&hint->isVisible()&&hint->text().contains(QString::fromUtf8("请先创建可用的释放事件")));
                QVERIFY(!occupancy->findChild<QObject *>("release"));
                d->reject();
            });
            editBusiness(nullptr,doc,"REQUIREMENTS",record(),nullptr,{},false,false,false,context);
            QCOMPARE(seen,1);
            // Task dialog with the same depth shows the disabled candidate and readable row hint.
            TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
            options.features=presetFeatures(EditingDepth::L4);
            options.resources=*doc.snapshot()->model.availableResources;
            TaskDialog td(options,doc.snapshot()->model.tasks.first());
            td.show();QTest::qWait(5);
            td.findChild<QTabWidget *>("taskCategories")->setCurrentIndex(2);
            auto *table=td.findChild<QTableWidget *>("requirementTable");
            auto *mode=qobject_cast<QComboBox *>(table->cellWidget(0,2));
            QVERIFY(mode);
            const int until=mode->findData("until_release");
            QVERIFY(until>=0);
            auto *modeModel=qobject_cast<QStandardItemModel *>(mode->model());
            QVERIFY(modeModel&&modeModel->item(until));
            QVERIFY(!(modeModel->item(until)->flags()&Qt::ItemIsEnabled));
            auto *hint=td.findChild<QLabel *>("requirementOccupancyHint");
            QVERIFY(hint&&hint->isVisible()&&hint->text().contains(QString::fromUtf8("请先创建可用的释放事件")));
            QVERIFY(table->isColumnHidden(4));
            td.reject();
            // Adding an event enables until_release without creating a release binding first.
            const QByteArray withEvent="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                "[RESOURCES]\nE1 type=equipment name=\"泵\"\n[EVENTS]\nEV9 name=\"移交\" status=planned time=2026-11-03T08:00\n"
                "[TASKS]\nT1 name=\"甲\" duration=4h\n[REQUIREMENTS]\nT1 E1 demand=1 occupancy=productive\n";
            ProjectDocument eventDoc;const auto eventPath=dir.filePath("with-release-event.pfl");
            QVERIFY(ProjectDocument::writeNewFile(eventPath,withEvent).empty());
            QVERIFY(eventDoc.open(eventPath).empty());
            TaskDialog::Options eventOptions;eventOptions.document=&eventDoc;eventOptions.dayStart=QTime(8,0);
            eventOptions.features=presetFeatures(EditingDepth::L4);
            eventOptions.resources=*eventDoc.snapshot()->model.availableResources;
            TaskDialog td2(eventOptions,eventDoc.snapshot()->model.tasks.first());
            td2.show();QTest::qWait(5);
            td2.findChild<QTabWidget *>("taskCategories")->setCurrentIndex(2);
            auto *table2=td2.findChild<QTableWidget *>("requirementTable");
            auto *mode2=qobject_cast<QComboBox *>(table2->cellWidget(0,2));
            const int until2=mode2->findData("until_release");
            QVERIFY(until2>=0);
            auto *modeModel2=qobject_cast<QStandardItemModel *>(mode2->model());
            QVERIFY(modeModel2->item(until2)->flags()&Qt::ItemIsEnabled);
            mode2->setCurrentIndex(until2);QCoreApplication::processEvents();
            auto *release=qobject_cast<QComboBox *>(table2->cellWidget(0,4));
            QVERIFY(release&&!release->isHidden());
            QCOMPARE(release->count(),1);
            QCOMPARE(release->itemData(0).toString(),QString("EV9"));
            td2.reject();
            // Invalid referenced event preserves its id and reports repair text, never auto-selecting another value.
            pf::Activity task;task.id=1;task.name="甲";task.durationMinutes=240;task.type=pf::ActivityType::Construction;
            pf::Resource pump;pump.id=1;pump.type=pf::ResourceType::Equipment;pump.name="泵";
            pf::ResourceRequirement req;req.resourceId=1;req.demand=1;req.occupancy=pf::OccupancyMode::UntilReleaseEvent;req.releaseEventId=7;
            task.requirements.append(req);
            TaskDialog::Options invalidOptions;invalidOptions.dayStart=QTime(8,0);
            invalidOptions.features=presetFeatures(EditingDepth::L4);
            invalidOptions.resources={pump};
            TaskDialog invalid(invalidOptions,task);
            invalid.show();QTest::qWait(5);
            invalid.findChild<QTabWidget *>("taskCategories")->setCurrentIndex(2);
            auto *invalidTable=invalid.findChild<QTableWidget *>("requirementTable");
            auto *invalidRelease=qobject_cast<QComboBox *>(invalidTable->cellWidget(0,4));
            QVERIFY(invalidRelease);
            QCOMPARE(invalidRelease->currentData().toString(),QString("EV7"));
            QVERIFY(invalidRelease->currentText().contains(QString::fromUtf8("失效")));
            auto *invalidHint=invalid.findChild<QLabel *>("requirementOccupancyHint");
            QVERIFY(invalidHint&&invalidHint->isVisible()&&invalidHint->text().contains("EV7")&&
                    invalidHint->text().contains(QString::fromUtf8("已失效")));
            invalid.reject();
        }
        // A08: low-depth rename preserves high-depth production, occupancy, spatial and actual records.
        {
            const QByteArray rich="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00 data_date=2026-11-03\n"
                "[RESOURCES]\nC1 type=crew name=\"班\" skills=杂工\nR2 type=access name=\"通道\"\n"
                "[TASKS]\nT1 name=\"甲\" mode=quantity quantity=120 unit=m2 productivity=5 trade=杂工 crew_required=true spatial=close traffic_reduction=0.5\n"
                "[REQUIREMENTS]\nT1 R2 demand=1 occupancy=start phase_minutes=30\n"
                "[ACTUALS]\nT1 status=in_progress start=2026-11-02T08:00\n"
                "[ACTUAL_WORK]\nT1 start=2026-11-02T08:00 finish=2026-11-02T09:00\n";
            ProjectDocument doc;const auto path=dir.filePath("low-depth-rename.pfl");
            QVERIFY(ProjectDocument::writeNewFile(path,rich).empty());
            QVERIFY(doc.open(path).empty());
            const auto before=doc.bytes();
            const quint64 rev=doc.revision();const auto undo=doc.undoDepth();
            TaskDialog::Options options;options.document=&doc;options.dayStart=QTime(8,0);
            options.features=presetFeatures(EditingDepth::L1);
            options.resources=*doc.snapshot()->model.availableResources;
            TaskDialog d(options,doc.snapshot()->model.tasks.first());
            d.show();QTest::qWait(5);
            auto *tabs=d.findChild<QTabWidget *>("taskCategories");
            tabs->setCurrentIndex(1);QCoreApplication::processEvents();
            auto *mode=d.findChild<QComboBox *>("taskMode");
            QCOMPARE(mode->findData("quantity"),-1);
            QVERIFY(mode->isHidden());
            auto *summary=d.findChild<QLabel *>("taskModeSummary");
            auto *details=d.findChild<QLabel *>("taskModeDetails");
            auto *detailsButton=d.findChild<QPushButton *>("taskModeSummaryDetails");
            QVERIFY(summary&&summary->isVisible());
            QVERIFY(summary->text().contains(QString::fromUtf8("工程量驱动"))&&summary->text().contains("120 m2")&&
                    summary->text().contains(QString::fromUtf8("共享班组")));
            detailsButton->click();QCoreApplication::processEvents();
            QVERIFY(details->isVisible()&&details->text().contains("120")&&details->text().contains(QString::fromUtf8("只读"))==false);
            QCOMPARE(doc.bytes(),before);QCOMPARE(doc.revision(),rev);QCOMPARE(doc.undoDepth(),undo);
            QVERIFY(!tabs->isTabVisible(2));
            auto *table=d.findChild<QTableWidget *>("requirementTable");
            QVERIFY(table&&table->rowCount()==1);
            auto *summaryPanel=table->cellWidget(0,2);
            QVERIFY(summaryPanel&&!qobject_cast<QComboBox *>(summaryPanel));
            auto *reqSummary=summaryPanel->findChild<QLabel *>("requirementOccupancySummary");
            QVERIFY(reqSummary&&reqSummary->text().contains(QString::fromUtf8("开始阶段占用"))&&reqSummary->text().contains("30"));
            auto *quantity=d.findChild<QLineEdit *>("taskQuantity");
            quantity->setText("999"); // hidden field edit by bypass must not overwrite stored semantics
            d.findChild<QLineEdit *>("taskName")->setText(QString::fromUtf8("乙"));
            int commits=0;
            d.commit=[&]{
                ++commits;
                auto edited=d.task();edited.id=1;
                return doc.editTask(edited,d.resourceIds(),false,false,false,[&](const pf::text::Document &records){
                    return d.relatedPlan(records,"T1");
                }).empty();
            };
            d.findChild<QPushButton *>("saveTask")->click();
            QCOMPARE(commits,1);
            QCOMPARE(doc.revision(),rev+1);
            const auto after=doc.bytes();
            QVERIFY2(after.contains("name=\"乙\"")||after.contains(QString::fromUtf8("name=\"乙\"").toUtf8()),qPrintable(QString::fromUtf8(after)));
            QVERIFY(after.contains("mode=quantity"));
            QVERIFY(after.contains("quantity=120"));
            QVERIFY(after.contains("spatial=close"));
            QVERIFY(after.contains("traffic_reduction=0.5"));
            QVERIFY(after.contains("occupancy=start"));
            QVERIFY(after.contains("phase_minutes=30"));
            QVERIFY(after.contains("status=in_progress"));
            QVERIFY(after.contains("ACTUAL_WORK")||after.contains("T1 start="));
            const auto input=doc.snapshot();
            QVERIFY(input);
            const auto &saved=input->model.tasks.first();
            QCOMPARE(saved.production.mode,pf::DurationMode::QuantityDriven);
            QCOMPARE(saved.production.quantity,120.0);
            QCOMPARE(saved.spatialOccupancy,pf::SpatialOccupancy::Close);
            QVERIFY(qAbs(saved.trafficReduction-0.5)<1e-9);
            QCOMPARE(saved.requirements.first().occupancy,pf::OccupancyMode::StartPhase);
            QCOMPARE(saved.requirements.first().phaseMinutes,30);
            QCOMPARE(saved.execution.status,pf::ExecutionStatus::InProgress);
            QVERIFY(doc.undo());QCOMPARE(doc.bytes(),before);
        }
    }
    void unifiedDisclosureGenericSpaceAndActions(){
        using namespace pf::ui;
        using namespace pf::ui::forms;
        QTemporaryDir dir;
        // Space single-property editor keeps unset distinct from false and preserves re-selection.
        {
            ProjectDocument doc;const auto path=dir.filePath("space-single.pfl");
            const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                "[RESOURCES]\nS1 type=workface name=\"现场\"\n";
            QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
            QVERIFY(doc.open(path).empty());
            BusinessContext context;context.features=presetFeatures(EditingDepth::L4);
            int visits=0;
            ModalSteps steps("space single property",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->button(QMessageBox::Ok)->click();return;}
                auto *prop=d->findChild<QComboBox *>("spaceProperty");
                auto *value=d->findChild<QComboBox *>("spaceValue");
                auto *space=d->findChild<QComboBox *>("@id");
                auto *at=d->findChild<QLineEdit *>("at");
                if(!prop||!value||!space||!at)return;
                ++visits;
                if(visits==1){
                    QVERIFY(!prop->findChild<QObject *>("closed"));
                    space->setCurrentIndex(space->findData("S1"));
                    prop->setCurrentIndex(prop->findData("closed"));
                    QVERIFY(value->findData("")>=0&&value->findData("false")>=0);
                    value->setCurrentIndex(value->findData("false"));
                    at->setText("2026-11-02T08:00");
                    d->accept();
                }else{
                    QCOMPARE(prop->currentData().toString(),QString("closed"));
                    QCOMPARE(value->currentData().toString(),QString("false"));
                    QVERIFY(value->currentData().toString()!=QString());
                    d->reject();
                }
            });
            editBusiness(nullptr,doc,"SPACE_STATE",{},nullptr,{},false,false,false,context);
            QCOMPARE(visits,1);
            const auto &records=doc.records();
            bool found=false;
            for(const auto &r:records)if(r.at.section=="SPACE_STATE"){
                found=true;
                QCOMPARE(value(r,"closed"),QString("false"));
                for(auto key:QStringList{"handed_over","accessible","restricted","protected","accepted"})
                    QVERIFY(!r.fields.contains(key));
            }
            QVERIFY(found);
            std::optional<pf::text::Record> saved;
            for(const auto &r:doc.records())if(r.at.section=="SPACE_STATE")saved=r;
            editBusiness(nullptr,doc,"SPACE_STATE",saved,nullptr,{},false,false,false,context);
            QCOMPARE(visits,2);
        }
        // WORK_STEPS template semantics: waiting steps are continuous, event fields only for milestones.
        {
            ProjectDocument doc;const auto path=dir.filePath("work-steps.pfl");
            const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                "[PROCESSES]\n1 name=\"主体\"\n";
            QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
            QVERIFY(doc.open(path).empty());
            BusinessContext context;context.features=presetFeatures(EditingDepth::L3);
            int visits=0;
            ModalSteps steps("work steps semantics",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->button(QMessageBox::Ok)->click();return;}
                auto *name=d->findChild<QLineEdit *>("name");
                auto *process=d->findChild<QComboBox *>("process");
                auto *type=d->findChild<QComboBox *>("type");
                auto *calendar=d->findChild<QComboBox *>("calendar");
                auto *status=d->findChild<QComboBox *>("status");
                auto *duration=d->findChild<QLineEdit *>("duration_minutes");
                if(!name||!process||!type||!calendar||!status||!duration)return;
                ++visits;
                if(visits==1){
                    name->setText("等待步骤");
                    process->setCurrentIndex(std::max(0,process->findData("1")));
                    type->setCurrentIndex(type->findData("wait"));QCoreApplication::processEvents();
                    QVERIFY(calendar->isHidden());
                    QVERIFY(status->isHidden());
                    d->accept();
                }else{
                    name->setText("事件步骤");
                    process->setCurrentIndex(std::max(0,process->findData("1")));
                    type->setCurrentIndex(type->findData("milestone"));QCoreApplication::processEvents();
                    QVERIFY(!status->isHidden());
                    QVERIFY(calendar->isVisible());
                    QVERIFY(duration->isHidden());
                    QVERIFY(status->findData("planned")<0);
                    QVERIFY(status->findData("occurred")<0);
                    QVERIFY(status->findData("pending")>=0);
                    status->setCurrentIndex(status->findData("pending"));
                    d->accept();
                }
            });
            editBusiness(nullptr,doc,"WORK_STEPS",{},nullptr,{},false,false,false,context);
            editBusiness(nullptr,doc,"WORK_STEPS",{},nullptr,{},false,false,false,context);
            QCOMPARE(visits,2);
            const auto input=doc.snapshot();QVERIFY(input);
            QCOMPARE(input->catalog.steps.size(),2);
            bool waitOk=false,milestoneOk=false;
            for(const auto &step:input->catalog.steps){
                if(step.type==pf::ActivityType::Waiting){
                    waitOk=step.calendar==pf::CalendarType::Elapsed;
                }
                if(step.type==pf::ActivityType::Milestone){
                    milestoneOk=step.eventStatus==pf::EventStatus::Pending;
                }
            }
            QVERIFY(waitOk&&milestoneOk);
        }
        // DELIVERIES expected basis explains missing source events and supports time-only expected.
        {
            ProjectDocument doc;const auto path=dir.filePath("deliveries.pfl");
            const QByteArray fixture="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00\n"
                "[MATERIALS]\nM1 name=\"水泥\" unit=t opening=8 opening_at=2026-11-02T08:00\n";
            QVERIFY(ProjectDocument::writeNewFile(path,fixture).empty());
            QVERIFY(doc.open(path).empty());
            BusinessContext context;context.features=presetFeatures(EditingDepth::L4);
            int visits=0;
            ModalSteps steps("delivery expected time",[&](QDialog *d){
                if(auto *box=qobject_cast<QMessageBox *>(d)){box->button(QMessageBox::Ok)->click();return;}
                auto *material=d->findChild<QComboBox *>("@id");
                auto *status=d->findChild<QComboBox *>("status");
                auto *basis=d->findChild<QComboBox *>("deliveryTimeBasis");
                auto *hint=d->findChild<QLabel *>("deliverySourceHint");
                if(!material||!status||!basis||!hint)return;
                ++visits;
                material->setCurrentIndex(std::max(0,material->findData("M1")));
                status->setCurrentIndex(status->findData("expected"));
                QCoreApplication::processEvents();
                auto *model=qobject_cast<QStandardItemModel *>(basis->model());
                const int sourceIdx=basis->findData("source");
                QVERIFY(sourceIdx>=0&&model&&model->item(sourceIdx));
                QVERIFY(!(model->item(sourceIdx)->flags()&Qt::ItemIsEnabled));
                basis->setCurrentIndex(basis->findData("time"));
                auto *timeEnable=d->findChild<QCheckBox *>("timeEnabled");
                QVERIFY(timeEnable);
                timeEnable->setChecked(true);
                d->findChild<QDateTimeEdit *>("time")->setDateTime(pf::civil(QDate(2026,11,3),QTime(8,0)));
                d->findChild<QLineEdit *>("quantity")->setText("2");
                d->accept();
            });
            editBusiness(nullptr,doc,"DELIVERIES",{},nullptr,{},false,false,false,context);
            QCOMPARE(visits,1);
            const auto input=doc.snapshot();QVERIFY(input);
            QCOMPARE(input->model.site.stock.size(),1);
            QCOMPARE(input->model.site.stock.first().kind,pf::StockKind::Expected);
            QVERIFY(input->model.site.stock.first().time.isValid());
            QCOMPARE(input->model.site.stock.first().taskId,0);
        }
        // Low-depth PFL window summary visibility and menu separator hygiene.
        {
            ProgressiveSettings settings;
            const auto path=settings.dir.filePath("low-depth-summary.pfl");
            const QByteArray rich="[FORMAT]\nversion=1\n[PROJECT]\nstart=2026-11-02T08:00 data_date=2026-11-03\n"
                "[RESOURCES]\nC1 type=crew name=\"班\" skills=杂工\nR2 type=access name=\"通道\"\n"
                "[TASKS]\nT1 name=\"甲\" mode=quantity quantity=120 unit=m2 productivity=5 trade=杂工 crew_required=true spatial=close traffic_reduction=0.5\n"
                "[REQUIREMENTS]\nT1 R2 demand=1 occupancy=start phase_minutes=30\n"
                "[ACTUALS]\nT1 status=in_progress start=2026-11-02T08:00\n";
            QVERIFY(ProjectDocument::writeNewFile(path,rich).empty());
            PflWindow w{CLI_PATH};QVERIFY(w.load(path,false));
            w.applyEditingDepthPreset(EditingDepth::L1);
            w.resize(1320,820);w.show();QTest::qWait(20);
            auto *rows=w.findChild<QTreeWidget *>("taskTree");
            QVERIFY(rows&&rows->topLevelItemCount()>0);
            rows->setCurrentItem(rows->topLevelItem(0));
            const auto rev=w.documentRevision();const auto bytes=w.documentBytes();
            bool checkedSummary=false,checkedDetails=false;
            ModalSteps steps("low depth summary",[&](QDialog *d){
                if(d->objectName()!="taskEditor"){if(auto *box=qobject_cast<QMessageBox *>(d))box->reject();return;}
                auto *usage=d->findChild<QLabel *>("taskUsageSummary");
                QVERIFY(usage);
                QVERIFY2(usage->text().contains(QString::fromUtf8("隐藏约束")),qPrintable(usage->text()));
                QVERIFY2(usage->text().contains(QString::fromUtf8("工程量驱动"))||usage->text().contains(QString::fromUtf8("开始阶段占用")),qPrintable(usage->text()));
                bool linkFound=false;
                for(auto *button:d->findChildren<QPushButton *>())
                    if(button->objectName().startsWith("summaryLink")&&button->isVisible()&&
                       button->text().contains(QString::fromUtf8("开始阶段占用"))&&button->text().contains("30")) linkFound=true;
                QVERIFY2(linkFound,qPrintable(usage->text()));
                auto *tabs=d->findChild<QTabWidget *>("taskCategories");
                tabs->setCurrentIndex(1);QCoreApplication::processEvents();
                auto *modeSummary=d->findChild<QLabel *>("taskModeSummary");
                auto *modeDetails=d->findChild<QLabel *>("taskModeDetails");
                auto *detailsButton=d->findChild<QPushButton *>("taskModeSummaryDetails");
                QVERIFY(modeSummary&&modeSummary->isVisible());
                QVERIFY2(modeSummary->text().contains(QString::fromUtf8("工程量驱动"))&&modeSummary->text().contains(QString::fromUtf8("共享班组")),
                         qPrintable(modeSummary->text()));
                detailsButton->click();QCoreApplication::processEvents();
                QVERIFY(modeDetails->isVisible()&&modeDetails->text().contains("120"));
                QCOMPARE(w.documentRevision(),rev);QCOMPARE(w.documentBytes(),bytes);
                checkedSummary=true;checkedDetails=true;
                d->reject();
            });
            w.findChild<QAction *>("editTaskAction")->trigger();QTest::qWait(20);
            QVERIFY(checkedSummary&&checkedDetails);
            QCOMPARE(w.documentRevision(),rev);QCOMPARE(w.documentBytes(),bytes);
            // Menu hygiene: no visible leading/trailing or doubled separators.
            for(int depth=0;depth<=5;++depth){
                w.applyEditingDepthPreset(EditingDepth(depth));QTest::qWait(5);
                for(auto *menu:w.findChildren<QMenu *>()){
                    if(!menu->isVisible()&&menu->menuAction()&&!menu->menuAction()->isVisible())continue;
                    const auto actions=menu->actions();
                    int lastVisible=-1;
                    for(int i=0;i<actions.size();++i){
                        if(!actions[i]->isVisible())continue;
                        if(actions[i]->isSeparator()){
                            QVERIFY2(lastVisible>=0,qPrintable(menu->objectName()+" leading separator"));
                            QVERIFY2(!actions[lastVisible]->isSeparator(),qPrintable(menu->objectName()+" doubled separator"));
                        }
                        lastVisible=i;
                    }
                    if(lastVisible>=0)QVERIFY(!actions[lastVisible]->isSeparator());
                }
            }
        }
    }

};
QTEST_MAIN(PflUiTests)
#include "pfl_ui_tests.moc"
