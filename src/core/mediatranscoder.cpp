#include <core/mediatranscoder.h>

#include <QFile>
#include <QDir>
#include <QUuid>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTimer>

#include <core/medialibrary.h>

namespace octograb {

namespace {

QString ffprobePathFor(const QString &ffmpegPath)
{
    // Gyan essentials 构建的 zip 里 ffmpeg 与 ffprobe 同目录；托管副本只认这一份，
    // 不用 PATH 上用户自备的副本（与抽帧器同一个理由）。
    return QFileInfo(ffmpegPath).absolutePath() + QStringLiteral("/ffprobe.exe");
}

} // namespace

MediaTranscoder::MediaTranscoder(QObject *parent, int timeoutMs)
    : QObject(parent),
      m_process(new QProcess(this)),
      m_timeout(new QTimer(this))
{
    m_timeout->setSingleShot(true);
    m_timeout->setInterval(timeoutMs);
    connect(m_timeout, &QTimer::timeout, this, [this] {
        m_timedOut = true;
        m_process->kill();
    });

    connect(m_process,
            &QProcess::finished,
            this,
            [this](int exitCode, QProcess::ExitStatus exitStatus) {
                if (!m_jobActive)
                    return;
                if (m_timedOut) {
                    finishJob(false);
                    return;
                }
                const bool ok = exitStatus == QProcess::NormalExit && exitCode == 0;
                if (m_probing) {
                    m_probing = false;
                    const QString fileSuffix = QFileInfo(m_current.inputPath).suffix().toLower();
                    if (ok) {
                        const ProbeInfo info = parseProbe(m_probeOutput);
                        m_durationSeconds = info.durationSeconds;
                        m_sourceSubtitleCount = info.subtitleStreamCount;
                        startAfterProbe(info.videoCodec,
                                        info.audioCodec,
                                        info.containerSuffix.isEmpty() ? fileSuffix
                                                                       : info.containerSuffix,
                                        true);
                    } else {
                        // 探针失败（ffprobe 缺失、文件读不了）按转码处理：转码对任何源都成立，
                        // 转封装却可能把不兼容的流塞进目标容器。源编码空串在 modeFor 里不匹配
                        // 任何目标编码，自然落到转码（跟随源除外——那本来就只转封装）。
                        startAfterProbe(QString(), QString(), fileSuffix, false);
                    }
                } else {
                    const QFileInfo output(m_outputPath);
                    finishJob(ok && output.exists() && output.size() > 0);
                }
            });
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart || !m_jobActive)
            return;
        if (m_probing) {
            // ffprobe 起不来：保守路，直接转码（探针输出为空 → modeFor 落转码）。
            m_probing = false;
            startAfterProbe(QString(),
                            QString(),
                            QFileInfo(m_current.inputPath).suffix().toLower(),
                            false);
        } else {
            finishJob(false);
        }
    });
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
        if (m_probing) {
            m_probeOutput += m_process->readAllStandardOutput();
            return;
        }
        m_progressBuffer += m_process->readAllStandardOutput();
        // -progress 的输出以 "progress=continue/end" 行收块；一块里带 out_time_us。
        while (true) {
            const int marker = m_progressBuffer.indexOf("progress=");
            if (marker < 0)
                break;
            const int eol = m_progressBuffer.indexOf('\n', marker);
            if (eol < 0)
                break;
            const QByteArray block = m_progressBuffer.left(eol);
            m_progressBuffer.remove(0, eol + 1);
            const qint64 us = parseProgressUs(block);
            if (us >= 0 && m_durationSeconds > 0.0) {
                const int percent =
                    qBound(0, static_cast<int>(us / (m_durationSeconds * 1000000.0) * 100), 99);
                emit progressed(m_current.platform, m_current.contentId, percent);
            }
        }
    });
}

MediaTranscoder::~MediaTranscoder()
{
    shutdown();
}

void MediaTranscoder::shutdown()
{
    // 先丢队列再杀（照抽帧器析构的教训）：waitForFinished 会送达 finished，
    // 收尾里的 pump 若看见队列还有货就会在析构途中再起一个 ffmpeg。
    m_queue.clear();
    m_jobActive = false;
    m_timeout->stop();
    if (m_process->state() != QProcess::NotRunning) {
        m_process->kill();
        m_process->waitForFinished(3000);
    }
}

ConversionMode MediaTranscoder::modeFor(const QString &sourceCodec,
                                        const QString &inputSuffix,
                                        const FormatSelection &format,
                                        bool withSubtitles)
{
    const auto base = [&] {
        if (format.container == ContainerFormat::Keep)
            return ConversionMode::Untouched;
        const bool containerMatches = inputSuffix == containerSuffix(format.container);
        const bool codecMatches = format.codec == VideoCodec::Source
                                  || sourceCodec == codecProbeName(format.codec);
        if (containerMatches && codecMatches)
            return ConversionMode::Untouched;
        if (codecMatches)
            return ConversionMode::Remux;
        return ConversionMode::Transcode;
    }();
    // 本来判不动、但有字幕要嵌（票 05）：mux 必须起 ffmpeg，升为转封装。
    if (base == ConversionMode::Untouched && withSubtitles)
        return ConversionMode::Remux;
    return base;
}

ConversionMode MediaTranscoder::audioModeFor(const QString &sourceCodec,
                                             const QString &inputSuffix,
                                             AudioFormat format)
{
    if (format == AudioFormat::Keep)
        return ConversionMode::Untouched;
    const bool containerMatches = inputSuffix == audioFormatSuffix(format);
    // 源编码空串（探针失败）不匹配任何目标编码，自然落转码（保守路）。
    const bool codecMatches = sourceCodec == audioCodecProbeName(format);
    if (containerMatches && codecMatches)
        return ConversionMode::Untouched;
    if (codecMatches)
        return ConversionMode::Remux;
    return ConversionMode::Transcode;
}

QString MediaTranscoder::subtitleLanguageTag(const QString &code)
{
    // ISO 639-2/T。常见语言一张表；认不出不猜（返回空串，调用方省略 language 元数据）。
    static const QHash<QString, QString> kTags = {
        {QStringLiteral("en"), QStringLiteral("eng")},
        {QStringLiteral("zh"), QStringLiteral("zho")},
        {QStringLiteral("ja"), QStringLiteral("jpn")},
        {QStringLiteral("ko"), QStringLiteral("kor")},
        {QStringLiteral("fr"), QStringLiteral("fra")},
        {QStringLiteral("de"), QStringLiteral("deu")},
        {QStringLiteral("es"), QStringLiteral("spa")},
        {QStringLiteral("ru"), QStringLiteral("rus")},
        {QStringLiteral("pt"), QStringLiteral("por")},
        {QStringLiteral("it"), QStringLiteral("ita")},
        {QStringLiteral("ar"), QStringLiteral("ara")},
        {QStringLiteral("hi"), QStringLiteral("hin")},
        {QStringLiteral("th"), QStringLiteral("tha")},
        {QStringLiteral("vi"), QStringLiteral("vie")},
        {QStringLiteral("id"), QStringLiteral("ind")},
        {QStringLiteral("tr"), QStringLiteral("tur")},
        {QStringLiteral("nl"), QStringLiteral("nld")},
        {QStringLiteral("pl"), QStringLiteral("pol")},
        {QStringLiteral("uk"), QStringLiteral("ukr")},
        {QStringLiteral("sv"), QStringLiteral("swe")},
        {QStringLiteral("da"), QStringLiteral("dan")},
        {QStringLiteral("fi"), QStringLiteral("fin")},
        {QStringLiteral("no"), QStringLiteral("nor")},
        {QStringLiteral("cs"), QStringLiteral("ces")},
        {QStringLiteral("el"), QStringLiteral("ell")},
        {QStringLiteral("he"), QStringLiteral("heb")},
        {QStringLiteral("iw"), QStringLiteral("heb")},
        {QStringLiteral("hu"), QStringLiteral("hun")},
        {QStringLiteral("ro"), QStringLiteral("ron")},
        {QStringLiteral("bg"), QStringLiteral("bul")},
        {QStringLiteral("hr"), QStringLiteral("hrv")},
        {QStringLiteral("sr"), QStringLiteral("srp")},
        {QStringLiteral("sk"), QStringLiteral("slk")},
        {QStringLiteral("sl"), QStringLiteral("slv")},
        {QStringLiteral("lt"), QStringLiteral("lit")},
        {QStringLiteral("lv"), QStringLiteral("lav")},
        {QStringLiteral("et"), QStringLiteral("est")},
        {QStringLiteral("fa"), QStringLiteral("fas")},
        {QStringLiteral("ur"), QStringLiteral("urd")},
        {QStringLiteral("bn"), QStringLiteral("ben")},
        {QStringLiteral("ca"), QStringLiteral("cat")},
        {QStringLiteral("gl"), QStringLiteral("glg")},
        {QStringLiteral("af"), QStringLiteral("afr")},
        {QStringLiteral("sq"), QStringLiteral("sqi")},
        {QStringLiteral("mk"), QStringLiteral("mkd")},
        {QStringLiteral("fil"), QStringLiteral("fil")},
        {QStringLiteral("ms"), QStringLiteral("msa")},
        {QStringLiteral("az"), QStringLiteral("aze")},
        {QStringLiteral("be"), QStringLiteral("bel")},
        {QStringLiteral("hy"), QStringLiteral("hye")},
        {QStringLiteral("ka"), QStringLiteral("kat")},
        {QStringLiteral("mn"), QStringLiteral("mon")},
        {QStringLiteral("eu"), QStringLiteral("eus")},
        {QStringLiteral("kk"), QStringLiteral("kaz")},
        {QStringLiteral("uz"), QStringLiteral("uzb")},
        {QStringLiteral("ne"), QStringLiteral("nep")},
        {QStringLiteral("si"), QStringLiteral("sin")},
        {QStringLiteral("ta"), QStringLiteral("tam")},
        {QStringLiteral("te"), QStringLiteral("tel")},
        {QStringLiteral("ml"), QStringLiteral("mal")},
        {QStringLiteral("kn"), QStringLiteral("kan")},
        {QStringLiteral("mr"), QStringLiteral("mar")},
        {QStringLiteral("gu"), QStringLiteral("guj")},
        {QStringLiteral("my"), QStringLiteral("mya")},
        {QStringLiteral("km"), QStringLiteral("khm")},
        {QStringLiteral("lo"), QStringLiteral("lao")},
        {QStringLiteral("sw"), QStringLiteral("swa")},
        {QStringLiteral("zu"), QStringLiteral("zul")},
        {QStringLiteral("is"), QStringLiteral("isl")},
        {QStringLiteral("ga"), QStringLiteral("gle")},
        {QStringLiteral("cy"), QStringLiteral("cym")},
        {QStringLiteral("mt"), QStringLiteral("mlt")},
        {QStringLiteral("eo"), QStringLiteral("epo")},
        {QStringLiteral("la"), QStringLiteral("lat")},
        {QStringLiteral("yi"), QStringLiteral("yid")},
        {QStringLiteral("jv"), QStringLiteral("jav")},
        {QStringLiteral("su"), QStringLiteral("sun")},
        {QStringLiteral("ku"), QStringLiteral("kur")},
        {QStringLiteral("ky"), QStringLiteral("kir")},
        {QStringLiteral("tg"), QStringLiteral("tgk")},
        {QStringLiteral("tk"), QStringLiteral("tuk")},
        {QStringLiteral("ps"), QStringLiteral("pus")},
        {QStringLiteral("sd"), QStringLiteral("snd")},
        {QStringLiteral("ug"), QStringLiteral("uig")},
        {QStringLiteral("tt"), QStringLiteral("tat")},
        {QStringLiteral("ba"), QStringLiteral("bak")},
    };
    if (const auto it = kTags.constFind(code); it != kTags.constEnd())
        return *it;
    // 地区变体归到基础语言（zh-CN/zh-TW→zho、pt-BR→por、fr-CA→fra）。
    const QString base = code.section(QLatin1Char('-'), 0, 0);
    return kTags.value(base);
}

namespace {

// MP4 的字幕轨是 mov_text（srt 塞不进 mp4）；MKV 流复制（定案 5：srt 进 mkv 不重编码）。
// 调用方（服务层）已按 containerAcceptsSrt gate 过，这里只挑编码。
QString subtitleCodecFor(const QString &outputPath)
{
    const auto container = containerFormatForName(QFileInfo(outputPath).suffix().toLower());
    return container == ContainerFormat::Mp4 ? QStringLiteral("mov_text") : QStringLiteral("copy");
}

// 字幕输入 + 各自的 -map + 编码 + 语言标签。源流的 -map 由调用方先给（remux 全收、
// 转码只收第一条视频与音频及源字幕），这里只接字幕输入（输入序号从 1 起）。
// sourceSubtitleCount：输出字幕流里源轨占的前缀——语言标签从它之后写起。
void appendSubtitleMux(QStringList &args,
                       const QStringList &subtitlePaths,
                       const QString &outputPath,
                       int sourceSubtitleCount)
{
    for (int i = 0; i < subtitlePaths.size(); ++i) {
        args << QStringLiteral("-map") << QStringLiteral("%1:s:0").arg(i + 1);
    }
    args << QStringLiteral("-c:s") << subtitleCodecFor(outputPath);
    for (int i = 0; i < subtitlePaths.size(); ++i) {
        // 语言取文件名末段（<主名>.<lang>.srt），与入库同一条约定函数。
        const QString language =
            subtitleLanguageFromFileName(QFileInfo(subtitlePaths[i]).fileName());
        const QString tag = MediaTranscoder::subtitleLanguageTag(language);
        if (!tag.isEmpty()) {
            args << QStringLiteral("-metadata:s:s:%1").arg(sourceSubtitleCount + i)
                 << QStringLiteral("language=%1").arg(tag);
        }
    }
}

} // namespace

QStringList MediaTranscoder::remuxArguments(const QString &inputPath,
                                            const QString &outputPath,
                                            const QStringList &subtitlePaths,
                                            int sourceSubtitleCount)
{
    QStringList args{QStringLiteral("-nostdin"),
                     QStringLiteral("-loglevel"),
                     QStringLiteral("error"),
                     QStringLiteral("-y"),
                     QStringLiteral("-progress"),
                     QStringLiteral("pipe:1"),
                     QStringLiteral("-i"),
                     inputPath};
    if (subtitlePaths.isEmpty()) {
        args << QStringLiteral("-c") << QStringLiteral("copy") << outputPath;
        return args;
    }
    for (const QString &srt : subtitlePaths)
        args << QStringLiteral("-i") << srt;
    args << QStringLiteral("-map") << QStringLiteral("0");
    args << QStringLiteral("-c") << QStringLiteral("copy");
    appendSubtitleMux(args, subtitlePaths, outputPath, sourceSubtitleCount);
    args << outputPath;
    return args;
}

QStringList MediaTranscoder::transcodeArguments(const QString &inputPath,
                                                const QString &outputPath,
                                                VideoCodec codec,
                                                bool copyAudio,
                                                const QStringList &subtitlePaths,
                                                int sourceSubtitleCount)
{
    QStringList args{QStringLiteral("-nostdin"),
                     QStringLiteral("-loglevel"),
                     QStringLiteral("error"),
                     QStringLiteral("-y"),
                     QStringLiteral("-progress"),
                     QStringLiteral("pipe:1"),
                     QStringLiteral("-i"),
                     inputPath};
    // 全部输入必须在输出选项之前：-i 混在 -c:v 后面会被当成那个输入的解码选项。
    for (const QString &srt : subtitlePaths)
        args << QStringLiteral("-i") << srt;
    if (!subtitlePaths.isEmpty()) {
        // 显式 map 后默认选择整个失效：源收第一条视频、全部音频与源字幕轨（? = 没有
        // 也不报错，源字幕不静默丢），字幕逐条收。无字幕时保持无 -map 的既有形状。
        args << QStringLiteral("-map") << QStringLiteral("0:v:0") << QStringLiteral("-map")
             << QStringLiteral("0:a?") << QStringLiteral("-map") << QStringLiteral("0:s?");
    }
    args << QStringLiteral("-c:v")
         << (codec == VideoCodec::H265 ? QStringLiteral("libx265") : QStringLiteral("libx264"))
         << QStringLiteral("-crf")
         << (codec == VideoCodec::H265 ? QStringLiteral("23") : QStringLiteral("18"))
         << QStringLiteral("-preset") << QStringLiteral("medium") << QStringLiteral("-pix_fmt")
         << QStringLiteral("yuv420p");
    if (copyAudio) {
        args << QStringLiteral("-c:a") << QStringLiteral("copy");
    } else {
        args << QStringLiteral("-c:a") << QStringLiteral("aac") << QStringLiteral("-b:a")
             << QStringLiteral("192k");
    }
    if (!subtitlePaths.isEmpty())
        appendSubtitleMux(args, subtitlePaths, outputPath, sourceSubtitleCount);
    args << outputPath;
    return args;
}

QStringList MediaTranscoder::audioRemuxArguments(const QString &inputPath,
                                                 const QString &outputPath)
{
    return {QStringLiteral("-nostdin"),
            QStringLiteral("-loglevel"),
            QStringLiteral("error"),
            QStringLiteral("-y"),
            QStringLiteral("-progress"),
            QStringLiteral("pipe:1"),
            QStringLiteral("-i"),
            inputPath,
            QStringLiteral("-vn"),
            QStringLiteral("-c:a"),
            QStringLiteral("copy"),
            outputPath};
}

QStringList MediaTranscoder::audioTranscodeArguments(const QString &inputPath,
                                                     const QString &outputPath,
                                                     AudioFormat format)
{
    QStringList args{QStringLiteral("-nostdin"),
                     QStringLiteral("-loglevel"),
                     QStringLiteral("error"),
                     QStringLiteral("-y"),
                     QStringLiteral("-progress"),
                     QStringLiteral("pipe:1"),
                     QStringLiteral("-i"),
                     inputPath,
                     QStringLiteral("-vn"),
                     QStringLiteral("-c:a")};
    switch (format) {
    case AudioFormat::Mp3:
        args << QStringLiteral("libmp3lame") << QStringLiteral("-q:a") << QStringLiteral("0");
        break;
    case AudioFormat::M4a:
        args << QStringLiteral("aac") << QStringLiteral("-b:a") << QStringLiteral("192k");
        break;
    case AudioFormat::Ogg:
        args << QStringLiteral("libvorbis") << QStringLiteral("-q:a") << QStringLiteral("6");
        break;
    case AudioFormat::Keep:
        break;
    }
    args << outputPath;
    return args;
}

bool MediaTranscoder::audioCopyable(ContainerFormat container, const QString &audioCodec)
{
    if (audioCodec.isEmpty() || container == ContainerFormat::Mkv)
        return true;
    // MP4 只收常见几种；其余（vorbis、wmav2 等）转 AAC。opus/flac 进 MP4 是 ffmpeg
    // 近年支持的组合，列进来免得白转一道音频。
    static const QStringList kMp4Audio = {QStringLiteral("aac"),
                                          QStringLiteral("mp3"),
                                          QStringLiteral("ac3"),
                                          QStringLiteral("eac3"),
                                          QStringLiteral("opus"),
                                          QStringLiteral("flac"),
                                          QStringLiteral("alac")};
    return kMp4Audio.contains(audioCodec);
}

QStringList MediaTranscoder::probeArguments(const QString &inputPath)
{
    return {QStringLiteral("-v"),
            QStringLiteral("error"),
            QStringLiteral("-show_entries"),
            QStringLiteral("stream=codec_type,codec_name,disposition:format=duration,format_name"),
            QStringLiteral("-of"),
            QStringLiteral("json"),
            inputPath};
}

MediaTranscoder::ProbeInfo MediaTranscoder::parseProbe(const QByteArray &json)
{
    ProbeInfo info;
    const QJsonObject root = QJsonDocument::fromJson(json).object();
    for (const QJsonValue &value : root.value(QLatin1String("streams")).toArray()) {
        const QJsonObject stream = value.toObject();
        const QString type = stream.value(QLatin1String("codec_type")).toString();
        if (type == QLatin1String("video")) {
            // 内嵌封面也是一条 video 流（mjpeg/png），认了它源编码就判错。
            if (stream.value(QLatin1String("disposition")).toObject()
                    .value(QLatin1String("attached_pic")).toInt() == 1)
                continue;
            if (info.videoCodec.isEmpty())
                info.videoCodec = stream.value(QLatin1String("codec_name")).toString();
        } else if (type == QLatin1String("audio") && info.audioCodec.isEmpty()) {
            info.audioCodec = stream.value(QLatin1String("codec_name")).toString();
        } else if (type == QLatin1String("subtitle")) {
            // 源字幕轨计数（票 05）：嵌入时语言标签按输出流序偏移。
            ++info.subtitleStreamCount;
        }
    }
    const QJsonObject format = root.value(QLatin1String("format")).toObject();
    info.durationSeconds = format.value(QLatin1String("duration")).toString().toDouble();
    const QString formatName = format.value(QLatin1String("format_name")).toString().toLower();
    // ffprobe 的封装名与扩展名不是一套词，且常报逗号列表（mp4/m4a 家族报
    // "mov,mp4,m4a,3gp,3g2,mj2"，webm 报 "matroska,webm"）。按成员认：matroska 就是 mkv，
    // mov 与 mp4 同质。认不出的名字原样返回（与目标后缀比不上自然判不符）。
    const QStringList names = formatName.split(QLatin1Char(','), Qt::SkipEmptyParts);
    // matroska 优先于 webm：ffprobe 对 .mkv 与 .webm 都报 "matroska,webm"，按 ADR-0014
    // matroska→mkv 认（纯 webm 名才落 webm）。音频路不受影响（编码不同照样转码）。
    if (names.contains(QLatin1String("matroska")))
        info.containerSuffix = QStringLiteral("mkv");
    else if (names.contains(QLatin1String("webm")))
        info.containerSuffix = QStringLiteral("webm");
    else if (names.contains(QLatin1String("mp4")) || names.contains(QLatin1String("mov"))
             || names.contains(QLatin1String("m4v")) || names.contains(QLatin1String("m4a")))
        info.containerSuffix = QStringLiteral("mp4");
    else if (names.contains(QLatin1String("mp3")))
        info.containerSuffix = QStringLiteral("mp3");
    else if (names.contains(QLatin1String("ogg")))
        info.containerSuffix = QStringLiteral("ogg");
    else
        info.containerSuffix = formatName;
    return info;
}

qint64 MediaTranscoder::parseProgressUs(const QByteArray &progressBlock)
{
    const int key = progressBlock.indexOf("out_time_us=");
    if (key < 0)
        return -1;
    const int start = key + QByteArrayLiteral("out_time_us=").size();
    int end = progressBlock.indexOf('\n', start);
    if (end < 0)
        end = progressBlock.size();
    bool ok = false;
    const qint64 us = progressBlock.mid(start, end - start).trimmed().toLongLong(&ok);
    return ok ? us : -1;
}

bool MediaTranscoder::setFfmpegPath(const QString &path)
{
    if (path == m_ffmpegPath)
        return false;
    m_ffmpegPath = path;
    if (path.isEmpty())
        cancelAll();
    return true;
}

bool MediaTranscoder::hasFfmpeg() const
{
    return !m_ffmpegPath.isEmpty();
}

void MediaTranscoder::enqueue(const ConversionJob &job)
{
    if (m_ffmpegPath.isEmpty())
        return;
    m_queue.append(job);
    pump();
}

void MediaTranscoder::cancelAll()
{
    // ffmpeg 没了：队列与在飞的任务都走失败路（原文件入库 + notice）。先摘账再杀进程，
    // 进程收尾的 finished 看见 m_jobActive 已假就不会再收一次尾。
    const QList<ConversionJob> queued = m_queue;
    m_queue.clear();
    const bool hadCurrent = m_jobActive;
    const ConversionJob current = m_current;
    m_jobActive = false;
    m_current = {};
    m_timeout->stop();
    if (m_process->state() != QProcess::NotRunning)
        m_process->kill();
    for (const ConversionJob &job : queued)
        emit finished(job.inputPath, job.inputPath, false);
    if (hadCurrent)
        emit finished(current.inputPath, current.inputPath, false);
}

void MediaTranscoder::pump()
{
    if (m_ffmpegPath.isEmpty() || m_jobActive || m_queue.isEmpty())
        return;
    m_current = m_queue.takeFirst();
    m_jobActive = true;
    m_probing = true;
    m_timedOut = false;
    m_probeOutput.clear();
    m_progressBuffer.clear();
    m_durationSeconds = 0.0;
    // 探针失败时保持 0（源字幕轨数未知，按无源轨偏移；探针失败本身是罕见路）。
    m_sourceSubtitleCount = 0;
    m_outputPath.clear();
    m_mode = ConversionMode::Untouched;
    startProbe();
    m_timeout->start();
}

void MediaTranscoder::startProbe()
{
    m_process->setProgram(ffprobePathFor(m_ffmpegPath));
    m_process->setArguments(probeArguments(m_current.inputPath));
    m_process->start();
}

void MediaTranscoder::startConvert()
{
    // ffmpeg 使用 -y。重启时另取新名，避免覆盖上次遗留的文件，同时保留微信补扫的排除约定。
    if (m_current.keepInputUntilIngest) {
        const QFileInfo input(m_current.inputPath);
        m_outputPath = input.dir().filePath(QUuid::createUuid().toString(QUuid::Id128)
            + "." + input.suffix() + ".conv." + QFileInfo(m_outputPath).suffix());
    }
    emit progressed(m_current.platform, m_current.contentId, -1);
    m_process->setProgram(m_ffmpegPath);
    if (m_current.audioFormat) {
        m_process->setArguments(m_mode == ConversionMode::Remux
                                    ? audioRemuxArguments(m_current.inputPath, m_outputPath)
                                    : audioTranscodeArguments(m_current.inputPath,
                                                              m_outputPath,
                                                              *m_current.audioFormat));
    } else {
        m_process->setArguments(m_mode == ConversionMode::Remux
                                    ? remuxArguments(m_current.inputPath,
                                                     m_outputPath,
                                                     m_current.subtitlePaths,
                                                     m_sourceSubtitleCount)
                                    : transcodeArguments(m_current.inputPath,
                                                         m_outputPath,
                                                         m_current.format.codec,
                                                         m_copyAudio,
                                                         m_current.subtitlePaths,
                                                         m_sourceSubtitleCount));
    }
    m_process->start();
}

void MediaTranscoder::startAfterProbe(const QString &videoCodec,
                                      const QString &audioCodec,
                                      const QString &sourceSuffix,
                                      bool audioKnown)
{
    // 音频任务（v0.3 票 06）：只看音频编码与封装，视频流与字幕都不参与。
    if (m_current.audioFormat) {
        // m4a 与 mp4 探针报同一个家族名：源扩展名是 m4a 时按 m4a 认（否则 aac/m4a 源
        // 会被判成换壳白起一道 ffmpeg）。其余封装探针名优先（照视频路 probedContainerBeatsFileSuffix）。
        QString suffix = sourceSuffix;
        if (suffix == QLatin1String("mp4")
            && QFileInfo(m_current.inputPath).suffix().toLower() == QLatin1String("m4a"))
            suffix = QStringLiteral("m4a");
        m_mode = audioModeFor(audioCodec, suffix, *m_current.audioFormat);
        if (m_mode == ConversionMode::Untouched) {
            finishJob(true);
            return;
        }
        m_outputPath =
            m_current.inputPath + QStringLiteral(".conv.") + audioFormatSuffix(*m_current.audioFormat);
        startConvert();
        return;
    }
    m_mode = modeFor(videoCodec,
                     sourceSuffix,
                     m_current.format,
                     !m_current.subtitlePaths.isEmpty());
    // 探针没探成时音频编码未知：-c:a copy 可能把装不进目标容器的流塞进去整条失败，
    // 保守转 AAC（探成了才按 audioCopyable 决定）。
    m_copyAudio = audioKnown && audioCopyable(m_current.format.container, audioCodec);
    if (m_mode == ConversionMode::Untouched) {
        finishJob(true);
        return;
    }
    // 保持原样但嵌字幕（票 05）：目标封装跟源走，containerSuffix(Keep) 是空串。
    QString suffix = containerSuffix(m_current.format.container);
    if (suffix.isEmpty())
        suffix = sourceSuffix;
    m_outputPath = m_current.inputPath + QStringLiteral(".conv.") + suffix;
    startConvert();
}

void MediaTranscoder::finishJob(bool succeeded)
{
    if (!m_jobActive)
        return;
    m_timeout->stop();
    const ConversionJob job = m_current;
    const QString output = m_outputPath;
    const ConversionMode mode = m_mode;
    m_jobActive = false;
    m_current = {};
    m_outputPath.clear();
    if (succeeded && mode == ConversionMode::Untouched) {
        emit finished(job.inputPath, job.inputPath, true);
    } else if (succeeded) {
        // 可恢复任务由服务在入库提交后清理，避免发信号前退出丢失原件。
        if (!job.keepInputUntilIngest)
            QFile::remove(job.inputPath);
        emit finished(job.inputPath, output, true);
    } else {
        // 失败 / 超时 / 被杀：半成品不留，原文件还在，服务层拿它照常入库。
        if (!output.isEmpty())
            QFile::remove(output);
        emit finished(job.inputPath, job.inputPath, false);
    }
    pump();
}

} // namespace octograb
