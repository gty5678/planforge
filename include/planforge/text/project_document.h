#pragma once
#include "planforge/text/pfl.h"
#include <memory>
#include <functional>

namespace pf::text {
struct TaskMatch {
    enum Kind { Same, Changed, Uncertain, Removed, Added } kind;
    QString reason;
    bool compatible() const {return kind==Same || kind==Changed;}
};
TaskMatch matchTask(const Activity *before,const Activity *after);

class ProjectDocument {
public:
    QVector<Diagnostic> replaceText(quint64 expected,const QByteArray &candidate);
    QVector<Diagnostic> validateText(quint64 expected,const QByteArray &candidate) const;
    QVector<Diagnostic> repair(const QString &path,const QByteArray &original,const QByteArray &candidate);
    struct Change {
        std::optional<Record> before, after;
    };
    enum class SplitPolicy {
        Whole,   // initial split only; ambiguous supplements require an explicit choice
        CopyCommon, // explicitly copy matching external links shared by all children
        AddOnly  // explicit supplement mode: add workfaces without inheriting external constraints
    };
    struct ProcessDetachPlan {
        QVector<Change> changes;
        QVector<Diagnostic> diagnostics;
        QStringList disappearedEdges, solidifiedEdges, affectedTasks, removedRecords;
    };
    QVector<Diagnostic> applyChanges(quint64 expected,const QVector<Change> &changes,QString operation={});
    QVector<Diagnostic> changeTrade(quint64 expected,const QString &oldName,
                                    const QString &name,const QString &color,int order);
    QVector<Change> detachRoute(int id) const;
    ProcessDetachPlan planDetachProcess(int id,bool preserveDerived=true) const;
    QVector<Change> copyProcesses(const ProjectDocument &source,const QSet<int> &selection={}) const;
    QVector<Diagnostic> sequenceFaces(quint64 expected,int parent,const QVector<int> &ordered,
                                      int lag,LagCalendar calendar);
    Document subtreeRecords(int root) const;
    QVector<Diagnostic> moveTask(int id,std::optional<int> parent,std::optional<int> before);
    int nextId(const QString &section) const;
    QVector<Diagnostic> create(const QString &path);
    QVector<Diagnostic> chainTasks(quint64 expected,const QVector<int> &ordered);
    QVector<Diagnostic> addTask(int id,const QString &name);
    QVector<int> taskDescendants(int taskId) const;
    using RelatedPlan=std::function<QVector<Change>(const Document &)>;
    ProjectDocument candidate() const;
    QVector<Diagnostic> editTask(const Activity &task,const QVector<int> &resources,
                                 bool syncTrade=false,bool splitTotal=false,bool syncProcess=false,RelatedPlan related={},
                                 bool syncCrew=false,bool syncResources=false);
    struct SummaryInfo {
        qint64 minutes=0;
        QVector<int> leaves;
        bool canDistribute=false;
    };
    SummaryInfo summaryInfo(int id) const;
    bool sameRevision(const ProjectDocument &other) const {
        return session_==other.session_ && revision_==other.revision_ && bytes_==other.bytes_;
    }
    QVector<Diagnostic> addEquipment(int id,const QString &name);
    QVector<Diagnostic> open(const QString &path);
    QVector<Diagnostic> save();
    // Deterministic test synchronization points around the final save checks.
    // saveRaceHook runs after staging and before the final content/identity scan,
    // saveCommitHook runs after that scan immediately before atomic replacement,
    // and saveRecoveryHook runs after a captured conflict before the external
    // version is preserved as a side copy. Callers must clear them after tests.
    inline static std::function<void()> saveRaceHook;
    inline static std::function<void()> saveCommitHook;
    inline static std::function<void()> saveRecoveryHook;
    ProjectDocument validationSnapshot() const;
    static QVector<Diagnostic> writeNewFile(const QString &path,const QByteArray &bytes);
    QVector<Diagnostic> saveAs(const QString &path);
    const QByteArray &savedBytes() const {return saved_;}
    QVector<Diagnostic> renameSymbol(quint64 expected,const Symbol &symbol,const QString &replacement);
    QVector<Diagnostic> mergeExternal(quint64 expected,const QByteArray &remote,const QByteArray &candidate);
    bool changedOnDisk() const;
    const Document &records() const {return syntax_;}
    QVector<Diagnostic> updateRecord(int index,const Record &record);
    QVector<Diagnostic> insertRecord(const Record &record);
    QVector<Diagnostic> removeRecord(int index);
    struct Part {QString name;int minutes;QSet<QString> resources{};};
    QVector<Diagnostic> refine(int parent,const QVector<Part> &parts,bool serial);
    QVector<Diagnostic> split(int parent,const QMap<int,int> &minutes,
                              SplitPolicy policy=SplitPolicy::Whole);
    QVector<Diagnostic> flow(int from,int to,int lagDays);
    QVector<Diagnostic> instantiate(int templateId,bool route,const QString &name,
                                    std::optional<int> parent={},QDateTime earliest={},bool singleTask=false);
    QVector<Diagnostic> approve(const ScheduleResult &result);
    QVector<Diagnostic> importBaseline(const QString &source,const Input &previous,
                                       const ScheduleResult &result,QStringList &preview);
    QString lastOperation() const;
    QString changeSummary() const;
    bool commitPreview(ProjectDocument &&candidate);
    // Commit a draft built from this document as one validated transaction/undo step.
    QVector<Diagnostic> commitCandidate(quint64 expected,const ProjectDocument &candidate,const QString &operation={});
    std::optional<QByteArray> previousBytes() const;
    qsizetype undoDepth() const {return cursor_;}
    bool canRedo() const {return cursor_<edits_.size();}
    bool undo();
    bool redo();
    QString filePath() const {return path_;}
    bool dirty() const { return bytes_!=saved_; }
    quint64 revision() const { return revision_; }
    const QByteArray &bytes() const { return bytes_; }
    std::optional<Input> snapshot() const { return input_; }

private:
    QVector<Diagnostic> splitImpl(int parent,const QMap<int,int> &minutes,SplitPolicy policy,
                                  const QVector<Part> &parts,bool serial);
    static QVector<Diagnostic> fileError(const QString &path,const QString &message);
    QVector<Diagnostic> writeBaseline(const Input &baseline);
    struct Edit {
        qsizetype offset;
        QByteArray before,after;
        QString name="编辑工程";
        bool renumberResources=false;
    };
    QVector<Diagnostic> apply(Edit edit);
    QVector<Diagnostic> append(const QString &section,const QString &record);
    QVector<Diagnostic> accept(QByteArray candidate,const QString &path,const Edit *edit=nullptr);
    bool replay(const Edit &edit,bool forward);
    QString path_;
    QByteArray bytes_,saved_;
    std::optional<Input> input_;
    Document syntax_;
    QVector<Edit> edits_;
    std::shared_ptr<const int> session_=std::make_shared<const int>(0);
    struct Base {
        std::shared_ptr<const int> session;
        quint64 revision;
        QByteArray bytes;
    };
    std::optional<Base> base_;
    bool reversed_=false,redone_=false;
    qsizetype cursor_=0;
    quint64 revision_=0;
};
}
