#include <QApplication>
#include <QDir>
#include <QTemporaryDir>
#include "window.h"
#include "ui/appearance.h"
int main(int argc,char **argv) {
    QApplication app(argc,argv);configureApplicationAppearance(app);QCoreApplication::setOrganizationName("Planforge");QCoreApplication::setApplicationName("Planforge-Smoke");
    QDir().mkpath(QStringLiteral(SMOKE_DIRECTORY));QTemporaryDir dir(QStringLiteral(SMOKE_DIRECTORY)+"/session-XXXXXX");if(!dir.isValid())return 1;
    auto path=dir.filePath("schedule.db");pf::Database db(path);auto settings=db.projectSettings();settings.planName="界面验证临时项目";settings.projectStart=QDate(2026,11,2);settings.requiredFinish=QDate(2026,11,6);db.updateSettings(settings);
    pf::Resource crew;crew.name="泥瓦一班";crew.type=pf::ResourceType::Crew;crew.skills={"泥瓦工"};db.addResource(crew);
    pf::Activity root;root.name="住宅施工";int parent=db.addTask(root);
    pf::Activity work;work.name="墙面施工";work.parentId=parent;work.trade="泥瓦工";work.durationMinutes=1440;int first=db.addTask(work);
    work.name="现场验收";work.type=pf::ActivityType::Inspection;work.durationMinutes=240;int second=db.addTask(work);db.addDependency({first,second,pf::RelationType::FS,2});
#ifdef PLANFORGE_LARGE_SMOKE
    settings.planName="千项任务原生验收临时项目";settings.crewMaxDailyHours=6;settings.crewMaxConsecutiveDays=3;settings.optimizationGoal=pf::OptimizationGoal::Continuity;db.updateSettings(settings);
    const QStringList trades{"泥瓦工","水电工","安装工"};
    for(int i=1;i<12;++i){crew.name=QStringLiteral("验收班组 %1").arg(i+1);crew.skills={trades[i%3]};db.addResource(crew);}
    QVector<int> faces;
    for(int i=0;i<4;++i){pf::Resource face;face.name=QStringLiteral("验收作业面 %1").arg(i+1);face.type=pf::ResourceType::Workface;face.capacity=2;faces.append(db.addResource(face));}
    // One transaction keeps synthetic fixture creation outside the timing of UI work.
    db.session([&](pf::DatabaseSession &s){
        const int durations[]{30,60,120,240};
        int summary=0,previous=0;
        for(int i=0;i<1000;++i){
            if(i%20==0){summary=s.execute("INSERT INTO tasks(name,sort_order) VALUES(?,?)",{QStringLiteral("验收施工区 %1").arg(i/20+1),100+i*10}).lastInsertId().toInt();previous=0;}
            int minutes=durations[i%4];
            int id=s.execute("INSERT INTO tasks(parent_id,name,trade,duration,duration_days,duration_minutes,sort_order) VALUES(?,?,?,?,?,?,?)",{summary,QStringLiteral("区%1工序%2").arg(i/20+1).arg(i%20+1),trades[i%3],1,minutes/480.0,minutes,105+i*10}).lastInsertId().toInt();
            s.execute("INSERT INTO task_resource_demands(task_id,resource_id) VALUES(?,?)",{id,faces[(i/20)%4]});
            if(previous)s.execute("INSERT INTO dependencies(predecessor_id,successor_id,relation_type) VALUES(?,?,'FS')",{previous,id});
            previous=id;
        }
    });
#endif
    Window window(path);window.show();return app.exec();
}
