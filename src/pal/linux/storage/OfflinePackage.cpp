#include "OfflinePackage.h"

#include "StorageIo.h"

#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>
#include <QSet>
#include <QStringList>
#include <QVariant>

#include <algorithm>
#include <cmath>
#include <limits>

namespace p1::storage {
namespace contracts = p1::contracts;
namespace {

bool isHex64(const QString& text) {
    if (text.size() != 64) return false;
    for (const QChar c : text) {
        const ushort u = c.unicode();
        const bool digit = u >= '0' && u <= '9';
        const bool lower = u >= 'a' && u <= 'f';
        const bool upper = u >= 'A' && u <= 'F';
        if (!digit && !lower && !upper) return false;
    }
    return true;
}

bool isAllowingOnly(const QString& text, const QString& allowed) {
    for (const QChar c : text) {
        if (!allowed.contains(c)) return false;
    }
    return true;
}

bool readJsonInteger(const QJsonValue& value, qint64* out) {
    if (!value.isDouble()) return false;
    const double number = value.toDouble();
    if (!std::isfinite(number) || number != std::floor(number)) return false;
    if (number < static_cast<double>(std::numeric_limits<qint64>::min()) ||
        number > static_cast<double>(std::numeric_limits<qint64>::max())) {
        return false;
    }
    if (out) *out = static_cast<qint64>(number);
    return true;
}

bool readJsonDouble(const QJsonValue& value, double* out) {
    if (!value.isDouble()) return false;
    const double number = value.toDouble();
    if (!std::isfinite(number)) return false;
    if (out) *out = number;
    return true;
}

bool validateInfo(OfflinePackageInfo* info, StorageError* error) {
    QString reason;
    if (!OfflinePackage::isSafePackageId(info->id, &reason)) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                      QStringLiteral("包 ID 不合法: %1").arg(reason), info->id);
        }
        return false;
    }
    if (info->version.isEmpty() || info->version.size() > 64 ||
        !isAllowingOnly(info->version, QStringLiteral("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz.+-_"))) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                      QStringLiteral("version 为空、过长或包含非法字符"), info->id);
        }
        return false;
    }
    if (info->versionCode < 0) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                      QStringLiteral("versionCode 不能为负数"), info->id);
        }
        return false;
    }
    if (info->format.isEmpty() || info->format.size() > 32 ||
        !isAllowingOnly(info->format, QStringLiteral("0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._-"))) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                      QStringLiteral("format 为空、过长或包含非法字符"), info->id);
        }
        return false;
    }
    if (info->name.isEmpty()) info->name = info->id;
    if (info->name.size() > 200 || info->description.size() > 4096 ||
        info->license.size() > 200 || info->attribution.size() > 1024) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                      QStringLiteral("包展示字段超长"), info->id);
        }
        return false;
    }
    if (info->files.isEmpty()) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                      QStringLiteral("包清单为空"), info->id);
        }
        return false;
    }
    if (info->files.size() > kOfflineMaxFiles) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                      QStringLiteral("包文件数超过上限 %1").arg(kOfflineMaxFiles), info->id);
        }
        return false;
    }

    QSet<QString> seen;
    qint64 total = 0;
    for (OfflineFileInfo& file : info->files) {
        if (!isSafeRelativePath(file.path, &reason)) {
            if (error) {
                *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                          QStringLiteral("包内路径不合法（%1）: %2").arg(reason, file.path),
                                          info->id);
            }
            return false;
        }
        if (file.path.compare(QLatin1String("manifest.json"), Qt::CaseInsensitive) == 0) {
            if (error) {
                *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                          QStringLiteral("manifest.json 不能出现在 files 列表中"), info->id);
            }
            return false;
        }
        if (file.bytes < 0) {
            if (error) {
                *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                          QStringLiteral("文件长度不能为负: %1").arg(file.path), info->id);
            }
            return false;
        }
        if (!isHex64(file.sha256)) {
            if (error) {
                *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                          QStringLiteral("SHA-256 不是 64 位十六进制: %1").arg(file.path),
                                          info->id);
            }
            return false;
        }
        file.sha256 = file.sha256.toLower();
        if (seen.contains(file.path)) {
            if (error) {
                *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                          QStringLiteral("重复的包内路径: %1").arg(file.path), info->id);
            }
            return false;
        }
        seen.insert(file.path);
        if (file.role.size() > 128 || file.mediaType.size() > 128) {
            if (error) {
                *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                          QStringLiteral("role/mediaType 超长: %1").arg(file.path), info->id);
            }
            return false;
        }
        if (total > std::numeric_limits<qint64>::max() - file.bytes) {
            if (error) {
                *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                          QStringLiteral("包总长度溢出"), info->id);
            }
            return false;
        }
        total += file.bytes;
    }
    info->totalBytes = total;

    if (info->hasBounds) {
        if (!std::isfinite(info->minLat) || !std::isfinite(info->minLon) ||
            !std::isfinite(info->maxLat) || !std::isfinite(info->maxLon) ||
            info->minLat < -90.0 || info->maxLat > 90.0 ||
            info->minLon < -180.0 || info->maxLon > 180.0 ||
            info->minLat > info->maxLat || info->minLon > info->maxLon) {
            if (error) {
                *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                          QStringLiteral("包边界不是合法 WGS84 范围"), info->id);
            }
            return false;
        }
    }
    return true;
}

bool isReservedName(const QString& segment) {
    static const QSet<QString> reserved = {
        QStringLiteral("CON"),  QStringLiteral("PRN"),  QStringLiteral("AUX"),
        QStringLiteral("NUL"),  QStringLiteral("COM1"), QStringLiteral("COM2"),
        QStringLiteral("COM3"), QStringLiteral("COM4"), QStringLiteral("COM5"),
        QStringLiteral("COM6"), QStringLiteral("COM7"), QStringLiteral("COM8"),
        QStringLiteral("COM9"), QStringLiteral("LPT1"), QStringLiteral("LPT2"),
        QStringLiteral("LPT3"), QStringLiteral("LPT4"), QStringLiteral("LPT5"),
        QStringLiteral("LPT6"), QStringLiteral("LPT7"), QStringLiteral("LPT8"),
        QStringLiteral("LPT9")};
    return reserved.contains(segment.section(QLatin1Char('.'), 0, 0).toUpper());
}

QString roleForFile(const QString& path, QString* mediaType) {
    const QString suffix = QFileInfo(path).suffix().toLower();
    if (suffix == QLatin1String("osmx")) {
        if (mediaType) *mediaType = QStringLiteral("application/x-p1-osmx");
        return QStringLiteral("map");
    }
    if (suffix == QLatin1String("sqlite") || suffix == QLatin1String("db")) {
        if (mediaType) *mediaType = QStringLiteral("application/vnd.sqlite3");
        return QStringLiteral("map");
    }
    if (suffix == QLatin1String("geojson")) {
        if (mediaType) *mediaType = QStringLiteral("application/geo+json");
        return QStringLiteral("map");
    }
    if (suffix == QLatin1String("json")) {
        if (mediaType) *mediaType = QStringLiteral("application/json");
        return QStringLiteral("data");
    }
    if (suffix == QLatin1String("txt") || suffix == QLatin1String("md")) {
        if (mediaType) *mediaType = QStringLiteral("text/plain");
        return QStringLiteral("metadata");
    }
    if (mediaType) *mediaType = QStringLiteral("application/octet-stream");
    return QStringLiteral("data");
}

struct SourceEntry {
    QString relativePath;
    QString absolutePath;
    qint64 bytes = 0;
};

bool isJunkFile(const QString& fileName) {
    return fileName == QLatin1String(".DS_Store") || fileName == QLatin1String("Thumbs.db") ||
           fileName == QLatin1String("desktop.ini") || fileName.startsWith(QLatin1String("~$"));
}

bool hasHiddenSegment(const QString& relativePath) {
    const QStringList segments = relativePath.split(QLatin1Char('/'));
    for (const QString& segment : segments) {
        if (segment.startsWith(QLatin1Char('.'))) return true;
    }
    return false;
}

Qt::CaseSensitivity pathCaseSensitivity() {
#ifdef Q_OS_WIN
    return Qt::CaseInsensitive;
#else
    return Qt::CaseSensitive;
#endif
}

} // namespace

bool OfflinePackage::isSafePackageId(const QString& id, QString* reason) {
    auto reject = [&](const QString& why) {
        if (reason) *reason = why;
        return false;
    };
    if (id.isEmpty()) return reject(QStringLiteral("ID 为空"));
    if (id.size() > 64) return reject(QStringLiteral("ID 超过 64 字符"));
    for (const QChar c : id) {
        const ushort u = c.unicode();
        const bool letter = (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z');
        const bool digit = u >= '0' && u <= '9';
        if (!letter && !digit && c != QLatin1Char('-') && c != QLatin1Char('_')) {
            return reject(QStringLiteral("只允许字母、数字、'-' 和 '_'"));
        }
    }
    if (id.startsWith(QLatin1Char('.'))) return reject(QStringLiteral("ID 不能以点开头"));
    if (isReservedName(id)) return reject(QStringLiteral("ID 是 Windows 保留名"));
    return true;
}

int OfflinePackage::versionCodeFromString(const QString& version) {
    QString text = version.trimmed();
    if (text.startsWith(QLatin1Char('v')) || text.startsWith(QLatin1Char('V'))) text.remove(0, 1);
    const QStringList parts = text.split(QLatin1Char('.'));
    qint64 values[3] = {0, 0, 0};
    for (int i = 0; i < 3 && i < parts.size(); ++i) {
        QString digits;
        for (const QChar c : parts.at(i)) {
            if (c.isDigit()) {
                digits.append(c);
            } else {
                break;
            }
        }
        if (!digits.isEmpty()) values[i] = digits.toLongLong();
    }
    const qint64 code = values[0] * 10000 + values[1] * 100 + values[2];
    if (code <= 0) return 0;
    return code > std::numeric_limits<int>::max() ? std::numeric_limits<int>::max()
                                                  : static_cast<int>(code);
}

bool OfflinePackage::parseManifest(const QByteArray& json, OfflinePackageInfo* info,
                                   StorageError* error) {
    if (!info) {
        if (error) *error = makeStorageError(StorageErrorCode::InvalidArgument, QStringLiteral("输出参数为空"));
        return false;
    }
    *info = OfflinePackageInfo();
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::CorruptData,
                                      QStringLiteral("manifest.json 不是合法 JSON: %1")
                                          .arg(parseError.errorString()));
        }
        return false;
    }
    if (!document.isObject()) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::CorruptData,
                                      QStringLiteral("manifest.json 根节点必须是对象"));
        }
        return false;
    }
    const QJsonObject root = document.object();
    const QString schema = root.value(QStringLiteral("schema")).toString();
    if (schema != QLatin1String(kOfflinePackageSchema)) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::UnsupportedVersion,
                                      QStringLiteral("不支持的清单 schema: '%1'（需要 %2）")
                                          .arg(schema, QString::fromLatin1(kOfflinePackageSchema)));
        }
        return false;
    }

    info->id = root.value(QStringLiteral("id")).toString();
    info->name = root.value(QStringLiteral("name")).toString();
    info->version = root.value(QStringLiteral("version")).toString();
    info->format = root.value(QStringLiteral("format")).toString();
    info->description = root.value(QStringLiteral("description")).toString();
    info->license = root.value(QStringLiteral("license")).toString();
    info->attribution = root.value(QStringLiteral("attribution")).toString();
    info->createdAt = root.value(QStringLiteral("createdAt")).toString();

    const QJsonValue versionCode = root.value(QStringLiteral("versionCode"));
    if (!versionCode.isUndefined()) {
        qint64 code = 0;
        if (!readJsonInteger(versionCode, &code) || code < 0 ||
            code > std::numeric_limits<int>::max()) {
            if (error) {
                *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                          QStringLiteral("versionCode 必须是 32 位非负整数"));
            }
            return false;
        }
        info->versionCode = static_cast<int>(code);
    } else {
        info->versionCode = versionCodeFromString(info->version);
    }

    const QJsonValue bounds = root.value(QStringLiteral("bounds"));
    if (!bounds.isUndefined()) {
        if (!bounds.isObject()) {
            if (error) *error = makeStorageError(StorageErrorCode::InvalidArgument, QStringLiteral("bounds 必须是对象"));
            return false;
        }
        const QJsonObject object = bounds.toObject();
        if (!readJsonDouble(object.value(QStringLiteral("minLat")), &info->minLat) ||
            !readJsonDouble(object.value(QStringLiteral("minLon")), &info->minLon) ||
            !readJsonDouble(object.value(QStringLiteral("maxLat")), &info->maxLat) ||
            !readJsonDouble(object.value(QStringLiteral("maxLon")), &info->maxLon)) {
            if (error) {
                *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                          QStringLiteral("bounds 必须包含有限的 minLat/minLon/maxLat/maxLon"));
            }
            return false;
        }
        info->hasBounds = true;
    }

    const QJsonValue files = root.value(QStringLiteral("files"));
    if (!files.isArray()) {
        if (error) *error = makeStorageError(StorageErrorCode::InvalidArgument, QStringLiteral("files 必须是数组"));
        return false;
    }
    const QJsonArray array = files.toArray();
    for (const QJsonValue& value : array) {
        if (!value.isObject()) {
            if (error) *error = makeStorageError(StorageErrorCode::InvalidArgument, QStringLiteral("files 元素必须是对象"));
            return false;
        }
        const QJsonObject object = value.toObject();
        OfflineFileInfo file;
        file.path = object.value(QStringLiteral("path")).toString();
        file.sha256 = object.value(QStringLiteral("sha256")).toString();
        file.role = object.value(QStringLiteral("role")).toString();
        file.mediaType = object.value(QStringLiteral("mediaType")).toString();
        qint64 bytes = 0;
        if (!readJsonInteger(object.value(QStringLiteral("bytes")), &bytes) || bytes < 0) {
            if (error) {
                *error = makeStorageError(StorageErrorCode::InvalidArgument,
                                          QStringLiteral("文件条目 bytes 必须是非负整数: %1").arg(file.path));
            }
            return false;
        }
        file.bytes = bytes;
        info->files.append(file);
    }
    return validateInfo(info, error);
}

QVector<OfflinePackageInfo> OfflinePackage::scanPackageRoot(const QString& root, PackageSource source,
                                                           QStringList* problems) {
    QVector<OfflinePackageInfo> result;
    if (root.isEmpty()) return result;
    const QDir directory(root);
    if (!directory.exists()) return result;
    const QFileInfoList entries =
        directory.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo& entry : entries) {
        // 隐藏目录包含安装/删除暂存与旧版本备份，绝不能当成包。
        if (entry.fileName().startsWith(QLatin1Char('.'))) continue;
        if (entry.isSymLink()) {
            if (problems) {
                problems->append(
                    QStringLiteral("%1: 符号链接目录不作为离线包").arg(entry.absoluteFilePath()));
            }
            continue;
        }
        OfflinePackageInfo info;
        StorageError readError;
        if (!readManifest(entry.absoluteFilePath(), &info, &readError)) {
            if (problems) {
                problems->append(
                    QStringLiteral("%1: %2").arg(entry.absoluteFilePath(), readError.message));
            }
            continue;
        }
        if (entry.fileName() != info.id) {
            if (problems) {
                problems->append(QStringLiteral("%1: 目录名与包 ID '%2' 不一致")
                                     .arg(entry.absoluteFilePath(), info.id));
            }
            continue;
        }
        info.source = source;
        result.append(info);
    }
    return result;
}

bool OfflinePackage::readManifest(const QString& packageDirectory, OfflinePackageInfo* info,
                                  StorageError* error) {
    if (!info) {
        if (error) *error = makeStorageError(StorageErrorCode::InvalidArgument, QStringLiteral("输出参数为空"));
        return false;
    }
    const QFileInfo directory(packageDirectory);
    if (!directory.exists() || !directory.isDir()) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::NotFound, QStringLiteral("包目录不存在"), packageDirectory);
        }
        return false;
    }
    const QString root = directory.canonicalFilePath().isEmpty()
                             ? QDir::cleanPath(directory.absoluteFilePath())
                             : QDir::cleanPath(QDir::fromNativeSeparators(directory.canonicalFilePath()));
    const QString manifestPath = root + QStringLiteral("/manifest.json");
    const QFileInfo manifest(manifestPath);
    if (!manifest.exists() || manifest.isSymLink() || !manifest.isFile()) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::NotFound,
                                      QStringLiteral("manifest.json 不存在、不是普通文件或为符号链接"),
                                      manifestPath);
        }
        return false;
    }
    if (manifest.size() > kOfflineManifestMaxBytes) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::CorruptData,
                                      QStringLiteral("manifest.json 超过 %1 字节").arg(kOfflineManifestMaxBytes),
                                      manifestPath);
        }
        return false;
    }
    QFile file(manifestPath);
    if (!file.open(QIODevice::ReadOnly)) {
        if (error) {
            *error = makeStorageError(StorageErrorCode::IoError,
                                      QStringLiteral("无法读取 manifest.json: %1").arg(file.errorString()),
                                      manifestPath);
        }
        return false;
    }
    const QByteArray json = file.readAll();
    file.close();
    StorageError parseFailure;
    if (!parseManifest(json, info, &parseFailure)) {
        if (error) {
            parseFailure.path = manifestPath;
            *error = parseFailure;
        }
        return false;
    }
    info->rootPath = root;
    info->manifestPath = manifestPath;
    return true;
}

QByteArray OfflinePackage::serializeManifest(const OfflinePackageInfo& info) {
    QJsonObject root;
    root.insert(QStringLiteral("schema"), QString::fromLatin1(kOfflinePackageSchema));
    root.insert(QStringLiteral("id"), info.id);
    root.insert(QStringLiteral("name"), info.name.isEmpty() ? info.id : info.name);
    root.insert(QStringLiteral("version"), info.version);
    root.insert(QStringLiteral("versionCode"), info.versionCode);
    root.insert(QStringLiteral("format"), info.format);
    if (!info.description.isEmpty()) root.insert(QStringLiteral("description"), info.description);
    if (!info.license.isEmpty()) root.insert(QStringLiteral("license"), info.license);
    if (!info.attribution.isEmpty()) root.insert(QStringLiteral("attribution"), info.attribution);
    if (!info.createdAt.isEmpty()) root.insert(QStringLiteral("createdAt"), info.createdAt);
    if (info.hasBounds) {
        QJsonObject bounds;
        bounds.insert(QStringLiteral("minLat"), info.minLat);
        bounds.insert(QStringLiteral("minLon"), info.minLon);
        bounds.insert(QStringLiteral("maxLat"), info.maxLat);
        bounds.insert(QStringLiteral("maxLon"), info.maxLon);
        root.insert(QStringLiteral("bounds"), bounds);
    }
    QJsonArray files;
    for (const OfflineFileInfo& file : info.files) {
        QJsonObject object;
        object.insert(QStringLiteral("path"), file.path);
        object.insert(QStringLiteral("bytes"), static_cast<double>(file.bytes));
        object.insert(QStringLiteral("sha256"), file.sha256);
        if (!file.role.isEmpty()) object.insert(QStringLiteral("role"), file.role);
        if (!file.mediaType.isEmpty()) object.insert(QStringLiteral("mediaType"), file.mediaType);
        files.append(object);
    }
    root.insert(QStringLiteral("files"), files);
    QByteArray json = QJsonDocument(root).toJson(QJsonDocument::Indented);
    if (!json.endsWith('\n')) json.append('\n');
    return json;
}

bool OfflinePackage::build(const QString& sourcePath, const QString& outputDirectory,
                           const PackageBuildSpec& spec, const StorageCallbacks& callbacks,
                           bool replaceExisting, StorageError* error) {
    auto fail = [&](StorageErrorCode code, const QString& message, const QString& path) {
        if (error) *error = makeStorageError(code, message, path);
        return false;
    };
    auto report = [&](int percent, const QString& stage) {
        if (callbacks.progress) callbacks.progress(std::clamp(percent, 0, 100), stage);
    };
    auto cancelled = [&]() { return callbacks.cancelled && callbacks.cancelled(); };

    QString reason;
    if (!isSafePackageId(spec.id, &reason)) {
        return fail(StorageErrorCode::InvalidArgument, QStringLiteral("包 ID 不合法: %1").arg(reason), spec.id);
    }
    if (spec.version.isEmpty() || spec.format.isEmpty()) {
        return fail(StorageErrorCode::InvalidArgument,
                    QStringLiteral("version 与 format 不能为空"), spec.id);
    }
    if (spec.versionCode < 0) {
        return fail(StorageErrorCode::InvalidArgument, QStringLiteral("versionCode 不能为负数"), spec.id);
    }
    if (outputDirectory.trimmed().isEmpty()) {
        return fail(StorageErrorCode::InvalidArgument, QStringLiteral("输出目录为空"), outputDirectory);
    }
    const QFileInfo sourceInfo(sourcePath);
    if (!sourceInfo.exists() || sourceInfo.isSymLink()) {
        return fail(StorageErrorCode::NotFound,
                    QStringLiteral("源路径不存在或为符号链接"), sourcePath);
    }
    if (!sourceInfo.isFile() && !sourceInfo.isDir()) {
        return fail(StorageErrorCode::InvalidArgument,
                    QStringLiteral("源路径必须是普通文件或目录"), sourcePath);
    }
    const QString output = QDir::cleanPath(QDir::fromNativeSeparators(
        QFileInfo(outputDirectory).absoluteFilePath()));
    if (output == QFileInfo(output).absolutePath()) {
        return fail(StorageErrorCode::InvalidArgument,
                    QStringLiteral("输出目录不能是文件系统根目录"), output);
    }
    const QFileInfo outputInfo(output);
    if (outputInfo.exists() || outputInfo.isSymLink()) {
        if (!replaceExisting) {
            return fail(StorageErrorCode::AlreadyExists,
                        QStringLiteral("输出包目录已存在（需要 --replace）"), output);
        }
        if (!outputInfo.isDir()) {
            return fail(StorageErrorCode::InvalidArgument,
                        QStringLiteral("输出路径已存在但不是目录"), output);
        }
    }
    if (sourceInfo.isDir() &&
        (isPathInsideLexical(sourcePath, output) ||
         QDir::cleanPath(QFileInfo(sourcePath).absoluteFilePath())
                 .compare(output, pathCaseSensitivity()) == 0)) {
        return fail(StorageErrorCode::InvalidArgument,
                    QStringLiteral("输出目录不能位于源目录内部"), output);
    }
    if (isPathInsideLexical(output, sourcePath)) {
        return fail(StorageErrorCode::InvalidArgument,
                    QStringLiteral("源路径不能位于输出目录内部"), output);
    }
    const QString parent = QFileInfo(output).absolutePath();
    if (!ensureDirectory(parent, error)) return false;

    QVector<SourceEntry> entries;
    if (sourceInfo.isFile()) {
        SourceEntry entry;
        entry.relativePath = QStringLiteral("data/") + sourceInfo.fileName();
        entry.absolutePath = sourceInfo.absoluteFilePath();
        entry.bytes = sourceInfo.size();
        if (!isSafeRelativePath(entry.relativePath, &reason)) {
            return fail(StorageErrorCode::InvalidArgument,
                        QStringLiteral("源文件名不能作为包内路径: %1").arg(reason), sourcePath);
        }
        entries.append(entry);
    } else {
        const QDir base(sourcePath);
        QDirIterator iterator(sourcePath, QDir::Files, QDirIterator::Subdirectories);
        while (iterator.hasNext()) {
            iterator.next();
            const QFileInfo file = iterator.fileInfo();
            if (file.isSymLink()) {
                return fail(StorageErrorCode::CorruptData,
                            QStringLiteral("源目录包含符号链接，拒绝打包: %1").arg(file.fileName()),
                            file.absoluteFilePath());
            }
            if (!file.isFile()) continue;
            QString relative = base.relativeFilePath(file.absoluteFilePath());
            relative.replace(QLatin1Char('\\'), QLatin1Char('/'));
            if (relative == QLatin1String("manifest.json")) continue;
            if (hasHiddenSegment(relative) || isJunkFile(file.fileName())) continue;
            SourceEntry entry;
            entry.relativePath = relative;
            entry.absolutePath = file.absoluteFilePath();
            entry.bytes = file.size();
            if (!isSafeRelativePath(entry.relativePath, &reason)) {
                return fail(StorageErrorCode::InvalidArgument,
                            QStringLiteral("包内路径不合法（%1）: %2").arg(reason, relative),
                            file.absoluteFilePath());
            }
            entries.append(entry);
        }
        std::sort(entries.begin(), entries.end(), [](const SourceEntry& a, const SourceEntry& b) {
            return a.relativePath < b.relativePath;
        });
    }
    if (entries.isEmpty()) {
        return fail(StorageErrorCode::InvalidArgument,
                    QStringLiteral("没有可打包的文件"), sourcePath);
    }
    if (entries.size() > kOfflineMaxFiles) {
        return fail(StorageErrorCode::InvalidArgument,
                    QStringLiteral("文件数超过上限 %1").arg(kOfflineMaxFiles), sourcePath);
    }

    const QString staging = parent + QLatin1Char('/') + QLatin1Char('.') + spec.id +
                           QStringLiteral(".build-") + uniqueSuffix();
    if (!ensureDirectory(staging, error)) return false;

    OfflinePackageInfo info;
    info.id = spec.id;
    info.name = spec.name.isEmpty() ? spec.id : spec.name;
    info.version = spec.version;
    info.versionCode = spec.versionCode > 0 ? spec.versionCode : versionCodeFromString(spec.version);
    info.format = spec.format;
    info.description = spec.description;
    info.license = spec.license;
    info.attribution = spec.attribution;
    info.createdAt = currentUtcIso8601();
    info.hasBounds = spec.hasBounds;
    info.minLat = spec.minLat;
    info.minLon = spec.minLon;
    info.maxLat = spec.maxLat;
    info.maxLon = spec.maxLon;
    info.source = PackageSource::Installed;
    info.rootPath = output;
    info.manifestPath = output + QStringLiteral("/manifest.json");

    const int total = entries.size();
    for (int index = 0; index < total; ++index) {
        if (cancelled()) {
            StorageError ignored;
            removeTree(staging, &ignored);
            return fail(StorageErrorCode::Cancelled, QStringLiteral("建包已取消"), sourcePath);
        }
        const SourceEntry& entry = entries.at(index);
        const int from = 5 + (80 * index) / total;
        const int to = 5 + (80 * (index + 1)) / total;
        CopyFileRequest request;
        request.source = entry.absolutePath;
        request.destination = staging + QLatin1Char('/') + entry.relativePath;
        request.label = entry.relativePath;
        request.expectedBytes = entry.bytes;
        request.progressFrom = from;
        request.progressTo = to;
        qint64 copied = 0;
        QString actualSha;
        StorageError copyError;
        if (!copyFileHashed(request, callbacks, &copied, &actualSha, &copyError)) {
            StorageError ignored;
            removeTree(staging, &ignored);
            if (copyError.code == StorageErrorCode::Cancelled) {
                return fail(StorageErrorCode::Cancelled, QStringLiteral("建包已取消"), entry.absolutePath);
            }
            if (error) *error = copyError;
            return false;
        }
        OfflineFileInfo file;
        file.path = entry.relativePath;
        file.bytes = copied;
        file.sha256 = actualSha;
        file.role = roleForFile(entry.relativePath, &file.mediaType);
        info.files.append(file);
    }

    StorageError validationError;
    if (!validateInfo(&info, &validationError)) {
        StorageError ignored;
        removeTree(staging, &ignored);
        if (error) *error = validationError;
        return false;
    }
    report(90, QStringLiteral("写入清单"));
    if (!writeFileAtomic(staging + QStringLiteral("/manifest.json"), serializeManifest(info), error)) {
        StorageError ignored;
        removeTree(staging, &ignored);
        return false;
    }
    if (!publishDirectory(staging, output, replaceExisting, error)) return false;
    report(100, QStringLiteral("离线包已创建"));
    if (callbacks.log) callbacks.log(QStringLiteral("已创建离线包 %1@%2（%3 个文件，%4 字节）")
                                         .arg(info.id, info.version)
                                         .arg(info.files.size())
                                         .arg(info.totalBytes));
    return true;
}

} // namespace p1::storage
