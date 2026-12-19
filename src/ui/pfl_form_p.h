#pragma once
#include "pfl_forms.h"
#include "editing_depth.h"
#include "disclosure_rules.h"
#include <QCalendarWidget>
#include <QCheckBox>
#include <QTextCharFormat>
#include <QColorDialog>
#include <QComboBox>
#include <QCompleter>
#include <QDateTimeEdit>
#include <QTimeZone>
#include <QDialog>
#include <QDialogButtonBox>
#include "form_layout.h"
#include <QFileDialog>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTableWidget>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace pf::ui {
using namespace text;
namespace forms {
using Change=ProjectDocument::Change;
void calendarDialog(QWidget *,ProjectDocument &,QString,QWidget *,std::function<bool(QVector<Change> &)>,QDate focusDate=QDate());
inline bool checked(QWidget *parent,const QVector<Diagnostic> &errors){
    if(errors.empty())return true;
    QMessageBox::warning(parent,"无法提交",errors.first().message);
    return false;
}
inline QString value(const Record &r,QString key){return r.fields.value(key).value;}
inline void put(Record &r,QString key,QString v,bool quoted=false){
    if(value(r,key)==v)return;
    if(v.isEmpty())r.fields.remove(key);
    else r.fields[key]={{},v,quoted};
}
inline QString displayValue(QString token){
    static const QMap<QString,QString> labels{
            {"stable","保持原计划"},{"earliest","尽早完工"},{"continuity","减少班组切换"},
            {"delay","顺延"},{"allow_overload","允许超载"},{"crew","班组"},{"equipment","设备"},
            {"access","通道"},{"workface","作业面"},{"inspector","检查人员"},{"resource","其他资源"},
            {"Mon,Tue,Wed,Thu,Fri","周一至周五"},{"Mon,Tue,Wed,Thu,Fri,Sat,Sun","每天"},
            {"calendar_day","自然日"},{"workday","工作日"},{"process","工序"},{"inspection","检查"},
            {"logistics","物流"},{"material","材料"},{"drawing","图纸"},{"handover","移交"},{"legal","手续"},
            {"unknown","未知"},{"not_started","未开始"},{"in_progress","施工中"},{"suspended","暂停"},
            {"completed","已完成"},{"cancelled","已取消"},{"pending","待发生"},{"expected","预计"},
            {"received","已到货"},{"fixed","固定工期"},{"quantity","工程量驱动"},{"physical","物理时间"},{"estimate","独立估算"},
            {"productive","工作区间"},{"start","开始阶段"},{"finish","结束阶段"},{"full","全程"},
            {"until_release","直到释放"},{"true","是"},{"false","否"},{"","未设置"},
            {"working","工作日历"},{"elapsed","自然连续"},{"work","施工"},{"wait","等待"},
            {"milestone","里程碑"},{"execution","执行"},{"prerequisite","先决条件"},{"postcondition","后置条件"},
            {"output","产出"},{"derived","推导"},{"planned","预计"},{"occurred","已发生"},
            {"two_way","双向"},{"forward","单向"},{"junction","交叉点"},{"entrance","入口"},
            {"loading","装卸点"},{"elevator","电梯"},{"stair","楼梯"},{"manual","手工"},{"route_template","路线生成"},{"workface_flow","作业面流水"},
            {"handed_over","已移交"},{"accessible","可通行"},{"restricted","受限"},{"protected","受保护"},
            {"closed","关闭"},{"accepted","已验收"},{"process_template","工序生成"},{"work_template","步骤生成"}
        };
    return labels.value(token,token);
}
inline QStringList spatialCells(const Record &r){
    for(auto key:QStringList{"handed_over","accessible","restricted","protected","closed","accepted"})
        if(r.fields.contains(key))return {displayValue(key),displayValue(value(r,key))};
    return {"未记录","—"};
}
class Form:public QDialog {
    QFormLayout *fields=new QFormLayout;
    QVector<std::function<void()>> collect;
    QMap<QWidget *,QWidget *> rowWidgets;
    QMap<QWidget *,std::function<bool()>> applicable;
    QHash<QWidget *,bool> rowState;
    bool active(QWidget *w) const {
        if(!w)return false;
        auto *target=rowWidgets.value(w,w);
        if(rowState.value(w,true)==false || rowState.value(target,true)==false)return false;
        auto it=applicable.constFind(w);
        if(it!=applicable.cend() && !it.value())return false;
        auto rowIt=applicable.constFind(target);
        return rowIt==applicable.cend() || rowIt.value()();
    }
public:
    // Optional hook run before each collection pass. Dialog editors use it to
    // rebuild the candidate from the seed captured at the start of this edit.
    std::function<void()> prepareCandidate;
    Form(QWidget *parent,QString title):QDialog(parent){
        setWindowTitle(title);
        auto *layout=new QVBoxLayout(this);
        auto *scroll=new QScrollArea;
        auto *page=new QWidget;
        configurePlanforgeForm(*fields);
        page->setLayout(fields);
        scroll->setWidgetResizable(true);
        scroll->setWidget(page);
        layout->addWidget(scroll);
        auto *buttons=new QDialogButtonBox(QDialogButtonBox::Ok|QDialogButtonBox::Cancel);
        buttons->button(QDialogButtonBox::Ok)->setText("确定");
        buttons->button(QDialogButtonBox::Cancel)->setText("取消");
        layout->addWidget(buttons);
        connect(buttons,&QDialogButtonBox::accepted,this,&QDialog::accept);
        connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
        resize(680,590);
    }
    void row(QString label,QWidget *widget){fields->addRow(label,widget);}
    void rawRow(QString label,QWidget *widget){row(label,widget);rowWidgets[widget]=widget;}
    bool isActive(QWidget *w) const{return active(w);}
    void setApplicable(QWidget *widget,std::function<bool()> predicate){
        if(!widget)return;
        applicable.insert(widget,predicate);
        if(auto *other=rowWidgets.value(widget,nullptr); other && other!=widget)
            applicable.insert(other,std::move(predicate));
    }
    void setRowVisible(QWidget *widget,bool visible){
        if(!widget)return;
        auto *target=rowWidgets.value(widget,widget);
        rowState[widget]=visible;
        rowState[target]=visible;
        fields->setRowVisible(target,visible);
        target->setVisible(visible);
    }
    void setRowLabel(QWidget *widget,const QString &text){
        auto *label=fields->labelForField(rowWidgets.value(widget,widget));
        if(auto *qlabel=qobject_cast<QLabel *>(label))qlabel->setText(text);
    }
    void addCollector(std::function<void()> collector){collect.append(std::move(collector));}
    QFormLayout *rowLayout() const{return fields;}
    QDateTimeEdit *dateTime(Record &r,QString key,QString label,bool optional=true){
        auto *edit=new QDateTimeEdit;
        edit->setObjectName(key);
        edit->setCalendarPopup(true);
        edit->setDisplayFormat("yyyy-MM-dd HH:mm:ss");
        const auto raw=value(r,key);
        edit->setTimeZone(QTimeZone::UTC);
        auto initial=QDateTime::fromString(raw+"Z",Qt::ISODateWithMs);
        if(!initial.isValid())initial=pf::civil(QDate::currentDate(),QTime(8,0));
        edit->setDateTime(initial);
        QCheckBox *enable=nullptr;
        QWidget *panel=edit;
        const bool checked=!raw.isEmpty();
        if(optional){
            panel=new QWidget;
            auto *rowLayout=new QHBoxLayout(panel);
            rowLayout->setContentsMargins(0,0,0,0);
            enable=new QCheckBox("记录");
            enable->setObjectName(key+"Enabled");
            enable->setChecked(checked);
            edit->setEnabled(checked);
            QObject::connect(enable,&QCheckBox::toggled,edit,&QWidget::setEnabled);
            rowLayout->addWidget(enable);
            rowLayout->addWidget(edit,1);
        }
        row(label,panel);
        rowWidgets[edit]=panel;
        if(enable)rowWidgets[enable]=panel;
        collect.append([this,edit,panel,enable,optional,key,label,checked,initial,&r]{
            if(!active(edit) && !active(panel))return;
            bool record=!optional || enable->isChecked();
            QString v;
            if(record){
                auto dt=edit->dateTime();
                if(checked && dt==initial)return;
                v=text::timestamp(pf::civil(dt.date(),dt.time()));
            }
            if(value(r,key)!=v)put(r,key,v);
        });
        return edit;
    }
    QLineEdit *line(Record &r,QString key,QString label,bool quoted=false,QString hint={}){
        auto *w=new QLineEdit;
        w->setMaxLength(text::maxBytes);
        w->setText(value(r,key));
        w->setObjectName(key);
        w->setPlaceholderText(hint);
        row(label,w);
        rowWidgets[w]=w;
        collect.append([this,w,key,quoted,&r]{
            if(!active(w))return;
            if(w->isModified() || w->text()!=value(r,key))put(r,key,w->text(),quoted);
        });
        return w;
    }
    void choice(Record &r,QString key,QString label,QStringList options,QString fallback={}){
        auto *box=new QComboBox;
        box->setObjectName(key);
        auto initial=r.fields.contains(key)?value(r,key):fallback;
        if(!options.contains(initial))options.prepend(initial);
        for(const auto &option:options)box->addItem(displayValue(option),option);
        box->setCurrentIndex(options.indexOf(initial));
        row(label,box);
        rowWidgets[box]=box;
        collect.append([this,box,key,initial,&r]{
            if(!active(box))return;
            if(box->currentIndex()<0)return;
            const auto current=box->currentData().toString();
            if(current.isEmpty())return;
            if(current!=initial)put(r,key,current);
        });
    }
    struct ControlledChoice {
        QComboBox *box=nullptr;
        QLabel *summary=nullptr;
        QPushButton *detailsButton=nullptr;
        QLabel *details=nullptr;
        QLabel *hint=nullptr;
    };
    // Controlled selector: raw value, selectable options and read-only summary are
    // tracked separately. Hidden options are absent from the model; disabled
    // options stay selectable-by-sight (greyed) with a readable reason. A stored
    // value that is not in the visible option set is preserved untouched and
    // shown as a read-only summary with on-demand details.
    ControlledChoice controlledChoice(Record &r,QString key,QString label,
            const QVector<QPair<QString,OptionDecision>> &options,const QString &fallback={},
            std::function<QString(const QString &)> summaryText={},
            std::function<QString(const QString &)> detailsText={}){
        ControlledChoice result;
        auto *box=new QComboBox;
        box->setObjectName(key);
        result.box=box;
        const bool present=r.fields.contains(key);
        const QString initial=present?value(r,key):fallback;
        QString initialState="hidden";
        QStringList disabledReasons;
        for(const auto &[option,decision]:options){
            if(decision.state==OptionState::Hidden)continue;
            box->addItem(displayValue(option),option);
            const int index=box->count()-1;
            if(!decision.enabled()){
                if(auto *model=qobject_cast<QStandardItemModel *>(box->model()))
                    if(auto *item=model->item(index))item->setFlags(item->flags()&~Qt::ItemIsEnabled);
                box->setItemData(index,decision.reason,Qt::ToolTipRole);
                const QString line=displayValue(option)+"："+decision.reason;
                if(!disabledReasons.contains(line))disabledReasons<<line;
                if(option==initial)initialState="disabled";
            }else if(option==initial){
                initialState="enabled";
            }
        }
        int currentIndex=-1;
        if(initialState=="enabled" || initialState=="disabled")currentIndex=box->findData(initial);
        if(currentIndex<0){
            box->setPlaceholderText(initial.isEmpty()?QStringLiteral("未设置"):
                (summaryText?summaryText(initial):displayValue(initial)));
        }
        box->setCurrentIndex(currentIndex);
        row(label,box);
        rowWidgets[box]=box;
        auto *summaryPanel=new QWidget;
        auto *summaryLayout=new QHBoxLayout(summaryPanel);
        summaryLayout->setContentsMargins(0,0,0,0);
        auto *summaryLabel=new QLabel;summaryLabel->setObjectName(key+"Summary");
        summaryLabel->setTextFormat(Qt::PlainText);summaryLabel->setWordWrap(true);
        auto *detailsButton=new QPushButton("查看详情");
        detailsButton->setObjectName(key+"SummaryDetails");
        detailsButton->setAutoDefault(false);detailsButton->setCheckable(true);
        summaryLayout->addWidget(summaryLabel,1);summaryLayout->addWidget(detailsButton);
        auto *detailsLabel=new QLabel;detailsLabel->setObjectName(key+"Details");
        detailsLabel->setTextFormat(Qt::PlainText);detailsLabel->setWordWrap(true);
        auto *hintLabel=new QLabel;hintLabel->setObjectName(key+"Hint");
        hintLabel->setTextFormat(Qt::PlainText);hintLabel->setWordWrap(true);
        row("",summaryPanel);row("",detailsLabel);row("",hintLabel);
        rowWidgets[summaryPanel]=summaryPanel;rowWidgets[detailsLabel]=detailsLabel;rowWidgets[hintLabel]=hintLabel;
        result.summary=summaryLabel;result.detailsButton=detailsButton;result.details=detailsLabel;result.hint=hintLabel;
        const bool hiddenStored=!initial.isEmpty() && initialState=="hidden";
        if(hiddenStored){
            box->setEnabled(false);
            box->setToolTip(QStringLiteral("当前编辑深度不提供该选项；原值保留为只读摘要。"));
        }
        const QString summaryValue=summaryText?summaryText(initial):displayValue(initial);
        summaryLabel->setText(hiddenStored?summaryValue+"　[查看详情]":QString());
        setRowVisible(summaryPanel,hiddenStored);
        detailsLabel->setText(hiddenStored?(detailsText?detailsText(initial):summaryValue):QString());
        setRowVisible(detailsLabel,false);
        QObject::connect(detailsButton,&QPushButton::clicked,this,[detailsLabel](bool on){
            detailsLabel->setVisible(on&&!detailsLabel->text().isEmpty());
        });
        if(!disabledReasons.isEmpty()){
            hintLabel->setText(disabledReasons.join("；"));
            hintLabel->setAccessibleName(disabledReasons.join("；"));
            box->setAccessibleDescription(disabledReasons.join("；"));
        }
        setRowVisible(hintLabel,!disabledReasons.isEmpty());
        collect.append([this,box,key,initial,&r,hiddenStored]{
            if(!active(box))return;
            if(hiddenStored)return; // read-only summary preserves the raw value
            if(box->currentIndex()<0)return;
            const auto current=box->currentData().toString();
            if(current.isEmpty())return;
            if(current!=initial)put(r,key,current);
        });
        return result;
    }
    QCheckBox *flag(Record &r,QString key,QString label,bool fallback=false){
        auto *box=new QCheckBox;
        box->setObjectName(key);
        bool initial=r.fields.contains(key)?value(r,key)=="true":fallback;
        box->setChecked(initial);
        row(label,box);
        rowWidgets[box]=box;
        collect.append([this,box,key,initial,&r]{
            if(!active(box))return;
            if(box->isChecked()!=initial)put(r,key,box->isChecked()?"true":"false");
        });
        return box;
    }
    QComboBox *reference(Record &r,QString key,QString label,const Document &source,QStringList sections){
        auto *box=new QComboBox;
        box->setObjectName(key);
        box->setEditable(true);
        box->setInsertPolicy(QComboBox::NoInsert);
        box->completer()->setFilterMode(Qt::MatchContains);
        box->addItem("—",QString());
        for(const auto &item:source)if(sections.contains(item.at.section))
            box->addItem(item.at.entity+"  "+value(item,"name"),item.at.entity);
        const auto current=value(r,key);
        if(!current.isEmpty() && box->findData(current)<0)box->addItem(current+"（未登记）",current);
        box->setCurrentIndex(std::max(0,box->findData(current)));
        row(label,box);
        rowWidgets[box]=box;
        collect.append([this,box,key,&r]{
            if(!active(box))return;
            auto i=box->findText(box->currentText());
            if(i>=0)put(r,key,box->itemData(i).toString());
            else put(r,key,box->currentText());
        });
        return box;
    }
    void readFields(){if(prepareCandidate)prepareCandidate();for(auto &f:collect)f();}
    bool submit(){
        if(exec()!=Accepted)return false;
        if(auto *ok=findChild<QDialogButtonBox *>()->button(QDialogButtonBox::Ok);ok && !ok->isEnabled())return false;
        readFields();
        return true;
    }
};
inline const QMap<QString,QString> titles{
    {"TRADES","工种管理"},{"RESOURCES","施工资源"},{"PROCESSES","工序库"},{"WORK_STEPS","模板步骤"},
    {"PROCESS_LINKS","工序衔接"},{"STEP_LINKS","步骤关系"},{"DEPENDENCIES","任务依赖关系 · 完成后开始（FS）"},
    {"PATH_NODES","路径节点"},{"PATH_SEGMENTS","通行路段"},{"ROUTES","运输路线"},{"ROUTE_STEPS","路线步骤"},
    {"ACTUALS","施工实绩"},{"ACTUAL_WORK","实际工作区间"},{"ACTUAL_OCCUPANCY","实际占用"},
    {"REQUIREMENTS","资源需求"},{"MATERIALS","材料库存"},{"MATERIAL_DEMANDS","材料需求"},
    {"DELIVERIES","到货"},{"ACTUAL_CONSUMPTION","实际消耗"},{"SPACE_STATE","空间状态"},
    {"SPACE_EFFECTS","完成效果"},{"SPACE_CONDITIONS","空间前提"}
};
inline QStringList resourceReferences(const ProjectDocument &doc,const QString &id){
    QStringList refs;
    for(const auto &r:doc.records())if(r.at.section!="RESOURCES")
        for(const auto &field:r.fields)if(!field.quoted && field.value==id)
            refs<<r.at.section+" "+r.at.entity;
    return refs;
}
inline bool confirmDisable(QWidget *parent,const ProjectDocument &doc,const QString &id){
    return QMessageBox::question(parent,"停用资源","停用 "+id+" 可能使任务无法排程。确认继续？\n"+
        resourceReferences(doc,id).join("\n"),QMessageBox::Yes|QMessageBox::Cancel,QMessageBox::Cancel)==QMessageBox::Yes;
}
void removeTemplate(QDialog &,ProjectDocument &,const Record &);
bool confirmExecution(QWidget *,const ProjectDocument &,const ProjectDocument &);
bool submitRecords(QWidget *,ProjectDocument &,quint64,QVector<Change>,bool *retryable=nullptr);
void editBusiness(QWidget *,ProjectDocument &,QString,std::optional<Record>,QVector<Change> *batch=nullptr,QString owner={},bool incoming=false,bool readOnly=false,bool receive=false,const BusinessContext &context={});
void batchSite(QWidget *,ProjectDocument &,QString,const BusinessContext &context={});
void shareEquipment(QWidget *,ProjectDocument &,int,Features features=presetFeatures(EditingDepth::L5));
void refineTask(QWidget *,ProjectDocument &,int,Features features=presetFeatures(EditingDepth::L5));
void orderedLinks(QWidget *,ProjectDocument &,const QVector<int> &,bool);
void batchLinks(QWidget *,ProjectDocument &,bool);
void sequenceDialog(QWidget *,ProjectDocument &);
}
}
