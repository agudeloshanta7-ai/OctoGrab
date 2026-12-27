#pragma once

#include <optional>

#include <QList>
#include <QString>
#include <QStringList>

#include <core/mediaentry.h>

namespace octograb {

// 命名模板与目录规则（v0.6 票 03 / 04）：库内落点 = 库根 / 目录段 / 模板主名。
// 主名由模板渲染，替换固定的「[平台] 作者 - 标题 [内容ID]」。占位符 {title} {author}
// {platform} {id} {date} {resolution} {collection} {index}；缺值整段省略并带走相邻
// 分隔符（沿用现行作者省略规则）。sanitize、标题 80 / 作者 40 / 主名 150 截断预算、
// 平台与内容 ID 永不截断的政策一字不改；撞名 " (N)" 序号仍由 MediaLibrary 接在渲染
// 结果之后。目录段由目录规则单选决定（不分目录 / 按作者 / 按合集 / 按平台 / 按年份），
// 各自 sanitize 并限长，缺值回落库根（空串），不造「未知」目录。
//
// 本引擎产出主名与目录段：扩展名由产物决定，落点组装归 MediaLibrary，设置入口归票 05。

// 一套命名预设。pattern 是模板串，label 是设置页显示名。
struct NamingPreset {
    QString label;
    QString pattern;
};

// 预设列表，首项即默认（现行命名，升级零感知）；其余预设均含 {id}。
const QList<NamingPreset> &namingPresets();

// 默认模板串：[平台] 作者 - 标题 [内容ID]。
QString defaultNamingPattern();

// 校验模板（供设置页复用，票 05）：合法返回 std::nullopt，非法返回错误描述。
// 未知占位符、空模板、纯非法字面量、未闭合的 { 都视为非法。
std::optional<QString> validateNamingPattern(const QString &pattern);

// 渲染主名。reservedLength 是给撞名后缀 " (N)" 预留的字符数（后缀截断后才接上）。
// maxBaseNameLength 是主名总上限（默认 150）；整路径超长时落点组装会收紧它，引擎按
// 「先砍标题段」政策在更小的预算里重组装（平台与内容 ID 永不截）。实际预算取
// min(150, maxBaseNameLength) − reservedLength。模板非法时返回空串（不生效）；
// MediaLibrary 经 setNamingPattern 前置校验，只用合法模板。
QString renderNamingPattern(const MediaEntry &entry, const QString &pattern,
                            int reservedLength = 0, int maxBaseNameLength = 150);

// 分目录规则（v0.6 票 04）：单选预设，决定库根之下的目录段取哪个字段。
enum class DirectoryRule {
    None,       // 不分目录（默认，平铺现状）
    Author,     // 按作者
    Collection, // 按合集（取标题）
    Platform,   // 按平台
    Year,       // 按年份（取上传日期的年）
};

// 规则名 ↔ 枚举（持久化与设置页用，照 collectionKindName 先例）。认不出返回 nullopt。
QString directoryRuleName(DirectoryRule rule);
std::optional<DirectoryRule> directoryRuleForName(const QString &name);

// 一套目录规则预设。rule 是枚举，label 是设置页显示名。
struct DirectoryRulePreset {
    QString label;
    DirectoryRule rule;
};

// 预设列表，首项即默认「不分目录」。
const QList<DirectoryRulePreset> &directoryRules();
DirectoryRule defaultDirectoryRule();

// 目录段：按规则取对应字段，sanitize 并限长（作者 40 / 合集标题 80 / 平台 80 / 年份 4）。
// 缺值返回空串——落点组装据此回落库根，不造「未知」目录。None 恒空。
QString directorySegmentFor(const MediaEntry &entry, DirectoryRule rule);

// 归档设置页的实时样例预览（v0.6 票 05）：两组固定样例条目（字段齐全 / 缺值），经与
// 入库落点同一引擎（directorySegmentFor + renderNamingPattern）渲染成相对库根的
// 「目录段/主名」路径，native 分隔符。扩展名入库才定、不预猜，与任务详情预计路径同口径；
// 缺值目录段回落库根（只剩主名）。返回两条，顺序固定：齐全在前、缺值在后。
// 模板非法时主名为空，该条预览为空串（设置页只预览已生效的合法模板，此分支兜底）。
QStringList archivePreviewPaths(const QString &pattern, DirectoryRule rule);

} // namespace octograb
