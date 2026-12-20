#include "gantt_widget.h"
#include "png_export.h"
#include <QFontMetrics>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace {const QColor criticalColor("#D32F2F");}
GanttWidget::GanttWidget(QWidget *parent):ChartView(LabelWidth,5,96,2,parent){dates_={QDate::currentDate().addDays(-1),QDate::currentDate().addDays(15)};}
void GanttWidget::setPreparedData(const ChartData &prepared){data_=prepared;QSet<int> valid;for(const auto &task:prepared.project.tasks)valid.insert(task.id);collapsed_.intersect(valid);expanded_.intersect(valid);rebuildRows();}
bool GanttWidget::collapsed(const ChartRow &row) const{return collapsed_.contains(row.id) || (maxDepth_ && row.depth>=*maxDepth_ && !expanded_.contains(row.id));}
void GanttWidget::rebuildRows() {
    rows_=data_.rows(collapsed_,maxDepth_,expanded_);
    if(!showMilestones_) {
        rows_.erase(std::remove_if(rows_.begin(),rows_.end(),[this](const ChartRow &row) {
            return !row.summary && data_.tasks.constFind(row.id)->type==pf::ActivityType::Milestone;
        }),rows_.end());
    }
    QVector<int> ids;
    for(const auto &row:rows_)ids.append(row.id);
    dates_=data_.dateRange(ids);
    scaleChanged();
    updateScrollbars();
    viewport()->update();
    emit hierarchyChanged();
}
void GanttWidget::setMaxDepth(std::optional<int> depth){maxDepth_=depth;collapsed_.clear();expanded_.clear();rebuildRows();}
void GanttWidget::setCollapsed(int id,bool value){if(value){collapsed_.insert(id);expanded_.remove(id);}else{collapsed_.remove(id);expanded_.insert(id);}rebuildRows();}
void GanttWidget::expandAll(){collapsed_.clear();expanded_.clear();maxDepth_.reset();rebuildRows();}
void GanttWidget::collapseAll(){for(const auto &row:data_.rows())if(row.summary)collapsed_.insert(row.id);expanded_.clear();rebuildRows();}
void GanttWidget::setShowCriticalPath(bool value){showCritical_=value;viewport()->update();}
void GanttWidget::setShowMilestones(bool show) {
    if(showMilestones_==show)return;
    showMilestones_=show;
    rebuildRows();
}
QSize GanttWidget::fullContentSize() const{return {int(std::ceil(LabelWidth+(dates_.first.daysTo(dates_.second)+1)*dayWidth())),int(HeaderHeight+rows_.size()*RowHeight)};}
double GanttWidget::timeX(QDateTime value) const{return LabelWidth+pf::civil(dates_.first,QTime(0,0)).secsTo(value)/86400.0*dayWidth();}
void GanttWidget::scaleChanged(){bars_.clear();for(int i=0;i<rows_.size();++i)for(const auto &span:data_.productiveIntervals.value(rows_[i].id)){double x=timeX(span.start),width=timeX(span.finish)-x;bars_[rows_[i].id].append(QRectF(x,HeaderHeight+i*RowHeight+6,std::max(span.start==span.finish?5.0:2.0,width),16));}}
QColor GanttWidget::taskColor(int id) const {if(showCritical_ && data_.critical.taskIds.contains(id))return criticalColor;for(const auto &row:rows_)if(row.id==id)return row.color;return QColor("#315B76");}
void GanttWidget::paintBody(QPainter &p,QRectF clip) const {
    auto size=fullContentSize();p.setRenderHint(QPainter::Antialiasing);p.fillRect(clip,Qt::white);
    int firstRow=std::clamp(int((clip.top()-HeaderHeight)/RowHeight),0,int(rows_.size()));int lastRow=std::clamp(int((clip.bottom()-HeaderHeight)/RowHeight)+1,0,int(rows_.size()));
    for(int row=firstRow;row<lastRow;++row)if(row%2)p.fillRect(QRectF(LabelWidth,HeaderHeight+row*RowHeight,size.width()-LabelWidth,RowHeight),QColor("#FAFBFC"));
    int firstDay=std::max(0,int(std::floor((clip.left()-LabelWidth)/dayWidth()))),lastDay=std::min(int(dates_.first.daysTo(dates_.second)),int(std::ceil((clip.right()-LabelWidth)/dayWidth())));
    for(int day=firstDay;day<=lastDay;++day){auto date=dates_.first.addDays(day);double x=LabelWidth+day*dayWidth();if(!data_.calendar.isWorkingDay(date))p.fillRect(QRectF(x,HeaderHeight,dayWidth(),size.height()-HeaderHeight),QColor("#F1F4F6"));if(dayWidth()>=30 || date.dayOfWeek()==1){p.setPen(QColor("#D4DDE3"));p.drawLine(QPointF(x,HeaderHeight),QPointF(x,size.height()));}}
    for(int row=firstRow;row<lastRow;++row){double y=HeaderHeight+row*RowHeight;p.setPen(QColor("#E0E6EA"));p.drawLine(QPointF(LabelWidth,y+RowHeight),QPointF(size.width(),y+RowHeight));const auto &item=rows_[row];auto bars=bars_.value(item.id);p.setPen(Qt::NoPen);p.setBrush(data_.project.schedule.actuals.value(item.id).status==pf::ExecutionStatus::Completed?QBrush(QColor("#236858"),Qt::Dense4Pattern):QBrush(taskColor(item.id)));for(const auto &bar:bars)if(bar.intersects(clip))p.drawRoundedRect(bar,3,3);
        if(!bars.isEmpty()){auto largest=*std::max_element(bars.begin(),bars.end(),[](const auto &a,const auto &b){return a.width()<b.width();});if(largest.width()>=18){p.setPen(Qt::white);auto f=font();f.setPointSize(8);f.setBold(item.summary);p.setFont(f);auto text=largest.adjusted(4,0,-4,0);p.drawText(text,Qt::AlignVCenter|Qt::AlignLeft,p.fontMetrics().elidedText(data_.tasks[item.id].displayName(item.summary,data_.project.resourcePool),Qt::ElideRight,int(text.width())));}}
    }
    p.setBrush(Qt::NoBrush);
    for(const auto &relation:data_.project.dependencies){auto before=bars_.value(relation.predecessor),after=bars_.value(relation.successor);if(before.isEmpty() || after.isEmpty())continue;auto a=before.last(),b=after.first();QPointF start(a.right(),a.center().y()),end(b.left(),b.center().y());double middle=(start.x()+end.x())/2;QRectF bounds(start,end);if(!bounds.normalized().adjusted(-8,-22,90,8).intersects(clip))continue;
        bool critical=showCritical_ && data_.critical.processLinks.contains({relation.predecessor,relation.successor});QColor color=critical?criticalColor:QColor("#A54D35");p.setPen(QPen(color,critical?2.4:1.3));QPainterPath path(start);path.lineTo(middle,start.y());path.lineTo(middle,end.y());path.lineTo(end);p.drawPath(path);double direction=end.x()>=middle?1:-1;p.setBrush(color);p.drawPolygon(QPolygonF{end,QPointF(end.x()-6*direction,end.y()-4),QPointF(end.x()-6*direction,end.y()+4)});p.setBrush(Qt::NoBrush);
        if(relation.lagDays){auto f=font();f.setPointSize(8);p.setFont(f);p.drawText(QRectF(middle+3,std::min(start.y(),end.y())-18,120,18),QStringLiteral("+%1%2").arg(relation.lagDays).arg(relation.calendar==pf::LagCalendar::Workday?QStringLiteral("工作日"):QStringLiteral("自然日")));}
    }
    auto today=QDate::currentDate();if(today>=dates_.first && today<=dates_.second){double x=LabelWidth+dates_.first.daysTo(today)*dayWidth();p.setPen(QPen(criticalColor,1.5));p.drawLine(QPointF(x,HeaderHeight),QPointF(x,size.height()));}
}
void GanttWidget::paintLabels(QPainter &p,QRectF clip) const {
    int first=std::clamp(int((clip.top()-HeaderHeight)/RowHeight),0,int(rows_.size())),last=std::clamp(int((clip.bottom()-HeaderHeight)/RowHeight)+1,0,int(rows_.size()));
    for(int index=first;index<last;++index){const auto &row=rows_[index];double y=HeaderHeight+index*RowHeight;p.fillRect(QRectF(0,y,LabelWidth,RowHeight),index%2?QColor("#FAFBFC"):QColor(Qt::white));p.setPen(QColor("#E0E6EA"));p.drawLine(QPointF(0,y+RowHeight),QPointF(LabelWidth,y+RowHeight));double x=12+row.depth*20;auto f=font();f.setPointSize(9);f.setBold(row.summary || (showCritical_ && data_.critical.taskIds.contains(row.id)));p.setFont(f);
        if(row.summary){double cy=y+RowHeight/2;p.setPen(Qt::NoPen);p.setBrush(QColor("#526975"));p.drawPolygon(collapsed(row)?QPolygonF{QPointF(x,cy-5),QPointF(x,cy+5),QPointF(x+7,cy)}:QPolygonF{QPointF(x,cy-3),QPointF(x+10,cy-3),QPointF(x+5,cy+5)});x+=14;}
        p.setPen(showCritical_ && data_.critical.taskIds.contains(row.id)?criticalColor:QColor("#263238"));auto name=data_.tasks[row.id].displayName(row.summary,data_.project.resourcePool);p.drawText(QRectF(x,y,LabelWidth-x-5,RowHeight),Qt::AlignVCenter|Qt::AlignLeft,p.fontMetrics().elidedText(name,Qt::ElideRight,std::max(1,LabelWidth-int(x)-5)));
    }
}
void GanttWidget::paintHeader(QPainter &p,QRectF clip) const {
    p.fillRect(QRectF(LabelWidth,0,fullContentSize().width()-LabelWidth,HeaderHeight),QColor("#EAF0F4"));int first=std::max(0,int(std::floor((clip.left()-LabelWidth)/dayWidth()))-7),last=std::min(int(dates_.first.daysTo(dates_.second)),int(std::ceil((clip.right()-LabelWidth)/dayWidth())));
    auto f=font();f.setPointSize(dayWidth()<30?7:8);p.setFont(f);
    for(int day=first;day<=last;++day){auto date=dates_.first.addDays(day);double x=LabelWidth+day*dayWidth();if(dayWidth()<30 && date.dayOfWeek()!=1)continue;double width=dayWidth()<30?std::max(35.0,dayWidth()*7):dayWidth();p.setPen(QColor("#344955"));p.drawText(QRectF(x,3,width,24),Qt::AlignCenter,date.toString("MM/dd"));p.drawText(QRectF(x,27,width,22),Qt::AlignCenter,dayWidth()<30?QStringLiteral("周一"):QStringLiteral("一二三四五六日").mid(date.dayOfWeek()-1,1));p.setPen(QColor("#CFD8DF"));p.drawLine(QPointF(x,0),QPointF(x,HeaderHeight));}
    if(QDate::currentDate()>=dates_.first && QDate::currentDate()<=dates_.second){double x=LabelWidth+dates_.first.daysTo(QDate::currentDate())*dayWidth();p.setPen(QPen(criticalColor,1.5));p.drawLine(QPointF(x,0),QPointF(x,HeaderHeight));}
}
void GanttWidget::paintFull(QPainter &p,QRect clip) const {
    p.save();p.setClipRect(clip);paintBody(p,clip);paintLabels(p,clip);paintHeader(p,clip);p.fillRect(QRect(0,0,LabelWidth,HeaderHeight),QColor("#EAF0F4"));p.setPen(QColor("#263238"));auto f=font();f.setBold(true);p.setFont(f);p.drawText(QRect(12,0,LabelWidth-20,HeaderHeight),Qt::AlignVCenter,"任务");p.setPen(QColor("#B9C5CC"));p.drawLine(LabelWidth,0,LabelWidth,fullContentSize().height());p.restore();
}
void GanttWidget::paintEvent(QPaintEvent *) {
    QPainter p(viewport());p.fillRect(viewport()->rect(),Qt::white);int x=horizontalScrollBar()->value(),y=verticalScrollBar()->value();
    auto part=[&](QRect screen,QPoint offset,auto paint){p.save();p.setClipRect(screen);p.translate(-offset);paint(QRectF(screen.translated(offset)));p.restore();};
    part(QRect(LabelWidth,HeaderHeight,std::max(0,viewport()->width()-LabelWidth),std::max(0,viewport()->height()-HeaderHeight)),{x,y},[&](QRectF clip){paintBody(p,clip);});
    part(QRect(0,HeaderHeight,LabelWidth,std::max(0,viewport()->height()-HeaderHeight)),{0,y},[&](QRectF clip){paintLabels(p,clip);});
    part(QRect(LabelWidth,0,std::max(0,viewport()->width()-LabelWidth),HeaderHeight),{x,0},[&](QRectF clip){paintHeader(p,clip);});
    p.fillRect(QRect(0,0,LabelWidth,HeaderHeight),QColor("#EAF0F4"));p.setPen(QColor("#263238"));auto f=font();f.setBold(true);p.setFont(f);p.drawText(QRect(12,0,LabelWidth-20,HeaderHeight),Qt::AlignVCenter,"任务");p.setPen(QColor("#B9C5CC"));p.drawLine(LabelWidth,0,LabelWidth,viewport()->height());p.drawLine(0,HeaderHeight,viewport()->width(),HeaderHeight);
}
void GanttWidget::exportFullImage(const QString &path) const {if(rows_.isEmpty())throw std::invalid_argument("当前没有可导出的任务");exportChartPng(path,fullContentSize(),[this](QPainter &p,QRect clip){paintFull(p,clip);});}
void GanttWidget::mousePressEvent(QMouseEvent *event){if(event->button()==Qt::LeftButton && hitTaskAt(event->position().toPoint()) && event->position().x()<LabelWidth && event->position().y()>=HeaderHeight){int row=int((event->position().y()+verticalScrollBar()->value()-HeaderHeight)/RowHeight);if(row>=0 && row<rows_.size() && rows_[row].summary){setCollapsed(rows_[row].id,!collapsed(rows_[row]));event->accept();return;}}ChartView::mousePressEvent(event);}
void GanttWidget::mouseMoveEvent(QMouseEvent *event){
    const int id=hitTaskAt(event->position().toPoint());
    if(id){
        auto span=data_.project.schedule.dates.value(id);
        setToolTip(data_.tasks[id].displayName(rows_[rowIndex(id)].summary,data_.project.resourcePool)+"\n开始："+span.start.toString("yyyy-MM-dd HH:mm")+"\n完成："+span.finish.toString("yyyy-MM-dd HH:mm")+"\n"+data_.project.schedule.reasons.value(id));
    }else setToolTip({});
    ChartView::mouseMoveEvent(event);
}

int GanttWidget::rowIndex(int id) const{
    for(int i=0;i<rows_.size();++i)if(rows_[i].id==id)return i;
    return -1;
}
int GanttWidget::hitTaskAt(const QPoint &viewportPosition) const{
    if(!viewport()->rect().contains(viewportPosition) || viewportPosition.y()<HeaderHeight)return 0;
    const int y=viewportPosition.y()+verticalScrollBar()->value();
    const int index=(y-HeaderHeight)/RowHeight;
    if(index>=rows_.size())return 0;
    // Rows are disjoint. Even overlapping minimum-width spans belong to the same ID.
    const int id=rows_[index].id;
    if(viewportPosition.x()<LabelWidth)return id;
    const QPoint point(viewportPosition.x()+horizontalScrollBar()->value(),y);
    for(const auto &bar:bars_.value(id)){
        if(!bar.contains(point))continue;
        QPainterPath shape;
        shape.addRoundedRect(bar,3,3);
        if(shape.contains(point))return id;
    }
    return 0;
}
bool GanttWidget::revealTask(int id){
    if(!data_.tasks.contains(id))return false;
    if(!showMilestones_ && data_.tasks[id].type==pf::ActivityType::Milestone && !data_.childIds(id).size())return false;
    if(maxDepth_ && rowIndex(id)<0){
        setMaxDepth(std::nullopt);
        emit levelsCleared();
    }
    collapsed_.remove(id);
    expanded_.insert(id);
    int current=id;
    for(int guard=0;guard<data_.tasks.size();++guard){
        auto it=data_.tasks.constFind(current);
        if(it==data_.tasks.cend() || !it->parentId)break;
        int parent=*it->parentId;
        collapsed_.remove(parent);
        expanded_.insert(parent);
        current=parent;
    }
    rebuildRows();
    return rowIndex(id)>=0;
}
