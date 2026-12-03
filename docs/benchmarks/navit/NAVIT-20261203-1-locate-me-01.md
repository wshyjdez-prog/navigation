# NAVIT-20261203-1-locate-me-01

日期：2026-12-03（Asia/Shanghai）。负责人：1（跨模块：定位 4 号，地图 5 号）。对标状态：**本组已测；Navit 不适用**。

## 范围

地图右下“定位到我的位置”：`app::CurrentLocation` 先请求 GeoClue2（4 号 `GeoClue2LocationSource`），被拒/不可用/超时改用 IP 定位（ipapi.co → ipinfo.io），地图居中并显示位置与精度圈。

## 本组实测（本机 Ubuntu 24.04.5 桌面，GNOME 定位服务关闭，非统一 VM）

| 场景 | 结果（单次，未统计 P95） |
| --- | --- |
| GeoClue2 被拒 → IP 定位（ipapi.co，真实网络） | 约 1.08 s 得到位置（城市级，名义 5 km） |
| 仅 IP 定位（ipapi.co） | 约 1.00 s |
| ipinfo.io 响应格式 | HTTP 200，含 `loc`、`city`、`region`（curl 核查，未记录坐标） |
| 本地 JSON 模拟服务（测试） | `mapLocateMe` 全流程 < 1.5 s |

真实坐标未写入任何日志或文件。网络延迟受本机网络与服务负载影响，样本少，不作性能结论。

## 与 Navit 的比较

| 项 | 结论 | 依据 |
| --- | --- | --- |
| IP 定位兜底 | 不适用 | Navit 0.5.7 发行包 vehicle 插件为 demo、file、gpsd_dbus、pipe、serial、socket，无 IP 定位或 GeoClue2 来源 |
| 居中到当前位置 | 不可比 | Navit 跟随车辆位置居中依赖其 vehicle 插件取得位置；本机无可用定位源，未测 |
