#include "appearance.h"
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QStandardPaths>
#include <QStyle>
#include <QStyleHints>
#include <QPalette>

QString pythonApplicationStyle() {
    return QStringLiteral(R"(
QWidget {
    color: #403e35; font-size: 14px;
    selection-background-color: #514f44; selection-color: #f6f2df;
}
QMainWindow, QDialog, QMenuBar, QToolBar, QTabBar, QTabWidget::pane { background: #d3d0bd; }
QMenuBar::item { padding: 4px 9px; background: transparent; }
QMenu, QToolTip { background: #e6e3d1; border: 1px solid #686557; padding: 3px; }
QMenu::item { padding: 5px 24px; }
QMenu::separator { height: 1px; background: #aaa692; margin: 3px 6px; }
QMenuBar::item:selected, QMenu::item:selected { background: #514f44; color: #f6f2df; }
QLabel#Title { font-size: 22px; font-weight: 600; border-left: 6px solid #514f44; padding-left: 10px; }
QLabel#projectFinish {
    background: #514f44; color: #f6f2df; border-left: 5px solid #96917b;
    padding: 5px 6px; font-size: 15px; font-weight: 600;
}
QToolBar { border: none; spacing: 3px; padding: 3px 2px; }
QToolBar::separator { background: #93907e; width: 1px; margin: 4px; }
QPushButton, QToolButton {
    background: #bdb9a6; border: 1px solid transparent;
    padding: 4px 9px; font-size: 13px;
}
QToolButton { padding: 3px 6px; }
QPushButton:hover, QToolButton:hover { background: #ebe7d4; border-color: #777364; }
QPushButton:focus, QToolButton:focus { border-color: #514f44; }
QPushButton:checked, QToolButton:checked, QPushButton:pressed, QToolButton:pressed,
QPushButton#PrimaryButton, QPushButton[primary="true"], QToolButton#primary {
    background: #514f44; color: #f6f2df; border-color: #514f44;
}
QToolButton#primary { padding: 4px 10px; font-weight: 600; }
QToolButton#primary:hover, QPushButton#PrimaryButton:hover, QPushButton[primary="true"]:hover {
    background: #37362f; border-color: #eee9d4;
}
QPushButton:disabled, QToolButton:disabled, QToolButton#primary:disabled,
QPushButton#PrimaryButton:disabled, QPushButton[primary="true"]:disabled {
    background: #cfccba; color: #817e70; border-color: #bdb9a6;
}
QLineEdit, QComboBox, QPlainTextEdit, QTextEdit {
    background: #ece9d8; border: 1px solid #a29e8a; padding: 5px 6px;
}
QLineEdit:focus, QComboBox:focus, QPlainTextEdit:focus, QTextEdit:focus {
    border-color: #514f44;
}
QToolBar QLineEdit { font-size: 13px; padding: 3px 5px; }
QToolBar QSpinBox { font-size: 13px; }
QAbstractSpinBox { min-height: 26px; }
QTabWidget::pane { border: 0; }
QTabBar::tab {
    background: #bfbcaa; margin-right: 3px; padding: 5px 10px;
    border-bottom: 2px solid #a6a28e;
}
QTabBar#workspaceTabs::tab { padding: 6px 14px; margin-right: 5px; margin-bottom: 4px; }
QTabBar::tab:hover { background: #e6e3d1; }
QTabBar::tab:selected { color: #f6f2df; background: #514f44; border-bottom-color: #38372f; }
QTabBar::tab:disabled, QMenu::item:disabled, QLabel:disabled { color: #817e70; }
QTreeView, QTableView, QListView {
    alternate-background-color: #d9d6c3;
    border: 1px solid #a7a38f; gridline-color: #c3bfaa;
}
QTreeWidget::item { min-height: 26px; }
QTreeView::item:hover:!selected, QTableView::item:hover:!selected, QListView::item:hover:!selected {
    background: #c6c2ad;
}
QTreeView::item:selected, QTableView::item:selected, QListView::item:selected {
    background: #514f44; color: #f6f2df;
}
QHeaderView::section, QTableCornerButton::section {
    background: #b6b29e; border: none; border-right: 1px solid #d3d0bd;
    border-bottom: 1px solid #817e6c; padding: 7px; font-weight: 600;
}
QGroupBox { margin-top: 10px; border: 1px solid #a5a18c; padding-top: 8px; }
QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 5px; }
QSplitter::handle { background: #aaa692; }
QProgressBar { border: 1px solid #817e6c; background: #e3e0cd; text-align: center; }
QProgressBar::chunk { background: #83806e; }
QStatusBar { background: #514f44; color: #f6f2df; }
QStatusBar QLabel { color: #f6f2df; padding: 3px 6px; }
QStatusBar::item { border: none; }
QWidget#temporaryViewBar { background: #c5b896; }
)");
}

static void configureApplicationFont(QApplication &app) {
    QStringList folders=QStandardPaths::standardLocations(QStandardPaths::FontsLocation);
#ifdef Q_OS_WIN
    const auto windows=qEnvironmentVariable("WINDIR");
    if(!windows.isEmpty())folders.prepend(QDir(windows).filePath("Fonts"));
#endif
    // Explicitly load an installed CJK font for Qt's offscreen renderer as well.
    for(const auto &folder:folders)for(const auto *filename:{"msyh.ttc","simsun.ttc","NotoSansCJK-Regular.ttc"}) {
        auto path=QDir(folder).filePath(QString::fromLatin1(filename));if(!QFileInfo::exists(path))continue;
        int id=QFontDatabase::addApplicationFont(path);auto families=QFontDatabase::applicationFontFamilies(id);
        if(!families.isEmpty()){app.setFont(QFont(families.first(),10));return;}
    }
    const auto installed=QFontDatabase::families();
    for(const auto *family:{"Microsoft YaHei","PingFang SC","Noto Sans CJK SC","WenQuanYi Micro Hei"})
        if(installed.contains(QString::fromLatin1(family))){app.setFont(QFont(QString::fromLatin1(family),10));return;}
}

void configureApplicationAppearance(QApplication &app) {
    // Use the same widget metrics and light theme on Windows and macOS.
    app.styleHints()->setColorScheme(Qt::ColorScheme::Light);
    app.setStyle(QStringLiteral("Fusion"));
    QPalette palette = app.style()->standardPalette();
    palette.setColor(QPalette::Window, QColor("#d3d0bd"));
    palette.setColor(QPalette::WindowText, QColor("#403e35"));
    palette.setColor(QPalette::Base, QColor("#e3e0cd"));
    palette.setColor(QPalette::AlternateBase, QColor("#d9d6c3"));
    palette.setColor(QPalette::Text, QColor("#403e35"));
    palette.setColor(QPalette::Button, QColor("#bdb9a6"));
    palette.setColor(QPalette::ButtonText, QColor("#403e35"));
    palette.setColor(QPalette::Highlight, QColor("#514f44"));
    palette.setColor(QPalette::HighlightedText, QColor("#f6f2df"));
    palette.setColor(QPalette::Link, QColor("#514f44"));
    palette.setColor(QPalette::ToolTipBase, QColor("#e6e3d1"));
    palette.setColor(QPalette::ToolTipText, QColor("#403e35"));
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        palette.setColor(QPalette::Disabled, role, QColor("#817e70"));
    app.setPalette(palette);
    configureApplicationFont(app);
    auto font = app.font();
    font.setPixelSize(14);
    app.setFont(font);
    app.setStyleSheet(pythonApplicationStyle());
}
