#include "common.h"
namespace pf::text {
ReferenceIndex references(const Document &rows,ForwardReferences *outgoing){
    if(outgoing)outgoing->clear();
    ReferenceIndex index;
    auto add=[&](Symbol key,Reference hit){
        index[key].append(hit);
        if(outgoing && !hit.definition)(*outgoing)[hit.at.line].append({key,hit});
    };
    QMap<QString,QMap<QString,QString>> hints;
    for(const auto &row:rows){
        const auto &s=row.at.section;
        if(!hints.contains(s))hints[s]=fieldHints(s);
        for(auto [k,f]:row.fields.asKeyValueRange()){
            if(s=="RESOURCES" && k=="skills" && f.value!="[]"){
                auto at=f.at;
                at.column+=int(f.quoted);
                int i=0;
                for(const auto &name:f.value.split(',')){
                    at.length=row.skillWidths.value(i++,int(name.size()));
                    add({"TRADES",name},{at,k,false});
                    at.column+=at.length+1;
                }
                continue;
            }
            bool def=defines(s,k);
            QString type=def?s:targetType(s,k,hints[s].value(k));
            if(type.isEmpty())continue;
            if(type=="activity")type=f.value.startsWith("EV")?"EVENTS":"TASKS";
            auto id=f.value;
            if(type!="TRADES" && id.toInt()>0)id=QString::number(id.toInt());
            add({type,id},{f.at,k,def});
        }
    }
    return index;
}
}
