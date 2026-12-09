#pragma once
#include <QDialog>
#include "planforge/database.h"
class QTableWidget;
class QComboBox;
class QTabWidget;
class TemplateLibraryDialog:public QDialog {
public:
    TemplateLibraryDialog(pf::Database &database,QWidget *parent=nullptr,std::optional<int> scope=std::nullopt,bool publicLibrary=false);
    bool changed() const{return changed_;}
    std::optional<int> createdTask() const{return created_;}
private:
    pf::Database &database_;
    QTableWidget *templates_,*rules_,*instances_;
    QComboBox *selector_;
    QTabWidget *tabs_;
    std::optional<int> scope_,created_;
    bool changed_=false;
    bool publicLibrary_=false;
    void importPublicTemplate();
    void exportPublicTemplate();
    void reload(std::optional<int> select=std::nullopt);
    void reloadInstances();
    void editTemplate(bool existing);
    void addRule();
    void removeTemplate();
    void removeRule();
    void instantiate();
};
