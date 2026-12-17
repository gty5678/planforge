#pragma once
#include "planforge/text/project_document.h"
#include <QWidget>
#include <QTimer>
#include <QThreadPool>
class QPlainTextEdit;
class QTreeWidget;
class QPushButton;
class QLabel;

namespace pf::ui {
class SourceEditor final:public QWidget {
public:
    explicit SourceEditor(text::ProjectDocument &document,QWidget *parent=nullptr);
    std::function<void()> changed,commit,discard,renamed;
    std::function<void(bool)> history;
    bool dirty() const {return state!=Clean;}
    bool canApply() const;
    void sync(bool reset=false);
    void bind(quint64 epoch);
    std::optional<QByteArray> localBytes() const {return stale() || converted ? std::nullopt : candidate();}
    void showHelp(bool examples=false);
    void exportDraft();
    bool exportTo(const QString &target);
    static QThreadPool &validationPool();
    bool localSession() const {return local || repairing;}
    quint64 editGeneration() const {return serial;}
    void startRepair(QString file,QByteArray original,quint64 session=0);
    bool apply();
    std::function<void(const text::Record &)> navigate;
    struct NavigationTarget {quint64 epoch,revision;text::Record row;};
    NavigationTarget target(const text::Record &r) const {return {epoch,doc.revision(),r};}
    bool locate(const NavigationTarget &target);
    bool locateRecord(const text::Record &r){return locate(target(r));}
private:
    class SourceTools *tools;

    void findReferences();
    void formatDocument();
    void navigateLine(int line);
    enum State {Clean,Pending,Valid,Invalid,Conflict} state=Clean;
    text::ProjectDocument &doc;
    QPlainTextEdit *editor;
    QTreeWidget *issues;
    QPushButton *check,*submit,*resetButton,*exportButton;
    QLabel *status;
    QTimer delay;
    bool local=false,loading=false,repairing=false,converted=false;
    quint64 epoch=0;
    struct Ticket {
        quint64 epoch,revision,serial;
        QString path;
        bool repair;
        bool operator==(const Ticket &) const =default;
    };
    Ticket ticket() const {return {epoch,revision,serial,path,repairing};}
    std::optional<Ticket> validated;
    std::optional<Ticket> indexed;
    text::ReferenceIndex symbols;
    text::ForwardReferences outgoing;
    QByteArray checkedBytes;
    struct LineMap {
        struct Patch {int line; QByteArray before,after;};
        QMap<int,Patch> patches;
        int depth=0;
        bool fresh=false,ok=true;
        QByteArray styles;
        void change(int steps,int line,int lost,int count);
    } lines;
    quint64 revision=0,serial=0;
    QString path,shadow,originalText;
    QByteArray base;
    void load();
    void updateState(State next);
    void validate();
    void report(const QVector<text::Diagnostic> &errors);
    std::optional<QByteArray> candidate() const;
    bool confirmConversion(bool fallback=false);
    bool stale() const;
    bool eventFilter(QObject *,QEvent *) override;
};
}
