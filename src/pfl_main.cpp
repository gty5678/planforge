#include "ui/pfl_window_p.h"
#include "ui/appearance.h"
#include <QApplication>
#include <QDir>
#include <QMessageBox>
#include <QTemporaryFile>
#include <QSettings>
#include <QCommandLineParser>
int main(int argc,char **argv){
    QApplication app(argc,argv);
    configureApplicationAppearance(app);
#ifdef Q_OS_WIN
    // Native QSettings needs a registry organization even without a company name.
    app.setOrganizationName("Planforge");
#endif
    app.setApplicationName("Planforge");
    QCommandLineParser parser;
    app.setApplicationVersion("0.1.0");
    parser.addVersionOption();
    parser.addHelpOption();
    parser.addOption(QCommandLineOption("check-engine","检查同包 CLI 求解与结果发布"));
    parser.addPositionalArgument("project","PFL 工程","[project]");
    parser.process(app);
    if(parser.positionalArguments().size()>1)parser.showHelp(2);
#ifdef Q_OS_MACOS
    const QDir package(QDir::cleanPath(app.applicationDirPath()+"/../../.."));
#elif defined(Q_OS_WIN)
    QDir package(app.applicationDirPath());
    if(!QFileInfo(package.filePath("planforge.portable")).isFile() && package.dirName()=="bin")
        package.cdUp();
#else
    const QDir package(QDir::cleanPath(app.applicationDirPath()+"/.."));
#endif
    if(QFileInfo(package.filePath("planforge.portable")).isFile()){
        const auto data=package.filePath("data");
        QTemporaryFile probe(data+"/.write-XXXXXX");
        if(!QDir().mkpath(data+"/libraries") || !probe.open()){
            if(!parser.isSet("check-engine"))
                QMessageBox::critical(nullptr,"Planforge","请将绿色版完整解压到可写目录。无法写入："+data);
            return 2;
        }
        app.setOrganizationName("Planforge");
        app.setProperty("portableData",data);
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,data);
        QSettings::setPath(QSettings::IniFormat,QSettings::SystemScope,data);
        if(parser.isSet("check-engine"))return pf::ui::PflWindow().checkEngine();
    }else if(parser.isSet("check-engine")){
        QTemporaryDir root;
        if(!root.isValid())return 2;
        app.setOrganizationName("Planforge");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,root.path());
        return pf::ui::PflWindow().checkEngine();
    }
    return pf::ui::runPflWindow(parser.positionalArguments().value(0));
}
