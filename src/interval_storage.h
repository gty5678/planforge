#pragma once
#include "planforge/model.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QVariant>
#include <stdexcept>
namespace pf::detail {
inline QVariant encodeIntervals(const std::optional<QVector<Span>> &intervals) {
    if(!intervals)return QVariant(QMetaType::fromType<QString>());
    QJsonArray result;
    for(const auto &span:*intervals){if(!span.start.isValid() || !span.finish.isValid() || span.finish<span.start)throw std::invalid_argument("排程工作时段无效");result.append(QJsonArray{span.start.toString(Qt::ISODateWithMs),span.finish.toString(Qt::ISODateWithMs)});}
    return QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact));
}
inline std::optional<QVector<Span>> decodeIntervals(const QVariant &value) {
    if(value.isNull())return std::nullopt;QJsonParseError error;auto document=QJsonDocument::fromJson(value.toString().toUtf8(),&error);if(error.error!=QJsonParseError::NoError || !document.isArray())throw std::runtime_error("排程工作时段数据损坏");QVector<Span> result;
    for(auto entry:document.array()){auto pair=entry.toArray();if(!entry.isArray() || pair.size()!=2 || !pair[0].isString() || !pair[1].isString())throw std::runtime_error("排程工作时段数据损坏");auto start=QDateTime::fromString(pair[0].toString(),Qt::ISODateWithMs),finish=QDateTime::fromString(pair[1].toString(),Qt::ISODateWithMs);if(!start.isValid() || !finish.isValid() || finish<start)throw std::runtime_error("排程工作时段数据损坏");result.append({civil(start.date(),start.time()),civil(finish.date(),finish.time())});}return result;
}
}
