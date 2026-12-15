#include "charts/gantt_widget.h"
#include "charts/network_widget.h"
#include "planforge/resource_allocation.h"
#include "ui/appearance.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QPixmap>
#include <QSysInfo>
#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace {
// Synthetic work only. This benchmark never opens a database or a native desktop window.
ChartProject workload(int count,QVector<pf::Resource> &resources) {
    ChartProject project;project.settings.projectStart=QDate(2026,11,2);project.settings.crewMaxDailyHours=6;project.settings.crewMaxConsecutiveDays=3;project.tradeColors={{"泥瓦工","#C97838"},{"水电工","#1976D2"},{"安装工","#2E8B57"}};QStringList trades{"泥瓦工","水电工","安装工"};
    for(int i=0;i<12;++i){pf::Resource crew;crew.id=i+1;crew.name=QStringLiteral("班组%1").arg(i+1);crew.type=pf::ResourceType::Crew;crew.skills={trades[i%3]};if(i==0)crew.availabilityExceptions[QDate(2026,11,4)]=false;resources.append(crew);}
    for(int i=0;i<4;++i){pf::Resource face;face.id=100+i;face.name=QStringLiteral("作业面%1").arg(i+1);face.type=pf::ResourceType::Workface;face.capacity=2;resources.append(face);}
    const int durations[]{30,60,120,240};
    for(int i=0;i<count;++i){int group=i/20,root=100000+group;if(i%20==0){pf::Activity summary;summary.id=root;summary.name=QStringLiteral("施工区%1").arg(group+1);project.tasks.append(summary);}pf::Activity activity;activity.id=i+1;activity.parentId=root;activity.name=QStringLiteral("区%1工序%2").arg(group+1).arg(i%20+1);activity.trade=trades[i%3];activity.durationMinutes=durations[i%4];activity.crewRequired=true;activity.resources={resources[12+group%4]};project.tasks.append(activity);if(i%20)project.dependencies.append({i,i+1});}
    return project;
}
void validate(const ChartProject &project,const QVector<pf::Resource> &resources,const ChartData &prepared) {
    if(!project.schedule.isComplete() || project.schedule.dates.size()!=project.tasks.size())throw std::runtime_error("benchmark has unscheduled tasks");
    for(const auto &relation:project.dependencies)if(project.schedule.dates[relation.predecessor].finish>project.schedule.dates[relation.successor].start)throw std::runtime_error("FS constraint violated");
    QMap<int,QVector<QPair<QDateTime,double>>> events;QMap<int,QMap<QDate,qint64>> crewSeconds;QMap<int,pf::Resource> pool;for(const auto &resource:resources)pool[resource.id]=resource;
    for(const auto &task:project.tasks)if(task.crewRequired){auto span=project.schedule.dates[task.id];if(!task.assignedCrew || !task.assignedCrew->skills.contains(task.trade))throw std::runtime_error("crew capability mismatch");auto held=pf::taskResources(task);held.append(*task.assignedCrew);for(const auto &resource:held){events[resource.id].append({span.start,resource.demand});events[resource.id].append({span.finish,-resource.demand});}qint64 totalSeconds=0;for(auto interval:prepared.productiveIntervals[task.id]){auto date=interval.start.date();if(!prepared.calendar.isWorkingDay(date) || !task.assignedCrew->availabilityExceptions.value(date,true))throw std::runtime_error("work on a rest day");auto seconds=interval.start.secsTo(interval.finish);crewSeconds[task.assignedCrew->id][date]+=seconds;totalSeconds+=seconds;}if(totalSeconds!=qint64(task.durationMinutes)*60)throw std::runtime_error(QStringLiteral("productive duration differs: task=%1 crew=%2 seconds=%3 expected=%4 span=%5..%6").arg(task.id).arg(task.assignedCrew->id).arg(totalSeconds).arg(qint64(task.durationMinutes)*60).arg(span.start.toString(Qt::ISODate),span.finish.toString(Qt::ISODate)).toStdString());}
    for(auto it=events.begin();it!=events.end();++it){std::sort(it->begin(),it->end(),[](const auto &a,const auto &b){return a.first!=b.first?a.first<b.first:a.second<b.second;});double load=0;for(auto event:*it){load+=event.second;if(load>pool[it.key()].capacity+1e-9)throw std::runtime_error("resource capacity exceeded");}}
    for(auto days:crewSeconds){int streak=0;QDate previous;for(auto it=days.cbegin();it!=days.cend();++it){if(it.value()>6*3600)throw std::runtime_error("daily crew hours exceeded");streak=previous.isValid() && previous.daysTo(it.key())==1?streak+1:1;if(streak>project.settings.crewMaxConsecutiveDays)throw std::runtime_error("consecutive crew days exceeded");previous=it.key();}}
}
}
int main(int argc,char **argv) {
    qputenv("QT_QPA_PLATFORM","offscreen");QApplication app(argc,argv);configureApplicationAppearance(app);QCommandLineParser parser;parser.addHelpOption();parser.addOptions({{{"n","tasks"},"Leaf activity count (1..10000)","count","1000"},{{"g","goal"},"stable, earliest, continuity","goal","stable"},{{"o","output"},"JSON result path","path","benchmark.json"},{"export","Write full PNGs as well as viewport previews"}});parser.process(app);
    try {
        bool ok=false;int count=parser.value("tasks").toInt(&ok);if(!ok || count<1 || count>10000)throw std::invalid_argument("tasks must be in 1..10000");auto goal=pf::optimizationGoal(parser.value("goal"));auto output=QFileInfo(parser.value("output")).absoluteFilePath();auto directory=QFileInfo(output).absolutePath();QDir().mkpath(directory);QVector<pf::Resource> resources;auto project=workload(count,resources);project.settings.optimizationGoal=goal;
        QElapsedTimer timer;timer.start();project.schedule=pf::SchedulingEngine::calculate(pf::ScheduleModel{project.tasks,project.dependencies,pf::civil(project.settings.projectStart,QTime(8,0)),project.settings.calendar(),resources},project.settings.scheduleOptions());qint64 scheduling=timer.elapsed();QMap<int,pf::Resource> crews;for(auto r:resources)crews[r.id]=r;for(auto &task:project.tasks)if(project.schedule.crewAssignments.contains(task.id))task.assignedCrew=crews[project.schedule.crewAssignments[task.id]];
        timer.restart();ChartData prepared;prepared.setProject(project);qint64 preparation=timer.elapsed();validate(project,resources,prepared);
        timer.restart();GanttWidget gantt;gantt.resize(1100,650);gantt.setDayWidth(24);gantt.setPreparedData(prepared);gantt.show();app.processEvents();auto ganttPreview=gantt.grab();qint64 ganttMs=timer.elapsed();ganttPreview.save(QDir(directory).filePath("gantt-viewport.png"));
        timer.restart();NetworkWidget network;network.resize(1100,650);network.setDayWidth(24);network.setPreparedData(prepared);network.show();app.processEvents();auto networkPreview=network.grab();qint64 networkMs=timer.elapsed();networkPreview.save(QDir(directory).filePath("network-viewport.png"));qint64 ganttExport=-1,networkExport=-1;
        if(parser.isSet("export")){timer.restart();gantt.exportFullImage(QDir(directory).filePath("gantt-full.png"));ganttExport=timer.elapsed();timer.restart();network.exportFullImage(QDir(directory).filePath("network-full.png"));networkExport=timer.elapsed();}
        QJsonObject result{{"qt",QT_VERSION_STR},{"platform",QSysInfo::prettyProductName()},{"leaf_activities",count},{"all_rows",project.tasks.size()},{"dependencies",project.dependencies.size()},{"goal",pf::token(goal)},{"crews",12},{"workfaces",4},{"crew_max_daily_hours",6},{"crew_max_consecutive_days",3},{"validated",true},{"validated_rules",QJsonArray{"complete","FS","crew_capability","resource_capacities","project_and_crew_calendar","productive_duration","crew_daily_hours","crew_consecutive_days"}},{"schedule_ms",scheduling},{"chart_preparation_ms",preparation},{"gantt_viewport_ms",ganttMs},{"network_viewport_ms",networkMs},{"gantt_export_ms",ganttExport},{"network_export_ms",networkExport},{"gantt_full_size",QJsonArray{gantt.fullContentSize().width(),gantt.fullContentSize().height()}},{"network_full_size",QJsonArray{network.fullContentSize().width(),network.fullContentSize().height()}}};
        result["termination_reason"]=project.schedule.termination;
        result["candidate_count"]=project.schedule.candidates;
        result["verified_count"]=project.schedule.verified;
        QSaveFile file(output);if(!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(result).toJson())<0 || !file.commit())throw std::runtime_error("cannot write benchmark JSON");return 0;
    }catch(const std::exception &error){QSaveFile file(parser.value("output"));if(file.open(QIODevice::WriteOnly)){file.write(QJsonDocument(QJsonObject{{"validated",false},{"error",QString::fromUtf8(error.what())}}).toJson());file.commit();}std::fprintf(stderr,"%s\n",error.what());return 1;}
}
