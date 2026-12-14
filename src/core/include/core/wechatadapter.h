#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QSet>
#include <QString>

#include <core/backendid.h>
#include <core/mediaentry.h>
#include <core/wechatoutput.h>

class QFileSystemWatcher;
class QNetworkAccessManager;
class QProcess;
class QTimer;
class QSettings;

namespace octograb {

namespace wechat {
// system 是当前用户的 Internet Settings，backup 在应用设置中跨进程保存。
bool saveProxyBackup(QSettings &system, QSettings &backup);
bool restoreProxyBackup(QSettings &system, QSettings &backup, bool stoppingActiveProxy = false);
} // namespace wechat

// 代理的运行状态。取值就是界面上要区分的几种，不多也不少：
// Starting 与 Running 分开（起代理要几秒，那段中间态显示成"已停止"就是在撒谎）；
// Failed 单独一档（它要说一句为什么，Stopped 不用）。
// 没有"停止中"那一档：停止是同步的（杀进程 + 写回注册表），没有值得显示的中间态。
enum class ProxyState {
    Stopped,
    Starting,
    Running,
    Failed,
};

// 代理后端的产物。
//
// 它没有"解析"那一步，条目的字段是适配器从产物本身认出来的，所以这里带一个填好的条目候选，
// 而不是 DownloadOutcome 那把「平台 + 内容 ID」的钥匙——那把钥匙要能在已解析的条目里找回
// 候选，而代理后端压根没有已解析的条目（backendadapter.h 的类注释就是给这个形状留的口子）。
struct ProxyArtifact {
    MediaEntry entry;
    QString stagedFilePath;
    Provenance provenance;
};

// wx_channels_download 的适配器：代理模式（ADR-0002）。
//
// 它不实现「解析 URL / 下载条目」，因为上游没有 URL 入口——它是本地 MITM 代理，
// 靠注入进微信 PC 客户端的下载按钮干活。这个适配器管两件事：
//
// 1. **代理的生命周期**。启动、判活、停止，状态一律问上游的 HTTP API（默认 2022），
//    不认进程与退出码：上游启动失败时会打印错误、然后阻塞等回车、并以 0 退出
//    （cmd/root.go 的 wait_for_start_failure），进程活着与退出码都说明不了什么。
// 2. **监视临时区**。产物落进我们指定的 download.dir，认文件、算哈希、报给服务层入库
//    （与 douyin 适配器同一个思路：认文件，不认后端怎么说）。
//
// 提权只发生在装根证书那一次，而且是**我们自己**提权装（见 start() 的说明）：上游那条
// 提权路会拉一个与我们没有父子关系的管理员副本、原进程立刻退出，那个副本我们杀不掉，
// 「一键停止后代理进程退出」就做不到。
class WeChatAdapter : public QObject
{
    Q_OBJECT
public:
    WeChatAdapter(QString executablePath,
                  QString runtimeDirectory,
                  QString stagingDirectory,
                  QObject *parent = nullptr);
    ~WeChatAdapter() override;

    // 供给那一半刚装好、或用户在设置窗换了路径时换掉可执行文件。
    void setExecutablePath(const QString &executablePath);
    const QString &executablePath() const;
    const QString &stagingDirectory() const;

    ProxyState state() const;
    // 翻译过的一句话（ui.md：两句封顶，不贴后端原文）。Stopped 与 Running 时是给用户的
    // 下一步（微信里要播放并暂停，下载按钮才出现），Failed 时是失败原因。
    QString detail() const;
    // 代理进程是不是这一次启动起来的。不是（上次没退干净、或用户自己起了一份）时，
    // 停止只能靠 API 与注册表，杀进程要靠记下来的 pid——这句话界面上要如实说。
    bool ownsProxyProcess() const;
    // 我们起的那个代理进程的 pid；没有就 0。AppSession 把它记下来，是为了 OctoGrab 自己
    // 崩掉之后下一次还能把那个进程收掉（见 adoptIfRunning）。
    qint64 proxyProcessId() const;

    // 启动。异步：结果由 stateChanged() 报，中途要装根证书时 Windows 会弹一次管理员确认。
    // 已经在起或在跑就什么都不做——连点两下不该起两份代理（端口也不允许）。
    void start();
    // 停止。同步的：收掉进程、把系统代理写回启动前的原样。没有"停止中"这个中间态——
    // 上游没有"整个退出"的接口，优雅停止无从谈起，硬杀加自己复原注册表就是全部。
    void stop();
    // 退出时的收尾：只收**我们自己的**进程。接过来的那份（用户自己起的、或上次崩剩的）
    // 在退出时原样留着——那是他的代理，OctoGrab 关窗口不该把它一起带走。
    void shutdown();

    // OctoGrab 起来时问一次：是不是已经有一份代理在跑（上次没退干净，或用户自己起的）。
    // 是就把它当成"运行中"接过来，于是「停止」还能用；不然界面上会说"已停止"，
    // 而整机的流量还在那份代理里走着，用户没有任何入口能把它关掉。
    // recordedProcessId 是上次记下的 pid，收进程时用（按 pid + 进程名双重过滤，
    // pid 被别的进程复用了就不会误杀）。
    void adoptIfRunning(qint64 recordedProcessId);

    // 立刻扫一次临时区。启动时用：上一次没来得及入库的产物要收进来。
    void scanStagingDirectory();

    // 扫描间隔。默认 500ms；测试里给个短的，否则每条断言都要等一秒。
    // 判"这个文件写完了"靠的是两次扫描之间大小没变，所以间隔也是入库的延迟下限。
    void setScanInterval(int milliseconds);

signals:
    void stateChanged();
    // 临时区里出现了一个写完的产物。服务层收到就入库（移文件 + 写 sidecar + 登记）。
    void artifactReady(const octograb::ProxyArtifact &artifact);

private:
    // 启动是一条有先后的链，每一步都要等上一步的异步结果：
    // 起进程 → API 活过来 → 证书受信？（不受信就提权装一次）→ 打开系统代理 → 运行中。
    // 证书排在系统代理前面是有意的：证书还没被信任就把整机流量导进 MITM，
    // 那几秒里用户浏览器里的每一个 HTTPS 站点都会报证书错误。
    enum class StartStep {
        None,
        WaitApi,
        WaitCertificate,
        InstallCertificate,
        EnableSystemProxy,
        Done,
    };

    void setState(ProxyState state, const QString &detail);
    void tick();
    void checkHealth();
    void ensureNetwork();
    void requestStatus();
    void requestCertificateStatus();
    void requestEnableSystemProxy();
    void installCertificate(const QString &pem);
    void failStart(const QString &reason);
    bool finishStop();
    // 系统代理的快照与复原（Windows 注册表 HKCU\...\Internet Settings）。
    // 上游只把 ProxyEnable 置 0、把 ProxyServer 字符串留着，也不保存用户原来的代理，
    // 所以这两件事由我们做：启动前记下原样，停止后写回去。
    bool snapshotSystemProxy();
    bool restoreSystemProxy();

    void scheduleScan();
    void scan();
    void reportArtifact(const QString &filePath);
    Provenance provenance() const;

    QString m_executablePath;
    QString m_runtimeDirectory;
    QString m_stagingDirectory;

    ProxyState m_state = ProxyState::Stopped;
    QString m_detail;

    StartStep m_step = StartStep::None;
    QElapsedTimer m_stepClock;
    QProcess *m_process = nullptr;
    QNetworkAccessManager *m_network = nullptr;
    QTimer *m_pollTimer = nullptr;
    QTimer *m_healthTimer = nullptr;
    int m_healthStrikes = 0;
    // 在飞的 HTTP 请求序号：请求是异步的，回来时启动流程可能已经被取消（用户点了停止），
    // 拿着旧请求的结论继续往下走就会把停掉的代理报成运行中。
    int m_requestGeneration = 0;
    bool m_statusInFlight = false;
    bool m_certificateInFlight = false;
    bool m_systemProxyInFlight = false;
    wechat::RuntimeStatus m_status;
    wechat::CertificateStatus m_certificate;
    // 这一次启动里已经提权装过一回了。装完还不受信就别再弹第二次 UAC：
    // 那是组策略或需要重启的问题，再装一遍也不会变。
    bool m_certificateInstalled = false;
    QString m_startupOutput;
    qint64 m_recordedProcessId = 0;

    QFileSystemWatcher *m_watcher = nullptr;
    QTimer *m_scanTimer = nullptr;
    int m_scanInterval = 500;
    // 上一次扫描时的大小：与这次一样才算写完了。
    QHash<QString, qint64> m_pendingSizes;
    // 已经报过的产物，按路径记。入库会把文件移走，所以正常情况下这里最多留几条；
    // 入库失败时它挡着同一个文件被反复报（那会在库里刷出一串失败）。
    QSet<QString> m_reported;
};

} // namespace octograb

Q_DECLARE_METATYPE(octograb::ProxyArtifact)
