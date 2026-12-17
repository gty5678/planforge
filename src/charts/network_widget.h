#pragma once
#include "chart_data.h"
#include "chart_view.h"
#include "planforge/network_data.h"
class QPainter;
struct NetworkNodeGeometry {QPointF start;QPointF finish;QRectF body;};
struct NetworkLink {pf::Dependency relation;int count=1;QString driverLabel;bool critical=false;bool summary=false;};
class NetworkWidget:public ChartView {
    Q_OBJECT
public:
    enum class Style { DoubleArrow, SingleNode };
    static constexpr int HeaderHeight=82,LaneHeight=100,LeftMargin=54,RightMargin=80;
    explicit NetworkWidget(QWidget *parent=nullptr,Style style=Style::DoubleArrow);
    Style style() const{return style_;}
    void setData(const ChartProject &project);
    void setPreparedData(const ChartData &data);
    void setVisibleLevels(int levels);
    void setShowCriticalPath(bool show);
    QSize fullContentSize() const override;
    void exportFullImage(const QString &path) const;
    pf::NetworkData networkData() const{return network_;}
    QMap<int,int> lanes() const{return lanes_;}
    QMap<int,NetworkNodeGeometry> nodeGeometry() const{return nodes_;}
    QVector<NetworkLink> links() const{return links_;}
    QSet<int> criticalTaskIds() const{return criticalIds_;}
    QMap<int,QPair<int,int>> eventNumbers() const{return eventNumbers_;}
    int hitTaskAt(const QPoint &viewportPosition,bool *ambiguous=nullptr) const;
    bool revealTask(int id);
    int visibleLevels() const{return visibleLevels_;}
signals:
    void visibleLevelsChanged(int levels);
protected:
    void paintEvent(QPaintEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void scaleChanged() override;
private:
    Style style_;
    ChartData data_;
    pf::NetworkData network_;
    QMap<int,int> lanes_;
    QMap<int,NetworkNodeGeometry> nodes_;
    QMap<int,QPair<int,int>> eventNumbers_;
    QSet<int> criticalIds_;
    QSet<QPair<int,int>> criticalPairs_;
    QVector<NetworkLink> links_;
    QString layoutError_;
    QPair<QDate,QDate> dates_;
    bool showCritical_=true;
    int visibleLevels_=0;
    void rebuildNetwork();
    double timeX(QDateTime time) const;
    void paintHeader(QPainter &painter,QRectF clip) const;
    void paintBody(QPainter &painter,QRectF clip) const;
    void paintTitle(QPainter &painter,int width) const;
    void paintFull(QPainter &painter,QRect clip) const;
};
