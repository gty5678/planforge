#include "common.h"
#include <algorithm>
#include "planforge/text/project_document.h"
namespace pf::text {
bool sameExpandedEdges(const Input &original,const Input &candidate,const QString &type,int oldId,int number){
    // Template expansion can depend on ID order. Refuse a changed effective graph.
    auto graph=[&](const Input &input,bool before){
        auto map=[&](int v){
            return before && (type=="TASKS" || type=="EVENTS") && v==oldId?number:v;
        };
        auto rule=[&](QString section,std::optional<int> v){
            return before && type==section && v==oldId?std::optional<int>(number):v;
        };
        using Edge=std::tuple<double,LagCalendar,QString,QString,std::optional<int>,std::optional<int>>;
        QMap<QPair<int,int>,Edge> edges;
        for(auto &d:input.model.dependencies)
            edges[{map(d.predecessor),map(d.successor)}]={d.lagDays,d.calendar,d.category,d.sourceType,
                rule("PROCESS_LINKS",d.templateRelationId),rule("STEP_LINKS",d.workTemplateStepRelationId)};
        return edges;
    };
    return graph(original,true)==graph(candidate,false);
}

QVector<Diagnostic> ProjectDocument::renameSymbol(quint64 expected,const Symbol &symbol,const QString &replacement){
    if(!input_ || revision_!=expected)return fileError(path_,"预览已过期");
    const auto &[type,id]=symbol;
    if(type=="TRADES")return fileError(path_,"工种按名称管理，请使用工种编辑器");
    int n=0;
    while(n<id.size() && id[n].isLetter())++n;
    const int number=replacement.mid(n).toInt();
    if(number<=0 || replacement!=id.left(n)+QString::number(number) || id==replacement)
        return fileError(path_,"请输入不同的同前缀正整数编号，不允许前导零");
    auto index=references(syntax_);
    auto hits=index.value(symbol);
    if(index.contains({type,replacement}) ||
       std::count_if(hits.begin(),hits.end(),[](auto &h){return h.definition;})!=1)
        return fileError(path_,"编号已占用或定义不唯一");
    // Build once in source order. Parser locations are UTF-16, excluding BOM.
    std::sort(hits.begin(),hits.end(),[](auto &a,auto &b){
        return std::tie(a.at.line,a.at.column)<std::tie(b.at.line,b.at.column);
    });
    auto source=QString::fromUtf8(bytes_);
    QString result;
    qsizetype lineStart=0,previous=0;
    int line=1;
    for(const auto &hit:hits){
        while(line<hit.at.line){lineStart=source.indexOf('\n',lineStart)+1;++line;}
        auto start=lineStart+hit.at.column-1;
        auto token=source.mid(start,hit.at.length);
        if(start<previous || (token!=id && (n || token.toInt()!=id.toInt())))
            return fileError(path_,"引用位置不确定");
        result+=QStringView(source).mid(previous,start-previous);
        result+=replacement;
        previous=start+hit.at.length;
    }
    result+=QStringView(source).mid(previous);
    auto bytes=result.toUtf8();
    if(bytes_.startsWith("\xef\xbb\xbf"))bytes.prepend("\xef\xbb\xbf");
    auto copy=*this;
    // A verified whole-symbol rename moves the definition and all its references together.
    auto errors=copy.apply({0,bytes_,bytes,"编号 "+id+" → "+replacement,type=="RESOURCES"});
    if(!errors.empty())return errors;
    if(!sameExpandedEdges(*input_,*copy.input_,type,id.mid(n).toInt(),number))
        return fileError(path_,"派生关系或来源规则会改变，已取消");
    *this=std::move(copy);
    return {};
}
}
