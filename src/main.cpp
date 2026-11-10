#include <QApplication>
#include <QCommandLineParser>
#include <QMessageBox>
#include "startup_options.h"
#include "window.h"
#include "ui/appearance.h"
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    configureApplicationAppearance(app);
    QCoreApplication::setOrganizationName("Planforge");
    QCoreApplication::setApplicationName("Planforge");
    QCoreApplication::setApplicationVersion("0.1.0");
    QCommandLineParser parser;parser.setApplicationDescription("Planforge 施工排程");parser.addHelpOption();parser.addVersionOption();
    pf::addProjectPathOptions(parser);parser.process(app);
    try{Window window(pf::projectDatabasePath(parser));window.showMaximized();return app.exec();}
    catch(const std::exception &error){QMessageBox::critical(nullptr,"无法打开项目",QString::fromUtf8(error.what()));return 1;}
}
