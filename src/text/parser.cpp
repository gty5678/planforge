#include "planforge/text/pfl.h"
#include <QRegularExpression>

namespace pf::text {
QJsonObject Diagnostic::json() const {
    return {{"code",code},{"severity",severity},{"message",message},{"file",at.file},
            {"line",at.line},{"column",at.column},{"length",at.length},{"section",at.section},{"entity_id",at.entity}};
}

namespace {
// Position keys live outside the ASCII field-name alphabet.
const QMap<QString,QStringList> positions{
    {"TRADES",{}},{"PROCESSES",{"@id"}},{"WORK_STEPS",{"@id"}},
    {"STEP_LINKS",{"@id"}},{"PROCESS_LINKS",{"@id"}},{"PATH_NODES",{"@id"}},
    {"PATH_SEGMENTS",{"@id"}},{"ROUTES",{"@id"}},{"ROUTE_STEPS",{"@id"}},
    {"FORMAT",{}},{"PROJECT",{}},{"CALENDAR",{}},{"CALENDAR_EXCEPTIONS",{"@date"}},
    {"RESOURCES",{"@id"}},{"RESOURCE_AVAILABILITY",{"@id","@date"}},{"RESOURCE_CAPACITY",{"@id","@date"}},
    {"TASKS",{"@id"}},{"EVENTS",{"@id"}},{"DEPENDENCIES",{"@id","@arrow","@to"}},
    {"EXECUTION_MODES",{"@id"}},{"MODE_REQUIREMENTS",{"@id","@resource"}},{"MODE_SELECTION",{"@id"}},
    {"REQUIREMENTS",{"@id","@resource"}},{"ACTUALS",{"@id"}},{"ACTUAL_WORK",{"@id"}},
    {"ACTUAL_OCCUPANCY",{"@id","@resource"}},{"SPACE_STATE",{"@id"}},
    {"SPACE_EFFECTS",{"@id","@resource"}},{"SPACE_CONDITIONS",{"@id","@resource"}},
    {"MATERIALS",{"@id"}},{"DELIVERIES",{"@id"}},{"MATERIAL_DEMANDS",{"@id","@material"}},
    {"ACTUAL_CONSUMPTION",{"@id","@material"}},{"PREVIOUS_PLAN",{"@id"}}
};
bool blank(QChar c){return c==' ' || c=='\t';}
Record scan(QStringView line,Location at) {
    Record row{at,{}};
    const auto keys=positions.value(at.section);
    int i=0,pos=0;
    auto fail=[&](QString message,QString code="PFL100"){
        at.column=i+1;at.length=1;
        throw Diagnostic{at,code,message};
    };
    auto more=[&]{return i<line.size() && !blank(line[i]) && line[i]!='#';};
    while(more()){
        int begin=i;
        while(more() && line[i]!='=' && line[i]!='"')++i;
        QString word=line.mid(begin,i-begin).toString(),key;
        if(word.isEmpty())fail("缺少字段或位置参数");
        bool quoted=false;
        if(pos<keys.size()){
            key=keys[pos++];
            if(key=="@arrow" && word!="->")fail("关系须使用 ->");
            if(pos==1)at.entity=row.at.entity=word;
        }else{
            static const QRegularExpression identifier("^[a-z][a-z_0-9]*$");
            if(i==line.size() || line[i]!='=' || !identifier.match(word).hasMatch())fail("需要 key=value");
            key=word;
            if(row.fields.contains(key)){i=begin;fail("重复字段 "+key,"PFL200");}
            begin=++i;
            if(!more())fail("缺少值 "+key);
            if(line[i]=='"'){
                quoted=true;++i;word.clear();
                while(i<line.size() && line[i]!='"'){
                    if(line[i]=='\\'){
                        if(++i==line.size())fail("转义未完成");
                        if(line[i]=='n')word+='\n';
                        else if(line[i]=='t')word+='\t';
                        else if(line[i]=='"' || line[i]=='\\')word+=line[i];
                        else fail("未知转义");
                        ++i;
                    }else word+=line[i++];
                }
                if(i==line.size()){i=begin;fail("引号未闭合");}
                ++i;
            }else{
                while(more() && line[i]!='"' && line[i]!='=' && line[i]!='\\')++i;
                word=line.mid(begin,i-begin).toString();
            }
        }
        if(more())fail("字段须以空白分隔");
        at.column=begin+1;at.length=i-begin;
        if(key=="skills" && at.section=="RESOURCES" && word!="[]"){
            auto raw=line.mid(begin+int(quoted),i-begin-2*int(quoted));
            for(auto part:raw.tokenize(u','))row.skillWidths.append(int(part.size()));
        }
        row.fields.insert(key,{at,word,quoted});
        while(i<line.size() && blank(line[i]))++i;
    }
    if(pos!=keys.size())fail("缺少位置参数");
    return row;
}
}

const QMap<QString,QStringList> &sectionArguments(){return positions;}

std::optional<Record> scanRecord(QStringView line,Location at){
    if(!positions.contains(at.section))return {};
    int offset=0;
    while(!line.empty() && blank(line.front())){line.slice(1);++offset;}
    if(line.empty() || line.front()=='#' || line.front()=='[')return {};
    try{
        auto row=scan(line,at);
        row.at.column+=offset;
        for(auto &field:row.fields)field.at.column+=offset;
        return row;
    }catch(const Diagnostic &){return {};}
}

static ParseResult readDocument(QByteArray bytes,QString file,Document *syntax,bool syntaxOnly){
    ParseResult out;
    Location root{file,{},{},1,1,0,true};
    auto &errors=out.diagnostics;
    if(bytes.size()>maxBytes || !bytes.isValidUtf8() || bytes.contains('\0')){
        errors.append({root,"PFL700","文件超限、非法 UTF-8 或含 NUL"});return out;
    }
    const auto source=QString::fromUtf8(bytes);
    Document rows,sourceRows;
    QStringList comments;
    QMap<QString,Record> settings;
    Location at{file,{},{}};
    bool first=true;
    at.line=0;
    int count=0;
    for(auto line:QStringView(source).tokenize(u'\n')){
        ++at.line;at.column=1;
        if(line.endsWith(u'\r'))line.chop(1);
        if(line.size()>65536 || line.contains(u'\r') || errors.size()>=100){
            errors.append({at,"PFL100","行过长、含回车或记录/错误数量超限"});return out;
        }
        while(!line.empty() && blank(line.front())){line.slice(1);++at.column;}
        if(line.empty())continue;
        if(line.front()=='#'){comments.append(line.toString());continue;}
        if(first && line.front()!='[')errors.append({at,"PFL100","文件须以 [FORMAT] 开头"});
        if(line.front()=='['){
            const auto hash=line.indexOf(u'#');
            if(hash>=0)comments.append(line.mid(hash).toString());
            auto header=line.first(line.indexOf(u'#')<0?line.size():line.indexOf(u'#')).trimmed();
            at.section=header.endsWith(u']')?header.mid(1,header.size()-2).toString():QString();
            if(!positions.contains(at.section))errors.append({at,"PFL100","无效分区"});
            if(first && at.section!="FORMAT")errors.append({at,"PFL100","首分区须为 FORMAT"});
            first=false;
            continue;
        }
        if(!positions.contains(at.section)){errors.append({at,"PFL100","缺少有效分区"});continue;}
        try{
            if(++count>100000){errors.append({at,"PFL100","记录数量超过 100000"});return out;}
            auto row=scan(line,Location{file,at.section,{},at.line,1,0});
            int end=0;
            for(const auto &field:std::as_const(row.fields))end=std::max(end,field.at.column-1+field.at.length);
            const auto hash=line.indexOf(u'#',end);
            if(hash>=0)comments.append(line.mid(hash).toString());
            auto offset=at.column-1;
            row.at.column+=offset;
            for(auto &f:row.fields)f.at.column+=offset;
            if(syntax)sourceRows.append(row);
            if(at.section=="TRADES" || !positions.value(at.section).isEmpty()){rows.append(row);continue;}
            auto &single=settings[at.section];single.at=row.at;
            for(auto it=row.fields.cbegin();it!=row.fields.cend();++it){
                if(single.fields.contains(it.key()))errors.append({it->at,"PFL200","重复设置 "+it.key()});
                else single.fields.insert(it.key(),it.value());
            }
        }catch(Diagnostic d){d.at.column+=at.column-1;errors.append(d);}
    }
    auto format=settings.take("FORMAT");
    auto version=format.fields.take("version");
    if(version.value!="1" || version.quoted)
        errors.append({version.value.isEmpty()?root:version.at,"PFL100","必须声明 version=1"});
    for(auto &field:format.fields)errors.append({field.at,"PFL100","未知格式字段"});
    if(syntaxOnly){
        if(errors.empty())*syntax=std::move(sourceRows);
        return out;
    }
    if(errors.isEmpty())convert(settings.values()+rows,out,root);
    if(out.input)out.input->comments=std::move(comments);
    if(syntax && out.input)*syntax=std::move(sourceRows);
    return out;
}
ParseResult parse(QByteArray bytes,QString file,Document *syntax){
    return readDocument(bytes,file,syntax,false);
}
QVector<Diagnostic> scanRecords(const QByteArray &bytes,const QString &file,Document &syntax){
    return readDocument(bytes,file,&syntax,true).diagnostics;
}
}
