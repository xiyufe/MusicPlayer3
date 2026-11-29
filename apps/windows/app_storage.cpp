// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 xiyufe

#include "app_storage.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QTemporaryFile>

namespace mp3 {
namespace {

/// True when a file can actually be created in `dir`.
///
/// QDir::mkpath() is not enough: it succeeds when the directory already exists
/// even if nothing may be written inside it, and ACLs on Windows can deny writes
/// to a directory that reports itself as existing.  The only honest test is to
/// create something and delete it.
bool directory_is_writable(const QDir& dir)
{
    QTemporaryFile probe(dir.absoluteFilePath(QStringLiteral(".write-probe-XXXXXX")));
    if (!probe.open()) return false;
    const QString name = probe.fileName();
    probe.close();
    QFile::remove(name);
    return true;
}

}  // namespace

QString resolve_storage_path(const QString& file_name, QString* out_path)
{
    const QString app_data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (!app_data.isEmpty()) {
        QDir dir(app_data);
        const bool usable = (dir.exists() || dir.mkpath(QStringLiteral(".")))
                            && directory_is_writable(dir);
        if (usable) {
            const QString path = dir.absoluteFilePath(file_name);
            if (out_path != nullptr) *out_path = path;
            return path;
        }
    }

    QDir fallback(QCoreApplication::applicationDirPath());
    if (!fallback.exists(QStringLiteral("data"))) {
        fallback.mkpath(QStringLiteral("data"));
    }
    const QString path = fallback.absoluteFilePath(QStringLiteral("data/") + file_name);
    if (out_path != nullptr) *out_path = path;
    return path;
}

}  // namespace mp3
