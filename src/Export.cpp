#include "Export.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QScopeGuard>
#include <QTemporaryFile>
#include <filesystem>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

namespace cutlists {
BoundedOutput::BoundedOutput(QIODevice &target, qint64 limit)
    : target_(target), remaining_(limit) {
    open(QIODevice::WriteOnly | QIODevice::Unbuffered);
}

qint64 BoundedOutput::writeData(const char *data, qint64 size) {
    if (failed_ || size > remaining_) {
        failed_ = true;
        return -1;
    }
    if (target_.write(data, size) != size) {
        failed_ = true;
        return -1;
    }
    remaining_ -= size;
    return size;
}

bool saveExport(const QString &path, const QString &source, QStringView suffix,
                const std::function<bool(BoundedOutput &)> &write) {
    const QFileInfo target(path);
    if (target.suffix().compare(suffix, Qt::CaseInsensitive) != 0 || target.isSymLink())
        return false;
    const auto directory = QFileInfo(target.absolutePath()).canonicalFilePath();
    if (directory.isEmpty()) return false;
    const auto destination = QDir(directory).filePath(target.fileName());
    const auto canReplace = [&] {
        const QFileInfo current(destination);
        if (current.isSymLink()) return false;
        if (!current.exists()) return true;
        if (source.isEmpty() || !current.isFile()) return false;
        std::error_code error;
        return !std::filesystem::equivalent(source.toStdU16String(), destination.toStdU16String(), error) && !error;
    };
    if (!canReplace()) return false;

    QString temporary;
    {
        QTemporaryFile file(QDir(directory).filePath(".cutlists-XXXXXX"));
        if (!file.open()) return false;
        BoundedOutput bounded(file);
        if (!write(bounded) || bounded.failed() || !file.flush()) return false;
        temporary = file.fileName();
        file.setAutoRemove(false);
    }
    const auto cleanup = qScopeGuard([&] { QFile::remove(temporary); });
    if (!canReplace()) return false;
#ifdef Q_OS_WIN
    const auto from = QDir::toNativeSeparators(temporary).toStdWString();
    const auto to = QDir::toNativeSeparators(destination).toStdWString();
    return MoveFileExW(from.c_str(), to.c_str(), source.isEmpty() ? 0 : MOVEFILE_REPLACE_EXISTING) != FALSE;
#else
    std::error_code error;
    if (source.isEmpty())
        std::filesystem::create_hard_link(temporary.toStdU16String(), destination.toStdU16String(), error);
    else
        std::filesystem::rename(temporary.toStdU16String(), destination.toStdU16String(), error);
    return !error;
#endif
}
}
