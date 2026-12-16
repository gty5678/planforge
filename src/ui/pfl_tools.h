#pragma once
#include "planforge/text/project_document.h"
#include <QWidget>
#include <QTimer>
#include <atomic>
#include <memory>
#include <QTextBlock>
class QPlainTextEdit;
class QTreeWidget;
class QTreeWidgetItem;
class QLineEdit;
class QCheckBox;
class QLabel;
class QListWidget;
class QMessageBox;
namespace pf::ui {
void acceptPreview(QWidget *owner,text::ProjectDocument &doc,text::ProjectDocument &&candidate);
void previewDiff(QMessageBox &box,const QByteArray &a,const QByteArray &b,QStringList details={});
QString sourceDiff(const QByteArray &before,const QByteArray &after,int limit=500);
class SourceTools final:public QWidget {
public:
    explicit SourceTools(QWidget *parent);
    ~SourceTools() override;
    std::function<std::optional<QByteArray>()> rawDraft;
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
    quint64 searchId=0,replacementId=0;
    std::shared_ptr<std::atomic_bool> active;
    bool ready=false;
    int requestedStep=0;
    void invalidateSearch(int delay);
    void search();
    void step(bool reverse);
    void replace(bool all);
};
}
