#pragma once

#include "ResourceLimits.h"
#include <QIODevice>
#include <functional>

namespace cutlists {
class BoundedOutput final : public QIODevice {
public:
    explicit BoundedOutput(QIODevice &target, qint64 limit = exportByteLimit);
    bool failed() const { return failed_; }

protected:
    qint64 readData(char *, qint64) override { return -1; }
    qint64 writeData(const char *data, qint64 size) override;
    bool isSequential() const override { return true; }

private:
    QIODevice &target_;
    qint64 remaining_;
    bool failed_ = false;
};

// An active snapshot carries no source path. Its exports are published only
// at new destinations, with the no-replace check performed by the filesystem.
bool saveExport(const QString &path, const QString &source, QStringView suffix,
                const std::function<bool(BoundedOutput &)> &write);
}
