#pragma once
#include "pfl.h"
namespace pf::text {
QJsonObject capabilities();
QString sha256(const QByteArray &bytes);
struct Presentation {
    CriticalPathResult chain;
    QJsonObject report;
};
Presentation verifyPresentation(const Input &,const ScheduleResult &,const QString &snapshotHash,
                                const QByteArray &resultBytes,const QByteArray &output,const QByteArray &view);
}
