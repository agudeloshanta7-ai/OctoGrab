#pragma once

#include <optional>
#include <QString>

class QSettings;

namespace octograb {

// 未设置时返回空字符串。解密或旧值迁移失败时返回 nullopt。
std::optional<QString> readSecret(QSettings &settings, const QString &key);
bool writeSecret(QSettings &settings, const QString &key, const QString &value);

} // namespace octograb
