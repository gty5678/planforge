#include <QtTest>
#include "charts/gantt_widget.h"
#include "charts/network_widget.h"
#include "charts/png_export.h"
#include "ui/appearance.h"
#include <QDir>
#include <QFile>
#include <QPainter>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QWheelEvent>
#include <stdexcept>

namespace {
ChartProject project(int count=3) {
    ChartProject p;p.settings.projectStart=QDate(2026,11,2);p.tradeColors["泥瓦工"]="#228855";
    pf::Activity root;root.id=1;root.name="住宅施工";p.tasks.append(root);
    for(int i=0;i<count;++i){pf::Activity t;t.id=i+2;t.parentId=1;t.name=QStringLiteral("墙面施工 %1").arg(i+1);t.trade="泥瓦工";p.tasks.append(t);p.schedule.dates[t.id]={pf::civil(p.settings.projectStart.addDays(i),QTime(8,0)),pf::civil(p.settings.projectStart.addDays(i),QTime(17,0))};if(i)p.dependencies.append({i+1,i+2});}
    p.schedule.dates[1]={p.schedule.dates[2].start,p.schedule.dates[count+1].finish};return p;
}
}
class ChartTests:public QObject {
    Q_OBJECT
private slots:
    void completedWithBreak(){
        auto plan=project(1);
        auto &x=plan.tasks[1].execution;
        x.status=pf::ExecutionStatus::Completed;
        auto span=plan.schedule.dates[2];
        x.actualStart=span.start;x.actualFinish=span.finish;
        x.actualWorkIntervals={{span.start,span.start.addSecs(3600)},{span.finish.addSecs(-3600),span.finish}};
        plan.schedule.actuals[2]=x;
        ChartData data;data.setPreparedProject(plan,{});
        QCOMPARE(data.productiveIntervals[2].size(),2);
        QCOMPARE(data.productiveIntervals[2].first().finish,span.start.addSecs(3600));
    }
    void completedSpanDoesNotInventCrewAttendance(){
        auto plan=project(1);auto &facts=plan.schedule.actuals[2];facts.status=pf::ExecutionStatus::Completed;
        facts.actualStart=plan.schedule.dates[2].start;facts.actualFinish=plan.schedule.dates[2].finish;
        plan.schedule.productiveIntervals[2]={};pf::Resource crew;crew.id=3;plan.tasks[1].assignedCrew=crew;
        ChartData data;data.setProject(plan);QCOMPARE(data.productiveIntervals[2].size(),1);
        QVERIFY(pf::crewPlannedWorkIntervals(plan.tasks,plan.schedule,crew,data.calendar).isEmpty());
    }
    void networkDepthProjectsCrossBranchLinksAndExportsBothStyles() {
        auto plan=project(4);
        pf::Activity other;
        other.id=6;
        other.name="另一阶段";
        plan.tasks.append(other);
        plan.tasks[2].parentId=6;
        plan.tasks[4].parentId=6;
        plan.schedule.dates[1]={plan.schedule.dates[2].start,plan.schedule.dates[4].finish};
        plan.schedule.dates[6]={plan.schedule.dates[3].start,plan.schedule.dates[5].finish};
        ChartData prepared;
        prepared.setProject(plan);
        prepared.critical.taskIds={2,3};
        QTemporaryDir output;
        QVERIFY(output.isValid());
        for (auto style : {NetworkWidget::Style::DoubleArrow,NetworkWidget::Style::SingleNode}) {
            NetworkWidget widget(nullptr,style);
            widget.setVisibleLevels(1);
            widget.setPreparedData(prepared);
            QCOMPARE(widget.nodeGeometry().keys(),(QList<int>{1,6}));
            QCOMPARE(widget.networkData().sourceToDisplay.value(5),6);
            QCOMPARE(widget.criticalTaskIds(),(QSet<int>{1,6}));
            QCOMPARE(widget.links().size(),2);
            QCOMPARE(widget.links().first().count,2);
            QVERIFY(widget.links().first().summary);
            const auto path=output.filePath("summary.png");
            widget.exportFullImage(path);
            QCOMPARE(QImage(path).size(),widget.fullContentSize());
            QSignalSpy changes(&widget,&NetworkWidget::visibleLevelsChanged);
            QVERIFY(widget.revealTask(5));
            QCOMPARE(changes.count(),1);
            QCOMPARE(widget.visibleLevels(),0);
            QVERIFY(widget.nodeGeometry().contains(5));
            widget.setVisibleLevels(2);
            QCOMPARE(widget.nodeGeometry().keys(),(QList<int>{2,3,4,5}));
            widget.setVisibleLevels(0);
            QCOMPARE(widget.nodeGeometry().keys(),(QList<int>{2,3,4,5}));
        }
    }
    void singleNodeViewSharesScheduleButRendersAndExportsItsOwnStyle() {
        auto p=project(3);NetworkWidget doubleView;NetworkWidget singleView(nullptr,NetworkWidget::Style::SingleNode);doubleView.setData(p);singleView.setData(p);doubleView.resize(1200,500);singleView.resize(1200,500);doubleView.show();singleView.show();QTest::qWait(20);
        QCOMPARE(singleView.networkData().tasks.size(),doubleView.networkData().tasks.size());QCOMPARE(singleView.links().size(),doubleView.links().size());
        auto singleGeometry=singleView.nodeGeometry(),doubleGeometry=doubleView.nodeGeometry();for(auto it=singleGeometry.cbegin();it!=singleGeometry.cend();++it){QCOMPARE(it->start,doubleGeometry[it.key()].start);QCOMPARE(it->finish,doubleGeometry[it.key()].finish);}
        auto first=singleView.grab().toImage();QVERIFY(first!=doubleView.grab().toImage());singleView.setShowCriticalPath(false);QTest::qWait(10);QVERIFY(first!=singleView.grab().toImage());singleView.setShowCriticalPath(true);
        QDir().mkpath(QStringLiteral(UI_RENDER_DIRECTORY));QVERIFY(singleView.grab().save(QStringLiteral(UI_RENDER_DIRECTORY)+"/network-single.png"));auto path=QStringLiteral(UI_RENDER_DIRECTORY)+"/network-single-full.png";singleView.exportFullImage(path);QCOMPARE(QImage(path).size(),singleView.fullContentSize());
    }
    void eventNumberingConnectsFinishToStartAndUsesOneNumberForMilestones() {
        auto plan=project(3);
        pf::Activity milestone;
        milestone.id=5;milestone.name="移交确认";milestone.type=pf::ActivityType::Milestone;milestone.durationMinutes=0;
        plan.tasks.append(milestone);
        auto time=pf::civil(QDate(2026,11,6),QTime(8,0));
        plan.schedule.dates[5]={time,time};
        plan.dependencies.append({4,5});
        NetworkWidget widget;widget.setData(plan);
        const auto numbers=widget.eventNumbers();
        for (const auto &relation:plan.dependencies)
            QVERIFY(numbers.value(relation.predecessor).second<numbers.value(relation.successor).first);
        QCOMPARE(numbers.value(5).first,numbers.value(5).second);
    }
    void cyclicInferredDriverPreservesExplicitConstraintsAndEventNumbers() {
        auto plan = project(4);
        plan.dependencies.removeLast();
        ChartData prepared;
        prepared.setProject(plan);
        prepared.critical.drivingLinks = {{4, 2, "resource"}, {4, 5, "availability"}};
        for (auto style : {NetworkWidget::Style::DoubleArrow, NetworkWidget::Style::SingleNode}) {
            NetworkWidget widget(nullptr, style);
            widget.setPreparedData(prepared);
            const auto links = widget.links();
            QCOMPARE(links.size(), 3);
            QCOMPARE(links.last().relation.successor, 5);
            QCOMPARE(links.last().driverLabel, QStringLiteral("开放事件"));
            const auto numbers = widget.eventNumbers();
            QCOMPARE(numbers.size(), 4);
            for (const auto &link : links)
                QVERIFY(numbers.value(link.relation.predecessor).second < numbers.value(link.relation.successor).first);
        }
    }
    void explicitCycleStaysInNetworkViewAndClearsOnRecovery() {
        auto cyclic = project();
        cyclic.dependencies.append({4, 2});
        NetworkWidget widget;
        widget.setData(cyclic);
        QCOMPARE(widget.links().size(), 3);
        QVERIFY(widget.eventNumbers().isEmpty());
        QVERIFY(widget.nodeGeometry().isEmpty());
        QTemporaryDir dir;
        const auto path = dir.filePath("network.png");
        QVERIFY_THROWS_EXCEPTION(std::invalid_argument, widget.exportFullImage(path));
        widget.setData(project());
        QCOMPARE(widget.eventNumbers().size(), 3);
        widget.exportFullImage(path);
        QVERIFY(QFile::exists(path));
    }
    void doubleArrowEventsAreNumberedAndWorkRemainsOnTrueTimeAxis() {
        auto p=project(3);NetworkWidget widget;widget.setData(p);auto numbers=widget.eventNumbers();QCOMPARE(numbers.size(),3);QSet<int> unique;
        for(auto pair:numbers){QVERIFY(pair.first<pair.second);unique.insert(pair.first);unique.insert(pair.second);}QCOMPARE(unique.size(),6);
        for(const auto &relation:p.dependencies)QVERIFY(numbers[relation.predecessor].second<numbers[relation.successor].first);
        auto geometry=widget.nodeGeometry();for(auto it=geometry.cbegin();it!=geometry.cend();++it)QCOMPARE(it->finish.x()-it->start.x(),widget.dayWidth()*9/24);
        widget.resize(1400,580);widget.show();QTest::qWait(20);QDir().mkpath(QStringLiteral(UI_RENDER_DIRECTORY));QVERIFY(widget.grab().save(QStringLiteral(UI_RENDER_DIRECTORY)+"/network-professional.png"));
        auto path=QStringLiteral(UI_RENDER_DIRECTORY)+"/network-professional-full.png";widget.exportFullImage(path);QImage exported(path);QCOMPARE(exported.size(),widget.fullContentSize());
    }
    void networkLaneGeometryLeavesRoomForEventCirclesAndLabels() {
        NetworkWidget widget;widget.setData(project());int count=0;auto lanes=widget.lanes();auto nodes=widget.nodeGeometry();
        for(auto lane:lanes)count=std::max(count,lane+1);
        for(auto it=nodes.cbegin();it!=nodes.cend();++it)
            QCOMPARE(it->start.y(),double(NetworkWidget::HeaderHeight+lanes[it.key()]*NetworkWidget::LaneHeight+68));
        QCOMPARE(widget.fullContentSize().height(),NetworkWidget::HeaderHeight+std::max(1,count)*NetworkWidget::LaneHeight+56);
    }
    void longNetworkActivityKeepsItsNameWhenZoomedOut() {
        ChartProject p;p.settings.projectStart=QDate(2026,11,2);
        pf::Activity task;task.id=1;task.name="墙面抹灰施工";task.type=pf::ActivityType::Waiting;task.calendar=pf::CalendarType::Elapsed;task.durationMinutes=30*1440;p.tasks={task};
        p.schedule.dates[1]={pf::civil(p.settings.projectStart,QTime(8,0)),pf::civil(p.settings.projectStart.addDays(30),QTime(8,0))};
        NetworkWidget chart;chart.resize(900,350);chart.setDayWidth(12);chart.setData(p);chart.show();QTest::qWait(20);
        auto first=chart.viewport()->grab().toImage();p.tasks[0].name="设备安装调试";chart.setData(p);QTest::qWait(20);
        auto second=chart.viewport()->grab().toImage();
        QVERIFY2(first!=second,"A long bar must expose its task name, rather than truncating both names to the same id.");
    }
    void initTestCase(){configureApplicationAppearance(*qobject_cast<QApplication*>(QCoreApplication::instance()));}
    void productiveSessionsAndContinuousSummary() {
        auto p=project();ChartData data;data.setProject(p);
        QCOMPARE(data.productiveIntervals[2].size(),2);QCOMPARE(data.productiveIntervals[2][0].finish.time(),QTime(12,0));QCOMPARE(data.productiveIntervals[2][1].start.time(),QTime(13,0));QCOMPARE(data.productiveIntervals[1].size(),1);
        p.tasks[1].calendar=pf::CalendarType::Elapsed;data.setProject(p);QCOMPARE(data.productiveIntervals[2].size(),1);
        p.tasks[1].noisy=true;data.setProject(p);QCOMPARE(data.productiveIntervals[2].size(),2);
        p.tasks[1].noisy=false;p.tasks[1].calendar=pf::CalendarType::Working;p.schedule.dates[2]={pf::civil(QDate(2026,11,6),QTime(8,0)),pf::civil(QDate(2026,11,9),QTime(17,0))};data.setProject(p);QCOMPARE(data.productiveIntervals[2].size(),4);for(auto s:data.productiveIntervals[2])QVERIFY(s.start.date().dayOfWeek()<6);
    }
    void hierarchyColorsAndCriticalSwitch() {
        auto p=project();GanttWidget chart;chart.setData(p);QCOMPARE(chart.visibleRows().size(),4);QCOMPARE(chart.taskColor(1),QColor("#228855"));chart.setCollapsed(1,true);QCOMPARE(chart.visibleRows().size(),1);QCOMPARE(chart.visibleRows()[0].descendants,3);chart.setCollapsed(1,false);QCOMPARE(chart.visibleRows().size(),4);chart.setMaxDepth(0);QCOMPARE(chart.visibleRows().size(),1);chart.setCollapsed(1,false);QCOMPARE(chart.visibleRows().size(),4);
        p.tasks.last().trade="电工";chart.setData(p);QCOMPARE(chart.taskColor(1),QColor("#315B76"));chart.expandAll();chart.setShowCriticalPath(true);QCOMPARE(chart.taskColor(4),QColor("#D32F2F"));chart.setShowCriticalPath(false);QCOMPARE(chart.taskColor(4),QColor("#607D8B"));
    }
    void crewHoursAndRestDaysAreVisibleGaps() {
        auto p=project(1);pf::Resource crew;crew.id=7;crew.name="日班";crew.type=pf::ResourceType::Crew;crew.skills={"泥瓦工"};crew.availabilityExceptions[QDate(2026,11,3)]=false;p.tasks[1].assignedCrew=crew;p.tasks[1].crewRequired=true;p.tasks[1].durationMinutes=480;p.schedule.crewAssignments[2]=7;p.settings.crewMaxDailyHours=4;p.schedule.dates[2]={pf::civil(QDate(2026,11,2),QTime(8,0)),pf::civil(QDate(2026,11,4),QTime(12,0))};p.schedule.dates[1]=p.schedule.dates[2];ChartData data;data.setProject(p);auto intervals=data.productiveIntervals[2];QCOMPARE(intervals.size(),2);QCOMPARE(intervals[0].start.date(),QDate(2026,11,2));QCOMPARE(intervals[1].start.date(),QDate(2026,11,4));for(auto span:intervals)QCOMPARE(span.start.secsTo(span.finish),qint64(4*3600));
    }
    void recordedWorkLedgerDeterminesRestDayInsteadOfGuessing() {
        auto p=project(1);p.settings.crewMaxDailyHours=4;p.settings.crewMaxConsecutiveDays=3;pf::Resource crew;crew.id=7;crew.type=pf::ResourceType::Crew;crew.skills={"泥瓦工"};p.tasks[1].assignedCrew=crew;p.tasks[1].durationMinutes=960;p.schedule.crewAssignments[2]=7;p.schedule.dates[2]={pf::civil(QDate(2026,11,2),QTime(8,0)),pf::civil(QDate(2026,11,6),QTime(12,0))};p.schedule.dates[1]=p.schedule.dates[2];for(int day:{2,3,5,6})p.schedule.productiveIntervals[2].append({pf::civil(QDate(2026,11,day),QTime(8,0)),pf::civil(QDate(2026,11,day),QTime(12,0))});ChartData data;data.setProject(p);auto intervals=data.productiveIntervals[2];QCOMPARE(intervals.size(),4);QCOMPARE(intervals[2].start.date(),QDate(2026,11,5));for(auto interval:intervals)QVERIFY(interval.start.date()!=QDate(2026,11,4));auto rows=pf::crewActualWorkIntervals(p.tasks,p.schedule,crew,data.calendar.limitedDailyHours(4),3);QCOMPARE(rows.size(),4);QCOMPARE(rows[2].dates.start.date(),QDate(2026,11,5));
    }
    void scrollingKeepsLabelsAndHeaderFrozen() {
        GanttWidget chart;chart.resize(850,380);chart.setData(project(35));chart.show();QTest::qWait(30);QVERIFY(chart.horizontalScrollBar()->maximum()>0);QVERIFY(chart.verticalScrollBar()->maximum()>0);
        auto before=chart.viewport()->grab().toImage();chart.horizontalScrollBar()->setValue(500);QTest::qWait(10);auto horizontal=chart.viewport()->grab().toImage();QCOMPARE(before.copy(0,0,249,before.height()),horizontal.copy(0,0,249,horizontal.height()));
        chart.verticalScrollBar()->setValue(200);QTest::qWait(10);auto vertical=chart.viewport()->grab().toImage();QCOMPARE(horizontal.copy(0,0,horizontal.width(),53),vertical.copy(0,0,vertical.width(),53));QVERIFY(horizontal!=vertical);
        double position=(chart.horizontalScrollBar()->value()+600-250)/chart.dayWidth();QSignalSpy spy(&chart,&ChartView::dayWidthChanged);chart.setDayWidth(120,600);QCOMPARE(spy.count(),1);QVERIFY(std::abs((chart.horizontalScrollBar()->value()+600-250)/chart.dayWidth()-position)<.02);
        QWheelEvent wheel(QPointF(600,180),QPointF(600,180),{},QPoint(0,-120),Qt::NoButton,Qt::ShiftModifier,Qt::NoScrollPhase,false);auto x=chart.horizontalScrollBar()->value();QApplication::sendEvent(chart.viewport(),&wheel);QVERIFY(chart.horizontalScrollBar()->value()>x);
    }
    void middleDragPansBothAxesAndReleaseStopsPanning() {
        GanttWidget chart;chart.resize(850,380);chart.setData(project(50));chart.show();QTest::qWait(20);chart.horizontalScrollBar()->setValue(300);chart.verticalScrollBar()->setValue(300);QTest::mousePress(chart.viewport(),Qt::MiddleButton,Qt::NoModifier,QPoint(650,250));QTest::mouseMove(chart.viewport(),QPoint(550,190));QCOMPARE(chart.horizontalScrollBar()->value(),400);QCOMPARE(chart.verticalScrollBar()->value(),360);QTest::mouseRelease(chart.viewport(),Qt::MiddleButton,Qt::NoModifier,QPoint(550,190));QTest::mouseMove(chart.viewport(),QPoint(500,160));QCOMPARE(chart.horizontalScrollBar()->value(),400);QCOMPARE(chart.verticalScrollBar()->value(),360);QVERIFY(chart.viewport()->cursor().shape()!=Qt::ClosedHandCursor);
        QWheelEvent wheel(QPointF(600,180),QPointF(600,180),{},QPoint(0,-120),Qt::NoButton,Qt::ControlModifier|Qt::ShiftModifier,Qt::NoScrollPhase,false);QApplication::sendEvent(chart.viewport(),&wheel);QCOMPARE(chart.horizontalScrollBar()->value(),400);QCOMPARE(chart.verticalScrollBar()->value(),444);
    }
    void streamedPngPreservesPixelsAndExistingFileOnFailure() {
        QTemporaryDir dir;QVERIFY(dir.isValid());auto path=dir.filePath("strips.png");int strips=0;
        exportChartPng(path,QSize(301,400),[&](QPainter &p,QRect clip){++strips;p.setCompositionMode(QPainter::CompositionMode_Source);for(int y=clip.top();y<=clip.bottom();++y)p.fillRect(QRect(0,y,301,1),QColor(y%256,50,180,200));});QCOMPARE(strips,4);QImage image(path);QCOMPARE(image.size(),QSize(301,400));for(int y:{0,127,128,255,256,399})QCOMPARE(image.pixelColor(10,y),QColor(y%256,50,180,200));
        QFile file(path);QVERIFY(file.open(QIODevice::ReadOnly));auto original=file.readAll();file.close();QVERIFY_THROWS_EXCEPTION(std::runtime_error, exportChartPng(path,QSize(301,400),[](QPainter &p,QRect clip){p.fillRect(clip,Qt::red);if(clip.top()>0)throw std::runtime_error("simulate failed renderer");}));QVERIFY(file.open(QIODevice::ReadOnly));QCOMPARE(file.readAll(),original);file.close();QVERIFY_THROWS_EXCEPTION(std::invalid_argument, exportChartPng(path,QSize(60001,4),[](QPainter&,QRect){}));
    }
    void fullExportsAndTrueTimeGeometry() {
        auto p=project(12);GanttWidget gantt;gantt.resize(650,300);gantt.setData(p);gantt.show();NetworkWidget network;network.resize(650,300);network.setData(p);QCOMPARE(network.networkData().tasks.size(),12);auto flat=p;flat.tasks.removeFirst();flat.schedule.dates.remove(1);for(auto &task:flat.tasks)task.parentId.reset();network.setData(flat);network.show();QTest::qWait(20);
        auto nodes=network.nodeGeometry();QVERIFY(nodes.contains(2));QCOMPARE(nodes[2].finish.x()-nodes[2].start.x(),network.dayWidth()*9/24);QCOMPARE(network.links().size(),11);QVERIFY(network.criticalTaskIds().contains(13));
        QDir().mkpath(QStringLiteral(UI_RENDER_DIRECTORY));auto ganttPath=QStringLiteral(UI_RENDER_DIRECTORY)+"/gantt-full.png",networkPath=QStringLiteral(UI_RENDER_DIRECTORY)+"/network-full.png";gantt.exportFullImage(ganttPath);network.exportFullImage(networkPath);QImage gi(ganttPath),ni(networkPath);QCOMPARE(gi.size(),gantt.fullContentSize());QCOMPARE(ni.size(),network.fullContentSize());QVERIFY(gi.width()>gantt.viewport()->width());QVERIFY(gi.height()>gantt.viewport()->height());
        gantt.setCollapsed(1,true);QTemporaryDir dir;auto collapsed=dir.filePath("collapsed.png");gantt.exportFullImage(collapsed);QImage ci(collapsed);QCOMPARE(ci.height(),GanttWidget::HeaderHeight+GanttWidget::RowHeight);QVERIFY(ci.width()>gantt.viewport()->width());
    }
    void ganttSplitBarHitGeometry(){
        auto p=project(15);
        ChartData data;data.setProject(p);
        const auto start=p.schedule.dates[8].start;
        data.productiveIntervals[8]={{start,start.addSecs(7200)},{start.addSecs(18000),start.addSecs(28800)}};
        GanttWidget g;g.resize(560,240);g.setPreparedData(data);g.show();QTest::qWait(20);
        for(int zoom:{64,92}){
            g.setDayWidth(zoom);
            const auto bars=g.barRects(8);QCOMPARE(bars.size(),2);
            g.horizontalScrollBar()->setValue(int(bars.first().x())-GanttWidget::LabelWidth-40);
            g.verticalScrollBar()->setValue(130);
            const QPoint offset(g.horizontalScrollBar()->value(),g.verticalScrollBar()->value());
            QVERIFY(offset.x()>0 && offset.y()>0);
            const auto a=bars.first().translated(-offset),b=bars.last().translated(-offset);
            const int y=a.center().toPoint().y();
            QCOMPARE(g.hitTaskAt(a.center().toPoint()),8);
            QCOMPARE(g.hitTaskAt(b.center().toPoint()),8);
            QCOMPARE(g.hitTaskAt({32,y}),8);
            for(int x:{int(a.left())-3,int((a.right()+b.left())/2),int(b.right())+3})
                QCOMPARE(g.hitTaskAt({x,y}),0);
            QCOMPARE(g.hitTaskAt({int(a.center().x()),int(a.bottom())+3}),0);
            QCOMPARE(g.hitTaskAt({-1,y}),0);
        }
    }
    void hitTestingRejectsChromeAndAmbiguousNodes() {
        auto p=project(3);
        GanttWidget gantt;gantt.resize(900,360);gantt.setData(p);gantt.show();QTest::qWait(20);
        gantt.horizontalScrollBar()->setValue(0);gantt.verticalScrollBar()->setValue(0);
        int row=gantt.rowIndex(3);QVERIFY(row>=0);
        QCOMPARE(gantt.hitTaskAt(QPoint(GanttWidget::LabelWidth+10,4)),0);
        QVERIFY(!gantt.barRects(3).isEmpty());
        QCOMPARE(gantt.hitTaskAt(gantt.barRects(3).first().center().toPoint()),3);
        QCOMPARE(gantt.hitTaskAt(QPoint(GanttWidget::LabelWidth+10,GanttWidget::HeaderHeight+gantt.visibleRows().size()*GanttWidget::RowHeight+4)),0);
        gantt.setCollapsed(1,true);
        QVERIFY(gantt.rowIndex(3)<0);
        QVERIFY(gantt.revealTask(3));
        QVERIFY(gantt.rowIndex(3)>=0);

        // At the minimum zoom, two milestones on the same lane separated by the
        // lane clearance have overlapping hit bodies. The hit test must not guess.
        auto touching=project(2);
        touching.dependencies.clear();
        for(int id:{2,3}){auto &task=touching.tasks[id-1];task.type=pf::ActivityType::Milestone;task.durationMinutes=0;}
        auto first=pf::civil(QDate(2026,11,2),QTime(8,0)),second=pf::civil(QDate(2026,11,3),QTime(14,0));
        touching.schedule.dates[2]={first,first};
        touching.schedule.dates[3]={second,second};
        touching.schedule.dates[1]={first,second};
        NetworkWidget network;network.setDayWidth(12);network.setData(touching);
        const auto nodes=network.nodeGeometry();
        QVERIFY(nodes.contains(2) && nodes.contains(3));
        QCOMPARE(network.hitTaskAt(QPoint(10,10)),0);
        bool ambiguous=false;
        QRectF overlap=nodes[2].body.adjusted(-5,-6,5,6).intersected(nodes[3].body.adjusted(-5,-6,5,6));
        QVERIFY(!overlap.isEmpty());
        QCOMPARE(network.hitTaskAt(overlap.center().toPoint(),&ambiguous),0);
        QVERIFY(ambiguous);
        network.revealTask(3);
        auto all=network.nodeGeometry();
        QVERIFY(all.contains(2) && all.contains(3));
        const QPointF inside=nodes[2].body.center();
        QCOMPARE(network.hitTaskAt(inside.toPoint()),2);
    }
    void resourceAndOpeningDriversSurviveDisplayMapping() {
        auto p=project();p.tasks.removeFirst();for(auto &task:p.tasks)task.parentId.reset();p.schedule.dates.remove(1);p.dependencies.clear();ChartData prepared;prepared.setProject(p);prepared.critical.taskIds={2,3,4};prepared.critical.processLinks.clear();prepared.critical.drivingLinks={{2,3,"resource"},{3,4,"activation"}};NetworkWidget network;network.setPreparedData(prepared);QCOMPARE(network.links().size(),2);QCOMPARE(network.links()[0].driverLabel,QStringLiteral("资源驱动"));QCOMPARE(network.links()[1].driverLabel,QStringLiteral("开放事件"));for(const auto &link:network.links())QVERIFY(link.critical);
        auto collapsed=project();prepared.setProject(collapsed);prepared.critical.taskIds={2,3,4};prepared.critical.drivingLinks={{2,3,"resource"}};network.setPreparedData(prepared);QCOMPARE(network.networkData().tasks.size(),3);QCOMPARE(network.links().size(),2);QVERIFY(network.criticalTaskIds().contains(2));
    }
};
QTEST_MAIN(ChartTests)
#include "chart_tests.moc"
