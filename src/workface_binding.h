#pragma once

#include "planforge/database.h"

namespace pf {
inline constexpr auto workfaceResourcesSql =
    "SELECT r.id,r.name,r.enabled FROM resources r WHERE r.resource_type='workface' OR "
    "(r.resource_type='access' AND EXISTS (SELECT 1 FROM path_segments p WHERE p.resource_id=r.id AND p.is_workface=1))";

inline Rows taskWorkfaces(DatabaseSession &session) {
    return session.rows(QStringLiteral("SELECT d.task_id,w.id AS workface_id,w.name FROM task_resource_demands d JOIN (%1) w ON w.id=d.resource_id")
        .arg(QString::fromLatin1(workfaceResourcesSql)));
}
}
