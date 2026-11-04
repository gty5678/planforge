#pragma once
#include "planforge/database.h"
class QWidget;
bool editResource(pf::Database &database,QWidget *parent,std::optional<int> id=std::nullopt,pf::ResourceType defaultType=pf::ResourceType::Crew);
bool manageResources(pf::Database &database,QWidget *parent,bool spatial=false);
bool manageCalendar(pf::Database &database,QWidget *parent,std::optional<int> crewId=std::nullopt,std::optional<int> segmentId=std::nullopt);
bool manageTrades(pf::Database &database,QWidget *parent);
void showCrewWork(pf::Database &database,int crewId,QWidget *parent);
