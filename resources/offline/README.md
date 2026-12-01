# 离线数据包（随应用分发）

本目录由 `cmake --install` 安装到：

```text
<prefix>/share/p1-navigation/offline/
```

运行时 `StorageAdapter` 按 `<exe>/../share/p1-navigation/offline` 搜索只读包。每个子目录是一个离线包，必须包含 `manifest.json`；格式见 [docs/storage-adapter.md](../../docs/storage-adapter.md)。

## 当前内容

| 目录 | 说明 |
| --- | --- |
| `demo-basemap/` | **合成演示数据**，不是真实地图；用于安装/读取/校验演示与自动测试。 |

## 加入真实数据包

不要手工编辑 `demo-basemap` 的清单。用 CLI 从真实文件生成包：

```bash
# 单文件（如 test.osmx）
p1-storage-cli packages create --source /path/to/test.osmx \
  --output resources/offline/hubei-osmx \
  --id hubei-osmx --name "湖北路网" --version 1.0.0 --format osmx \
  --bounds 29.0,108.3,33.3,116.2

# 目录（如已整理的 OSMX/SQLite 数据集目录）
p1-storage-cli packages create --source /path/to/dataset-dir \
  --output resources/offline/base-map \
  --id base-map --name "基础地图" --version 1.0.0 --format osmx
```

然后重新执行 `cmake --install`，包会随程序一起分发。

注意：

- 不要提交未经授权的版权数据；在 `--license` 和 `--attribution` 中如实填写来源。
- 大文件会让仓库/安装包变大；课程交付允许时再放入 `resources/offline/`。
- `manifest.json` 中的 `sha256`/`bytes` 是安装与校验依据，修改包内文件后必须用 CLI 重新生成。
