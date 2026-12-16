#pragma once
#include <QTreeWidget>
#include <functional>
#include <optional>
class TaskTree:public QTreeWidget {
    Q_OBJECT
public:
    enum Column {Name,Type,Template,Noise,Trade,Crew,Duration,Space,Resources,Earliest,Start,Finish,Reason,Notes,ColumnCount};
    explicit TaskTree(QWidget *parent=nullptr);
    quint64 viewGeneration=0;
    std::function<void(int,std::optional<int>,std::optional<int>)> moveRequested;
protected:
    void startDrag(Qt::DropActions actions) override;
    void dropEvent(QDropEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
private:
    quint64 dragGeneration=0;
    std::optional<int> dragged_;
    static std::optional<int> id(QTreeWidgetItem *item);
};
