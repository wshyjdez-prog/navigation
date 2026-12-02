# NAVIT-20261202-4-navigation-engine-01 原始数据

日期：2026-12-02（Asia/Shanghai）。负责人：4。基线：main `d1e4f80`（PR #18–#25 全部合入）。
统一虚拟机 ~/navigation-m4gd，全新构建目录 `build-nav`（CMake configure + Ninja 全量构建 0 错误、4 号零警告；3 条既有警告均为 2 号 MapAreas ×2、5 号 MapScene ×1）。

## 文件

| 文件 | 内容 |
| --- | --- |
| `environment.txt` | 环境（OS/编译器/CMake/Ninja/Boost/CPU/内存） |
| `run-1.log` `run-2.log` `run-3.log` | 端到端演示 3 次运行：`/usr/bin/time -f '%e s / %M KB' build-nav/src/navigation/p1-nav-state-demo`（含断言汇总输出） |
| `ctest.log` | 全量 CTest（29 项，--output-on-failure） |
| `sha256.txt` | 上述文件校验值 |

## 计时口径

- 端到端场景：`p1-nav-state-demo`（start → 后台规划 → 沿线行驶 → 偏航确认 → 自动重算 → 回归 → 到达 → stop 零回调），10 倍速回放，连续 3 次未预热；墙钟/RSS 为 GNU time 的 `%e`/`%M`。
- 正确性：全量 CTest 一次运行（288.59 s）。

## 注意

Navit 侧受阻未测（报告正文"与 Navit 的比较"节），故本目录只含本组数据；Navit 基线部署后按报告"恢复条件"补测并新增数据文件。
