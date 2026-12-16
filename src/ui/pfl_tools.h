#pragma once
#include "planforge/text/project_document.h"
#include <QWidget>
#include <QTimer>
#include <QTextBlock>
class QPlainTextEdit;
class QTreeWidget;
class QTreeWidgetItem;
class QLineEdit;
class QCheckBox;
class QLabel;
class QListWidget;
namespace pf::ui {
QString sourceDiff(const QByteArray &before,const QByteArray &after,int limit=500);
class SourceTools final:public QWidget {
public:
    explicit SourceTools(QWidget *parent);
    QPlainTextEdit *edit;
    std::function<void()> format,transaction,draft;
    std::function<void(int)> locate;
    std::function<const text::Document *()> validRows;
    void jump(int line,int column=1);
    void reveal(int line);
    void complete();
    void rebuild();
    void unfold();
    text::Document records();
    void resetIndex();
    void showDiff(QString title,const QByteArray &a,const QByteArray &b,bool navigable);
private:
    struct Section {QTextBlock block; QString name; bool folded=false;};
    QList<Section> sections;
    text::Document index;
    QHash<QString,QList<int>> links;
    QHash<int,QTreeWidgetItem *> children;
    QTimer debounce,searchDelay;
    QTreeWidget *tree;
    QLineEdit *filter,*query,*replacement;
    QCheckBox *exact,*word,*regex;
    QLabel *count;
    QListWidget *related;
    QList<QPair<int,int>> hits;
    void sync();
    void fold(int i,bool hide);
    void search();
    void step(bool reverse);
    void replace(bool all);
};
}
