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
QMainWindow, QWidget { background: #f4f6f8; color: #263238; font-size: 14px; }
QLabel#Title { font-size: 22px; font-weight: 700; color: #17324d; }
QLabel#projectFinish { background: #17324d; color: white; border-radius: 7px; padding: 5px 14px; font-size: 15px; font-weight: 700; }
QLineEdit, QDateEdit, QDateTimeEdit, QComboBox, QSpinBox, QDoubleSpinBox, QPlainTextEdit { background: white; border: 1px solid #cbd6dd; border-radius: 5px; padding: 5px 6px; }
QPushButton { background: white; border: 1px solid #c5d0d8; border-radius: 5px; padding: 4px 9px; font-size: 13px; }
QPushButton:hover { background: #edf3f7; }
QPushButton:disabled { background: #eceff1; color: #9aa5ab; border-color: #d8dee2; }
QPushButton#PrimaryButton, QPushButton[primary="true"] { background: #2374ab; color: white; border-color: #2374ab; }
QTreeWidget, QTableWidget { background: white; border: 1px solid #d7e0e5; border-radius: 5px; alternate-background-color: #f8fafb; }
QHeaderView::section { background: #eaf0f4; border: none; border-right: 1px solid #d5dee4; padding: 8px; font-weight: 600; }
QStatusBar { background: white; }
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
    palette.setColor(QPalette::Window, QColor("#f4f6f8"));
    palette.setColor(QPalette::WindowText, QColor("#263238"));
    palette.setColor(QPalette::Base, Qt::white);
    palette.setColor(QPalette::AlternateBase, QColor("#f8fafb"));
    palette.setColor(QPalette::Text, QColor("#263238"));
    palette.setColor(QPalette::Button, Qt::white);
    palette.setColor(QPalette::ButtonText, QColor("#263238"));
    palette.setColor(QPalette::Highlight, QColor("#2374ab"));
    palette.setColor(QPalette::HighlightedText, Qt::white);
    palette.setColor(QPalette::Link, QColor("#2374ab"));
    palette.setColor(QPalette::ToolTipBase, Qt::white);
    palette.setColor(QPalette::ToolTipText, QColor("#263238"));
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        palette.setColor(QPalette::Disabled, role, QColor("#9aa5ab"));
    app.setPalette(palette);
    configureApplicationFont(app);
    auto font = app.font();
    font.setPixelSize(14);
    app.setFont(font);
    app.setStyleSheet(pythonApplicationStyle());
}
