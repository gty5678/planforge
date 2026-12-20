#pragma once
#include "pfl_display.h"
#include "charts/gantt_widget.h"
#include "charts/network_widget.h"
#include "planforge/text/pfl.h"
#include <QToolBar>
#include <QSpinBox>
#include <QSlider>
#include <QSettings>

namespace pf::ui {
inline ChartData prepareCharts(const text::Input &input,const ScheduleResult &result,const CriticalPathResult &chain){
    ChartProject project;
    project.schedule=result;
    for(const auto &trade:input.catalog.trades)project.tradeColors[trade.name]=trade.color;
    project.tasks=input.model.tasks;
    project.resourcePool=displayResourcePool(input);
    project.dependencies=input.model.dependencies;
    project.effectiveCalendar=input.model.calendar;
    project.dailyLimit=input.options.crewMaxDailyHours;
    project.settings.projectStart=input.model.projectStart.date();
    project.settings.crewMaxConsecutiveDays=input.options.crewMaxConsecutiveDays;
    ChartData data;
    data.setPreparedProject(project,chain);
    return data;
}
// Each publication replaces all pending pages. The owning window clears them on revision changes.
class ChartPages {
    std::optional<ChartData> data;
    QSet<QWidget *> pending;
public:
    void clear(){pending.clear();data.reset();}
    void publish(ChartData prepared,GanttWidget *gantt,NetworkWidget *dual,NetworkWidget *single,QWidget *visible){
        data=std::move(prepared);
        pending={gantt,dual,single};
        ensure(visible);
    }
    void ensure(QWidget *page){
        if(!pending.contains(page))return;
        if(auto *gantt=qobject_cast<GanttWidget *>(page))gantt->setPreparedData(*data);
        else static_cast<NetworkWidget *>(page)->setPreparedData(*data);
        pending.remove(page);
        if(pending.isEmpty())data.reset();
    }
};

// Preferences are scoped to the canonical project path and chart instance.
inline std::function<void(QString)> chartControls(QToolBar *bar,ChartView *view){
    auto *g=qobject_cast<GanttWidget *>(view);
    auto *n=qobject_cast<NetworkWidget *>(view);
    auto prefix=[view]{return view->property("chartPrefix").toString();};
    auto *depth=new QSpinBox;
    depth->setObjectName(view->objectName()+"Levels");
    depth->setRange(0,100);
    depth->setSpecialValueText("全部层级");
    depth->setPrefix("层级 ");
    bar->addWidget(depth);
    auto levels=[=](int v){
        if(g)g->setMaxDepth(v?std::optional<int>(v-1):std::nullopt);
        else n->setVisibleLevels(v);
        if(!prefix().isEmpty())QSettings().setValue(prefix()+"levels",v);
    };
    QObject::connect(depth,&QSpinBox::valueChanged,view,levels);
    if(g)QObject::connect(g,&GanttWidget::levelsCleared,depth,[depth]{depth->setValue(0);});
    if(n)QObject::connect(n,&NetworkWidget::visibleLevelsChanged,depth,&QSpinBox::setValue);
    bar->addAction("重新应用当前层级",view,[=]{levels(depth->value());});
    bar->addAction("展开",view,[=]{depth->setValue(0);if(g)g->expandAll();});
    bar->addAction("收起",view,[=]{depth->setValue(1);if(g)g->collapseAll();});
    auto toggle=[&](QString title,QString key,auto apply){
        auto *action=bar->addAction(title);
        action->setCheckable(true);
        action->setChecked(true);
        apply(true);
        QObject::connect(action,&QAction::toggled,view,[=](bool on){
            apply(on);
            if(!prefix().isEmpty())QSettings().setValue(prefix()+key,on);
        });
        return action;
    };
    auto *critical=toggle("控制链","critical",[=](bool on){
        if(g)g->setShowCriticalPath(on);else n->setShowCriticalPath(on);
    });
    auto *events=g?toggle("里程碑","events",[=](bool on){g->setShowMilestones(on);}):nullptr;
    auto *zoom=new QSlider(Qt::Horizontal);
    zoom->setRange(5,240);
    zoom->setMinimumWidth(130);
    zoom->setMaximumWidth(270);
    auto initial=view->dayWidth();
    zoom->setValue(qRound(initial));
    bar->addWidget(zoom);
    QObject::connect(zoom,&QSlider::valueChanged,view,[=](int v){view->setDayWidth(v);});
    QObject::connect(view,&ChartView::dayWidthChanged,zoom,[=](double v){
        QSignalBlocker block(zoom);
        zoom->setValue(qRound(v));
        if(!prefix().isEmpty())QSettings().setValue(prefix()+"width",v);
    });
    return [=](QString path){
        view->setProperty("chartPrefix",path+"charts/"+view->objectName()+"/");
        QSettings settings;
        critical->setChecked(settings.value(prefix()+"critical",true).toBool());
        if(events)events->setChecked(settings.value(prefix()+"events",true).toBool());
        depth->setValue(settings.value(prefix()+"levels",0).toInt());
        levels(depth->value());
        view->setDayWidth(settings.value(prefix()+"width",initial).toDouble());
    };
}
}
