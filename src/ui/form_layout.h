#pragma once
#include <QFormLayout>

// macOS defaults to centering the form and keeping fields at their size hints.
inline void configurePlanforgeForm(QFormLayout &form){
    form.setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form.setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    form.setHorizontalSpacing(16);
    form.setVerticalSpacing(12);
}
