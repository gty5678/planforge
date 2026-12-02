#pragma once

#include "planforge/database.h"

inline QVector<pf::WorkfaceSplit> workfaceSplits(pf::Database &db,int count,int minutes) {
    QVector<pf::WorkfaceSplit> result;
    pf::Resource face;
    face.type=pf::ResourceType::Workface;
    for(int i=0;i<count;++i) {
        face.name=QStringLiteral("作业面 %1").arg(i+1);
        result.append({db.addResource(face),minutes});
    }
    return result;
}
