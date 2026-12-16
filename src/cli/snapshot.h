#pragma once
#include "planforge/text/pfl.h"
namespace pf::snapshot {
text::ParseResult readFile(const QString &path);
bool sameFile(const QString &input,const QString &output);
}
