#pragma once
#include <QDialog>
#include "planforge/database.h"
class QTableWidget;
class QLineEdit;
class QListWidget;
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
    QWidget *editor_, *predecessorField_, *successorField_, *sequencePreview_;
    QComboBox *workfaceSummary_;
    QListWidget *workfaceOrder_;
    QMap<int, QVector<pf::Activity>> workfaceTasks_;
    bool workfaceSequence_ = false;
    QComboBox *predecessor_,*successor_,*unit_,*category_;
    QDoubleSpinBox *lag_;
    QPushButton *save_,*cancel_;
    QLabel *searchResult_;
    std::optional<int> editing_;
    QVector<pf::Dependency> relations_;
    bool changed_=false;
    void reload();
    void edit();
    void startAdding(bool workfaceSequence);
    void updateWorkfacePreview();
    void resetEditor();
    void saveEditor();
    void addBatch(bool multiplePredecessors);
    void addWorkfaceFlow();
    void filter();
    void nextMatch();
    void remove(bool flow);
};
