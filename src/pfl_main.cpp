#include "ui/pfl_window.h"
#include <QApplication>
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
    parser.addPositionalArgument("project","PFL 工程","[project]");
    parser.process(app);
    if(parser.positionalArguments().size()>1)parser.showHelp(2);
    return pf::ui::runPflWindow(parser.positionalArguments().value(0));
}
