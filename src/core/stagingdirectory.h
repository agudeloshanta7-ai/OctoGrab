#pragma once

#include <QDir>
#include <QUuid>

namespace octograb {

// 直投与 dtk 每次都从头写。只认新建的目录，保留前次中断时尚未入库的文件。
inline QString createRunDirectory(const QString &root, const QString &prefix, const QString &contentId)
{
    QString id;
    for (const QChar ch : contentId) {
        if (ch.isLetterOrNumber() || ch == '-' || ch == '_')
            id.append(ch);
    }
    QDir staging(root);
    if (root.isEmpty() || !staging.mkpath("."))
        return {};
    QString name = prefix + (id.isEmpty() ? QStringLiteral("run") : id);
    if (staging.exists(name))
        name += "-" + QUuid::createUuid().toString(QUuid::Id128);
    return staging.mkdir(name) ? staging.absoluteFilePath(name) : QString();
}

} // namespace octograb
