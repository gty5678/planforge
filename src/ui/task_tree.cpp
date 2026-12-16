#include "task_tree.h"
#include <QDropEvent>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QTimer>
TaskTree::TaskTree(QWidget *parent):QTreeWidget(parent) {
    setDragEnabled(true);setAcceptDrops(true);setDropIndicatorShown(true);setDragDropMode(QAbstractItemView::InternalMove);setDefaultDropAction(Qt::MoveAction);setDragDropOverwriteMode(false);setSelectionMode(QAbstractItemView::SingleSelection);
}
std::optional<int> TaskTree::id(QTreeWidgetItem *item){return item?std::optional<int>(item->data(0,Qt::UserRole).toInt()):std::nullopt;}
void TaskTree::startDrag(Qt::DropActions actions){dragGeneration=viewGeneration;dragged_=id(currentItem());QTreeWidget::startDrag(actions);dragged_.reset();}
void TaskTree::dropEvent(QDropEvent *event) {
    if(dragged_ && dragGeneration!=viewGeneration){event->ignore();return;}
    auto source=dragged_?dragged_:id(currentItem());if(!source){event->ignore();return;}
    auto *target=itemAt(event->position().toPoint());std::optional<int> parent,before;
    if(id(target)==source){event->ignore();return;}
    if(target && dropIndicatorPosition()!=OnViewport) {
        if(dropIndicatorPosition()==OnItem)parent=id(target);
        else {
            parent=id(target->parent());
            if(dropIndicatorPosition()==AboveItem)before=id(target);
            else {
                auto *container=target->parent();int start=container?container->indexOfChild(target)+1:indexOfTopLevelItem(target)+1;
                int count=container?container->childCount():topLevelItemCount();
                for(int i=start;i<count;++i){auto candidate=id(container?container->child(i):topLevelItem(i));if(candidate!=source){before=candidate;break;}}
            }
        }
    }
    auto *sourceItem=currentItem();
    if(id(sourceItem)==source && id(sourceItem->parent())==parent) {
        auto *container=sourceItem->parent()?sourceItem->parent():invisibleRootItem();
        auto *next=container->child(container->indexOfChild(sourceItem)+1);
        if(id(next)==before){event->ignore();return;}
    }
    event->acceptProposedAction();
    // Qt still owns the source drag item until dropEvent returns.
    QTimer::singleShot(0,this,[this,source,parent,before,view=viewGeneration]{if(view==viewGeneration && moveRequested)moveRequested(*source,parent,before);});
}
void TaskTree::mousePressEvent(QMouseEvent *event){if(event->button()==Qt::LeftButton && !itemAt(event->position().toPoint())){clearSelection();setCurrentItem(nullptr);}QTreeWidget::mousePressEvent(event);}
void TaskTree::mouseMoveEvent(QMouseEvent *event)
{
    const auto buttons = event->buttons();
    if (buttons != Qt::NoButton && buttons != Qt::LeftButton) {
        event->accept();
        return;
    }
    QTreeWidget::mouseMoveEvent(event);
}
void TaskTree::keyPressEvent(QKeyEvent *event){if(event->key()==Qt::Key_Escape){clearSelection();setCurrentItem(nullptr);event->accept();return;}QTreeWidget::keyPressEvent(event);}
