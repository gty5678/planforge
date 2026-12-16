#pragma once
#include "planforge/text/project_document.h"
#include <QWidget>
#include <QTimer>
class QPlainTextEdit;
class QTreeWidget;
class QPushButton;
class QLabel;

namespace pf::ui {
class SourceEditor final:public QWidget {
public:
    explicit SourceEditor(text::ProjectDocument &document,QWidget *parent=nullptr);
    std::function<void()> changed,commit,discard;
    std::function<void(bool)> history;
    bool dirty() const {return state!=Clean;}
    void sync(bool reset=false);
    void startRepair(QString file,QByteArray original);
    bool apply();
private:
    enum State {Clean,Pending,Valid,Invalid,Conflict} state=Clean;
    text::ProjectDocument &doc;
    QPlainTextEdit *editor;
    QTreeWidget *issues;
    QPushButton *check,*submit,*resetButton;
    QLabel *status;
    QTimer delay;
    bool busy=false,queued=false,loading=false,repairing=false;
    quint64 revision=0,serial=0;
    QString path,shadow,originalText;
    QByteArray base,endings,originalEndings;
    void load();
    void updateState(State next);
    void validate();
    void report(const QVector<text::Diagnostic> &errors);
    QByteArray candidate() const;
    bool stale() const;
    bool eventFilter(QObject *,QEvent *) override;
};
}
