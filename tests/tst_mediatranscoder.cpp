#include <QtTest>

#include <QDir>
#include <QFile>
#include <QTemporaryDir>

#include <core/format.h>
#include <core/mediatranscoder.h>

using namespace octograb;

// 格式转换器（票 22，ADR-0014）：判定矩阵、命令形状、进度解析是纯函数；
// 队列那半边（串行、超时、失败保留原文件、进度百分比）起真进程跑，进程是
// fakeffmpeg 拷出来的假 ffmpeg/ffprobe（环境变量指挥），不依赖托管 ffmpeg。
class TstMediaTranscoder : public QObject
{
    Q_OBJECT

private slots:
    void keepContainerNeverConverts();
    void matchingCodecAndContainerIsUntouched();
    void containerOnlyDifferenceIsRemux();
    void codecDifferenceIsTranscode();
    void probeNamesMatchHevcNotH265();
    void failedProbeFallsBackToTranscode();
    void remuxCommandIsPureStreamCopy();
    void transcodeCommandShape();
    void audioCopyMatrix();
    void probeCommandAsksJson();
    void progressParsing();
    void formatNamesRoundTrip();
    void convertsAnythingFollowsContainer();
    void parseProbeSkipsAttachedPicAndMapsContainer();
    void serialQueueRunsOneAtATime();
    void timeoutKillsJobAndQueueContinues();
    void failureRemovesHalfProductKeepsOriginal();
    void successReplacesOriginalAndReportsProgress();
    void restartedConversionLeavesUnverifiedOutputAlone();
    void untouchedNeverStartsFfmpeg();
    void probedContainerBeatsFileSuffix();
    void remuxReportsProgressToo();
    void ffmpegLossEmitsFinishedForWholeQueue();
    void subtitlesRideRemuxWithPerContainerCodec();
    void subtitlesRideTranscodeWithoutChangingTheRecipe();
    void untouchedBecomesRemuxWhenSubtitlesRideAlong();
    void subtitleLanguageTagsUseIso639AndUnknownOmits();
    void subtitleTagsOffsetBySourceSubtitleTracks();
    void probeCountsSourceSubtitleStreams();
    void embedOnlyJobRemuxesIntoTheSourceContainer();
    // v0.3 票 06：音频输出格式（MP3/M4A/OGG）。
    void audioFormatNamesRoundTrip();
    void audioModeMatrix();
    void audioRemuxCommandDropsVideoAndCopiesAudio();
    void audioTranscodeRecipesPerFormat();
    void parseProbeMapsCommaContainerNames();
    void audioJobTranscodesThroughTheRealQueue();
    void audioJobUntouchedNeverStartsFfmpeg();

private:
    // 假 ffmpeg/ffprobe 夹具：临时目录里拷两个名字，输入文件与日志/闸门路径都备齐。
    struct FakeBin
    {
        FakeBin()
        {
            const QDir source(QStringLiteral(OCTOGRAB_FAKEFFMPEG_DIR));
            QFile::copy(source.filePath(QStringLiteral("fakeffmpeg.exe")),
                        dir.filePath(QStringLiteral("ffmpeg.exe")));
            QFile::copy(source.filePath(QStringLiteral("fakeffmpeg.exe")),
                        dir.filePath(QStringLiteral("ffprobe.exe")));
        }

        QString ffmpegPath() const { return dir.filePath(QStringLiteral("ffmpeg.exe")); }
        QString plant(const QString &name)
        {
            const QString path = dir.filePath(name);
            QFile file(path);
            file.open(QIODevice::WriteOnly);
            file.write("source bytes");
            file.close();
            return path;
        }
        QString logPath() const { return dir.filePath(QStringLiteral("ffmpeg.log")); }
        QString gatePath() const { return dir.filePath(QStringLiteral("gate")); }
        QString readLog() const
        {
            QFile file(logPath());
            file.open(QIODevice::ReadOnly);
            return QString::fromUtf8(file.readAll());
        }

        QTemporaryDir dir;
    };

    static ConversionJob job(const QString &input, const FormatSelection &format)
    {
        return ConversionJob{input, QStringLiteral("youtube"), QStringLiteral("id"), format};
    }
    static void setProbeJson(const QByteArray &json) { qputenv("OCTOGRAB_FAKEPROBE_JSON", json); }
    static QByteArray probeJson(const QByteArray &videoCodec,
                                const QByteArray &formatName,
                                bool attachedPicFirst = false)
    {
        QByteArray streams = "\"streams\":[";
        if (attachedPicFirst)
            streams += "{\"codec_type\":\"video\",\"codec_name\":\"mjpeg\","
                       "\"disposition\":{\"attached_pic\":1}},";
        streams += "{\"codec_type\":\"video\",\"codec_name\":\"" + videoCodec + "\"},"
                   "{\"codec_type\":\"audio\",\"codec_name\":\"aac\"}";
        return "{" + streams + "],\"format\":{\"duration\":\"10.0\",\"format_name\":\""
               + formatName + "\"}}";
    }
    // 纯音频探针：只有一条音频流（无视频），封装名照 ffprobe 的真实报法。
    static QByteArray audioProbeJson(const QByteArray &audioCodec, const QByteArray &formatName)
    {
        return "{\"streams\":[{\"codec_type\":\"audio\",\"codec_name\":\"" + audioCodec
               + "\"}],\"format\":{\"duration\":\"10.0\",\"format_name\":\"" + formatName + "\"}}";
    }
    static ConversionJob audioJob(const QString &input, AudioFormat format)
    {
        ConversionJob j{input, QStringLiteral("youtube"), QStringLiteral("id"), FormatSelection{}};
        j.audioFormat = format;
        return j;
    }
};

void TstMediaTranscoder::keepContainerNeverConverts()
{
    FormatSelection format;
    format.codec = VideoCodec::H264;
    QCOMPARE(MediaTranscoder::modeFor(QStringLiteral("h264"), QStringLiteral("mp4"), format),
             ConversionMode::Untouched);
}

void TstMediaTranscoder::matchingCodecAndContainerIsUntouched()
{
    const FormatSelection format{ContainerFormat::Mp4, VideoCodec::H264};
    QCOMPARE(MediaTranscoder::modeFor(QStringLiteral("h264"), QStringLiteral("mp4"), format),
             ConversionMode::Untouched);
    // 跟随源 + 封装已符：也不动。
    const FormatSelection source{ContainerFormat::Mkv, VideoCodec::Source};
    QCOMPARE(MediaTranscoder::modeFor(QStringLiteral("av1"), QStringLiteral("mkv"), source),
             ConversionMode::Untouched);
}

void TstMediaTranscoder::containerOnlyDifferenceIsRemux()
{
    // 编码已符（或跟随源）、封装不符 → 流复制转封装。
    const FormatSelection h264{ContainerFormat::Mkv, VideoCodec::H264};
    QCOMPARE(MediaTranscoder::modeFor(QStringLiteral("h264"), QStringLiteral("mp4"), h264),
             ConversionMode::Remux);
    const FormatSelection source{ContainerFormat::Mp4, VideoCodec::Source};
    QCOMPARE(MediaTranscoder::modeFor(QStringLiteral("vp9"), QStringLiteral("webm"), source),
             ConversionMode::Remux);
}

void TstMediaTranscoder::codecDifferenceIsTranscode()
{
    const FormatSelection h265{ContainerFormat::Mp4, VideoCodec::H265};
    QCOMPARE(MediaTranscoder::modeFor(QStringLiteral("h264"), QStringLiteral("mp4"), h265),
             ConversionMode::Transcode);
    // 封装也不符时编码不符照样转码（不是转封装）。
    QCOMPARE(MediaTranscoder::modeFor(QStringLiteral("h264"), QStringLiteral("mkv"), h265),
             ConversionMode::Transcode);
}

void TstMediaTranscoder::probeNamesMatchHevcNotH265()
{
    // ffprobe 报 hevc 而不是 h265：目标 H.265 要认得探针名，否则白转一道。
    const FormatSelection h265{ContainerFormat::Mp4, VideoCodec::H265};
    QCOMPARE(MediaTranscoder::modeFor(QStringLiteral("hevc"), QStringLiteral("mp4"), h265),
             ConversionMode::Untouched);
    QCOMPARE(MediaTranscoder::modeFor(QStringLiteral("h265"), QStringLiteral("mp4"), h265),
             ConversionMode::Transcode);
}

void TstMediaTranscoder::failedProbeFallsBackToTranscode()
{
    // 探针失败 → 源编码空串：不匹配任何目标编码，落转码（保守路）。
    const FormatSelection h264{ContainerFormat::Mp4, VideoCodec::H264};
    QCOMPARE(MediaTranscoder::modeFor(QString(), QStringLiteral("mp4"), h264),
             ConversionMode::Transcode);
    // 跟随源例外：本来就只转封装，探针失败也照转（转不了再走失败路）。
    const FormatSelection source{ContainerFormat::Mkv, VideoCodec::Source};
    QCOMPARE(MediaTranscoder::modeFor(QString(), QStringLiteral("mp4"), source),
             ConversionMode::Remux);
}

void TstMediaTranscoder::remuxCommandIsPureStreamCopy()
{
    const QStringList args =
        MediaTranscoder::remuxArguments(QStringLiteral("in.mp4"), QStringLiteral("out.mkv"));
    QCOMPARE(args.first(), QStringLiteral("-nostdin"));
    QVERIFY(args.contains(QStringLiteral("-y")));
    const int copy = args.indexOf(QStringLiteral("-c"));
    QVERIFY(copy >= 0);
    QCOMPARE(args.at(copy + 1), QStringLiteral("copy"));
    // 转封装也报百分比（行显「转换中 x%」，与转码同一条进度路）。
    QCOMPARE(args.at(args.indexOf(QStringLiteral("-progress")) + 1), QStringLiteral("pipe:1"));
    QCOMPARE(args.last(), QStringLiteral("out.mkv"));
    QVERIFY(args.indexOf(QStringLiteral("in.mp4")) >= 0);
}

void TstMediaTranscoder::transcodeCommandShape()
{
    const QStringList x264 = MediaTranscoder::transcodeArguments(
        QStringLiteral("in.mp4"), QStringLiteral("out.mp4"), VideoCodec::H264, true);
    QCOMPARE(x264.at(x264.indexOf(QStringLiteral("-c:v")) + 1), QStringLiteral("libx264"));
    QCOMPARE(x264.at(x264.indexOf(QStringLiteral("-crf")) + 1), QStringLiteral("18"));
    QCOMPARE(x264.at(x264.indexOf(QStringLiteral("-preset")) + 1), QStringLiteral("medium"));
    QCOMPARE(x264.at(x264.indexOf(QStringLiteral("-pix_fmt")) + 1), QStringLiteral("yuv420p"));
    QCOMPARE(x264.at(x264.indexOf(QStringLiteral("-progress")) + 1), QStringLiteral("pipe:1"));
    QCOMPARE(x264.at(x264.indexOf(QStringLiteral("-c:a")) + 1), QStringLiteral("copy"));
    QCOMPARE(x264.last(), QStringLiteral("out.mp4"));

    const QStringList x265 = MediaTranscoder::transcodeArguments(
        QStringLiteral("in.mp4"), QStringLiteral("out.mkv"), VideoCodec::H265, false);
    QCOMPARE(x265.at(x265.indexOf(QStringLiteral("-c:v")) + 1), QStringLiteral("libx265"));
    QCOMPARE(x265.at(x265.indexOf(QStringLiteral("-crf")) + 1), QStringLiteral("23"));
    QCOMPARE(x265.at(x265.indexOf(QStringLiteral("-c:a")) + 1), QStringLiteral("aac"));
    QCOMPARE(x265.at(x265.indexOf(QStringLiteral("-b:a")) + 1), QStringLiteral("192k"));
}

void TstMediaTranscoder::audioCopyMatrix()
{
    // MKV 几乎全收。
    QVERIFY(MediaTranscoder::audioCopyable(ContainerFormat::Mkv, QStringLiteral("vorbis")));
    QVERIFY(MediaTranscoder::audioCopyable(ContainerFormat::Mkv, QStringLiteral("aac")));
    // MP4 只收常见几种。
    QVERIFY(MediaTranscoder::audioCopyable(ContainerFormat::Mp4, QStringLiteral("aac")));
    QVERIFY(MediaTranscoder::audioCopyable(ContainerFormat::Mp4, QStringLiteral("mp3")));
    QVERIFY(MediaTranscoder::audioCopyable(ContainerFormat::Mp4, QStringLiteral("opus")));
    QVERIFY(!MediaTranscoder::audioCopyable(ContainerFormat::Mp4, QStringLiteral("vorbis")));
    QVERIFY(!MediaTranscoder::audioCopyable(ContainerFormat::Mp4, QStringLiteral("wmav2")));
    // 没有音频流：copy 无害。
    QVERIFY(MediaTranscoder::audioCopyable(ContainerFormat::Mp4, QString()));
}

void TstMediaTranscoder::probeCommandAsksJson()
{
    const QStringList args = MediaTranscoder::probeArguments(QStringLiteral("in.mp4"));
    QCOMPARE(args.first(), QStringLiteral("-v"));
    QVERIFY(args.contains(QStringLiteral("json")));
    QVERIFY(args.contains(
        QStringLiteral("stream=codec_type,codec_name,disposition:format=duration,format_name")));
    QCOMPARE(args.last(), QStringLiteral("in.mp4"));
}

void TstMediaTranscoder::progressParsing()
{
    const QByteArray block = "frame=123\nfps=30\nout_time_us=4100000\nprogress=continue";
    QCOMPARE(MediaTranscoder::parseProgressUs(block), qint64{4100000});
    QCOMPARE(MediaTranscoder::parseProgressUs(QByteArray("frame=1\nprogress=continue")),
             qint64{-1});
    QCOMPARE(MediaTranscoder::parseProgressUs(QByteArray("out_time_us=abc\nprogress=end")),
             qint64{-1});
    // 最后一块没有换行收尾也认。
    QCOMPARE(MediaTranscoder::parseProgressUs(QByteArray("out_time_us=999")), qint64{999});
}

void TstMediaTranscoder::formatNamesRoundTrip()
{
    // 存名字不存下标（照 tier.h 先例）：名字 ↔ 枚举两个方向都认得，认不出的不猜。
    for (const ContainerFormat container :
         {ContainerFormat::Keep, ContainerFormat::Mp4, ContainerFormat::Mkv}) {
        QCOMPARE(containerFormatForName(containerFormatName(container)), container);
    }
    for (const VideoCodec codec : {VideoCodec::Source, VideoCodec::H264, VideoCodec::H265}) {
        QCOMPARE(videoCodecForName(videoCodecName(codec)), codec);
    }
    QVERIFY(!containerFormatForName(QStringLiteral("webm")).has_value());
    QVERIFY(!videoCodecForName(QStringLiteral("av1")).has_value());
    QCOMPARE(containerSuffix(ContainerFormat::Mp4), QStringLiteral("mp4"));
    QCOMPARE(containerSuffix(ContainerFormat::Mkv), QStringLiteral("mkv"));
    QCOMPARE(codecProbeName(VideoCodec::H265), QStringLiteral("hevc"));
}

void TstMediaTranscoder::convertsAnythingFollowsContainer()
{
    QVERIFY(!convertsAnything(FormatSelection{}));
    FormatSelection codecOnly;
    codecOnly.codec = VideoCodec::H265;
    QVERIFY(!convertsAnything(codecOnly));
    QVERIFY(convertsAnything(FormatSelection{ContainerFormat::Mp4, VideoCodec::Source}));
}

void TstMediaTranscoder::parseProbeSkipsAttachedPicAndMapsContainer()
{
    // 内嵌封面（attached_pic 的 mjpeg 流）排在真视频流前面也不能认它当源编码。
    const MediaTranscoder::ProbeInfo info =
        MediaTranscoder::parseProbe(probeJson("h264", "matroska", true));
    QCOMPARE(info.videoCodec, QStringLiteral("h264"));
    QCOMPARE(info.audioCodec, QStringLiteral("aac"));
    QCOMPARE(info.containerSuffix, QStringLiteral("mkv"));
    QCOMPARE(info.durationSeconds, 10.0);
    // mov 与 mp4 同质；认不出的名字原样返回（与目标后缀比不上自然判不符）。
    QCOMPARE(MediaTranscoder::parseProbe(probeJson("h264", "mov")).containerSuffix,
             QStringLiteral("mp4"));
    QCOMPARE(MediaTranscoder::parseProbe(probeJson("h264", "avi")).containerSuffix,
             QStringLiteral("avi"));
}

void TstMediaTranscoder::serialQueueRunsOneAtATime()
{
    FakeBin bin;
    qputenv("OCTOGRAB_FAKEFFMPEG_MODE", "gate");
    qputenv("OCTOGRAB_FAKEFFMPEG_LOG", bin.logPath().toUtf8());
    qputenv("OCTOGRAB_FAKEFFMPEG_GATE", bin.gatePath().toUtf8());
    setProbeJson(probeJson("h264", "mp4"));
    const QString a = bin.plant(QStringLiteral("a.mp4"));
    const QString b = bin.plant(QStringLiteral("b.mp4"));

    MediaTranscoder transcoder;
    QVERIFY(transcoder.setFfmpegPath(bin.ffmpegPath()));
    QSignalSpy finished(&transcoder, &MediaTranscoder::finished);
    const FormatSelection format{ContainerFormat::Mkv, VideoCodec::H264};
    transcoder.enqueue(job(a, format));
    transcoder.enqueue(job(b, format));

    // 第一条在飞（gate 挡着）时第二条不许起进程。
    QTRY_VERIFY(bin.readLog().contains(a));
    QVERIFY(!bin.readLog().contains(b));
    QFile gate(bin.gatePath());
    QVERIFY(gate.open(QIODevice::WriteOnly));
    gate.close();
    QTRY_COMPARE(finished.size(), 2);
    QVERIFY(finished.at(0).at(2).toBool());
    QVERIFY(finished.at(1).at(2).toBool());
    const QString log = bin.readLog();
    QVERIFY(log.indexOf(a) < log.indexOf(b));
}

void TstMediaTranscoder::timeoutKillsJobAndQueueContinues()
{
    FakeBin bin;
    qputenv("OCTOGRAB_FAKEFFMPEG_MODE", "hang");
    qputenv("OCTOGRAB_FAKEFFMPEG_LOG", bin.logPath().toUtf8());
    setProbeJson(probeJson("h264", "mp4"));
    const QString input = bin.plant(QStringLiteral("slow.mp4"));

    MediaTranscoder transcoder(nullptr, 300);
    QVERIFY(transcoder.setFfmpegPath(bin.ffmpegPath()));
    QSignalSpy finished(&transcoder, &MediaTranscoder::finished);
    transcoder.enqueue(job(input, FormatSelection{ContainerFormat::Mp4, VideoCodec::H265}));
    QTRY_COMPARE(finished.size(), 1);
    QCOMPARE(finished.at(0).at(2).toBool(), false);
    QCOMPARE(finished.at(0).at(1).toString(), input);
    QVERIFY(QFileInfo::exists(input));
    QVERIFY(!QFileInfo::exists(input + QStringLiteral(".conv.mp4")));

    // 超时不挡后面：下一条照常跑完。
    qputenv("OCTOGRAB_FAKEFFMPEG_MODE", "copy");
    const QString next = bin.plant(QStringLiteral("next.mp4"));
    transcoder.enqueue(job(next, FormatSelection{ContainerFormat::Mp4, VideoCodec::H265}));
    QTRY_COMPARE(finished.size(), 2);
    QCOMPARE(finished.at(1).at(2).toBool(), true);
}

void TstMediaTranscoder::failureRemovesHalfProductKeepsOriginal()
{
    FakeBin bin;
    qputenv("OCTOGRAB_FAKEFFMPEG_MODE", "fail");
    qputenv("OCTOGRAB_FAKEFFMPEG_LOG", bin.logPath().toUtf8());
    setProbeJson(probeJson("h264", "mp4"));
    const QString input = bin.plant(QStringLiteral("bad.mp4"));

    MediaTranscoder transcoder;
    QVERIFY(transcoder.setFfmpegPath(bin.ffmpegPath()));
    QSignalSpy finished(&transcoder, &MediaTranscoder::finished);
    transcoder.enqueue(job(input, FormatSelection{ContainerFormat::Mp4, VideoCodec::H265}));
    QTRY_COMPARE(finished.size(), 1);
    QCOMPARE(finished.at(0).at(2).toBool(), false);
    QCOMPARE(finished.at(0).at(1).toString(), input);
    QVERIFY(QFileInfo::exists(input));
    QVERIFY(!QFileInfo::exists(input + QStringLiteral(".conv.mp4")));
}

void TstMediaTranscoder::restartedConversionLeavesUnverifiedOutputAlone()
{
    FakeBin bin;
    qputenv("OCTOGRAB_FAKEFFMPEG_MODE", "copy");
    setProbeJson(probeJson("h264", "mp4"));
    const auto input = bin.plant("source.mp4");
    const auto previous = bin.plant("source.mp4.conv.mp4");
    MediaTranscoder transcoder;
    QVERIFY(transcoder.setFfmpegPath(bin.ffmpegPath()));
    QSignalSpy finished(&transcoder, &MediaTranscoder::finished);
    auto restart = job(input, {ContainerFormat::Mp4, VideoCodec::H265});
    restart.keepInputUntilIngest = true;
    transcoder.enqueue(restart);
    QTRY_COMPARE(finished.size(), 1);
    QVERIFY(finished.first().at(2).toBool());
    const auto output = finished.first().at(1).toString();
    QVERIFY(output != previous);
    QVERIFY(QFileInfo::exists(output));
    QVERIFY(QFileInfo::exists(previous));
    QVERIFY(QFileInfo::exists(input));
}

void TstMediaTranscoder::successReplacesOriginalAndReportsProgress()
{
    FakeBin bin;
    qputenv("OCTOGRAB_FAKEFFMPEG_MODE", "copy");
    qputenv("OCTOGRAB_FAKEFFMPEG_LOG", bin.logPath().toUtf8());
    setProbeJson(probeJson("h264", "mp4"));
    const QString input = bin.plant(QStringLiteral("good.mp4"));

    MediaTranscoder transcoder;
    QVERIFY(transcoder.setFfmpegPath(bin.ffmpegPath()));
    QSignalSpy finished(&transcoder, &MediaTranscoder::finished);
    QSignalSpy progressed(&transcoder, &MediaTranscoder::progressed);
    transcoder.enqueue(job(input, FormatSelection{ContainerFormat::Mp4, VideoCodec::H265}));
    QTRY_COMPARE(finished.size(), 1);
    QCOMPARE(finished.at(0).at(2).toBool(), true);
    const QString output = input + QStringLiteral(".conv.mp4");
    QCOMPARE(finished.at(0).at(1).toString(), output);
    QVERIFY(QFileInfo::exists(output));
    QVERIFY(!QFileInfo::exists(input));
    // 探针时长 10s、假 ffmpeg 报 5s → 50%。
    bool sawHalf = false;
    for (const QList<QVariant> &call : progressed)
        sawHalf |= call.at(2).toInt() == 50;
    QVERIFY(sawHalf);
}

void TstMediaTranscoder::untouchedNeverStartsFfmpeg()
{
    FakeBin bin;
    qputenv("OCTOGRAB_FAKEFFMPEG_MODE", "copy");
    qputenv("OCTOGRAB_FAKEFFMPEG_LOG", bin.logPath().toUtf8());
    // 内嵌封面排前面：源编码仍该认 h264，判不动，ffmpeg 一次都不起。
    setProbeJson(probeJson("h264", "mp4", true));
    const QString input = bin.plant(QStringLiteral("already.mp4"));

    MediaTranscoder transcoder;
    QVERIFY(transcoder.setFfmpegPath(bin.ffmpegPath()));
    QSignalSpy finished(&transcoder, &MediaTranscoder::finished);
    transcoder.enqueue(job(input, FormatSelection{ContainerFormat::Mp4, VideoCodec::H264}));
    QTRY_COMPARE(finished.size(), 1);
    QCOMPARE(finished.at(0).at(2).toBool(), true);
    QCOMPARE(finished.at(0).at(1).toString(), input);
    QVERIFY(QFileInfo::exists(input));
    QVERIFY(!QFileInfo::exists(bin.logPath()));
}

void TstMediaTranscoder::probedContainerBeatsFileSuffix()
{
    FakeBin bin;
    qputenv("OCTOGRAB_FAKEFFMPEG_MODE", "copy");
    qputenv("OCTOGRAB_FAKEFFMPEG_LOG", bin.logPath().toUtf8());
    // 扩展名 mp4 但探针说 matroska：目标 mkv + 编码已符 → 不动（按扩展名会白转封装）。
    setProbeJson(probeJson("h264", "matroska"));
    const QString mislabeled = bin.plant(QStringLiteral("mislabeled.mp4"));

    MediaTranscoder transcoder;
    QVERIFY(transcoder.setFfmpegPath(bin.ffmpegPath()));
    QSignalSpy finished(&transcoder, &MediaTranscoder::finished);
    transcoder.enqueue(job(mislabeled, FormatSelection{ContainerFormat::Mkv, VideoCodec::H264}));
    QTRY_COMPARE(finished.size(), 1);
    QCOMPARE(finished.at(0).at(1).toString(), mislabeled);
    QVERIFY(!QFileInfo::exists(bin.logPath()));

    // 反过来：扩展名 mkv 但探针说 mov → 封装不符，转封装真起进程。
    setProbeJson(probeJson("h264", "mov"));
    const QString other = bin.plant(QStringLiteral("other.mkv"));
    transcoder.enqueue(job(other, FormatSelection{ContainerFormat::Mkv, VideoCodec::H264}));
    QTRY_COMPARE(finished.size(), 2);
    QCOMPARE(finished.at(1).at(2).toBool(), true);
    QVERIFY(bin.readLog().contains(QStringLiteral("-c copy")));
}

void TstMediaTranscoder::remuxReportsProgressToo()
{
    FakeBin bin;
    qputenv("OCTOGRAB_FAKEFFMPEG_MODE", "copy");
    qputenv("OCTOGRAB_FAKEFFMPEG_LOG", bin.logPath().toUtf8());
    setProbeJson(probeJson("h264", "mp4"));
    const QString input = bin.plant(QStringLiteral("remux.mp4"));

    MediaTranscoder transcoder;
    QVERIFY(transcoder.setFfmpegPath(bin.ffmpegPath()));
    QSignalSpy finished(&transcoder, &MediaTranscoder::finished);
    QSignalSpy progressed(&transcoder, &MediaTranscoder::progressed);
    transcoder.enqueue(job(input, FormatSelection{ContainerFormat::Mkv, VideoCodec::H264}));
    QTRY_COMPARE(finished.size(), 1);
    QVERIFY(bin.readLog().contains(QStringLiteral("-progress pipe:1")));
    bool sawHalf = false;
    for (const QList<QVariant> &call : progressed)
        sawHalf |= call.at(2).toInt() == 50;
    QVERIFY(sawHalf);
}

void TstMediaTranscoder::ffmpegLossEmitsFinishedForWholeQueue()
{
    FakeBin bin;
    qputenv("OCTOGRAB_FAKEFFMPEG_MODE", "gate");
    qputenv("OCTOGRAB_FAKEFFMPEG_LOG", bin.logPath().toUtf8());
    qputenv("OCTOGRAB_FAKEFFMPEG_GATE", bin.gatePath().toUtf8());
    setProbeJson(probeJson("h264", "mp4"));
    const QString a = bin.plant(QStringLiteral("a.mp4"));
    const QString b = bin.plant(QStringLiteral("b.mp4"));

    MediaTranscoder transcoder;
    QVERIFY(transcoder.setFfmpegPath(bin.ffmpegPath()));
    QSignalSpy finished(&transcoder, &MediaTranscoder::finished);
    const FormatSelection format{ContainerFormat::Mkv, VideoCodec::H264};
    transcoder.enqueue(job(a, format));
    transcoder.enqueue(job(b, format));
    QTRY_VERIFY(bin.readLog().contains(a));

    // 同步收尾：在飞 + 排队各一条 finished(失败)，原文件都还在。
    QVERIFY(transcoder.setFfmpegPath(QString()));
    QCOMPARE(finished.size(), 2);
    QCOMPARE(finished.at(0).at(2).toBool(), false);
    QCOMPARE(finished.at(1).at(2).toBool(), false);
    QVERIFY(QFileInfo::exists(a));
    QVERIFY(QFileInfo::exists(b));
}

// v0.3 票 05：字幕随转封装一起进容器。MP4 收 mov_text、MKV 收 srt 流复制；
// 每条字幕输入显式 -map（ffmpeg 默认选择只挑一条字幕轨）；语言标签 ISO 639-2。
void TstMediaTranscoder::subtitlesRideRemuxWithPerContainerCodec()
{
    const QStringList srts{QStringLiteral("staging/id.en.srt"),
                           QStringLiteral("staging/id.zh-CN.srt")};
    const QStringList mp4 =
        MediaTranscoder::remuxArguments(QStringLiteral("in.mp4"), QStringLiteral("out.mp4"), srts);
    QCOMPARE(mp4.count(QStringLiteral("-map")), 3);
    QVERIFY(mp4.contains(QStringLiteral("staging/id.en.srt")));
    QVERIFY(mp4.contains(QStringLiteral("staging/id.zh-CN.srt")));
    QCOMPARE(mp4.at(mp4.indexOf(QStringLiteral("-c:s")) + 1), QStringLiteral("mov_text"));
    QCOMPARE(mp4.at(mp4.indexOf(QStringLiteral("-metadata:s:s:0")) + 1),
             QStringLiteral("language=eng"));
    QCOMPARE(mp4.at(mp4.indexOf(QStringLiteral("-metadata:s:s:1")) + 1),
             QStringLiteral("language=zho"));
    QCOMPARE(mp4.last(), QStringLiteral("out.mp4"));

    const QStringList mkv =
        MediaTranscoder::remuxArguments(QStringLiteral("in.mp4"), QStringLiteral("out.mkv"), srts);
    // MKV 流复制（定案 5）：srt 进 mkv 不重编码。
    QCOMPARE(mkv.at(mkv.indexOf(QStringLiteral("-c:s")) + 1), QStringLiteral("copy"));

    // 无字幕时一字不动（零回归）。
    const QStringList bare =
        MediaTranscoder::remuxArguments(QStringLiteral("in.mp4"), QStringLiteral("out.mkv"));
    QVERIFY(!bare.contains(QStringLiteral("-map")));
    QVERIFY(!bare.contains(QStringLiteral("-c:s")));
}

void TstMediaTranscoder::subtitlesRideTranscodeWithoutChangingTheRecipe()
{
    const QStringList args =
        MediaTranscoder::transcodeArguments(QStringLiteral("in.mp4"),
                                            QStringLiteral("out.mp4"),
                                            VideoCodec::H264,
                                            true,
                                            {QStringLiteral("staging/id.en.srt")});
    QCOMPARE(args.at(args.indexOf(QStringLiteral("-c:v")) + 1), QStringLiteral("libx264"));
    QCOMPARE(args.at(args.indexOf(QStringLiteral("-crf")) + 1), QStringLiteral("18"));
    QCOMPARE(args.at(args.indexOf(QStringLiteral("-c:s")) + 1), QStringLiteral("mov_text"));
    QVERIFY(args.contains(QStringLiteral("staging/id.en.srt")));
    QVERIFY(args.contains(QStringLiteral("-map")));
    QCOMPARE(args.last(), QStringLiteral("out.mp4"));

    const QStringList bare = MediaTranscoder::transcodeArguments(
        QStringLiteral("in.mp4"), QStringLiteral("out.mp4"), VideoCodec::H264, true);
    QVERIFY(!bare.contains(QStringLiteral("-map")));
    QVERIFY(!bare.contains(QStringLiteral("-c:s")));
}

void TstMediaTranscoder::untouchedBecomesRemuxWhenSubtitlesRideAlong()
{
    const FormatSelection keep;
    QCOMPARE(MediaTranscoder::modeFor(QStringLiteral("h264"), QStringLiteral("mp4"), keep),
             ConversionMode::Untouched);
    QCOMPARE(MediaTranscoder::modeFor(QStringLiteral("h264"), QStringLiteral("mp4"), keep, true),
             ConversionMode::Remux);
    const FormatSelection mp4{ContainerFormat::Mp4, VideoCodec::Source};
    QCOMPARE(MediaTranscoder::modeFor(QStringLiteral("h264"), QStringLiteral("mp4"), mp4, true),
             ConversionMode::Remux);
    const FormatSelection h264{ContainerFormat::Mp4, VideoCodec::H264};
    QCOMPARE(MediaTranscoder::modeFor(QStringLiteral("vp9"), QStringLiteral("webm"), h264, true),
             ConversionMode::Transcode);
}

void TstMediaTranscoder::subtitleLanguageTagsUseIso639AndUnknownOmits()
{
    QCOMPARE(MediaTranscoder::subtitleLanguageTag(QStringLiteral("en")), QStringLiteral("eng"));
    QCOMPARE(MediaTranscoder::subtitleLanguageTag(QStringLiteral("zh-CN")), QStringLiteral("zho"));
    QCOMPARE(MediaTranscoder::subtitleLanguageTag(QStringLiteral("zh-TW")), QStringLiteral("zho"));
    QCOMPARE(MediaTranscoder::subtitleLanguageTag(QStringLiteral("pt-BR")), QStringLiteral("por"));
    QVERIFY(MediaTranscoder::subtitleLanguageTag(QStringLiteral("xx-YY")).isEmpty());
}

// 源容器自带字幕轨时（-map 0 全收 / 转码显式 0:s?），输出字幕流序是源轨在前、外挂在后：
// 语言标签按源轨数偏移，不贴到源轨上；源轨不静默丢。
void TstMediaTranscoder::subtitleTagsOffsetBySourceSubtitleTracks()
{
    const QStringList srts{QStringLiteral("staging/id.en.srt"),
                           QStringLiteral("staging/id.zh-CN.srt")};
    const QStringList remux =
        MediaTranscoder::remuxArguments(QStringLiteral("in.mp4"), QStringLiteral("out.mp4"), srts, 2);
    QCOMPARE(remux.at(remux.indexOf(QStringLiteral("-metadata:s:s:2")) + 1),
             QStringLiteral("language=eng"));
    QCOMPARE(remux.at(remux.indexOf(QStringLiteral("-metadata:s:s:3")) + 1),
             QStringLiteral("language=zho"));
    QVERIFY(!remux.contains(QStringLiteral("-metadata:s:s:0")));

    const QStringList trans = MediaTranscoder::transcodeArguments(
        QStringLiteral("in.mp4"), QStringLiteral("out.mp4"), VideoCodec::H264, true, srts, 1);
    QVERIFY(trans.contains(QStringLiteral("0:s?")), "源字幕轨显式保留");
    QCOMPARE(trans.at(trans.indexOf(QStringLiteral("-metadata:s:s:1")) + 1),
             QStringLiteral("language=eng"));
}

void TstMediaTranscoder::probeCountsSourceSubtitleStreams()
{
    const QByteArray json =
        "{\"streams\":[{\"codec_type\":\"video\",\"codec_name\":\"h264\"},"
        "{\"codec_type\":\"subtitle\",\"codec_name\":\"subrip\"},"
        "{\"codec_type\":\"subtitle\",\"codec_name\":\"subrip\"}],"
        "\"format\":{\"duration\":\"10.0\",\"format_name\":\"mp4\"}}";
    QCOMPARE(MediaTranscoder::parseProbe(json).subtitleStreamCount, 2);
}

// 「保持原样」但带字幕：输出容器跟源走（containerSuffix(Keep) 是空串，不能拼出空扩展名）。
void TstMediaTranscoder::embedOnlyJobRemuxesIntoTheSourceContainer()
{
    FakeBin bin;
    qputenv("OCTOGRAB_FAKEFFMPEG_MODE", "copy");
    qputenv("OCTOGRAB_FAKEFFMPEG_LOG", bin.logPath().toUtf8());
    setProbeJson(probeJson("h264", "mp4"));
    const QString input = bin.plant(QStringLiteral("keep.mp4"));
    const QString srt = bin.plant(QStringLiteral("keep.en.srt"));

    MediaTranscoder transcoder;
    QVERIFY(transcoder.setFfmpegPath(bin.ffmpegPath()));
    QSignalSpy finished(&transcoder, &MediaTranscoder::finished);
    ConversionJob embedJob = job(input, FormatSelection{});
    embedJob.subtitlePaths = {srt};
    transcoder.enqueue(embedJob);
    QTRY_COMPARE(finished.size(), 1);
    QCOMPARE(finished.at(0).at(2).toBool(), true);
    QCOMPARE(finished.at(0).at(1).toString(), input + QStringLiteral(".conv.mp4"));
    QVERIFY(bin.readLog().contains(QStringLiteral("-c:s mov_text")));
}

// ---- v0.3 票 06：音频输出格式 ----

void TstMediaTranscoder::audioFormatNamesRoundTrip()
{
    for (const AudioFormat format :
         {AudioFormat::Keep, AudioFormat::Mp3, AudioFormat::M4a, AudioFormat::Ogg}) {
        QCOMPARE(audioFormatForName(audioFormatName(format)), format);
    }
    QVERIFY(!audioFormatForName(QStringLiteral("wav")).has_value());
    QCOMPARE(audioFormatSuffix(AudioFormat::Mp3), QStringLiteral("mp3"));
    QCOMPARE(audioFormatSuffix(AudioFormat::M4a), QStringLiteral("m4a"));
    QCOMPARE(audioFormatSuffix(AudioFormat::Ogg), QStringLiteral("ogg"));
    QCOMPARE(audioFormatSuffix(AudioFormat::Keep), QString());
    QCOMPARE(audioCodecProbeName(AudioFormat::Mp3), QStringLiteral("mp3"));
    QCOMPARE(audioCodecProbeName(AudioFormat::M4a), QStringLiteral("aac"));
    QCOMPARE(audioCodecProbeName(AudioFormat::Ogg), QStringLiteral("vorbis"));
}

void TstMediaTranscoder::audioModeMatrix()
{
    // 保持原样：什么都不动。
    QCOMPARE(MediaTranscoder::audioModeFor(QStringLiteral("opus"), QStringLiteral("webm"),
                                           AudioFormat::Keep),
             ConversionMode::Untouched);
    // 源编码=目标编码且容器装得下 → 不动（避免有损→有损二次损失）。
    QCOMPARE(MediaTranscoder::audioModeFor(QStringLiteral("aac"), QStringLiteral("m4a"),
                                           AudioFormat::M4a),
             ConversionMode::Untouched);
    QCOMPARE(MediaTranscoder::audioModeFor(QStringLiteral("mp3"), QStringLiteral("mp3"),
                                           AudioFormat::Mp3),
             ConversionMode::Untouched);
    QCOMPARE(MediaTranscoder::audioModeFor(QStringLiteral("vorbis"), QStringLiteral("ogg"),
                                           AudioFormat::Ogg),
             ConversionMode::Untouched);
    // 编码已符、封装不符 → 仅换壳（流复制）。
    QCOMPARE(MediaTranscoder::audioModeFor(QStringLiteral("aac"), QStringLiteral("mp4"),
                                           AudioFormat::M4a),
             ConversionMode::Remux);
    QCOMPARE(MediaTranscoder::audioModeFor(QStringLiteral("mp3"), QStringLiteral("mkv"),
                                           AudioFormat::Mp3),
             ConversionMode::Remux);
    // 编码不同 → 真转码。Opus→Vorbis 是二次有损（定案 5 如实接受）。
    QCOMPARE(MediaTranscoder::audioModeFor(QStringLiteral("opus"), QStringLiteral("webm"),
                                           AudioFormat::Ogg),
             ConversionMode::Transcode);
    QCOMPARE(MediaTranscoder::audioModeFor(QStringLiteral("opus"), QStringLiteral("webm"),
                                           AudioFormat::M4a),
             ConversionMode::Transcode);
    QCOMPARE(MediaTranscoder::audioModeFor(QStringLiteral("vorbis"), QStringLiteral("ogg"),
                                           AudioFormat::Mp3),
             ConversionMode::Transcode);
    QCOMPARE(MediaTranscoder::audioModeFor(QStringLiteral("aac"), QStringLiteral("m4a"),
                                           AudioFormat::Mp3),
             ConversionMode::Transcode);
    // OGG 装 Vorbis：opus 源不算编码已符。
    QCOMPARE(MediaTranscoder::audioModeFor(QStringLiteral("opus"), QStringLiteral("ogg"),
                                           AudioFormat::Ogg),
             ConversionMode::Transcode);
    // 探针失败（源编码空串）→ 保守转码；封装未知但编码已符 → 换壳。
    QCOMPARE(MediaTranscoder::audioModeFor(QString(), QStringLiteral("m4a"), AudioFormat::M4a),
             ConversionMode::Transcode);
    QCOMPARE(MediaTranscoder::audioModeFor(QStringLiteral("aac"), QString(), AudioFormat::M4a),
             ConversionMode::Remux);
}

void TstMediaTranscoder::audioRemuxCommandDropsVideoAndCopiesAudio()
{
    const QStringList args =
        MediaTranscoder::audioRemuxArguments(QStringLiteral("in.mp4"), QStringLiteral("out.m4a"));
    QCOMPARE(args.first(), QStringLiteral("-nostdin"));
    QVERIFY(args.contains(QStringLiteral("-vn")));
    QCOMPARE(args.at(args.indexOf(QStringLiteral("-c:a")) + 1), QStringLiteral("copy"));
    QCOMPARE(args.at(args.indexOf(QStringLiteral("-progress")) + 1), QStringLiteral("pipe:1"));
    QCOMPARE(args.last(), QStringLiteral("out.m4a"));
    QVERIFY(args.indexOf(QStringLiteral("in.mp4")) >= 0);
}

void TstMediaTranscoder::audioTranscodeRecipesPerFormat()
{
    // MP3 = LAME VBR V0；M4A = AAC 192k；OGG = Vorbis q6（定案 6，单档固定值）。
    const QStringList mp3 = MediaTranscoder::audioTranscodeArguments(
        QStringLiteral("in.webm"), QStringLiteral("out.mp3"), AudioFormat::Mp3);
    QVERIFY(mp3.contains(QStringLiteral("-vn")));
    QCOMPARE(mp3.at(mp3.indexOf(QStringLiteral("-c:a")) + 1), QStringLiteral("libmp3lame"));
    QCOMPARE(mp3.at(mp3.indexOf(QStringLiteral("-q:a")) + 1), QStringLiteral("0"));
    QVERIFY(!mp3.contains(QStringLiteral("-b:a")));
    QCOMPARE(mp3.at(mp3.indexOf(QStringLiteral("-progress")) + 1), QStringLiteral("pipe:1"));
    QCOMPARE(mp3.last(), QStringLiteral("out.mp3"));

    const QStringList m4a = MediaTranscoder::audioTranscodeArguments(
        QStringLiteral("in.webm"), QStringLiteral("out.m4a"), AudioFormat::M4a);
    QCOMPARE(m4a.at(m4a.indexOf(QStringLiteral("-c:a")) + 1), QStringLiteral("aac"));
    QCOMPARE(m4a.at(m4a.indexOf(QStringLiteral("-b:a")) + 1), QStringLiteral("192k"));
    QVERIFY(m4a.contains(QStringLiteral("-vn")));

    const QStringList ogg = MediaTranscoder::audioTranscodeArguments(
        QStringLiteral("in.webm"), QStringLiteral("out.ogg"), AudioFormat::Ogg);
    QCOMPARE(ogg.at(ogg.indexOf(QStringLiteral("-c:a")) + 1), QStringLiteral("libvorbis"));
    QCOMPARE(ogg.at(ogg.indexOf(QStringLiteral("-q:a")) + 1), QStringLiteral("6"));
    QVERIFY(ogg.contains(QStringLiteral("-vn")));
}

void TstMediaTranscoder::parseProbeMapsCommaContainerNames()
{
    // ffprobe 对 mp4/m4a 家族报逗号列表；matroska 与 webm 也常并列。要认得出来。
    QCOMPARE(MediaTranscoder::parseProbe(audioProbeJson("aac", "mov,mp4,m4a,3gp,3g2,mj2"))
                 .containerSuffix,
             QStringLiteral("mp4"));
    QCOMPARE(MediaTranscoder::parseProbe(audioProbeJson("opus", "matroska,webm")).containerSuffix,
             QStringLiteral("mkv"));
    QCOMPARE(MediaTranscoder::parseProbe(audioProbeJson("opus", "webm")).containerSuffix,
             QStringLiteral("webm"));
    QCOMPARE(MediaTranscoder::parseProbe(audioProbeJson("mp3", "mp3")).containerSuffix,
             QStringLiteral("mp3"));
    QCOMPARE(MediaTranscoder::parseProbe(audioProbeJson("vorbis", "ogg")).containerSuffix,
             QStringLiteral("ogg"));
    // 纯音频：没有视频流，videoCodec 空。
    const MediaTranscoder::ProbeInfo info =
        MediaTranscoder::parseProbe(audioProbeJson("aac", "mov,mp4,m4a,3gp,3g2,mj2"));
    QCOMPARE(info.audioCodec, QStringLiteral("aac"));
    QVERIFY(info.videoCodec.isEmpty());
}

void TstMediaTranscoder::audioJobTranscodesThroughTheRealQueue()
{
    FakeBin bin;
    qputenv("OCTOGRAB_FAKEFFMPEG_MODE", "copy");
    qputenv("OCTOGRAB_FAKEFFMPEG_LOG", bin.logPath().toUtf8());
    setProbeJson(audioProbeJson("opus", "matroska,webm"));
    const QString input = bin.plant(QStringLiteral("song.webm"));

    MediaTranscoder transcoder;
    QVERIFY(transcoder.setFfmpegPath(bin.ffmpegPath()));
    QSignalSpy finished(&transcoder, &MediaTranscoder::finished);
    QSignalSpy progressed(&transcoder, &MediaTranscoder::progressed);
    transcoder.enqueue(audioJob(input, AudioFormat::Mp3));
    QTRY_COMPARE(finished.size(), 1);
    QCOMPARE(finished.at(0).at(2).toBool(), true);
    const QString output = input + QStringLiteral(".conv.mp3");
    QCOMPARE(finished.at(0).at(1).toString(), output);
    QVERIFY(QFileInfo::exists(output));
    QVERIFY(!QFileInfo::exists(input));
    const QString log = bin.readLog();
    QVERIFY(log.contains(QStringLiteral("-vn")));
    QVERIFY(log.contains(QStringLiteral("-c:a libmp3lame")));
    QVERIFY(log.contains(QStringLiteral("-q:a 0")));
    bool sawHalf = false;
    for (const QList<QVariant> &call : progressed)
        sawHalf |= call.at(2).toInt() == 50;
    QVERIFY(sawHalf);
}

void TstMediaTranscoder::audioJobUntouchedNeverStartsFfmpeg()
{
    FakeBin bin;
    qputenv("OCTOGRAB_FAKEFFMPEG_MODE", "copy");
    qputenv("OCTOGRAB_FAKEFFMPEG_LOG", bin.logPath().toUtf8());
    // m4a 文件探针报 mp4 家族逗号列表：按扩展名认出 m4a，源 aac=目标 aac → 不动。
    setProbeJson(audioProbeJson("aac", "mov,mp4,m4a,3gp,3g2,mj2"));
    const QString input = bin.plant(QStringLiteral("song.m4a"));

    MediaTranscoder transcoder;
    QVERIFY(transcoder.setFfmpegPath(bin.ffmpegPath()));
    QSignalSpy finished(&transcoder, &MediaTranscoder::finished);
    transcoder.enqueue(audioJob(input, AudioFormat::M4a));
    QTRY_COMPARE(finished.size(), 1);
    QCOMPARE(finished.at(0).at(2).toBool(), true);
    QCOMPARE(finished.at(0).at(1).toString(), input);
    QVERIFY(QFileInfo::exists(input));
    QVERIFY(!QFileInfo::exists(bin.logPath()));
}

QTEST_GUILESS_MAIN(TstMediaTranscoder)
#include "tst_mediatranscoder.moc"
