#pragma once
// 1 号（第 4 次作业）：语音指令中的地点解析——“最近的停车场”“导航到黄鹤楼”“我在哪”。
//
// 只经公共契约读取导入缓存：类别查询用 2 号 contracts::ImportedDataset::pois()（按经纬度框 + 类别，
// 缓存表已有 pois_position / pois_category 索引），名称查询复用地图搜索的名称索引
// data::searchNearestPois（DEC-20261111-1-poi-index-01）。不建新索引、不读私有表。
// 所有函数都是同步的，供工作线程调用（QtConcurrent）；cancel 置位后尽快返回空结果。
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <QPair>

#include <atomic>
#include <memory>
#include <optional>

namespace p1::app {

// 口语类别 → OSM 标签（导入缓存的 category=键、kind=值，可多组）。label 是播报用的中文名。
struct PlaceCategory {
    QString label;
    QVector<QPair<QString, QString>> tags;
};
// 说法与某个类别词完全相同（或只多“的/一个”等虚词）时返回该类别；exact=false 表示说法只是包含类别词
// （如“中石化加油站”），此时应先按名称找。
std::optional<PlaceCategory> placeCategoryFor(const QString& spoken, bool* exact = nullptr);
QStringList placeCategoryExamples();

struct PlaceHit {
    QPointF geo;          // x=经度, y=纬度
    QString name;         // 兴趣点名称；无名称时为类别中文名（如“停车场”）
    QString kindLabel;    // 类别中文名或 OSM category/kind
    double distanceM = 0; // 到 origin 的大圆距离
};

// 离 origin 最近的匹配地点。说法就是类别词（“停车场”）→ 按类别标签由近及远扩大搜索框
// （1/3/10/30/100 km），该类一个都没有时才按名称兜底；说法更具体（“中石化加油站”“黄鹤楼”）→
// 先按名称（完全相同 > 前缀 > 包含，公交站台降级），找不到且含类别词时退回类别。maxKm 之内都没有时返回空。
// 失败（缓存损坏等）抛 std::exception，由调用方转成提示。
std::optional<PlaceHit> findNearestPlace(const QString& cachePath, const QString& spoken, QPointF origin,
                                         double maxKm = 100, const std::shared_ptr<std::atomic_bool>& cancel = {});
// 离 origin 最近、有名称的兴趣点（“我在哪”），radiusM 之内没有时返回空。
std::optional<PlaceHit> nearestNamedPlace(const QString& cachePath, QPointF origin, double radiusM = 1000,
                                          const std::shared_ptr<std::atomic_bool>& cancel = {});
// “约 350 米”“约 2.4 公里”。
QString spokenDistance(double metres);

}  // namespace p1::app
