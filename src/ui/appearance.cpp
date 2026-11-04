#include "appearance.h"
#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QFontDatabase>
#include <QStandardPaths>

QString pythonApplicationStyle() {
    return QStringLiteral(R"(
QMainWindow, QWidget { background: #f4f6f8; color: #263238; font-size: 14px; }
QLabel#Title { font-size: 22px; font-weight: 700; color: #17324d; }
QLabel#projectFinish { background: #17324d; color: white; border-radius: 7px; padding: 5px 14px; font-size: 15px; font-weight: 700; }
QLineEdit, QDateEdit, QDateTimeEdit, QComboBox, QSpinBox, QDoubleSpinBox, QPlainTextEdit { background: white; border: 1px solid #cbd6dd; border-radius: 5px; padding: 7px; }
QPushButton { background: white; border: 1px solid #c5d0d8; border-radius: 5px; padding: 8px 13px; }
QPushButton:hover { background: #edf3f7; }
QPushButton:disabled { background: #eceff1; color: #9aa5ab; border-color: #d8dee2; }
QPushButton#PrimaryButton, QPushButton[primary="true"] { background: #2374ab; color: white; border-color: #2374ab; }
QTreeWidget, QTableWidget { background: white; border: 1px solid #d7e0e5; border-radius: 5px; alternate-background-color: #f8fafb; }
QHeaderView::section { background: #eaf0f4; border: none; border-right: 1px solid #d5dee4; padding: 8px; font-weight: 600; }
QStatusBar { background: white; }
)");
}

void configureApplicationFont(QApplication &app) {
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
