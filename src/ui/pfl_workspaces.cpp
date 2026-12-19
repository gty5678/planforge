#include "pfl_window_p.h"
#include "pfl_forms.h"
#include "pfl_tools.h"
#include "pfl_display.h"
#include "pfl_analysis.h"
#include "pfl_form_p.h"
#include "pfl_history.h"
#include "pfl_compare_dialog.h"
#include <QAction>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollBar>
#include <QStatusBar>
#include <QSignalBlocker>
#include <QScopedValueRollback>
#include <QSplitter>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>
#include <QHBoxLayout>

namespace pf::ui {
using namespace forms;
namespace {
enum ConflictColumn {TaskColumn=1,ResourceColumn,SpaceColumn,MaterialColumn};
enum ConflictRole {TargetKind=Qt::UserRole,TargetId};
void linkCell(QTreeWidgetItem *row,int column,const QString &kind,const QString &id){
    if(id.isEmpty())return;
    row->setData(column,TargetKind,kind);
    row->setData(column,TargetId,id);
    row->setToolTip(column,"双击定位 "+id);
    auto font=row->font(column);
    font.setUnderline(true);
    row->setFont(column,font);
}
QString recordKey(const text::Record &r){
    return r.at.entity.isEmpty()?value(r,"@id"):r.at.entity;
}
QString displayState(const text::Record &r){
    for(auto key:QStringList{"handed_over","accessible","restricted","protected","closed","accepted"})
        if(r.fields.contains(key))return displayValue(key)+"："+displayValue(value(r,key));
    return {};
}
const QStringList catalogSubpages{"processes","steps","step_links","links","instances","library"};
const QStringList spaceSubpages{"workfaces","nodes","segments","routes","states","conditions","effects"};
const QStringList siteSubpages{"actuals","materials","spatial","timeline"};
const QStringList analysisSubpages{"report","chain","bottlenecks","compare","history"};
}

// Embedded record list used by work areas. It never duplicates business
// validation: add/edit uses editBusiness and advanced operations reuse manage().
class SectionView final:public QWidget {
public:
    SectionView(QWidget *host,text::ProjectDocument &doc,const QString &section,
                const QStringList &headers,std::function<QStringList(const text::Record &,const text::ProjectDocument &)> cells,
                std::function<void()> changed,std::function<void(const text::Record &)> locateSource,
                std::function<std::function<bool(const text::Record &)>()> filterFactory={},
                std::function<Features()> featuresProvider={})
        :QWidget(host),doc_(doc),section_(section),headers_(headers),cells_(std::move(cells)),
         changed_(std::move(changed)),locateSource_(std::move(locateSource)),filterFactory_(std::move(filterFactory)),
         featuresProvider_(std::move(featuresProvider)){
        setObjectName("sectionView_"+section);
        auto *layout=new QVBoxLayout(this);
        layout->setContentsMargins(0,0,0,0);
        auto *bar=new QHBoxLayout;
        layout->addLayout(bar);
        auto button=[&](const QString &label,auto fn){
            auto *b=new QPushButton(label);
            b->setAutoDefault(false);
            bar->addWidget(b);
            connect(b,&QPushButton::clicked,this,fn);
            return b;
        };
        add_=button("新增",[this]{
            if(!doc_.snapshot() || !moduleWritable())return;
            editBusiness(this,doc_,section_,std::nullopt,nullptr,{},false,false,false,contextFor());
            notifyChanged();
        });
        add_->setObjectName("sectionAdd");
        edit_=button("编辑",[this]{
            if(!moduleWritable())return;
            auto *r=currentRecord();
            if(!r)return;
            editBusiness(this,doc_,section_,*r,nullptr,{},false,false,false,contextFor());
            notifyChanged();
        });
        edit_->setObjectName("sectionEdit");
        manage_=button("管理与删除…",[this]{
            if(!moduleWritable())return;
            QString target=manage(this,doc_,section_,{},0,locateSource_,{},contextFor());
            if(!target.isEmpty() && section_=="MATERIALS")return;
            notifyChanged();
        });
        manage_->setObjectName("sectionManage");
        locate_=button("定位 PFL 源码",[this]{
            if(auto *r=currentRecord()){if(locateSource_)locateSource_(*r);}
        });
        locate_->setObjectName("sectionLocate");
        bar->addStretch();
        tree_=new QTreeWidget;
        tree_->setObjectName("sectionTree_"+section);
        tree_->setRootIsDecorated(false);
        tree_->setAlternatingRowColors(true);
        tree_->setSelectionBehavior(QAbstractItemView::SelectRows);
        tree_->setHeaderLabels(headers);
        layout->addWidget(tree_,1);
        connect(tree_,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem *,int){if(edit_)edit_->click();});
        connect(tree_,&QTreeWidget::currentItemChanged,this,[this]{
            if(edit_)edit_->setEnabled(moduleWritable() && tree_->currentItem()!=nullptr);
            if(locate_)locate_->setEnabled(tree_->currentItem()!=nullptr);
        });
        refresh();
    }
    QTreeWidget *tree() const{return tree_;}
    QPushButton *addButton() const{return add_;}
    QPushButton *editButton() const{return edit_;}
    QPushButton *manageButton() const{return manage_;}
    QPushButton *extraButton(const QString &title,std::function<void(const SectionView *)> fn){
        auto *layout=qobject_cast<QHBoxLayout *>(this->layout()->itemAt(0)->layout());
        auto *b=new QPushButton(title);
        b->setAutoDefault(false);
        if(layout)layout->insertWidget(layout->count()-1,b);
        connect(b,&QPushButton::clicked,this,[this,fn]{fn(this);});
        return b;
    }
    const text::Record *currentRecord() const{
        auto *item=tree_->currentItem();
        if(!item)return nullptr;
        int line=item->data(0,Qt::UserRole+1).toInt();
        for(const auto &r:entries_)if(r.at.line==line)return &r;
        return nullptr;
    }
    bool moduleWritable() const{
        if(!featuresProvider_)return true;
        const Features features=featuresProvider_();
        if(!sectionOption(section_,features).visible())return false;
        if(section_=="RESOURCES")
            return !resourceBusinessContext(features,{}).allowedResourceTypes.isEmpty();
        return true;
    }
    BusinessContext contextFor() const{
        BusinessContext context;
        if(!featuresProvider_)return context;
        const Features features=featuresProvider_();
        context.features=features;
        if(section_=="RESOURCES"){
            const auto resource=resourceBusinessContext(features,{});
            context.allowedResourceTypes=resource.allowedResourceTypes;
            context.defaultResourceType=resource.defaultResourceType;
            context.createResourceType=resource.createResourceType;
        }
        return context;
    }
    QString currentKey() const{auto *r=currentRecord();return r?recordKey(*r):QString();}
    bool selectRecord(const QString &id,QString *reason=nullptr){
        if(entries_.isEmpty()){if(reason)*reason=QStringLiteral("当前工作区没有记录");return false;}
        if(id.isEmpty()){tree_->setCurrentItem(tree_->topLevelItem(0));return true;}
        for(int i=0;i<tree_->topLevelItemCount();++i){
            auto *item=tree_->topLevelItem(i);
            if(item->data(0,Qt::UserRole).toString()==id || item->text(0)==id || item->data(0,Qt::UserRole+2).toString()==id){
                tree_->setCurrentItem(item);tree_->scrollToItem(item);return true;
            }
        }
        if(reason)*reason=QStringLiteral("对象不存在、已删除或不在当前列表：")+id;
        return false;
    }
    QVector<text::Record> entries() const{return entries_;}
    void refresh(){
        auto selected=tree_->currentItem()?tree_->currentItem()->data(0,Qt::UserRole).toString():QString();
        auto selectedLine=tree_->currentItem()?tree_->currentItem()->data(0,Qt::UserRole+1).toInt():0;
        auto scroll=tree_->verticalScrollBar()->value();
        entries_.clear();tree_->clear();
        filter_=filterFactory_?filterFactory_():std::function<bool(const text::Record &)>{};
        for(const auto &r:doc_.records()){
            if(r.at.section!=section_)continue;
            if(filter_ && !filter_(r))continue;
            auto values=cells_?cells_(r,doc_):QStringList{};
            auto *item=new QTreeWidgetItem(tree_,values);
            item->setData(0,Qt::UserRole,recordKey(r));
            item->setData(0,Qt::UserRole+1,r.at.line);
            if(section_=="SPACE_STATE" || section_.startsWith("SPACE_"))item->setData(0,Qt::UserRole+2,value(r,"@id"));
            entries_.append(r);
            if(r.at.line==selectedLine || (!selected.isEmpty() && recordKey(r)==selected))tree_->setCurrentItem(item);
        }
        if(tree_->currentItem())tree_->scrollToItem(tree_->currentItem());
        tree_->verticalScrollBar()->setValue(scroll);
        if(tree_->topLevelItemCount() && !tree_->currentItem())tree_->setCurrentItem(tree_->topLevelItem(0));
        const bool writable=moduleWritable();
        if(add_)add_->setEnabled(writable);
        if(edit_)edit_->setEnabled(writable && tree_->currentItem()!=nullptr);
        if(manage_)manage_->setEnabled(writable);
        if(locate_)locate_->setEnabled(tree_->currentItem()!=nullptr);
        shownRevision_=doc_.revision();
    }
    quint64 shownRevision() const{return shownRevision_;}
private:
    void notifyChanged(){
        refresh();
        if(changed_)changed_();
    }
    text::ProjectDocument &doc_;
    QString section_;
    QStringList headers_;
    std::function<QStringList(const text::Record &,const text::ProjectDocument &)> cells_;
    std::function<void()> changed_;
    std::function<void(const text::Record &)> locateSource_;
    std::function<std::function<bool(const text::Record &)>()> filterFactory_;
    std::function<Features()> featuresProvider_;
    std::function<bool(const text::Record &)> filter_;
    QTreeWidget *tree_=nullptr;
    QPushButton *add_=nullptr,*edit_=nullptr,*manage_=nullptr,*locate_=nullptr;
    QVector<text::Record> entries_;
    quint64 shownRevision_=0;
};

namespace {
QString fmtDate(const QString &s){return s.isEmpty()?QStringLiteral("未记录"):s;}
}

QWidget *PflWindow::buildTasksWorkspace(){
    auto *page=new QWidget;
    page->setObjectName("tasksWorkspace");
    auto *layout=new QVBoxLayout(page);
    layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);
    if(auto *tb=findChild<QToolBar *>("taskBar"))layout->addWidget(tb);
    layout->addWidget(rows,1);
    return page;
}

QWidget *PflWindow::buildCalendarWorkspace(std::function<void(QDate)> editDate){
    auto *page=new QWidget;
    page->setObjectName("projectCalendarPage");
    auto *layout=new QVBoxLayout(page);
    auto *rules=new QLabel;
    rules->setWordWrap(true);
    auto *edit=new QPushButton("编辑工作日与班次…");
    edit->setObjectName("editProjectCalendar");
    auto *header=new QHBoxLayout;
    header->addWidget(rules,1);
    header->addWidget(edit);
    layout->addLayout(header);
    auto *month=new QCalendarWidget;
    month->setObjectName("projectMonth");
    month->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
    auto *list=new QTreeWidget;
    list->setHeaderLabels({"日期例外","出勤","备注"});
    list->setRootIsDecorated(false);
    list->header()->setSectionResizeMode(0,QHeaderView::ResizeToContents);
    list->header()->setSectionResizeMode(1,QHeaderView::ResizeToContents);
    auto *split=new QSplitter;
    split->addWidget(month);
    split->addWidget(list);
    split->setStretchFactor(0,2);
    split->setStretchFactor(1,1);
    layout->addWidget(split,1);
    auto *detail=new QLabel;
    auto *change=new QPushButton("编辑所选日期…");
    change->setObjectName("editProjectDate");
    auto *footer=new QHBoxLayout;
    footer->addWidget(detail,1);
    footer->addWidget(change);
    layout->addLayout(footer);
    connect(edit,&QPushButton::clicked,page,[editDate]{editDate({});});
    connect(change,&QPushButton::clicked,page,[=]{editDate(month->selectedDate());});
    connect(month,&QCalendarWidget::activated,page,editDate);
    connect(list,&QTreeWidget::currentItemChanged,page,[month](QTreeWidgetItem *item){
        if(item)month->setSelectedDate(QDate::fromString(item->text(0),Qt::ISODate));
    });
    auto showDay=[this,month,detail]{
        auto input=doc.snapshot();
        if(!input){detail->clear();return;}
        const auto date=month->selectedDate();
        const auto &calendar=input->model.calendar;
        detail->setText(date.toString("yyyy-MM-dd  dddd")+
            (calendar.isWorkingDay(date)?"  上班":"  休息")+
            (calendar.exceptions.contains(date)?"（日期例外）":"（常规规则）"));
    };
    connect(month,&QCalendarWidget::selectionChanged,page,showDay);
    refreshProjectCalendar=[=,this,start=QDate()]() mutable {
        auto input=doc.snapshot();
        page->setEnabled(bool(input));
        list->clear();
        month->setDateTextFormat(QDate(),QTextCharFormat());
        rules->clear();
        showDay();
        if(!input)return;
        if(start!=input->model.projectStart.date()){
            start=input->model.projectStart.date();
            month->setSelectedDate(start);
        }
        const auto &calendar=input->model.calendar;
        QStringList sessions;
        for(const auto &[from,to]:calendar.sessions)
            sessions<<from.toString("HH:mm")+"–"+to.toString("HH:mm");
        rules->setText(QString("项目日历    %1    %2").arg(calendar.weekendWorking?"周一至周日":"周一至周五",sessions.join("    ")));
        QMap<QDate,QString> notes;
        for(const auto &record:doc.records())
            if(record.at.section=="CALENDAR_EXCEPTIONS" && value(record,"@id").isEmpty())
                notes.insert(QDate::fromString(value(record,"@date"),Qt::ISODate),value(record,"name"));
        for(auto it=calendar.exceptions.cbegin();it!=calendar.exceptions.cend();++it){
            QTextCharFormat style;
            style.setBackground(QColor(it.value()?"#ccefe4":"#ffd6d6"));
            style.setForeground(QColor("#182735"));
            month->setDateTextFormat(it.key(),style);
            new QTreeWidgetItem(list,{it.key().toString(Qt::ISODate),it.value()?"上班":"休息",notes.value(it.key())});
        }
    };
    return page;
}

QWidget *PflWindow::buildChartsWorkspace(){
    chartTabs=new QTabWidget;
    chartTabs->setObjectName("chartTabs");
    chartTabs->setDocumentMode(true);
    auto addChartPage=[&](ChartView *chart,const QString &title,const QString &sub){
        auto *controls=new QToolBar(title,this);
        controls->setObjectName(chart->objectName()+"Controls");
        controls->setMovable(false);
        controls->setIconSize(QSize(16,16));
        chartPreferences.append(chartControls(controls,chart));
        if(chart==gantt){
            tradeLegend->setObjectName("tradeLegend");
            tradeLegend->setMinimumWidth(50);
            tradeLegend->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
            controls->addWidget(tradeLegend);
        }else controls->addWidget(new QLabel(chart==single?"□ 活动　虚线为完成后开始　红框为控制活动":
            "○ 事件　箭线为工作　红色为控制链"));
        controls->addAction(exportAction);
        auto *page=addPage(chart,controls);
        page->setObjectName("chartPage_"+sub);
        chartTabs->addTab(page,title);
        subpages.insert("charts/"+sub,chart);
        subpagePages.insert("charts/"+sub,page);
        widgetRoutes.insert(chart,{"charts",sub});
        return page;
    };
    chartsGanttPage=addChartPage(gantt,"横道图","gantt");
    chartsDualPage=addChartPage(network,"双代号时标网络图","dual");
    chartsSinglePage=addChartPage(single,"单代号时标网络图","single");
    connect(chartTabs,&QTabWidget::currentChanged,this,[this](int index){
        if(routing || applyingEditingDepth)return;
        static const QStringList names{"gantt","dual","single"};
        if(index>=0 && index<names.size() && activePage=="charts")navigate("charts",names[index]);
    });
    return chartTabs;
}

QWidget *PflWindow::buildResourcesWorkspace(){
    resourcePages=new QWidget;
    resourcePages->setObjectName("resourcesWorkspace");
    auto *root=new QVBoxLayout(resourcePages);
    root->setContentsMargins(0,0,0,0);root->setSpacing(0);
    resourceTabs=new QTabBar;
    resourceTabs->setObjectName("resourceTabs");
    resourceTabs->addTab("班组");
    resourceTabs->addTab("设备");
    resourceTabs->addTab("资源日历");
    resourceTabs->addTab("班组工作区间");
    resourceTabs->addTab("材料");
    root->addWidget(resourceTabs);
    resourceStack=new QStackedWidget;
    root->addWidget(resourceStack,1);
    resourceListPage=new QWidget;
    auto *listLayout=new QVBoxLayout(resourceListPage);
    listLayout->setContentsMargins(0,0,0,0);listLayout->setSpacing(0);
    if(auto *rb=findChild<QToolBar *>("resourceBar"))listLayout->addWidget(rb);
    listLayout->addWidget(resourcesView,1);
    resourceCalendarPage=new QWidget;
    resourceCalendarPage->setObjectName("resourceCalendarPage");
    auto *calLayout=new QVBoxLayout(resourceCalendarPage);
    calLayout->addWidget(new QLabel("资源日历总览：显示资源每日出勤、容量与备注；请选择下方资源后编辑其日历。"));
    resourceCalendarSummary=new QTreeWidget;
    resourceCalendarSummary->setObjectName("resourceCalendarSummary");
    resourceCalendarSummary->setRootIsDecorated(false);
    resourceCalendarSummary->setAlternatingRowColors(true);
    resourceCalendarSummary->setHeaderLabels({"资源","资源名称","日期/范围","出勤/可用","容量","备注"});
    calLayout->addWidget(resourceCalendarSummary,1);
    auto *openCalendar=new QPushButton("编辑所选资源的日历…");
    openCalendar->setObjectName("openResourceCalendar");
    calLayout->addWidget(openCalendar);
    connect(openCalendar,&QPushButton::clicked,this,[this]{
        const auto selected=resourceCalendarSummary->selectedItems();
        if(selected.isEmpty()){
            statusBar()->showMessage("请先在日历总览选择资源",5000);
            return;
        }
        const auto id=selected.first()->data(0,Qt::UserRole).toString();
        if(id.isEmpty() || !resolveDraft(true))return;
        auto rev=doc.revision();
        calendarEditor(this,doc,id);
        if(doc.revision()!=rev)refresh();
    });
    resourceIntervalsPage=new QWidget;
    resourceIntervalsPage->setObjectName("resourceIntervalsPage");
    auto *split=new QSplitter;
    auto *left=new QWidget;
    auto *panel=new QVBoxLayout(left);
    panel->addWidget(crewMonth);
    panel->addWidget(filterCrew);
    panel->addStretch();
    split->addWidget(left);
    split->addWidget(crewCalendar);
    split->setStretchFactor(1,1);
    auto *intervalLayout=new QVBoxLayout(resourceIntervalsPage);
    intervalLayout->setContentsMargins(0,0,0,0);
    intervalLayout->addWidget(split);
    resourceStack->addWidget(resourceListPage);
    resourceStack->addWidget(resourceCalendarPage);
    resourceStack->addWidget(resourceIntervalsPage);
    auto *materials=new SectionView(resourcePages,doc,"MATERIALS",
        {"编号","材料","单位","期初库存","期初时刻"},
        [](const text::Record &r,const text::ProjectDocument &){
            return QStringList{r.at.entity,value(r,"name"),value(r,"unit"),value(r,"opening"),fmtDate(value(r,"opening_at"))};
        },[this]{refresh();},[this](const text::Record &r){
            source->sync();
            if(source->locateRecord(r))navigate("source","editor");
            else statusBar()->showMessage("无法唯一定位源码",5000);
        },{},[this]{return editingDepthAppliedFeatures();});
    materials->extraButton("材料需求…",[this](const SectionView *){
        if(auto *action=recordActions.value("MATERIAL_DEMANDS"))action->trigger();
    });
    resourceMaterialsView=materials->tree();
    resourceMaterialsView->setObjectName("resourceMaterialsView");
    resourceStack->addWidget(materials);
    subpages.insert("resources/materials",resourceMaterialsView);
    subpagePages.insert("resources/materials",materials);
    connect(filterCrew,&QCheckBox::toggled,this,[this]{filterIntervals();});
    connect(crewMonth,&QCalendarWidget::selectionChanged,this,[this]{filterIntervals();});
    connect(resourceTabs,&QTabBar::currentChanged,this,[this](int index){
        if(routing || applyingEditingDepth)return;
        if(activePage!="resources")return;
        const QString want=index==0?"crew":index==1?"equipment":index==2?"calendar":index==4?"materials":"intervals";
        navigate("resources",want);
    });
    addRoute("resources","crew",resourcesView);
    subpages.insert("resources/crew",resourcesView);
    subpages.insert("resources/equipment",resourcesView);
    subpages.insert("resources/calendar",resourceCalendarPage);
    subpages.insert("resources/intervals",resourceIntervalsPage);
    subpagePages.insert("resources/crew",resourceListPage);
    subpagePages.insert("resources/equipment",resourceListPage);
    subpagePages.insert("resources/calendar",resourceCalendarPage);
    subpagePages.insert("resources/intervals",resourceIntervalsPage);
    return resourcePages;
}

void PflWindow::locateSourceRecord(const text::Record &record){
    source->sync();
    if(!source->locateRecord(record)){statusBar()->showMessage("无法唯一定位源码",5000);return;}
    navigate("source","editor");
}

QWidget *PflWindow::buildCatalogWorkspace(){
    auto *page=new QWidget;
    page->setObjectName("catalogWorkspace");
    auto *layout=new QVBoxLayout(page);
    layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);
    catalogTabs=new QTabWidget;
    catalogTabs->setObjectName("catalogTabs");
    catalogTabs->setDocumentMode(true);
    auto locateSource=[this](const text::Record &r){locateSourceRecord(r);};
    auto changed=[this]{refresh();};
    auto makeSection=[&](const QString &title,const QString &section,const QStringList &headers,
                         std::function<QStringList(const text::Record &,const text::ProjectDocument &)> cells){
        auto *view=new SectionView(page,doc,section,headers,std::move(cells),changed,locateSource,{},
            [this]{return editingDepthAppliedFeatures();});
        catalogTabs->addTab(view,title);
        return view;
    };
    auto *processes=makeSection("工序标准","PROCESSES",{"编号","工序","工种","单位/班组小时","单位","效率","备注"},
        [](const text::Record &r,const text::ProjectDocument &){
            return QStringList{r.at.entity,value(r,"name"),value(r,"trade"),value(r,"productivity"),value(r,"unit"),value(r,"efficiency"),value(r,"notes")};
        });
    catalogProcessView=processes->tree();
    catalogProcessView->setObjectName("catalogProcessView");
    processes->extraButton("打开公共库…",[this](const SectionView *){libraryDialog(this,doc,false);});
    processes->extraButton("新建公共库…",[this](const SectionView *){libraryDialog(this,doc,true);});
    auto *steps=makeSection("作业步骤模板","WORK_STEPS",{"编号","步骤","工序","角色","类型","工种","分钟","顺序"},
        [](const text::Record &r,const text::ProjectDocument &){
            return QStringList{r.at.entity,value(r,"name"),value(r,"process"),displayValue(value(r,"role")),displayValue(value(r,"type")),
                value(r,"trade"),value(r,"duration_minutes"),value(r,"sort_order")};
        });
    catalogStepView=steps->tree();
    catalogStepView->setObjectName("catalogStepView");
    auto *stepLinks=makeSection("步骤关系","STEP_LINKS",{"编号","前置步骤","后继步骤","间隔天数","日历","类别"},
        [](const text::Record &r,const text::ProjectDocument &){
            return QStringList{r.at.entity,value(r,"from"),value(r,"to"),value(r,"lag_days"),displayValue(value(r,"calendar")),displayValue(value(r,"category"))};
        });
    catalogStepLinkView=stepLinks->tree();
    catalogStepLinkView->setObjectName("catalogStepLinkView");
    auto *links=makeSection("工序衔接","PROCESS_LINKS",{"编号","前置工序","后继工序","间隔天数","日历","类别"},
        [](const text::Record &r,const text::ProjectDocument &){
            return QStringList{r.at.entity,value(r,"from"),value(r,"to"),value(r,"lag_days"),displayValue(value(r,"calendar")),displayValue(value(r,"category"))};
        });
    catalogLinkView=links->tree();
    catalogLinkView->setObjectName("catalogLinkView");
    auto *instancesPage=new QWidget;
    auto *instanceLayout=new QVBoxLayout(instancesPage);
    instanceLayout->setContentsMargins(0,0,0,0);
    auto *instanceBar=new QHBoxLayout;
    instanceLayout->addLayout(instanceBar);
    auto *locateInstance=new QPushButton("定位任务");
    locateInstance->setObjectName("locateInstanceTask");
    instanceBar->addWidget(locateInstance);
    auto *openFull=new QPushButton("打开完整工序工作区…");
    openFull->setObjectName("openFullCatalog");
    instanceBar->addWidget(openFull);
    auto *generate=new QPushButton("从工序或路线生成任务…");
    generate->setObjectName("catalogGenerateTask");
    instanceBar->addWidget(generate);
    instanceBar->addStretch();
    catalogInstanceView=new QTreeWidget;
    catalogInstanceView->setObjectName("catalogInstanceView");
    catalogInstanceView->setRootIsDecorated(false);
    catalogInstanceView->setAlternatingRowColors(true);
    catalogInstanceView->setHeaderLabels({"编号","名称","类型","工序","步骤","实例"});
    instanceLayout->addWidget(catalogInstanceView,1);
    catalogTabs->addTab(instancesPage,"现场实例");
    connect(locateInstance,&QPushButton::clicked,this,[this]{
        auto *item=catalogInstanceView->currentItem();
        if(!item)return;
        NavigationTarget t;t.id=item->text(0);
        t.kind=item->text(2)==QStringLiteral("事件")?"event":"task";
        navigateTo(t);
    });
    connect(catalogInstanceView,&QTreeWidget::itemDoubleClicked,locateInstance,&QPushButton::click);
    connect(openFull,&QPushButton::clicked,this,[this]{
        auto showSource=[this](text::Record r){source->sync();if(source->locateRecord(r))navigate("source","editor");};
        BusinessContext context;context.features=editingDepth.features();
        catalogWorkspace(this,doc,false,[this](int id,bool route){instantiateTemplate(id,route);},showSource,{},context);
    });
    connect(generate,&QPushButton::clicked,this,[this]{
        if(auto *a=findChild<QAction *>("generateFromTemplate"))a->trigger();
    });
    auto *libraryPage=new QWidget;
    auto *libLayout=new QVBoxLayout(libraryPage);
    libLayout->addWidget(new QLabel("公共工序库是独立的 PFL 文件，可在当前工程与公共库之间复制工序及其依赖步骤/衔接规则。"));
    auto *openLib=new QPushButton("打开公共库…");openLib->setObjectName("openPublicLibrary");
    auto *newLib=new QPushButton("新建公共库…");newLib->setObjectName("newPublicLibrary");
    libLayout->addWidget(openLib);libLayout->addWidget(newLib);libLayout->addStretch();
    connect(openLib,&QPushButton::clicked,this,[this]{libraryDialog(this,doc,false);});
    connect(newLib,&QPushButton::clicked,this,[this]{libraryDialog(this,doc,true);});
    catalogTabs->addTab(libraryPage,"公共库");
    layout->addWidget(catalogTabs,1);
    const auto &subNames=catalogSubpages;
    for(int i=0;i<subNames.size();++i){
        QWidget *content=catalogTabs->widget(i);
        subpages.insert("catalog/"+subNames[i],content);
        subpagePages.insert("catalog/"+subNames[i],content);
        widgetRoutes.insert(content,{"catalog",subNames[i]});
    }
    connect(catalogTabs,&QTabWidget::currentChanged,this,[this](int index){
        if(routing || applyingEditingDepth)return;
        const auto &subNames=catalogSubpages;
        if(activePage=="catalog" && index>=0 && index<subNames.size())navigate("catalog",subNames[index]);
    });
    return page;
}

QWidget *PflWindow::buildSpaceWorkspace(){
    auto *page=new QWidget;
    page->setObjectName("spaceWorkspace");
    auto *layout=new QVBoxLayout(page);
    layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);
    auto *top=new QHBoxLayout;
    auto *openFull=new QPushButton("打开完整空间工作区（含路线预览/草稿）…");
    openFull->setObjectName("openFullSpace");
    top->addWidget(openFull);top->addStretch();
    layout->addLayout(top);
    spaceTabs=new QTabWidget;
    spaceTabs->setObjectName("spaceTabs");
    spaceTabs->setDocumentMode(true);
    layout->addWidget(spaceTabs,1);
    auto locateSource=[this](const text::Record &r){locateSourceRecord(r);};
    auto changed=[this]{refresh();};
    auto spatialIds=[this]{
        QSet<QString> ids;
        auto input=doc.snapshot();
        if(!input)return ids;
        if(input->model.availableResources){
            for(const auto &r:*input->model.availableResources)
                if(r.servesAsWorkface() || r.type==ResourceType::Access)ids.insert(text::resourceId(r));
        }else for(const auto &a:input->model.tasks)for(const auto &r:a.resources)
            if(r.servesAsWorkface() || r.type==ResourceType::Access)ids.insert(text::resourceId(r));
        return ids;
    };
    auto makeSection=[&](const QString &title,const QString &section,const QStringList &headers,
                         std::function<QStringList(const text::Record &,const text::ProjectDocument &)> cells,
                         std::function<bool(const text::Record &,const QSet<QString> &)> filter={}){
        std::function<std::function<bool(const text::Record &)>()> filterFactory;
        if(filter)filterFactory=[spatialIds,filter=std::move(filter)]{
            const auto ids=spatialIds();
            return std::function<bool(const text::Record &)>(
                [filter,ids](const text::Record &r){return filter(r,ids);});
        };
        auto *view=new SectionView(page,doc,section,headers,std::move(cells),changed,locateSource,std::move(filterFactory),
            [this]{return editingDepthAppliedFeatures();});
        spaceTabs->addTab(view,title);
        return view;
    };
    auto *resources=makeSection("作业面与通道","RESOURCES",{"编号","名称","类别","容量","班组技能","启用","是否作业面","备注"},
        [](const text::Record &r,const text::ProjectDocument &){
            return QStringList{r.at.entity,value(r,"name"),displayValue(value(r,"type")),value(r,"capacity"),value(r,"skills"),
                displayValue(r.fields.contains("enabled")?value(r,"enabled"):QStringLiteral("true")),
                displayValue(value(r,"type")=="workface"?"true":(r.fields.contains("is_workface")?value(r,"is_workface"):QStringLiteral("false"))),value(r,"notes")};
        },[](const text::Record &r,const QSet<QString> &ids){
            const auto type=value(r,"type").isEmpty()?QStringLiteral("resource"):value(r,"type");
            return type=="workface" || type=="access" || (value(r,"is_workface")=="true" && (type.isEmpty() || type=="resource")) || ids.contains(recordKey(r));
        });
    spaceResourceView=resources->tree();
    spaceResourceView->setObjectName("spaceResourceView");
    resources->extraButton("资源日历…",[this](const SectionView *v){
        auto *r=v->currentRecord();if(!r)return;
        auto rev=doc.revision();calendarEditor(this,doc,recordKey(*r));
        if(doc.revision()!=rev)refresh();
    });
    resources->extraButton("空间状态…",[this](const SectionView *v){
        auto *r=v->currentRecord();if(!r)return;
        auto rev=doc.revision();
        BusinessContext context;context.features=editingDepth.features();
        manage(this,doc,"SPACE_STATE",{},0,{},recordKey(*r),context);
        if(doc.revision()!=rev)refresh();
    });
    resources->extraButton("关联任务…",[this](const SectionView *v){
        auto *r=v->currentRecord();if(!r)return;
        resourceRelatedDialog(recordKey(*r));
    });
    auto *nodes=makeSection("路径节点","PATH_NODES",{"编号","节点","类型","备注"},
        [](const text::Record &r,const text::ProjectDocument &){return QStringList{r.at.entity,value(r,"name"),displayValue(value(r,"type")),value(r,"notes")};});
    spaceNodeView=nodes->tree();
    spaceNodeView->setObjectName("spaceNodeView");
    auto *segments=makeSection("通行路段","PATH_SEGMENTS",{"编号","路段","起点","终点","方向","通道","分钟","备注"},
        [](const text::Record &r,const text::ProjectDocument &){return QStringList{r.at.entity,value(r,"name"),value(r,"from"),value(r,"to"),displayValue(value(r,"direction")),value(r,"resource"),value(r,"travel_minutes"),value(r,"notes")};});
    spaceSegmentView=segments->tree();
    spaceSegmentView->setObjectName("spaceSegmentView");
    auto *routes=makeSection("运输路线","ROUTES",{"编号","路线","默认工种","备用路线","备注"},
        [](const text::Record &r,const text::ProjectDocument &){return QStringList{r.at.entity,value(r,"name"),value(r,"trade"),value(r,"alternative"),value(r,"notes")};});
    spaceRouteView=routes->tree();
    spaceRouteView->setObjectName("spaceRouteView");
    auto *states=makeSection("空间状态","SPACE_STATE",{"空间","状态属性/状态","确认时刻"},
        [](const text::Record &r,const text::ProjectDocument &){return QStringList{recordKey(r),displayState(r),value(r,"at")};});
    spaceStateView=states->tree();
    spaceStateView->setObjectName("spaceStateView");
    auto *conditions=makeSection("空间前提","SPACE_CONDITIONS",{"关联任务","空间","前提","状态","备注"},
        [](const text::Record &r,const text::ProjectDocument &){return QStringList{value(r,"@id"),value(r,"@resource"),displayValue([&]{for(auto k:QStringList{"handed_over","accessible","restricted","protected","closed","accepted"})if(r.fields.contains(k))return k;return QString();}()),displayState(r),value(r,"notes")};});
    spaceConditionView=conditions->tree();
    spaceConditionView->setObjectName("spaceConditionView");
    auto *effects=makeSection("完成效果","SPACE_EFFECTS",{"关联任务","空间","效果","状态","备注"},
        [](const text::Record &r,const text::ProjectDocument &){return QStringList{value(r,"@id"),value(r,"@resource"),displayValue([&]{for(auto k:QStringList{"handed_over","accessible","restricted","protected","closed","accepted"})if(r.fields.contains(k))return k;return QString();}()),displayState(r),value(r,"notes")};});
    spaceEffectView=effects->tree();
    spaceEffectView->setObjectName("spaceEffectView");
    connect(openFull,&QPushButton::clicked,this,[this]{
        auto showSource=[this](text::Record r){source->sync();if(source->locateRecord(r))navigate("source","editor");};
        BusinessContext context;context.features=editingDepth.features();
        catalogWorkspace(this,doc,true,[this](int id,bool route){instantiateTemplate(id,route);},showSource,{},context);
    });
    const auto &subNames=spaceSubpages;
    for(int i=0;i<subNames.size();++i){
        QWidget *content=spaceTabs->widget(i);
        subpages.insert("space/"+subNames[i],content);
        subpagePages.insert("space/"+subNames[i],content);
        widgetRoutes.insert(content,{"space",subNames[i]});
    }
    connect(spaceTabs,&QTabWidget::currentChanged,this,[this](int index){
        if(routing || applyingEditingDepth)return;
        const auto &subNames=spaceSubpages;
        if(activePage=="space" && index>=0 && index<subNames.size())navigate("space",subNames[index]);
    });
    return page;
}

QWidget *PflWindow::buildSiteWorkspace(){
    auto *page=new QWidget;
    page->setObjectName("siteWorkspace");
    auto *layout=new QVBoxLayout(page);
    layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);
    siteTabs=new QTabWidget;
    siteTabs->setObjectName("siteTabs");
    siteTabs->setDocumentMode(true);
    layout->addWidget(siteTabs,1);
    auto actionBar=[this](std::initializer_list<const char *> keys,std::initializer_list<QPushButton *> extra={}){
        auto *bar=new QWidget;
        auto *row=new QHBoxLayout(bar);
        row->setContentsMargins(4,4,4,4);
        auto add=[&](const char *key){
            if(auto *a=recordActions.value(key)){
                auto *b=new QToolButton;
                b->setDefaultAction(a);
                b->setText(a->text());
                row->addWidget(b);
            }
        };
        for(auto key:keys)add(key);
        for(auto *b:extra)row->addWidget(b);
        row->addStretch();
        return bar;
    };
    // 施工实绩
    siteActualsPage=new QWidget;
    auto *actualLayout=new QVBoxLayout(siteActualsPage);
    actualLayout->setContentsMargins(0,0,0,0);
    actualLayout->addWidget(actionBar({"ACTUALS","ACTUAL_WORK","REQUIREMENTS","ACTUAL_OCCUPANCY"}));
    siteActualsView=new QTreeWidget;
    siteActualsView->setObjectName("siteActualsView");
    siteActualsView->setRootIsDecorated(false);siteActualsView->setAlternatingRowColors(true);
    siteActualsView->setHeaderLabels({"任务","状态","实际开始","实际完成","复工","完成量","剩余分钟","实际班组"});
    actualLayout->addWidget(siteActualsView,1);
    connect(siteActualsView,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem *item,int){
        if(!item)return;
        NavigationTarget t;t.kind="task";t.id=item->text(0);
        if(!navigateTo(t))return;
        editTask(item->text(0).mid(1).toInt(),{},"actuals");
    });
    siteTabs->addTab(siteActualsPage,"施工实绩");
    // 材料
    siteMaterialsPage=new QWidget;
    auto *materialLayout=new QVBoxLayout(siteMaterialsPage);
    materialLayout->setContentsMargins(0,0,0,0);
    auto *usageButton=new QPushButton("需求与实耗…");
    usageButton->setObjectName("siteMaterialUsage");
    materialLayout->addWidget(actionBar({"DELIVERIES","ACTUAL_CONSUMPTION"},{usageButton}));
    siteMaterialsView=new QTreeWidget;
    siteMaterialsView->setObjectName("siteMaterialsView");
    siteMaterialsView->setRootIsDecorated(false);siteMaterialsView->setAlternatingRowColors(true);
    siteMaterialsView->setHeaderLabels({"编号","材料","单位","期初库存","期初时刻"});
    materialLayout->addWidget(siteMaterialsView,1);
    connect(siteMaterialsView,&QTreeWidget::itemDoubleClicked,usageButton,&QPushButton::click);
    connect(usageButton,&QPushButton::clicked,this,[this]{
        auto *item=siteMaterialsView->currentItem();
        if(!item){QMessageBox::information(this,"需求与实耗","请先在材料列表选择一个材料。");return;}
        for(const auto &r:doc.records())if(r.at.section=="MATERIALS" && r.at.entity==item->text(0)){
            auto target=materialUsageDialog(this,doc,r);
            if(!target.isEmpty()){
                NavigationTarget t;t.kind="task";t.id=target;t.subpage=ActualsPage;
                navigateTo(t);
            }
            return;
        }
    });
    siteTabs->addTab(siteMaterialsPage,"材料");
    // 空间状态
    siteSpatialPage=new QWidget;
    auto *spatialLayout=new QVBoxLayout(siteSpatialPage);
    spatialLayout->setContentsMargins(0,0,0,0);
    auto *openSpace=new QPushButton("打开空间与路径工作区");
    openSpace->setObjectName("siteOpenSpace");
    spatialLayout->addWidget(actionBar({"SPACE_STATE","SPACE_CONDITIONS","SPACE_EFFECTS"},{openSpace}));
    siteSpatialView=new QTreeWidget;
    siteSpatialView->setObjectName("siteSpatialView");
    siteSpatialView->setRootIsDecorated(false);siteSpatialView->setAlternatingRowColors(true);
    siteSpatialView->setHeaderLabels({"空间","状态属性/状态","确认时刻"});
    spatialLayout->addWidget(siteSpatialView,1);
    connect(openSpace,&QPushButton::clicked,this,[this]{navigate("space","states");});
    connect(siteSpatialView,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem *item,int){
        if(!item)return;
        int line=item->data(0,Qt::UserRole+1).toInt();
        for(const auto &r:doc.records())if(r.at.section=="SPACE_STATE" && r.at.line==line){
            BusinessContext context;context.features=editingDepth.features();
            editBusiness(this,doc,"SPACE_STATE",r,nullptr,{},false,false,false,context);refresh();return;
        }
    });
    siteTabs->addTab(siteSpatialPage,"空间状态");
    // 时间线与冲突
    siteTimelinePage=new QWidget;
    siteTimelinePage->setObjectName("siteTimelinePage");
    auto *timeLayout=new QVBoxLayout(siteTimelinePage);
    timeLayout->setContentsMargins(0,0,0,0);
    timeLayout->addWidget(timelineFilter);
    timeLayout->addWidget(timeline,1);
    siteTabs->addTab(siteTimelinePage,"现场时间线与冲突");
    const auto &subNames=siteSubpages;
    for(int i=0;i<subNames.size();++i){
        QWidget *content=siteTabs->widget(i);
        subpages.insert("site/"+subNames[i],content);
        subpagePages.insert("site/"+subNames[i],content);
        widgetRoutes.insert(content,{"site",subNames[i]});
    }
    subpages.insert("site/timelineTree",timeline);
    subpagePages.insert("site/timelineTree",siteTimelinePage);
    widgetRoutes.insert(timeline,{"site","timeline"});
    connect(siteTabs,&QTabWidget::currentChanged,this,[this](int index){
        if(routing || applyingEditingDepth)return;
        const auto &subNames=siteSubpages;
        if(activePage=="site" && index>=0 && index<subNames.size())navigate("site",subNames[index]);
    });
    return page;
}

QWidget *PflWindow::buildAnalysisWorkspace(){
    auto *page=new QWidget;
    page->setObjectName("analysisWorkspace");
    auto *layout=new QVBoxLayout(page);
    layout->setContentsMargins(0,0,0,0);layout->setSpacing(0);
    analysisTabs=new QTabWidget;
    analysisTabs->setObjectName("analysisTabs");
    analysisTabs->setDocumentMode(true);
    layout->addWidget(analysisTabs,1);
    analysisReportPage=new QWidget;
    auto *reportLayout=new QVBoxLayout(analysisReportPage);
    reportLayout->setContentsMargins(0,0,0,0);
    reportLayout->addLayout(reviewControls(analysis));
    reportLayout->addWidget(analysis,1);
    auto activateAnalysis=[this](QTreeWidgetItem *item,int column){
        if(!item)return;
        auto resource=item->data(3,Qt::UserRole).toString();
        if(column==3 && !resource.isEmpty()){
            NavigationTarget t;
            t.kind=resource.startsWith("M")?"material":resource.startsWith("EV")?"event":"resource";
            t.id=resource;
            if(navigateTo(t))return;
        }
        auto key=item->data(0,Qt::UserRole).toString();
        if(key.startsWith("T") || key.startsWith("EV")){
            NavigationTarget t;t.kind=key.startsWith("EV")?"event":"task";t.id=key;
            navigateTo(t);
        }
    };
    connect(analysis,&QTreeWidget::itemActivated,this,activateAnalysis);
    connect(analysis,&QTreeWidget::itemDoubleClicked,this,activateAnalysis);
    analysisTabs->addTab(analysisReportPage,"排程分析");
    analysisChainPage=new QWidget;
    auto *chainLayout=new QVBoxLayout(analysisChainPage);
    chainLayout->setContentsMargins(0,0,0,0);
    auto *chainHint=new QLabel("控制链来自最近一次有效排程报告；历史/归档需在独立只读视图查看，不混入当前结果。");
    chainHint->setWordWrap(true);
    chainLayout->addWidget(chainHint);
    controlChainTree=new QTreeWidget;
    controlChainTree->setObjectName("controlChain");
    controlChainTree->setRootIsDecorated(false);controlChainTree->setAlternatingRowColors(true);
    controlChainTree->setHeaderLabels({"任务","类型","控制约束/驱动","预测开始","预测完成"});
    auto openChainTask=[this](QTreeWidgetItem *item,int){
        if(!item)return;
        auto key=item->data(0,Qt::UserRole).toString();
        if(key.startsWith("T") || key.startsWith("EV")){
            NavigationTarget t;t.kind=key.startsWith("EV")?"event":"task";t.id=key;
            navigateTo(t);
        }
    };
    connect(controlChainTree,&QTreeWidget::itemDoubleClicked,this,openChainTask);
    connect(controlChainTree,&QTreeWidget::itemActivated,this,openChainTask);
    chainLayout->addWidget(controlChainTree,1);
    analysisTabs->addTab(analysisChainPage,"控制链");
    analysisBottleneckPage=new QWidget;
    auto *bottleneckLayout=new QVBoxLayout(analysisBottleneckPage);
    bottleneckLayout->setContentsMargins(0,0,0,0);
    bottleneckTree=new QTreeWidget;
    bottleneckTree->setObjectName("resourceBottlenecks");
    bottleneckTree->setRootIsDecorated(false);bottleneckTree->setAlternatingRowColors(true);
    bottleneckTree->setHeaderLabels({"类型","任务/事件","资源","空间","材料","需求 / 可用","窗口","说明"});
    bottleneckLayout->addWidget(bottleneckTree,1);
    connect(bottleneckTree,&QTreeWidget::itemDoubleClicked,this,[this](QTreeWidgetItem *item,int column){
        if(!item)return;
        NavigationTarget t;
        t.kind=item->data(column,TargetKind).toString();
        t.id=item->data(column,TargetId).toString();
        if(!t.id.isEmpty())navigateTo(t);
    });
    analysisTabs->addTab(analysisBottleneckPage,"资源瓶颈");
    analysisComparePage=new QWidget;
    auto *compareLayout=new QVBoxLayout(analysisComparePage);
    compareLayout->addWidget(new QLabel("方案比较读取当前工程与另一份 PFL 方案，比较结果不写回工程。"));
    auto *compareButton=new QPushButton("打开方案比较…");
    compareButton->setObjectName("analysisCompareButton");
    compareLayout->addWidget(compareButton);
    compareLayout->addStretch();
    connect(compareButton,&QPushButton::clicked,this,[this]{
        if(!resolveDraft())return;
        compareProject(this,doc,{},solver.options());
    });
    analysisTabs->addTab(analysisComparePage,"方案比较");
    analysisHistoryPage=new QWidget;
    auto *historyLayout=new QVBoxLayout(analysisHistoryPage);
    auto *historyNotice=new QLabel("只读历史与归档：独立于当前排程结果，只读打开不会修改当前工程；只有“设为计划基线”才显式写入 PFL。");
    historyNotice->setWordWrap(true);
    historyLayout->addWidget(historyNotice);
    for(const QString &key:QStringList{"historyBrowser","archiveSnapshot","viewArchive"}){
        if(auto *action=findChild<QAction *>(key)){
            auto *b=new QToolButton;
            b->setDefaultAction(action);
            b->setText(action->text());
            historyLayout->addWidget(b);
        }
    }
    historyLayout->addStretch();
    analysisTabs->addTab(analysisHistoryPage,"结果历史");
    connect(analysisTabs,&QTabWidget::currentChanged,this,[this](int index){
        if(routing || applyingEditingDepth)return;
        const auto &subNames=analysisSubpages;
        if(activePage=="analysis" && index>=0 && index<subNames.size())navigate("analysis",subNames[index]);
    });
    const auto &subNames=analysisSubpages;
    for(int i=0;i<subNames.size();++i){
        QWidget *content=analysisTabs->widget(i);
        subpages.insert("analysis/"+subNames[i],content);
        subpagePages.insert("analysis/"+subNames[i],content);
        widgetRoutes.insert(content,{"analysis",subNames[i]});
    }
    return page;
}

QWidget *PflWindow::buildSourceWorkspace(){
    // SourceEditor already contains editing, validation, references and diff tools.
    return source;
}

// ---- routing ---------------------------------------------------------------

void PflWindow::setActiveState(const QString &page,const QString &subpage){
    activePage=page;
    activeSubpage=subpage.isEmpty()?QStringLiteral("tree"):subpage;
    activeContent=nullptr;
    if(page=="tasks")activeContent=rows;
    else if(page=="calendar")activeContent=outerPages.value(page);
    else if(page=="charts"){
        activeContent=subpages.value("charts/"+activeSubpage);
        if(!activeContent)activeContent=gantt;
    }else if(page=="resources"){
        if(activeSubpage=="crew" || activeSubpage=="equipment")activeContent=resourcesView;
        else if(activeSubpage=="calendar")activeContent=resourceCalendarPage;
        else if(activeSubpage=="materials")activeContent=resourceMaterialsView;
        else activeContent=resourceIntervalsPage;
    }else if(page=="catalog")activeContent=subpages.value("catalog/"+activeSubpage,catalogTabs?catalogTabs->currentWidget():nullptr);
    else if(page=="space")activeContent=subpages.value("space/"+activeSubpage,spaceTabs?spaceTabs->currentWidget():nullptr);
    else if(page=="site"){
        if(activeSubpage=="timeline")activeContent=timeline;
        else activeContent=subpages.value("site/"+activeSubpage,siteTabs?siteTabs->currentWidget():nullptr);
    }else if(page=="analysis")activeContent=subpages.value("analysis/"+activeSubpage,analysisTabs?analysisTabs->currentWidget():nullptr);
    else if(page=="source")activeContent=source;
    if(auto *chart=qobject_cast<ChartView *>(activeContent))chartPages.ensure(chart);
    pageSubpageMemory[page]=activeSubpage;
    auto &history=pageSubpageHistory[page];
    history.removeAll(activeSubpage);
    history.prepend(activeSubpage);
    while(history.size()>4)history.removeLast();
    updateTemporaryBar();
    if(updateFindShortcut)updateFindShortcut();
    updateActions();
}
QString PflWindow::rememberedSubpage(const QString &page) const{
    if(activePage==page)return activeSubpage;
    return pageSubpageMemory.value(page);
}
void PflWindow::syncOuterTabVisibility(){
    if(!tabs)return;
    const Features features=editingDepth.features();
    QSignalBlocker block(tabs);
    for(auto it=outerPages.cbegin();it!=outerPages.cend();++it){
        const int index=tabs->indexOf(it.value());
        if(index<0)continue;
        bool visible=workspaceVisible(it.key(),features);
        if(it.key()=="source")visible=sourcePinnedByUser || activePage=="source";
        if(temporaryView.active && it.key()==temporaryView.targetPage)visible=true;
        tabs->setTabVisible(index,visible);
    }
}
void PflWindow::navigate(const QString &page,const QString &subpage,bool explicitTarget){
    if(!outerPages.contains(page) || routing)return;
    QScopedValueRollback guard(routing,true);
    const Features features=editingDepth.features();
    QString targetPage=page;
    if(targetPage!="source" && !workspaceVisible(targetPage,features) &&
       !(temporaryView.active && targetPage==temporaryView.targetPage) && !explicitTarget)
        targetPage="tasks";
    if(targetPage=="source" && !workspaceVisible("source",features) && !temporaryView.active && !explicitTarget)
        targetPage="tasks";
    QString want=subpage;
    const bool temporaryTarget=temporaryView.active && targetPage==temporaryView.targetPage;
    auto allowed=visibleSubpages(targetPage,features);
    if(temporaryTarget)allowed=QStringList{temporaryView.targetSubpage};
    if(want.isEmpty()){
        want=resolveSubpage(targetPage,rememberedSubpage(targetPage),features);
        if(temporaryTarget)want=temporaryView.targetSubpage;
    }else if(!allowed.contains(want)){
        // Ordinary navigation never selects a hidden subpage. Explicit routes
        // must first add their temporary feature expansion.
        want=temporaryTarget?temporaryView.targetSubpage:resolveSubpage(targetPage,rememberedSubpage(targetPage),features);
    }
    if(want.isEmpty()){
        targetPage="tasks";
        want="tree";
    }
    if(!outerPages.contains(targetPage))return;
    {
        QSignalBlocker outerBlock(tabs);
        for(auto it=outerPages.cbegin();it!=outerPages.cend();++it){
            const int index=tabs->indexOf(it.value());
            if(index<0)continue;
            bool visible=workspaceVisible(it.key(),features);
            if(it.key()=="source")visible=sourcePinnedByUser || targetPage=="source";
            if(it.key()==targetPage)visible=true;
            if(temporaryView.active && it.key()==temporaryView.targetPage)visible=true;
            tabs->setTabVisible(index,visible);
        }
        tabs->setCurrentWidget(outerPages.value(targetPage));
    }
    if(targetPage=="charts" && chartTabs){
        QSignalBlocker inner(chartTabs);
        if(auto *pg=subpagePages.value("charts/"+want))chartTabs->setCurrentWidget(pg);
    }else if(targetPage=="resources" && resourceTabs){
        QSignalBlocker inner(resourceTabs);
        const int index=want=="crew"?0:want=="equipment"?1:want=="calendar"?2:want=="materials"?4:3;
        resourceTabs->setCurrentIndex(index);
        if(index<=1){
            resourceStack->setCurrentWidget(resourceListPage);
            if(auto *type=findChild<QComboBox *>("resourceCategory")){
                QSignalBlocker block(type);
                type->setCurrentIndex(std::max(0,type->findData(index==0?"crew":"equipment")));
            }
            if(filterResources)filterResources();
        }else if(index==2)resourceStack->setCurrentWidget(resourceCalendarPage);
        else if(index==4)resourceStack->setCurrentWidget(subpagePages.value("resources/materials"));
        else resourceStack->setCurrentWidget(subpagePages.value("resources/"+want));
        if(index>=2){
            if(auto *type=findChild<QComboBox *>("resourceCategory")){
                QSignalBlocker block(type);
                type->setCurrentIndex(0); // no stale hidden crew/equipment filter
            }
        }
    }else if(targetPage=="catalog" && catalogTabs){
        const auto &names=catalogSubpages;
        const int index=std::max(0,int(names.indexOf(want)));
        QSignalBlocker inner(catalogTabs);catalogTabs->setCurrentIndex(index);
    }else if(targetPage=="space" && spaceTabs){
        const auto &names=spaceSubpages;
        const int index=std::max(0,int(names.indexOf(want)));
        QSignalBlocker inner(spaceTabs);spaceTabs->setCurrentIndex(index);
    }else if(targetPage=="site" && siteTabs){
        const auto &names=siteSubpages;
        const int index=std::max(0,int(names.indexOf(want)));
        QSignalBlocker inner(siteTabs);siteTabs->setCurrentIndex(index);
    }else if(targetPage=="analysis" && analysisTabs){
        const auto &names=analysisSubpages;
        const int index=std::max(0,int(names.indexOf(want)));
        QSignalBlocker inner(analysisTabs);analysisTabs->setCurrentIndex(index);
    }
    if(targetPage=="source")source->sync();
    setActiveState(targetPage,want);
}

// ---- workspace refresh -----------------------------------------------------

void PflWindow::refreshWorkspaceViews(){
    auto input=doc.snapshot();
    if(refreshProjectCalendar)refreshProjectCalendar();
    // Resource calendar overview
    if(resourceCalendarSummary){
        const auto selected=resourceCalendarSummary->selectedItems();
        const auto previous=selected.isEmpty()?QString():selected.first()->data(0,Qt::UserRole).toString();
        resourceCalendarSummary->clear();
        if(input){
            auto pool=displayResourcePool(*input);
            for(const auto &r:pool){
                auto addDay=[&](const QStringList &cells){
                    auto *row=new QTreeWidgetItem(resourceCalendarSummary,cells);
                    row->setData(0,Qt::UserRole,text::resourceId(r));
                    if(previous==text::resourceId(r) && !resourceCalendarSummary->currentItem())
                        resourceCalendarSummary->setCurrentItem(row);
                };
                if(r.availabilityExceptions.isEmpty() && r.dailyCapacity.isEmpty()){
                    addDay({text::resourceId(r),r.name,"默认规则","按项目日历",QString::number(r.capacity,'g',16),r.notes});
                    continue;
                }
                for(auto [day,available]:r.availabilityExceptions.asKeyValueRange())
                    addDay({text::resourceId(r),r.name,day.toString(Qt::ISODate),available?"上班":"休息",
                        QString::number(r.dailyCapacity.value(day,r.capacity),'g',16),r.notes});
                for(auto [day,capacity]:r.dailyCapacity.asKeyValueRange())
                    if(!r.availabilityExceptions.contains(day))
                        addDay({text::resourceId(r),r.name,day.toString(Qt::ISODate),"未设置",QString::number(capacity),r.notes});
            }
        }
        for(int c=0;c<5;++c)resourceCalendarSummary->resizeColumnToContents(c);
    }
    if(input){
        // Process instances
        if(catalogInstanceView){
            catalogInstanceView->clear();
            for(const auto &a:input->model.tasks){
                if(!a.templateInstanceId && !a.processTemplateId && !a.workTemplateStepId)continue;
                auto type=a.type==ActivityType::Milestone?QStringLiteral("事件"):QStringLiteral("施工");
                new QTreeWidgetItem(catalogInstanceView,{text::activityId(a),a.name,type,
                    a.processTemplateId?QString::number(*a.processTemplateId):QString(),
                    a.workTemplateStepId?QString::number(*a.workTemplateStepId):QString(),
                    a.templateInstanceId?QString::number(*a.templateInstanceId):QString()});
            }
            for(int c=0;c<6;++c)catalogInstanceView->resizeColumnToContents(c);
        }
        // Site actuals
        if(siteActualsView){
            siteActualsView->clear();
            QMap<int,QString> names;
            for(const auto &a:input->model.tasks)names[a.id]=a.name;
            for(const auto &r:doc.records())if(r.at.section=="ACTUALS"){
                auto id=value(r,"@id");
                auto *item=new QTreeWidgetItem(siteActualsView,{id,displayValue(r.fields.contains("status")?value(r,"status"):QStringLiteral("unknown")),fmtDate(value(r,"start")),
                    fmtDate(value(r,"finish")),fmtDate(value(r,"resume")),value(r,"completed"),value(r,"remaining_minutes"),value(r,"crew")});
                item->setData(0,Qt::UserRole+1,r.at.line);
            }
        }
        if(siteMaterialsView){
            siteMaterialsView->clear();
            for(const auto &r:doc.records())if(r.at.section=="MATERIALS"){
                auto *item=new QTreeWidgetItem(siteMaterialsView,{r.at.entity,value(r,"name"),value(r,"unit"),value(r,"opening"),fmtDate(value(r,"opening_at"))});
                item->setData(0,Qt::UserRole+1,r.at.line);
            }
        }
        if(siteSpatialView){
            siteSpatialView->clear();
            for(const auto &r:doc.records())if(r.at.section=="SPACE_STATE"){
                auto *item=new QTreeWidgetItem(siteSpatialView,{recordKey(r),displayState(r),value(r,"at")});
                item->setData(0,Qt::UserRole+1,r.at.line);
            }
        }
    }
    // Section views refresh themselves when notified; for external changes refresh all.
    QSet<SectionView *> views;
    for(auto *tree:QList<QTreeWidget *>{catalogProcessView,catalogStepView,catalogStepLinkView,catalogLinkView,
            spaceResourceView,spaceNodeView,spaceSegmentView,spaceRouteView,spaceStateView,spaceConditionView,spaceEffectView,
            resourceMaterialsView,siteActualsView,siteMaterialsView,siteSpatialView}){
        if(!tree)continue;
        if(auto *view=dynamic_cast<SectionView *>(tree->parentWidget()))views.insert(view);
    }
    for(auto *view:views)if(view->shownRevision()!=doc.revision())view->refresh();
}

// ---- advanced records ------------------------------------------------------

void PflWindow::openAdvancedRecords(){
    if(!recordsWindow){
        recordsWindow=new QDialog(this);
        recordsWindow->setObjectName("advancedRecordsDialog");
        recordsWindow->setWindowTitle("高级工程记录（全部 PFL 记录）");
        auto *layout=new QVBoxLayout(recordsWindow);
        layout->addWidget(new QLabel("高级记录入口：可浏览、添加、编辑、删除任意 PFL 记录，并定位源码。拓扑校验仍由文档事务完成。"));
        auto *bar=new QHBoxLayout;
        auto addButton=[&](QString title,auto fn){
            auto *b=new QPushButton(title,recordsWindow);
            bar->addWidget(b);
            connect(b,&QPushButton::clicked,this,fn);
            return b;
        };
        addButton("新增记录",[this]{editRecord(-1);});
        addButton("编辑所选",[this]{
            auto *item=records->currentItem();
            if(item)editRecord(records->indexOfTopLevelItem(item));
        });
        auto *removeButton=addButton("删除记录",[this]{
            if(!resolveDraft(true))return;
            auto before=context();
            auto index=records->indexOfTopLevelItem(records->currentItem());
            if(index>=0 && QMessageBox::question(this,"删除记录","确认删除当前记录？")==QMessageBox::Yes &&
               before==context() && ok(doc.removeRecord(index)))refresh();
        });
        Q_UNUSED(removeButton);
        addButton("定位 PFL 源码",[this]{
            auto *item=records->currentItem();
            if(!item)return;
            const int line=item->data(0,RecordLine).toInt();
            for(const auto &r:doc.records())if(r.at.line==line && navigationKey(r)==item->data(0,RecordKey).toStringList()){
                source->sync();
                if(!source->locateRecord(r))break;
                recordsWindow->hide();
                navigate("source","editor");
                return;
            }
            statusBar()->showMessage("记录已变化，无法定位源码",5000);
        })->setObjectName("advancedLocateSource");
        bar->addStretch();
        layout->addLayout(bar);
        records->setParent(recordsWindow);
        records->setHeaderLabels({"区段","记录字段"});
        records->setColumnWidth(0,200);
        records->setRootIsDecorated(false);
        records->setAlternatingRowColors(true);
        layout->addWidget(records,1);
        recordsWindow->resize(900,560);
    }
    recordsWindow->show();
    recordsWindow->raise();
    recordsWindow->activateWindow();
}

// ---- analysis supplemental views ------------------------------------------

void populateAnalysisPanels(QTreeWidget *chain,QTreeWidget *bottleneck,const QJsonObject &report,const ScheduleResult &result){
    if(chain){
        chain->clear();
        auto chainObj=report["control_chain"].toObject();
        auto ids=chainObj["task_ids"].toArray();
        QMap<QString,QJsonObject> tasks;
        for(auto v:report["tasks"].toArray()){auto o=v.toObject();tasks[o["id"].toString()]=o;}
        QSet<QString> chainSet;
        for(auto v:ids)chainSet.insert(v.toString());
        for(auto v:ids){
            auto id=v.toString();auto task=tasks.value(id);
            auto name=task["name"].toString();
            QStringList drivers;
            for(auto c:task["driving_constraints"].toArray()){
                auto o=c.toObject();
                auto obj=o["resource_id"].toString(o["space_id"].toString(o["material_id"].toString()));
                if(!obj.isEmpty())drivers<<o["code"].toString()+" "+obj;
                else if(!o["event_id"].toString().isEmpty())drivers<<o["code"].toString()+" "+o["event_id"].toString();
                else drivers<<o["code"].toString();
            }
            auto forecast=task["forecast"].toObject();
            auto *item=new QTreeWidgetItem(chain,{id+" "+name,task["kind"].toString(),drivers.join("、"),
                forecast["start"].toString(),forecast["finish"].toString()});
            item->setData(0,Qt::UserRole,id);
        }
        for(int c=0;c<5;++c)chain->resizeColumnToContents(c);
    }
    if(bottleneck){
        bottleneck->clear();

        for(auto v:report["tasks"].toArray()){
            auto task=v.toObject();
            auto id=task["id"].toString(),name=task["name"].toString();
            for(auto cv:task["conflicts"].toArray()){
                auto c=cv.toObject();
                auto required=c["required"];auto available=c["available"];
                auto res=c["resource_id"].toString();auto space=c["space_id"].toString();auto mat=c["material_id"].toString();
                auto window=c["window"].toObject();
                auto *row=new QTreeWidgetItem(bottleneck,{"资源/空间/材料",id+" "+name,res,space,mat,
                    (required.isNull()?QString("—"):required.toVariant().toString())+" / "+(available.isNull()?QString("—"):available.toVariant().toString()),
                    window["start"].toString()+" → "+window["finish"].toString(),
                    c["code"].toString()+(c["blocking_tasks"].toArray().isEmpty()?QString():QStringLiteral("，阻塞 ")+QString::number(c["blocking_tasks"].toArray().size()))});
                linkCell(row,TaskColumn,id.startsWith("EV")?"event":"task",id);
                linkCell(row,ResourceColumn,"resource",res);
                linkCell(row,SpaceColumn,"space",space);
                linkCell(row,MaterialColumn,"material",mat);
            }
        }
        for(auto v:report["resource_usage"].toArray()){
            auto u=v.toObject();
            auto util=u["utilization"];
            if(util.isNull())continue;
            auto value=util.toDouble();
            if(value<=1.0)continue;
            auto *row=new QTreeWidgetItem(bottleneck,{"资源瓶颈","资源用量",u["resource_id"].toString(),"","",
                QString::number(value,'g',6)+"（>1）",u["window"].toObject()["start"].toString()+" → "+u["window"].toObject()["finish"].toString(),
                u["binding_count"].toVariant().toString()+" 项绑定约束"});
            linkCell(row,ResourceColumn,"resource",u["resource_id"].toString());
        }
        if(bottleneck->topLevelItemCount()==0)
            new QTreeWidgetItem(bottleneck,{"提示","本次结果未报告资源/材料/空间瓶颈","","","—","—","—",result.isComplete()?"完整方案":"部分方案"});
        for(int c=0;c<bottleneck->columnCount()-1;++c)bottleneck->resizeColumnToContents(c);
    }
}

} // namespace pf::ui
