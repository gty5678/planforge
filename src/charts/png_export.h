#pragma once
#include <QRect>
#include <QString>
#include <functional>
class QPainter;
// Atomic, strip-rendered PNG output; painter coordinates are the full image.
void exportChartPng(const QString &path,QSize size,const std::function<void(QPainter&,QRect)> &paint);
