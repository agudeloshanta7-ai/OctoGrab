#include <core/namingtemplate.h>

#include <QDate>
#include <QDir>
#include <QHash>

namespace octograb {

namespace {

// 主名各段的长度上限。平台与内容 ID 是去重键的两半，任何情况下都不截；
// 超出总上限的部分先砍标题，再作者、再合集标题（与标题同档）。
constexpr int kMaxTitleLength = 80;
constexpr int kMaxAuthorLength = 40;
constexpr int kMaxCollectionLength = 80;
constexpr int kMaxBaseNameLength = 150;
// 目录段限长（v0.6 票 04）：平台段套用通用上限（真实平台名都很短），作者与合集标题
// 沿用各自主名档。年份天然 4 位，无需另设。
constexpr int kMaxDirectorySegmentLength = 80;

// Windows 会静默吃掉文件名末尾的点与空格，留着就会与 sidecar 的主名对不上。
void stripTrailingDotsAndSpaces(QString &text)
{
    while (!text.isEmpty() && (text.endsWith(u'.') || text.endsWith(u' ')))
        text.chop(1);
}

// 非法字符换成空格而不是删掉：删掉会把「标题: 副标题」粘成「标题副标题」。
void replaceIllegalChars(QString &text)
{
    for (QChar &character : text) {
        if (character.unicode() < 0x20 || QStringLiteral("<>:\"/\\|?*").contains(character))
            character = u' ';
    }
}

QString sanitizeComponent(const QString &component)
{
    QString text = component;
    replaceIllegalChars(text);
    text = text.simplified();
    stripTrailingDotsAndSpaces(text);
    return text;
}

QString truncateComponent(const QString &component, int maxLength)
{
    if (component.size() <= maxLength)
        return component;
    QString text = component;
    text.truncate(maxLength);
    stripTrailingDotsAndSpaces(text);
    return text;
}

// 模板字面量里的非法字符同样换空格，但不做 simplified / 去尾——「] 」这类结构
// 空格是默认命名逐字节一致的一部分，不能被洗掉。
QString sanitizeLiteral(const QString &literal)
{
    QString text = literal;
    replaceIllegalChars(text);
    return text;
}

// 分隔符字符：空白与常见连接标点。方括号/圆括号是结构字符不算分隔符——
// 「] 」「 [」要在缺值时保留，「 - 」要在任一侧缺值时整段带走。
bool isSeparatorChar(QChar character)
{
    if (character.isSpace())
        return true;
    return QStringLiteral("-_.·–—~/+=,;:").contains(character);
}

bool isSeparatorOnly(const QString &text)
{
    if (text.isEmpty())
        return false;
    for (QChar character : text) {
        if (!isSeparatorChar(character))
            return false;
    }
    return true;
}

bool isKnownPlaceholder(const QString &name)
{
    static const QStringList known{QStringLiteral("title"),      QStringLiteral("author"),
                                   QStringLiteral("platform"),   QStringLiteral("id"),
                                   QStringLiteral("date"),       QStringLiteral("resolution"),
                                   QStringLiteral("collection"), QStringLiteral("index")};
    return known.contains(name);
}

struct Token {
    bool placeholder = false;
    QString text; // 字面量原文，或占位符名
};

// 解析模板为字面量/占位符序列。非法返回错误描述，合法返回 nullopt 并填 tokens。
std::optional<QString> parsePattern(const QString &pattern, QList<Token> &tokens)
{
    tokens.clear();
    if (pattern.trimmed().isEmpty())
        return QStringLiteral("模板不能为空");

    QString literal;
    bool anyPlaceholder = false;
    int i = 0;
    while (i < pattern.size()) {
        const QChar character = pattern.at(i);
        if (character == u'{') {
            if (!literal.isEmpty()) {
                tokens.append({false, literal});
                literal.clear();
            }
            const int close = pattern.indexOf(u'}', i + 1);
            if (close < 0)
                return QStringLiteral("占位符未闭合：{");
            const QString name = pattern.mid(i + 1, close - i - 1);
            if (!isKnownPlaceholder(name))
                return QStringLiteral("未知占位符：{%1}").arg(name);
            tokens.append({true, name});
            anyPlaceholder = true;
            i = close + 1;
        } else if (character == u'}') {
            return QStringLiteral("多余的 }");
        } else {
            literal += character;
            ++i;
        }
    }
    if (!literal.isEmpty())
        tokens.append({false, literal});

    // 纯非法字面量：没有任何占位符，字面量洗完后空无一物。
    if (!anyPlaceholder) {
        QString combined;
        for (const Token &token : tokens)
            combined += sanitizeLiteral(token.text);
        if (combined.trimmed().isEmpty())
            return QStringLiteral("模板只含非法字符");
    }
    return std::nullopt;
}

// 占位符取值：sanitize + 各段截断预算。缺值返回空串（渲染时整段省略）。
QString placeholderValue(const QString &name, const MediaEntry &entry)
{
    if (name == QStringLiteral("title"))
        return truncateComponent(sanitizeComponent(entry.title), kMaxTitleLength);
    if (name == QStringLiteral("author"))
        return truncateComponent(sanitizeComponent(entry.author), kMaxAuthorLength);
    if (name == QStringLiteral("platform"))
        return sanitizeComponent(entry.platform);
    if (name == QStringLiteral("id"))
        return sanitizeComponent(entry.contentId);
    if (name == QStringLiteral("date"))
        return entry.uploadDate && entry.uploadDate->isValid()
                   ? entry.uploadDate->toString(Qt::ISODate)
                   : QString();
    if (name == QStringLiteral("resolution"))
        return entry.resolutionHeight && *entry.resolutionHeight > 0
                   ? QString::number(*entry.resolutionHeight) + QStringLiteral("p")
                   : QString();
    if (name == QStringLiteral("collection"))
        return entry.collection
                   ? truncateComponent(sanitizeComponent(entry.collection->title),
                                       kMaxCollectionLength)
                   : QString();
    if (name == QStringLiteral("index"))
        return entry.collection && entry.collection->index && *entry.collection->index > 0
                   ? QString::number(*entry.collection->index)
                   : QString();
    return {};
}

// 按 tokens 与当前取值组装主名：空占位符整段省略，相邻的纯分隔符字面量一起带走。
QString assemble(const QList<Token> &tokens, const QHash<QString, QString> &values)
{
    const auto emptyPlaceholder = [&](int index) {
        return tokens.at(index).placeholder && values.value(tokens.at(index).text).isEmpty();
    };
    const auto nearestPlaceholder = [&](int from, int step) {
        for (int k = from + step; k >= 0 && k < tokens.size(); k += step) {
            if (tokens.at(k).placeholder)
                return k;
        }
        return -1;
    };

    QString result;
    for (int k = 0; k < tokens.size(); ++k) {
        const Token &token = tokens.at(k);
        if (token.placeholder) {
            result += values.value(token.text);
            continue;
        }
        const QString literal = sanitizeLiteral(token.text);
        if (isSeparatorOnly(literal)) {
            const int before = nearestPlaceholder(k, -1);
            const int after = nearestPlaceholder(k, +1);
            if ((before >= 0 && emptyPlaceholder(before))
                || (after >= 0 && emptyPlaceholder(after)))
                continue; // 缺值带走相邻分隔符
        }
        result += literal;
    }
    result = result.trimmed();
    stripTrailingDotsAndSpaces(result);
    return result;
}

} // namespace

const QList<NamingPreset> &namingPresets()
{
    static const QList<NamingPreset> presets{
        {QStringLiteral("默认（平台 + 作者 + 标题）"),
         QStringLiteral("[{platform}] {author} - {title} [{id}]")},
        {QStringLiteral("日期前置"), QStringLiteral("{date} {title} [{id}]")},
        {QStringLiteral("作者前置"), QStringLiteral("{author} - {title} [{id}]")},
        {QStringLiteral("纯标题"), QStringLiteral("{title} [{id}]")},
        {QStringLiteral("合集序号"),
         QStringLiteral("{collection} {index} - {title} [{id}]")},
    };
    return presets;
}

QString defaultNamingPattern()
{
    return namingPresets().first().pattern;
}

std::optional<QString> validateNamingPattern(const QString &pattern)
{
    QList<Token> tokens;
    return parsePattern(pattern, tokens);
}

QString renderNamingPattern(const MediaEntry &entry, const QString &pattern, int reservedLength,
                            int maxBaseNameLength)
{
    QList<Token> tokens;
    if (parsePattern(pattern, tokens))
        return {}; // 非法模板不生效

    QHash<QString, QString> values;
    for (const Token &token : tokens) {
        if (token.placeholder && !values.contains(token.text))
            values.insert(token.text, placeholderValue(token.text, entry));
    }

    QString result = assemble(tokens, values);
    const int budget = qMin(kMaxBaseNameLength, maxBaseNameLength) - reservedLength;
    // 超预算先砍标题段，再作者、再合集；平台与内容 ID 永不截断（撑满也不截，
    // 与现行政策一致）。每轮按当前溢出量从右侧砍一段，重组装直到落入预算。
    const QStringList truncatable{QStringLiteral("title"), QStringLiteral("author"),
                                  QStringLiteral("collection")};
    while (result.size() > budget) {
        bool reduced = false;
        for (const QString &name : truncatable) {
            const QString value = values.value(name);
            if (value.isEmpty())
                continue;
            const int overflow = result.size() - budget;
            values.insert(name, truncateComponent(value, qMax(0, value.size() - overflow)));
            reduced = true;
            break;
        }
        if (!reduced)
            break;
        result = assemble(tokens, values);
    }
    return result;
}

QString directoryRuleName(DirectoryRule rule)
{
    switch (rule) {
    case DirectoryRule::None:
        return QStringLiteral("none");
    case DirectoryRule::Author:
        return QStringLiteral("author");
    case DirectoryRule::Collection:
        return QStringLiteral("collection");
    case DirectoryRule::Platform:
        return QStringLiteral("platform");
    case DirectoryRule::Year:
        return QStringLiteral("year");
    }
    return {};
}

std::optional<DirectoryRule> directoryRuleForName(const QString &name)
{
    for (const DirectoryRulePreset &preset : directoryRules()) {
        if (directoryRuleName(preset.rule) == name)
            return preset.rule;
    }
    return std::nullopt;
}

const QList<DirectoryRulePreset> &directoryRules()
{
    static const QList<DirectoryRulePreset> rules{
        {QStringLiteral("不分目录"), DirectoryRule::None},
        {QStringLiteral("按作者"), DirectoryRule::Author},
        {QStringLiteral("按合集"), DirectoryRule::Collection},
        {QStringLiteral("按平台"), DirectoryRule::Platform},
        {QStringLiteral("按年份"), DirectoryRule::Year},
    };
    return rules;
}

DirectoryRule defaultDirectoryRule()
{
    return DirectoryRule::None;
}

QString directorySegmentFor(const MediaEntry &entry, DirectoryRule rule)
{
    switch (rule) {
    case DirectoryRule::None:
        return {};
    case DirectoryRule::Author:
        return truncateComponent(sanitizeComponent(entry.author), kMaxAuthorLength);
    case DirectoryRule::Collection:
        return entry.collection
                   ? truncateComponent(sanitizeComponent(entry.collection->title),
                                       kMaxCollectionLength)
                   : QString();
    case DirectoryRule::Platform:
        return truncateComponent(sanitizeComponent(entry.platform), kMaxDirectorySegmentLength);
    case DirectoryRule::Year:
        return entry.uploadDate && entry.uploadDate->isValid()
                   ? QString::number(entry.uploadDate->year())
                   : QString();
    }
    return {};
}

QStringList archivePreviewPaths(const QString &pattern, DirectoryRule rule)
{
    // 两组固定样例，内存构造、不依赖真实媒体库（票 05）。齐全样例字段全报；缺值样例
    // 只有平台 / 内容 ID / 标题，作者 / 日期 / 分辨率 / 合集 / 序号皆缺——演示占位符整段
    // 省略与目录段回落库根。值与 tst_namingtemplate 的 fullEntry 对齐，期望可独立钉死。
    MediaEntry full;
    full.platform = QStringLiteral("youtube");
    full.contentId = QStringLiteral("dQw4w9WgXcQ");
    full.title = QStringLiteral("Never Gonna Give You Up");
    full.author = QStringLiteral("Rick Astley");
    full.uploadDate = QDate{2009, 10, 25};
    full.resolutionHeight = 1080;
    full.collection = Collection{CollectionKind::Playlist, QStringLiteral("My Playlist"),
                                 QStringLiteral("PL123"), 3};

    MediaEntry sparse;
    sparse.platform = QStringLiteral("youtube");
    sparse.contentId = QStringLiteral("abc123");
    sparse.title = QStringLiteral("Sample Video");

    QStringList paths;
    for (const MediaEntry &sample : {full, sparse}) {
        const QString segment = directorySegmentFor(sample, rule);
        const QString stem = renderNamingPattern(sample, pattern);
        // 与任务详情预计路径同口径：主名为空（非法模板）不留半截路径。
        paths << (stem.isEmpty()
                      ? QString()
                      : QDir::toNativeSeparators(segment.isEmpty()
                                                   ? stem
                                                   : segment + QLatin1Char('/') + stem));
    }
    return paths;
}

} // namespace octograb
