#pragma once
#include <QDialog>
#include "planforge/database.h"
class QTableWidget;
class PathNetworkDialog:public QDialog {
public:
    PathNetworkDialog(pf::Database &database,QWidget *parent=nullptr);
    bool changed() const{return changed_;}
    std::optional<int> createdTask() const{return created_;}
private:
    pf::Database &database_;
    QTableWidget *spaces_,*nodes_,*segments_,*routes_,*steps_;
    bool changed_=false;
    std::optional<int> created_;
    void reload(std::optional<int> selectRoute=std::nullopt);
    void reloadSteps();
    void editNode(bool existing);
    void editSegment(bool existing,std::optional<int> explicitId=std::nullopt);
    void editRoute(bool existing);
    void addStep();
    void removeNode();
    void removeSegment();
    void removeRoute();
    void removeStep();
    void calendar();
    void createTransport();
};
