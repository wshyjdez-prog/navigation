#include "navigation/GpsDriftModel.h"

#include <boost/geometry/formulas/vincenty_direct.hpp>
#include <boost/geometry/srs/spheroid.hpp>

#include <cmath>

namespace p1::navigation {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = kPi / 180.0;

bool finite(double value) { return std::isfinite(value); }

} // namespace

GpsDriftParameters GpsDriftParameters::openSky() {
    GpsDriftParameters p;
    p.biasSigmaM = 3.0;
    p.biasTauSec = 60.0;
    p.jitterSigmaM = 1.0;
    p.multipathPerMinute = 0.3;
    return p;
}

GpsDriftParameters GpsDriftParameters::urbanCanyon() {
    GpsDriftParameters p;
    p.biasSigmaM = 12.0;
    p.biasTauSec = 40.0;
    p.jitterSigmaM = 2.5;
    p.multipathPerMinute = 2.0;
    p.multipathMinM = 20.0;
    p.multipathMaxM = 50.0;
    return p;
}

bool GpsDriftParameters::valid() const {
    const double values[] = {biasSigmaM, biasTauSec, jitterSigmaM, multipathPerMinute,
                             multipathMinM, multipathMaxM, multipathMinSec, multipathMaxSec};
    for (double value : values) {
        if (!finite(value) || value < 0.0) return false;
    }
    return biasTauSec > 0.0 && multipathMinM <= multipathMaxM &&
           multipathMinSec <= multipathMaxSec;
}

GpsDriftModel::GpsDriftModel(std::uint64_t seed, GpsDriftParameters parameters)
    : parameters_(parameters.valid() ? parameters : GpsDriftParameters{}), random_(seed) {}

void GpsDriftModel::reset(std::uint64_t seed) {
    random_.seed(seed);
    started_ = false;
    biasEastM_ = biasNorthM_ = 0.0;
    multipathLeftSec_ = multipathEastM_ = multipathNorthM_ = 0.0;
    seq_ = 0;
}

bool GpsDriftModel::setParameters(const GpsDriftParameters& parameters) {
    if (!parameters.valid()) return false;
    parameters_ = parameters;
    return true;
}

double GpsDriftModel::normal() {
    return std::normal_distribution<double>(0.0, 1.0)(random_);
}

double GpsDriftModel::uniform(double low, double high) {
    if (!(high > low)) return low;
    return std::uniform_real_distribution<double>(low, high)(random_);
}

bool GpsDriftModel::sample(double trueLatitudeDeg, double trueLongitudeDeg, double dtSec,
                           GpsFix& out) {
    if (!finite(trueLatitudeDeg) || !finite(trueLongitudeDeg) || !finite(dtSec) ||
        dtSec < 0.0 || std::abs(trueLatitudeDeg) > 89.0 || std::abs(trueLongitudeDeg) > 180.0) {
        return false;
    }
    const auto& p = parameters_;

    // 1. 慢漂移（Gauss-Markov）。首点直接取平稳分布，避免从 0 开始的“完美首点”。
    if (!started_) {
        biasEastM_ = p.biasSigmaM * normal();
        biasNorthM_ = p.biasSigmaM * normal();
        started_ = true;
    } else {
        const double a = std::exp(-dtSec / p.biasTauSec);
        const double drive = p.biasSigmaM * std::sqrt(std::max(0.0, 1.0 - a * a));
        biasEastM_ = a * biasEastM_ + drive * normal();
        biasNorthM_ = a * biasNorthM_ + drive * normal();
    }

    // 3. 多路径跳点：进行中则计时，否则按泊松过程判断是否出现。
    if (multipathLeftSec_ > 0.0) {
        multipathLeftSec_ -= dtSec;
    }
    if (multipathLeftSec_ <= 0.0) {
        multipathLeftSec_ = 0.0;
        multipathEastM_ = multipathNorthM_ = 0.0;
        const double onset = 1.0 - std::exp(-p.multipathPerMinute / 60.0 * dtSec);
        if (seq_ > 0 && onset > 0.0 && uniform(0.0, 1.0) < onset) {
            const double magnitude = uniform(p.multipathMinM, p.multipathMaxM);
            const double direction = uniform(0.0, 2.0 * kPi);
            multipathEastM_ = magnitude * std::sin(direction);
            multipathNorthM_ = magnitude * std::cos(direction);
            multipathLeftSec_ = uniform(p.multipathMinSec, p.multipathMaxSec);
        }
    }
    const bool multipath = multipathLeftSec_ > 0.0;

    // 2. 高频抖动，叠加三部分。
    const double east = biasEastM_ + p.jitterSigmaM * normal() + multipathEastM_;
    const double north = biasNorthM_ + p.jitterSigmaM * normal() + multipathNorthM_;

    // 报告精度：与误差量级相关但带随机偏差；跳点期间接收机通常低估误差。
    const double nominal = std::hypot(p.biasSigmaM, p.jitterSigmaM);
    const double reported = nominal * (multipath ? 1.6 : 1.0) * std::exp(0.25 * normal());

    // 在 WGS84 椭球上按距离与方位角偏移（Boost.Geometry Vincenty 正解）。
    double latitude = trueLatitudeDeg, longitude = trueLongitudeDeg;
    const double distance = std::hypot(east, north);
    if (distance > 0.0) {
        namespace bg = boost::geometry;
        const bg::srs::spheroid<double> wgs84(6378137.0, 6356752.3142451793);
        const auto moved = bg::formula::vincenty_direct<double, true>::apply(
            trueLongitudeDeg * kDegToRad, trueLatitudeDeg * kDegToRad, distance,
            std::atan2(east, north), wgs84);
        latitude = moved.lat2 / kDegToRad;
        longitude = moved.lon2 / kDegToRad;
        if (longitude > 180.0) longitude -= 360.0;
        if (longitude < -180.0) longitude += 360.0;
    }

    out.latitudeDeg = latitude;
    out.longitudeDeg = longitude;
    out.horizontalAccuracyM = reported;
    out.errorEastM = east;
    out.errorNorthM = north;
    out.multipath = multipath;
    out.seq = seq_++;
    return true;
}

} // namespace p1::navigation
