#pragma once
// SHA-256 hashing and write-once copy of original evidence into the case vault.
#include "core/Records.h"
#include <QString>
#include <optional>

namespace veritas {

struct VaultImportResult {
    QString fileId;
    QString vaultRelPath; // relative to case root, e.g. "vault/<uuid>_photo.jpg"
    QString sha256;
    MediaType mediaType = MediaType::Document;
    qint64 sizeBytes = 0;
};

enum class VerifyStatus { Ok, Mismatch, Missing };

class CryptoVault {
public:
    explicit CryptoVault(QString caseRoot) : m_caseRoot(std::move(caseRoot)) {}

    // Streams the file through SHA-256 (64 KiB chunks). nullopt if unreadable.
    static std::optional<QString> sha256File(const QString& path);
    static std::optional<MediaType> mediaTypeForPath(const QString& path);

    // Hashes the source, copies it into vault/, re-hashes the copy, and marks
    // it read-only. Fails if the extension is unsupported or hashes differ.
    std::optional<VaultImportResult> importFile(const QString& sourcePath, QString* error = nullptr);

    VerifyStatus verify(const QString& vaultRelPath, const QString& expectedSha256) const;
    QString absolutePath(const QString& vaultRelPath) const;

private:
    QString m_caseRoot;
};

} // namespace veritas
