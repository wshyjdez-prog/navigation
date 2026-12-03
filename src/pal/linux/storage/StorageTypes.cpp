#include "contracts/StorageTypes.h"

#include <QStringList>

namespace p1::contracts {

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
    }
    return "unknown";
}

} // namespace p1::contracts
