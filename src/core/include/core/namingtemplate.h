#pragma once

#include <optional>

#include <QList>
#include <QString>

#include <core/mediaentry.h>

namespace octograb {

// 命名模板（v0.6 票 03）：库内主名（不含扩展名与目录）由模板渲染，替换固定的
// 「[平台] 作者 - 标题 [内容ID]」。占位符 {title} {author} {platform} {id} {date}
// {resolution} {collection} {index}；缺值整段省略并带走相邻分隔符（沿用现行作者
// 省略规则）。sanitize、标题 80 / 作者 40 / 主名 150 截断预算、平台与内容 ID 永不
// 截断的政策一字不改；撞名 " (N)" 序号仍由 MediaLibrary 接在渲染结果之后。
//
// 本引擎只产出主名：扩展名由产物决定，目录段组装归票 04，设置入口归票 05。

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
// 模板非法时返回空串（不生效）；MediaLibrary 经 setNamingPattern 前置校验，只用合法模板。
QString renderNamingPattern(const MediaEntry &entry, const QString &pattern,
                            int reservedLength = 0);

} // namespace octograb
