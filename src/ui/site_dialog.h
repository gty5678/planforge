#pragma once
#include "planforge/database.h"
class QWidget;
bool editSite(QWidget *parent,pf::Database &database);
bool editExecution(QWidget *parent,pf::Database &database,int id);
bool editOccupancy(QWidget *parent,pf::Database &database,int id);
bool editProduction(QWidget *parent,pf::Database &database,int id);
