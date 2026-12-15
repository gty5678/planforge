#pragma once
#include "pfl_charts.h"
#include <QDialog>
#include <QFile>
#include <QJsonDocument>
#include <QLabel>
#include <QSaveFile>
#include <QTabWidget>
#include <QVBoxLayout>

namespace pf::ui {
// The embedded source stays bound to the saved envelope even if the archive moves.
inline void archiveResult(QString file,const QByteArray &bytes,const ScheduleResult &result,QString path){
    auto envelope=QJsonDocument::fromJson(text::resultFile(result,path)).object();
    auto content=QJsonDocument(QJsonObject{{"pfl_base64",QString::fromLatin1(bytes.toBase64())},
        {"result",envelope}}).toJson();
    QSaveFile output(file);
    if(!output.open(QIODevice::WriteOnly) || output.write(content)!=content.size() || !output.commit())
        throw std::runtime_error(output.errorString().toStdString());
}
inline void viewArchive(QWidget *parent,QString file){
    QFile input(file);
    if(!input.open(QIODevice::ReadOnly))throw std::runtime_error(input.errorString().toStdString());
    auto archive=QJsonDocument::fromJson(input.readAll()).object();
    auto bytes=QByteArray::fromBase64(archive["pfl_base64"].toString().toLatin1(),QByteArray::AbortOnBase64DecodingErrors);
    auto envelope=archive["result"].toObject();
    auto source=envelope["source"].toString();
    auto parsed=text::parse(bytes,source);
    if(!parsed.input || source.isEmpty())throw std::invalid_argument("归档缺少有效工程快照");
    auto result=text::readResult(QJsonDocument(envelope).toJson(),*parsed.input,source);
    auto prepared=prepareCharts(*parsed.input,result);
    QDialog dialog(parent);
    dialog.setWindowTitle("只读历史 · "+parsed.input->name);
    auto *layout=new QVBoxLayout(&dialog);
    auto *info=new QLabel(source+(result.isComplete()?" · 完整方案":" · 部分方案"));
    info->setTextFormat(Qt::PlainText);
    layout->addWidget(info);
    auto *tabs=new QTabWidget;
    layout->addWidget(tabs);
    auto *gantt=new GanttWidget;
    auto *dual=new NetworkWidget;
    auto *single=new NetworkWidget(nullptr,NetworkWidget::Style::SingleNode);
    gantt->setPreparedData(prepared);
    dual->setPreparedData(prepared);
    single->setPreparedData(prepared);
    tabs->addTab(gantt,"横道图");
    tabs->addTab(dual,"双代号");
    tabs->addTab(single,"单代号");
    dialog.resize(1150,730);
    dialog.exec();
}
}
