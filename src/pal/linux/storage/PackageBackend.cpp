// DEC-20261201-1-offline-package-01 (D1): libarchive 3.7 (BSD-2)
// archive_write_disk writes the staging tree with its path-safety options
// (no "..", no writing through symlinks, no overwrite); file content is
// streamed once and hashed (SHA-256, Qt) on the way.
#include "PackageBackend.h"
#include "StorageIo.h"

#include <archive.h>
#include <archive_entry.h>

#include <QCryptographicHash>
#include <QFile>

#include <memory>

namespace p1::storage {
namespace {
using contracts::StorageErrorCode;

struct WriterDeleter {
    void operator()(struct archive* a) const { archive_write_free(a); }
};
struct EntryDeleter {
    void operator()(archive_entry* e) const { archive_entry_free(e); }
};
using Writer = std::unique_ptr<struct archive, WriterDeleter>;
using Entry = std::unique_ptr<archive_entry, EntryDeleter>;

bool fail(contracts::StorageError* error, StorageErrorCode code, const QString& message, const QString& path) {
    if (error) *error = makeStorageError(code, message, path);
    return false;
}

bool cancelled(const contracts::StorageCallbacks& callbacks) {
    return callbacks.cancelled && callbacks.cancelled();
}

Entry regularFile(const QString& absolutePath, qint64 bytes) {
    Entry entry(archive_entry_new());
    archive_entry_set_pathname_utf8(entry.get(), absolutePath.toUtf8().constData());
    archive_entry_set_filetype(entry.get(), AE_IFREG);
    archive_entry_set_perm(entry.get(), 0644);
    archive_entry_set_size(entry.get(), bytes);
    return entry;
}

QString archiveError(struct archive* a) {
    const char* text = archive_error_string(a);
    return text ? QString::fromUtf8(text) : QStringLiteral("libarchive 未给出原因");
}
} // namespace

bool stagePackageFiles(const contracts::OfflinePackageInfo& info, const QByteArray& manifestJson,
                       const QString& staging,
                       const contracts::StorageCallbacks& callbacks, int progressFrom, int progressTo,
                       contracts::StorageError* error) {
    Writer disk(archive_write_disk_new());
    archive_write_disk_set_options(disk.get(), ARCHIVE_EXTRACT_SECURE_NODOTDOT | ARCHIVE_EXTRACT_SECURE_SYMLINKS |
                                                   ARCHIVE_EXTRACT_NO_OVERWRITE | ARCHIVE_EXTRACT_PERM);
    constexpr qint64 chunk = 1 << 20;
    QByteArray buffer(chunk, Qt::Uninitialized);
    const int total = info.files.size();
    const int span = progressTo - progressFrom;
    for (int index = 0; index < total; ++index) {
        if (cancelled(callbacks)) return fail(error, StorageErrorCode::Cancelled, QStringLiteral("安装已取消"), staging);
        const auto& file = info.files.at(index);
        const QString source = info.rootPath + QLatin1Char('/') + file.path;
        QFile in(source);
        if (!in.open(QIODevice::ReadOnly))
            return fail(error, StorageErrorCode::IoError, QStringLiteral("无法读取源文件: %1").arg(file.path), source);
        const auto entry = regularFile(staging + QLatin1Char('/') + file.path, file.bytes);
        if (archive_write_header(disk.get(), entry.get()) != ARCHIVE_OK)
            return fail(error, StorageErrorCode::IoError,
                        QStringLiteral("libarchive 拒绝写入 %1: %2").arg(file.path, archiveError(disk.get())), staging);
        QCryptographicHash sha(QCryptographicHash::Sha256);
        qint64 copied = 0;
        while (true) {
            if (cancelled(callbacks)) return fail(error, StorageErrorCode::Cancelled, QStringLiteral("安装已取消"), staging);
            const qint64 n = in.read(buffer.data(), chunk);
            if (n < 0) return fail(error, StorageErrorCode::IoError, QStringLiteral("读取失败: %1").arg(file.path), source);
            if (n == 0) break;
            if (copied + n > file.bytes)
                return fail(error, StorageErrorCode::CorruptData,
                            QStringLiteral("源包文件长度与清单不一致: %1").arg(file.path), source);
            sha.addData(QByteArrayView(buffer.constData(), n));
            if (archive_write_data(disk.get(), buffer.constData(), size_t(n)) != n)
                return fail(error, StorageErrorCode::IoError,
                            QStringLiteral("写入失败 %1: %2").arg(file.path, archiveError(disk.get())), staging);
            copied += n;
            if (callbacks.progress && file.bytes > 0)
                callbacks.progress(progressFrom + int((span * (index + double(copied) / file.bytes)) / total),
                                   QStringLiteral("复制 %1").arg(file.path));
        }
        if (archive_write_finish_entry(disk.get()) != ARCHIVE_OK)
            return fail(error, StorageErrorCode::IoError,
                        QStringLiteral("写入失败 %1: %2").arg(file.path, archiveError(disk.get())), staging);
        if (copied != file.bytes)
            return fail(error, StorageErrorCode::CorruptData,
                        QStringLiteral("源包文件长度与清单不一致: %1").arg(file.path), source);
        if (QString::fromLatin1(sha.result().toHex()).compare(file.sha256, Qt::CaseInsensitive) != 0)
            return fail(error, StorageErrorCode::CorruptData, QStringLiteral("SHA-256 不一致: %1").arg(file.path), source);
    }
    if (cancelled(callbacks)) return fail(error, StorageErrorCode::Cancelled, QStringLiteral("安装已取消"), staging);
    const auto manifest = regularFile(staging + QStringLiteral("/manifest.json"), manifestJson.size());
    if (archive_write_header(disk.get(), manifest.get()) != ARCHIVE_OK ||
        archive_write_data(disk.get(), manifestJson.constData(), size_t(manifestJson.size())) != manifestJson.size() ||
        archive_write_finish_entry(disk.get()) != ARCHIVE_OK)
        return fail(error, StorageErrorCode::IoError, QStringLiteral("写入清单失败: %1").arg(archiveError(disk.get())), staging);
    if (archive_write_close(disk.get()) != ARCHIVE_OK)
        return fail(error, StorageErrorCode::IoError, QStringLiteral("写入失败: %1").arg(archiveError(disk.get())), staging);
    if (callbacks.progress) callbacks.progress(progressTo, QStringLiteral("文件已暂存"));
    return true;
}

} // namespace p1::storage
