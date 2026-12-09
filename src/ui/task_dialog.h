#pragma once
#include <QDialog>
#include "planforge/database.h"
class QLineEdit;
class QComboBox;
class QSpinBox;
class QDoubleSpinBox;
class QCheckBox;
class QDateEdit;
class QDateTimeEdit;
class QPlainTextEdit;
class QListWidget;
class QLabel;

class TaskDialog:public QDialog {
public:
    TaskDialog(const pf::Database &database,pf::Activity task,QWidget *parent=nullptr,bool lockParent=false);
    pf::Activity task() const;
    QVector<int> resourceIds() const;
    bool applyTradeToChildren() const;
    pf::Database::DurationEdit durationEdit() const;
private:
    pf::Activity original_;
    bool summary_=false;
    bool splitSummary_=false;
    QLineEdit *name_;
    QComboBox *type_,*trade_,*calendar_,*eventStatus_,*process_,*occupancy_,*parent_,*durationUnit_;
    QTime dayStart_;
    QSpinBox *priority_;
    QDoubleSpinBox *duration_,*traffic_;
    QLabel *crewRequirement_;
    int durationFactor_=480;
    QCheckBox *noisy_,*earliestEnabled_,*applyTrade_,*independentCrew_;
    QDateEdit *earliest_;
    QDateTimeEdit *eventTime_;
    QPlainTextEdit *notes_;
    QListWidget *spaces_,*resources_;
    void updateType();
    void save();
};

std::optional<int> createOperationTask(pf::Database &database,const pf::ProcessTemplate &operation,
                                       std::optional<int> parentId,QWidget *parent);
