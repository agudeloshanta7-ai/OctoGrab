# 02 · 合集元数据扩展：ID 与合集内序号

Status: ready-for-agent
Blocked by: None (can start immediately)

[产品规格](../spec.md) · 用户故事 8、11、14

## 交付行为

`Collection`（src/core/include/core/mediaentry.h）扩展可选 ID 与可选序号——注释里「等真有用途再加」的消费方本轮出现（票 06 分组合键、票 03 `{collection}`/`{index}` 占位符）。yt-dlp 解析侧 `collectionFromInfo` 读 `playlist_id` / `playlist_index`，频道判据（playlist_id==channel_id）不变；sidecar 的 collection 对象加 `id` / `index` 键，缺省整段省略。dtk 主页批等无 ID 来源保持只有标题，不猜。

## 验收条件

- [ ] 播放列表与频道两类 fixture（fixtures/ytdlp/ 已有）解析出 ID；播放列表条目带合集内序号；频道判据回归不变。
- [ ] sidecar 写读往返一致：有 ID/序号写全，缺省整段省略不写 null；老 sidecar（无新键）照常索引，collection 字段行为不变。
- [ ] 导出清单带出新键（复用写侧序列化）；导入吸收与去重键行为不变。
- [ ] 认不出的 collection.kind 只丢字段不丢条目的既有政策不变；新键读不懂时同样只丢该键。
- [ ] 测试先红后绿；真窗口核对解析窗合集标题显示不受影响；注册表快照比对。

## Comments

2026-12-27 · 立项。序号来自 yt-dlp playlist_index（合集内第几条），单条解析无合集时整段无 collection，政策不变。本票只动元数据管线，不动 UI 分组（票 06）。