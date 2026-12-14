#include "core/CryptoVault.h"
#include "core/Uuid.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>

namespace veritas {

std::optional<QString> CryptoVault::sha256File(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) return std::nullopt;
    QCryptographicHash h(QCryptographicHash::Sha256);
    QByteArray buf;
    while (!(buf = f.read(64 * 1024)).isEmpty()) h.addData(buf);
    return QString::fromLatin1(h.result().toHex());
}

std::optional<MediaType> CryptoVault::mediaTypeForPath(const QString& path) {
    const QString ext = QFileInfo(path).suffix().toLower();
    static const QStringList photo{"jpg", "jpeg", "png", "tif", "tiff", "raw", "dng", "cr2", "nef", "arw", "heic"};
    static const QStringList video{"mp4", "mov", "avi", "mkv"};
    static const QStringList docs{"pdf", "txt", "md", "rtf", "docx"};
    if (photo.contains(ext)) return MediaType::Photo;
    if (video.contains(ext)) return MediaType::Video;
    if (docs.contains(ext)) return MediaType::Document;
    return std::nullopt;
}

static QString safeFileName(const QString& name) {
    QString s = name;
    static const QString bad = "\\/:*?\"<>|";
    for (QChar& c : s)
        if (bad.contains(c) || c.unicode() < 32) c = '_';
    return s;
}

std::optional<VaultImportResult> CryptoVault::importFile(const QString& sourcePath, QString* error) {
    auto fail = [&](const QString& msg) -> std::optional<VaultImportResult> {
        if (error) *error = msg;
        return std::nullopt;
    };
    const QFileInfo src(sourcePath);
    if (!src.isFile()) return fail("Not a file: " + sourcePath);
    const auto type = mediaTypeForPath(sourcePath);
    if (!type) return fail("Unsupported file type: " + src.suffix());

    const auto srcHash = sha256File(sourcePath);
    if (!srcHash) return fail("Cannot read source file: " + sourcePath);

    QDir root(m_caseRoot);
    root.mkpath("vault");
    const QString fileId = newId();
    const QString rel = "vault/" + fileId + "_" + safeFileName(src.fileName());
    const QString dst = root.absoluteFilePath(rel);
    if (!QFile::copy(sourcePath, dst)) return fail("Copy into vault failed: " + dst);

    const auto dstHash = sha256File(dst);
    if (!dstHash || *dstHash != *srcHash) {
        QFile::setPermissions(dst, QFile::ReadOwner | QFile::WriteOwner);
        QFile::remove(dst);
        return fail("Hash mismatch after copy; import aborted");
    }
    // OS read-only flag (maps to FILE_ATTRIBUTE_READONLY on Windows).
    QFile::setPermissions(dst, QFile::ReadOwner | QFile::ReadGroup | QFile::ReadOther);

    return VaultImportResult{fileId, rel, *srcHash, *type, src.size()};
}

QString CryptoVault::absolutePath(const QString& vaultRelPath) const {
    return QDir(m_caseRoot).absoluteFilePath(vaultRelPath);
}

VerifyStatus CryptoVault::verify(const QString& vaultRelPath, const QString& expectedSha256) const {
    const auto h = sha256File(absolutePath(vaultRelPath));
    if (!h) return VerifyStatus::Missing;
    return h->compare(expectedSha256, Qt::CaseInsensitive) == 0 ? VerifyStatus::Ok : VerifyStatus::Mismatch;
}

} // namespace veritas
