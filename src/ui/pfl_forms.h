#pragma once
#include "planforge/text/project_document.h"
#include "editing_depth.h"
#include <QWidget>
#include <QStringList>
#include <optional>

namespace pf::ui {
enum class SettingsPage { Basic, Schedule, Progress, Calendar };
// Explicit context for resource creation and depth-aware disclosure. An absent
// feature set keeps legacy behavior for callers without a depth context; an
// explicit empty set means no optional module is open (never "all open").
struct BusinessContext {
    QStringList allowedResourceTypes;
    QString defaultResourceType;
    QString createResourceType;
    std::optional<Features> features;
};
// Shared resource-creation vocabulary for resource toolbar and task embedded
// creation. Inspector stays allowed when another resource module is open; it
// does not introduce a new depth of its own.
BusinessContext resourceBusinessContext(Features features,const QString &subpage);
void projectSettings(QWidget *,text::ProjectDocument &,SettingsPage page=SettingsPage::Basic,QDate calendarFocus=QDate());
void calendarEditor(QWidget *,text::ProjectDocument &,QString resource={});
void libraryDialog(QWidget *,text::ProjectDocument &,bool);
void overview(QWidget *,text::ProjectDocument &,const BusinessContext &context={});
QString catalogWorkspace(QWidget *,text::ProjectDocument &,bool,std::function<void(int,bool)>,std::function<void(text::Record)> locate={},QString focus={},const BusinessContext &context={});
QString manage(QWidget *,text::ProjectDocument &,QString section,QString selected={},int focusLine=0,std::function<void(text::Record)> locate={},QString taskKey={},const BusinessContext &context={});
void splitFaces(QWidget *,text::ProjectDocument &,int id);
void flowFaces(QWidget *,text::ProjectDocument &,int id);
QString materialUsageDialog(QWidget *,const text::ProjectDocument &,const text::Record &material);
}
