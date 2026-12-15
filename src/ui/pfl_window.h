#pragma once
#include <QString>
class QMainWindow;
namespace pf::ui {
QMainWindow *createPflWindow(const QString &path);
int runPflWindow(const QString &path);
}
