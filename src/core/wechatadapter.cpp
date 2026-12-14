#include <core/wechatadapter.h>

#include <functional>

#include <QCoreApplication>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkProxy>
#include <QFileSystemWatcher>
#include <QLibrary>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QProcess>
#include <QSettings>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <core/platform.h>
#include <core/secretsettings.h>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#endif

namespace octograb {

namespace {

// 启动那几步各自的耐心上限。起进程与等 API 活过来在本机实测是半秒量级，
// 但杀软扫一个 75MB 的新可执行文件能拖到十几秒，所以留得比实测宽。
constexpr int kApiDeadlineMs = 30'000;
// 打开系统代理那一下上游是 fork 一个 reg.exe 去写注册表的，实测 1.2s。
constexpr int kSystemProxyDeadlineMs = 20'000;
constexpr int kCertificateDeadlineMs = 20'000;
// 装证书要等人在 UAC 上点一下，给足时间；超时按失败报，不留一个永远"启动中"的界面。
constexpr int kInstallDeadlineMs = 180'000;

constexpr int kPollIntervalMs = 400;
// 运行中的健康检查。代理崩了而界面还说"运行中"，比没有这个状态更糟：
// 那时整机的流量还指着一个死端口，用户会以为是网断了。
constexpr int kHealthIntervalMs = 5'000;
constexpr int kHttpTimeoutMs = 5'000;
// 连续两次问不到才算它真的没了：一次失败可能是本机上一瞬间的抖动。
constexpr int kHealthStrikes = 2;

const QString kConfigFileName = QStringLiteral("config.yaml");
const QString kCertificateFileName = QStringLiteral("octograb-root-ca.cer");

const QString kDetailStopped = QStringLiteral("代理没在跑。点「启动代理」，然后到微信里播放并暂停一条视频号内容。");
const QString kProxyBackup = QStringLiteral("backend/wechat/previousProxy");
const QString kRestoreFailed = QStringLiteral("系统代理恢复失败。请检查 Windows 代理设置。");
const QString kDetailStarting = QStringLiteral("正在启动代理…");
const QString kDetailRunning =
    QStringLiteral("代理在跑（127.0.0.1:%1）。在微信里播放并暂停一条视频号内容，注入的下载按钮才会出现，"
                   "产物会自动入库。")
        .arg(wechat::kProxyPort);
const QString kDetailAdopted = QStringLiteral("有一份代理已经在跑，不是这次启动的（OctoGrab 上次没退干净，"
                                             "或你自己起了一份）。「停止代理」照样能收掉它。");

QString proxyAddress()
{
    return QStringLiteral("127.0.0.1:%1").arg(wechat::kProxyPort);
}

QNetworkRequest makeRequest(const QString &path)
{
    QNetworkRequest request{QUrl(wechat::apiBaseUrl() + path)};
    request.setTransferTimeout(kHttpTimeoutMs);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    return request;
}

#ifdef Q_OS_WIN

const QString kInternetSettingsPath =
    QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Internet Settings");

struct SystemProxy {
    bool enabled = false;
    QString server;
};

// 系统代理就是这两个注册表值。上游也是这么设的（pkg/system/proxy_windows.go 用 reg add），
// 所以读同一处就能核对它有没有真的设上、以及停下来之后有没有恢复干净。
SystemProxy readSystemProxy()
{
    const QSettings settings(kInternetSettingsPath, QSettings::NativeFormat);
    SystemProxy proxy;
    proxy.enabled = settings.value(QStringLiteral("ProxyEnable"), 0).toInt() != 0;
    proxy.server = settings.value(QStringLiteral("ProxyServer")).toString();
    return proxy;
}

// WinINET 把代理设置缓在每个进程里，不通知的话已经开着的程序还按老的走。
// 用 QLibrary 现取而不是链 wininet：core 是个静态库，为一个调用加一条链接依赖不值。
void notifyProxySettingsChanged()
{
    using InternetSetOptionFn = BOOL(WINAPI *)(LPVOID, DWORD, LPVOID, DWORD);
    static const auto setOption =
        reinterpret_cast<InternetSetOptionFn>(QLibrary::resolve(QStringLiteral("wininet"),
                                                               "InternetSetOptionW"));
    if (!setOption)
        return;
    constexpr DWORD kSettingsChanged = 39; // INTERNET_OPTION_SETTINGS_CHANGED
    constexpr DWORD kRefresh = 37;         // INTERNET_OPTION_REFRESH
    setOption(nullptr, kSettingsChanged, nullptr, 0);
    setOption(nullptr, kRefresh, nullptr, 0);
}

// 命令行里带空格的参数要引号包起来：ShellExecuteExW 收的是一整条字符串，不是一张参数表。
QString quotedParameters(const QStringList &arguments)
{
    QStringList quoted;
    for (const QString &argument : arguments) {
        if (argument.isEmpty() || argument.contains(QLatin1Char(' ')))
            quoted << QLatin1Char('"') + argument + QLatin1Char('"');
        else
            quoted << argument;
    }
    return quoted.join(QLatin1Char(' '));
}

// 提权跑一条命令并等它结束。error 为空即成功（退出码 0）。
//
// 等 UAC 上那一下点击可能是几分钟，所以放到一个一次性线程里，GUI 线程不堵。
// 用 ShellExecuteExW 的 "runas" 而不是 `powershell Start-Process -Verb RunAs`：
// 前者能从 GetLastError() 拿到 ERROR_CANCELLED，"用户点了否"与"certutil 失败"分得开，
// 而后者只给一段跟着系统语言变的错误文字。
void runElevated(const QString &program,
                 const QStringList &arguments,
                 QObject *context,
                 std::function<void(const QString &error)> done)
{
    QPointer<QObject> guard(context);
    QThread *thread = QThread::create([program, arguments, guard, done] {
        QString error;

        SHELLEXECUTEINFOW info{};
        info.cbSize = sizeof(info);
        info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
        info.lpVerb = L"runas";
        const QString parameters = quotedParameters(arguments);
        info.lpFile = reinterpret_cast<LPCWSTR>(program.utf16());
        info.lpParameters = reinterpret_cast<LPCWSTR>(parameters.utf16());
        info.nShow = SW_HIDE;

        if (!ShellExecuteExW(&info)) {
            error = GetLastError() == ERROR_CANCELLED
                        ? QStringLiteral("你在管理员确认里选了「否」。再点一次「启动代理」，这次选「是」。")
                        : QStringLiteral("提权没能发起。手动以管理员身份跑一次它，或再试一次。");
        } else if (info.hProcess) {
            WaitForSingleObject(info.hProcess, INFINITE);
            DWORD exitCode = 0;
            GetExitCodeProcess(info.hProcess, &exitCode);
            CloseHandle(info.hProcess);
            if (exitCode != 0)
                error = QStringLiteral("根证书没能装进系统信任区。看看是不是有组策略在管证书，然后再试一次。");
        }

        // 回调排队回调用方的线程；那会儿对象可能已经没了（用户在 UAC 上犹豫的时候关了窗口）。
        QMetaObject::invokeMethod(
            qApp,
            [guard, done, error] {
                if (guard)
                    done(error);
            },
            Qt::QueuedConnection);
    });
    // 挂在 context 下：正常路径上它跑完就自己删。真在 UAC 上卡着的时候程序退出了，
    // 这个线程对象会跟着一起没——那会儿进程正在终止，等它反而会卡住关闭。
    thread->setParent(context);
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

#else

struct SystemProxy {
    bool enabled = false;
    QString server;
};

SystemProxy readSystemProxy()
{
    return {};
}

void runElevated(const QString &, const QStringList &, QObject *, std::function<void(const QString &)>)
{
}

#endif

} // namespace

bool wechat::saveProxyBackup(QSettings &system, QSettings &backup)
{
    if (backup.contains(kProxyBackup))
        return false;
    QJsonObject original;
    if (system.contains("ProxyEnable"))
        original["enabled"] = system.value("ProxyEnable").toInt();
    if (system.contains("ProxyServer"))
        original["server"] = system.value("ProxyServer").toString();
    if (system.status() != QSettings::NoError)
        return false;
    return writeSecret(backup, kProxyBackup,
                       QString::fromUtf8(QJsonDocument(original).toJson(QJsonDocument::Compact)));
}

bool wechat::restoreProxyBackup(QSettings &system, QSettings &backup, bool stoppingActiveProxy)
{
    const bool hasBackup = backup.contains(kProxyBackup);
    if (backup.status() != QSettings::NoError)
        return false;
    if (!hasBackup && !stoppingActiveProxy)
        return true;
    // 用户或其它代理程序在运行期间切换地址时，保留最新设置。
    const QString server = system.value("ProxyServer").toString();
    if (system.status() != QSettings::NoError)
        return false;
    if (server.compare(proxyAddress(), Qt::CaseInsensitive) == 0) {
        // 旧版或外部启动的代理没有快照。仅在停止已接管的代理时关闭对应开关。
        if (!hasBackup) {
            system.setValue("ProxyEnable", 0);
            system.sync();
            return system.status() == QSettings::NoError;
        }
        const auto saved = readSecret(backup, kProxyBackup);
        if (!saved)
            return false;
        const auto document = QJsonDocument::fromJson(saved->toUtf8());
        if (!document.isObject())
            return false;
        const auto original = document.object();
        if (original.contains("server"))
            system.setValue("ProxyServer", original["server"].toString());
        else
            system.remove("ProxyServer");
        if (original.contains("enabled"))
            system.setValue("ProxyEnable", original["enabled"].toInt());
        else
            system.remove("ProxyEnable");
        system.sync();
        if (system.status() != QSettings::NoError)
            return false;
    }
    return !hasBackup || writeSecret(backup, kProxyBackup, {});
}

WeChatAdapter::WeChatAdapter(QString executablePath,
                             QString runtimeDirectory,
                             QString stagingDirectory,
                             QObject *parent)
    : QObject(parent),
      m_executablePath(std::move(executablePath)),
      m_runtimeDirectory(std::move(runtimeDirectory)),
      m_stagingDirectory(std::move(stagingDirectory))
{
    m_watcher = new QFileSystemWatcher(this);
    m_scanTimer = new QTimer(this);
    m_scanTimer->setSingleShot(true);
    m_scanTimer->setInterval(m_scanInterval);
    connect(m_scanTimer, &QTimer::timeout, this, &WeChatAdapter::scan);

    if (QDir().mkpath(m_stagingDirectory))
        m_watcher->addPath(m_stagingDirectory);
    else
        // 临时区建不出来，监视就整个不存在：产物会落进上游默认的「下载」文件夹，
        // 而那边没人看。这种失败必须出声，不然界面上只是"永远等不到入库"。
        qWarning() << "微信后端的临时区建不出来，入库监视不工作:" << m_stagingDirectory;
    // 临时区里文件一有增删改名就扫一次。上游把写完的文件从 .tmp 改名成真扩展名，
    // 那一下就是我们要的信号；写入本身不触发目录事件，所以"大小稳定"那一轮靠扫描定时器续着。
    connect(m_watcher,
            &QFileSystemWatcher::directoryChanged,
            this,
            &WeChatAdapter::scheduleScan);

    m_pollTimer = new QTimer(this);
    m_pollTimer->setInterval(kPollIntervalMs);
    connect(m_pollTimer, &QTimer::timeout, this, &WeChatAdapter::tick);

    m_healthTimer = new QTimer(this);
    m_healthTimer->setInterval(kHealthIntervalMs);
    connect(m_healthTimer, &QTimer::timeout, this, &WeChatAdapter::checkHealth);

    // 构造时扫一次，把上一次没来得及入库的产物收进来。延迟到事件循环里再扫：
    // 现在服务层还没连上 artifactReady，同步发出去就没了。
    QTimer::singleShot(0, this, &WeChatAdapter::scanStagingDirectory);

    setState(ProxyState::Stopped, kDetailStopped);
}

WeChatAdapter::~WeChatAdapter() = default;

void WeChatAdapter::setExecutablePath(const QString &executablePath)
{
    m_executablePath = executablePath;
}

const QString &WeChatAdapter::executablePath() const
{
    return m_executablePath;
}

const QString &WeChatAdapter::stagingDirectory() const
{
    return m_stagingDirectory;
}

ProxyState WeChatAdapter::state() const
{
    return m_state;
}

QString WeChatAdapter::detail() const
{
    return m_detail;
}

bool WeChatAdapter::ownsProxyProcess() const
{
    return m_process && m_process->state() != QProcess::NotRunning;
}

qint64 WeChatAdapter::proxyProcessId() const
{
    return ownsProxyProcess() ? m_process->processId() : m_recordedProcessId;
}

void WeChatAdapter::setScanInterval(int milliseconds)
{
    m_scanInterval = qMax(10, milliseconds);
    m_scanTimer->setInterval(m_scanInterval);
}

void WeChatAdapter::start()
{
    // 连点两下不该起两份代理：端口也不允许。
    if (m_state == ProxyState::Starting || m_state == ProxyState::Running)
        return;

    if (m_executablePath.isEmpty() || !QFileInfo::exists(m_executablePath)) {
        setState(ProxyState::Failed,
                 QStringLiteral("微信后端还没装好。到设置里它的状态卡上点「下载」。"));
        return;
    }
    if (!QDir().mkpath(m_runtimeDirectory) || !QDir().mkpath(m_stagingDirectory)) {
        setState(ProxyState::Failed,
                 QStringLiteral("运行时目录建不出来。看看磁盘还剩多少空间，然后再试一次。"));
        return;
    }

    const QString configPath = QDir(m_runtimeDirectory).filePath(kConfigFileName);
    {
        QFile config(configPath);
        if (!config.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            setState(ProxyState::Failed,
                     QStringLiteral("给后端的配置写不出来。看看那个目录是不是只读的，然后再试一次。"));
            return;
        }
        config.write(wechat::configYaml(m_runtimeDirectory, m_stagingDirectory).toUtf8());
    }

    // 启动前记下系统代理原样：上游不保存用户原来的代理，停止时得由我们写回去。
    if (!snapshotSystemProxy()) {
        setState(ProxyState::Failed, QStringLiteral("无法备份系统代理。请检查设置或重启应用后重试。"));
        return;
    }
    m_recordedProcessId = 0;

    ++m_requestGeneration;
    m_status = {};
    m_certificate = {};
    m_certificateInstalled = false;
    m_startupOutput.clear();
    m_healthStrikes = 0;

    auto *process = new QProcess(this);
    process->setProgram(m_executablePath);
    process->setArguments(wechat::startArguments(configPath));
    // 工作目录设成运行时目录：上游按相对路径写的东西（日志、临时件）都落在这儿，
    // 不落进托管副本那一层——那是"装了什么"的地方，升级会整包重解。
    process->setWorkingDirectory(m_runtimeDirectory);

    connect(process, &QProcess::readyReadStandardOutput, this, [this, process] {
        m_startupOutput += QString::fromUtf8(process->readAllStandardOutput());
    });
    connect(process, &QProcess::readyReadStandardError, this, [this, process] {
        m_startupOutput += QString::fromUtf8(process->readAllStandardError());
    });
    connect(process,
            &QProcess::finished,
            this,
            [this, process, generation = m_requestGeneration](int, QProcess::ExitStatus) {
                if (generation != m_requestGeneration) {
                    process->deleteLater();
                    return;
                }
                // 运行中自己退了（崩了、被任务管理器杀了）：系统代理还指着它，
                // 所以要立刻复原并如实报出来，不能让界面停在"运行中"。
                if (m_state == ProxyState::Running) {
                    m_healthTimer->stop();
                    setState(ProxyState::Failed, restoreSystemProxy()
                                 ? QStringLiteral("代理进程已退出。可以再启动一次。")
                                 : kRestoreFailed);
                } else if (m_state == ProxyState::Starting) {
                    failStart(wechat::startupFailureReason(m_startupOutput));
                }
                if (m_process == process)
                    m_process = nullptr;
                process->deleteLater();
            });
    connect(process,
            &QProcess::errorOccurred,
            this,
            [this, process, generation = m_requestGeneration](QProcess::ProcessError error) {
                if (generation != m_requestGeneration || error != QProcess::FailedToStart)
                    return;
                qWarning() << "微信后端起不来:" << process->program() << process->errorString();
                failStart(QStringLiteral("微信后端起不来。到设置里看它的状态卡，然后再试一次。"));
            });

    // 上一个进程还在（比如刚点过停止）就先收掉，别留两个抢同一个端口。
    if (m_process) {
        m_process->kill();
        m_process->waitForFinished(3'000);
        m_process->deleteLater();
        m_process = nullptr;
    }
    m_process = process;

    // 上游启动失败时会打印错误、然后读 stdin 等回车（cmd/root.go 的 wait_for_start_failure）。
    // 关掉写端它才会立刻退出，于是"进程退了"能当失败信号用，而不是永远挂在那儿。
    // 挂在 started 上关：起进程这一步不能同步等（杀软扫一个 75MB 的新 exe 能拖十几秒，
    // 那段时间 GUI 线程是冻住的，"启动中…"那几个字也画不出来）。
    connect(process, &QProcess::started, this, [process] { process->closeWriteChannel(); });

    setState(ProxyState::Starting, kDetailStarting);
    m_step = StartStep::WaitApi;
    m_stepClock.start();
    m_pollTimer->start();
    process->start();
}

void WeChatAdapter::stop()
{
    if (m_state == ProxyState::Stopped)
        return;
    if (finishStop())
        setState(ProxyState::Stopped, kDetailStopped);
    else
        setState(ProxyState::Failed, kRestoreFailed);
}

void WeChatAdapter::shutdown()
{
    // 接过来的那份不是我们起的：OctoGrab 关窗口不该把用户自己的代理一起带走。
    if (!ownsProxyProcess())
        return;
    finishStop();
}

void WeChatAdapter::adoptIfRunning(qint64 recordedProcessId)
{
    m_recordedProcessId = recordedProcessId;
    if (m_state != ProxyState::Stopped)
        return;

    // 问一次 API。异步的：启动那会儿不该为了这个卡住窗口。
    ensureNetwork();
    const int generation = m_requestGeneration;
    QNetworkReply *reply = m_network->get(makeRequest(QStringLiteral("/api/status")));
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        reply->deleteLater();
        if (generation != m_requestGeneration || m_state != ProxyState::Stopped)
            return;
        const auto status = wechat::parseStatusResponse(reply->readAll());
        if (reply->error() != QNetworkReply::NoError || !status.apiListening) {
            const bool hadPid = m_recordedProcessId > 0;
            m_recordedProcessId = 0;
            if (!restoreSystemProxy())
                setState(ProxyState::Failed, kRestoreFailed);
            else if (hadPid)
                emit stateChanged(); // 通知 AppSession 清除已失效的持久化 PID。
            return;
        }

        m_status = status;
        m_healthStrikes = 0;
        setState(ProxyState::Running, kDetailAdopted);
        m_healthTimer->start();
        scanStagingDirectory();
    });
}

void WeChatAdapter::scanStagingDirectory()
{
    scan();
}

void WeChatAdapter::setState(ProxyState state, const QString &detail)
{
    if (m_state == state && m_detail == detail)
        return;
    m_state = state;
    m_detail = detail;
    emit stateChanged();
}

void WeChatAdapter::tick()
{
    switch (m_step) {
    case StartStep::None:
    case StartStep::Done:
        m_pollTimer->stop();
        return;

    case StartStep::WaitApi:
        if (m_status.apiListening) {
            m_step = StartStep::WaitCertificate;
            m_stepClock.restart();
            requestCertificateStatus();
            return;
        }
        // 进程已经退了就是启动失败；还活着就继续问，直到超时。
        if (m_process && m_process->state() == QProcess::NotRunning) {
            failStart(wechat::startupFailureReason(m_startupOutput));
            return;
        }
        if (m_stepClock.elapsed() > kApiDeadlineMs) {
            failStart(wechat::startupFailureReason(m_startupOutput));
            return;
        }
        requestStatus();
        return;

    case StartStep::WaitCertificate:
        if (m_certificateInFlight) {
            if (m_stepClock.elapsed() > kCertificateDeadlineMs)
                failStart(QStringLiteral("问不出根证书的状态。稍后再点一次「启动代理」。"));
            return;
        }
        if (m_certificate.trusted) {
            m_step = StartStep::EnableSystemProxy;
            m_stepClock.restart();
            requestEnableSystemProxy();
            return;
        }
        if (m_certificateInstalled) {
            failStart(QStringLiteral("根证书装上了，系统还是不信它。可能有组策略在管证书，或要重启一次。"));
            return;
        }
        if (m_certificate.pem.isEmpty()) {
            failStart(QStringLiteral("拿不到要安装的根证书。到设置里重新检测一次，然后再试。"));
            return;
        }
        installCertificate(m_certificate.pem);
        return;

    case StartStep::InstallCertificate:
        if (m_stepClock.elapsed() > kInstallDeadlineMs)
            failStart(QStringLiteral("管理员确认等了太久没点。再点一次「启动代理」。"));
        return;

    case StartStep::EnableSystemProxy:
        if (m_systemProxyInFlight) {
            if (m_stepClock.elapsed() > kSystemProxyDeadlineMs)
                failStart(QStringLiteral("系统代理没能打开。看看是不是有别的程序在管代理，然后再试一次。"));
            return;
        }
        // 上游说打开了不算，注册表说了算：验收项是"代理进程运行且状态卡显示运行中"，
        // 而系统代理没设上的话，微信里压根不会出现下载按钮。
        // 大小写不敏感地比：这个字符串是上游写的，我们只认"指着我们"这件事。
        if (const SystemProxy current = readSystemProxy();
            current.enabled
            && current.server.compare(proxyAddress(), Qt::CaseInsensitive) == 0) {
            m_step = StartStep::Done;
            m_pollTimer->stop();
            m_healthStrikes = 0;
            m_healthTimer->start();
            setState(ProxyState::Running, kDetailRunning);
            // 启动这几秒里微信那边可能已经下完了东西，扫一次别漏。
            scanStagingDirectory();
            return;
        }
        if (m_stepClock.elapsed() > kSystemProxyDeadlineMs) {
            failStart(QStringLiteral("系统代理没能打开。看看是不是有别的程序在管代理，然后再试一次。"));
            return;
        }
        requestEnableSystemProxy();
        return;
    }
}

void WeChatAdapter::checkHealth()
{
    if (m_state != ProxyState::Running)
        return;

    ensureNetwork();
    const int generation = m_requestGeneration;
    QNetworkReply *reply = m_network->get(makeRequest(QStringLiteral("/api/status")));
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        reply->deleteLater();
        if (generation != m_requestGeneration || m_state != ProxyState::Running)
            return;

        const bool alive = reply->error() == QNetworkReply::NoError
                           && wechat::parseStatusResponse(reply->readAll()).apiListening;
        if (alive) {
            m_healthStrikes = 0;
            return;
        }
        if (++m_healthStrikes < kHealthStrikes)
            return;

        m_healthTimer->stop();
        // 接过来的那份不是我们的子进程，杀不到；系统代理照样要复原，
        // 不然整机的流量会一直指着一个死端口。
        setState(ProxyState::Failed, finishStop()
                     ? QStringLiteral("代理不在运行。可以再启动一次。")
                     : kRestoreFailed);
    });
}

void WeChatAdapter::ensureNetwork()
{
    if (!m_network) {
        m_network = new QNetworkAccessManager(this);
        m_network->setProxy(QNetworkProxy::NoProxy);
    }
}

void WeChatAdapter::requestStatus()
{
    if (m_statusInFlight)
        return;
    ensureNetwork();
    m_statusInFlight = true;
    const int generation = m_requestGeneration;
    QNetworkReply *reply = m_network->get(makeRequest(QStringLiteral("/api/status")));
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        reply->deleteLater();
        m_statusInFlight = false;
        if (generation != m_requestGeneration || reply->error() != QNetworkReply::NoError)
            return;
        m_status = wechat::parseStatusResponse(reply->readAll());
    });
}

void WeChatAdapter::requestCertificateStatus()
{
    if (m_certificateInFlight)
        return;
    ensureNetwork();
    m_certificateInFlight = true;
    const int generation = m_requestGeneration;
    QNetworkReply *reply = m_network->get(makeRequest(QStringLiteral("/api/proxy/certificate/status")));
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        reply->deleteLater();
        m_certificateInFlight = false;
        if (generation != m_requestGeneration || reply->error() != QNetworkReply::NoError)
            return;
        m_certificate = wechat::parseCertificateStatusResponse(reply->readAll());
    });
}

void WeChatAdapter::requestEnableSystemProxy()
{
    if (m_systemProxyInFlight)
        return;
    ensureNetwork();
    m_systemProxyInFlight = true;
    const int generation = m_requestGeneration;
    QNetworkReply *reply = m_network->post(makeRequest(QStringLiteral("/api/proxy/system/enable")),
                                           QByteArrayLiteral("{}"));
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation] {
        reply->deleteLater();
        m_systemProxyInFlight = false;
        if (generation != m_requestGeneration)
            return;
        if (reply->error() != QNetworkReply::NoError)
            qWarning() << "上游没能改系统代理:" << reply->errorString();
    });
}

void WeChatAdapter::installCertificate(const QString &pem)
{
    // 写成一个临时文件交给 certutil：上游自己也是这么装的
    // （pkg/certificate/certificate_windows.go 里就是 `certutil -addstore Root <临时文件>`），
    // 我们只是把那一步放进一个提权的短命进程，于是代理本体可以一直不提权、一直是我们的子进程。
    const QString path = QDir(m_runtimeDirectory).filePath(kCertificateFileName);
    {
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            failStart(QStringLiteral("根证书没能写到磁盘上。看看磁盘还剩多少空间，然后再试一次。"));
            return;
        }
        file.write(pem.toUtf8());
    }

    m_step = StartStep::InstallCertificate;
    m_stepClock.restart();
    const int generation = m_requestGeneration;
    runElevated(QStringLiteral("certutil"),
                {QStringLiteral("-addstore"), QStringLiteral("Root"), path},
                this,
                [this, path, generation](const QString &error) {
                    QFile::remove(path);
                    if (generation != m_requestGeneration)
                        return;
                    if (!error.isEmpty()) {
                        failStart(error);
                        return;
                    }
                    // certutil 退出码 0 不等于那张证书真的被信任（组策略可以挡），
                    // 所以再问一次上游；这一次要是还不受信，就不再装第二遍了。
                    m_certificateInstalled = true;
                    m_step = StartStep::WaitCertificate;
                    m_stepClock.restart();
                    requestCertificateStatus();
                });
}

void WeChatAdapter::failStart(const QString &reason)
{
    m_step = StartStep::None;
    m_pollTimer->stop();
    // 起了一半的东西要收干净：进程可能已经设过系统代理，也可能还在阻塞等回车。
    setState(ProxyState::Failed, finishStop() ? reason : kRestoreFailed);
}

bool WeChatAdapter::finishStop()
{
    ++m_requestGeneration;
    m_step = StartStep::None;
    m_pollTimer->stop();
    m_healthTimer->stop();

    if (m_process) {
        // 硬杀（Windows 上 terminate 就是 TerminateProcess）：上游没有"整个退出"的接口，
        // 而系统代理下面由我们自己写回去，不指望它的清理跑完。代价是正在下的那一条会断，
        // 临时区里留一个 .part——那不是产物，扫描会跳过它。
        if (m_process->state() != QProcess::NotRunning) {
            m_process->kill();
            m_process->waitForFinished(3'000);
        }
        m_process->deleteLater();
        m_process = nullptr;
    } else if (m_recordedProcessId > 0) {
        // 接过来的那份不是我们的子进程，只能按 pid 收。pid 会被复用，
        // 所以连进程名一起过滤：杀错一个无辜进程比留一个代理进程严重得多。
        const QString imageName = QFileInfo(m_executablePath).fileName();
        if (!imageName.isEmpty()) {
            QProcess::execute(QStringLiteral("taskkill"),
                              {QStringLiteral("/F"),
                               QStringLiteral("/FI"),
                               QStringLiteral("PID eq %1").arg(m_recordedProcessId),
                               QStringLiteral("/FI"),
                               QStringLiteral("IMAGENAME eq %1").arg(imageName)});
        }
        m_recordedProcessId = 0;
    }

    return restoreSystemProxy();
}

bool WeChatAdapter::snapshotSystemProxy()
{
#ifdef Q_OS_WIN
    QSettings system(kInternetSettingsPath, QSettings::NativeFormat);
    QSettings backup;
    return wechat::saveProxyBackup(system, backup);
#else
    return false;
#endif
}

bool WeChatAdapter::restoreSystemProxy()
{
#ifdef Q_OS_WIN
    QSettings backup;
    const bool stoppingActiveProxy = m_state == ProxyState::Running;
    if (backup.contains(kProxyBackup) || stoppingActiveProxy) {
        QSettings system(kInternetSettingsPath, QSettings::NativeFormat);
        if (!wechat::restoreProxyBackup(system, backup, stoppingActiveProxy))
            return false;
        notifyProxySettingsChanged();
    }
#endif
    return true;
}

void WeChatAdapter::scheduleScan()
{
    if (!m_scanTimer->isActive())
        m_scanTimer->start();
}

void WeChatAdapter::scan()
{
    // 临时区里现在还躺着的产物。两份记录都要按它清理：
    // 文件被入库移走是正常收尾，留着"报过了"这条记录，同一路径上下一次下载的新产物
    // 就永远认不出来了（同一条内容再下一次，上游会给出同一个文件名）。
    QSet<QString> existing;
    QDirIterator iterator(m_stagingDirectory, QDir::Files, QDirIterator::Subdirectories);
    while (iterator.hasNext()) {
        const QString path = iterator.next();
        if (!wechat::mediaTypeForStagedFile(path))
            continue;

        existing.insert(path);
        if (m_reported.contains(path))
            continue;

        const qint64 size = QFileInfo(path).size();
        // 0 字节的文件不当"写完了一半"记着：真在写的文件后面还会有目录事件把扫描叫醒，
        // 记着它只会让定时器一直续下去。
        if (size <= 0)
            continue;

        const auto previous = m_pendingSizes.constFind(path);
        if (previous != m_pendingSizes.constEnd() && *previous == size) {
            // 两次扫描之间大小没变：上游是把写完的文件从 .tmp 改名成真扩展名的，
            // 改名之后不再写，所以这就是产物。
            m_pendingSizes.remove(path);
            reportArtifact(path);
        } else {
            m_pendingSizes.insert(path, size);
        }
    }

    for (auto pending = m_pendingSizes.begin(); pending != m_pendingSizes.end();)
        pending = existing.contains(pending.key()) ? std::next(pending)
                                                  : m_pendingSizes.erase(pending);
    for (auto reported = m_reported.begin(); reported != m_reported.end();)
        reported = existing.contains(*reported) ? std::next(reported) : m_reported.erase(reported);

    if (!m_pendingSizes.isEmpty())
        scheduleScan();
}

void WeChatAdapter::reportArtifact(const QString &filePath)
{
    const QString dedupeKey = wechat::fileDedupeKey(filePath);
    if (dedupeKey.isEmpty()) {
        qWarning() << "算不出产物内容的哈希，不入库:" << filePath;
        // 读不出来的文件重试也不会变得读得出来，记下来别再每轮扫描都试一次。
        m_reported.insert(filePath);
        return;
    }
    const auto mediaType = wechat::mediaTypeForStagedFile(filePath);
    if (!mediaType)
        return;

    const QFileInfo info(filePath);
    const wechat::StagedFileMeta meta = wechat::parseStagedFileName(info.fileName());

    MediaEntry entry;
    entry.platform = platforms::kWeChatChannels;
    entry.contentId = dedupeKey;
    entry.title = meta.title;
    entry.author = meta.author;
    entry.mediaType = *mediaType;
    entry.sizeBytes = info.size();
    entry.uploadDate = meta.uploadDate;
    // 没有 sourceUrl 与缩略图：产物是从代理拦下来的 CDN 流，我们既不知道它在平台上的地址，
    // 也没有封面可指。契约里"缺字段整段省略"就是为这种情况留的。

    emit artifactReady(ProxyArtifact{std::move(entry), filePath, provenance()});

    // 入库会把文件移走，所以"还在原地"就是这一次没入成（库目录不可写、磁盘满）：
    // 那时记下它别再报，同一个文件每轮扫描报一次会在界面上刷出一串失败。
    // 移走了就不记——同一条内容再下一次，上游会给出同一个文件名，那是个新产物，
    // 记着旧路径会让它永远进不了库。
    // 用静态的 exists(path) 而不是 info.exists()：info 在发信号前已经 stat 过、带着缓存，
    // 问它会得到"文件还在"这个旧答案。
    if (QFileInfo::exists(filePath))
        m_reported.insert(filePath);
}

Provenance WeChatAdapter::provenance() const
{
    // 无水印：代理拦下来的是平台发给客户端的那一条源流，平台不会在上面再压一层水印，
    // 所以这里说的是"这一份不是带水印的版本"，与抖音那条路上「专用后端 vs 通用后端」
    // 的对比是同一个意思。
    //
    // 已知的缺口，写明而不是藏起来：创作者自己烧进画面的水印我们判断不了（那已经是源流的一部分），
    // 上游也没有"带水印的另一版"可选，所以这个值恒为 true。
    return Provenance{BackendId::WxChannelsDownload, true};
}

} // namespace octograb
