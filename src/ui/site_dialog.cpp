#include "site_dialog.h"
#include <QComboBox>
#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QTableWidget>
#include <QHeaderView>
#include <cmath>

namespace {
using namespace pf;
QString stamp(QDateTime time){return time.toString("yyyy-MM-dd HH:mm:ss.zzz");}
QDateTime readTime(QString text){
    text=text.trimmed();if(text.isEmpty())return {};
    if(text.size()>10 && text[10]==' ')text[10]='T';
    auto time=QDateTime::fromString(text,Qt::ISODateWithMs);
    if(!time.isValid() || text.size()<16)throw std::invalid_argument("请使用 yyyy-MM-dd HH:mm 格式");
    return civil(time.date(),time.time());
}
double number(QString text){
    bool ok=false;double value=text.toDouble(&ok);
    if(!ok || !std::isfinite(value))throw std::invalid_argument("请输入有效数字");
    return value;
}
int integer(QString text){
    bool ok=false;int value=text.toInt(&ok);
    if(!ok)throw std::invalid_argument("请输入整数");
    return value;
}
bool saveForm(QDialog &dialog,QFormLayout &form,const std::function<void()> &save){
    auto *buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);
    form.addRow(buttons);
    QObject::connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    QObject::connect(buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        try{save();dialog.accept();}catch(const std::exception &error){QMessageBox::warning(&dialog,"未保存",QString::fromUtf8(error.what()));}
    });
    return dialog.exec()==QDialog::Accepted;
}
}

namespace {
class Register : public QWidget {
    QTableWidget *table;
public:
    Register(QTabWidget &tabs,QString title,QStringList headers,QString hint){
        auto *layout=new QVBoxLayout(this);auto *help=new QLabel(hint);help->setWordWrap(true);layout->addWidget(help);
        table=new QTableWidget(0,headers.size());table->setHorizontalHeaderLabels(headers);
        table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);layout->addWidget(table);
        auto *row=new QHBoxLayout;auto *add=new QPushButton("新增行"),*remove=new QPushButton("删除当前行");
        row->addWidget(add);row->addWidget(remove);row->addStretch();layout->addLayout(row);
        connect(add,&QPushButton::clicked,this,[this]{append({});});
        connect(remove,&QPushButton::clicked,this,[this]{table->removeRow(table->currentRow());});tabs.addTab(this,title);
    }
    void append(const QStringList &values){
        int index=table->rowCount();table->insertRow(index);
        for(int column=0;column<table->columnCount();++column)table->setItem(index,column,new QTableWidgetItem(values.value(column)));
    }
    QVector<QStringList> rows() const {
        QVector<QStringList> result;
        for(int index=0;index<table->rowCount();++index){
            QStringList row;for(int column=0;column<table->columnCount();++column)row<<table->item(index,column)->text().trimmed();
            result.append(row);
        }return result;
    }
};
QString keyText(int id){return id?QString::number(id):QString();}
}
bool editSite(QWidget *parent,pf::Database &database){
    auto site=database.siteConditions();QDialog dialog(parent);dialog.setWindowTitle("现场条件与预测");dialog.resize(960,620);QFormLayout form(&dialog);
    QTabWidget tabs;form.addRow(&tabs);QStringList reference;
    for(const auto &space:database.spatialObjects())reference<<"空间 "+keyText(space.id)+" · "+space.name;
    for(const auto &task:database.tasks())reference<<"任务 "+keyText(task.id)+" · "+task.name;
    Register spaces(tabs,"空间状态",{"类别","空间编号","属性","是 / 否","任务编号","事实时间"},
        "类别：事实（仅填时间 yyyy-MM-dd HH:mm）、预测（填触发完成的任务编号）、条件（填受限任务编号）。属性："+spaceLabels().join("、")+"。多个条件需同时满足，编号见末页。");
    for(bool requirement:{false,true})for(const auto &rule:requirement?site.spaceRequirements:site.spaceChanges)
        spaces.append({requirement?"条件":rule.taskId?"预测":"事实",keyText(rule.spaceId),spaceLabels().value(int(rule.flag)),rule.value?"是":"否",keyText(rule.taskId),stamp(rule.confirmedAt)});
    Register materials(tabs,"期初库存",{"材料编号","名称","单位","期初时刻","期初库存"},"编号为唯一正整数。期初已含该时刻及更早的实际出入库。旧材料进场备忘不自动计入。时间格式 yyyy-MM-dd HH:mm。");
    for(const auto &material:site.materials)materials.append({keyText(material.id),material.name,material.unit,stamp(material.openingAt),QString::number(material.openingStock,'g',17)});
    Register stock(tabs,"到货与消耗",{"材料编号","类别","数量","单位","时间","任务或事件编号"},
        "类别："+stockLabels().join("、")+"。预计到货填时间或事件编号；确认后修改原行。实际出入库填时间。消耗和需求填任务编号，开始需求为总量，自动扣除已耗。到货先于同刻消耗。");
    for(const auto &entry:site.stock)stock.append({keyText(entry.materialId),stockLabels().value(int(entry.kind)),QString::number(entry.quantity,'g',17),entry.unit,stamp(entry.time),keyText(entry.taskId)});
    auto *timeline=new QPlainTextEdit(database.currentTimeline());timeline->setReadOnly(true);tabs.addTab(timeline,"已发布时间线");
    auto *ids=new QPlainTextEdit(reference.join('\n'));ids->setReadOnly(true);tabs.addTab(ids,"编号对照");
    return saveForm(dialog,form,[&]{
        site.spaceChanges.clear();site.spaceRequirements.clear();
        for(const auto &row:spaces.rows()){
            if(!QStringList{"事实","预测","条件"}.contains(row[0]) || !QStringList{"是","否"}.contains(row[3]) || (row[0]=="事实")!=row[4].isEmpty())
                throw std::invalid_argument("空间类别、属性值或任务编号无效");
            auto &rules=row[0]=="条件"?site.spaceRequirements:site.spaceChanges;
            rules.append({integer(row[1]),SpaceFlag(spaceLabels().indexOf(row[2])),row[3]=="是",row[4].isEmpty()?0:integer(row[4]),readTime(row[5])});
        }
        site.materials.clear();site.stock.clear();
        for(const auto &row:materials.rows())site.materials.append({integer(row[0]),row[1],row[2],readTime(row[3]),number(row[4])});
        for(const auto &row:stock.rows())site.stock.append({integer(row[0]),StockKind(stockLabels().indexOf(row[1])),number(row[2]),row[3],readTime(row[4]),row[5].isEmpty()?0:integer(row[5])});
        database.saveSiteConditions(site);
    });
}
bool editProduction(QWidget *parent,pf::Database &database,int id){
    auto task=database.task(id).value();auto &production=task.production;
    QDialog dialog(parent);dialog.setWindowTitle("工期估计 · "+task.name);QFormLayout form(&dialog);
    QComboBox mode;mode.addItems({"固定工期","工程量（单班组）","物理等待（自然连续，仍受噪声限制）"});mode.setCurrentIndex(int(production.mode));form.addRow("工期模式",&mode);
    QLineEdit quantity(QString::number(production.quantity,'g',17)),unit(production.unit),rate(QString::number(production.unitsPerCrewHour,'g',17)),efficiency(QString::number(production.efficiency,'g',17));
    form.addRow("总工程量",&quantity);form.addRow("计量单位",&unit);form.addRow("同单位产量 / 班组有效小时",&rate);form.addRow("效率 (0,1]",&efficiency);
    QCheckBox saveStandard("同时更新本工序标准（不修改其他实例）");
    if(task.processTemplateId){
        auto standard=database.productionStandard(*task.processTemplateId);
        auto *load=new QPushButton("套用工序标准");load->setEnabled(standard.has_value());form.addRow(load,&saveStandard);
        QObject::connect(load,&QPushButton::clicked,&dialog,[&,standard]{
            mode.setCurrentIndex(int(DurationMode::QuantityDriven));unit.setText(standard->unit);
            rate.setText(QString::number(standard->unitsPerCrewHour,'g',17));efficiency.setText(QString::number(standard->efficiency,'g',17));
        });
    }
    QLabel preview;form.addRow("预计工期",&preview);
    auto read=[&]{production={DurationMode(mode.currentIndex()),number(quantity.text()),unit.text().trimmed(),number(rate.text()),number(efficiency.text())};return forecastMinutes(task);};
    auto update=[&]{try{
        auto minutes=read();preview.setText(minutes?QString("%1 分钟（%2）").arg(*minutes).arg(task.execution.remainingDurationMinutes?"人工剩余覆盖":"未计日历停歇"):"请填报剩余或确认完工");
    }catch(const std::exception &error){preview.setText(QString::fromUtf8(error.what()));}};
    for(auto *field:{&quantity,&unit,&rate,&efficiency})QObject::connect(field,&QLineEdit::textChanged,&dialog,update);
    QObject::connect(&mode,&QComboBox::currentIndexChanged,&dialog,update);update();
    return saveForm(dialog,form,[&]{read();database.saveProduction(id,production,saveStandard.isChecked());});
}
bool editOccupancy(QWidget *parent,pf::Database &database,int id){
    auto task=database.task(id).value();QDialog dialog(parent);dialog.setWindowTitle("资源占用 · "+task.name);QFormLayout form(&dialog);
    QMap<int,QComboBox*> fields;
    QMap<int,QLineEdit*> parameters;
    auto add=[&](int key,QString label,OccupancyMode mode){
        auto *field=new QComboBox;field->addItems({"完整跨度（含停歇）","仅有效工作时间"});
        if(key)field->addItems({"启动阶段","收尾阶段","持续到释放事件"});field->setCurrentIndex(int(mode));
        fields[key]=field;form.addRow(label,field);
    };
    add(0,"自动分配班组",task.crewOccupancy);
    auto *ledger=new QPlainTextEdit;ledger->setReadOnly(true);
    auto prior=database.scheduleResults().value(id).occupancy;
    for(auto it=prior.cbegin();it!=prior.cend();++it)for(const auto &part:it.value())ledger->appendPlainText(keyText(it.key())+" · "+stamp(part.start)+" / "+stamp(part.finish));
    form.addRow("已发布占用（资源编号）",ledger);
    QStringList events;for(const auto &entry:database.tasks())if(entry.type==ActivityType::Milestone)events<<keyText(entry.id)+" · "+entry.name;
    for(const auto &resource:task.resources)if(resource.type!=ResourceType::Crew){
        add(resource.id,resource.name,resource.occupancy);
        auto *parameter=new QLineEdit(keyText(resource.releaseEventId.value_or(resource.phaseMinutes)));parameter->setToolTip(events.join('\n'));
        parameter->setPlaceholderText("自然分钟或释放事件编号（悬停查看）");parameters[resource.id]=parameter;form.addRow("阶段 / 释放",parameter);
    }
    return saveForm(dialog,form,[&]{
        auto demands=task.resources;
        for(auto &resource:demands){
            resource.occupancy=OccupancyMode(fields[resource.id]->currentIndex());resource.phaseMinutes=0;resource.releaseEventId.reset();
            if(resource.occupancy==OccupancyMode::UntilReleaseEvent)resource.releaseEventId=integer(parameters[resource.id]->text());
            if(resource.occupancy==OccupancyMode::StartPhase || resource.occupancy==OccupancyMode::FinishPhase)resource.phaseMinutes=integer(parameters[resource.id]->text());
        }
        database.saveOccupancy(id,OccupancyMode(fields[0]->currentIndex()),demands);
    });
}
bool editExecution(QWidget *parent,pf::Database &database,int id){
    const auto task=database.task(id).value();const auto &facts=task.execution;
    QDialog dialog(parent);dialog.setWindowTitle("现场实绩 · "+task.name);dialog.resize(560,420);QFormLayout form(&dialog);
    form.addRow(new QLabel(task.previousDates?"上版排程起点："+stamp(task.previousDates->start)+"  完成："+stamp(task.previousDates->finish):"暂无计划日期"));
    QComboBox status;status.addItems({"未知","未开始","在施","暂停","完工","取消"});status.setCurrentIndex(int(facts.status));form.addRow("现场状态",&status);
    form.addRow(new QLabel("时间格式 yyyy-MM-dd HH:mm；未知留空。复工时改为在施并清空预计复工。"));
    QLineEdit start(stamp(facts.actualStart)),finish(stamp(facts.actualFinish)),resume(stamp(facts.resumeAt));
    form.addRow("实际开工",&start);form.addRow("实际完工",&finish);form.addRow("预计复工",&resume);
    QLineEdit remaining,completed;
    if(facts.remainingDurationMinutes)remaining.setText(QString::number(*facts.remainingDurationMinutes));
    if(facts.completedQuantity)completed.setText(QString::number(*facts.completedQuantity,'g',17));
    form.addRow("剩余分钟（优先）",&remaining);form.addRow("已完工程量 "+task.production.unit,&completed);
    QComboBox crew;crew.addItem("未知",0);
    for(const auto &resource:database.resources())if(resource.type==ResourceType::Crew)crew.addItem(resource.name,resource.id);
    crew.setCurrentIndex(crew.findData(facts.actualCrewId.value_or(0)));form.addRow("实际班组",&crew);
    QPlainTextEdit intervals;intervals.setPlaceholderText("每行：2026-11-02 08:00 / 2026-11-02 12:00");
    for(const auto &part:facts.actualWorkIntervals)intervals.appendPlainText(stamp(part.start)+" / "+stamp(part.finish));
    form.addRow("实际工作区间",&intervals);
    QPlainTextEdit occupied;QStringList names;
    for(const auto &resource:database.resources())names<<QString::number(resource.id)+" "+resource.name;
    occupied.setToolTip(names.join("\n"));occupied.setPlaceholderText("资源编号 / 开始 / 结束 / 数量（悬停查看编号）");
    for(auto it=facts.actualOccupancy.cbegin();it!=facts.actualOccupancy.cend();++it)for(const auto &part:it.value())
        occupied.appendPlainText(QString::number(it.key())+" / "+stamp(part.start)+" / "+stamp(part.finish)+" / "+QString::number(facts.actualDemand.value(it.key(),1),'g',17));
    form.addRow("实际资源占用（数量默认 1）",&occupied);
    return saveForm(dialog,form,[&]{
        ActivityExecution value;value.status=ExecutionStatus(status.currentIndex());
        value.actualStart=readTime(start.text());value.actualFinish=readTime(finish.text());value.resumeAt=readTime(resume.text());
        if(!remaining.text().isEmpty())value.remainingDurationMinutes=integer(remaining.text());
        if(!completed.text().isEmpty())value.completedQuantity=number(completed.text());
        if(crew.currentIndex()>0)value.actualCrewId=crew.currentData().toInt();
        for(const auto &line:intervals.toPlainText().split('\n',Qt::SkipEmptyParts)){
            const auto parts=line.split('/');if(parts.size()!=2)throw std::invalid_argument("每行用 / 分隔开始和结束");
            value.actualWorkIntervals.append({readTime(parts.first()),readTime(parts.last())});
        }
        for(const auto &line:occupied.toPlainText().split('\n',Qt::SkipEmptyParts)){
            const auto parts=line.split('/');if(parts.size()!=3 && parts.size()!=4)throw std::invalid_argument("请输入资源编号 / 开始 / 结束 / 数量");
            int id=integer(parts[0]);double amount=parts.size()==4?number(parts[3]):1;
            if(value.actualOccupancy.contains(id) && amount!=value.actualDemand.value(id,1))throw std::invalid_argument("同一资源实际占用量须一致");
            if(amount!=1)value.actualDemand[id]=amount;
            value.actualOccupancy[id].append({readTime(parts[1]),readTime(parts[2])});
        }
        database.saveExecution(id,value);
    });
}
