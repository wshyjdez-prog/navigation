#include "contracts/StorageTypes.h"

#include <QStringList>

#include <algorithm>

namespace p1::contracts {
namespace {

bool isValidVersionText(const QString& text) {
    if (text.isEmpty() || text.size() > 64) return false;
    for (const QChar c : text) {
        const ushort u = c.unicode();
        const bool letter = (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z');
        const bool digit = u >= '0' && u <= '9';
        if (!letter && !digit && c != QLatin1Char('.') && c != QLatin1Char('+') &&
            c != QLatin1Char('-') && c != QLatin1Char('_')) {
            return false;
        }
    }
    return true;
}

// 取点分字段的数字前缀（"1.2.3-beta" -> [1, 2, 3]），非数字字段记 0。
QVector<qint64> numericVersionParts(const QString& version) {
    QVector<qint64> parts;
    const QStringList segments = version.split(QLatin1Char('.'));
    parts.reserve(segments.size());
    for (const QString& segment : segments) {
        QString digits;
        for (const QChar c : segment) {
            if (!c.isDigit()) break;
            digits.append(c);
        }
        bool ok = false;
        const qint64 value = digits.isEmpty() ? 0 : digits.toLongLong(&ok);
        parts.append(digits.isEmpty() || !ok ? 0 : value);
    }
    return parts;
}

QString mibText(qint64 bytes) {
    return QString::number(static_cast<double>(bytes) / (1024.0 * 1024.0), 'f', 1) +
           QStringLiteral(" MiB");
}

} // namespace

const char* toString(StorageErrorCode code) {
    switch (code) {
    case StorageErrorCode::None: return "None";
    case StorageErrorCode::NotOpen: return "NotOpen";
    case StorageErrorCode::InvalidArgument: return "InvalidArgument";
    case StorageErrorCode::NotFound: return "NotFound";
    case StorageErrorCode::AlreadyExists: return "AlreadyExists";
    case StorageErrorCode::PermissionDenied: return "PermissionDenied";
    case StorageErrorCode::IoError: return "IoError";
    case StorageErrorCode::DatabaseError: return "DatabaseError";
    case StorageErrorCode::CorruptData: return "CorruptData";
    case StorageErrorCode::UnsupportedVersion: return "UnsupportedVersion";
    case StorageErrorCode::Busy: return "Busy";
    case StorageErrorCode::Cancelled: return "Cancelled";
    case StorageErrorCode::VersionConflict: return "VersionConflict";
    }
    return "Unknown";
}

QString StorageError::toString() const {
    if (isOk()) return QStringLiteral("ok");
    QString text = QStringLiteral("%1: %2")
                       .arg(QString::fromLatin1(p1::contracts::toString(code)), message);
    if (!path.isEmpty()) text += QStringLiteral(" [%1]").arg(path);
    return text;
}

const char* toString(PackageSource source) {
    switch (source) {
    case PackageSource::Bundled: return "bundled";
    case PackageSource::Installed: return "installed";
    case PackageSource::Remote: return "remote";
    }
    return "unknown";
}

const char* toString(PackageVersionRelation relation) {
    switch (relation) {
    case PackageVersionRelation::Invalid: return "invalid";
    case PackageVersionRelation::Older: return "older";
    case PackageVersionRelation::Same: return "same";
    case PackageVersionRelation::Newer: return "newer";
    }
    return "unknown";
}

const char* toString(PackageUpdateAction action) {
    switch (action) {
    case PackageUpdateAction::Install: return "install";
    case PackageUpdateAction::Update: return "update";
    case PackageUpdateAction::Reinstall: return "reinstall";
    case PackageUpdateAction::Downgrade: return "downgrade";
    case PackageUpdateAction::UpToDate: return "up-to-date";
    case PackageUpdateAction::Blocked: return "blocked";
    }
    return "unknown";
}

const char* toString(PackageFileChangeKind kind) {
    switch (kind) {
    case PackageFileChangeKind::Unchanged: return "unchanged";
    case PackageFileChangeKind::Added: return "added";
    case PackageFileChangeKind::Modified: return "modified";
    case PackageFileChangeKind::Removed: return "removed";
    }
    return "unknown";
}

PackageVersionRelation relatePackageVersions(const QString& installedVersion, int installedVersionCode,
                                            const QString& candidateVersion, int candidateVersionCode) {
    if (!isValidVersionText(candidateVersion) || candidateVersionCode < 0) {
        return PackageVersionRelation::Invalid;
    }
    if (!installedVersion.isEmpty() && !isValidVersionText(installedVersion)) {
        return PackageVersionRelation::Invalid;
    }
    if (installedVersion.isEmpty() && installedVersionCode <= 0) {
        return PackageVersionRelation::Invalid;
    }
    // versionCode 是两个包发布方显式声明的单调序号，两侧都有效时优先采用。
    if (installedVersionCode > 0 && candidateVersionCode > 0 &&
        installedVersionCode != candidateVersionCode) {
        return candidateVersionCode > installedVersionCode ? PackageVersionRelation::Newer
                                                           : PackageVersionRelation::Older;
    }
    const QVector<qint64> installed = numericVersionParts(installedVersion);
    const QVector<qint64> candidate = numericVersionParts(candidateVersion);
    const int count = std::max(installed.size(), candidate.size());
    for (int i = 0; i < count; ++i) {
        const qint64 left = i < installed.size() ? installed.at(i) : 0;
        const qint64 right = i < candidate.size() ? candidate.at(i) : 0;
        if (left == right) continue;
        return right > left ? PackageVersionRelation::Newer : PackageVersionRelation::Older;
    }
    return PackageVersionRelation::Same;
}

QString PackageUpdatePlan::summary() const {
    if (packageId.isEmpty()) return QStringLiteral("无候选离线包");
    switch (action) {
    case PackageUpdateAction::Install:
        return QStringLiteral("安装 %1 %2：%3 个文件，%4")
            .arg(packageId, availableVersion)
            .arg(addedCount)
            .arg(mibText(addedBytes));
    case PackageUpdateAction::Update:
        return QStringLiteral("更新 %1 %2 → %3：新增 %4、修改 %5、删除 %6，传输 %7，复用 %8")
            .arg(packageId, installedVersion, availableVersion)
            .arg(addedCount)
            .arg(modifiedCount)
            .arg(removedCount)
            .arg(mibText(transferBytes()), mibText(unchangedBytes));
    case PackageUpdateAction::Reinstall:
        return QStringLiteral("修复 %1 %2：%3 个文件内容不同，传输 %4")
            .arg(packageId, availableVersion)
            .arg(addedCount + modifiedCount)
            .arg(mibText(transferBytes()));
    case PackageUpdateAction::Downgrade:
        return QStringLiteral("降级 %1 %2 → %3：新增 %4、修改 %5、删除 %6")
            .arg(packageId, installedVersion, availableVersion)
            .arg(addedCount)
            .arg(modifiedCount)
            .arg(removedCount);
    case PackageUpdateAction::UpToDate:
        return QStringLiteral("%1 已是最新（%2）").arg(packageId, installedVersion);
    case PackageUpdateAction::Blocked:
        return QStringLiteral("%1 候选版本 %2 低于已安装版本 %3，当前不允许降级")
            .arg(packageId, availableVersion, installedVersion);
    }
    return QStringLiteral("未知更新动作");
}

} // namespace p1::contracts
