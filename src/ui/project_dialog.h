#pragma once
#include <QDialog>
#include "planforge/project_settings.h"
class QLineEdit;
class QDateEdit;
class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QSpinBox;
class ProjectDialog:public QDialog {
public:
    ProjectDialog(pf::ProjectSettings settings,QWidget *parent=nullptr);
    pf::ProjectSettings settings() const;
private:
    pf::ProjectSettings original_;
    QLineEdit *name_,*sessions_;
    QDateEdit *start_,*finish_,*status_;
    QCheckBox *finishEnabled_,*statusEnabled_,*weekend_,*lunch_,*night_,*holiday_,*noise_,*limitConsecutive_;
    QComboBox *goal_,*leveling_,*updateMode_;
    QDoubleSpinBox *hours_;
    QSpinBox *consecutive_;
};
