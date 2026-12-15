#pragma once
#include <QJsonObject>

// The only nondeterministic field of a successful solve.
inline QJsonObject businessResult(QJsonObject doc){
    if(doc.contains("search")){
        auto search=doc["search"].toObject();
        search.remove("elapsed_ms");
        doc["search"]=search;
    }
    return doc;
}
