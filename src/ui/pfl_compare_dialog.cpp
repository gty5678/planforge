#include "pfl_compare_dialog.h"
#include <QFileDialog>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTabWidget>
#include <QThread>
#include <memory>
#include <QVBoxLayout>

namespace pf::ui {
namespace {
const QMap<QString,QString> labels{
    {"feasible","完整可排"},{"partial","部分可排"},{"infeasible","不可行"},{"invalid","无有效方案"},
    {"diagnostic","诊断方案"},{"scope_changed","任务范围或类型不同"},{"facts_changed","现场事实不同，不能归因于优化"},
    {"data_date_changed","数据日期不同"},{"calendar_changed","工作日历不同"},{"start_changed","工程起点不同"},
    {"missing_complete_finish","缺少完整完工时间"},{"comparison_limited","整体比较受限"},
    {"not_applicable","不适用"},{"location_basis_changed","作业面代理口径不同"},{"deadline_changed","截止日期不同"},
    {"baseline_changed","基准计划不同"},{"earliest","最早完工"},{"stable","稳定性"},{"continuity","连续性"}
};
QString display(QJsonValue v,bool duration=false){
    if(v.isUndefined())return "该版本未提供";
    if(v.isNull())return "不适用";
    if(duration){
        auto ms=v.toInteger();
        if(ms==0)return "0";
        for(auto [unit,n]:{qMakePair("小时",3600000),qMakePair("分钟",60000),qMakePair("秒",1000)})
            if(ms%n==0)return QString::number(ms/n)+" "+unit;
        return QString::number(ms)+" 毫秒";
    }
    auto s=v.toVariant().toString();
    return labels.value(s,s);
}
class Changes final:public QAbstractTableModel {
    QStringList columns;
    QList<QStringList> rows;
public:
    Changes(QStringList cols,QList<QStringList> values,QObject *parent)
        :QAbstractTableModel(parent),columns(std::move(cols)),rows(std::move(values)){}
    int rowCount(const QModelIndex &parent) const override{return parent.isValid()?0:int(rows.size());}
    int columnCount(const QModelIndex &parent) const override{return parent.isValid()?0:int(columns.size());}
    QVariant headerData(int section,Qt::Orientation o,int role) const override{
        if(role==Qt::DisplayRole && o==Qt::Horizontal)return columns.value(section);
        return QAbstractTableModel::headerData(section,o,role);
    }
    QVariant data(const QModelIndex &index,int role) const override{
        if(!index.isValid() || (role!=Qt::DisplayRole && role!=Qt::ToolTipRole))return {};
        auto &cell=rows.at(index.row()).at(index.column());
        return role==Qt::DisplayRole?cell.left(256):cell.left(2048);
    }
    QString detail(int row) const {return rows.at(row).join("\n\n");}
};
class Progress final:public QDialog {
public:
    using QDialog::QDialog;
    QThread *worker=nullptr;
    bool cancelled=false;
    void reject() override{
        cancelled=true;
        if(worker)worker->requestInterruption();
        setWindowTitle("正在取消比较…");
    }
};
void showReport(QWidget *parent,const ComparisonReport &report,QString source,QString file){
    const auto &data=report.data;
    auto a=data["baseline"],b=data["alternative"],x=a["objectives"],y=b["objectives"];
    QDialog dialog(parent);
    dialog.setWindowTitle("只读方案比较 · 外部减当前");
    auto layout=new QVBoxLayout(&dialog);
    auto label=[&](QString value){
        auto text=new QLabel;
        text->setTextFormat(Qt::PlainText);text->setWordWrap(true);
        text->setTextInteractionFlags(Qt::TextSelectableByMouse);
        text->setText(value);layout->addWidget(text);
    };
    auto summary=[](QString name,QJsonValue side){
        auto obj=side["objectives"];
        return QString("%1 · %2 · 完工 %3 · 已排 %4 / 待排 %5").arg(name,display(side["status"]),
            display(obj["forecast_finish"]),display(obj["scheduled"]),display(obj["pending"]));
    };
    label(summary("当前有效工程",a)+"\n"+summary("外部方案",b));
    label("保留 ID · "+(data["retained"].isArray()?data["retained"].toVariant().toStringList().join("、").left(240):QString("该版本未提供")));
    QStringList limits;
    for(auto limit:data["comparison_limits"].toArray())limits<<display(limit);
    if(!data["warning"].toString().isEmpty())limits<<data["warning"].toString();
    auto delta=limits.isEmpty()?data["finish_delta_ms"]:QJsonValue();
    label("完工差值（外部减当前，自然时间，正值较晚） "+(delta.isDouble()?display(delta,true):QString("不可比较"))+"   "+limits.join(" · "));
    label("假设变化不证明因果。仅使用已应用内容。PFL v1 同号不保证同一身份。\n当前 "+source+"  SHA-256 "+report.baseHash+
          "\n外部 "+file+"  SHA-256 "+report.otherHash);
    auto pages=new QTabWidget;
    layout->addWidget(pages);
    auto table=new QTableWidget(0,5);
    table->setObjectName("comparisonMetrics");
    pages->addTab(table,"指标与限制");
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setHorizontalHeaderLabels({"指标","当前方案","外部方案","差值","限制或备注"});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    auto row=[&](QString key,QString title,QString left,QString right,QString diff,QString note){
        int i=table->rowCount(),j=0;table->insertRow(i);
        for(auto value:{title,left,right,diff,note}){
            auto item=new QTableWidgetItem(value);
            item->setData(Qt::UserRole,key);item->setToolTip(value);
            table->setItem(i,j++,item);
        }
    };
    auto metric=[&](QString key,QString title,QString note={}){
        auto d=key=="forecast_finish"?delta:data["objective_deltas"][key];
        auto limit=data["objective_limits"][key];
        bool ms=key.endsWith("_ms");
        if(limit.isString())note=display(limit);
        else if(!d.isDouble() && !limits.empty())note=limits.join(" · ");
        row(key,title,display(x[key],ms),display(y[key],ms),
            limits.isEmpty() && !limit.isString() && d.isDouble()?display(d,ms || key=="forecast_finish"):"不可比较",note);
    };
    metric("forecast_finish","预计完工","自然时间");metric("scheduled","已排任务");metric("pending","待排任务");
    metric("pending_penalty","待排优先级合计");metric("start_deviation_ms","开工偏差合计","自然时间");
    metric("finish_deviation_ms","完工偏差合计","自然时间");metric("crew_changes","基准班组变化");
    metric("switches","班组切换");metric("crew_idle_ms","班组空闲","可用工作时间");metric("late_days","延期天数","自然日");
    auto setting=[&](QString key,QString title){
        row(key,title,display(a["search"][key],key=="timeout_ms"),display(b["search"][key],key=="timeout_ms"),"—","求解设置");
    };
    setting("requested","目标");setting("strategy","实际策略");setting("max_candidates","候选上限");
    setting("max_iterations","迭代上限");setting("repair_depth","修复深度");setting("horizon_days","搜索天数");
    setting("timeout_ms","搜索时限");
    auto changes=[&](QString title,QStringList headers,const QList<QStringList> &rows){
        auto view=new QTableView;
        auto model=new Changes(headers,rows,view);
        view->setModel(model);view->setWordWrap(false);
        view->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
        pages->addTab(view,title+QString(" (%1)").arg(rows.size()));
        QObject::connect(view,&QTableView::doubleClicked,&dialog,[&,model,isTask=title=="任务变化"](QModelIndex index){
            QDialog detail(&dialog);
            QString content=model->detail(index.row());
            if(isTask){
                auto id=index.siblingAtColumn(0).data().toString();
                content+="\n\n"+report.inputLines.value(id).join("\n");
                for(const auto &change:report.tasks)if(change.first()==id && change.at(1)=="绑定证据" && index.siblingAtColumn(1).data()!="绑定证据")
                    content+="\n\n"+change.join("\n");
            }
            auto body=new QPlainTextEdit(content);
            body->setReadOnly(true);(new QVBoxLayout(&detail))->addWidget(body);
            detail.resize(720,420);detail.exec();
        });
    };
    changes("任务变化",{"任务","变化项","当前","外部"},report.tasks);
    changes("现场事实",{"类别","对象","当前","外部"},report.facts);
    changes("计划假设",{"分区","记录数变化","记录内容"},report.assumptions);
    auto diff=new QPlainTextEdit(report.diff);diff->setReadOnly(true);pages->addTab(diff,"输入差异");
    auto raw=new QPlainTextEdit;
    raw->setReadOnly(true);raw->setLineWrapMode(QPlainTextEdit::NoWrap);
    pages->addTab(raw,"CLI JSON");
    constexpr int chunk=256*1024;
    auto next=new QPushButton("下一段 JSON");
    layout->addWidget(next);next->hide();
    qsizetype offset=0;
    auto load=[&]{
        auto end=qMin(offset+chunk,report.raw.size());
        while(end<report.raw.size() && (report.raw[end]&0xc0)==0x80)++end;
        raw->setPlainText(QString::fromUtf8(report.raw.mid(offset,end-offset)));
        offset=end;next->setVisible(end<report.raw.size());
    };
    QObject::connect(next,&QPushButton::clicked,&dialog,load);
    QObject::connect(pages,&QTabWidget::currentChanged,&dialog,[&]{
        next->hide();
        if(pages->currentWidget()==raw){offset=0;load();}
    });
    table->resizeRowsToContents();
    table->horizontalHeader()->setMinimumSectionSize(130);
    dialog.resize(1100,760);dialog.exec();
}
}
void compareProject(QWidget *parent,const text::ProjectDocument &doc,QString file,CliOptions options){
    auto rev=doc.revision();
    const auto base=doc.bytes();
    auto source=doc.filePath();
    auto stale=[&]{return rev!=doc.revision() || source!=doc.filePath() || base!=doc.bytes();};
    if(file.isEmpty())file=QFileDialog::getOpenFileName(parent,"与当前有效工程比较",{},"PFL (*.pfl)");
    if(file.isEmpty() || stale())return;
    Progress wait(parent);
    wait.setWindowTitle("正在比较两个输入快照…");
    auto cancel=new QPushButton("取消");
    (new QVBoxLayout(&wait))->addWidget(cancel);
    QObject::connect(cancel,&QPushButton::clicked,&wait,&Progress::reject);
    ComparisonReport report;
    QString error;
    std::unique_ptr<QThread> worker(QThread::create([&]{
        try{report=compareSnapshots(base,file,options);}
        catch(const std::exception &e){error=QString::fromUtf8(e.what());}
        catch(...){error="无法读取比较结果";}
    }));
    wait.worker=worker.get();
    QObject::connect(worker.get(),&QThread::finished,&wait,&QDialog::accept,Qt::QueuedConnection);
    worker->start();
    auto accepted=wait.exec()==QDialog::Accepted;
    if(!accepted)worker->requestInterruption();
    worker->wait();
    if(!accepted || wait.cancelled || stale())return;
    if(!error.isEmpty()){
        QMessageBox warning(QMessageBox::Warning,"比较失败",error,QMessageBox::Ok,parent);
        warning.setTextFormat(Qt::PlainText);
        warning.exec();return;
    }
    if(!report.data.isEmpty())showReport(parent,report,source,file);
}
}
