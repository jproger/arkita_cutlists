#pragma once

#include <QStringView>

namespace cutlists {
inline constexpr qsizetype inputByteLimit = 64 * 1024 * 1024;
inline constexpr qsizetype jsonTokenLimit = 2'000'000;
inline constexpr int jsonDepthLimit = 128;
inline constexpr qsizetype geometryReferenceLimit = 8'192;
inline constexpr qsizetype referenceLengthLimit = 512;
inline constexpr qsizetype occurrenceIdLimit = 160;
inline constexpr qsizetype recordLimit = 500'000;
inline constexpr qsizetype reportTextLimit = 1024 * 1024;
inline constexpr qsizetype reportLabelLimit = 512;
inline constexpr qsizetype warningLimit = 200;
inline constexpr qsizetype warningTextLimit = 768;
inline constexpr qsizetype exportByteLimit = 16 * 1024 * 1024;
inline constexpr int pdfPageLimit = 512;
inline constexpr int requestTimeoutMs = 5'000;

inline bool validOccurrenceId(QStringView id) {
    if (id.isEmpty() || id.size() > occurrenceIdLimit)
        return false;
    for (const auto character : id) {
        const auto c = character.unicode();
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
              (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    }
    return true;
}
}
