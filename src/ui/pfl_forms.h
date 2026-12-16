#pragma once
#include "planforge/text/project_document.h"
#include <QWidget>

namespace pf::ui {
void projectSettings(QWidget *,text::ProjectDocument &);
void calendarEditor(QWidget *,text::ProjectDocument &,QString resource={});
void overview(QWidget *,text::ProjectDocument &);
QString catalogWorkspace(QWidget *,text::ProjectDocument &,bool,std::function<void(int,bool)>,std::function<void(text::Record)> locate={});
void manage(QWidget *,text::ProjectDocument &,QString section,QString selected={},int focusLine=0,std::function<void(text::Record)> locate={});
void taskSite(QWidget *,text::ProjectDocument &,int id);
void splitFaces(QWidget *,text::ProjectDocument &,int id);
void flowFaces(QWidget *,text::ProjectDocument &,int id);
}
