#include "crew_calendar.h"
#include "appearance.h"
#include <QCalendarWidget>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTableWidget>
#include <QTextCharFormat>
#include <QVBoxLayout>
#include <algorithm>
#include <tuple>

CrewCalendarDialog::CrewCalendarDialog(pf::Database &database,int crewId,QWidget *parent):QDialog(parent),database_(database),crewId_(crewId),projectCalendar_(database.projectSettings().calendar(database.calendarExceptionMap())) {
    QString name;
    for(const auto &crew:database.resources(pf::ResourceType::Crew)) {
        if(crew.id!=crewId) continue;
        name=crew.name;
        defaultCapacity_=crew.capacity;
        break;
    }
    setObjectName("crewCalendarManager");setStyleSheet(pythonApplicationStyle());setWindowTitle("班组上班日历 - "+name);resize(920,680);
    auto *layout=new QVBoxLayout(this);auto *description=new QLabel("选中日期后，可设置班组休息或填写上班时的可用组数。每个可用组可同时承担一项任务。上班日期仍受项目工作日历约束。");description->setWordWrap(true);layout->addWidget(description);
    auto *legend=new QHBoxLayout;for(const auto &[label,color,foreground]:QVector<std::tuple<QString,QString,QString>>{{"按项目日历上班","#e8f5e9","#145c2e"},{"项目默认休息","#eef1f3","#687985"},{"班组手动上班","#bfe8c6","#145c2e"},{"班组手动休息","#ffcaca","#9c1c1c"},{"已选择","#2374ab","white"}}){auto *item=new QLabel("■ "+label);item->setStyleSheet("background:"+color+";padding:5px 8px;border-radius:4px;color:"+foreground);legend->addWidget(item);}legend->addStretch();layout->addLayout(legend);
    auto *selection=new QHBoxLayout;multiple_=new QCheckBox("多选日期");multiple_->setObjectName("multipleDates");multiple_->setChecked(true);multiple_->setToolTip("连续点击日期可加入或取消选择");selection->addWidget(multiple_);count_=new QLabel;count_->setObjectName("selectedDateCount");selection->addWidget(count_);auto *clear=new QPushButton("清空选择");clear->setObjectName("clearSelectedDates");selection->addWidget(clear);selection->addStretch();layout->addLayout(selection);
    auto *body=new QHBoxLayout;calendar_=new QCalendarWidget;calendar_->setObjectName("crewCalendar");calendar_->setGridVisible(true);calendar_->setFirstDayOfWeek(Qt::Monday);calendar_->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);selected_.insert(calendar_->selectedDate());body->addWidget(calendar_,3);
    auto *editor=new QVBoxLayout;dateLabel_=new QLabel;dateLabel_->setStyleSheet("font-weight:600;font-size:16px");editor->addWidget(dateLabel_);status_=new QLabel;status_->setObjectName("selectedDayStatus");status_->setWordWrap(true);editor->addWidget(status_);editor->addSpacing(8);editor->addWidget(new QLabel("当天说明（可选）"));note_=new QLineEdit;note_->setObjectName("calendarNote");note_->setPlaceholderText("例如：请假、调班、临时增援");editor->addWidget(note_);
    auto *capacityLabel=new QLabel("上班时的可用组数");
    capacity_=new QSpinBox;
    capacity_->setObjectName("crewDailyCapacity");
    capacity_->setRange(0,1000000);
    capacity_->setSpecialValueText(QStringLiteral("使用默认容量（%1）").arg(defaultCapacity_));
    capacityLabel->setBuddy(capacity_);
    editor->addWidget(capacityLabel);
    editor->addWidget(capacity_);
    rest_=new QPushButton("设为班组休息");rest_->setObjectName("crewRest");rest_->setProperty("primary",true);work_=new QPushButton("设为班组上班");work_->setObjectName("crewWork");restore_=new QPushButton("恢复跟随项目日历");restore_->setObjectName("restoreCrewCalendar");for(auto *button:{rest_,work_,restore_})editor->addWidget(button);editor->addStretch();body->addLayout(editor,2);layout->addLayout(body,3);
    table_=new QTableWidget;table_->setObjectName("crewCalendarExceptions");table_->setColumnCount(5);table_->setHorizontalHeaderLabels({"已修改日期","星期","班组状态","可用组数","说明"});table_->setSelectionBehavior(QAbstractItemView::SelectRows);table_->setSelectionMode(QAbstractItemView::SingleSelection);table_->setEditTriggers(QAbstractItemView::NoEditTriggers);table_->horizontalHeader()->setStretchLastSection(true);layout->addWidget(table_,2);
    auto *footer=new QHBoxLayout;footer->addWidget(new QLabel("手动修改的日期列在下表；双击可在月历中定位。"));footer->addStretch();auto *close=new QDialogButtonBox(QDialogButtonBox::Close);close->button(QDialogButtonBox::Close)->setText("关闭");footer->addWidget(close);layout->addLayout(footer);
    connect(close,&QDialogButtonBox::rejected,this,&QDialog::reject);
    connect(calendar_,&QCalendarWidget::selectionChanged,this,[this]{loadDay();});
    connect(calendar_,&QCalendarWidget::currentPageChanged,this,[this]{paintCalendar();});
    connect(calendar_,&QCalendarWidget::clicked,this,[this](QDate day){if(!multiple_->isChecked())return;if(selected_.contains(day))selected_.remove(day);else selected_.insert(day);syncSelection();});
    connect(multiple_,&QCheckBox::toggled,this,[this](bool multiple){if(!multiple)selected_.clear();syncSelection();});
    connect(clear,&QPushButton::clicked,this,[this]{selected_.clear();syncSelection();});
    connect(rest_,&QPushButton::clicked,this,[this]{save(false);});connect(work_,&QPushButton::clicked,this,[this]{save(true);});connect(restore_,&QPushButton::clicked,this,[this]{restore();});
    connect(table_,&QTableWidget::cellDoubleClicked,this,[this](int row,int){auto date=QDate::fromString(table_->item(row,0)->text(),Qt::ISODate);calendar_->setSelectedDate(date);calendar_->showSelectedDate();});
    refresh();syncSelection();
}
QVector<QDate> CrewCalendarDialog::targetDates() const {if(!multiple_->isChecked())return {calendar_->selectedDate()};QVector<QDate> dates(selected_.cbegin(),selected_.cend());std::sort(dates.begin(),dates.end());return dates;}
void CrewCalendarDialog::refresh() {
    exceptions_.clear();
    for (const auto &entry:database_.crewCalendarExceptions(crewId_)) exceptions_[entry.date]=entry;
    table_->setRowCount(exceptions_.size());
    int row=0;
    for (const auto &entry:exceptions_) {
        const auto groups=entry.capacity?QString::number(*entry.capacity):QStringLiteral("默认（%1）").arg(defaultCapacity_);
        const bool available=entry.working && projectCalendar_.isWorkingDay(entry.date);
        const QStringList values{entry.date.toString(Qt::ISODate),
            "星期"+QStringLiteral("一二三四五六日").mid(entry.date.dayOfWeek()-1,1),
            entry.working?QStringLiteral("上班"):QStringLiteral("休息"),
            available?groups:QStringLiteral("0"),entry.name};
        for (int col=0;col<values.size();++col) table_->setItem(row,col,new QTableWidgetItem(values[col]));
        ++row;
    }
    table_->resizeColumnsToContents();
    paintCalendar();
    loadDay();
}
void CrewCalendarDialog::loadDay() {
    const auto date=calendar_->selectedDate();
    dateLabel_->setText(date.toString("yyyy-MM-dd")+"  星期"+QStringLiteral("一二三四五六日").mid(date.dayOfWeek()-1,1));
    const bool projectWorking=projectCalendar_.isWorkingDay(date);
    const auto entry=exceptions_.constFind(date);
    capacity_->setValue(entry==exceptions_.cend()?0:entry->capacity.value_or(0));
    if (entry==exceptions_.cend()) {
        status_->setText(projectWorking?QStringLiteral("当前：跟随项目日历，默认容量 %1").arg(defaultCapacity_)
                                      :QStringLiteral("当前：项目休息日，班组不施工"));
        note_->clear();
        return;
    }
    QString status=entry->working?QStringLiteral("手动设为班组上班"):QStringLiteral("手动设为班组休息");
    if (entry->working && projectWorking)
        status+=QStringLiteral("，可用组数 %1").arg(entry->capacity?*entry->capacity:defaultCapacity_);
    if (entry->working && !projectWorking) status+="；但项目当天不施工";
    status_->setText("当前："+status);
    note_->setText(entry->name);
}
void CrewCalendarDialog::paintCalendar(){for(auto day:formatted_)calendar_->setDateTextFormat(day,QTextCharFormat());formatted_.clear();auto first=QDate(calendar_->yearShown(),calendar_->monthShown(),1);for(int i=0;i<first.daysInMonth();++i){auto day=first.addDays(i);QTextCharFormat format;bool manual=exceptions_.contains(day),working=manual?exceptions_[day].working:projectCalendar_.isWorkingDay(day);format.setBackground(selected_.contains(day)?QColor("#2374ab"):manual?(working?QColor("#bfe8c6"):QColor("#ffcaca")):(working?QColor("#e8f5e9"):QColor("#eef1f3")));format.setForeground(selected_.contains(day)?QColor(Qt::white):working?QColor("#263238"):QColor("#89949a"));format.setFontWeight(selected_.contains(day)||manual?700:400);calendar_->setDateTextFormat(day,format);formatted_.insert(day);}}
void CrewCalendarDialog::syncSelection(){count_->setText(multiple_->isChecked()?QStringLiteral("已选择 %1 天，可一次性设置").arg(selected_.size()):QStringLiteral("当前为单日设置"));bool enabled=!multiple_->isChecked() || !selected_.isEmpty();for(auto *button:{rest_,work_,restore_})button->setEnabled(enabled);paintCalendar();}
void CrewCalendarDialog::save(bool working){auto dates=targetDates();if(dates.isEmpty())return;try{const auto groups=working && capacity_->value()>0?std::optional<int>(capacity_->value()):std::nullopt;database_.saveCrewCalendarExceptions(crewId_,dates,working,note_->text(),groups);changed_=true;refresh();if(multiple_->isChecked()){selected_.clear();syncSelection();}}catch(const std::exception &error){QMessageBox::warning(this,"操作失败",QString::fromUtf8(error.what()));}}
void CrewCalendarDialog::restore(){auto dates=targetDates();if(dates.isEmpty())return;try{database_.deleteCrewCalendarExceptions(crewId_,dates);changed_=true;refresh();}catch(const std::exception &error){QMessageBox::warning(this,"操作失败",QString::fromUtf8(error.what()));}}
