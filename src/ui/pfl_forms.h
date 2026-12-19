#pragma once
#include "planforge/text/project_document.h"
#include <QWidget>

namespace pf::ui {
enum class SettingsPage { Basic, Schedule, Progress, Calendar };
void projectSettings(QWidget *,text::ProjectDocument &,SettingsPage page=SettingsPage::Basic,QDate calendarFocus=QDate());
void calendarEditor(QWidget *,text::ProjectDocument &,QString resource={});
void libraryDialog(QWidget *,text::ProjectDocument &,bool);
void overview(QWidget *,text::ProjectDocument &);
QString catalogWorkspace(QWidget *,text::ProjectDocument &,bool,std::function<void(int,bool)>,std::function<void(text::Record)> locate={},QString focus={});
QString manage(QWidget *,text::ProjectDocument &,QString section,QString selected={},int focusLine=0,std::function<void(text::Record)> locate={},QString taskKey={});
void splitFaces(QWidget *,text::ProjectDocument &,int id);
void flowFaces(QWidget *,text::ProjectDocument &,int id);
QString materialUsageDialog(QWidget *,const text::ProjectDocument &,const text::Record &material);
}
