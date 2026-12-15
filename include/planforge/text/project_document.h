#pragma once
#include "planforge/text/pfl.h"

namespace pf::text {
class ProjectDocument {
public:
    QVector<Diagnostic> create(const QString &path);
    QVector<Diagnostic> addTask(int id,const QString &name);
    QVector<Diagnostic> addEquipment(int id,const QString &name);
    QVector<Diagnostic> open(const QString &path);
    QVector<Diagnostic> setDuration(int taskId,int minutes);
    QVector<Diagnostic> save();
    bool undo();
    bool redo();
    bool dirty() const { return bytes_!=saved_; }
    quint64 revision() const { return revision_; }
    const QByteArray &bytes() const { return bytes_; }
    std::optional<Input> snapshot() const { return input_; }

private:
    struct Edit {
        qsizetype offset;
        QByteArray before,after;
    };
    QVector<Diagnostic> apply(Edit edit);
    QVector<Diagnostic> append(const QString &section,const QString &record);
    QVector<Diagnostic> accept(QByteArray candidate,const QString &path);
    bool replay(const Edit &edit,bool forward);
    QString path_;
    QByteArray bytes_,saved_;
    std::optional<Input> input_;
    Document syntax_;
    QVector<Edit> edits_;
    qsizetype cursor_=0;
    quint64 revision_=0;
};
}
