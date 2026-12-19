#pragma once
#include <QString>
#include <QStringList>

namespace pf::ui {
// Stable object locator shared by the main window, summary controls and forms.
struct NavigationTarget {
    QString kind;      // task, event, resource, material, process, space, rule, record, calendarException
    QString id;        // typed stable identifier (T1, EV2, C1, M1, date, ...)
    QString subpage;   // optional destination subpage
    QString section;   // optional record section for raw records/rules
    int line=0;        // current-document fallback
    QStringList recordKey; // positional arguments and interval/time for repeated entries
    bool readOnly=false;
    QString sourceTag; // history/archive context; never edits the current project
};
// Locatable summary item displayed in the task form. In-form items are
// temporarily revealed inside the same form; other items carry a full
// NavigationTarget for ordinary temporary/cross-workspace navigation.
struct SummaryNavigationItem {
    QString label;
    NavigationTarget target;
    QString category;  // basic, duration, resources, spatial, dependencies, materials, actuals, results
    QString field;     // target field / row object name for in-form focus
    QString rowKey;    // stable row key (resource id, material id, ...)
    bool inForm=false;
    QString hint;      // human-readable group / row hint for the temporary notice
};
}
