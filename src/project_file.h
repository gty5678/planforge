#pragma once
#include "planforge/database.h"
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QSqlError>
#include <QUuid>

namespace pf {
inline void validateProjectFile(const QString &path) {
    if (!QFileInfo(path).isFile()) throw std::runtime_error("工程文件不存在");
    DatabaseSession session(path);
    auto rows=session.rows("SELECT name FROM sqlite_master WHERE type='table' AND name IN ('tasks','schedule_settings','dependencies')");
    if(rows.size()!=3) throw std::runtime_error("这不是有效的 Planforge 工程文件");
    auto check=session.rows("PRAGMA quick_check");
    if(check.size()!=1 || check.first().value("quick_check").toString()!="ok") throw std::runtime_error("工程文件损坏");
}
// SQLite creates a consistent standalone snapshot, including any WAL contents.
// Publish atomically so a failed save leaves the previous file intact.
inline void saveProjectFile(const Database &source,const QString &target) {
    if(QFileInfo(source.path()).canonicalFilePath()==QFileInfo(target).canonicalFilePath()) return;
    QTemporaryDir temporary;
    if(!temporary.isValid()) throw std::runtime_error("无法创建工程临时目录");
    const auto snapshot=temporary.filePath("snapshot.db");
    const auto name=QUuid::createUuid().toString();
    QString error;
    {
        auto connection=QSqlDatabase::addDatabase("QSQLITE",name);
        connection.setDatabaseName(source.path());
        if(!connection.open()) error=connection.lastError().text();
        else {
            QSqlQuery query(connection);
            query.prepare("VACUUM INTO ?");query.addBindValue(snapshot);
            if(!query.exec()) error=query.lastError().text();
        }
        connection.close();
    }
    QSqlDatabase::removeDatabase(name);
    if(!error.isEmpty()) throw std::runtime_error(error.toStdString());
    QFile input(snapshot);QSaveFile output(target);
    if(!input.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly)) throw std::runtime_error("无法写入工程文件");
    while(!input.atEnd()) {
        auto data=input.read(1024*1024);
        if(input.error()!=QFileDevice::NoError || output.write(data)!=data.size()) throw std::runtime_error("保存工程失败");
    }
    if(!output.commit()) throw std::runtime_error("无法完成工程文件保存");
}
}
