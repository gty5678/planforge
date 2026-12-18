#include "pfl_source_editor.h"
#include "pfl_tools.h"
#include <QComboBox>
#include <QLabel>
#include <QPlainTextEdit>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QJsonDocument>
#include <QLineEdit>
#include <QFile>
#include <QTextBlock>
#include <QDialog>
namespace pf::ui {
void SourceEditor::showHelp(bool examples){
    QDialog dialog(this);
    dialog.setWindowTitle("PFL v1 · 离线帮助与只读示例");
    auto layout=new QVBoxLayout(&dialog);
    auto topic=new QComboBox;
    auto search=new QLineEdit;
    search->setPlaceholderText("输入字段、规则或诊断代码，回车查找下一处");
    auto view=new QPlainTextEdit;
    view->setReadOnly(true);
    layout->addWidget(topic);layout->addWidget(search);layout->addWidget(view);
    auto read=[](QString path){QFile file(":/pfl/"+path);if(!file.open(QIODevice::ReadOnly))return file.errorString();return QString::fromUtf8(file.readAll());};
    auto schema=text::languageSchema()["sections"].toObject();
    QString help=read("docs/LANGUAGE_SPEC.md");
    help+="\nPFL100 检查分区、字段和引号\nPFL200 检查重复定义和单例键\nPFL300 核对前缀与定义\nPFL400 核对类型、范围和单位\nPFL500 按诊断检查跨记录约束\nPFL700 检查 UTF-8、大小和文件权限\n";
    for(auto s:schema.keys())help+="\n["+s+"]\n"+QString::fromUtf8(QJsonDocument(schema[s].toObject()).toJson());
    topic->addItem("语言规范与字段");
    topic->addItems({"README.md","minimal.pfl","02-dependencies.pfl","03-crew-leveling.pfl",
                     "04-site-constraints.pfl","05-concrete-pour.pfl","construction.pfl","native.pfl","coverage.pfl",
                     "progressive-03.pfl","progressive-04.pfl","progressive-05-refined.pfl","progressive-05.pfl","progressive-05-alt.pfl"});
    connect(topic,&QComboBox::currentIndexChanged,&dialog,[&](int i){
        view->setPlainText(i?read("examples/"+topic->currentText()):help);
    });
    view->setPlainText(help);
    auto find=[&]{
        if(!view->find(search->text())){view->moveCursor(QTextCursor::Start);view->find(search->text());}
    };
    connect(search,&QLineEdit::returnPressed,&dialog,find);
    for(auto b=editor->textCursor().block();b.isValid();b=b.previous()){
        auto line=b.text().section('#',0,0).trimmed();
        if(line.startsWith('[')){
            search->setText(line);
            view->moveCursor(QTextCursor::End);
            view->find(line,QTextDocument::FindBackward);
            break;
        }
    }
    if(auto issue=issues->currentItem()){
        search->setText(issue->text(0));
        view->moveCursor(QTextCursor::Start);find();
    }
    if(examples){search->clear();topic->setCurrentIndex(2);}
    dialog.resize(850,620);dialog.exec();
}

}
