#include "planforge/text/pfl.h"
#include <QElapsedTimer>
#include <algorithm>

namespace pf::text {
namespace {
QList<QByteArray> lines(const QByteArray &raw){
    QList<QByteArray> result;
    for(qsizetype start=0;start<raw.size();){
        auto end=raw.indexOf('\n',start);
        if(end<0)end=raw.size()-1;
        result.append(raw.mid(start,end-start+1));
        start=end+1;
    }
    return result;
}
}
// Patience anchors: unique common lines ordered by longest increasing
// subsequence. Trim equal edges in each gap, preserving every original byte.
LineDiff lineDiff(const QByteArray &a,const QByteArray &b){
    auto fallback=[](){LineDiff d;d.fallback=true;return d;};
    if(a.size()+b.size()>8*1024*1024 || a.count('\n')+b.count('\n')>120000)return fallback();
    QElapsedTimer timer;timer.start();
    LineDiff diff;
    diff.before=lines(a);
    auto after=lines(b);
    const auto &before=diff.before;
    QHash<QByteArray,int> left,right;
    auto positions=[](const auto &list,auto &map){
        for(int i=0;i<list.size();++i){
            auto &value=map[list[i]];
            value=value?-1:i+1;
        }
    };
    positions(before,left);positions(after,right);
    QVector<int> tails,previous(before.size(),-1),target(before.size(),-1);
    for(int i=0;i<before.size();++i){
        if(!(i%1024) && timer.elapsed()>120)return fallback();
        if(left.value(before[i])<1)continue;
        int j=right.value(before[i])-1;
        if(j<0)continue;
        target[i]=j;
        auto p=std::lower_bound(tails.begin(),tails.end(),j,[&](int k,int value){return target[k]<value;});
        if(p!=tails.begin())previous[i]=*(p-1);
        if(p==tails.end())tails.append(i);else *p=i;
    }
    QVector<int> anchors;
    for(int k=tails.isEmpty()?-1:tails.last();k>=0;k=previous[k])anchors.append(k);
    std::reverse(anchors.begin(),anchors.end());
    anchors.append(int(before.size()));
    int i=0,j=0;
    auto same=[&]{
        diff.lines.append({i+1,j+1,before[i]});++i;++j;
    };
    for(int x:anchors){
        int y=x==before.size()?int(after.size()):target[x];
        while(i<x && j<y && before[i]==after[j])same();
        int n=0;
        while(i<x-n && j<y-n && before[x-n-1]==after[y-n-1])++n;
        while(i<x-n){diff.lines.append({i+1,0,before[i]});++i;}
        while(j<y-n){diff.lines.append({0,j+1,after[j]});++j;}
        while(i<x)same();
        if(x<before.size())same();
        if(timer.elapsed()>120)return fallback();
    }
    return diff;
}
}
