#pragma once
#include "planforge/text/pfl.h"
namespace pf::snapshot {
enum class ImportPolicy { Strict, IndependentProject };
text::ParseResult readFile(const QString &path);
bool sameFile(const QString &input,const QString &output);
QJsonObject migrateFile(const QString &path,const QString &target,bool dry);
QByteArray exportFile(QString path);
QJsonObject importFile(text::Input input,QString target,bool dry,ImportPolicy policy=ImportPolicy::Strict);
}
