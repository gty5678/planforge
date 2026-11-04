#pragma once
#include "appearance.h"
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QPushButton>
#include <QTableWidget>
#include <functional>
#include <optional>

namespace ui {
inline QString relationLabel(const QString &code) {
    const QMap<QString,QString> labels{{"FS","完成 → 开始（FS）"},{"SS","开始 → 开始（SS）"},{"FF","完成 → 完成（FF）"},{"SF","开始 → 完成（SF）"}};
    return labels.value(code,code);
}
inline QString categoryLabel(const QString &code) {
    const QMap<QString,QString> labels{{"process","工艺"},{"material","材料"},{"drawing","图纸"},{"inspection","验收"},{"handover","移交"},{"legal","手续 / 法规"},{"logistics","物流"}};
    return labels.value(code,code);
}
inline QTableWidget *table(const QStringList &headers,const QString &name) {
    auto *t=new QTableWidget;
    t->setObjectName(name);t->setColumnCount(headers.size());t->setHorizontalHeaderLabels(headers);
    t->setSelectionBehavior(QAbstractItemView::SelectRows);t->setSelectionMode(QAbstractItemView::SingleSelection);
    t->setEditTriggers(QAbstractItemView::NoEditTriggers);t->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);t->horizontalHeader()->setStretchLastSection(true);
    return t;
}
inline void row(QTableWidget *table,int row,int id,const QStringList &values) {
    for(int col=0;col<values.size();++col)table->setItem(row,col,new QTableWidgetItem(values[col]));
    table->item(row,0)->setData(Qt::UserRole,id);
}
inline std::optional<int> selected(QTableWidget *table) {
    int row=table->currentRow();return row<0 || !table->item(row,0)?std::nullopt:std::optional<int>(table->item(row,0)->data(Qt::UserRole).toInt());
}
inline void select(QTableWidget *table,int id) {
    for(int row=0;row<table->rowCount();++row)if(table->item(row,0)->data(Qt::UserRole).toInt()==id){table->selectRow(row);return;}
}
inline QPushButton *button(QHBoxLayout *layout,const QString &label,const QString &name,QObject *context,std::function<void()> callback) {
    auto *button=new QPushButton(label);button->setObjectName(name);button->setProperty("primary",name.startsWith("add") || name.startsWith("instantiate") || name=="createTransport");layout->addWidget(button);
    QObject::connect(button,&QPushButton::clicked,context,std::move(callback));return button;
}
inline void warn(QWidget *parent,const std::exception &error){QMessageBox::warning(parent,"操作失败",QString::fromUtf8(error.what()));}
class Form:public QDialog {
public:
    explicit Form(const QString &title,QWidget *parent):QDialog(parent),form(new QFormLayout(this)){setWindowTitle(title);setMinimumWidth(500);setStyleSheet(pythonApplicationStyle());}
    QFormLayout *form;
    void save(std::function<void()> operation) {
        auto *buttons=new QDialogButtonBox(QDialogButtonBox::Save|QDialogButtonBox::Cancel);
        buttons->button(QDialogButtonBox::Save)->setText("保存");buttons->button(QDialogButtonBox::Save)->setObjectName("saveRecord");buttons->button(QDialogButtonBox::Cancel)->setText("取消");form->addRow(buttons);
        QObject::connect(buttons,&QDialogButtonBox::rejected,this,&QDialog::reject);
        QObject::connect(buttons,&QDialogButtonBox::accepted,this,[this,operation=std::move(operation)]{try{operation();accept();}catch(const std::exception &error){warn(this,error);}});
    }
};
}
