# NAVIT-20261203-1-real-location-01

日期：2026-12-03（Asia/Shanghai）。负责人：1（跨模块：LocationAdapter/GeoClue2 主责 4）。对标状态：**不适用 / 受阻**。

## 范围

地图页导航可选“真实定位（GeoClue2）”：4 号 `GeoClue2LocationSource` → 连续 FMM 匹配（`DEC-20261203-1-map-matching-01` 方案 B）→ 引导与到达。同时修正适配器丢弃 GetClient 回复、永远超时的缺陷。

## 本组实测（本机 Ubuntu 24.04.5 桌面，GNOME，GeoClue 2.7，非统一 VM）

| 项 | 结果 |
| --- | --- |
| 适配器测试 `p1-location-geoclue2-tests` 总耗时 | 修正前 20 703 ms（两次 10 s 启动超时）→ 修正后 344 ms |
| 地图页选择真实定位到状态明确 | 约 0.5 s 得到 AccessDenied（本机 GNOME 定位服务关闭：`Geolocation disabled for UID 1000`），修正前 10 s 超时 |
| 真实位置定位精度、首次定位时间 | 未测：本机定位服务关闭，未取得真实位置 |
| 匹配/引导链路 | 以测试定位源（同一 `LocationSource` 契约）验证：`realLocationDrive` 通过 |

## 与 Navit 的比较

| 项 | 结论 | 依据 / 恢复条件 |
| --- | --- | --- |
| GeoClue2 取位 | 不适用 | 本机 Navit 0.5.7 发行包 `lib64/navit/vehicle/` 只有 demo、file、gpsd_dbus、pipe、serial、socket 插件，无 GeoClue2 来源 |
| 真实定位驱动导航 | 受阻未测 | 需要可用的真实定位（开启定位服务或 gpsd + 接收机）；之后可对比本组 GeoClue2 与 Navit `vehicle_gpsd_dbus`/`vehicle_file` 的首次定位与吸附延迟，负责人 1/4 |
