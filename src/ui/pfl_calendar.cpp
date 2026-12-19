#include "pfl_form_p.h"
#include <QTabWidget>
#include <QRegularExpression>

namespace pf::ui {
using namespace forms;
namespace {
class CalendarDialog:public QDialog {
public:
    explicit CalendarDialog(QWidget *parent=nullptr):QDialog(parent){}
    std::function<void()> onSubmit;
    void accept() override {
        if(onSubmit)onSubmit();
        else QDialog::accept();
    }
};
QString calendarKey(QString section,QString id,QString date){
    return section+"\x1f"+id+"\x1f"+date;
}
}
void calendarEditor(QWidget *parent,ProjectDocument &doc,QString resource){
    if(resource.isEmpty())projectSettings(parent,doc,SettingsPage::Calendar);
    else calendarDialog(parent,doc,resource,nullptr,{});
}
void forms::calendarDialog(QWidget *parent,ProjectDocument &doc,QString resource,QWidget *regular,
                           std::function<bool(QVector<Change> &)> collect,QDate focusDate){
    auto input=doc.snapshot();
    if(!input)return;
    auto source=doc.records();
    const auto rev=doc.revision();
    const bool project=resource.isEmpty();
    const QString exceptionId=project?QString():resource;
    const QString exceptionSection=project?"CALENDAR_EXCEPTIONS":"RESOURCE_AVAILABILITY";
    const QString attendanceField=project?"working":"available";
    QMap<QString,Record> existing;
    for(const auto &r:source){
        const auto &s=r.at.section;
        if(value(r,"@id")==exceptionId && (s==exceptionSection || (!project && s=="RESOURCE_CAPACITY")))
            existing[calendarKey(s,value(r,"@id"),value(r,"@date"))]=r;
    }
    CalendarDialog dialog(parent);
    dialog.setWindowTitle(project?"项目日历":"资源日历 · "+resource);
    auto *layout=new QVBoxLayout(&dialog);
    auto *outer=layout;
    auto *tabs=new QTabWidget(&dialog);
    if(regular){
        outer->addWidget(tabs);
        tabs->addTab(regular,"工作日、班次与噪音");
    }else tabs->hide();
    auto *exceptions=new QWidget;
    auto *scroll=new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setWidget(exceptions);
    if(regular)tabs->addTab(scroll,"日期例外");
    else outer->addWidget(scroll);
    layout=new QVBoxLayout(exceptions);
    auto *form=new QFormLayout;
    configurePlanforgeForm(*form);
    layout->addLayout(form);
    auto *month=new QCalendarWidget;
    month->setSelectedDate(input->model.projectStart.date());
    auto *dates=new QWidget;
    auto *pair=new QHBoxLayout(dates);
    pair->setContentsMargins(0,0,0,0);
    pair->addWidget(month,3);
    auto *modified=new QListWidget;
    modified->setObjectName("modifiedDates");
    modified->setMinimumWidth(125);
    modified->setToolTip("已修改日期，双击定位");
    for(const auto &r:existing)if(!modified->findItems(value(r,"@date"),Qt::MatchExactly).size())modified->addItem(value(r,"@date"));
    modified->sortItems();
    pair->addWidget(modified,1);
    form->addRow("选择日期",dates);
    auto locate=[=](QListWidgetItem *item){month->setSelectedDate(QDate::fromString(item->text(),Qt::ISODate));};
    QObject::connect(modified,&QListWidget::itemDoubleClicked,month,locate);
    for(const auto &r:source){
        if(r.at.section!=exceptionSection || value(r,"@id")!=exceptionId)continue;
        const auto date=QDate::fromString(value(r,"@date"),Qt::ISODate);
        if(!date.isValid())continue;
        QTextCharFormat style;
        style.setBackground(QColor(value(r,attendanceField)=="false"?"#ffd6d6":"#ccefe4"));
        month->setDateTextFormat(date,style);
    }
    auto *currentAttendance=new QLabel;
    currentAttendance->setObjectName("currentAttendance");
    form->addRow("当前日期出勤",currentAttendance);
    auto *currentCapacity=new QLabel;
    currentCapacity->setObjectName("currentCapacity");
    auto *currentNote=new QLabel;
    currentNote->setObjectName("currentNote");
    if(!project)form->addRow("当前日期容量",currentCapacity);
    form->addRow("当前日期备注",currentNote);

    auto *days=new QListWidget;
    days->setObjectName("batchDates");
    days->setSelectionMode(QAbstractItemView::ExtendedSelection);
    days->setMinimumHeight(96);
    form->addRow("批量日期",days);
    auto *add=new QPushButton("加入日期（可跨月）");
    auto *discard=new QPushButton("移除所选日期");
    auto *dateRow=new QWidget;
    auto *dateButtons=new QHBoxLayout(dateRow);
    dateButtons->setContentsMargins(0,0,0,0);
    dateButtons->addWidget(add);
    dateButtons->addWidget(discard);
    form->addRow("",dateRow);

    auto makeMode=[](QString name,QList<QPair<QString,QString>> entries){
        auto *box=new QComboBox;
        box->setObjectName(name);
        for(const auto &entry:entries)box->addItem(entry.first,entry.second);
        return box;
    };
    auto *attendanceMode=makeMode("calendarMode",{
        {"保持不变","keep"},{"设为上班","working"},{"设为休息","resting"},{"恢复默认","clear"}});
    form->addRow("出勤批量操作",attendanceMode);
    auto *capacityMode=makeMode("capacityMode",{{"保持不变","keep"},{"设为容量","set"},{"恢复默认","clear"}});
    auto *capacity=new QLineEdit;
    capacity->setObjectName("dailyCapacity");
    capacity->setValidator(new QIntValidator(1,INT_MAX,capacity));
    capacity->setPlaceholderText("正整数");
    if(!project){
        form->addRow("容量批量操作",capacityMode);
        form->addRow("每日容量",capacity);
    }else{
        capacityMode->setParent(&dialog);
        capacity->setParent(&dialog);
        capacityMode->hide();
        capacity->hide();
    }
    auto *noteMode=makeMode("noteMode",{{"保持不变","keep"},{"设置备注","set"},{"清空备注","clear"}});
    auto *note=new QLineEdit;
    note->setObjectName("calendarNote");
    note->setPlaceholderText("写入例外记录的名称；清空备注只移除名称");
    form->addRow("备注批量操作",noteMode);
    form->addRow("备注内容",note);
    auto *resetAll=new QPushButton("恢复出勤和容量默认");
    resetAll->setObjectName("resetAllDefaults");
    form->addRow("",resetAll);

    auto *summary=new QLabel;
    summary->setObjectName("batchSummary");
    summary->setWordWrap(true);
    summary->setMinimumHeight(76);
    summary->setAlignment(Qt::AlignTop|Qt::AlignLeft);
    layout->addWidget(summary);
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(project?QStringLiteral("确定"):QStringLiteral("应用到 ")+resource);
    buttons->button(QDialogButtonBox::Cancel)->setText("取消");
    outer->addWidget(buttons);

    auto selectedDays=[&]{
        QStringList result;
        for(int i=0;i<days->count();++i)result<<days->item(i)->text();
        return result;
    };
    auto updateCurrent=[&]{
        const auto day=month->selectedDate().toString(Qt::ISODate);
        const auto exception=existing.value(calendarKey(exceptionSection,exceptionId,day));
        if(exception.fields.isEmpty())
            currentAttendance->setText(project?"未设置（按项目规则）":"未设置（跟随项目日历）");
        else currentAttendance->setText(value(exception,attendanceField)=="true"?"上班":"休息");
        currentNote->setText(value(exception,"name").isEmpty()?"（无）":value(exception,"name"));
        if(!project){
            const auto capacityRecord=existing.value(calendarKey("RESOURCE_CAPACITY",resource,day));
            currentCapacity->setText(value(capacityRecord,"capacity").isEmpty()?"默认":value(capacityRecord,"capacity"));
        }
    };
    auto dataLabel=[](const QComboBox *box){
        return box->currentData().toString();
    };
    auto attendanceText=[&](QString data){
        if(data=="working")return QString("设为上班");
        if(data=="resting")return QString("设为休息");
        if(data=="clear")return QString("恢复默认");
        return QString("保持不变");
    };
    auto capacityText=[&](QString data){
        if(data=="set")return QString("设为 %1").arg(capacity->text().trimmed().isEmpty()?"（未填）":capacity->text().trimmed());
        if(data=="clear")return QString("恢复默认");
        return QString("保持不变");
    };
    auto noteText=[&](QString data){
        if(data=="set")return QString("设为“%1”").arg(note->text());
        if(data=="clear")return QString("清空备注");
        return QString("保持不变");
    };
    auto updateSummary=[&]{
        const auto list=selectedDays();
        QString text=QString("已选日期 %1 个").arg(list.size());
        if(list.isEmpty()){
            summary->setText(text+"。请先加入至少一个日期。");
            return;
        }
        text+="："+list.mid(0,6).join("、");
        if(list.size()>6)text+=" … "+list.last()+"（全部日期见上表）";
        const auto attendance=dataLabel(attendanceMode);
        text+="\n出勤："+attendanceText(attendance);
        if(!project)text+="；容量："+capacityText(dataLabel(capacityMode));
        text+="；备注："+noteText(dataLabel(noteMode));
        const auto noteAction=dataLabel(noteMode);
        if(noteAction=="set" && !note->text().isEmpty() && attendance!="working" && attendance!="resting"){
            QStringList missing;
            for(const auto &day:list)
                if(!existing.contains(calendarKey(exceptionSection,exceptionId,day)))missing<<day;
            if(!missing.isEmpty())
                text+="\n提示：以下日期没有例外记录，仅设置备注会被拒绝："+missing.mid(0,4).join("、");
        }
        summary->setText(text);
    };

    bool loading=true;
    const auto initialDay=month->selectedDate().toString(Qt::ISODate);
    const auto initialException=existing.value(calendarKey(exceptionSection,exceptionId,initialDay));
    attendanceMode->setCurrentIndex(attendanceMode->findData("keep"));
    capacityMode->setCurrentIndex(capacityMode->findData("keep"));
    noteMode->setCurrentIndex(noteMode->findData("keep"));
    note->setText(value(initialException,"name"));
    if(!project)capacity->setText(value(existing.value(calendarKey("RESOURCE_CAPACITY",resource,initialDay)),"capacity"));
    loading=false;

    QObject::connect(month,&QCalendarWidget::selectionChanged,&dialog,updateCurrent);
    QObject::connect(add,&QPushButton::clicked,&dialog,[&]{
        const auto day=month->selectedDate().toString(Qt::ISODate);
        if(days->findItems(day,Qt::MatchExactly).isEmpty())days->addItem(day);
        updateSummary();
    });
    QObject::connect(days,&QListWidget::itemDoubleClicked,month,locate);
    auto *until=new QDateEdit(month->selectedDate());
    until->setObjectName("rangeEnd");
    until->setCalendarPopup(true);
    until->setDisplayFormat("yyyy-MM-dd");
    dateButtons->addWidget(until);
    for(bool weekend:{false,true}){
        auto *range=new QPushButton(weekend?"仅加入周末":"加入至该日");
        dateButtons->addWidget(range);
        QObject::connect(range,&QPushButton::clicked,&dialog,[&,weekend]{
            auto first=month->selectedDate(),last=until->date();
            if(last<first)std::swap(first,last);
            if(first.daysTo(last)>3660){QMessageBox::warning(&dialog,"日期范围","每次最多选择 3661 天");return;}
            QSet<QString> known;
            for(int i=0;i<days->count();++i)known.insert(days->item(i)->text());
            for(auto d=first;d<=last;d=d.addDays(1))
                if((!weekend || d.dayOfWeek()>5) && !known.contains(d.toString(Qt::ISODate)))days->addItem(d.toString(Qt::ISODate));
            updateSummary();
        });
    }
    QObject::connect(discard,&QPushButton::clicked,&dialog,[&]{
        for(auto *item:days->selectedItems())delete item;
        updateSummary();
    });
    QObject::connect(attendanceMode,&QComboBox::currentIndexChanged,&dialog,updateSummary);
    QObject::connect(capacityMode,&QComboBox::currentIndexChanged,&dialog,updateSummary);
    QObject::connect(noteMode,&QComboBox::currentIndexChanged,&dialog,updateSummary);
    QObject::connect(resetAll,&QPushButton::clicked,&dialog,[&]{
        QSignalBlocker block(attendanceMode),capacityBlock(capacityMode);
        attendanceMode->setCurrentIndex(attendanceMode->findData("clear"));
        if(!project)capacityMode->setCurrentIndex(capacityMode->findData("clear"));
        updateSummary();
    });
    auto connectEditor=[&](QLineEdit *edit,QComboBox *mode){
        QObject::connect(edit,&QLineEdit::textEdited,&dialog,[&,mode]{
            if(loading)return;
            if(mode->currentData().toString()!="set"){
                QSignalBlocker block(mode);
                mode->setCurrentIndex(mode->findData("set"));
            }
            updateSummary();
        });
        QObject::connect(edit,&QLineEdit::textChanged,&dialog,[&,mode]{
            if(loading)return;
            if(mode->currentData().toString()=="keep"){
                QSignalBlocker block(mode);
                mode->setCurrentIndex(mode->findData("set"));
            }
            updateSummary();
        });
    };
    connectEditor(note,noteMode);
    if(!project)connectEditor(capacity,capacityMode);

    auto finish=[&]{dialog.QDialog::accept();};
    auto submit=[&](QVector<Change> changes){
        if(collect && !collect(changes)){tabs->setCurrentIndex(0);return;}
        if(changes.isEmpty()){
            finish();
            return;
        }
        const auto errors=doc.applyChanges(rev,changes);
        if(!errors.isEmpty()){
            QMessageBox::warning(&dialog,"无法提交批量日历",errors.first().message);
            return;
        }
        finish();
    };
    auto commit=[&]{
        const auto list=selectedDays();
        if(list.isEmpty()){
            submit({});
            return;
        }
        const auto attendance=attendanceMode->currentData().toString();
        const auto cap=project?QString("keep"):capacityMode->currentData().toString();
        const auto noteAction=noteMode->currentData().toString();
        const auto noteValue=note->text();
        if(attendance=="keep" && cap=="keep" && noteAction=="keep"){
            submit({});
            return;
        }
        int capValue=0;
        if(!project && cap=="set"){
            const auto text=capacity->text().trimmed();
            static const QRegularExpression digits("^[1-9][0-9]*$");
            bool ok=false;
            const int parsed=text.toInt(&ok);
            if(!ok || !digits.match(text).hasMatch() || parsed<=0){
                QMessageBox::warning(&dialog,"每日容量","容量必须为正整数，本次未提交。");
                return;
            }
            capValue=parsed;
        }
        QString resolvedNote=noteAction;
        if(noteAction=="set" && noteValue.isEmpty())resolvedNote="clear";
        if(resolvedNote=="set" && attendance=="clear"){
            QMessageBox::warning(&dialog,"备注与出勤冲突","恢复出勤默认会删除例外记录，无法同时设置备注；请调整批量意图后再提交。");
            return;
        }
        QMap<QString,Record> working=existing;
        QSet<QString> touched;
        QStringList missingNotes;
        for(const auto &day:list){
            const auto exceptionKey=calendarKey(exceptionSection,exceptionId,day);
            if(attendance=="working" || attendance=="resting"){
                Record record=working.value(exceptionKey);
                if(record.fields.isEmpty())record.at.section=exceptionSection;
                if(project)record.fields.remove("@id");
                else record.fields["@id"].value=resource;
                record.fields["@date"].value=day;
                record.fields[attendanceField].value=attendance=="working"?"true":"false";
                record.fields[attendanceField].quoted=false;
                working[exceptionKey]=record;
                touched.insert(exceptionKey);
            }else if(attendance=="clear"){
                if(working.contains(exceptionKey)){
                    working.remove(exceptionKey);
                    touched.insert(exceptionKey);
                }
            }
            if(resolvedNote=="set"){
                auto it=working.find(exceptionKey);
                if(it==working.end() || it->fields.isEmpty()){
                    missingNotes<<day;
                }else{
                    it->fields["name"].value=noteValue;
                    it->fields["name"].quoted=true;
                    touched.insert(exceptionKey);
                }
            }else if(resolvedNote=="clear"){
                auto it=working.find(exceptionKey);
                if(it!=working.end() && it->fields.contains("name")){
                    it->fields.remove("name");
                    touched.insert(exceptionKey);
                }
            }
            if(!project){
                const auto capacityKey=calendarKey("RESOURCE_CAPACITY",resource,day);
                if(cap=="set"){
                    Record record=working.value(capacityKey);
                    record.at.section="RESOURCE_CAPACITY";
                    record.fields["@id"].value=resource;
                    record.fields["@date"].value=day;
                    record.fields["capacity"].value=QString::number(capValue);
                    record.fields["capacity"].quoted=false;
                    working[capacityKey]=record;
                    touched.insert(capacityKey);
                }else if(cap=="clear"){
                    if(working.contains(capacityKey)){
                        working.remove(capacityKey);
                        touched.insert(capacityKey);
                    }
                }
            }
        }
        if(!missingNotes.isEmpty()){
            QMessageBox::warning(&dialog,"备注需要例外记录",
                QString("以下日期没有例外记录，不能只设置备注：\n%1\n请为这些日期选择上班或休息，或将其从批量日期移除。")
                    .arg(missingNotes.join("、")));
            return;
        }
        auto sameRecord=[](const Record &a,const Record &b){
            if(a.fields.size()!=b.fields.size())return false;
            for(auto it=a.fields.cbegin(),jt=b.fields.cbegin();it!=a.fields.cend();++it,++jt)
                if(it.key()!=jt.key() || it->value!=jt->value || it->quoted!=jt->quoted)return false;
            return true;
        };
        QStringList changedKeys=touched.values();
        changedKeys.sort();
        QVector<Change> changes;
        for(const auto &key:changedKeys){
            const auto before=existing.value(key);
            const auto after=working.value(key);
            const bool hasBefore=!before.fields.isEmpty();
            const bool hasAfter=!after.fields.isEmpty();
            if(hasBefore && hasAfter && sameRecord(before,after))continue;
            Change change;
            if(hasBefore)change.before=before;
            if(hasAfter)change.after=after;
            changes.append(change);
        }
        submit(changes);
    };
    dialog.onSubmit=commit;
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{dialog.accept();});
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    updateCurrent();
    updateSummary();
    if(focusDate.isValid()){
        if(regular)tabs->setCurrentWidget(scroll);
        month->setSelectedDate(focusDate);
        for(int i=0;i<modified->count();++i)if(modified->item(i)->text()==focusDate.toString(Qt::ISODate)){
            modified->setCurrentRow(i);modified->scrollToItem(modified->item(i));break;
        }
        updateCurrent();updateSummary();
    }
    dialog.setObjectName("calendarDialog");
    dialog.resize(760,680);
    dialog.exec();
}
}
