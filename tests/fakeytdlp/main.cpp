#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QTextStream>
#include <QThread>

// 测试专用假 yt-dlp（v0.3 票 09）：演「下载中途可被杀、.part 留盘、同参重启续传」
// 那半边，于是暂停/恢复/取消的杀进程接缝能在自动化里真跑，不依赖网络与真 yt-dlp。
// 认参数的方式与真适配器约定一致：--print-to-file after_move:filepath <结果文件>，
// 内容 ID 从结果文件名（<id>.octograb-result）反推，临时区就是结果文件所在目录。
//
//   OCTOGRAB_FAKEYTDLP_MODE  run（缺省，慢速下完）/ hang（下一条进度后挂死等杀）/
//                            merge-hang（分流下完、合并中途挂死等杀）
//   OCTOGRAB_FAKEYTDLP_LOG   每次启动把参数追加一行进去（验「同参重启」）
int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    const QStringList args = app.arguments();
    const auto expected = qgetenv("OCTOGRAB_FAKEYTDLP_EXPECT_URL");
    if (!expected.isEmpty()) {
        QFile input;
        if (!input.open(stdin, QIODevice::ReadOnly)
            || !input.readAll().trimmed().endsWith("'" + expected + "'"))
            return 2;
    }

    const int printIndex = args.indexOf(QStringLiteral("--print-to-file"));
    if (printIndex < 0 || printIndex + 2 >= args.size())
        return 2;
    const QString resultFilePath = args.at(printIndex + 2);
    const QFileInfo resultInfo(resultFilePath);
    const QString staging = resultInfo.absolutePath();
    QString id = resultInfo.fileName();
    id.chop(QStringLiteral(".octograb-result").size());

    const QString log = qEnvironmentVariable("OCTOGRAB_FAKEYTDLP_LOG");
    if (!log.isEmpty()) {
        QFile file(log);
        if (file.open(QIODevice::Append | QIODevice::Text)) {
            QTextStream stream(&file);
            stream << args.mid(1).join(QLatin1Char(' ')) << '\n';
        }
    }

    const QString mode = qEnvironmentVariable("OCTOGRAB_FAKEYTDLP_MODE");
    if (mode == "helper") {
        // 模拟启动器把实际写入交给子进程（如 ffmpeg）。
        qunsetenv("OCTOGRAB_FAKEYTDLP_MODE");
        QProcess worker;
        worker.setProcessChannelMode(QProcess::ForwardedChannels);
        worker.start(app.applicationFilePath(), args.mid(1));
        return worker.waitForFinished(5000) ? worker.exitCode() : 1;
    }
    const QString partPath = QDir(staging).filePath(id + QStringLiteral(".mp4.part"));
    const QString finalPath = QDir(staging).filePath(id + QStringLiteral(".mp4"));
    QTextStream out(stdout);

    const auto reportProgress = [&](qint64 downloaded, qint64 total) {
        out << "downloading|" << downloaded << '|' << total << "|NA|1048576|1|youtube|" << id
            << '\n';
        out.flush();
    };
    const auto hangForever = [] {
        while (true)
            QThread::msleep(50);
    };

    if (mode.startsWith("ERROR:") || mode.startsWith("WARNING:")) {
        QTextStream(stderr) << mode;
        return 1;
    }
    if (mode == QLatin1String("missing-fragment")) {
        QTextStream(stderr) << "ERROR: fragment 3 not found, unable to continue. HTTP Error 404: Not Found";
        return 1;
    }
    if (mode == QLatin1String("merge-hang")) {
        // 两条分流已下完、正处在 ffmpeg 合并窗口（探针 09 的窄窗口边界）。
        for (const QString &name : {id + QStringLiteral(".f160.mp4"),
                                    id + QStringLiteral(".f139.m4a")}) {
            QFile stream(QDir(staging).filePath(name));
            stream.open(QIODevice::WriteOnly);
            stream.write("stream-bytes");
            stream.close();
        }
        reportProgress(65536, 65536);
        hangForever();
    }

    // run / hang 共用的下载循环：.part 已在盘上就从它的字节数续（演 yt-dlp 原生 --continue）。
    qint64 downloaded = QFileInfo::exists(partPath) ? QFileInfo(partPath).size() : 0;
    if (downloaded > 0) {
        out << "[download] Resuming download at byte " << downloaded << '\n';
        out.flush();
    }
    QFile part(partPath);
    if (!part.open(QIODevice::WriteOnly | QIODevice::Append))
        return 3;
    const qint64 total = 65536;
    const qint64 chunk = 8192;
    while (downloaded < total) {
        part.write(QByteArray(chunk, mode == "expired" ? 'y' : 'x'));
        part.flush();
        downloaded += chunk;
        reportProgress(downloaded, total);
        if (mode == "expired") {
            QTextStream(stderr) << "ERROR: HTTP Error 403: Forbidden https://cdn.test/index.m3u8?sig=expired";
            return 1;
        }
        if (mode == "skipped-fragment") {
            QTextStream(stderr) << "WARNING: Skipping fragment 3 ...";
            break;
        }
        if (mode == QLatin1String("fail-after-progress"))
            return 3;
        if (mode == QLatin1String("hang"))
            hangForever();
        QThread::msleep(30);
    }
    part.close();

    // 合并收尾：分流中间态被消费掉（真 yt-dlp 合并后删分流），.part 转正成最终产物。
    const QStringList stagedNames = QDir(staging).entryList(QDir::Files);
    for (const QString &name : stagedNames) {
        if (name.startsWith(id + QStringLiteral(".f")))
            QFile::remove(QDir(staging).filePath(name));
    }
    QFile::remove(finalPath);
    if (!QFile::rename(partPath, finalPath))
        return 4;
    QFile result(resultFilePath);
    if (!result.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return 5;
    result.write(finalPath.toUtf8());
    return 0;
}
