#pragma once
#include "model.h"
namespace pf {
enum class PathNodeType { Junction, Entrance, Loading, Elevator, Stair, Workface };
enum class PathDirection { TwoWay, Forward };
QString token(PathNodeType value);
QString token(PathDirection value);
PathNodeType pathNodeType(const QString &value);
PathDirection pathDirection(const QString &value);
struct PathNode {int id=0;QString name;PathNodeType type=PathNodeType::Junction;QString notes{};};
struct PathSegment {
    int id=0;
    QString name;
    int fromNodeId=0;
    int toNodeId=0;
    PathDirection direction=PathDirection::TwoWay;
    double capacity=1;
    int travelMinutes=10;
    bool enabled=true;
    QString notes;
    bool isWorkface=false;
    QDate availableFrom;
    QDate availableUntil;
    std::optional<int> activationEventId;
    std::optional<int> deactivationEventId;
    int resourceId=0;
};
struct RouteTemplate {int id=0;QString name;QString defaultTrade=QStringLiteral("杂工");QString notes{};std::optional<int> alternativeRouteId=std::nullopt;};
struct RouteStep {int id=0;int routeId=0;int segmentId=0;int durationMinutes=0;double demand=1;bool reverse=false;int sortOrder=0;};
struct RouteInstance {int summaryId=0;QVector<int> children;};
}
