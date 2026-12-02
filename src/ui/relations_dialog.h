#pragma once
#include <QDialog>
#include "planforge/database.h"
class QTableWidget;
class QLineEdit;
class QComboBox;
class QDoubleSpinBox;
class QPushButton;
class QLabel;
class RelationsDialog:public QDialog {
public:
    RelationsDialog(pf::Database &database,QWidget *parent=nullptr);
    bool changed() const{return changed_;}
private:
    pf::Database &database_;
    QTableWidget *table_;
    QLineEdit *search_;
    QComboBox *predecessor_,*successor_,*type_,*unit_,*category_;
    QDoubleSpinBox *lag_;
    QPushButton *save_,*cancel_;
    QLabel *searchResult_;
    std::optional<int> editing_;
    QVector<pf::Dependency> relations_;
    bool changed_=false;
    void reload();
    void edit(bool existing);
    void resetEditor();
    void saveEditor();
    void addSuccessors();
    void filter();
    void nextMatch();
    void remove(bool flow);
};
