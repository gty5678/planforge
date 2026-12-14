#pragma once
#include <QString>
class QWidget;

namespace pf::ui {
bool isPflFile(const QString &path);
QString choosePfl(QWidget *parent,const QString &directory);
QString importPfl(QWidget *parent,const QString &path);
QString exportPfl(QWidget *parent,const QString &project);
}
