#include "resource_dialogs.h"
#include "crew_calendar.h"
#include "appearance.h"
#include <QTabBar>
#include <stdexcept>
#include "planforge/resource_allocation.h"
#include "planforge/scheduler.h"
#include <QCalendarWidget>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTextCharFormat>
#include <QVBoxLayout>
#include <algorithm>
#include <tuple>

namespace {
void warning(QWidget *parent,const std::exception &error){QMessageBox::warning(parent,"操作失败",QString::fromUtf8(error.what()));}
QTableWidget *table(const QStringList &headers){auto *t=new QTableWidget;t->setColumnCount(headers.size());t->setHorizontalHeaderLabels(headers);t->setEditTriggers(QAbstractItemView::NoEditTriggers);t->setSelectionBehavior(QAbstractItemView::SelectRows);t->setSelectionMode(QAbstractItemView::SingleSelection);t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);t->horizontalHeader()->setStretchLastSection(true);return t;}
void row(QTableWidget *table,int index,const QStringList &values){for(int col=0;col<values.size();++col)table->setItem(index,col,new QTableWidgetItem(values[col]));}

bool editMaterialDelivery(pf::Database &db, QWidget *parent, pf::MaterialDelivery delivery) {
    QDialog editor(parent);
    editor.setObjectName("materialDeliveryEditor");
    editor.setWindowTitle(delivery.id ? "编辑材料进场" : "新增材料进场");
    editor.setStyleSheet(pythonApplicationStyle());
    editor.resize(460, 320);
    auto *layout = new QVBoxLayout(&editor);
    auto *form = new QFormLayout;
    layout->addLayout(form);

    auto *name = new QLineEdit(delivery.name);
    name->setObjectName("materialName");
    const auto now = QDateTime::currentDateTime();
    auto *arrival = new QDateTimeEdit;
    arrival->setObjectName("materialArrival");
    arrival->setTimeZone(QTimeZone::UTC); // Keep the project's wall-clock time across time zones.
    arrival->setDateTime(delivery.id ? delivery.plannedArrival : pf::civil(now.date(), now.time()));
    arrival->setCalendarPopup(true);
    arrival->setDisplayFormat("yyyy-MM-dd HH:mm");
    auto *quantity = new QDoubleSpinBox;
    quantity->setObjectName("materialQuantity");
    quantity->setDecimals(3);
    quantity->setRange(0.001, 1000000000);
    quantity->setValue(delivery.quantity);
    auto *unit = new QLineEdit(delivery.unit);
    unit->setObjectName("materialUnit");
    unit->setPlaceholderText("例如：吨、立方米、件");
    auto *notes = new QPlainTextEdit(delivery.notes);
    notes->setMaximumHeight(90);
    form->addRow("材料名称", name);
    form->addRow("计划进场时间", arrival);
    form->addRow("进场数量", quantity);
    form->addRow("计量单位", unit);
    form->addRow("备注", notes);

    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setText("保存");
    buttons->button(QDialogButtonBox::Save)->setObjectName("saveMaterialDelivery");
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &editor, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &editor, [&] {
        try {
            db.saveMaterialDelivery({delivery.id,name->text(),arrival->dateTime(),quantity->value(),unit->text(),notes->toPlainText()});
            editor.accept();
        } catch (const std::exception &error) {
            warning(&editor, error);
        }
    });
    return editor.exec() == QDialog::Accepted;
}
}
bool manageCalendar(pf::Database &db,QWidget *parent,std::optional<int> crewId,std::optional<int> segmentId) {
    if(crewId){CrewCalendarDialog dialog(db,*crewId,parent);dialog.exec();return dialog.changed();}
    QDialog dialog(parent);dialog.setObjectName("calendarManager");dialog.setStyleSheet(pythonApplicationStyle());dialog.setWindowTitle(segmentId?"路段通行日历":"工作日历");dialog.resize(920,680);auto *layout=new QVBoxLayout(&dialog);
    auto projectCalendar=db.projectSettings().calendar(db.calendarExceptionMap());auto *description=new QLabel(segmentId?QStringLiteral("当前规则：路段默认每天允许通行。点击日期可设置允许或禁止通行，单日设置优先于默认规则。"):projectCalendar.weekendWorking?QStringLiteral("当前规则：周一至周日均为工作日。点击日期可设置施工或停工，单日设置优先于默认规则。"):QStringLiteral("当前规则：周一至周五工作，周六、周日休息。点击日期可设置施工或停工，单日设置优先于默认规则。"));description->setWordWrap(true);layout->addWidget(description);
    auto *legend=new QHBoxLayout;for(const auto &[text,color]:QVector<QPair<QString,QString>>{{"正常施工 / 通行日","#e8f5e9"},{"默认休息日","#eef1f3"},{"手动允许","#bfe8c6"},{"手动禁止","#ffcaca"}}){auto *label=new QLabel("■ "+text);label->setStyleSheet("background:"+color+"; padding:5px 8px; border-radius:4px;");legend->addWidget(label);}legend->addStretch();layout->addLayout(legend);
    auto *body=new QHBoxLayout;auto *calendar=new QCalendarWidget;calendar->setObjectName("projectCalendar");calendar->setGridVisible(true);calendar->setFirstDayOfWeek(Qt::Monday);calendar->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);body->addWidget(calendar,3);
    auto *editor=new QVBoxLayout;auto *dateLabel=new QLabel;dateLabel->setStyleSheet("font-size:16px;font-weight:600;");editor->addWidget(dateLabel);auto *status=new QLabel;status->setObjectName("calendarDayStatus");status->setWordWrap(true);editor->addWidget(status);editor->addSpacing(8);editor->addWidget(new QLabel("当天说明（可选）"));auto *note=new QLineEdit;note->setObjectName("calendarNote");note->setPlaceholderText("例如：现场停工、国庆节、调休上班");editor->addWidget(note);body->addLayout(editor,2);layout->addLayout(body,3);
    auto *entries=table({"已修改日期","星期",segmentId?"通行状态":"施工状态","说明"});entries->setObjectName("calendarExceptions");layout->addWidget(entries,2);bool changed=false;QSet<QDate> formattedDates;
    auto exceptions=[&]{return segmentId?db.pathSegmentCalendarExceptions(*segmentId):db.calendarExceptions();};
    auto paint=[&]{auto base=db.projectSettings().calendar(db.calendarExceptionMap());QMap<QDate,pf::CalendarException> manual;for(const auto &e:exceptions())manual[e.date]=e;for(auto day:formattedDates)calendar->setDateTextFormat(day,QTextCharFormat());formattedDates.clear();auto start=QDate(calendar->yearShown(),calendar->monthShown(),1);for(int i=0;i<start.daysInMonth();++i){auto date=start.addDays(i);bool explicitDay=manual.contains(date);bool working=explicitDay?manual[date].working:segmentId?true:base.isWorkingDay(date);QTextCharFormat format;format.setBackground(explicitDay?(working?QColor("#bfe8c6"):QColor("#ffcaca")):(working?QColor("#e8f5e9"):QColor("#eef1f3")));format.setForeground(explicitDay?(working?QColor("#145c2e"):QColor("#9c1c1c")):(working?QColor("#263238"):QColor("#89949a")));if(explicitDay)format.setFontWeight(700);calendar->setDateTextFormat(date,format);formattedDates.insert(date);}auto date=calendar->selectedDate();dateLabel->setText(date.toString("yyyy-MM-dd")+"　星期"+QStringLiteral("一二三四五六日").at(date.dayOfWeek()-1));bool explicitDay=manual.contains(date),working=explicitDay?manual[date].working:segmentId?true:base.isWorkingDay(date);status->setText((explicitDay?QStringLiteral("已手动设置："):QStringLiteral("跟随默认规则："))+(working?(segmentId?QStringLiteral("允许通行"):QStringLiteral("施工日")):(segmentId?QStringLiteral("禁止通行"):QStringLiteral("不施工"))));note->setText(manual.value(date).name);
        auto rows=exceptions();entries->setRowCount(rows.size());for(int i=0;i<rows.size();++i){const auto &e=rows[i];row(entries,i,{e.date.toString(Qt::ISODate),QStringLiteral("星期")+QStringLiteral("一二三四五六日").at(e.date.dayOfWeek()-1),e.working?(segmentId?QStringLiteral("允许通行"):QStringLiteral("施工日")):(segmentId?QStringLiteral("禁止通行"):QStringLiteral("不施工")),e.name});}entries->resizeColumnsToContents();entries->horizontalHeader()->setStretchLastSection(true);
    };
    auto add=[&](const QString &name,const QString &text,auto callback,bool primary=false){auto *b=new QPushButton(text);b->setObjectName(name);b->setProperty("primary",primary);editor->addWidget(b);QObject::connect(b,&QPushButton::clicked,&dialog,callback);};
    auto save=[&](bool working){try{auto date=calendar->selectedDate();if(segmentId)db.savePathSegmentCalendarException(*segmentId,date,working,note->text());else db.saveCalendarException(date,working,note->text());changed=true;paint();}catch(const std::exception &e){warning(&dialog,e);}};
    add("设为休息 / 停用日",segmentId?"禁止通行":"设为不施工",[&]{save(false);},true);add("设为施工 / 通行日",segmentId?"允许通行":"设为施工日",[&]{save(true);});add("恢复默认","恢复默认规则",[&]{try{auto date=calendar->selectedDate();if(segmentId)db.deletePathSegmentCalendarException(*segmentId,date);else db.deleteCalendarException(date);changed=true;paint();}catch(const std::exception &e){warning(&dialog,e);}});editor->addStretch();
    auto *footer=new QHBoxLayout;footer->addWidget(new QLabel("下表列出手动修改过的日期；双击可在月历中定位。"));footer->addStretch();auto *close=new QDialogButtonBox(QDialogButtonBox::Close);close->button(QDialogButtonBox::Close)->setText("关闭");footer->addWidget(close);layout->addLayout(footer);QObject::connect(close,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    QObject::connect(calendar,&QCalendarWidget::selectionChanged,&dialog,paint);QObject::connect(calendar,&QCalendarWidget::currentPageChanged,&dialog,[&]{paint();});QObject::connect(entries,&QTableWidget::cellDoubleClicked,&dialog,[&](int index,int){auto date=QDate::fromString(entries->item(index,0)->text(),Qt::ISODate);calendar->setSelectedDate(date);calendar->showSelectedDate();});paint();dialog.exec();return changed;
}

void showCrewWork(pf::Database &db,int crewId,QWidget *parent) {
    auto crews=db.resources(pf::ResourceType::Crew);auto found=std::find_if(crews.begin(),crews.end(),[&](const auto &c){return c.id==crewId;});if(found==crews.end())return;const auto crew=*found;
    auto settings=db.projectSettings();auto calendar=settings.calendar(db.calendarExceptionMap());calendar=calendar.limitedDailyHours(std::min(settings.crewMaxDailyHours,calendar.dailyMinutes()/60.0));pf::ScheduleResult result;for(const auto &t:db.tasks()){if(t.previousDates)result.dates[t.id]=*t.previousDates;if(t.previousCrewId)result.crewAssignments[t.id]=*t.previousCrewId;if(t.previousProductiveIntervals)result.productiveIntervals[t.id]=*t.previousProductiveIntervals;}
    auto intervals=pf::crewPlannedWorkIntervals(db.tasks(),result,crew,calendar,settings.crewMaxConsecutiveDays);
    bool inferred=false;for(const auto &task:db.tasks())if(result.crewAssignments.value(task.id,-1)==crewId && result.dates.contains(task.id) && !result.productiveIntervals.contains(task.id))inferred=true;
    QDialog dialog(parent);dialog.setWindowTitle("预计排班 - "+crew.name);dialog.resize(1180,680);dialog.setStyleSheet(pythonApplicationStyle());auto *rootLayout=new QVBoxLayout(&dialog);
    auto *description=new QLabel("这里显示当前排程真正分配给该班组的工作时间，不是考勤记录。休息日、夜间和午休不会计入工作日历任务；自然连续任务按连续占用时间显示。");description->setWordWrap(true);rootLayout->addWidget(description);
    QMap<QDate,double> hours;double totalHours=0;for(const auto &r:intervals){hours[r.dates.start.date()]+=r.hours;totalHours+=r.hours;}
    auto *summary=new QLabel(intervals.isEmpty()?QStringLiteral("当前排程尚未给该班组安排工作。"):QStringLiteral("共 %1 个预计工作日，%2 小时；从 %3 到 %4").arg(hours.size()).arg(totalHours).arg(intervals.first().dates.start.toString("yyyy-MM-dd HH:mm"),intervals.last().dates.finish.toString("yyyy-MM-dd HH:mm")));summary->setObjectName("crewWorkSummary");summary->setStyleSheet("font-size:15px;font-weight:600;");rootLayout->addWidget(summary);
    auto *layout=new QHBoxLayout;rootLayout->addLayout(layout,1);auto *datePanel=new QVBoxLayout;auto *dates=new QCalendarWidget;dates->setObjectName("crewWorkCalendar");dates->setGridVisible(true);dates->setMinimumWidth(390);dates->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);if(!hours.isEmpty())dates->setSelectedDate(hours.firstKey());datePanel->addWidget(dates);
    auto *legend=new QHBoxLayout;for(const auto &[text,color,foreground]:QVector<std::tuple<QString,QString,QString>>{{"全天排班","#a9dfb5","#175c2c"},{"部分时段","#ffe3a1","#795400"}}){auto *label=new QLabel("■ "+text);label->setStyleSheet("background:"+color+";color:"+foreground+";padding:5px 8px;border-radius:4px;");legend->addWidget(label);}legend->addStretch();datePanel->addLayout(legend);
    auto *daySummary=new QLabel;daySummary->setObjectName("crewWorkDaySummary");daySummary->setWordWrap(true);daySummary->setStyleSheet("font-size:14px;font-weight:600;");datePanel->addWidget(daySummary);auto *all=new QPushButton("查看全部日期");all->setObjectName("showAllCrewWork");datePanel->addWidget(all);
    auto *source=new QLabel(inferred?QStringLiteral("此版本的工作时段按当前日历推算；重新排程后可查看精确记录。"):QStringLiteral("工作时段按所选排程版本的精确记录显示。"));source->setObjectName("workIntervalsSource");source->setWordWrap(true);source->setMaximumWidth(390);datePanel->addWidget(source);datePanel->addStretch();layout->addLayout(datePanel,2);auto *entries=table({"日期","星期","预计时间段","工时","执行任务","作业面/路径"});layout->addWidget(entries,3);
    for(auto it=hours.cbegin();it!=hours.cend();++it){bool full=it.value()>=8-1e-9;QTextCharFormat format;format.setBackground(QColor(full?"#a9dfb5":"#ffe3a1"));format.setForeground(QColor(full?"#175c2c":"#795400"));format.setFontWeight(700);dates->setDateTextFormat(it.key(),format);}
    auto refresh=[&](bool showAll){entries->setRowCount(0);QSet<int> tasks;double dailyHours=0;for(const auto &r:intervals){if(!showAll && r.dates.start.date()!=dates->selectedDate())continue;tasks.insert(r.taskId);dailyHours+=r.hours;int index=entries->rowCount();entries->insertRow(index);row(entries,index,{r.dates.start.toString("yyyy-MM-dd"),"星期"+QStringLiteral("一二三四五六日").mid(r.dates.start.date().dayOfWeek()-1,1),r.dates.start.toString("HH:mm")+"–"+r.dates.finish.toString("HH:mm"),QStringLiteral("%1 小时").arg(r.hours),r.taskName,r.location.isEmpty()?QStringLiteral("—"):r.location});}daySummary->setText(showAll?QStringLiteral("全部排班：%1 个工作日，%2 小时").arg(hours.size()).arg(totalHours):entries->rowCount()?QStringLiteral("%1：%2 小时，%3 项任务").arg(dates->selectedDate().toString(Qt::ISODate)).arg(dailyHours).arg(tasks.size()):QStringLiteral("%1：当天没有预计排班").arg(dates->selectedDate().toString(Qt::ISODate)));};
    QObject::connect(dates,&QCalendarWidget::selectionChanged,&dialog,[&]{refresh(false);});QObject::connect(all,&QPushButton::clicked,&dialog,[&]{refresh(true);});refresh(false);auto *close=new QDialogButtonBox(QDialogButtonBox::Close);close->button(QDialogButtonBox::Close)->setText("关闭");QObject::connect(close,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);rootLayout->addWidget(close);dialog.exec();
}
bool editResource(pf::Database &db,QWidget *parent,std::optional<int> id,pf::ResourceType defaultType) {
    pf::Resource original;original.type=defaultType;
    if(id){bool found=false;for(const auto &r:db.resources())if(r.id==*id){original=r;found=true;break;}if(!found)return false;}
    bool spatial=original.type==pf::ResourceType::Workface || original.type==pf::ResourceType::Access;
    QDialog editor(parent);editor.setObjectName("resourceEditor");editor.setStyleSheet(pythonApplicationStyle());editor.setWindowTitle((id?QStringLiteral("编辑"):QStringLiteral("新增"))+(spatial?QStringLiteral("空间"):QStringLiteral("资源")));editor.resize(520,spatial?340:480);
    auto *form=new QFormLayout;auto *name=new QLineEdit(original.name);name->setObjectName("resourceName");auto *type=new QComboBox;type->setObjectName("resourceType");
    const QMap<pf::ResourceType,QString> labels{{pf::ResourceType::Crew,"班组"},{pf::ResourceType::Equipment,"设备"},{pf::ResourceType::Inspector,"检查人员"},{pf::ResourceType::Workface,"作业面"},{pf::ResourceType::Access,"通行区域"}};
    for(auto it=labels.cbegin();it!=labels.cend();++it){bool include=spatial?(it.key()==pf::ResourceType::Workface || it.key()==pf::ResourceType::Access):original.type==pf::ResourceType::Equipment?it.key()==pf::ResourceType::Equipment:(it.key()==pf::ResourceType::Crew || it.key()==pf::ResourceType::Inspector);if(include)type->addItem(it.value(),pf::token(it.key()));}type->setCurrentIndex(type->findData(pf::token(original.type)));
    auto *capacity=new QDoubleSpinBox;capacity->setObjectName("resourceCapacity");capacity->setRange(.01,1000000);capacity->setValue(original.capacity);auto *enabled=new QCheckBox("启用");enabled->setChecked(original.enabled);
    auto *skills=new QListWidget;skills->setObjectName("resourceSkills");skills->setMaximumHeight(120);for(const auto &trade:db.trades()){auto *item=new QListWidgetItem(trade.name,skills);item->setFlags(item->flags()|Qt::ItemIsUserCheckable);item->setCheckState(original.skills.contains(trade.name)?Qt::Checked:Qt::Unchecked);}
    auto *availability=new QLabel;availability->setWordWrap(true);auto sync=[&]{bool crew=type->currentData()=="crew";skills->setEnabled(crew);availability->setText(crew?QStringLiteral("班组默认跟随项目工作日历；保存后可在资源列表中维护具体上班日期。"):QStringLiteral("当前按该资源或空间在计划期内所有日期均可用。"));};QObject::connect(type,&QComboBox::currentIndexChanged,&editor,sync);sync();
    auto *notes=new QPlainTextEdit(original.notes);notes->setMaximumHeight(90);form->addRow("名称",name);form->addRow("类型",type);form->addRow("并行容量",capacity);form->addRow("状态",enabled);if(!spatial)form->addRow("班组工种能力",skills);else skills->setParent(&editor);skills->setVisible(!spatial);form->addRow(QString(),availability);form->addRow("备注",notes);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);buttons->button(QDialogButtonBox::Save)->setText("保存");buttons->button(QDialogButtonBox::Save)->setObjectName("saveResource");buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    auto *error=new QLabel;
    error->setObjectName("resourceSaveError");
    error->setTextFormat(Qt::PlainText);
    error->setWordWrap(true);
    error->setStyleSheet("color: #a32121;");
    error->hide();
    auto *layout=new QVBoxLayout(&editor);
    layout->addLayout(form);
    layout->addStretch();
    layout->addWidget(error);
    layout->addWidget(buttons);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&editor,&QDialog::reject);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&editor,[&]{
        try {
            auto r=original;
            r.name=name->text();
            r.type=pf::resourceType(type->currentData().toString());
            r.capacity=capacity->value();
            r.enabled=enabled->isChecked();
            r.notes=notes->toPlainText();
            r.skills.clear();
            for(int i=0;i<skills->count();++i)
                if(skills->item(i)->checkState()==Qt::Checked)r.skills.append(skills->item(i)->text());
            if(r.type==pf::ResourceType::Crew && r.skills.isEmpty()){
                skills->setFocus();
                throw std::invalid_argument("班组至少需要勾选一个工种能力。");
            }
            if(id)db.updateResource(*id,r);else db.addResource(r);
            editor.accept();
        } catch(const std::exception &e) {
            error->setText(QString::fromUtf8(e.what()));
            error->show();
        }
    });
    return editor.exec()==QDialog::Accepted;
}

bool manageResources(pf::Database &db,QWidget *parent,bool spatial) {
    QDialog dialog(parent);dialog.setObjectName("resourceManager");dialog.setWindowTitle(spatial?"作业面与空间":"施工资源");dialog.setStyleSheet(pythonApplicationStyle());dialog.resize(850,540);auto *layout=new QVBoxLayout(&dialog);
    QTabBar *categories=nullptr;
    int equipmentTab=-1, materialTab=-1;
    if(!spatial){
        categories=new QTabBar;
        categories->setObjectName("resourceCategories");
        categories->setExpanding(false);
        categories->addTab("人员与班组");
        equipmentTab=categories->addTab("设备");
        materialTab=categories->addTab("材料管理");
        categories->setTabToolTip(materialTab,"旧进场备忘，不计库存。排程材料请在“现场 → 空间、材料与时间线”管理。");
        layout->addWidget(categories);
    }
    auto *actions=new QHBoxLayout;layout->addLayout(actions);auto *entries=table({});entries->setObjectName("resourceTable");layout->addWidget(entries,1);QVector<pf::Resource> resources;bool changed=false;
    QVector<pf::MaterialDelivery> deliveries;
    auto *calendar=new QPushButton("班组上班日历"),*schedule=new QPushButton("查看预计排班");calendar->setObjectName("班组日历");schedule->setObjectName("预计排班");
    auto *addButton=new QPushButton;addButton->setObjectName("新增");addButton->setProperty("primary",true);actions->addWidget(addButton);auto *editButton=new QPushButton("编辑所选");editButton->setObjectName("编辑");actions->addWidget(editButton);auto *deleteButton=new QPushButton("删除所选");deleteButton->setObjectName("删除");actions->addWidget(deleteButton);if(!spatial){actions->addWidget(calendar);actions->addWidget(schedule);}else{calendar->setParent(&dialog);schedule->setParent(&dialog);calendar->hide();schedule->hide();}actions->addStretch();
    const QMap<pf::ResourceType,QString> labels{{pf::ResourceType::Crew,"班组"},{pf::ResourceType::Equipment,"设备"},{pf::ResourceType::Inspector,"检查人员"},{pf::ResourceType::Workface,"作业面"},{pf::ResourceType::Access,"通行区域"}};
    auto materialsSelected=[&]{return categories && categories->currentIndex()==materialTab;};
    auto equipmentSelected=[&]{return categories && categories->currentIndex()==equipmentTab;};
    auto selectedRow=[&]{
        const int selected=entries->currentRow();
        const auto count=materialsSelected()?deliveries.size():resources.size();
        return selected>=0 && selected<count?selected:-1;
    };
    auto selectionChanged=[&]{
        const int selected=selectedRow();
        editButton->setEnabled(selected>=0);
        deleteButton->setEnabled(selected>=0);
        const bool crew=!materialsSelected() && selected>=0 && resources[selected].type==pf::ResourceType::Crew;
        calendar->setEnabled(crew);
        schedule->setEnabled(crew);
    };
    auto reload=[&]{
        const bool materials=materialsSelected(), equipment=equipmentSelected();
        const bool skills=!spatial && !equipment && !materials;
        calendar->setVisible(skills);
        schedule->setVisible(skills);
        if(materials){
            addButton->setText("新增材料进场");
            entries->setColumnCount(5);
            entries->setHorizontalHeaderLabels({"材料名称","计划进场时间","进场数量","单位","备注"});
            deliveries=db.materialDeliveries();
            entries->setRowCount(deliveries.size());
            for(int i=0;i<deliveries.size();++i){
                const auto &delivery=deliveries[i];
                row(entries,i,{delivery.name,delivery.plannedArrival.toString("yyyy-MM-dd HH:mm"),
                               QString::number(delivery.quantity,'g',15),delivery.unit,delivery.notes});
            }
        }else{
            addButton->setText(spatial?QStringLiteral("新增空间"):equipment?QStringLiteral("新增设备"):QStringLiteral("新增人员/班组"));
            entries->setColumnCount(skills?6:5);
            entries->setHorizontalHeaderLabels(skills?QStringList{"名称","类型","班组能力","并行容量","状态","备注"}:QStringList{"名称","类型","并行容量","状态","备注"});
            resources.clear();
            for(const auto &r:spatial?db.spatialObjects():db.operationalResources())
                if(!r.pathSegmentId && (spatial || (equipment?r.type==pf::ResourceType::Equipment:r.type!=pf::ResourceType::Equipment)))
                    resources.append(r);
            entries->setRowCount(resources.size());
            for(int i=0;i<resources.size();++i){
                const auto &r=resources[i];
                QStringList values{r.name,labels.value(r.type)};
                if(skills)values.append(r.skills.join("、"));
                values.append({QString::number(r.capacity),r.enabled?QStringLiteral("可用"):QStringLiteral("停用"),r.notes});
                row(entries,i,values);
            }
        }
        selectionChanged();
    };
    auto edit=[&](bool existing){
        const int selected=selectedRow();
        if(existing && selected<0)return;
        if(materialsSelected()){
            if(editMaterialDelivery(db,&dialog,existing?deliveries[selected]:pf::MaterialDelivery{})){
                entries->setCurrentCell(-1,-1);
                reload();
            }
            return;
        }
        auto defaultType=spatial?pf::ResourceType::Workface:equipmentSelected()?pf::ResourceType::Equipment:pf::ResourceType::Crew;
        if(editResource(db,&dialog,existing?std::optional<int>(resources[selected].id):std::nullopt,defaultType)){
            changed=true;
            reload();
        }
    };
    QObject::connect(addButton,&QPushButton::clicked,&dialog,[&]{edit(false);});QObject::connect(editButton,&QPushButton::clicked,&dialog,[&]{edit(true);});QObject::connect(entries,&QTableWidget::cellDoubleClicked,&dialog,[&]{edit(true);});QObject::connect(entries,&QTableWidget::itemSelectionChanged,&dialog,selectionChanged);
    if(categories)QObject::connect(categories,&QTabBar::currentChanged,&dialog,[&]{entries->setCurrentCell(-1,-1);reload();});
    QObject::connect(deleteButton,&QPushButton::clicked,&dialog,[&]{
        const int selected=selectedRow();
        if(selected<0)return;
        const bool materials=materialsSelected();
        if(QMessageBox::question(&dialog,materials?"删除材料进场":"删除资源",
                                 materials?"删除选中的材料进场记录？":"删除选中的资源？",
                                 QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;
        try{
            if(materials){
                db.deleteMaterialDelivery(deliveries[selected].id);
                entries->setCurrentCell(-1,-1);
            }else{
                db.deleteResource(resources[selected].id);
                changed=true;
            }
            reload();
        }catch(const std::exception &e){warning(&dialog,e);}
    });
    QObject::connect(calendar,&QPushButton::clicked,&dialog,[&]{int selected=selectedRow();if(!materialsSelected() && selected>=0 && resources[selected].type==pf::ResourceType::Crew){changed=manageCalendar(db,&dialog,resources[selected].id)||changed;reload();}});QObject::connect(schedule,&QPushButton::clicked,&dialog,[&]{int selected=selectedRow();if(!materialsSelected() && selected>=0 && resources[selected].type==pf::ResourceType::Crew)showCrewWork(db,resources[selected].id,&dialog);});
    auto *close=new QDialogButtonBox(QDialogButtonBox::Close);close->button(QDialogButtonBox::Close)->setText("关闭");QObject::connect(close,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);layout->addWidget(close);reload();dialog.exec();return changed;
}

bool manageTrades(pf::Database &db,QWidget *parent) {
    QDialog dialog(parent);dialog.setObjectName("tradeManager");dialog.setWindowTitle("工种与颜色");dialog.resize(650,520);dialog.setStyleSheet(pythonApplicationStyle());auto *layout=new QVBoxLayout(&dialog);
    auto *description=new QLabel("这里维护本工程可使用的工种。改名会同步更新已有任务、模板和班组；颜色用于任务表和横道图。");description->setWordWrap(true);layout->addWidget(description);
    std::optional<QString> editing;QColor selected("#607D8B");auto *name=new QLineEdit;name->setObjectName("tradeName");name->setPlaceholderText("例如：防水工、焊工、消防安装工");auto *color=new QPushButton; color->setObjectName("tradeColor");auto *save=new QPushButton("新增工种");save->setObjectName("saveTrade");save->setProperty("primary",true);auto *cancel=new QPushButton("取消编辑");
    auto *editor=new QHBoxLayout;editor->addWidget(new QLabel("工种名称"));editor->addWidget(name,1);editor->addWidget(new QLabel("显示颜色"));editor->addWidget(color);editor->addWidget(save);editor->addWidget(cancel);layout->addLayout(editor);
    auto *entries=table({"工种","横道图颜色"});entries->setObjectName("tradesTable");layout->addWidget(entries,1);QVector<pf::TradeDefinition> trades;bool changed=false;
    auto paintColor=[&]{color->setText(selected.name().toUpper());color->setStyleSheet("background:"+selected.name()+"; color:"+(selected.lightness()<145?QStringLiteral("white"):QStringLiteral("#263238"))+"; border:1px solid #89949a; min-width:92px;");};
    auto reload=[&]{trades=db.trades();entries->setRowCount(trades.size());for(int i=0;i<trades.size();++i){row(entries,i,{trades[i].name,trades[i].color.toUpper()});QColor background(trades[i].color);entries->item(i,1)->setBackground(background);entries->item(i,1)->setForeground(background.lightness()<145?Qt::white:QColor("#263238"));}entries->resizeColumnsToContents();entries->horizontalHeader()->setStretchLastSection(true);};
    auto reset=[&]{editing.reset();name->clear();selected=QColor("#607D8B");save->setText("新增工种");paintColor();};
    auto edit=[&]{int index=entries->currentRow();if(index<0)return;editing=trades[index].name;name->setText(*editing);selected=QColor(trades[index].color);save->setText("保存修改");paintColor();};
    QObject::connect(save,&QPushButton::clicked,&dialog,[&]{try{if(editing)db.updateTrade(*editing,name->text(),selected.name());else db.addTrade(name->text(),selected.name());changed=true;reload();reset();}catch(const std::exception &e){warning(&dialog,e);}});QObject::connect(cancel,&QPushButton::clicked,&dialog,reset);QObject::connect(color,&QPushButton::clicked,&dialog,[&]{auto chosen=QColorDialog::getColor(selected,&dialog,"选择工种颜色");if(chosen.isValid()){selected=chosen;paintColor();}});QObject::connect(entries,&QTableWidget::cellDoubleClicked,&dialog,[&]{edit();});
    auto *footer=new QHBoxLayout;auto *editButton=new QPushButton("编辑所选");editButton->setObjectName("editTrade");footer->addWidget(editButton);QObject::connect(editButton,&QPushButton::clicked,&dialog,edit);auto *remove=new QPushButton("删除所选");footer->addWidget(remove);QObject::connect(remove,&QPushButton::clicked,&dialog,[&]{int index=entries->currentRow();if(index<0)return;if(QMessageBox::question(&dialog,"删除工种","删除选中的工种？",QMessageBox::Yes|QMessageBox::No,QMessageBox::No)!=QMessageBox::Yes)return;try{db.deleteTrade(trades[index].name);changed=true;reload();reset();}catch(const std::exception &e){warning(&dialog,e);}});footer->addStretch();auto *close=new QDialogButtonBox(QDialogButtonBox::Close);close->button(QDialogButtonBox::Close)->setText("关闭");footer->addWidget(close);QObject::connect(close,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);layout->addLayout(footer);reload();paintColor();dialog.exec();return changed;
}
