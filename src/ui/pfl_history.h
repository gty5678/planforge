#pragma once
#include "planforge/text/project_document.h"
class QWidget;

namespace pf::ui {
struct Archive {
    QString source;
    text::Input input;
    ScheduleResult result;
    QByteArray raw;
    QString fileHash;
};
void archiveResult(QString file,const QByteArray &bytes,const ScheduleResult &result,QString path);
Archive readArchive(QString file);
void viewArchive(QWidget *parent,QString file);
void compareProject(QWidget *parent,const text::ProjectDocument &doc,QString file={});
void browseHistory(QWidget *parent,text::ProjectDocument &doc,QString path,const std::optional<ScheduleResult> &current);
}
