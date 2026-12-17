#include "pastedlink.h"

#include <QRegularExpression>
#include <QSet>

namespace octograb {

static QStringList linksIn(const QString &text)
{
    // 白名单只收 ASCII URL 字符：中文、全角标点、空格天然截断，分享口令里链接后面
    // 紧跟的推广文案不会粘进来。括号与引号不收——它们更常是文案的包裹符而不是 URL 的一部分。
    static const QRegularExpression re(
        QStringLiteral("https?://(?:(?![,;]https?://)[A-Za-z0-9\\-._~:/?#@!$&*+,;=%])+"),
        QRegularExpression::CaseInsensitiveOption);
    QStringList links;
    auto matches = re.globalMatch(text);
    while (matches.hasNext()) {
        QString link = matches.next().captured();
        while (!link.isEmpty() && QStringLiteral(".,;:!").contains(link.back()))
            link.chop(1);
        const QUrl url(link);
        if (url.isValid() && !url.host().isEmpty())
            links.append(link);
    }
    return links;
}

QString extractFirstHttpUrl(const QString &text)
{
    return linksIn(text).value(0);
}

QList<QUrl> extractHttpUrls(const QString &text)
{
    QList<QUrl> urls;
    QSet<QUrl> seen;
    for (const QString &link : linksIn(text)) {
        const QUrl url(link);
        if (!seen.contains(url)) {
            seen.insert(url);
            urls.append(url);
        }
    }
    return urls;
}

} // namespace octograb
