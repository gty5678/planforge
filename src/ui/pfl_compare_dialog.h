#pragma once
#include "pfl_cli_process.h"
#include "planforge/text/project_document.h"

class QWidget;
namespace pf::ui {
struct ComparisonReport {
    QJsonObject data;
    QByteArray raw;
    QMap<QString,QStringList> inputLines;
    QString baseHash,otherHash,diff;
    QList<QStringList> tasks,facts,assumptions;
};
// Run on a worker thread. Interruption cancels the child and suppresses publication.
ComparisonReport compareSnapshots(const QByteArray &base,const QString &file,CliOptions options);
void compareProject(QWidget *parent,const text::ProjectDocument &doc,QString file={},CliOptions options={});
}
