#include "StorageIo.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QUuid>

#include <algorithm>

namespace p1::storage {
namespace {

const QStringList& windowsReservedNames() {
    static const QStringList names = {
        QStringLiteral("CON"),  QStringLiteral("PRN"),  QStringLiteral("AUX"),
        QStringLiteral("NUL"),  QStringLiteral("COM1"), QStringLiteral("COM2"),
        QStringLiteral("COM3"), QStringLiteral("COM4"), QStringLiteral("COM5"),
        QStringLiteral("COM6"), QStringLiteral("COM7"), QStringLiteral("COM8"),
        QStringLiteral("COM9"), QStringLiteral("LPT1"), QStringLiteral("LPT2"),
        QStringLiteral("LPT3"), QStringLiteral("LPT4"), QStringLiteral("LPT5"),
        QStringLiteral("LPT6"), QStringLiteral("LPT7"), QStringLiteral("LPT8"),
        QStringLiteral("LPT9")};
    return names;
}

QString normalized(const QString& path) {
    return QDir::fromNativeSeparators(QDir::cleanPath(path));
}

Qt::CaseSensitivity pathCaseSensitivity() {
#ifdef Q_OS_WIN
    return Qt::CaseInsensitive;
#else
    return Qt::CaseSensitive;
#endif
}

bool reportProgress(const StorageCallbacks& callbacks, int percent, const QString& stage) {
    if (callbacks.progress) callbacks.progress(std::clamp(percent, 0, 100), stage);
    return true;
}

bool isCancelled(const StorageCallbacks& callbacks) {
    return callbacks.cancelled && callbacks.cancelled();
}

} // namespace

QString sha256Hex(const QByteArray& data) {
    return QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
}

QString currentUtcIso8601() {
    return QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
}

qint64 currentTimeMs() {
    return QDateTime::currentMSecsSinceEpoch();
}

QString sha256File(const QString& path, qint64* bytes, const StorageCallbacks& callbacks,
                   int progressFrom, int progressTo, StorageError* error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::IoError,
                                      QStringLiteral("无法打开文件进行校验: %1").arg(file.errorString()),
                                      path);
        }
        return QString();
    }
    const qint64 total = file.size();
    if (bytes) *bytes = 0;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 done = 0;
    int reported = -1;
    while (true) {
        if (isCancelled(callbacks)) {
            if (error) *error = makeStorageError(StorageErrorCode::Cancelled, QStringLiteral("校验已取消"), path);
            return QString();
        }
        const QByteArray chunk = file.read(kStorageReadChunkBytes);
        if (chunk.isEmpty() && file.error() != QFileDevice::NoError) {
            if (error) {
                *error = makeStorageError(StorageErrorCode::IoError,
                                          QStringLiteral("读取文件失败: %1").arg(file.errorString()), path);
            }
            return QString();
        }
        if (chunk.isEmpty()) break;
        hash.addData(chunk);
        done += chunk.size();
        if (callbacks.progress && total > 0) {
            const int percent = progressFrom +
                static_cast<int>((static_cast<qint64>(progressTo - progressFrom) * done) / total);
            if (percent != reported) {
                reported = percent;
                reportProgress(callbacks, percent,
                               QStringLiteral("校验 %1").arg(QFileInfo(path).fileName()));
            }
        }
    }
    if (bytes) *bytes = done;
    if (done != total) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::CorruptData,
                                      QStringLiteral("文件在读取过程中长度发生变化"), path);
        }
        return QString();
    }
    if (reported != progressTo) {
        reportProgress(callbacks, progressTo, QStringLiteral("校验 %1").arg(QFileInfo(path).fileName()));
    }
    return QString::fromLatin1(hash.result().toHex());
}

bool copyFileHashed(const CopyFileRequest& request, const StorageCallbacks& callbacks,
                    qint64* copiedBytes, QString* actualSha256, StorageError* error) {
    if (copiedBytes) *copiedBytes = 0;
    if (actualSha256) actualSha256->clear();
    QFileInfo sourceInfo(request.source);
    if (!sourceInfo.isFile() || sourceInfo.isSymLink()) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::CorruptData,
                                      QStringLiteral("源文件不存在、不是普通文件或是符号链接"),
                                      request.source);
        }
        return false;
    }
    if (request.expectedBytes >= 0 && sourceInfo.size() != request.expectedBytes) {
        if (error) {
            *error = makeStorageError(
                StorageErrorCode::CorruptData,
                QStringLiteral("文件长度 %1 与清单 %2 不一致").arg(sourceInfo.size()).arg(request.expectedBytes),
                request.source);
        }
        return false;
    }
    if (!ensureDirectory(QFileInfo(request.destination).absolutePath(), error)) return false;

    QFile source(request.source);
    if (!source.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::IoError,
                                      QStringLiteral("无法打开源文件: %1").arg(source.errorString()),
                                      request.source);
        }
        return false;
    }
    QFile destination(request.destination);
    if (!destination.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::IoError,
                                      QStringLiteral("无法写入目标文件: %1").arg(destination.errorString()),
                                      request.destination);
        }
        return false;
    }

    const qint64 total = source.size();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 done = 0;
    int reported = -1;
    auto fail = [&](StorageErrorCode code, const QString& message) {
        destination.close();
        QFile::remove(request.destination);
        if (error) *error = makeStorageError(code, message, request.source);
        return false;
    };

    while (true) {
        if (isCancelled(callbacks)) return fail(StorageErrorCode::Cancelled, QStringLiteral("复制已取消"));
        const QByteArray chunk = source.read(kStorageReadChunkBytes);
        if (chunk.isEmpty() && source.error() != QFileDevice::NoError) {
            return fail(StorageErrorCode::IoError,
                        QStringLiteral("读取源文件失败: %1").arg(source.errorString()));
        }
        if (chunk.isEmpty()) break;
        hash.addData(chunk);
        qint64 written = 0;
        while (written < chunk.size()) {
            const qint64 n = destination.write(chunk.constData() + written, chunk.size() - written);
            if (n <= 0) {
                return fail(StorageErrorCode::IoError,
                            QStringLiteral("写入目标文件失败: %1").arg(destination.errorString()));
            }
            written += n;
        }
        done += chunk.size();
        if (callbacks.progress && total > 0) {
            const int percent = request.progressFrom +
                static_cast<int>((static_cast<qint64>(request.progressTo - request.progressFrom) * done) / total);
            if (percent != reported) {
                reported = percent;
                reportProgress(callbacks, percent,
                               request.label.isEmpty() ? QStringLiteral("复制文件")
                                                       : QStringLiteral("复制 %1").arg(request.label));
            }
        }
    }

    if (!destination.flush()) {
        return fail(StorageErrorCode::IoError,
                    QStringLiteral("刷新目标文件失败: %1").arg(destination.errorString()));
    }
    destination.close();
    if (destination.error() != QFileDevice::NoError) {
        return fail(StorageErrorCode::IoError,
                    QStringLiteral("关闭目标文件失败: %1").arg(destination.errorString()));
    }

    const QString actual = QString::fromLatin1(hash.result().toHex());
    if (!request.expectedSha256.isEmpty() &&
        actual.compare(request.expectedSha256, Qt::CaseInsensitive) != 0) {
        return fail(StorageErrorCode::CorruptData,
                    QStringLiteral("SHA-256 与清单不一致（清单 %1，实际 %2）")
                        .arg(request.expectedSha256, actual));
    }
    if (request.expectedBytes >= 0 && done != request.expectedBytes) {
        return fail(StorageErrorCode::CorruptData,
                    QStringLiteral("复制长度 %1 与清单 %2 不一致").arg(done).arg(request.expectedBytes));
    }
    if (copiedBytes) *copiedBytes = done;
    if (actualSha256) *actualSha256 = actual;
    if (reported != request.progressTo) {
        reportProgress(callbacks, request.progressTo,
                       request.label.isEmpty() ? QStringLiteral("复制文件")
                                               : QStringLiteral("复制 %1").arg(request.label));
    }
    return true;
}

bool writeFileAtomic(const QString& path, const QByteArray& data, StorageError* error) {
    if (!ensureDirectory(QFileInfo(path).absolutePath(), error)) return false;
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly)) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::IoError,
                                      QStringLiteral("无法创建临时文件: %1").arg(file.errorString()), path);
        }
        return false;
    }
    if (file.write(data) != data.size()) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::IoError,
                                      QStringLiteral("写入失败: %1").arg(file.errorString()), path);
        }
        file.cancelWriting();
        return false;
    }
    if (!file.commit()) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::IoError,
                                      QStringLiteral("提交失败: %1").arg(file.errorString()), path);
        }
        return false;
    }
    return true;
}

bool ensureDirectory(const QString& path, StorageError* error) {
    if (path.isEmpty()) {
        if (error) *error = makeStorageError(StorageErrorCode::InvalidArgument, QStringLiteral("目录路径为空"));
        return false;
    }
    QDir dir;
    if (!dir.mkpath(path)) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::IoError,
                                      QStringLiteral("无法创建目录（权限或磁盘问题）"), path);
        }
        return false;
    }
    if (!QFileInfo(path).isDir()) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::IoError, QStringLiteral("路径不是目录"), path);
        }
        return false;
    }
    return true;
}

bool removeTree(const QString& path, StorageError* error) {
    QFileInfo info(path);
    if (!info.exists() && !info.isSymLink()) return true;
    if (info.isSymLink() || info.isFile()) {
        if (!QFile::remove(path)) {
            if (error) {
                *error = makeStorageError(StorageErrorCode::IoError, QStringLiteral("删除文件失败"), path);
            }
            return false;
        }
        return true;
    }
    QDir dir(path);
    if (!dir.removeRecursively()) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::IoError,
                                      QStringLiteral("递归删除目录失败（可能有文件被占用）"), path);
        }
        return false;
    }
    return true;
}

bool publishDirectory(const QString& staging, const QString& target, bool replaceExisting,
                      StorageError* error) {
    const QFileInfo targetInfo(target);
    QString backup;
    if (targetInfo.exists() || targetInfo.isSymLink()) {
        if (!replaceExisting) {
            StorageError ignored;
            removeTree(staging, &ignored);
            if (error) {
                *error = makeStorageError(StorageErrorCode::AlreadyExists,
                                          QStringLiteral("目标包目录已存在"), target);
            }
            return false;
        }
        backup = targetInfo.absolutePath() + QLatin1Char('/') + QLatin1Char('.') +
                 targetInfo.fileName() + QStringLiteral(".backup-") + uniqueSuffix();
        if (!QDir().rename(target, backup)) {
            StorageError ignored;
            removeTree(staging, &ignored);
            if (error) {
                *error = makeStorageError(StorageErrorCode::IoError,
                                          QStringLiteral("无法备份旧包目录"), target);
            }
            return false;
        }
    }
    if (!QDir().rename(staging, target)) {
        if (!backup.isEmpty()) {
            StorageError ignored;
            QDir().rename(backup, target);
        }
        StorageError ignored;
        removeTree(staging, &ignored);
        if (error) {
            *error = makeStorageError(StorageErrorCode::IoError,
                                      QStringLiteral("无法把暂存目录原子改名为目标包"), target);
        }
        return false;
    }
    if (!backup.isEmpty()) {
        // 备份清理失败不影响已发布的新包，但保留隐藏目录供人工检查。
        StorageError ignored;
        removeTree(backup, &ignored);
    }
    return true;
}

bool isSafeRelativePath(const QString& path, QString* reason) {
    auto reject = [&](const QString& why) {
        if (reason) *reason = why;
        return false;
    };
    if (path.isEmpty()) return reject(QStringLiteral("路径为空"));
    if (path.toUtf8().size() > kStorageMaxRelativePathBytes) {
        return reject(QStringLiteral("路径过长"));
    }
    if (path.startsWith(QLatin1Char('/')) || path.contains(QLatin1Char('\\'))) {
        return reject(QStringLiteral("不允许绝对路径或反斜杠"));
    }
    if (path.endsWith(QLatin1Char('/')) || path.contains(QLatin1String("//"))) {
        return reject(QStringLiteral("路径分隔符不合法"));
    }
    if (path.contains(QLatin1Char(':'))) return reject(QStringLiteral("不允许盘符或冒号"));
    for (const QChar c : path) {
        const ushort u = c.unicode();
        if (u < 0x20 || u == 0x7f) return reject(QStringLiteral("包含控制字符"));
        if (QStringLiteral("*?\"<>|").contains(c)) {
            return reject(QStringLiteral("包含跨平台不安全的字符"));
        }
    }
    const QStringList segments = path.split(QLatin1Char('/'));
    for (const QString& segment : segments) {
        if (segment.isEmpty()) return reject(QStringLiteral("包含空路径段"));
        if (segment == QLatin1String(".") || segment == QLatin1String("..")) {
            return reject(QStringLiteral("不允许 '.' 或 '..' 路径段"));
        }
        if (segment.toUtf8().size() > kStorageMaxPathSegmentBytes) {
            return reject(QStringLiteral("路径段过长"));
        }
        if (segment.endsWith(QLatin1Char('.')) || segment.endsWith(QLatin1Char(' '))) {
            return reject(QStringLiteral("路径段不能以点或空格结尾"));
        }
        const QString base = segment.section(QLatin1Char('.'), 0, 0).toUpper();
        if (windowsReservedNames().contains(base)) {
            return reject(QStringLiteral("使用了 Windows 保留文件名"));
        }
    }
    return true;
}

bool isPathInsideLexical(const QString& root, const QString& candidate) {
    const QString rootClean = normalized(QFileInfo(root).absoluteFilePath());
    const QString candidateClean = normalized(QFileInfo(candidate).absoluteFilePath());
    if (rootClean.isEmpty() || candidateClean.isEmpty() || rootClean == QLatin1String("/")) return false;
    if (candidateClean.compare(rootClean, pathCaseSensitivity()) == 0) return false;
    return candidateClean.startsWith(rootClean + QLatin1Char('/'), pathCaseSensitivity());
}

bool isPathInsideCanonical(const QString& root, const QString& candidate) {
    const QString rootReal = normalized(QFileInfo(root).canonicalFilePath());
    const QString candidateReal = normalized(QFileInfo(candidate).canonicalFilePath());
    if (rootReal.isEmpty() || candidateReal.isEmpty()) return false;
    if (candidateReal.compare(rootReal, pathCaseSensitivity()) == 0) return false;
    return candidateReal.startsWith(rootReal + QLatin1Char('/'), pathCaseSensitivity());
}

QString uniqueSuffix() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces).remove(QLatin1Char('-'));
}

} // namespace p1::storage
