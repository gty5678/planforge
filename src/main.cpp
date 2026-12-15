#include <QApplication>
#include <QCommandLineParser>
#include <QMessageBox>
#include <QPushButton>
#include <QFileDialog>
#include <QTemporaryDir>
#include "project_file.h"
#include "startup_options.h"
#include "window.h"
#include "ui/pfl_window.h"
#include "ui/appearance.h"
#include "ui/pfl_dialog.h"
int main(int argc, char **argv) {
    QApplication app(argc, argv);
    configureApplicationAppearance(app);
    QCoreApplication::setOrganizationName("Planforge");
    QCoreApplication::setApplicationName("Planforge");
    QCoreApplication::setApplicationVersion("0.1.0");
    QCommandLineParser parser;parser.setApplicationDescription("Planforge 施工排程");parser.addHelpOption();parser.addVersionOption();
    pf::addProjectPathOptions(parser);parser.process(app);
    try{
        QString path;
        if(parser.isSet("database") || parser.isSet("data-dir") || !parser.positionalArguments().isEmpty()) {
            path=pf::projectDatabasePath(parser);
            if(!parser.positionalArguments().isEmpty()){
                if(pf::ui::isPflFile(path))return pf::ui::runPflWindow(path);
                if(path.isEmpty())return 0;
                pf::validateProjectFile(path);
            }
        } else {
            QMessageBox welcome(QMessageBox::Question,"Planforge","新建工程，或打开已有工程文件。",QMessageBox::NoButton);
            auto *create=welcome.addButton("新建工程",QMessageBox::AcceptRole);
            auto *open=welcome.addButton("打开工程",QMessageBox::ActionRole);
            auto *importText=welcome.addButton("导入 PFL…",QMessageBox::ActionRole);
            welcome.addButton(QMessageBox::Cancel);welcome.exec();
            if(welcome.clickedButton()==create) {
                path=QFileDialog::getSaveFileName(nullptr,"新建工程",QDir::homePath()+"/新工程.planforge","Planforge 工程 (*.planforge)");
                if(path.isEmpty()) return 0;
                if(QFileInfo(path).suffix().isEmpty()) path+=".planforge";
                if(pf::ui::isPflFile(path))throw std::runtime_error("新工程请使用 .planforge 扩展名");
                if(QFileInfo::exists(path)) throw std::runtime_error("新工程请使用新的文件名");
                QTemporaryDir temporary;
                if(!temporary.isValid()) throw std::runtime_error("无法创建临时工程");
                pf::Database empty(temporary.filePath("new.db"));pf::saveProjectFile(empty,path);
            } else if(welcome.clickedButton()==importText || welcome.clickedButton()==open) {
                path=welcome.clickedButton()==importText?pf::ui::choosePfl(nullptr,QDir::homePath())
                    :QFileDialog::getOpenFileName(nullptr,"打开工程",QDir::homePath(),"Planforge 工程 (*.planforge *.pfl *.pf);;PFL 工程描述 (*.pfl *.pf *.txt);;旧版数据库 (*.db);;所有文件 (*)");
                if(pf::ui::isPflFile(path)){
                    if(welcome.clickedButton()==open)return pf::ui::runPflWindow(path);
                    path=pf::ui::importPfl(nullptr,path);
                }
                if(path.isEmpty()) return 0;
                pf::validateProjectFile(path);
            } else return 0;
        }
        Window window(path);window.showMaximized();return app.exec();
    }
    catch(const std::exception &error){QMessageBox::critical(nullptr,"无法打开项目",QString::fromUtf8(error.what()));return 1;}
}
