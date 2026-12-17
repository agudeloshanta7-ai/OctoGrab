#pragma once

#include <QList>
#include <QUrl>

namespace octograb {

// 从剪贴板文本里提取第一条 http(s) 链接（v0.2 票 01）。分享口令把链接夹在中文推广文案里，
// 整段递给 QUrl::fromUserInput 会判无效；这里只认 ASCII URL 字符，中文与全角标点天然截断。
// 网页嗅探只取第一条，保留原文。下载入口按首次出现的顺序去重。
QString extractFirstHttpUrl(const QString &text);
QList<QUrl> extractHttpUrls(const QString &text);

} // namespace octograb
