#pragma once
#include "chart_data.h"
#include "chart_view.h"
class QPainter;
class GanttWidget:public ChartView {
    Q_OBJECT
public:
    static constexpr int LabelWidth=250,HeaderHeight=54,RowHeight=28;
    explicit GanttWidget(QWidget *parent=nullptr);
    void setData(const ChartProject &project);
    void setPreparedData(const ChartData &data);
    void setMaxDepth(std::optional<int> depth);
    void setShowCriticalPath(bool show);
    void setShowMilestones(bool show);
    void setCollapsed(int id,bool collapsed);
    void expandAll();
    void collapseAll();
    QSize fullContentSize() const override;
    void exportFullImage(const QString &path) const;
    QVector<ChartRow> visibleRows() const{return rows_;}
    QVector<QRectF> barRects(int id) const{return bars_.value(id);}
    QVector<pf::Span> displayIntervals(int id) const{return data_.productiveIntervals.value(id);}
    QColor taskColor(int id) const;
    int rowIndex(int id) const;
    int hitTaskAt(const QPoint &viewportPosition) const;
    bool revealTask(int id);
signals:
    void levelsCleared();
    void hierarchyChanged();
protected:
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void scaleChanged() override;
private:
    ChartData data_;
    QVector<ChartRow> rows_;
    QSet<int> collapsed_,expanded_;
    std::optional<int> maxDepth_;
    bool showCritical_=false;
    bool showMilestones_=false;
    QMap<int,QVector<QRectF>> bars_;
    QPair<QDate,QDate> dates_;
    void rebuildRows();
    bool collapsed(const ChartRow &row) const;
    double timeX(QDateTime time) const;
    void paintBody(QPainter &painter,QRectF clip) const;
    void paintLabels(QPainter &painter,QRectF clip) const;
    void paintHeader(QPainter &painter,QRectF clip) const;
    void paintFull(QPainter &painter,QRect clip) const;
};
