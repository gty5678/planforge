#include "planforge/text/project_document.h"
namespace pf::text {
QVector<Diagnostic> ProjectDocument::mergeExternal(quint64 expected,const QByteArray &remote,const QByteArray &candidate){
    if(!input_ || revision_!=expected)return fileError(path_,"工程已改变，请重新比较");
    auto remoteErrors=parse(remote,path_).diagnostics;
    if(!remoteErrors.empty())return remoteErrors;
    auto copy=*this;
    auto errors=copy.apply({0,bytes_,candidate,"合并外部修改"});
    if(!errors.isEmpty())return errors;
    copy.saved_=remote;
    if(copy.changedOnDisk())return fileError(path_,"外部文件再次改变，请重新比较");
    *this=std::move(copy);
    return {};
}

}
