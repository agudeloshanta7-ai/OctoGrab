#pragma once

#include <QString>

#include <core/backendadapter.h>

class QProcess;

namespace octograb {

// douyin-downloader 的适配器：抖音的专用后端。进程外驱动上游的 Python CLI，
// 不链接、不 fork、不 vendoring（ADR-0001）；目录由用户自备（ADR-0003）。
//
// 三处与 yt-dlp 适配器不一样，都是上游的形态决定的：
//
// 1. **解析不发任何请求**（票 17，ADR-0010）。resolve() 只创建一条 URL-only 行，
//    下载时才启动上游 CLI。单条视频和作者主页都走这条路径。
// 2. **一次 run 落下整批**。作者主页链接就是批量形状，所以认产物是「run 目录里的全部视频」、
//    一条产物一条库行，元数据读上游落下的逐作品 JSON。
// 3. **退出码不可信**。单条失败时上游只打印失败、进程仍以 0 退出，所以成败一律看临时区里
//    有没有出现产物——与「库目录是唯一事实来源」同一个思路：认文件，不认后端怎么说。
class DouyinAdapter : public BackendAdapter
{
    Q_OBJECT
public:
    // 自备目录与 Python 解释器都由外面给：环境检测是票 07 的事，适配器不自己找。
    // 目录为空是合法状态（用户还没配），那时下载以一句可读的原因失败。
    DouyinAdapter(QString douyinDirectory,
                  QString pythonExecutable,
                  QString stagingDirectory,
                  QObject *parent = nullptr);

    BackendId id() const override;
    bool accepts(const QUrl &url) const override;
    bool canResolve() const override;
    // 直投：resolve() 只合成 URL-only 载体行，不产出可挑选的元数据（票 17，ADR-0010）。
    bool resolvesToUrlOnly() const override;
    // 直投失败保留原始原因，不自动回退。手动覆盖与路由表不受影响。
    bool fallsBackToGeneric() const override;
    Provenance provenanceFor(const QString &platform) const override;

    // 上游兑现不了的档（音频、4K）在这里说出来，界面上就是灰掉的那两项。
    // 结论出自 douyinoutput 的纯函数，那边能不起进程就测。
    TierSupport supportsMediaType(MediaType mediaType) const override;
    TierSupport supportsQuality(QualityTier quality) const override;

    // 直投：不发任何请求，同步合成一条 URL-only 载体行（douyinoutput::urlOnlyEntry）。
    void resolve(const QUrl &url, quint64 requestId = 0) override;
    // 档位翻译成上游 config.yml 的 video_quality（douyinoutput::videoQualityFor），
    // 翻译只发生在适配器内部——服务层与界面都不知道上游有那个键。
    // 完成事件里带的是这次 run 的**全部**视频产物，每条配它自己从 _data.json 读出来的元数据。
    void download(const MediaEntry &entry, const TierSelection &tier) override;

    // 用户在设置窗换了自备目录、或那边刚建好 venv 时换掉这两个值。
    // 目录与解释器要一起换：解释器是按目录推出来的（.venv 在里面），只换一个就会跑错 Python。
    void setEnvironment(const QString &douyinDirectory, const QString &pythonExecutable);
    const QString &douyinDirectory() const;

private:
    QString m_douyinDirectory;
    QString m_pythonExecutable;
    QString m_stagingDirectory;
};

} // namespace octograb
