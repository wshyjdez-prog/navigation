#pragma once
// Offline package staging on libarchive (DEC-20261201-1-offline-package-01).
// OfflinePackageStore keeps the contract checks, manifest parsing,
// post-install verification and the atomic rename publish; this function owns
// how the manifest's files reach the staging directory.
#include "contracts/StorageTypes.h"
#include <QString>

namespace p1::storage {

// Fills `staging` (exists, empty) with every file listed in `info` (relative
// to info.rootPath), checking each against its manifest length and SHA-256,
// plus the normalized manifest.json. Honors callbacks.cancelled; progress is
// reported in [progressFrom, progressTo]. On failure the caller removes
// `staging`.
bool stagePackageFiles(const contracts::OfflinePackageInfo& info, const QByteArray& manifestJson,
                       const QString& staging,
                       const contracts::StorageCallbacks& callbacks, int progressFrom, int progressTo,
                       contracts::StorageError* error);

} // namespace p1::storage
