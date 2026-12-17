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

namespace pf::text {
std::optional<QByteArray> mergeLines(const QByteArray &base,const QByteArray &local,const QByteArray &remote,ResolveConflict resolve){
    if(local==base)return remote;
    if(remote==base || local==remote)return local;
    struct Hunk {int start,end; QByteArray replacement; bool local;};
    QList<Hunk> edits;
    auto left=lineDiff(base,local),right=lineDiff(base,remote);
    if(left.fallback || right.fallback)return {};
    for(auto diff:{&left,&right}){
        int pos=0;
        bool active=false;
        for(const auto &line:diff->lines){
            if(line.oldLine && line.newLine){++pos;active=false;continue;}
            // A changed header may reinterpret even untouched lines.
            if(line.bytes.trimmed().startsWith('['))return {};
            if(!active)edits.append({pos,pos,{},diff==&left});
            active=true;
            if(line.oldLine)edits.last().end=++pos;
            else edits.last().replacement+=line.bytes;
        }
    }
    std::sort(edits.begin(),edits.end(),[](auto &a,auto &b){return a.start<b.start;});
    int cursor=0;
    QByteArray out;
    for(int i=0;i<edits.size();){
        // Group overlapping edits in base coordinates, including simultaneous
        // insertions. Reconstruct each side over the whole shared range.
        const int start=edits[i].start;
        int end=edits[i].end,j=i+1;
        while(j<edits.size() && (edits[j].start<end || edits[j].start==start)){
            end=std::max(end,edits[j].end);++j;
        }
        while(cursor<start)out+=left.before[cursor++];
        if(j==i+1)out+=edits[i].replacement;
        else{
            auto side=[&](bool localSide){
                QByteArray bytes;
                int pos=start;
                for(int k=i;k<j;++k)if(edits[k].local==localSide){
                    while(pos<edits[k].start)bytes+=left.before[pos++];
                    bytes+=edits[k].replacement;
                    pos=edits[k].end;
                }
                while(pos<end)bytes+=left.before[pos++];
                return bytes;
            };
            auto ours=side(true),theirs=side(false);
            if(ours==theirs){out+=ours;cursor=end;i=j;continue;}
            if(!resolve)return {};
            auto choice=resolve(start+1,ours,theirs);
            if(!choice)return {};
            out+=*choice;
        }
        cursor=end;
        i=j;
    }
    while(cursor<left.before.size())out+=left.before[cursor++];
    return out;
}
}
