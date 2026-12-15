#pragma once
#include "charts/gantt_widget.h"
#include "charts/network_widget.h"
#include "planforge/text/pfl.h"
#include <QToolBar>
#include <QSpinBox>
#include <QSlider>
#include <QSettings>

namespace pf::ui {
inline ChartData prepareCharts(const text::Input &input,const ScheduleResult &result){
    ChartProject project;
    project.schedule=result;
    for(const auto &trade:input.catalog.trades)project.tradeColors[trade.name]=trade.color;
    project.tasks=SchedulingEngine::normalize(input.model,input.options).tasks;
    project.dependencies=input.model.dependencies;
    project.effectiveCalendar=input.model.calendar;
    project.dailyLimit=input.options.crewMaxDailyHours;
    project.settings.projectStart=input.model.projectStart.date();
    project.settings.crewMaxConsecutiveDays=input.options.crewMaxConsecutiveDays;
    ChartData data;
    data.setProject(project);
    return data;
}
inline void chartControls(QToolBar *bar,ChartView *view){
    auto *g=qobject_cast<GanttWidget *>(view);
    auto *n=qobject_cast<NetworkWidget *>(view);
    auto prefix="charts/"+view->objectName()+"/";
    auto *depth=new QSpinBox;
    depth->setRange(0,100);
    depth->setSpecialValueText("全部层级");
    depth->setPrefix("层级 ");
    bar->addWidget(depth);
    QObject::connect(depth,&QSpinBox::valueChanged,view,[=](int v){
        if(g)g->setMaxDepth(v?std::optional<int>(v-1):std::nullopt);
        else n->setVisibleLevels(v);
        QSettings().setValue(prefix+"levels",v);
    });
    depth->setValue(QSettings().value(prefix+"levels",0).toInt());
    auto toggle=[&](QString title,QString key,auto apply){
        auto *action=bar->addAction(title);
        action->setCheckable(true);
        action->setChecked(QSettings().value(prefix+key,true).toBool());
        apply(action->isChecked());
        QObject::connect(action,&QAction::toggled,view,[=](bool on){
            apply(on);
            QSettings().setValue(prefix+key,on);
        });
    };
    toggle("控制链","critical",[=](bool on){
        if(g)g->setShowCriticalPath(on);else n->setShowCriticalPath(on);
    });
    if(g)toggle("里程碑","events",[=](bool on){g->setShowMilestones(on);});
    auto *zoom=new QSlider(Qt::Horizontal);
    zoom->setRange(5,240);
    zoom->setMinimumWidth(150);
    bar->addWidget(zoom);
    QObject::connect(zoom,&QSlider::valueChanged,view,[=](int v){view->setDayWidth(v);});
    QObject::connect(view,&ChartView::dayWidthChanged,zoom,[=](double v){
        QSignalBlocker block(zoom);
        zoom->setValue(qRound(v));
        QSettings().setValue(prefix+"width",v);
    });
    zoom->setValue(QSettings().value(prefix+"width",view->dayWidth()).toInt());
}
}
