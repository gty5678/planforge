#include "chart_view.h"
#include <QMouseEvent>
#include <QScrollBar>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>
ChartView::ChartView(int margin,double minimum,double initial,double zoomStep,QWidget *parent):QAbstractScrollArea(parent),margin_(margin),minimum_(minimum),dayWidth_(initial),zoomStep_(zoomStep) {
    setMouseTracking(true);setMinimumHeight(260);setToolTip("滚轮缩放；Ctrl＋滚轮上下滚动；Shift＋滚轮左右滚动；中键拖动平移");
    connect(horizontalScrollBar(),&QScrollBar::valueChanged,viewport(),qOverload<>(&QWidget::update));connect(verticalScrollBar(),&QScrollBar::valueChanged,viewport(),qOverload<>(&QWidget::update));
}
void ChartView::setDayWidth(double width,double anchor) {
    if(!std::isfinite(width))return;width=std::clamp(std::round(width*4)/4,minimum_,240.0);if(width==dayWidth_)return;
    if(anchor<margin_)anchor=(margin_+viewport()->width())/2.0;
    double position=std::max(0.0,horizontalScrollBar()->value()+anchor-margin_)/dayWidth_;dayWidth_=width;scaleChanged();updateScrollbars();horizontalScrollBar()->setValue(std::max(0,qRound(margin_+position*dayWidth_-anchor)));viewport()->update();emit dayWidthChanged(dayWidth_);
}
void ChartView::updateScrollbars(){auto size=fullContentSize();horizontalScrollBar()->setRange(0,std::max(0,size.width()-viewport()->width()));horizontalScrollBar()->setPageStep(viewport()->width());verticalScrollBar()->setRange(0,std::max(0,size.height()-viewport()->height()));verticalScrollBar()->setPageStep(viewport()->height());}
void ChartView::resizeEvent(QResizeEvent *event){QAbstractScrollArea::resizeEvent(event);updateScrollbars();}
void ChartView::wheelEvent(QWheelEvent *event) {
    int pixel=event->pixelDelta().y()?event->pixelDelta().y():event->pixelDelta().x();int angle=event->angleDelta().y()?event->angleDelta().y():event->angleDelta().x();
    if(event->modifiers()&(Qt::ControlModifier|Qt::ShiftModifier)){auto *bar=event->modifiers()&Qt::ControlModifier?verticalScrollBar():horizontalScrollBar();bar->setValue(bar->value()-qRound(pixel?pixel:angle/120.0*84));remainder_=0;}
    else {remainder_+=pixel?pixel/24.0:angle/120.0*zoomStep_;double change=std::trunc(remainder_*4)/4;remainder_-=change;if(change)setDayWidth(dayWidth_+change,event->position().x());}event->accept();
}
void ChartView::mousePressEvent(QMouseEvent *event){if(event->button()==Qt::MiddleButton){panning_=true;panOrigin_=event->position();panScroll_={horizontalScrollBar()->value(),verticalScrollBar()->value()};viewport()->setCursor(Qt::ClosedHandCursor);event->accept();return;}QAbstractScrollArea::mousePressEvent(event);}
void ChartView::mouseMoveEvent(QMouseEvent *event){if(panning_){auto delta=event->position()-panOrigin_;horizontalScrollBar()->setValue(panScroll_.x()-qRound(delta.x()));verticalScrollBar()->setValue(panScroll_.y()-qRound(delta.y()));event->accept();return;}QAbstractScrollArea::mouseMoveEvent(event);}
void ChartView::mouseReleaseEvent(QMouseEvent *event){if(event->button()==Qt::MiddleButton && panning_){panning_=false;viewport()->unsetCursor();event->accept();return;}QAbstractScrollArea::mouseReleaseEvent(event);}
