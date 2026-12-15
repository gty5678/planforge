#include "snapshot.h"
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <filesystem>

namespace pf::snapshot {
text::ParseResult readFile(const QString &path){
    QFile file(path);
    if(file.open(QIODevice::ReadOnly)){
        auto bytes=file.read(text::maxBytes+1);
        if(file.error()==QFile::NoError)return text::parse(bytes,path);
    }
    return {std::nullopt,{{{path,{},{}},"PFL700",file.errorString()}}};
}
bool sameFile(const QString &input,const QString &output){
    QFileInfo from(input),to(output);
    std::error_code ec;
    auto resolved=[](const QFileInfo &file){
        auto directory=file.absoluteDir();
        auto parent=directory.canonicalPath();
        auto path=QDir(parent.isEmpty()?directory.absolutePath():parent).filePath(file.fileName());
#ifdef Q_OS_WIN
        return path.toCaseFolded();
#else
        return path;
#endif
    };
    return resolved(from)==resolved(to) || (from.exists() && to.exists() &&
        std::filesystem::equivalent(from.filesystemFilePath(),to.filesystemFilePath(),ec));
}
}
