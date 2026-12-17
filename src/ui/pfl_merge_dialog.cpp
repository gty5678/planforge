#include "pfl_window_p.h"
#include "pfl_tools.h"
#include <QPlainTextEdit>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QVBoxLayout>
#include <QMessageBox>
namespace pf::ui {
void PflWindow::reviewMerge(const QByteArray &local,const text::ProjectDocument &external){
    const auto base=doc.savedBytes(),remote=external.bytes();
    const auto before=context();
    const auto serial=source->editGeneration();
    auto merged=text::mergeLines(base,local,remote);
    QDialog dialog(this);
    dialog.setWindowTitle("三方比较 · 应用后以此次外部版本为保存基线，尚不写盘");
    auto layout=new QVBoxLayout(&dialog);
    auto pages=new QTabWidget;
    layout->addWidget(pages);
    auto page=[&](QString name,QString value){
        auto view=new QPlainTextEdit(value);
        view->setReadOnly(true);
        pages->addTab(view,name);
        return view;
    };
    page("基线 → 本地",sourceDiff(base,local));
    page("基线 → 外部",sourceDiff(base,remote));
    page("当前有效工程",QString::fromUtf8(doc.bytes()));
    page("本地全文",QString::fromUtf8(local));
    page("外部全文",QString::fromUtf8(remote));
    auto seed=merged.value_or(local);
    auto draft=page("合并草稿",QString::fromUtf8(seed));
    draft->setReadOnly(false);
    pages->setCurrentWidget(draft);
    auto choice=new QComboBox;
    choice->addItems({merged?"采用合并草稿（请审查）":"有冲突或无法自动合并，请手动编辑本地草稿",
                      "采用本地全文","采用外部全文（放弃本地草稿）"});
    layout->addWidget(choice);
    if(!merged){
        auto resolve=new QPushButton("逐处选择冲突版本…");
        layout->addWidget(resolve);
        connect(draft->document(),&QTextDocument::modificationChanged,resolve,&QPushButton::setDisabled);
        connect(resolve,&QPushButton::clicked,&dialog,[&,resolve]{
            bool cancelled=false;
            auto choose=[&](int line,const QByteArray &ours,const QByteArray &theirs)->std::optional<QByteArray>{
                QMessageBox box(QMessageBox::Question,"冲突选择",QString("基线第 %1 行起，请核对两端内容").arg(line),
                                QMessageBox::Cancel,&dialog);
                box.setTextFormat(Qt::PlainText);
                box.setInformativeText("本地\n"+QString::fromUtf8(ours.left(400))+"\n外部\n"+QString::fromUtf8(theirs.left(400)));
                box.setDetailedText("本地\n"+QString::fromUtf8(ours)+"\n外部\n"+QString::fromUtf8(theirs));
                auto a=box.addButton("本处用本地",QMessageBox::ActionRole);
                auto b=box.addButton("本处用外部",QMessageBox::ActionRole);
                box.setDefaultButton(QMessageBox::Cancel);
                box.exec();
                if(box.clickedButton()==a)return ours;
                if(box.clickedButton()==b)return theirs;
                cancelled=true;return {};
            };
            merged=text::mergeLines(base,local,remote,choose);
            if(!merged){
                if(!cancelled)QMessageBox::information(&dialog,"手动合并","分区结构变化或差异超限，请参照全文编辑草稿");
                return;
            }
            seed=*merged;
            draft->setPlainText(QString::fromUtf8(seed));
            draft->document()->setModified(false);
            choice->setItemText(0,"采用逐处选择后的草稿（请审查）");
            choice->setCurrentIndex(0);pages->setCurrentWidget(draft);resolve->hide();
        });
    }
    layout->addWidget(new QLabel("手动编辑合并草稿会统一为 LF。应用将替换当前草稿，工程撤销恢复上次有效版本。"));
    auto buttons=new QDialogButtonBox(QDialogButtonBox::Apply|QDialogButtonBox::Cancel);
    layout->addWidget(buttons);
    connect(buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
    connect(buttons->button(QDialogButtonBox::Apply),&QPushButton::clicked,&dialog,[&]{
        if(context()!=before || serial!=source->editGeneration()){dialog.reject();return;}
        auto result=seed;
        if(choice->currentIndex()==1)result=local;
        else if(choice->currentIndex()==2)result=remote;
        else if(draft->document()->isModified()){
            result=draft->toPlainText().toUtf8();
            if(seed.startsWith("\xef\xbb\xbf"))result.prepend("\xef\xbb\xbf");
        }else if(!merged){QMessageBox::information(&dialog,"合并","请编辑草稿或明确选择一方");return;}
        if(ok(doc.mergeExternal(doc.revision(),remote,result))){
            source->sync(true);refresh();watch();dialog.accept();
        }else if(external.changedOnDisk()){dialog.reject();debounce.start();}
    });
    dialog.resize(920,640);
    dialog.exec();
}
}
