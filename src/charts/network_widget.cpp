#include "network_widget.h"
#include "png_export.h"
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <set>

namespace {
const QColor criticalColor("#D32F2F"),activityColor("#263238"),relationColor("#79838B");
void arrow(QPainter &p,QPointF start,QPointF end,QColor color,double width,bool dashed=false,bool boundary=false) {
    p.setPen(QPen(color,width,dashed?Qt::DashLine:Qt::SolidLine));p.setBrush(Qt::NoBrush);double bend=std::min(start.y(),end.y())+(boundary?12:44);if(!boundary && std::abs(start.y()-end.y())<2)bend=start.y()+44;
    QPainterPath path(start);path.lineTo(start.x(),bend);path.lineTo(end.x(),bend);path.lineTo(end);p.drawPath(path);double direction=end.y()>=bend?1:-1;p.setBrush(color);p.drawPolygon(QPolygonF{end,QPointF(end.x()-4,end.y()-7*direction),QPointF(end.x()+4,end.y()-7*direction)});p.setBrush(Qt::NoBrush);
}
}
NetworkWidget::NetworkWidget(QWidget *parent,Style style):ChartView(LeftMargin,12,160,4,parent),style_(style){dates_={QDate::currentDate().addDays(-1),QDate::currentDate().addDays(15)};}
void NetworkWidget::setPreparedData(const ChartData &prepared) {
    data_=prepared;
    rebuildNetwork();
}
void NetworkWidget::setVisibleLevels(int levels) {
    if (visibleLevels_==levels) return;
    visibleLevels_=levels;
    emit visibleLevelsChanged(levels);
    if (!data_.project.tasks.isEmpty()) rebuildNetwork();
}
void NetworkWidget::rebuildNetwork() {
    const auto &project=data_.project;
    const auto &schedule=project.schedule;
    network_={};
    QSet<int> summaries;
    QSet<int> scheduled;
    if (visibleLevels_<=0) {
        network_.tasks=pf::leafScheduledTasks(project.tasks,schedule);
        for (const auto &task : std::as_const(network_.tasks)) {
            network_.sourceToDisplay[task.id]=task.id;
            scheduled.insert(task.id);
        }
    } else {
        int summaryId=0;
        for (const auto &row : data_.rows()) {
            const auto span=schedule.dates.value(row.id);
            const bool hasDates=span.start.isValid() && span.finish.isValid();
            if (row.depth>=visibleLevels_) {
                if (hasDates && scheduled.contains(summaryId)) network_.sourceToDisplay[row.id]=summaryId;
                continue;
            }
            if (row.summary && row.depth<visibleLevels_-1) continue;
            summaryId=row.id;
            if (!hasDates) continue;
            if (row.summary) summaries.insert(row.id);
            scheduled.insert(row.id);
            network_.sourceToDisplay[row.id]=row.id;
            network_.tasks.append(data_.tasks.value(row.id));
        }
        auto order=[&](const pf::Activity &task) {
            return std::tuple(schedule.dates[task.id].start,task.sortOrder,task.id);
        };
        std::sort(network_.tasks.begin(),network_.tasks.end(),
                  [&](const auto &a,const auto &b) { return order(a)<order(b); });
    }

    QMap<QPair<int,int>,qsizetype> summaryLinks;
    for (auto relation : project.dependencies) {
        relation.predecessor=network_.sourceToDisplay.value(relation.predecessor,relation.predecessor);
        relation.successor=network_.sourceToDisplay.value(relation.successor,relation.successor);
        if (!scheduled.contains(relation.predecessor) || !scheduled.contains(relation.successor)) continue;
        if (summaries.contains(relation.predecessor) || summaries.contains(relation.successor)) {
            if (relation.predecessor==relation.successor) continue;
            const auto key=qMakePair(relation.predecessor,relation.successor);
            if (summaryLinks.contains(key)) {
                ++network_.dependencies[summaryLinks[key]].collapsedCount;
                continue;
            }
            summaryLinks.insert(key,network_.dependencies.size());
            relation.lagDays=0;
        }
        network_.dependencies.append({relation,1});
    }
    lanes_=pf::assignTimeLanes(network_.tasks,schedule);links_.clear();criticalIds_.clear();criticalPairs_.clear();QVector<int> ids;
    const auto &display=scheduled;
    for(const auto &task:network_.tasks)ids.append(task.id);dates_=data_.dateRange(ids);if(!ids.isEmpty()){auto first=project.schedule.dates[ids.first()].start.date(),last=project.schedule.dates[ids.first()].finish.date();for(int id:ids){first=std::min(first,project.schedule.dates[id].start.date());last=std::max(last,project.schedule.dates[id].finish.date());}dates_={first.addDays(-1),last.addDays(2)};}
    for(int id:data_.critical.taskIds){int mapped=network_.sourceToDisplay.value(id,id);if(display.contains(mapped))criticalIds_.insert(mapped);}
    for(const auto &[left,right]:data_.critical.processLinks){int a=network_.sourceToDisplay.value(left,left),b=network_.sourceToDisplay.value(right,right);if(a==b || !display.contains(a) || !display.contains(b))continue;criticalPairs_.insert({a,b});}
    for (const auto &d : std::as_const(network_.dependencies)) {
        const auto &relation=d.relation;
        links_.append({relation,d.collapsedCount,{},
                       criticalPairs_.contains({relation.predecessor,relation.successor}),
                       summaries.contains(relation.predecessor) || summaries.contains(relation.successor)});
    }
    eventNumbers_.clear();
    layoutError_.clear();
    using Event=QPair<int,bool>;QMap<Event,QVector<Event>> outgoing;QMap<Event,int> degrees;QMap<Event,QDateTime> times;
    auto event=[&](int id,bool finish){return Event{id,finish && project.schedule.dates[id].start!=project.schedule.dates[id].finish};};
    auto edge=[&](Event from,Event to){if(from==to)return;outgoing[from].append(to);++degrees[to];};
    for(const auto &task:network_.tasks){auto start=event(task.id,false),finish=event(task.id,true);degrees[start]+=0;degrees[finish]+=0;times[start]=project.schedule.dates[task.id].start;times[finish]=project.schedule.dates[task.id].finish;edge(start,finish);}
    // Dependencies between child activities are display annotations after projection to summaries.
    // The projected links can form a cycle even when the underlying activity graph is acyclic.
    for(const auto &link:links_){if(link.summary)continue;const auto &d=link.relation;edge(event(d.predecessor,true),event(d.successor,false));}
    for (const auto &[left, right, kind] : data_.critical.drivingLinks) {
        const int a = network_.sourceToDisplay.value(left, left);
        const int b = network_.sourceToDisplay.value(right, right);
        if (a == b || !display.contains(a) || !display.contains(b) || criticalPairs_.contains({a,b})) continue;
        const auto label=kind=="resource"?QStringLiteral("资源驱动"):kind=="release"?QStringLiteral("释放事件"):
            kind=="space"?QStringLiteral("空间状态"):kind=="material"?QStringLiteral("材料到货"):QStringLiteral("开放事件");
        if (summaries.contains(a) || summaries.contains(b)) {
            links_.append({{a,b},1,label,true,true});
            criticalPairs_.insert({a,b});
            continue;
        }
        const auto from = event(a, true), to = event(b, false);
        // Inferred drivers are annotations. Keep the explicit constraints if a driver would close a cycle.
        QSet<Event> visited;
        QVector<Event> pending{to};
        while (!pending.isEmpty() && !visited.contains(from)) {
            const auto current = pending.takeLast();
            if (visited.contains(current)) continue;
            visited.insert(current);
            const auto next = outgoing.constFind(current);
            if (next != outgoing.cend()) pending += *next;
        }
        if (visited.contains(from)) continue;
        edge(from, to);
        links_.append({{a,b},1,label,true});
        criticalPairs_.insert({a,b});
    }
    // Keep the same (time, event) order without re-sorting every remaining event.
    std::set<std::pair<QDateTime,Event>> ready;
    for(auto it=degrees.cbegin();it!=degrees.cend();++it)
        if(!it.value())ready.emplace(times.value(it.key()),it.key());
    QMap<Event,int> numbers;
    int number=1;
    while(!ready.empty()){
        auto current=ready.begin()->second;
        ready.erase(ready.begin());
        numbers[current]=++number;
        for(auto next:outgoing.value(current))
            if(--degrees[next]==0)ready.emplace(times.value(next),next);
    }
    if (numbers.size() != degrees.size()) layoutError_ = QStringLiteral("网络图约束存在循环，请在「约束关系」中检查。");
    else for(const auto &task:network_.tasks)eventNumbers_[task.id]={numbers[event(task.id,false)],numbers[event(task.id,true)]};
    scaleChanged();updateScrollbars();viewport()->update();
}
void NetworkWidget::setShowCriticalPath(bool show){showCritical_=show;viewport()->update();}
QSize NetworkWidget::fullContentSize() const {int count=0;for(int lane:lanes_)count=std::max(count,lane+1);return {int(std::ceil(LeftMargin+(dates_.first.daysTo(dates_.second)+1)*dayWidth()+RightMargin)),HeaderHeight+std::max(1,count)*LaneHeight+56};}
double NetworkWidget::timeX(QDateTime value) const{return LeftMargin+pf::civil(dates_.first,QTime(0,0)).secsTo(value)/86400.0*dayWidth();}
void NetworkWidget::scaleChanged(){nodes_.clear();if(!layoutError_.isEmpty())return;for(const auto &task:network_.tasks){auto span=data_.project.schedule.dates.value(task.id);double x1=timeX(span.start),x2=timeX(span.finish),y=HeaderHeight+lanes_.value(task.id)*LaneHeight+68;nodes_[task.id]={{x1,y},{x2,y},task.type==pf::ActivityType::Milestone?QRectF(x1-9,y-10,18,20):QRectF(x1,y-9,std::max(5.0,x2-x1),18)};}}
void NetworkWidget::paintHeader(QPainter &p,QRectF clip) const {
    p.fillRect(QRectF(0,20,fullContentSize().width(),HeaderHeight-20),QColor("#F8FAFC"));auto f=font();f.setPointSize(8);p.setFont(f);int first=std::max(0,int(std::floor((clip.left()-LeftMargin)/dayWidth()))-7),last=std::min(int(dates_.first.daysTo(dates_.second)),int(std::ceil((clip.right()-LeftMargin)/dayWidth())));
    for(int day=first;day<=last;++day){auto date=dates_.first.addDays(day);double x=LeftMargin+day*dayWidth();p.setPen(QColor("#E6EAEE"));p.drawLine(QPointF(x,48),QPointF(x,HeaderHeight));p.setPen(QColor("#344955"));if(dayWidth()>=34)p.drawText(QRectF(x,50,dayWidth(),29),Qt::AlignCenter,date.toString("MM/dd"));else if(date.dayOfWeek()==1)p.drawText(QRectF(x+2,52,80,24),Qt::AlignLeft|Qt::AlignVCenter,date.toString("MM/dd"));}
    auto month=QDate(dates_.first.year(),dates_.first.month(),1);f.setPointSize(9);f.setBold(true);p.setFont(f);
    while(month<=dates_.second){auto next=month.addMonths(1);auto from=std::max(month,dates_.first),until=std::min(next,dates_.second.addDays(1));double x=LeftMargin+dates_.first.daysTo(from)*dayWidth(),width=from.daysTo(until)*dayWidth();p.setPen(QColor("#9FB0BB"));p.setBrush(Qt::NoBrush);p.drawRect(QRectF(x,20,width,28));p.setPen(QColor("#263238"));p.drawText(QRectF(x,20,width,28),Qt::AlignCenter,QStringLiteral("%1年%2月").arg(month.year()).arg(month.month()));month=next;}
}
void NetworkWidget::paintTitle(QPainter &p,int width) const {p.fillRect(QRect(0,0,width,20),QColor("#EFF3F6"));p.setPen(QColor("#17324D"));auto f=font();f.setPointSize(9);f.setBold(true);p.setFont(f);p.drawText(QRect(10,0,width-20,20),Qt::AlignVCenter,style_==Style::SingleNode?"单代号时标网络图  ·  方框为活动，箭线为约束":"双代号时标网络图  ·  圆圈为事件，实箭线为工作");}
void NetworkWidget::paintBody(QPainter &p,QRectF clip) const {
    if (!layoutError_.isEmpty()) {
        p.fillRect(clip, Qt::white);
        p.setPen(activityColor);
        p.drawText(clip.adjusted(16, 12, -16, -12), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, layoutError_);
        return;
    }
    auto size=fullContentSize();p.setRenderHint(QPainter::Antialiasing);p.fillRect(clip,Qt::white);int first=std::max(0,int(std::floor((clip.left()-LeftMargin)/dayWidth()))),last=std::min(int(dates_.first.daysTo(dates_.second)),int(std::ceil((clip.right()-LeftMargin)/dayWidth())));
    for(int day=first;day<=last;++day){auto date=dates_.first.addDays(day);double x=LeftMargin+day*dayWidth();if(!data_.calendar.isWorkingDay(date))p.fillRect(QRectF(x,HeaderHeight,dayWidth(),size.height()-HeaderHeight),QColor("#F4F6F7"));p.setPen(QColor("#E6EAEE"));p.drawLine(QPointF(x,HeaderHeight),QPointF(x,size.height()));}
    auto f=font();f.setPointSize(9);
    // Draw constraints first; event circles and work arrows remain in the foreground.
    for(const auto &link:links_){const auto &d=link.relation;if(!nodes_.contains(d.predecessor) || !nodes_.contains(d.successor))continue;const auto &a=nodes_[d.predecessor],&b=nodes_[d.successor];auto start=a.finish,end=b.start;QRectF bounds(start,end);if(!bounds.normalized().adjusted(-65,-35,65,25).intersects(clip))continue;bool critical=showCritical_ && link.critical;auto color=critical?criticalColor:relationColor;arrow(p,start,end,color,critical?2.4:1.2,true);double bend=std::min(start.y(),end.y())+44;QString label=link.driverLabel.isEmpty()?QStringLiteral("FS"):link.driverLabel;if(d.lagDays)label+=QStringLiteral(" +%1%2").arg(d.lagDays).arg(d.calendar==pf::LagCalendar::Workday?QStringLiteral("工作日"):QStringLiteral("自然日"));if(link.summary)label.prepend(QStringLiteral("汇总 "));if(link.count>1)label+=QStringLiteral(" ×%1").arg(link.count);f.setPointSize(7);f.setBold(false);p.setFont(f);p.setPen(color);p.drawText(QRectF((start.x()+end.x())/2-65,bend+1,130,16),Qt::AlignCenter,label);}
    if(network_.tasks.isEmpty())return;QDateTime start,finish;for(const auto &task:network_.tasks){auto span=data_.project.schedule.dates[task.id];if(!start.isValid() || span.start<start)start=span.start;if(!finish.isValid() || span.finish>finish)finish=span.finish;}
    for(bool ending:{false,true}){double x=timeX(ending?finish:start);QColor color=ending?criticalColor:QColor("#2E7D32");p.setPen(QPen(color,1.5,Qt::DashDotLine));p.drawLine(QPointF(x,HeaderHeight),QPointF(x,size.height()-12));f.setPointSize(8);f.setBold(true);p.setFont(f);p.drawText(QRectF(x+4,HeaderHeight+2,90,20),ending?QStringLiteral("项目完成"):QStringLiteral("项目开始"));}
    QSet<int> incomingStarts,outgoingFinishes;for(const auto &link:links_){const auto &d=link.relation;incomingStarts.insert(d.successor);outgoingFinishes.insert(d.predecessor);}
    QPointF begin(timeX(start),HeaderHeight+18),end(timeX(finish),HeaderHeight+18);int lastNumber=0;
    for(const auto &task:network_.tasks){auto pair=eventNumbers_[task.id];lastNumber=std::max(lastNumber,pair.second);bool critical=showCritical_ && criticalIds_.contains(task.id);auto color=critical?criticalColor:relationColor;if(!incomingStarts.contains(task.id))arrow(p,begin,nodes_[task.id].start,color,critical?2:1,true,true);if(!outgoingFinishes.contains(task.id))arrow(p,nodes_[task.id].finish,end,color,critical?2:1,true,true);}
    auto boundary=[&](QPointF point,int number){p.setPen(QPen(activityColor,1.5));p.setBrush(Qt::white);if(style_==Style::SingleNode)p.drawRect(QRectF(point.x()-12,point.y()-10,24,20));else p.drawEllipse(point,10,10);auto f=font();f.setPixelSize(11);f.setBold(false);p.setFont(f);p.drawText(QRectF(point.x()-12,point.y()-10,24,20),Qt::AlignCenter,style_==Style::SingleNode?(number==1?QStringLiteral("St"):QStringLiteral("Fin")):QString::number(number));};boundary(begin,1);boundary(end,lastNumber+1);

    for(const auto &task:network_.tasks){
        const auto &node=nodes_[task.id];if(!node.body.adjusted(-160,-36,160,30).intersects(clip))continue;
        bool critical=showCritical_ && criticalIds_.contains(task.id);QColor color=critical?criticalColor:activityColor;double span=node.finish.x()-node.start.x();double radius=std::clamp(span/4.0,4.0,10.0);if(task.type==pf::ActivityType::Milestone)radius=10;
        p.setPen(QPen(color,critical?2.6:1.4));p.setBrush(color);
        if(style_==Style::DoubleArrow && span>radius*2){auto left=node.start+QPointF(radius,0),right=node.finish-QPointF(radius,0);p.drawLine(left,right);p.drawPolygon(QPolygonF{right,right+QPointF(-7,-3.5),right+QPointF(-7,3.5)});}
        auto circle=[&](QPointF point,int number){p.setPen(QPen(color,critical?2.2:1.3));p.setBrush(Qt::white);p.drawEllipse(point,radius,radius);auto font=this->font();font.setPixelSize(radius<7?8:11);p.setFont(font);p.setPen(activityColor);p.drawText(QRectF(point.x()-radius,point.y()-radius,radius*2,radius*2),Qt::AlignCenter,QString::number(number));};
        if(style_==Style::SingleNode){
            double width=std::max(30.0,span),center=(node.start.x()+node.finish.x())/2;p.setPen(QPen(color,critical?2.2:1.3));p.setBrush(Qt::white);p.drawRect(QRectF(center-width/2,node.start.y()-12,width,24));auto numberFont=font();numberFont.setPixelSize(11);p.setFont(numberFont);p.setPen(activityColor);p.drawText(QRectF(center-width/2,node.start.y()-12,width,24),Qt::AlignCenter,QString::number(task.id));
        }else{circle(node.start,eventNumbers_[task.id].first);if(node.finish!=node.start)circle(node.finish,eventNumbers_[task.id].second);}
        f.setPointSize(9);f.setBold(critical);p.setFont(f);p.setPen(activityColor);double width=std::clamp(span,110.0,260.0),center=(node.start.x()+node.finish.x())/2;
        const bool summary=!data_.childIds(task.id).isEmpty();
        p.drawText(QRectF(center-width/2,node.start.y()-33,width,22),Qt::AlignCenter,p.fontMetrics().elidedText(task.displayName(summary,data_.project.resourcePool),Qt::ElideRight,int(width)));
        f.setBold(false);f.setPointSize(8);p.setFont(f);
        QString duration;
        if (summary) {
            const auto dates=data_.project.schedule.dates.value(task.id);
            duration=QStringLiteral("%1 自然日 · 汇总").arg(pf::WorkCalendar::naturalDaysBetween(dates.start.date(),dates.finish.date()));
        } else if (task.type==pf::ActivityType::Milestone) {
            duration=QStringLiteral("事件 / 0");
        } else {
            duration=QStringLiteral("%1工日 · %2").arg(task.durationMinutes/480.0,0,'g',4)
                .arg(pf::token(task.calendar)=="elapsed"?QStringLiteral("自然连续"):QStringLiteral("工作日历"));
        }
        p.drawText(QRectF(center-width/2,node.start.y()+12,width,18),Qt::AlignCenter,duration);
    }

}
void NetworkWidget::paintFull(QPainter &p,QRect clip) const {p.save();p.setClipRect(clip);paintBody(p,clip);paintHeader(p,clip);paintTitle(p,fullContentSize().width());p.restore();}
void NetworkWidget::paintEvent(QPaintEvent *) {
    QPainter p(viewport());p.fillRect(viewport()->rect(),Qt::white);int x=horizontalScrollBar()->value(),y=verticalScrollBar()->value();p.save();p.setClipRect(QRect(0,HeaderHeight,viewport()->width(),std::max(0,viewport()->height()-HeaderHeight)));p.translate(-x,-y);paintBody(p,QRectF(x,y+HeaderHeight,viewport()->width(),viewport()->height()-HeaderHeight));p.restore();p.save();p.setClipRect(QRect(0,20,viewport()->width(),HeaderHeight-20));p.translate(-x,0);paintHeader(p,QRectF(x,20,viewport()->width(),HeaderHeight-20));p.restore();paintTitle(p,viewport()->width());p.setPen(QColor("#AAB8C0"));p.drawLine(0,HeaderHeight,viewport()->width(),HeaderHeight);
}
void NetworkWidget::exportFullImage(const QString &path) const {if(!layoutError_.isEmpty())throw std::invalid_argument(layoutError_.toStdString());if(network_.tasks.isEmpty())throw std::invalid_argument("当前没有可导出的活动");auto size=fullContentSize();if(size.width()>30000 || size.height()>30000 || qint64(size.width())*size.height()>180000000)throw std::invalid_argument("时标网络图尺寸过大，请先缩小横向比例");exportChartPng(path,size,[this](QPainter &p,QRect clip){paintFull(p,clip);});}
void NetworkWidget::mouseMoveEvent(QMouseEvent *event){auto point=event->position()+QPointF(horizontalScrollBar()->value(),verticalScrollBar()->value());for(auto it=nodes_.cbegin();it!=nodes_.cend();++it)if(it->body.adjusted(-5,-6,5,6).contains(point)){auto span=data_.project.schedule.dates.value(it.key());setToolTip(data_.tasks[it.key()].displayName(!data_.childIds(it.key()).isEmpty(),data_.project.resourcePool)+"\n开始："+span.start.toString("yyyy-MM-dd HH:mm")+"\n完成："+span.finish.toString("yyyy-MM-dd HH:mm")+"\n关键活动："+(criticalIds_.contains(it.key())?QStringLiteral("是"):QStringLiteral("否")));break;}ChartView::mouseMoveEvent(event);}


int NetworkWidget::hitTaskAt(const QPoint &viewportPosition,bool *ambiguous) const{
    if(ambiguous)*ambiguous=false;
    if(viewportPosition.y()<HeaderHeight)return 0;
    QPointF point(viewportPosition.x()+horizontalScrollBar()->value(),
                  viewportPosition.y()+verticalScrollBar()->value());
    if(layoutError_.size())return 0;
    int found=0;
    for(auto it=nodes_.cbegin();it!=nodes_.cend();++it){
        if(!it->body.adjusted(-5,-6,5,6).contains(point))continue;
        if(found){if(ambiguous)*ambiguous=true;return 0;}
        found=it.key();
    }
    return found;
}
bool NetworkWidget::revealTask(int id){
    if(!data_.project.schedule.dates.contains(id))return false;
    // The network projects summaries and leaf tasks only. Switch to all levels
    // when the current level filter hides the requested activity.
    if(!nodes_.contains(id) && visibleLevels_>0){
        setVisibleLevels(0);
    }
    return nodes_.contains(id);
}
