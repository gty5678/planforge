#include "ui/pfl_window_p.h"
#include <QApplication>
#include <QSettings>
#include <QCommandLineParser>
int main(int argc,char **argv){
    QApplication app(argc,argv);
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
    if(parser.isSet("check-engine")){
        QTemporaryDir root;
        if(!root.isValid())return 2;
        app.setOrganizationName("Planforge");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,root.path());
        return pf::ui::PflWindow().checkEngine();
    }
    return pf::ui::runPflWindow(parser.positionalArguments().value(0));
}
