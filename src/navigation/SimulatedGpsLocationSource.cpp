#include "navigation/SimulatedGpsLocationSource.h"

#include <QDateTime>

#include <cmath>

namespace p1::navigation {

SimulatedGpsLocationSource::SimulatedGpsLocationSource(QObject* parent, std::uint64_t seed,
                                                       GpsDriftParameters parameters)
    : contracts::LocationSource(parent), model_(seed, parameters), seed_(seed) {
    contracts::registerLocationMetaTypes();
}

SimulatedGpsLocationSource::~SimulatedGpsLocationSource() {
    status_ = contracts::LocationStatus::Stopped; // no signals from the destructor
}

void SimulatedGpsLocationSource::setStatus(contracts::LocationStatus status) {
    if (status_ == status) return;
    status_ = status;
    emit statusChanged(status);
}

void SimulatedGpsLocationSource::start() {
    if (status_ == contracts::LocationStatus::Starting || status_ == contracts::LocationStatus::Active)
        return;
    const auto session = ++sessionId_;
    nextSeq_ = 0;
    lastTimestampMs_.reset();
    model_.reset(seed_);
    setStatus(contracts::LocationStatus::Starting);
    if (session != sessionId_ || status_ != contracts::LocationStatus::Starting) return; // stopped in a slot
    setStatus(contracts::LocationStatus::Active);
}

void SimulatedGpsLocationSource::stop() {
    if (status_ != contracts::LocationStatus::Stopped) setStatus(contracts::LocationStatus::Stopped);
}

std::optional<GpsFix> SimulatedGpsLocationSource::publish(double trueLatitudeDeg, double trueLongitudeDeg,
                                                          std::int64_t timestampMs,
                                                          std::optional<double> speedMps,
                                                          std::optional<double> bearingDeg) {
    if (status_ != contracts::LocationStatus::Active) return std::nullopt;
    if (lastTimestampMs_ && timestampMs <= *lastTimestampMs_) return std::nullopt;
    const double dtSec = lastTimestampMs_ ? double(timestampMs - *lastTimestampMs_) / 1000.0 : 0.0;
    GpsFix fix;
    if (!model_.sample(trueLatitudeDeg, trueLongitudeDeg, dtSec, fix)) return std::nullopt;
    lastTimestampMs_ = timestampMs;

    contracts::PositionSample sample;
    sample.coordinate = {contracts::CoordinateSystem::WGS84, fix.latitudeDeg, fix.longitudeDeg, std::nullopt};
    sample.timestampMs = timestampMs;
    if (speedMps && std::isfinite(*speedMps) && *speedMps >= 0.0) sample.speedMps = speedMps;
    if (bearingDeg && std::isfinite(*bearingDeg)) {
        double bearing = std::fmod(*bearingDeg, 360.0);
        if (bearing < 0.0) bearing += 360.0;
        if (bearing >= 360.0) bearing = 0.0;
        sample.bearingDeg = bearing;
    }
    sample.horizontalAccuracyM = fix.horizontalAccuracyM;
    sample.source = contracts::SourceKind::Mock;
    sample.seq = nextSeq_++;
    sample.sessionId = sessionId_;
    sample.dataVersion = QString::fromLatin1(kDataVersion);

    const auto session = sessionId_;
    emit positionUpdated(sample);
    if (session == sessionId_ && status_ == contracts::LocationStatus::Active && maxAccuracyM_ &&
        fix.horizontalAccuracyM > *maxAccuracyM_) {
        emit errorOccurred({contracts::LocationErrorCode::AccuracyTooLow,
                            QStringLiteral("模拟 GPS 报告精度 %1 m 超过阈值 %2 m")
                                .arg(fix.horizontalAccuracyM, 0, 'f', 1).arg(*maxAccuracyM_, 0, 'f', 1),
                            QDateTime::currentMSecsSinceEpoch(), session, contracts::SourceKind::Mock});
    }
    return fix;
}

} // namespace p1::navigation
