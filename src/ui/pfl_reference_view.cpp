#include "pfl_source_editor.h"
#include "pfl_tools.h"
#include <QComboBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QInputDialog>
#include <QMessageBox>
#include <QPushButton>
namespace pf::ui {
void SourceEditor::findReferences(){
    auto stamp=ticket();
    if(indexed!=stamp){symbols=text::references(tools->records(),&outgoing);indexed=stamp;}
    QDialog dialog(this);
    dialog.setWindowTitle("查找引用 · 双击定位");
    auto layout=new QVBoxLayout(&dialog);
    bool writable=!dirty() && !repairing && !stale() && !converted;
    layout->addWidget(new QLabel(writable?"显式源码与派生关系 · 归档结果为历史快照，不参与改名":"草稿索引可能不完整，请先应用有效源码再改名"));
    auto picker=new QComboBox;
    auto tree=new QTreeWidget;
    tree->setHeaderLabels({"位置","分区","实体","用途"});
    auto rename=new QPushButton("重命名实体编号…");
    layout->addWidget(picker);layout->addWidget(tree);layout->addWidget(rename);
    auto keys=symbols.keys();
    picker->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    picker->setMinimumContentsLength(24);
    QStringList entries;
    entries.reserve(keys.size());
    int selected=0;
    auto cursor=editor->textCursor();
    for(int i=0;i<keys.size();++i){
        auto key=keys[i];
        entries.append(key.first+" · "+key.second);
        for(auto &hit:symbols[key])if(hit.at.line==cursor.blockNumber()+1 &&
            hit.at.column<=cursor.positionInBlock()+1 && hit.at.column+hit.at.length>cursor.positionInBlock())selected=i;
    }
    picker->addItems(entries);
    auto render=[&](int i){
        tree->clear();
        rename->setEnabled(writable && i>=0 && keys[i].first!="TRADES");
        if(i<0)return;
        const auto key=keys[i];
        rename->setText(key.first=="TRADES"?"工种请使用工种管理器":"重命名实体编号…");
        for(auto &hit:symbols[key]){
            if(hit.definition)for(const auto &[target,ref]:outgoing.value(hit.at.line)){
                auto item=new QTreeWidgetItem(tree,{QString("%1:%2").arg(ref.at.line).arg(ref.at.column),
                    ref.at.section,ref.at.entity,ref.field+" → "+target.first+" "+target.second});
                item->setData(0,Qt::UserRole,ref.at.line);item->setData(1,Qt::UserRole,ref.at.column);
            }
            const auto &at=hit.at;
            QString kind=hit.definition?"定义":at.section=="PREVIOUS_PLAN"?"历史基准":"显式";
            auto item=new QTreeWidgetItem(tree,{QString("%1:%2").arg(at.line).arg(at.column),at.section,at.entity,kind+" "+hit.field});
            item->setData(0,Qt::UserRole,at.line);item->setData(1,Qt::UserRole,at.column);
        }
        if(writable && (key.first=="TASKS" || key.first=="EVENTS")){
            auto input=doc.snapshot();
            int id=key.second.mid(key.first=="TASKS"?1:2).toInt();
            for(auto &edge:input->model.dependencies)if((edge.predecessor==id || edge.successor==id) &&
                (edge.templateRelationId || edge.workTemplateStepRelationId)){
                auto rule=edge.templateRelationId?"PROCESS_LINKS":"STEP_LINKS";
                auto num=edge.templateRelationId.value_or(edge.workTemplateStepRelationId.value_or(0));
                auto hits=symbols.value({rule,QString::number(num)});
                if(hits.size()!=1)continue;
                auto at=hits.first().at;
                auto item=new QTreeWidgetItem(tree,{QString("%1:%2").arg(at.line).arg(at.column),rule,at.entity,
                    QString("派生 %1 → %2").arg(edge.predecessor).arg(edge.successor)});
                item->setData(0,Qt::UserRole,at.line);item->setData(1,Qt::UserRole,at.column);
            }
        }
        for(int j=0;j<3;++j)tree->resizeColumnToContents(j);
    };
    picker->setCurrentIndex(selected);render(picker->currentIndex());
    connect(picker,&QComboBox::currentIndexChanged,&dialog,render);
    connect(tree,&QTreeWidget::itemDoubleClicked,&dialog,[&](auto item,int){
        if(stamp==ticket() && !stale())tools->jump(item->data(0,Qt::UserRole).toInt(),item->data(1,Qt::UserRole).toInt());
        dialog.accept();
    });
    connect(rename,&QPushButton::clicked,&dialog,[&]{
        auto key=keys[picker->currentIndex()];
        auto next=QInputDialog::getText(&dialog,"重命名","新编号（保留前缀）",QLineEdit::Normal,key.second);
        if(next.isEmpty() || stamp!=ticket() || stale())return;
        auto copy=doc;
        auto errors=copy.renameSymbol(revision,key,next);
        if(!errors.empty()){QMessageBox::warning(&dialog,"无法改名",errors.first().message);return;}
        QMessageBox box(QMessageBox::Question,"重命名预览",
            QString("%1 → %2，定义及 %3 处显式引用。同步修改工程内基准，归档不变。v1 编号无法保证历史身份，排序和排程可能改变。")
            .arg(key.second,next).arg(symbols[key].size()-1),QMessageBox::Ok|QMessageBox::Cancel,&dialog);
        previewDiff(box,doc.bytes(),copy.bytes());
        if(box.exec()!=QMessageBox::Ok || stamp!=ticket() || stale())return;
        acceptPreview(&dialog,doc,std::move(copy));
        dialog.accept();sync();if(renamed)renamed();
    });
    dialog.resize(740,480);dialog.exec();
}
}
