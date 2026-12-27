#include <QDate>
#include <QString>

#include <QtTest>

#include <core/mediaentry.h>
#include <core/namingtemplate.h>

using namespace octograb;

namespace {

MediaEntry entry(const QString &title = QStringLiteral("Never Gonna Give You Up"),
                 const QString &author = QStringLiteral("Rick Astley"))
{
    return MediaEntry{
        .platform = QStringLiteral("youtube"),
        .contentId = QStringLiteral("dQw4w9WgXcQ"),
        .title = title,
        .author = author,
    };
}

// 各字段齐全的条目：日期、分辨率、合集 ID 与序号都报全。
MediaEntry fullEntry()
{
    MediaEntry scripted = entry();
    scripted.uploadDate = QDate{2009, 10, 25};
    scripted.resolutionHeight = 1080;
    scripted.collection = Collection{CollectionKind::Playlist, QStringLiteral("My Playlist"),
                                     QStringLiteral("PL123"), 3};
    return scripted;
}

} // namespace

class TstNamingTemplate : public QObject
{
    Q_OBJECT

private slots:
    void defaultPatternReproducesTheLegacyName();
    void defaultOmitsMissingAuthorByteIdentical();
    void defaultOmitsBothFieldsByteIdentical();
    void everyPlaceholderTakesItsValue();
    void missingAuthorOmitsJoinSeparator();
    void missingTitleOmitsJoinSeparator();
    void bothMissingLeavesNothing();
    void missingDateOmitsSegment();
    void missingResolutionOmitsSegment();
    void missingCollectionOmitsSegment();
    void missingIndexOmitsSegment();
    void indexZeroTreatedAsMissing();
    void resolutionFormatsHeightWithP();
    void dateUsesIsoFormat();
    void illegalCharactersAreSanitized();
    void titleCappedAt80();
    void authorCappedAt40();
    void platformAndIdNeverTruncated();
    void baseNameBudgetCutsTitleFirst();
    void reservedLengthShrinksBudget();
    void longIdBudgetDropsTitleAndSeparatorCleanly();
    void emptyTemplateIsInvalid();
    void whitespaceTemplateIsInvalid();
    void unknownPlaceholderIsInvalid();
    void unclosedBraceIsInvalid();
    void strayClosingBraceIsInvalid();
    void pureIllegalLiteralIsInvalid();
    void validTemplatesPassValidation();
    void invalidRenderProducesNoName();
    void presetsAllContainIdAndValidate();
    void directoryRulesPresetsNoneFirstAndRoundTrip();
    void noneRuleHasNoSegment();
    void authorSegmentTakesAuthor();
    void authorSegmentMissingFallsBackToEmpty();
    void authorSegmentSanitizesIllegalChars();
    void authorSegmentCappedAt40();
    void collectionSegmentTakesTitle();
    void collectionSegmentMissingFallsBackToEmpty();
    void collectionSegmentCappedAt80();
    void platformSegmentTakesPlatform();
    void platformSegmentSanitizesAndCaps();
    void yearSegmentTakesUploadYear();
    void yearSegmentMissingFallsBackToEmpty();
    void tighterBaseNameBudgetCutsTitleFirst();
    void baseNameBudgetNeverExceeds150();
    void archivePreviewDefaultFlatShowsBothSamples();
    void archivePreviewAuthorRuleFallsBackForSparse();
    void archivePreviewDatePresetOmitsMissingDate();
    void archivePreviewYearRuleFallsBackForSparse();
    void archivePreviewCollectionRuleAndPreset();
    void archivePreviewPlatformRuleSegmentsBoth();
    void archivePreviewInvalidTemplateYieldsEmpty();
};

// 默认预设必须与现行 libraryBaseName 逐字节一致（升级零感知）。期望值取自既有
// 应用服务命名用例里钉死的字面量，是独立于引擎实现的真相源。
void TstNamingTemplate::defaultPatternReproducesTheLegacyName()
{
    QCOMPARE(renderNamingPattern(entry(), defaultNamingPattern()),
             QStringLiteral("[youtube] Rick Astley - Never Gonna Give You Up [dQw4w9WgXcQ]"));
}

// 缺作者：连同 " - " 整段省略，与现行 libraryBaseName 逐字节一致。
void TstNamingTemplate::defaultOmitsMissingAuthorByteIdentical()
{
    QCOMPARE(renderNamingPattern(entry(QStringLiteral("Never Gonna Give You Up"), QString()),
                                 defaultNamingPattern()),
             QStringLiteral("[youtube] Never Gonna Give You Up [dQw4w9WgXcQ]"));
}

// 作者与标题都缺：现行实现留下「] 」与「 [」两个结构空格（中间双空格），
// 引擎必须一字不差地复现，而不是顺手简化成单空格。
void TstNamingTemplate::defaultOmitsBothFieldsByteIdentical()
{
    QCOMPARE(renderNamingPattern(entry(QString(), QString()), defaultNamingPattern()),
             QStringLiteral("[youtube]  [dQw4w9WgXcQ]"));
}

void TstNamingTemplate::everyPlaceholderTakesItsValue()
{
    QCOMPARE(renderNamingPattern(fullEntry(),
                                 QStringLiteral("{title} {author} {platform} {id} {date} "
                                                "{resolution} {collection} {index}")),
             QStringLiteral("Never Gonna Give You Up Rick Astley youtube dQw4w9WgXcQ "
                            "2009-10-25 1080p My Playlist 3"));
}

void TstNamingTemplate::missingAuthorOmitsJoinSeparator()
{
    QCOMPARE(renderNamingPattern(entry(QStringLiteral("Never Gonna Give You Up"), QString()),
                                 QStringLiteral("{author} - {title}")),
             QStringLiteral("Never Gonna Give You Up"));
}

void TstNamingTemplate::missingTitleOmitsJoinSeparator()
{
    QCOMPARE(renderNamingPattern(entry(QString(), QStringLiteral("Rick Astley")),
                                 QStringLiteral("{author} - {title}")),
             QStringLiteral("Rick Astley"));
}

void TstNamingTemplate::bothMissingLeavesNothing()
{
    QCOMPARE(renderNamingPattern(entry(QString(), QString()),
                                 QStringLiteral("{author} - {title}")),
             QString());
}

void TstNamingTemplate::missingDateOmitsSegment()
{
    QCOMPARE(renderNamingPattern(entry(), QStringLiteral("{date} - {title}")),
             QStringLiteral("Never Gonna Give You Up"));
}

void TstNamingTemplate::missingResolutionOmitsSegment()
{
    QCOMPARE(renderNamingPattern(entry(), QStringLiteral("{resolution} - {title}")),
             QStringLiteral("Never Gonna Give You Up"));
}

void TstNamingTemplate::missingCollectionOmitsSegment()
{
    QCOMPARE(renderNamingPattern(entry(), QStringLiteral("{collection} - {title}")),
             QStringLiteral("Never Gonna Give You Up"));
}

void TstNamingTemplate::missingIndexOmitsSegment()
{
    QCOMPARE(renderNamingPattern(entry(), QStringLiteral("{index} - {title}")),
             QStringLiteral("Never Gonna Give You Up"));
}

void TstNamingTemplate::indexZeroTreatedAsMissing()
{
    MediaEntry scripted = entry();
    scripted.collection = Collection{CollectionKind::Playlist, QStringLiteral("My Playlist"),
                                     QStringLiteral("PL123"), 0};
    QCOMPARE(renderNamingPattern(scripted, QStringLiteral("{index} - {title}")),
             QStringLiteral("Never Gonna Give You Up"));
}

void TstNamingTemplate::resolutionFormatsHeightWithP()
{
    MediaEntry scripted = entry();
    scripted.resolutionHeight = 720;
    QCOMPARE(renderNamingPattern(scripted, QStringLiteral("{resolution}")),
             QStringLiteral("720p"));
}

void TstNamingTemplate::dateUsesIsoFormat()
{
    MediaEntry scripted = entry();
    scripted.uploadDate = QDate{2021, 1, 2};
    QCOMPARE(renderNamingPattern(scripted, QStringLiteral("{date}")),
             QStringLiteral("2021-01-02"));
}

void TstNamingTemplate::illegalCharactersAreSanitized()
{
    QCOMPARE(renderNamingPattern(entry(QStringLiteral("Give:You*Up?")),
                                 QStringLiteral("{title}")),
             QStringLiteral("Give You Up"));
}

void TstNamingTemplate::titleCappedAt80()
{
    QCOMPARE(renderNamingPattern(entry(QString(300, u'a')), QStringLiteral("{title}")).size(),
             qsizetype{80});
}

void TstNamingTemplate::authorCappedAt40()
{
    QCOMPARE(renderNamingPattern(entry(QStringLiteral("t"), QString(200, u'b')),
                                 QStringLiteral("{author}")).size(),
             qsizetype{40});
}

void TstNamingTemplate::platformAndIdNeverTruncated()
{
    MediaEntry scripted = entry();
    scripted.platform = QString(200, u'p');
    scripted.contentId = QString(200, u'i');
    QCOMPARE(renderNamingPattern(scripted, QStringLiteral("{platform} {id}")).size(),
             qsizetype{401});
}

// 主名超预算先砍标题段，内容 ID 一字不动。期望值独立算出：80 标题 + " [" + 100 ID
// + "]" = 183，超 150 共 33，标题砍到 47。
void TstNamingTemplate::baseNameBudgetCutsTitleFirst()
{
    MediaEntry scripted = entry(QString(300, u'a'));
    scripted.contentId = QString(100, u'x');
    const QString result = renderNamingPattern(scripted, QStringLiteral("{title} [{id}]"));
    QCOMPARE(result.size(), qsizetype{150});
    QCOMPARE(result, QString(47, u'a') + QStringLiteral(" [") + QString(100, u'x')
                         + QStringLiteral("]"));
}

void TstNamingTemplate::reservedLengthShrinksBudget()
{
    MediaEntry scripted = entry(QString(300, u'a'));
    scripted.contentId = QString(100, u'x');
    const QString result =
        renderNamingPattern(scripted, QStringLiteral("{title} [{id}]"), 4);
    QCOMPARE(result.size(), qsizetype{146});
    QVERIFY(result.endsWith(QStringLiteral(" [") + QString(100, u'x') + QStringLiteral("]")));
}

// 超长 ID 把主名预算压到标题整段砍空：标题与相邻分隔符一起干净省略（不留悬空
// " -" 残段），作者与 ID 一字不动。这是缺值省略政策在截断边界的有意行为——
// 内容 ID 实际很短，此边界仅为钉住政策、防止回归悬空分隔符。
void TstNamingTemplate::longIdBudgetDropsTitleAndSeparatorCleanly()
{
    MediaEntry scripted = entry(QString(300, u'a'), QString(200, u'b'));
    scripted.contentId = QString(95, u'x');
    const QString result = renderNamingPattern(scripted, defaultNamingPattern());
    QCOMPARE(result, QStringLiteral("[youtube] ") + QString(40, u'b') + QStringLiteral(" [")
                         + QString(95, u'x') + QStringLiteral("]"));
    QVERIFY(result.size() <= 150);
    QVERIFY(result.endsWith(QStringLiteral(" [") + QString(95, u'x') + QStringLiteral("]")));
}

void TstNamingTemplate::emptyTemplateIsInvalid()
{
    QVERIFY(validateNamingPattern(QString()).has_value());
}

void TstNamingTemplate::whitespaceTemplateIsInvalid()
{
    QVERIFY(validateNamingPattern(QStringLiteral("   ")).has_value());
}

void TstNamingTemplate::unknownPlaceholderIsInvalid()
{
    QVERIFY(validateNamingPattern(QStringLiteral("{foo}")).has_value());
}

void TstNamingTemplate::unclosedBraceIsInvalid()
{
    QVERIFY(validateNamingPattern(QStringLiteral("{title")).has_value());
}

void TstNamingTemplate::strayClosingBraceIsInvalid()
{
    QVERIFY(validateNamingPattern(QStringLiteral("title}")).has_value());
}

void TstNamingTemplate::pureIllegalLiteralIsInvalid()
{
    QVERIFY(validateNamingPattern(QStringLiteral("???")).has_value());
    QVERIFY(validateNamingPattern(QStringLiteral("<>:")).has_value());
}

void TstNamingTemplate::validTemplatesPassValidation()
{
    QVERIFY(!validateNamingPattern(QStringLiteral("{title}")).has_value());
    QVERIFY(!validateNamingPattern(QStringLiteral("myfile")).has_value());
    QVERIFY(!validateNamingPattern(defaultNamingPattern()).has_value());
}

void TstNamingTemplate::invalidRenderProducesNoName()
{
    QCOMPARE(renderNamingPattern(entry(), QStringLiteral("{foo}")), QString());
    QCOMPARE(renderNamingPattern(entry(), QString()), QString());
}

void TstNamingTemplate::presetsAllContainIdAndValidate()
{
    const QList<NamingPreset> &presets = namingPresets();
    QVERIFY(!presets.isEmpty());
    QCOMPARE(presets.first().pattern, defaultNamingPattern());
    for (const NamingPreset &preset : presets) {
        QVERIFY2(preset.pattern.contains(QStringLiteral("{id}")),
                 preset.pattern.toUtf8().constData());
        QVERIFY2(!validateNamingPattern(preset.pattern).has_value(),
                 preset.pattern.toUtf8().constData());
    }
}

// 目录规则预设（v0.6 票 04）：首项即默认「不分目录」，五种规则齐全，名字往返一致。
void TstNamingTemplate::directoryRulesPresetsNoneFirstAndRoundTrip()
{
    const QList<DirectoryRulePreset> &rules = directoryRules();
    QCOMPARE(rules.size(), qsizetype{5});
    QCOMPARE(rules.first().rule, DirectoryRule::None);
    QCOMPARE(rules.first().rule, defaultDirectoryRule());
    for (const DirectoryRulePreset &preset : rules) {
        QVERIFY(!preset.label.isEmpty());
        QCOMPARE(directoryRuleForName(directoryRuleName(preset.rule)), preset.rule);
    }
    QVERIFY(!directoryRuleForName(QStringLiteral("nonsense")).has_value());
}

void TstNamingTemplate::noneRuleHasNoSegment()
{
    QCOMPARE(directorySegmentFor(fullEntry(), DirectoryRule::None), QString());
}

void TstNamingTemplate::authorSegmentTakesAuthor()
{
    QCOMPARE(directorySegmentFor(entry(), DirectoryRule::Author), QStringLiteral("Rick Astley"));
}

// 缺值回落库根：目录段为空串，不造「未知」目录。
void TstNamingTemplate::authorSegmentMissingFallsBackToEmpty()
{
    QCOMPARE(directorySegmentFor(entry(QStringLiteral("t"), QString()), DirectoryRule::Author),
             QString());
}

void TstNamingTemplate::authorSegmentSanitizesIllegalChars()
{
    QCOMPARE(directorySegmentFor(entry(QStringLiteral("t"), QStringLiteral("Give:You*Up?")),
                                 DirectoryRule::Author),
             QStringLiteral("Give You Up"));
}

void TstNamingTemplate::authorSegmentCappedAt40()
{
    QCOMPARE(directorySegmentFor(entry(QStringLiteral("t"), QString(200, u'b')),
                                 DirectoryRule::Author).size(),
             qsizetype{40});
}

void TstNamingTemplate::collectionSegmentTakesTitle()
{
    QCOMPARE(directorySegmentFor(fullEntry(), DirectoryRule::Collection),
             QStringLiteral("My Playlist"));
}

void TstNamingTemplate::collectionSegmentMissingFallsBackToEmpty()
{
    QCOMPARE(directorySegmentFor(entry(), DirectoryRule::Collection), QString());
}

void TstNamingTemplate::collectionSegmentCappedAt80()
{
    MediaEntry scripted = entry();
    scripted.collection = Collection{CollectionKind::Playlist, QString(300, u'c')};
    QCOMPARE(directorySegmentFor(scripted, DirectoryRule::Collection).size(), qsizetype{80});
}

void TstNamingTemplate::platformSegmentTakesPlatform()
{
    QCOMPARE(directorySegmentFor(entry(), DirectoryRule::Platform), QStringLiteral("youtube"));
}

void TstNamingTemplate::platformSegmentSanitizesAndCaps()
{
    MediaEntry scripted = entry();
    scripted.platform = QStringLiteral("you:Tube");
    QCOMPARE(directorySegmentFor(scripted, DirectoryRule::Platform), QStringLiteral("you Tube"));
    scripted.platform = QString(200, u'p');
    QCOMPARE(directorySegmentFor(scripted, DirectoryRule::Platform).size(), qsizetype{80});
}

void TstNamingTemplate::yearSegmentTakesUploadYear()
{
    QCOMPARE(directorySegmentFor(fullEntry(), DirectoryRule::Year), QStringLiteral("2009"));
}

void TstNamingTemplate::yearSegmentMissingFallsBackToEmpty()
{
    QCOMPARE(directorySegmentFor(entry(), DirectoryRule::Year), QString());
}

// 整路径超长先砍标题段（v0.6 票 04）：主名预算收紧到 50 时，标题砍到 36，
// 内容 ID 与结构字符一字不动。期望独立算出：50 − " ["(2) − ID(11) − "]"(1) = 36。
void TstNamingTemplate::tighterBaseNameBudgetCutsTitleFirst()
{
    MediaEntry scripted = entry(QString(300, u'a'));
    const QString result =
        renderNamingPattern(scripted, QStringLiteral("{title} [{id}]"), 0, 50);
    QCOMPARE(result.size(), qsizetype{50});
    QCOMPARE(result, QString(36, u'a') + QStringLiteral(" [dQw4w9WgXcQ]"));
}

// 放宽预算也不超过主名 150 上限：min(150, maxBaseName) 生效，平台与 ID 永不截。
void TstNamingTemplate::baseNameBudgetNeverExceeds150()
{
    MediaEntry scripted = entry(QString(300, u'a'));
    scripted.contentId = QString(100, u'x');
    QCOMPARE(renderNamingPattern(scripted, QStringLiteral("{title} [{id}]"), 0, 500).size(),
             qsizetype{150});
}

// 归档设置页样例预览（v0.6 票 05）：默认模板 + 不分目录，两组固定样例渲染成相对库根
// 路径。齐全样例 = 现行命名（与 defaultPatternReproducesTheLegacyName 同一真相源）；
// 缺值样例缺作者，" - " 整段省略。期望是独立钉死的字面量，不复算引擎逻辑。
void TstNamingTemplate::archivePreviewDefaultFlatShowsBothSamples()
{
    const QStringList paths = archivePreviewPaths(defaultNamingPattern(), DirectoryRule::None);
    QCOMPARE(paths.size(), qsizetype{2});
    QCOMPARE(paths.at(0),
             QStringLiteral("[youtube] Rick Astley - Never Gonna Give You Up [dQw4w9WgXcQ]"));
    QCOMPARE(paths.at(1), QStringLiteral("[youtube] Sample Video [abc123]"));
}

// 按作者分目录：齐全样例落「作者段\主名」（Windows native 分隔符）；缺值样例无作者，
// 目录段回落库根，只剩主名——不造「未知」目录。
void TstNamingTemplate::archivePreviewAuthorRuleFallsBackForSparse()
{
    const QStringList paths = archivePreviewPaths(defaultNamingPattern(), DirectoryRule::Author);
    QCOMPARE(paths.at(0),
             QStringLiteral("Rick Astley\\[youtube] Rick Astley - Never Gonna Give You Up "
                            "[dQw4w9WgXcQ]"));
    QCOMPARE(paths.at(1), QStringLiteral("[youtube] Sample Video [abc123]"));
}

// 日期前置预设：齐全样例带 ISO 日期；缺值样例无日期，整段连同分隔符省略。
void TstNamingTemplate::archivePreviewDatePresetOmitsMissingDate()
{
    const QStringList paths =
        archivePreviewPaths(QStringLiteral("{date} {title} [{id}]"), DirectoryRule::None);
    QCOMPARE(paths.at(0),
             QStringLiteral("2009-10-25 Never Gonna Give You Up [dQw4w9WgXcQ]"));
    QCOMPARE(paths.at(1), QStringLiteral("Sample Video [abc123]"));
}

// 按年份分目录：齐全样例落「2009\主名」；缺值样例无上传日期，回落库根。
void TstNamingTemplate::archivePreviewYearRuleFallsBackForSparse()
{
    const QStringList paths = archivePreviewPaths(defaultNamingPattern(), DirectoryRule::Year);
    QCOMPARE(paths.at(0),
             QStringLiteral("2009\\[youtube] Rick Astley - Never Gonna Give You Up "
                            "[dQw4w9WgXcQ]"));
    QCOMPARE(paths.at(1), QStringLiteral("[youtube] Sample Video [abc123]"));
}

// 合集序号预设 + 按合集分目录：齐全样例目录段与主名都取合集；缺值样例无合集无序号，
// 主名整段省略、目录段回落库根。
void TstNamingTemplate::archivePreviewCollectionRuleAndPreset()
{
    const QStringList paths = archivePreviewPaths(
        QStringLiteral("{collection} {index} - {title} [{id}]"), DirectoryRule::Collection);
    QCOMPARE(paths.at(0),
             QStringLiteral("My Playlist\\My Playlist 3 - Never Gonna Give You Up "
                            "[dQw4w9WgXcQ]"));
    QCOMPARE(paths.at(1), QStringLiteral("Sample Video [abc123]"));
}

// 按平台分目录：两组样例都有平台，目录段都是 youtube。
void TstNamingTemplate::archivePreviewPlatformRuleSegmentsBoth()
{
    const QStringList paths = archivePreviewPaths(defaultNamingPattern(), DirectoryRule::Platform);
    QCOMPARE(paths.at(0),
             QStringLiteral("youtube\\[youtube] Rick Astley - Never Gonna Give You Up "
                            "[dQw4w9WgXcQ]"));
    QCOMPARE(paths.at(1), QStringLiteral("youtube\\[youtube] Sample Video [abc123]"));
}

// 非法模板：主名为空，两条预览都空串（设置页只预览已生效的合法模板，此分支兜底）。
void TstNamingTemplate::archivePreviewInvalidTemplateYieldsEmpty()
{
    const QStringList paths =
        archivePreviewPaths(QStringLiteral("{bogus}"), DirectoryRule::Author);
    QCOMPARE(paths.at(0), QString());
    QCOMPARE(paths.at(1), QString());
}

QTEST_GUILESS_MAIN(TstNamingTemplate)
#include "tst_namingtemplate.moc"