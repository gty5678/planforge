#pragma once

#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QStandardPaths>
#include <stdexcept>

namespace pf {
inline void addProjectPathOptions(QCommandLineParser &parser) {
    parser.addPositionalArgument("project", "要打开的 .planforge 工程或要导入的 .pfl 文件", "[project]");
    parser.addOption({"database", "打开指定 SQLite 项目数据库", "path"});
    parser.addOption({"data-dir", "使用指定数据目录中的 schedule.db（不存在时创建）", "directory"});
}

// Resolve paths before opening the database; an explicit directory is already the data directory.
inline QString projectDatabasePath(const QCommandLineParser &parser) {
    if (!parser.positionalArguments().isEmpty()) {
        if(parser.positionalArguments().size()!=1 || parser.isSet("database") || parser.isSet("data-dir"))
            throw std::invalid_argument("工程文件不能与其他路径参数同时指定");
        return QFileInfo(parser.positionalArguments().first()).absoluteFilePath();
    }
    if (parser.isSet("database") && parser.isSet("data-dir"))
        throw std::invalid_argument("--database 与 --data-dir 不能同时指定");
    if (parser.isSet("database") || parser.isSet("data-dir")) {
        const bool directory = parser.isSet("data-dir");
        const auto value = parser.value(directory ? "data-dir" : "database");
        if (value.trimmed().isEmpty())
            throw std::invalid_argument("数据库路径或数据目录不能为空");
        return QFileInfo(directory ? QDir(value).filePath("schedule.db") : value).absoluteFilePath();
    }
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
        .filePath("data/schedule.db");
}
}
