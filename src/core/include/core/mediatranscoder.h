#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>

#include <core/format.h>

class QProcess;
class QTimer;

namespace octograb {

// 一个转换任务：临时区里一个下载产物，加上它要的格式与行身份（进度信号按行认）。
struct ConversionJob {
    QString inputPath;
    QString platform;
    QString contentId;
    FormatSelection format;
    // 要嵌入的字幕（v0.3 票 05）：临时区里的 srt 路径，一次 ffmpeg 随转换一起 mux。
    // 空 = 不嵌（外挂照旧）。服务层只把 MP4/MKV 目标容器的字幕递进来。
    QStringList subtitlePaths;
    // 音频输出格式（v0.3 票 06）：engaged = 这是一条音频转换任务（-vn + 音频编码器），
    // 视频格式与字幕都不参与。nullopt = 视频任务（既有路）。音频 Keep 不进队列。
    std::optional<AudioFormat> audioFormat;
    bool keepInputUntilIngest = false;
};

// 转换方式：源已符合 → 不动；仅封装不符 → 流复制转封装；编码不符 → 真转码。
enum class ConversionMode {
    Untouched,
    Remux,
    Transcode,
};

// 下载后转码/转封装器（票 22，ADR-0014）：产物在入库前转换，库里直接是最终格式，
// 扩展名/sidecar/缩略图契约全不用动。串行队列一次一个 ffmpeg（照票 20 抽帧器先例：
// 转码吃满所有核，同时转两条只会互相抢核），单条 30 分钟超时，失败删半成品保留原文件。
//
// 每条任务先 ffprobe 探源编码与时长（ffprobe 与 ffmpeg 同目录，Gyan essentials 构建都带），
// 再按 modeFor 决定不动/转封装/转码。探针失败按转码处理（保守路：转码对任何源都成立）。
// ffmpeg 缺失（空路径）时整体缺席：enqueue 什么都不收，由服务层走失败路。
//
// enqueue/setFfmpegPath 是虚的：服务层测试注假件同步发 finished，
// 不起真进程也能验入库接缝与载体行退役的时序（主接缝可测，照适配器注入点先例）。
class MediaTranscoder : public QObject
{
    Q_OBJECT
public:
    // 单条任务的超时（探针 + 转换合计）。转码是长任务：几分钟的视频用 x265 可能转十几分钟，
    // 30 分钟还没完多半是文件坏了或磁盘卡了，杀掉走失败路——原文件还在，照常入库。
    // 参数留给测试注短超时（票面要求超时那条有自动化覆盖）。
    static constexpr int kDefaultTimeoutMs = 30 * 60 * 1000;

    explicit MediaTranscoder(QObject *parent = nullptr, int timeoutMs = kDefaultTimeoutMs);
    ~MediaTranscoder() override;
    void shutdown();

    // 智能判定（纯函数，测试不起进程也能断言矩阵）。sourceCodec 是 ffprobe 的编码名
    //（h264/hevc/av1…），inputSuffix 是源文件扩展名（小写，不带点）。
    // withSubtitles（票 05）：本来判不动、但有字幕要嵌时升为转封装——mux 字幕必须起 ffmpeg。
    static ConversionMode modeFor(const QString &sourceCodec,
                                  const QString &inputSuffix,
                                  const FormatSelection &format,
                                  bool withSubtitles = false);
    // 音频判定（v0.3 票 06，纯函数）：sourceCodec 是 ffprobe 的音频编码名（aac/opus/vorbis…），
    // inputSuffix 是源扩展名（小写不带点）。保持原样不动；源编码=目标编码且容器装得下不动，
    // 仅封装不符换壳（流复制），编码不同真转码。探针失败（源编码空串）保守转码。
    static ConversionMode audioModeFor(const QString &sourceCodec,
                                       const QString &inputSuffix,
                                       AudioFormat format);
    // 转封装命令：纯流复制，不碰任何流；-progress 同转码报百分比（行显「转换中 x%」）。
    // subtitlePaths（票 05）非空时显式 -map 全部源流与每条字幕输入（ffmpeg 默认选择
    // 只挑一条字幕轨），MP4 转 mov_text、MKV 流复制 srt，语言标签 ISO 639-2。
    // sourceSubtitleCount：源容器自带的字幕轨数——-map 0 全收时它们排在输出字幕流
    // 前面，外挂的语言标签要按这个偏移写，否则贴到源轨上。
    static QStringList remuxArguments(const QString &inputPath,
                                      const QString &outputPath,
                                      const QStringList &subtitlePaths = {},
                                      int sourceSubtitleCount = 0);
    // 转码命令：x264 CRF 18 / x265 CRF 23、preset medium、yuv420p；音频能复制就复制、
    // 否则 AAC 192k。-progress pipe:1 供百分比解析。字幕同转封装（票 05）；源字幕轨
    // 显式 -map 0:s? 保留（不静默丢），语言标签同按 sourceSubtitleCount 偏移。
    static QStringList transcodeArguments(const QString &inputPath,
                                          const QString &outputPath,
                                          VideoCodec codec,
                                          bool copyAudio,
                                          const QStringList &subtitlePaths = {},
                                          int sourceSubtitleCount = 0);
    // 音频转封装（v0.3 票 06）：-vn 丢视频流（含内嵌封面）、音频流复制换壳。
    static QStringList audioRemuxArguments(const QString &inputPath, const QString &outputPath);
    // 音频转码（v0.3 票 06）：-vn + 目标编码器。MP3 = LAME VBR V0（-q:a 0）、
    // M4A = AAC 192k、OGG = Vorbis -q:a 6（定案 6，单档固定值，无码率 UI）。
    static QStringList audioTranscodeArguments(const QString &inputPath,
                                               const QString &outputPath,
                                               AudioFormat format);
    // 语言代码 → ISO 639-2/T 标签（en→eng、zh-CN→zho）。认不出返回空串：
    // 那就不写 language 元数据，不猜（播放器显示 und，诚实）。
    static QString subtitleLanguageTag(const QString &code);
    // 音频能不能流复制进目标封装：MKV 几乎全收；MP4 只收常见几种，其余转 AAC。
    // 空串（没有音频流）按可复制处理：-c:a copy 对无音频流无害。
    static bool audioCopyable(ContainerFormat container, const QString &audioCodec);
    // ffprobe 命令：一次探齐视频编码、音频编码、封装与时长（JSON）。
    static QStringList probeArguments(const QString &inputPath);
    // 探针 JSON 的解析结果。videoCodec 跳过 attached_pic 封面流（内嵌封面也是一条
    // video 流，认了它会把 h264 源误判成 mjpeg 白转一道）；containerSuffix 由
    // format_name 映射（matroska→mkv、mov→mp4），探不到封装时为空串。
    struct ProbeInfo {
        QString videoCodec;
        QString audioCodec;
        QString containerSuffix;
        double durationSeconds = 0.0;
        // 源容器自带字幕轨数（票 05）：嵌入时语言标签按它偏移。
        int subtitleStreamCount = 0;
    };
    static ProbeInfo parseProbe(const QByteArray &json);
    // 从 -progress 的一块输出里取已处理微秒数；没有 out_time_us 返回 -1。
    static qint64 parseProgressUs(const QByteArray &progressBlock);

    // 托管 ffmpeg 的可执行文件路径；空串 = 缺失。ffprobe 按同目录推导。
    // 路径变成空时队列里的任务逐个发 finished(失败)——服务层据此走失败路入库原文件；
    // 在飞的那条杀掉，finished 由进程收尾发。
    virtual bool setFfmpegPath(const QString &path);
    bool hasFfmpeg() const;

    // 入队一条（FIFO 接队尾）。ffmpeg 缺失时什么都不收。
    virtual void enqueue(const ConversionJob &job);

signals:
    // 转换进度：percent 0–99；-1 = 刚开始或探不到时长（界面显「转换中…」不显百分比）。
    void progressed(const QString &platform, const QString &contentId, int percent);
    // 一条任务收尾。succeeded 时 outputPath 是要入库的文件（转换产物或原文件——
    // 不动与失败都是原文件）；失败时半成品已删，原文件还在。inputPath 是任务的身份。
    void finished(const QString &inputPath, const QString &outputPath, bool succeeded);

private:
    void pump();
    void startProbe();
    void startConvert();
    void startAfterProbe(const QString &videoCodec,
                         const QString &audioCodec,
                         const QString &sourceSuffix,
                         bool audioKnown);
    void finishJob(bool succeeded);
    void cancelAll();

    QString m_ffmpegPath;
    QList<ConversionJob> m_queue;
    QProcess *m_process;
    QTimer *m_timeout;
    ConversionJob m_current;
    bool m_jobActive = false;
    bool m_probing = false;
    bool m_timedOut = false;
    bool m_copyAudio = false;
    int m_sourceSubtitleCount = 0;
    QByteArray m_probeOutput;
    QByteArray m_progressBuffer;
    QString m_outputPath;
    double m_durationSeconds = 0.0;
    ConversionMode m_mode = ConversionMode::Untouched;
};

} // namespace octograb
