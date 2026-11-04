#pragma once
#include <QAbstractScrollArea>
class ChartView:public QAbstractScrollArea {
    Q_OBJECT
public:
    double dayWidth() const{return dayWidth_;}
    void setDayWidth(double width,double anchorX=-1);
    virtual QSize fullContentSize() const=0;
signals:
    void dayWidthChanged(double width);
protected:
    ChartView(int anchorMargin,double minimum,double initial,double zoomStep,QWidget *parent=nullptr);
    void updateScrollbars();
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    virtual void scaleChanged()=0;
private:
    int margin_;
    double minimum_,dayWidth_,zoomStep_,remainder_=0;
    bool panning_=false;
    QPointF panOrigin_;
    QPoint panScroll_;
};
