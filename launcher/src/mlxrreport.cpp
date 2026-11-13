// Moonlight XR Native launcher (lane sentry-reports): crash reports from the flat launcher (mlxrreport.h). GPLv3.
#include "mlxrreport.h"
#include "mlxrhandoff.h"
#include "mlxrversion.h"

#include "crash.h"   // report/crash.h, copied in by launcher/build.sh

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>
#include <QtDebug>

namespace {

QString logDir()
{
    const QString d = qEnvironmentVariable("MLXR_LOG_DIR");
    return d.isEmpty() ? QDir::homePath() + "/Games/MoonlightXRNative" : d;
}

QString headlineFor(const QString& key)
{
    if (key == "crashed") return QObject::tr("Moonlight XR Crashed");
    if (key == "out-of-memory") return QObject::tr("Moonlight XR Ran Out of Memory");
    if (key == "killed") return QObject::tr("Moonlight XR Was Stopped");
    if (key == "device-lost") return QObject::tr("Graphics Driver Stopped Responding");
    return QObject::tr("Moonlight XR Closed Unexpectedly");
}

bool s_Watching = false;

}

MlxrReport* MlxrReport::get()
{
    static MlxrReport* s = new MlxrReport(QCoreApplication::instance());
    return s;
}

void MlxrReport::startOfRun()
{
    if (!MlxrHandoff::enabled() || qEnvironmentVariable("MLXR_LAUNCHER_REPORTS") == "0") return;
    const QByteArray lastLog = QFile::encodeName(logDir() + "/moonlight-launcher.log.1");
    mlxr_crash_take(nullptr, "launcher", lastLog.constData());
    mlxr_crash_start(nullptr, "launcher", MLXR_VERSION);
    s_Watching = true;
    qInfo() << "MLXR_LAUNCHER_REPORT: watching this run";
}

void MlxrReport::endOfRun()
{
    if (s_Watching) mlxr_crash_clean_exit();
    s_Watching = false;
}

long MlxrReport::oomKills()
{
    return mlxr_crash_oom_kills();
}

void MlxrReport::vrClientEnded(bool crashed, int signal, long oomBefore)
{
    if (!s_Watching) return;
    if (crashed) {
        const long after = mlxr_crash_oom_kills();
        mlxr_crash_note_child_end(nullptr, "vr", signal, oomBefore >= 0 && after > oomBefore);
    }
    const QByteArray log = QFile::encodeName(logDir() + "/moonlight.log");
    if (mlxr_crash_take(nullptr, "vr", log.constData()) == 1) {
        qInfo() << "MLXR_LAUNCHER_REPORT: the VR client's run did not end cleanly";
        QTimer::singleShot(0, get(), &MlxrReport::checkPending);
    }
}

QString MlxrReport::cliPath()
{
    const QString env = qEnvironmentVariable("MLXR_CLI");
    if (!env.isEmpty()) return env;
    const QString client = MlxrHandoff::clientPath();
    return client.isEmpty() ? QString() : QFileInfo(client).absolutePath() + "/mlxr-cli";
}

void MlxrReport::runCli(const QStringList& args, const QString& stdinText,
                        const std::function<void(int, const QString&, const QString&)>& done)
{
    const QString cli = cliPath();
    if (cli.isEmpty() || !QFileInfo(cli).isExecutable()) {
        done(-1, QString(), tr("mlxr-cli was not found beside the VR client"));
        return;
    }
    auto* p = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove("LD_LIBRARY_PATH");   // mlxr-cli finds its libraries in app/lib (RUNPATH), as the VR client does
    if (!env.contains("MLXR_LOG_DIR")) env.insert("MLXR_LOG_DIR", logDir());
    p->setProcessEnvironment(env);
    connect(p, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [p, done](int code, QProcess::ExitStatus st) {
                const QString out = QString::fromUtf8(p->readAllStandardOutput());
                const QString err = QString::fromUtf8(p->readAllStandardError()).trimmed();
                p->deleteLater();
                done(st == QProcess::NormalExit ? code : -1, out, err);
            });
    connect(p, &QProcess::errorOccurred, this, [p, done](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart) return;
        p->deleteLater();
        done(-1, QString(), p->errorString());
    });
    p->start(cli, QStringList{ "report" } + args);
    p->write(stdinText.toUtf8());
    p->closeWriteChannel();
}

void MlxrReport::checkPending()
{
    // the launcher's own first, then the VR client's when it never reached the headset (a crash in VR is
    // offered in VR)
    runCli({ "pending", "launcher" }, QString(), [this](int code, const QString& out, const QString&) {
        auto parse = [](const QString& text, QString* key, bool* inVr, bool* canSend) {
            for (const QString& l : text.split('\n')) {
                if (l.startsWith("reason_key=")) *key = l.mid(11);
                else if (l.startsWith("in_vr=")) *inVr = l.mid(6) == "1";
                else if (l.startsWith("can_send=")) *canSend = l.mid(9) == "1";
            }
        };
        QString key;
        bool inVr = false, canSend = false;
        if (code == 0) {
            parse(out, &key, &inVr, &canSend);
            emit offer("launcher", headlineFor(key), canSend);
            return;
        }
        runCli({ "pending", "vr" }, QString(), [this, parse](int code, const QString& out, const QString&) {
            QString key;
            bool inVr = false, canSend = false;
            if (code != 0) return;
            parse(out, &key, &inVr, &canSend);
            if (!inVr) emit offer("vr", headlineFor(key), canSend);
        });
    });
}

void MlxrReport::preview(const QString& part, const QString& note)
{
    runCli({ "preview", "crash", "--part", part, "--note-file", "/dev/stdin" }, note,
           [this, part, note](int code, const QString& out, const QString& err) {
               m_Previewed = code == 0;
               m_PreviewedPart = part;
               m_PreviewedNote = note;
               emit previewReady(code == 0 ? out : err);
           });
}

void MlxrReport::send(const QString& part, const QString& note)
{
    QStringList args{ "send", "crash", "--part", part, "--note-file", "/dev/stdin" };
    // what See What's Sent showed, when the note is still the one it showed
    if (m_Previewed && m_PreviewedPart == part && m_PreviewedNote == note) args << "--previewed";
    runCli(args, note, [this](int code, const QString&, const QString& err) {
        m_Previewed = false;
        qInfo() << "MLXR_LAUNCHER_REPORT: send" << (code == 0 ? "ok" : "failed");
        emit finished(code == 0, code == 0 ? tr("Report sent") : tr("Report not sent") + (err.isEmpty() ? "" : ": " + err));
    });
}

void MlxrReport::save(const QString& part, const QString& note)
{
    runCli({ "save", "crash", "--part", part, "--note-file", "/dev/stdin" }, note,
           [this](int code, const QString& out, const QString& err) {
               QString path = out.trimmed();
               if (path.startsWith("wrote ")) path = path.mid(6);
               emit finished(code == 0, code == 0 ? tr("Report saved") + "\n" + path
                                                  : tr("Report not saved") + (err.isEmpty() ? "" : ": " + err));
           });
}

void MlxrReport::dismiss(const QString& part)
{
    m_Previewed = false;
    runCli({ "discard", part }, QString(), [](int, const QString&, const QString&) {});
}
