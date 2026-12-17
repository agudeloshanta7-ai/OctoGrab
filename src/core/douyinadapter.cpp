#include <core/douyinadapter.h>

#include <QUuid>

#include <algorithm>

#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>

#include <core/douyinoutput.h>
#include <core/platform.h>

namespace octograb {

namespace {

// 设置窗是这两个目录的唯一编辑处，所以原因里指的是设置窗而不是环境变量名：
// 环境变量还在（OCTOGRAB_DOUYIN），但它是覆盖用的，不该出现在给用户看的那一句里。
const QString kReasonNoDirectory =
    QStringLiteral("还没指向 douyin-downloader 目录。到设置里选一个它的仓库根目录。");
const QString kReasonNotStarted = QStringLiteral("douyin-downloader 没能启动。"
                                                 "到设置里看它的状态卡缺什么，补齐再试一次。");
const QString kReasonStagingFailed = QStringLiteral("临时区建不出来。清一清磁盘再试一次。");
const QString kConfigFileName = QStringLiteral("config.yml");

// 只认视频扩展名。附件开关在生成的配置里都关了，但上游换个版本就可能多落几个 .json / .jpg，
// 那些不是产物，认错了会把一张封面图入库当视频。
bool isProductFile(const QString &filePath)
{
    const QString suffix = QFileInfo(filePath).suffix().toLower();
    return suffix == QLatin1StringView{"mp4"} || suffix == QLatin1StringView{"mov"}
           || suffix == QLatin1StringView{"mkv"} || suffix == QLatin1StringView{"webm"}
           || suffix == QLatin1StringView{"m4v"} || suffix == QLatin1StringView{"flv"}
           || suffix == QLatin1StringView{"avi"};
}

// 上游按它自己的 filename_template 与目录层级落文件，我们不替它决定名字，
// 所以认产物的办法是「跑完之后这个目录里有哪些视频」。
//
// 取**全部**而不是取最新（票 17，ADR-0010）：作者主页链接一次 run 落下的正是一批，
// 取最新等于把其余 N-1 个白下了。目录每次跑之前都清空过，剩下的都是这一次的。
// 排序是为了入库顺序确定——默认模板以日期开头，所以按路径排也就是按发布日期排，
// 而库是「最近入库在前」，倒着排完用户看到的正好是新的在上。
QStringList findProductFiles(const QString &runDirectory)
{
    QStringList products;

    QDirIterator iterator(runDirectory, QDir::Files, QDirIterator::Subdirectories);
    while (iterator.hasNext()) {
        const QString path = iterator.next();
        if (isProductFile(path))
            products.append(path);
    }
    std::ranges::sort(products);
    return products;
}

// 上游按 config 的 json: true 在每个产物旁边落一份同主名的 `_data.json`，
// 内容是抖音的作品详情原样——那是唯一能读到真标题 / 作者 / 日期的地方。
// 读不到（上游换了模板、或那份 json 写失败了）就回一个空对象，元数据退回文件名。
QJsonObject readProductData(const QFileInfo &productInfo)
{
    QFile file(productInfo.dir().filePath(productInfo.completeBaseName()
                                         + QStringLiteral("_data.json")));
    if (!file.open(QIODevice::ReadOnly))
        return {};
    return QJsonDocument::fromJson(file.readAll()).object();
}

// 内容 ID 是后端解析出来的，不是我们自己造的，所以拿它拼路径之前先把字母数字以外的东西全去掉：
// 一个 "../" 就能让产物落到临时区外面。
QString runDirectoryName(const QString &contentId)
{
    QString name;
    name.reserve(contentId.size());
    for (const QChar character : contentId) {
        if (character.isLetterOrNumber() || character == QLatin1Char('-')
            || character == QLatin1Char('_'))
            name.append(character);
    }
    return QStringLiteral("douyin-") + (name.isEmpty() ? QStringLiteral("run") : name);
}

} // namespace

DouyinAdapter::DouyinAdapter(QString douyinDirectory,
                             QString pythonExecutable,
                             QString stagingDirectory,
                             QObject *parent)
    : BackendAdapter(parent),
      m_douyinDirectory(std::move(douyinDirectory)),
      m_pythonExecutable(std::move(pythonExecutable)),
      m_stagingDirectory(std::move(stagingDirectory))
{
}

BackendId DouyinAdapter::id() const
{
    return BackendId::DouyinDownloader;
}

void DouyinAdapter::setEnvironment(const QString &douyinDirectory,
                                   const QString &pythonExecutable)
{
    m_douyinDirectory = douyinDirectory;
    m_pythonExecutable = pythonExecutable;
}

const QString &DouyinAdapter::douyinDirectory() const
{
    return m_douyinDirectory;
}

bool DouyinAdapter::accepts(const QUrl &url) const
{
    return platformForUrl(url) == platforms::kDouyin;
}

bool DouyinAdapter::canResolve() const
{
    return true;
}

bool DouyinAdapter::resolvesToUrlOnly() const
{
    return true;
}

bool DouyinAdapter::fallsBackToGeneric() const
{
    // 抖音不跑自动回退（票 17，ADR-0010）：两个后端对它实测必败，回退只是白等一轮，
    // 而穷尽之后的最终话术会是 yt-dlp 那句误导句。手动覆盖与路由表仍可选 yt-dlp——
    // 那是「覆盖」，是逃生门，也是平台门禁松动时的恢复口。
    return false;
}

Provenance DouyinAdapter::provenanceFor(const QString &platform) const
{
    Q_UNUSED(platform);
    // 上游一律先挑 watermark=0 的地址：无水印是它的默认行为而不是一个开关，所以这里恒为 true。
    //
    // 已知的缺口，写明而不是藏起来：全部无水印地址都取不到时上游会退回带水印候选，而我们不看
    // 它究竟退没退，于是那种情况下徽章会说「无水印」而文件其实带水印。要如实反映得读上游落下的
    // 作品 JSON，v0.1 不做。
    return Provenance{BackendId::DouyinDownloader, true};
}

TierSupport DouyinAdapter::supportsMediaType(MediaType mediaType) const
{
    return douyin::mediaTypeSupport(mediaType);
}

TierSupport DouyinAdapter::supportsQuality(QualityTier quality) const
{
    return douyin::qualitySupport(quality);
}

void DouyinAdapter::resolve(const QUrl &url, quint64 requestId)
{
    // 直投（票 17，ADR-0010）：上游的 CLI 一跑就是下载、没有「只取元数据」那一步，
    // 而 yt-dlp 对抖音恒被门禁与登录态挡住——两步里的第一步没有任何后端能承担。
    // 所以这里的「解析」不发任何请求，只合成一条 URL-only 载体行就收尾。
    //
    // 同步发是安全的：服务层在调用之前就把「有一次解析在飞」立起来了，
    // 而且它明写着两个通知必须排在 adapter->resolve() 之前，正是为了这条路。
    emit resolved(url, {douyin::urlOnlyEntry(url)}, requestId);
}

void DouyinAdapter::download(const MediaEntry &entry, const TierSelection &tier)
{
    if (m_douyinDirectory.isEmpty()) {
        emit downloadFailed(
            DownloadFailure{entry.platform, entry.contentId, kReasonNoDirectory});
        return;
    }

    // 重新执行整批时隔离上次的产物，不误收也不清掉尚未入库的文件。
    QString runDirectory =
        QDir(m_stagingDirectory).absoluteFilePath(runDirectoryName(entry.contentId));
    if (QFileInfo::exists(runDirectory))
        runDirectory += "-" + QUuid::createUuid().toString(QUuid::Id128);
    if (!QDir().mkpath(runDirectory)) {
        qWarning() << "临时区建不出来:" << runDirectory;
        emit downloadFailed(
            DownloadFailure{entry.platform, entry.contentId, kReasonStagingFailed});
        return;
    }

    const QString configPath = QDir(runDirectory).filePath(kConfigFileName);
    {
        QFile config(configPath);
        if (!config.open(QIODevice::WriteOnly | QIODevice::Text)) {
            qWarning() << "配置文件写不出来:" << configPath;
            emit downloadFailed(
                DownloadFailure{entry.platform, entry.contentId, kReasonStagingFailed});
            return;
        }
        config.write(douyin::configYaml(entry.sourceUrl.toString(),
                                        runDirectory,
                                        douyin::videoQualityFor(tier.quality))
                         .toUtf8());
    }

    auto *process = new QProcess(this);
    process->setProgram(m_pythonExecutable);
    process->setArguments(douyin::downloadArguments(m_douyinDirectory, configPath));
    // 工作目录设成自备目录：上游按相对路径找它自己的模块，而配置里 auto_cookie 打开后
    // 它找 config/cookies.json 的第三个候选根正是进程工作目录（见 douyin::configYaml）。
    process->setWorkingDirectory(m_douyinDirectory);

    // 上游打印的失败原因是中文，而 Python 在 Windows 上把 stdout 重定向进管道时默认按本地
    // 代码页编码（简中系统是 GBK），我们这边按 UTF-8 读就是乱码，特征串一个也匹配不上——
    // 于是每一次风控命中都会被翻译成「检查目录与依赖」那句没用的兜底话。
    // PYTHONUTF8=1 打开 Python 的 UTF-8 模式（3.7 起，上游要求 3.9+），
    // 顺带让它读我们写的那份 UTF-8 配置时也按 UTF-8 解，路径里有中文才不会被吃掉。
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    environment.insert(QStringLiteral("PYTHONUTF8"), QStringLiteral("1"));
    process->setProcessEnvironment(environment);

    connect(process,
            &QProcess::finished,
            this,
            [this, entry, runDirectory, process](int, QProcess::ExitStatus) {
                // 退出码不看：上游单条失败也以 0 退出。后端自己说的话只进日志与原因翻译。
                const QString backendOutput =
                    (QString::fromUtf8(process->readAllStandardOutput()) + QLatin1Char('\n')
                     + QString::fromUtf8(process->readAllStandardError()))
                        .trimmed();
                process->deleteLater();

                const QStringList productFiles = findProductFiles(runDirectory);
                if (productFiles.isEmpty()) {
                    // 零产物分两路（票 17）。上游认这条链接已在它自己的下载历史里时，那次 run
                    // 本来就没有新东西可下——那不是失败，占位行照样收尾，界面说一句 info 级的话。
                    // 一律当失败会把上游的正常 skip 涂成坏；一律当成功则会把真失败而锚点没匹配上
                    // 的那次也涂成好。
                    if (douyin::runWasSkipped(backendOutput)) {
                        emit downloadCompleted(DownloadOutcome{entry.platform,
                                                              entry.contentId,
                                                              {},
                                                              provenanceFor(entry.platform),
                                                              douyin::emptyRunNotice()});
                        return;
                    }

                    const QString reason = douyin::failureReason(backendOutput);
                    // 原始输出可能含分享链接及登录信息，只记录翻译后的原因。
                    qWarning() << "douyin-downloader 没产出文件:" << reason;
                    emit downloadFailed(DownloadFailure{entry.platform, entry.contentId, reason});
                    return;
                }

                // 一条产物一条库行：元数据从产物旁边那份同主名的 _data.json 读，读不到退文件名。
                // 请求里那条载体行只贡献平台与来源链接——它的标题是链接本身，拿它入库会把
                // 一整批的标题都写成同一个链接。
                QList<DownloadArtifact> artifacts;
                artifacts.reserve(productFiles.size());
                for (const QString &path : productFiles) {
                    const QFileInfo info(path);
                    const douyin::ProductMeta meta =
                        douyin::productMeta(readProductData(info), info.completeBaseName());

                    MediaEntry product = entry;
                    product.contentId = meta.contentId;
                    product.title = meta.title;
                    product.author = meta.author;
                    product.uploadDate = meta.uploadDate;
                    artifacts.append(DownloadArtifact{std::move(product), path});
                }

                emit downloadCompleted(DownloadOutcome{entry.platform,
                                                      entry.contentId,
                                                      std::move(artifacts),
                                                      provenanceFor(entry.platform),
                                                      QString()});
            });

    // 进程起不来时 finished 不会发（只有 errorOccurred），同样要收尾。
    connect(process,
            &QProcess::errorOccurred,
            this,
            [this, entry, process](QProcess::ProcessError error) {
                if (error != QProcess::FailedToStart)
                    return;
                qWarning() << "douyin-downloader 起不来:" << process->program()
                           << process->errorString();
                process->deleteLater();
                emit downloadFailed(
                    DownloadFailure{entry.platform, entry.contentId, kReasonNotStarted});
            });

    process->start();
}

} // namespace octograb
