# 01 · 库目录递归重建与子目录兼容

Status: done
Blocked by: None (can start immediately)

[产品规格](../spec.md) · 用户故事 11、12、13

## 交付行为

`MediaLibrary::rebuild()` 从只扫顶层 `*.json` 改为递归扫描库目录（跳过符号链接），全局按 sidecar 修改时间排序（最近入库在前）。这是票 04 分目录的阻塞边：子目录里的条目必须与平铺时代一样被发现、索引、删除和导出。本票不改任何用户可见行为——平铺库的结果一字不变。

## 验收条件

- [x] 手工构造含多级子目录的库（sidecar + 媒体 + 同主名 jpg/srt），重启重建后条目齐全、排序按 sidecar 修改时间全局生效，与平铺库行为一致。
- [x] 媒体文件不在的 sidecar 照旧不索引；读不懂的 sidecar 不报错不猜测；符号链接不跟随。库目录仍是唯一事实来源，重建只读不写。
- [x] 子目录条目的删除联动（媒体/sidecar/封面/字幕）、封面发现（discoverLocalThumbnail）、导出清单、去重键 contains 全链路核对通过。
- [x] 既有平铺库的回归测试全部通过；新增递归重建、跨目录排序、子目录删除联动的测试先红后绿。
- [x] 真窗口浅深两主题核对子目录条目的显示与删除；注册表快照比对无意外写入。

## Comments

2026-12-27 · 立项。现状证据：rebuild 用 QDir::entryInfoList 非递归（src/core/medialibrary.cpp）；封面/字幕靠同目录同主名约定，分目录后约定不变。注意排查库目录统计类消费方（磁盘空间估算、导出）是否隐含平铺假设。

### 2026-12-27 — 落地记

**形状**：rebuild 改为显式递归 `collectSidecars`（sidecar 用 `QDir::Files | NoSymLinks` + `*.json` 名字过滤器，子目录用 `Dirs | NoSymLinks | NoDotAndDotDot` 逐层下钻），收集后全局按 sidecar 修改时间降序、同时间按文件名升序。删除/封面/字幕/导出/contains 全部从条目绝对路径派生，无平铺假设，一字未改；磁盘空间走 QStorageInfo 卷级查询，同样无平铺假设。`destinationFor` 的 destinationHash 兜底扫描仍是平铺——那是入库落点恢复路径，子目录落点归票 04，不在本票范围。

**为什么不用 QDirIterator**：实测（探针程序 + 红测试）Qt 6.8 Windows 上 `QDirIterator::Subdirectories` 会跟进 junction；且 `QFileInfo::isSymLink()` 对 junction 返回 false，`NoSymLinks` 挡不住。改为显式递归并对子目录补 `isJunction()` 跳过（非 Windows 恒 false，无需 ifdef）。真目录符号链接与文件符号链接由 NoSymLinks 挡。名字过滤器仍交给 QDir，大小写语义与平铺时代一致。

**测试（先红后绿，8 例新增）**：递归发现（两级/一级子目录 + jpg/srt 发现，红：0≠2）；跨目录全局排序（三档 sidecar 时间）；目录 junction 不跟随（红：QDirIterator 版多索引一条，mklink /J 无需管理员）；文件符号链接不扫（本机测试进程内 QFile::link 实造成功、未触发 QSKIP；媒体特意拷到链接旁保证断言可分辨）；子目录删除四件联动（含 srt，子目录本身留着）；导出形状与 contains；平铺同时间次序与 QDir::Time 逐字一致（含仅大小写不同的名字打平，期望取 QDir 公开行为不手抄排序）；子目录里三种不索引待遇不变且零警告。应用服务 219 项全过。

**真窗口验收（隔离库 build/accept-v06-01-lib，验后整删）**：夹具三条（平铺/一级/两级子目录，各带真 JPEG 封面，单层条目带 en.srt，sidecar 时间三档）。浅色：三条齐全、序为深层→单层→平铺、封面显示；行内删除深层条目，确认 dialog 后媒体/json/jpg 三件俱删、空子目录留着。设置窗主题盒切深色（下拉坐标点击落空一次，改聚焦后方向键成功——ComboBox 键盘路径可用）：深色显示正常，再删单层条目，四件（含 srt）俱删。正常关窗退出码 0。注册表终态与基线逐字 IDENTICAL（library/directory 验后删净、themeMode 复原 0）。

**全量**：MSVC 全量构建，CTest 18/18 通过，耗时 145.11 秒。

**留观**：文件符号链接用例在权限不足的机器上会 QSKIP（ junction 用例不依赖权限，恒跑）；本机实测未触发跳过。

### 2026-12-27 — 复查修正

code-review 两轴（固定点 85fac56）。Standards 无硬违规；Spec 无缺失、无 scope creep。

- **修**：跨目录同名同时间（用户复制条目）原比较器视为等价，std::sort 次序未定义——补完整路径末级打平，新增确定性用例。应用服务 220 项。
- **修**：测试夹具 moveEntrySet 手写同主名形状与既有 helper 重复、三处测试重复构造新路径——改为复用 sidecarPathFor/firstFramePathFor/librarySubtitlePath 取文件名并返回搬移后媒体路径（QVERIFY 不适用于非 void 函数，改 QTest::qFail）。
- **驳回（Spec 疑点 1，毫秒粒度）**：复查指旧 QDir::Time 用 msecsTo 毫秒截断、新比较器全精度会破坏平铺次序。核 Qt 6.8.3 qdir.cpp 源码（QDirSortItemComparator::operator()）：lastModified 返回的 QDateTime 本身毫秒精度，msecsTo 与 != 在 API 边界等价；时区参数只影响显示不影响比较；打平回退为大小写敏感文件名比较，与现实现一致。既有同时间（含仅大小写不同名字）回归用例已钉死该等价。
- **留观（Spec 疑点 3）**：junction 用例无 Q_OS_WIN 守卫——项目仅 Windows 构建（AGENTS.md 技术栈），仓库既有测试同样依赖 Windows 语义（占用句柄删文件等），不加守卫。
- destinationFor 平铺兜底属票 04 范围，两轴均确认判断正确。

修正后全量重编，CTest 18/18 通过，耗时 145.54 秒。