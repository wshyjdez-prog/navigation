#pragma once
// 模拟 GPS 接收机的定位误差（1 号实现，供 4 号模拟定位与 5 号地图演示复用）。
// 输入“真实位置”（模拟导航沿路线插值得到的点），输出带漂移的模拟定位点。
// 只产生 SourceKind::Mock 语义的数据：不得作为真实定位、GeoClue2 适配或 G6 联调的验收证据。
//
// 误差由三部分叠加（东/北两个方向独立）：
//   1. 慢漂移：一阶 Gauss-Markov 过程 b_k = a·b_{k-1} + σ_b·√(1−a²)·w，a = exp(−Δt/τ)。
//      平稳标准差 σ_b、相关时间 τ；表现为位置朝一个方向缓慢偏移，静止时也会“游走”。
//   2. 高频抖动：独立高斯白噪声 σ_j。
//   3. 多路径跳点：按泊松过程随机出现（rate 次/分钟），持续若干秒，偏移 12–35 m、方向随机。
// 报告精度 horizontalAccuracyM 与真实误差相关但不相等（对数正态扰动；跳点期间明显偏乐观），
// 与真实接收机的特点一致。
//
// 米 → 经纬度的偏移由 Boost.Geometry 的 Vincenty 正解在 WGS84 椭球上完成，不手写换算。
// 随机数：std::mt19937_64 + 固定种子，同一种子与同一输入序列得到同一输出（同一标准库实现内）。
// 线程：对象本身无锁，只在一个线程使用；不同对象互不影响。
#include <cstdint>
#include <random>

namespace p1::navigation {

struct GpsDriftParameters {
    double biasSigmaM = 4.0;          // 慢漂移每个方向的平稳标准差（米）
    double biasTauSec = 60.0;         // 慢漂移相关时间（秒）
    double jitterSigmaM = 1.2;        // 高频抖动每个方向的标准差（米）
    double multipathPerMinute = 0.8;  // 多路径跳点平均出现次数（次/分钟），0 表示关闭
    double multipathMinM = 12.0;      // 跳点偏移范围（米）
    double multipathMaxM = 35.0;
    double multipathMinSec = 2.0;     // 跳点持续时间范围（秒）
    double multipathMaxSec = 6.0;

    // 参考档位（经验量级，不是对某台设备的实测标定）。
    static GpsDriftParameters openSky();      // 开阔地：漂移约 2–5 m
    static GpsDriftParameters urbanCanyon();  // 高楼间：漂移约 10–30 m，跳点更频繁
    bool valid() const;
};

struct GpsFix {
    double latitudeDeg = 0.0;          // WGS84
    double longitudeDeg = 0.0;         // WGS84
    double horizontalAccuracyM = 0.0;  // 模拟接收机“报告”的水平精度（1σ 量级）
    double errorEastM = 0.0;           // 实际误差（真值 → 模拟点），仅供测试与评估
    double errorNorthM = 0.0;
    bool multipath = false;            // 本点处于多路径跳点期间
    std::uint64_t seq = 0;             // 本模型产生的序号，从 0 开始
};

class GpsDriftModel final {
public:
    static constexpr std::uint64_t kDefaultSeed = 20261202;

    explicit GpsDriftModel(std::uint64_t seed = kDefaultSeed,
                           GpsDriftParameters parameters = {});

    // 重新开始：清空漂移状态并换用新种子。参数无效时保留原参数并返回 false。
    void reset(std::uint64_t seed);
    bool setParameters(const GpsDriftParameters& parameters);
    const GpsDriftParameters& parameters() const { return parameters_; }

    // 以真值位置生成下一个模拟点。dtSec 为距上一个点的时间（秒，首点忽略）；
    // 非有限/越界的真值或负 dtSec 返回 false 且不改变内部状态。
    bool sample(double trueLatitudeDeg, double trueLongitudeDeg, double dtSec, GpsFix& out);

private:
    double normal();
    double uniform(double low, double high);

    GpsDriftParameters parameters_;
    std::mt19937_64 random_;
    bool started_ = false;
    double biasEastM_ = 0.0, biasNorthM_ = 0.0;
    double multipathLeftSec_ = 0.0, multipathEastM_ = 0.0, multipathNorthM_ = 0.0;
    std::uint64_t seq_ = 0;
};

} // namespace p1::navigation
