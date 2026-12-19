#include "task_dialog.h"
#include <algorithm>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <cmath>

namespace {
using namespace pf;
QString key(int id){return "XM"+QString::number(id);}
QString number(std::optional<double> d){return d?QString::number(*d,'g',17):QString();}
int methodId(QTableWidget *table,int row){return table->item(row,0)->data(Qt::UserRole).toInt();}
}
void TaskDialog::buildMethods(){
    methodToggle_=new QPushButton;
    methodToggle_->setObjectName("executionModes");
    methodToggle_->setAccessibleName("施工方式");
    methodToggle_->setAutoDefault(false);
    form_->addRow(methodToggle_);
    methodPanel_=new QWidget;
    form_->addRow(methodPanel_);
    auto *layout=new QVBoxLayout(methodPanel_);
    layout->setContentsMargins(0,0,0,0);
    auto *note=new QLabel("共同需求对全部方式生效。留空继承共同值，填写即覆盖。双击单元格修改。");
    note->setWordWrap(true);layout->addWidget(note);
    methods_=new QTableWidget(0,7);
    methods_->setObjectName("methodTable");
    methods_->setHorizontalHeaderLabels({"名称","工期 / 分钟","小时产量","效率","工种","专属设备","上次求解"});
    methods_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    methods_->setSelectionBehavior(QAbstractItemView::SelectRows);
    methods_->setMinimumHeight(130);layout->addWidget(methods_);
    auto *bar=new QHBoxLayout;layout->addLayout(bar);
    auto button=[&](QString title){
        auto *b=new QPushButton(title);b->setAutoDefault(false);bar->addWidget(b);return b;
    };
    auto *add=button("新增方式"),*remove=button("删除 / 转普通任务");
    equipmentButton_=button("编辑专属设备");
    auto *strategy=new QHBoxLayout;layout->addLayout(strategy);
    methodPolicy_=new QComboBox;methodPolicy_->setObjectName("methodPolicy");
    methodPolicy_->addItems({"自动","同分优先","锁定"});
    methodPolicy_->setCurrentIndex(int(original_.selection.policy));
    methodTarget_=new QComboBox;methodTarget_->setObjectName("methodTarget");
    strategy->addWidget(methodPolicy_);strategy->addWidget(methodTarget_);
    auto *lock=new QPushButton("锁定本次方式");lock->setAutoDefault(false);
    strategy->addWidget(lock);lock->setVisible(options_.predictedMethod>0);
    connect(lock,&QPushButton::clicked,this,[this]{
        int i=methodTarget_->findData(key(options_.predictedMethod));
        if(i>=0){methodPolicy_->setCurrentIndex(2);methodTarget_->setCurrentIndex(i);}
    });
    auto append=[this](int id,const ExecutionMode &v){
        QSignalBlocker block(methods_);
        int row=methods_->rowCount();methods_->insertRow(row);
        equipmentByMethod_[id]=v.requirements;
        QStringList values{v.name,v.duration?QString::number(*v.duration):QString(),number(v.productivity),
                           number(v.efficiency),v.trade,{},options_.predictedMethod==id?"选用":options_.predictedMethod?"—":"未记录"};
        for(int i=0;i<values.size();++i){
            auto *item=new QTableWidgetItem(values[i]);item->setData(Qt::UserRole,id);
            if(i>=5)item->setFlags(item->flags()&~Qt::ItemIsEditable);
            methods_->setItem(row,i,item);
        }
        methods_->setVerticalHeaderItem(row,new QTableWidgetItem(key(id)));
        methods_->selectRow(row);
    };
    QSet<int> used;
    for(const auto &a:options_.tasks)for(int id:a.methods.keys())used.insert(id);
    for(const auto &r:originalRows_)if(r.at.section=="EXECUTION_MODES")used.insert(r.at.entity.mid(2).toInt());
    for(auto [id,v]:original_.methods.asKeyValueRange()){append(id,v);used.insert(id);}
    connect(add,&QPushButton::clicked,this,[this,append,used]() mutable {
        do{
            for(const auto &r:originalRows_)if(r.at.section=="EXECUTION_MODES")used.insert(r.at.entity.mid(2).toInt());
            int id=1;while(used.contains(id))++id;
            used.insert(id);
            ExecutionMode v;v.name=methods_->rowCount()?QString("方案 %1").arg(methods_->rowCount()+1):"原方案";
            append(id,v);
        }while(methods_->rowCount()<2);
        methodsChanged_=true;refreshMethods();
    });
    connect(methodToggle_,&QPushButton::clicked,this,[this,add]{
        expandedMethods_=!expandedMethods_;
        if(!methods_->rowCount())add->click();
        refreshMethods();
        if(expandedMethods_)methods_->setFocus();
    });
    connect(remove,&QPushButton::clicked,this,&TaskDialog::removeMethod);
    connect(equipmentButton_,&QPushButton::clicked,this,&TaskDialog::editMethodEquipment);
    connect(methods_,&QTableWidget::itemChanged,this,[this]{methodsChanged_=true;refreshMethods();});
    connect(methodPolicy_,&QComboBox::currentIndexChanged,this,[this]{methodsChanged_=true;refreshMethods();});
    connect(methodTarget_,&QComboBox::currentIndexChanged,this,[this]{methodsChanged_=true;refreshMethods();});
}
void TaskDialog::refreshMethods(){
    using pf::ui::Feature;
    const bool enabled=hasFeature(Feature::ExecutionModes);
    const bool quantity=modeSelection_=="quantity";
    const bool applicable=!summary_ && (type_->currentData()=="work" || type_->currentData()=="logistics") &&
                          (quantity || modeSelection_=="fixed");
    const int count=methods_->rowCount();
    form_->setRowVisible(methodToggle_,count || (enabled && applicable));
    form_->setRowVisible(methodPanel_,count && expandedMethods_);
    methodPanel_->setEnabled(!original_.actualMethod);
    if(count && !applicable)methodToggle_->setToolTip("请先转为普通任务，再修改工期模式或类型。");
    const bool equipment=hasFeature(Feature::Equipment);
    const bool available=std::any_of(options_.resources.cbegin(),options_.resources.cend(),[](const Resource &r){
        return r.type==ResourceType::Equipment;
    });
    equipmentButton_->setVisible(equipment);equipmentButton_->setEnabled(available);
    equipmentButton_->setToolTip(available?"选择专属设备或移入共同设备":"请先在资源计划中创建设备");
    methods_->setColumnHidden(1,quantity);
    for(int i:{2,3})methods_->setColumnHidden(i,!quantity || !hasFeature(Feature::CrewProductivity));
    methods_->setColumnHidden(4,!hasFeature(Feature::Crew) || (!quantity && crewPolicy_->currentData()!="shared"));
    methods_->setColumnHidden(5,!equipment);
    QSignalBlocker table(methods_),target(methodTarget_);
    auto selected=methodTarget_->currentData().toString();
    if(selected.isEmpty())selected=key(original_.selection.method);
    methodTarget_->clear();
    QString actual;
    if(actualMethod_){
        actual=actualMethod_->currentData().toString();
        actualMethod_->clear();actualMethod_->addItem("请选择实际方式","");
        actualMethod_->setEnabled(!original_.actualMethod);
        actualForm_->setRowVisible(actualMethod_,count && hasFeature(Feature::ActualProgress));
    }
    QStringList labels;
    for(int i=0;i<count;++i){
        int id=methodId(methods_,i);
        QStringList devices;
        for(const auto &q:equipmentByMethod_.value(id))devices<<resourceKeys_.value(q.resourceId);
        methods_->item(i,5)->setText(devices.join(", "));
        const auto label=key(id)+" "+methods_->item(i,0)->text();
        labels<<label;methodTarget_->addItem(label,key(id));
        if(actualMethod_)actualMethod_->addItem(label,key(id));
    }
    methodTarget_->setCurrentIndex(std::max(0,methodTarget_->findData(selected)));
    methodTarget_->setVisible(methodPolicy_->currentIndex()!=0);
    if(actualMethod_)actualMethod_->setCurrentIndex(std::max(0,actualMethod_->findData(original_.actualMethod?key(original_.actualMethod):actual)));
    QString title=count?QString("施工方式 · %1 项 · ").arg(count)+methodPolicy_->currentText():"添加施工方式";
    if(count && methodPolicy_->currentIndex())title+=" "+methodTarget_->currentData().toString();
    if(original_.actualMethod)title+=" · 实绩固定 "+key(original_.actualMethod);
    else if(!enabled)title+=expandedMethods_?" · 收起临时编辑":" · 只读摘要，临时展开";
    methodToggle_->setText(title);
    if(applicable)methodToggle_->setToolTip(labels.join("\n"));
}
void TaskDialog::editMethodEquipment(){
    int row=methods_->currentRow();if(row<0)return;
    int id=methodId(methods_,row);
    QDialog dialog(this);dialog.setWindowTitle(key(id)+" 专属设备");
    QVBoxLayout layout(&dialog);
    QLabel note("勾选共同设备将把它移至本方式，其他方式不再占用。阶段和事件释放需求须保留为共同需求。");
    note.setWordWrap(true);layout.addWidget(&note);
    QTableWidget grid(0,3);grid.setHorizontalHeaderLabels({"设备","需求量","占用"});
    grid.horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    layout.addWidget(&grid);dialog.resize(580,340);
    QMap<int,QListWidgetItem *> common;
    for(int i=0;i<resources_->count();++i){
        auto *item=resources_->item(i);
        if(item->checkState()==Qt::Checked)common[item->data(Qt::UserRole).toInt()]=item;
    }
    for(auto [rid,code]:resourceKeys_.asKeyValueRange())if(code.startsWith("E")){
        int r=grid.rowCount();grid.insertRow(r);
        auto *item=new QTableWidgetItem(resourceNames_[rid]+(common.contains(rid)?"（共同移入）":""));
        item->setData(Qt::UserRole,rid);item->setFlags(item->flags()&~Qt::ItemIsEditable);
        item->setCheckState(Qt::Unchecked);grid.setItem(r,0,item);
        auto occupancy=common.contains(rid)?reqOccupancy_.value(rid):OccupancyMode::FullActivitySpan;
        auto demand=common.contains(rid)?reqDemand_.value(rid,"1"):QString("1");
        for(const auto &q:equipmentByMethod_.value(id))if(q.resourceId==rid){
            item->setCheckState(Qt::Checked);occupancy=q.occupancy;demand=number(q.demand);
        }
        if(occupancy>OccupancyMode::ProductiveTime)item->setFlags(Qt::NoItemFlags);
        grid.setItem(r,1,new QTableWidgetItem(demand));
        auto *combo=new QComboBox;combo->addItems({"全程","生产时段"});combo->setCurrentIndex(int(occupancy));
        grid.setCellWidget(r,2,combo);
    }
    QDialogButtonBox buttons(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
    layout.addWidget(&buttons);
    connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(&buttons,&QDialogButtonBox::accepted,&dialog,[&]{
        QVector<ResourceRequirement> list;QStringList moves;
        for(int i=0;i<grid.rowCount();++i)if(grid.item(i,0)->checkState()==Qt::Checked){
            int rid=grid.item(i,0)->data(Qt::UserRole).toInt();
            double demand=grid.item(i,1)->text().toDouble();
            if(!std::isfinite(demand)||demand<=0){QMessageBox::warning(&dialog,"需求量","请填写正数");return;}
            auto occupancy=OccupancyMode(static_cast<QComboBox *>(grid.cellWidget(i,2))->currentIndex());
            list.append(ResourceRequirement{rid,demand,occupancy});
            if(common.contains(rid))moves<<resourceNames_[rid];
        }
        if(!moves.isEmpty() && QMessageBox::question(&dialog,"确认移动共同设备",moves.join("、")+" 将仅由 "+key(id)+" 使用。继续？")!=QMessageBox::Yes)return;
        for(const auto &q:list)if(common.contains(q.resourceId))common[q.resourceId]->setCheckState(Qt::Unchecked);
        equipmentByMethod_[id]=list;methodsChanged_=true;refreshMethods();dialog.accept();
    });
    dialog.exec();
}
void TaskDialog::removeMethod(){
    int row=methods_->currentRow();if(row<0)return;
    const auto ref=key(methodId(methods_,row));
    if(original_.previousMethod && (ref==key(original_.previousMethod) || methods_->rowCount()==2)){
        QMessageBox::warning(this,"方式被引用","基准计划仍引用施工方式，请先更新基准。");return;
    }
    if((methodPolicy_->currentIndex() && methodTarget_->currentData()==ref) || actualMethod_->currentData()==ref){
        QMessageBox::warning(this,"方式被引用","请先解除策略或实际方式引用。");return;
    }
    if(methods_->rowCount()==2){
        int keep=1-row,id=methodId(methods_,keep);
        auto value=[&](int col){return methods_->item(keep,col)->text().trimmed();};
        if(methodPolicy_->currentIndex() || actualMethod_->currentIndex()){
            QMessageBox::warning(this,"方式被引用","转为普通任务前请解除方式引用。");return;
        }
        if((!value(1).isEmpty() && value(1).toInt()<=0) || (!value(2).isEmpty() && !(value(2).toDouble()>0)) ||
           (!value(3).isEmpty() && !(value(3).toDouble()>0 && value(3).toDouble()<=1))){
            QMessageBox::warning(this,"参数无效","请检查工期、产量和效率。");return;
        }
        ExecutionMode retained;
        if(!value(1).isEmpty())retained.duration=value(1).toInt();
        if(!value(2).isEmpty())retained.productivity=value(2).toDouble();
        if(!value(3).isEmpty())retained.efficiency=value(3).toDouble();
        retained.trade=value(4);
        retained.requirements=equipmentByMethod_.value(id);
        auto common=task();
        common.resources.clear();common.requirements.clear();
        for(int rid:resourceIds())common.requirements.append(ResourceRequirement{rid});
        common.methods[id]=retained;
        QMap<int,Resource> pool;
        for(const auto &r:options_.resources)pool.insert(r.id,r);
        Activity resolved;
        try{
            resolved=effectiveActivity(common,id,pool);
        }catch(const std::exception &e){
            QMessageBox::warning(this,"无法转为普通任务",QString::fromUtf8(e.what()));return;
        }
        const auto parameters=usesProduction(resolved.production.mode)
            ?QString("小时产量 %1、效率 %2").arg(number(resolved.production.unitsPerCrewHour),number(resolved.production.efficiency))
            :QString("工期 %1 分钟").arg(resolved.durationMinutes);
        QString preview=QString("保留 %1 %2，%3，工种 %4。").arg(key(id),value(0),parameters,resolved.trade);
        if(!value(5).isEmpty())preview+=QString("将 %1 转为共同设备。").arg(value(5));
        if(QMessageBox::question(this,"转为普通任务",preview)!=QMessageBox::Yes)return;
        if(!value(1).isEmpty()){durationUnit_->setCurrentIndex(durationUnit_->findData(1));duration_->setValue(value(1).toInt());}
        if(!value(2).isEmpty()){period_->setCurrentIndex(0);productivity_->setText(value(2));}
        if(retained.efficiency){
            for(int digits=efficiency_->decimals();digits<=17;++digits){
                efficiency_->setDecimals(digits);
                efficiency_->setMinimum(std::min(0.0001,*retained.efficiency));
                efficiency_->setValue(*retained.efficiency);
                if(efficiency_->value()==*retained.efficiency)break;
            }
        }
        if(!value(4).isEmpty())trade_->setCurrentText(value(4));
        for(const auto &q:equipmentByMethod_.value(id))for(int i=0;i<resources_->count();++i){
            auto *item=resources_->item(i);
            if(item->data(Qt::UserRole).toInt()!=q.resourceId)continue;
            reqDemand_[q.resourceId]=number(q.demand);reqOccupancy_[q.resourceId]=q.occupancy;
            item->setCheckState(Qt::Checked);
        }
        materialized_=retained;
        methods_->setRowCount(0);expandedMethods_=false;
    }else methods_->removeRow(row);
    methodsChanged_=true;refreshMethods();
}
pf::text::Document TaskDialog::methodRecords(const QString &taskKey) const{
    using namespace pf::text;
    Document rows;
    auto append=[&](QString section,QString entity)->Record &{
        auto &r=rows.emplaceBack();r.at.section=section;r.at.entity=entity;
        r.fields["@id"]={{},entity,false};return r;
    };
    for(int i=0;i<methods_->rowCount();++i){
        int id=methodId(methods_,i);
        auto &r=append("EXECUTION_MODES",key(id));
        r.fields["task"]={{},taskKey,false};
        r.fields["name"]={{},methods_->item(i,0)->text(),true};
        QStringList fields{"","duration","productivity","efficiency","trade"};
        for(int j=1;j<=4;++j){
            auto value=methods_->item(i,j)->text().trimmed();
            if(!value.isEmpty())r.fields[fields[j]]={{},value+(j==1?"min":""),j==4};
        }
        for(const auto &q:equipmentByMethod_.value(id)){
            auto &binding=append("MODE_REQUIREMENTS",key(id));
            binding.fields["@resource"]={{},resourceKeys_.value(q.resourceId),false};
            binding.fields["demand"]={{},number(q.demand),false};
            binding.fields["occupancy"]={{},q.occupancy==OccupancyMode::ProductiveTime?"productive":"full",false};
        }
    }
    if(methods_->rowCount() && methodPolicy_->currentIndex()){
        auto &r=append("MODE_SELECTION",taskKey);
        r.fields["policy"]={{},methodPolicy_->currentIndex()==1?"prefer":"locked",false};
        r.fields["method"]={{},methodTarget_->currentData().toString(),false};
    }
    return rows;
}
