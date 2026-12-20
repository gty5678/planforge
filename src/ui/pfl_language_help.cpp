#include <QDir>
#include "pfl_source_editor.h"
#include "pfl_tools.h"
#include <QPlainTextEdit>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QJsonDocument>
#include <QLineEdit>
#include <QFile>
#include <QTextBlock>
#include <QDialog>
namespace pf::ui {
void SourceEditor::showHelp(){
    QDialog dialog(this);
    dialog.setWindowTitle("PFL v1 · 离线帮助");
    auto layout=new QVBoxLayout(&dialog);
    auto search=new QLineEdit;
    search->setPlaceholderText("输入字段、规则或诊断代码，回车查找下一处");
    auto view=new QPlainTextEdit;
    view->setReadOnly(true);
    layout->addWidget(search);layout->addWidget(view);
    QFile spec(":/pfl/docs/LANGUAGE_SPEC.md");
    QString help=spec.open(QIODevice::ReadOnly)?QString::fromUtf8(spec.readAll()):spec.errorString();
    auto schema=text::languageSchema()["sections"].toObject();
    help+="\nPFL100 检查分区、字段和引号\nPFL200 检查重复定义和单例键\nPFL300 核对前缀与定义\nPFL400 核对类型、范围和单位\nPFL500 按诊断检查跨记录约束\nPFL700 检查 UTF-8、大小和文件权限\n";
    for(auto s:schema.keys())help+="\n["+s+"]\n"+QString::fromUtf8(QJsonDocument(schema[s].toObject()).toJson());
    QDir levels(":/pfl/levels");
    for(const auto &name:levels.entryList({"*.pfl"})){
        QFile file(levels.filePath(name));
        if(file.open(QIODevice::ReadOnly))help+="\n"+name+"\n"+QString::fromUtf8(file.readAll());
    }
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
    dialog.resize(850,620);dialog.exec();
}

}
