#pragma once
#include <QDialog>
#include <functional>
#include "planforge/model.h"
#include "planforge/project_settings.h"
#include "planforge/templates.h"
namespace pf { class Database; }
class QLineEdit;
class QComboBox;
class QSpinBox;
class QDoubleSpinBox;
class QCheckBox;

class QDateTimeEdit;
class QPlainTextEdit;
class QListWidget;
class QLabel;

class TaskDialog:public QDialog {
public:
    struct Options {
        QVector<pf::Activity> tasks;
        QVector<pf::Resource> resources;
        QVector<pf::TradeDefinition> trades;
        QVector<pf::ProcessTemplate> processes;
        QVector<int> descendants;
        QTime dayStart;
        bool splitSummary=false;
        bool native=false;
    };
    TaskDialog(const Options &options,pf::Activity task,QWidget *parent=nullptr,bool lockParent=false);
    TaskDialog(const pf::Database &database,pf::Activity task,QWidget *parent=nullptr,bool lockParent=false);
    pf::Activity task() const;
    QVector<int> resourceIds() const;
    bool applyTradeToChildren() const;
    bool editsSplitTotal() const;
    bool isSummary() const {return summary_;}
    std::function<bool()> commit;
private:
    pf::Activity original_;
    bool native_=false;
    bool summary_=false;
    bool splitSummary_=false;
    QLineEdit *name_;
    QComboBox *type_,*trade_,*calendar_,*eventStatus_,*process_,*occupancy_,*parent_,*durationUnit_;
    QTime dayStart_;
    QSpinBox *priority_;
    QDoubleSpinBox *duration_,*traffic_;
    QLabel *crewRequirement_;
    int durationFactor_=480;
    double initialTraffic_=1;
    QCheckBox *noisy_,*earliestEnabled_,*applyTrade_,*independentCrew_;
    QDateTimeEdit *earliest_;
    QDateTimeEdit *eventTime_;
    QPlainTextEdit *notes_;
    QListWidget *spaces_,*resources_;
    void updateType();
    void save();
};

std::optional<int> createOperationTask(pf::Database &database,const pf::ProcessTemplate &operation,
                                       std::optional<int> parentId,QWidget *parent);
