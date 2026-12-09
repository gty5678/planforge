#pragma once
#include "planforge/database.h"
#include <QDialog>
class QCalendarWidget;
class QCheckBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QTableWidget;

class CrewCalendarDialog:public QDialog {
public:
    CrewCalendarDialog(pf::Database &database,int crewId,QWidget *parent=nullptr);
    bool changed() const{return changed_;}
private:
    pf::Database &database_;
    int crewId_;
    double defaultCapacity_=1;
    pf::WorkCalendar projectCalendar_;
    QCalendarWidget *calendar_;
    QCheckBox *multiple_;
    QLabel *count_,*dateLabel_,*status_;
    QLineEdit *note_;
    QSpinBox *capacity_;
    QPushButton *work_,*rest_,*restore_;
    QTableWidget *table_;
    QSet<QDate> selected_,formatted_;
    QMap<QDate,pf::CalendarException> exceptions_;
    bool changed_=false;
    QVector<QDate> targetDates() const;
    void refresh();
    void loadDay();
    void paintCalendar();
    void syncSelection();
    void save(bool working);
    void restore();
};
