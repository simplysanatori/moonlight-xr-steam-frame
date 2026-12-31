// Moonlight XR Native launcher: the hand-off to the native OpenXR client. GPLv3.
// See mlxrhandoff.h and docs/dev/reports/launcher.md.
#include "mlxrhandoff.h"

#include "backend/identitymanager.h"
#include "backend/nvcomputer.h"
#include "backend/nvapp.h"
#include "settings/streamingpreferences.h"
#include "streaming/session.h"
#include "streaming/uihooks.h"
#include "streaming/mlxrprefs.h"
#include "streaming/mlxrpreflight.h"
#include "streaming/mlxronstart.h"
#include "streaming/mlxrupdate.h"
#include "streaming/mlxrstreamtest.h"
#include "streaming/mlxrreport.h"   // lane sentry-reports
#include "streaming/mlxrlibrary.h"
#include "streaming/clipseal.h"   // lane clipseal: copied from backend/ by launcher/build.sh
#include "backend/computermanager.h"
#include "backend/nvhttp.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJSValue>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>
#include <QPlatformSurfaceEvent>
#include <QPointer>
#include <atomic>
#include <functional>
#include <memory>
#include <QProcess>
#include <QDesktopServices>
#include <QStandardPaths>
#include <QUrl>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlEngine>
#include <QQuickWindow>
#include <QTimer>
#include <QProcessEnvironment>
#include <QReadLocker>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QSslCertificate>
#include <QTextStream>

#include <signal.h>
#include <unistd.h>
#include <sys/prctl.h>

namespace MlxrHandoff {

static const char* const kFlatpakConf =
    ".var/app/com.moonlight_stream.Moonlight/config/Moonlight Game Streaming Project/Moonlight.conf";

static bool envSet(const char* name)
{
    return !qEnvironmentVariableIsEmpty(name);
}

QString nativeConfigDir()
{
    QString d = qEnvironmentVariable("MLXR_CONFIG_DIR");
    if (d.isEmpty()) {
        d = QDir::homePath() + "/.config/moonlight-xr";
    }
    return d;
}

QString clientPath()
{
    QString p = qEnvironmentVariable("MLXR_NATIVE_CLIENT");
    if (p.isEmpty()) {
        p = QCoreApplication::applicationDirPath() + "/moonlight-xr";
    }
    QFileInfo fi(p);
    if (fi.isFile() && fi.isExecutable()) {
        return fi.absoluteFilePath();
    }
    return QString();
}

bool enabled()
{
    if (qEnvironmentVariable("MLXR_HANDOFF") == "0") {
        return false;
    }
    if (envSet("MLXR_LAUNCHER_DRYRUN")) {
        return true;
    }
    return !clientPath().isEmpty();
}

static QString shellQuote(const QString& s)
{
    if (!s.isEmpty() && QRegularExpression("^[A-Za-z0-9_@%+=:,./-]+$").match(s).hasMatch()) {
        return s;
    }
    QString q = s;
    q.replace("'", "'\\''");
    return "'" + q + "'";
}

QString commandLine(const Plan& plan)
{
    QStringList parts;
    parts << shellQuote(plan.program);
    for (const QString& a : plan.arguments) {
        parts << shellQuote(a);
    }
    return parts.join(' ');
}

int steamVrRateFor(int fps, bool match, bool customRate)
{
    if (match || customRate) {
        return 0;
    }
    return fps == 72 || fps == 90 || fps == 120 || fps == 144 ? fps : 0;
}

// Native (lane refresh): SteamVR runs each app at the one rate its per-app setting names, and the
// OpenXR runtime offers only that rate, so the VR client cannot ask for another. The rate picked
// on the Settings page is therefore written there first, as packaging/install.sh does.
// Native (lane rate-match): what a vrcmd call for hz needs, or false (logged with why, as from) when it
// cannot be made: no appid, a dry run, no vrcmd or no SteamVR running
static bool steamVrRateCall(int hz, const QString& from, QString* vrcmd, QStringList* args, QProcessEnvironment* env)
{
    if (hz <= 0) {
        return false;
    }
    bool idOk = false;
    const qulonglong appId = qEnvironmentVariable("SteamAppId").trimmed().toULongLong(&idOk);
    if (!idOk || appId == 0) {
        qInfo().noquote() << QString("SteamVR refresh rate%1: %2 Hz not set, the launcher was not started from its Steam "
                                     "shortcut (no SteamAppId); the stream follows the rate SteamVR reports").arg(from).arg(hz);
        return false;
    }
    const QString key = QString("steam.app.%1.preferredRefreshRate").arg(appId);
    *vrcmd = qEnvironmentVariable("MLXR_VRCMD");
    const bool own = vrcmd->isEmpty();
    if (own) {
        if (envSet("MLXR_LAUNCHER_DRYRUN")) {
            qInfo().noquote() << QString("SteamVR refresh rate%1: dry run, %2 would be set to %3 Hz").arg(from).arg(key).arg(hz);
            return false;
        }
        *vrcmd = "/opt/steamvr/bin/linuxarm64/vrcmd";
    }
    if (!QFileInfo(*vrcmd).isExecutable()) {
        qWarning().noquote() << QString("SteamVR refresh rate%1: %2 Hz not set, no vrcmd at %3; the stream follows the "
                                        "rate SteamVR reports").arg(from).arg(hz).arg(*vrcmd);
        return false;
    }
    *env = QProcessEnvironment::systemEnvironment();
    env->remove("LD_LIBRARY_PATH");
    if (own) {
        // vrcmd talks to the running SteamVR, which keeps steamvr.vrsettings (install.sh's check)
        QProcess pg;
        pg.setProcessEnvironment(*env);
        pg.start("pgrep", { "-x", "vrserver" });
        if (!pg.waitForFinished(3000) || pg.exitStatus() != QProcess::NormalExit || pg.exitCode() != 0) {
            qWarning().noquote() << QString("SteamVR refresh rate%1: %2 Hz not set, SteamVR is not running; the stream "
                                            "follows the rate SteamVR reports").arg(from).arg(hz);
            return false;
        }
    }
    *args = QStringList { "--set-settings-int", key, QString::number(hz) };
    return true;
}

// The rate this launcher run wrote last, or is writing in the background
static int s_rateWritten = 0;
static QPointer<QProcess> s_rateWriter;   // the one in the background

// After a profile's stream SteamVR keeps the profile's rate, so the same profile again needs no change right before the VR
// session. "<the app's own> <the profile's>" is kept here in the settings until a stream without a rate of its own needs the
// app's own one. Any later write of the rate settles it.
static QString rateBackKey()
{
    return "mlxr/rate_back_" + qEnvironmentVariable("SteamAppId").trimmed();
}

bool setSteamVrRefreshRate(int hz)
{
    QString vrcmd;
    QStringList args;
    QProcessEnvironment env;
    if (!steamVrRateCall(hz, QString(), &vrcmd, &args, &env)) {
        return false;
    }
    if (s_rateWriter) {
        s_rateWriter->waitForFinished(5000);   // this one is the last to write
    }
    QProcess p;
    p.setProcessEnvironment(env);
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(vrcmd, args);
    if (!p.waitForStarted(3000)) {
        qWarning().noquote() << QString("SteamVR refresh rate: %1 Hz not set, vrcmd did not start (%2); the stream "
                                        "follows the rate SteamVR reports").arg(hz).arg(p.errorString());
        return false;
    }
    if (!p.waitForFinished(5000)) {
        p.kill();
        p.waitForFinished(1000);
        qWarning().noquote() << QString("SteamVR refresh rate: %1 Hz not set, vrcmd did not finish in 5 s; the stream "
                                        "follows the rate SteamVR reports").arg(hz);
        return false;
    }
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
        qWarning().noquote() << QString("SteamVR refresh rate: %1 Hz not set, vrcmd failed (exit %2): %3; the stream "
                                        "follows the rate SteamVR reports")
                                    .arg(hz).arg(p.exitCode()).arg(QString::fromUtf8(p.readAll()).simplified().left(200));
        return false;
    }
    s_rateWritten = hz;
    QSettings().remove(rateBackKey());
    qInfo().noquote() << QString("SteamVR refresh rate: %1 set to %2 Hz (vrcmd), the headset's rate for this app "
                                 "from its next VR session").arg(args.value(1)).arg(hz);
    return true;
}

// 0 when the app has none in steamvr.vrsettings, -1 when the file cannot be read
static int steamVrRateNow()
{
    QString path = qEnvironmentVariable("MLXR_VRSETTINGS");
    if (path.isEmpty()) {
        path = QDir::homePath() + "/.config/openvr/config/steamvr.vrsettings";
    }
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        return -1;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject()) {
        return -1;
    }
    return qMax(0, qRound(doc.object().value("steam.app." + qEnvironmentVariable("SteamAppId").trimmed()).toObject()
                              .value("preferredRefreshRate").toDouble()));
}

int steamVrOwnRate()
{
    const QStringList kept = QSettings().value(rateBackKey()).toString().split(' ');
    const int now = steamVrRateNow();
    return now > 0 && now == kept.value(1).toInt() ? kept.value(0).toInt() : now;
}

static void setProfileRate(int hz, int page)
{
    // The page's own; else what SteamVR has for the app, or with none there the 90 packaging/install.sh gives it
    const int own = steamVrOwnRate();
    const int back = page > 0 ? page : own < 0 ? 0 : own == 0 ? 90 : own;
    if (setSteamVrRefreshRate(hz) && back > 0 && back != hz) {
        QSettings s;
        s.setValue(rateBackKey(), QString("%1 %2").arg(back).arg(hz));
        s.sync();   // also for the next launcher, when this one is killed
    }
}

// Before a stream that leaves SteamVR's rate alone: the app's own, if a profile's is still there
static void steamVrRateBack()
{
    const int back = QSettings().value(rateBackKey()).toString().section(' ', 0, 0).toInt();
    if (back <= 0) {
        return;
    }
    const int own = steamVrOwnRate();
    if (own > 0 && own != back) {
        qInfo().noquote() << QString("SteamVR refresh rate: %1 Hz was picked there since a profile's stream, left as it is").arg(own);
        QSettings().remove(rateBackKey());
        return;
    }
    setSteamVrRefreshRate(back);
}

void setSteamVrRefreshRateEarly(int hz, const QString& why)
{
    // Once a rate per launcher run: the hand-off writes it again anyway
    if (hz <= 0 || hz == s_rateWritten) {
        return;
    }
    QString vrcmd;
    QStringList args;
    QProcessEnvironment env;
    const QString from = QString(" (%1)").arg(why);
    if (!steamVrRateCall(hz, from, &vrcmd, &args, &env)) {
        return;
    }
    s_rateWritten = hz;
    QProcess* p = new QProcess(QCoreApplication::instance());
    s_rateWriter = p;
    p->setProcessEnvironment(env);
    p->setProcessChannelMode(QProcess::MergedChannels);
    QObject::connect(p, &QProcess::finished, p, [p, hz, from, args](int code, QProcess::ExitStatus status) {
        if (status == QProcess::NormalExit && code == 0) {
            qInfo().noquote() << QString("SteamVR refresh rate%1: %2 set to %3 Hz (vrcmd), ahead of the next stream")
                                     .arg(from).arg(args.value(1)).arg(hz);
            QSettings().remove(rateBackKey());
        }
        else {
            s_rateWritten = 0;
            qWarning().noquote() << QString("SteamVR refresh rate%1: %2 Hz not set, vrcmd failed (exit %3): %4; the "
                                            "stream start sets it again")
                                        .arg(from).arg(hz).arg(code)
                                        .arg(QString::fromUtf8(p->readAll()).simplified().left(200));
        }
        p->deleteLater();
    });
    QObject::connect(p, &QProcess::errorOccurred, p, [p, hz, from](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            s_rateWritten = 0;
            qWarning().noquote() << QString("SteamVR refresh rate%1: %2 Hz not set, vrcmd did not start (%3); the "
                                            "stream start sets it again").arg(from).arg(hz).arg(p->errorString());
            p->deleteLater();
        }
    });
    p->start(vrcmd, args);
}

// ---- Native (lane flatvr-140): flatvr.ini ------------------------------------------------------------

static QString flatVrPath()
{
    return nativeConfigDir() + "/flatvr.ini";
}

static QMap<QString, QString> flatVrRead()
{
    QMap<QString, QString> m;
    QFile f(flatVrPath());
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return m;
    }
    for (const QByteArray& raw : f.readAll().split('\n')) {
        const QString line = QString::fromUtf8(raw).trimmed();
        if (line.isEmpty() || line.startsWith('#') || line.startsWith(';') || line.startsWith('[')) continue;
        const int eq = line.indexOf('=');
        if (eq > 0) m.insert(line.left(eq).trimmed(), line.mid(eq + 1).trimmed());
    }
    return m;
}

QString flatVrStartMode()
{
    const QString v = flatVrRead().value("start_mode", "last");
    return v == "vr" || v == "flat" ? v : QString("last");
}

bool flatVrWindowOn()
{
    return flatVrRead().value("flat_window", "1") != "0";
}

// The same text the client writes (ui/flatvr_mode.c flatvr_prefs_format)
static bool flatVrWrite(const QString& mode, const QString& last, const QString& window)
{
    const QByteArray text = QString("# Moonlight XR for Frame: VR and the flat window (written by the headset and the flat window)\n"
                                    "# start_mode: last (Last Used), vr or flat. last_mode: where the last stream was. flat_window: 0\n"
                                    "# keeps every stream in VR, with no flat window.\n"
                                    "start_mode = %1\nlast_mode = %2\nflat_window = %3\n")
                                .arg(mode, last, window).toUtf8();
    QDir().mkpath(nativeConfigDir());
    QSaveFile f(flatVrPath());
    if (!f.open(QIODevice::WriteOnly) || f.write(text) != text.size() || !f.commit()) {
        qWarning().noquote() << "flat/VR: could not write" << flatVrPath();
        return false;
    }
    return true;
}

bool setFlatVrStartMode(const QString& mode)
{
    if (mode != "last" && mode != "vr" && mode != "flat") return false;
    QMap<QString, QString> m = flatVrRead();
    if (!flatVrWrite(mode, m.value("last_mode") == "flat" ? "flat" : "vr", m.value("flat_window", "1") == "0" ? "0" : "1")) {
        return false;
    }
    qInfo().noquote() << "Start streams in:" << mode;
    return true;
}

bool setFlatVrWindow(bool on)
{
    QMap<QString, QString> m = flatVrRead();
    if (!flatVrWrite(flatVrStartMode(), m.value("last_mode") == "flat" ? "flat" : "vr", on ? "1" : "0")) {
        return false;
    }
    qInfo().noquote() << "Flat window:" << (on ? "on" : "off");
    return true;
}

static QString s_nextStart;
static QElapsedTimer s_nextStartSet;

void setNextStart(const QString& mode)
{
    s_nextStart = mode == "vr" || mode == "flat" ? mode : QString();
    s_nextStartSet.start();
}

Plan makePlan(const NvComputer& c, const NvApp& app, const StreamingPreferences& p)
{
    MlxrStreamTest::get()->finishNow();   // before the check below asks the PC what runs there
    Plan plan;
    plan.program = clientPath();
    if (plan.program.isEmpty()) {
        plan.program = "moonlight-xr"; // dry runs without a client installed
    }
    plan.workingDir = QFileInfo(plan.program).absolutePath();

    QString uuid, pcName;
    NvAddress address;
    uint16_t httpsPort;
    QSslCertificate cert;
    {
        QReadLocker lock(&c.lock);
        uuid = c.uuid;
        pcName = c.name;
        address = c.activeAddress;
        httpsPort = c.activeHttpsPort;
        cert = c.serverCert;
    }
    plan.findApp = [address, httpsPort, cert, id = app.id, name = app.name](Plan* again) {
        const MlxrPreflight::App now = MlxrPreflight::findApp(address, httpsPort, cert, name);
        const int at = again->arguments.indexOf("--app") + 1;
        const bool moved = now.id != 0 && now.id != id && at > 0;
        qInfo().noquote() << "The PC has no app" << id << (moved ? QString("any more, its new id is %1").arg(now.id) : "and no other one of that name");
        if (moved) {
            again->arguments[at] = QString::number(now.id);
            again->extraEnv.insert("MLXR_APP_UUID", now.uuid);
        }
        return moved;
    };
    // Native (lane launcher-bundle, PLAN 6.4): the PC of the last stream, for the On start setting's "Last PC's Desktop"
    if (!pcName.isEmpty()) {
        QSettings().setValue("mlxr/last_pc", pcName);
    }
    // Native (lane wave4-launcher): the PC's or the app's settings profile, if it has one, is in force from here until
    // the Plan is gone (mlxrprofiles.h); everything below reads the settings in force
    if (&p == StreamingPreferences::get()) {
        plan.pageRefreshRate = steamVrRateFor(p.fps, MlxrPrefs::get()->matchHeadsetFps, MlxrPrefs::get()->refreshRate() > 0);
        plan.profile = MlxrProfiles::get()->beginLaunch(pcName, app.name);
        // Native (lane sbs-ipd): the VR client reads a tag such as [SBS] off the app's name, but not over a profile
        // on sbs or top-bottom
        if (plan.profile && plan.profile->has3dSource) {
            plan.extraEnv.insert("MLXR_3D_SOURCE_FROM", "profile");
        }
    }

    QStringList a;
    // The uuid is how the native client's hosts.ini names this PC (exportPairing wrote it)
    a << "--host" << uuid;
    a << "--app" << QString::number(app.id);
    // The headset shows 144 Hz at most (the VR client lowers it further to SteamVR's own rate).
    // Moonlight's flat settings can say more (Game Mode's gamescope reports the screen's rate),
    // which a Sunshine host would turn into a virtual display at that rate.
    // Native (lane refresh): the ceiling was 90.
    int fps = p.fps;
    if (fps > kMaxHeadsetFps) {
        qWarning() << "The FPS setting" << fps << "is above the headset's" << kMaxHeadsetFps
                   << "Hz: asking for" << kMaxHeadsetFps << "fps";
        fps = kMaxHeadsetFps;
    }
    a << "--mode" << QString("%1x%2x%3").arg(p.width).arg(p.height).arg(fps);
    if (p.bitrateKbps > 0) {
        // Native (lane flat-input): as set, up to 500 Mbps (only a figure typed into the config file can be more)
        if (p.bitrateKbps > kMaxBitrateKbps) {
            qWarning() << "The bitrate setting" << p.bitrateKbps << "kbps is above" << kMaxBitrateKbps << "kbps: asking for"
                       << kMaxBitrateKbps;
        }
        a << "--bitrate" << QString::number(qMin(p.bitrateKbps, kMaxBitrateKbps));
    }
    // The native client streams AV1, HEVC or H.264; AV1 and "auto" leave its own choice (AV1, HEVC, H.264 fallback)
    if (p.videoCodecConfig == StreamingPreferences::VCC_FORCE_H264) {
        a << "--h264";
    } else if (p.videoCodecConfig == StreamingPreferences::VCC_FORCE_HEVC) {
        a << "--hevc";
    }
    if (p.videoDecoderSelection == StreamingPreferences::VDS_FORCE_SOFTWARE) {
        a << "--sw-decode";
    }
    switch (p.audioConfig) {
    case StreamingPreferences::AC_51_SURROUND:
        a << "--audio" << "51";
        break;
    case StreamingPreferences::AC_71_SURROUND:
        a << "--audio" << "71";
        break;
    default:
        break; // stereo is the default
    }
    if (p.packetSize > 0) {
        a << "--packet-size" << QString::number(p.packetSize);
    }
    // Lane artemis-settings: the Artemis-style Settings page. Host settings (stock keys), then the
    // page's own (mlxrprefs.h); only what differs from the VR client's defaults is passed
    if (!p.gameOptimizations) {
        a << "--no-sops";
    }
    if (p.playAudioOnHost) {
        a << "--local-audio";
    }
    MlxrPrefs* prefs = MlxrPrefs::get();
    // Native (lane perapp-160): the names, so that the app's own look is in force before the PC answers
    if (prefs->vr().value("screen.per_app_look").toBool() && !pcName.isEmpty()) {
        plan.extraEnv.insert("MLXR_STREAM_PC", pcName);
        plan.extraEnv.insert("MLXR_STREAM_APP", app.name);
    }
    // Native (lane flat-input): the bitrate the stream asks for and where it came from, beside the VR client's own
    // "stream bitrate:" line. 500 to 500000 kbps everywhere; nothing here caps it at stock's 150000.
    {
        const QString from = plan.profile ? QString("settings profile \"%1\"").arg(plan.profile->profile)
                                          : QString("the Settings page's Video bitrate");
        QStringList rows;
        const struct { const char* name; int kbps; } paths[] = { { "Wi-Fi", prefs->bitrateWifi },
                                                                 { "Steam Frame Wireless Adapter", prefs->bitrateAdapter },
                                                                 { "wired network", prefs->bitrateWired },
                                                                 { "USB cable", prefs->bitrateUsb } };
        for (const auto& r : paths) {
            if (r.kbps > 0) {
                rows << QString("%1 kbps over %2").arg(r.kbps).arg(r.name);
            }
        }
        qInfo().noquote() << QString("hand-off bitrate: %1 from %2%3")
                                 .arg(p.bitrateKbps > 0 ? QString("--bitrate %1 kbps").arg(qMin(p.bitrateKbps, kMaxBitrateKbps))
                                                        : QString("no --bitrate (the VR client's config.ini or default)"))
                                 .arg(from)
                                 .arg(rows.isEmpty() ? QString() : QString("; the connection rows replace it: %1 (config.ini)")
                                                                       .arg(rows.join(", ")));
    }
    a << prefs->clientArgs();
    plan.clipboardSync = prefs->clipboardSync;
    // Native (lane refresh): a fixed display rate picked on the Settings page goes to SteamVR too
    plan.steamVrRefreshRate = steamVrRateFor(p.fps, prefs->matchHeadsetFps, prefs->refreshRate() > 0);
    // Native (lane wave4-launcher): ask the PC what it would say about this stream (mlxrpreflight.h)
    {
        const MlxrPreflight::Result pf = MlxrPreflight::check(c, app, p, *prefs);
        plan.hints = pf.hints;
        if (!pf.appUuid.isEmpty()) {
            plan.extraEnv.insert("MLXR_APP_UUID", pf.appUuid);
        }
        if (pf.enabled) {
            MlxrProfiles::get()->setLastCheck(pf.hints, pf.reached);
        }
    }
    // The network path (Auto, Wi-Fi, Steam Frame Wireless Adapter, USB cable): the flat launcher's setting
    // "networkPath", auto|home|adapter|usb. An unknown value is left to the VR client's own config.ini.
    // Native (lane wave4-launcher): with a settings profile in force its network path is the one in memory
    {
        const QString np = (plan.profile ? prefs->networkPath : QSettings().value("networkPath", "auto").toString())
                               .trimmed().toLower();
        if (np == "auto" || np == "home" || np == "adapter" || np == "usb") {
            a << "--network" << np;
        }
    }
    a << "--exit-to-caller";
    // Native (lane flatvr-140): VR and the flat window, unless flatvr.ini turns the flat window off (or a test)
    if (flatVrWindowOn() && qEnvironmentVariable("MLXR_LAUNCHER_FLAT_VR") != "0") {
        a << "--flat-vr" << "--mode-stdin";
        plan.flatVr = true;
        // The app tile's Launch in VR / Launch in Flat, for this stream only
        if (!s_nextStart.isEmpty() && s_nextStartSet.isValid() && s_nextStartSet.elapsed() < 120000) {
            a << "--start" << s_nextStart;
        }
        // Native (1.6.0): else where the profile's streams open
        else if (plan.profile && !plan.profile->startIn.isEmpty()) {
            a << "--start-profile" << plan.profile->startIn;
        }
    }
    s_nextStart.clear();
    // Debugging and tests: extra flags for the client, e.g. "--seconds 30"
    const QString extra = qEnvironmentVariable("MLXR_LAUNCHER_EXTRA_ARGS");
    if (!extra.isEmpty()) {
        a << QProcess::splitCommand(extra);
    }
    plan.arguments = a;
    return plan;
}

// ---- pairing --------------------------------------------------------------------

static bool writeAtomic(const QString& path, const QByteArray& data, QFile::Permissions perms, QString* error)
{
    QSaveFile f(path);
    f.setDirectWriteFallback(false);
    if (!f.open(QIODevice::WriteOnly)) {
        *error = QObject::tr("Cannot write %1: %2").arg(path, f.errorString());
        return false;
    }
    // Native (lane clipseal): the mode before the data, on the temporary file, so it never sits at the umask's
    f.setPermissions(perms);
    f.write(data);
    if (!f.commit()) {
        *error = QObject::tr("Cannot write %1: %2").arg(path, f.errorString());
        return false;
    }
    QFile::setPermissions(path, perms);
    return true;
}

static QString safeName(const QString& uuid)
{
    QString s = uuid;
    s.replace(QRegularExpression("[^A-Za-z0-9_-]"), "_");
    return s.isEmpty() ? QString("host") : s;
}

// Native (lane flat-input): one form for an address: an IPv4-mapped one (::ffff:127.0.0.1) as plain IPv4, localhost as
// 127.0.0.1
static QString plainAddress(const QString& a)
{
    const QString t = a.trimmed();
    if (t.compare("localhost", Qt::CaseInsensitive) == 0) {
        return QStringLiteral("127.0.0.1");
    }
    static const QRegularExpression mapped("^::ffff:(\\d{1,3}\\.\\d{1,3}\\.\\d{1,3}\\.\\d{1,3})$",
                                           QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = mapped.match(t);
    return m.hasMatch() ? m.captured(1) : t;
}

static bool isLoopback(const QString& a)
{
    const QString p = plainAddress(a);
    return p.startsWith("127.") || p == "::1";
}

struct HostRecord {
    QString uuid;
    QList<QPair<QString, QString>> fields;
};

static QList<HostRecord> readHosts(const QString& path)
{
    QList<HostRecord> out;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return out;
    }
    HostRecord* cur = nullptr;
    while (!f.atEnd()) {
        QString line = QString::fromUtf8(f.readLine()).trimmed();
        if (line.isEmpty() || line[0] == '#' || line[0] == ';') {
            continue;
        }
        if (line.startsWith('[')) {
            int e = line.indexOf(']');
            out.append(HostRecord());
            cur = &out.last();
            cur->uuid = line.mid(1, e > 0 ? e - 1 : -1);
        }
        else if (cur) {
            int eq = line.indexOf('=');
            if (eq > 0) {
                cur->fields.append({ line.left(eq).trimmed(), line.mid(eq + 1).trimmed() });
            }
        }
    }
    return out;
}

static QString oneLine(QString s)
{
    s.replace('\n', ' ').replace('\r', ' ');
    return s;
}

bool exportPairing(const NvComputer& c, QString* error)
{
    const QString dir = nativeConfigDir();
    if (!QDir().mkpath(dir)) {
        *error = QObject::tr("Cannot create %1").arg(dir);
        return false;
    }
    QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);

    // ---- the client identity: the host pinned THIS certificate when the PC was paired here ----
    IdentityManager* im = IdentityManager::get();
    QByteArray cert = im->getCertificate();
    QByteArray key = im->getPrivateKey();
    QString uid = im->getUniqueId().trimmed().toLower();
    if (cert.isEmpty() || key.isEmpty()) {
        *error = QObject::tr("The launcher has no client identity to share with the VR client");
        return false;
    }
    if (!cert.endsWith('\n')) cert += '\n';
    if (!key.endsWith('\n')) key += '\n';
    const QString pemPath = dir + "/client.pem", keyPath = dir + "/client.key", uidPath = dir + "/uniqueid";
    QFile oldPem(pemPath);
    bool same = false;
    if (oldPem.open(QIODevice::ReadOnly)) {
        same = oldPem.readAll().trimmed() == cert.trimmed();
        oldPem.close();
    }
    if (!same) {
        if (QFileInfo::exists(pemPath)) {
            // A different identity was there (hosts paired with it stay on it): keep it
            const QString stamp = QDateTime::currentDateTime().toString("yyyyMMddHHmmss");
            QFile::copy(pemPath, pemPath + ".bak-" + stamp);
            QFile::copy(keyPath, keyPath + ".bak-" + stamp);
            qWarning() << "Replacing the VR client identity in" << dir << "(old one kept as *.bak-" + stamp + ")";
        }
        if (!writeAtomic(keyPath, key, QFile::ReadOwner | QFile::WriteOwner, error) ||
            !writeAtomic(pemPath, cert, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther, error)) {
            return false;
        }
    }
    {
        QFile u(uidPath);
        QByteArray want = uid.rightJustified(16, '0').toLatin1() + "\n";
        if (!uid.isEmpty() && (!u.open(QIODevice::ReadOnly) || u.readAll() != want)) {
            u.close();
            if (!writeAtomic(uidPath, want, QFile::ReadOwner | QFile::WriteOwner, error)) {
                return false;
            }
        }
    }

    // ---- the host ----
    QString uuid, name, mac;
    QStringList addrs; // preference order: the address that answers now, then the saved ones
    QStringList loopbacks; // Native (lane flat-input): local port forwards (127.x, ::1), kept and put last
    uint16_t loopbackPort = 0;
    QByteArray srvPem;
    int httpPort = 47989, httpsPort = 47984;
    {
        QReadLocker lock(&c.lock);
        uuid = c.uuid;
        name = c.name;
        if (c.macAddress.size() == 6 && c.macAddress != QByteArray(6, '\0')) {
            QStringList m;
            for (uchar b : c.macAddress) {
                m << QString("%1").arg(b, 2, 16, QChar('0'));
            }
            mac = m.join(':');
        }
        const NvAddress order[] = { c.activeAddress, c.manualAddress, c.localAddress, c.remoteAddress, c.ipv6Address };
        bool first = true;
        for (const NvAddress& a : order) {
            const QString addr = a.isNull() ? QString() : plainAddress(a.address());
            // Native (lane flat-input): a loopback address (a port forward the user set up on the Frame, given as the
            // PC's manual address) is kept, after the others (below): the VR client takes it as a VPN path, used only
            // when the PC does not answer directly
            if (addr.isEmpty() || isLoopback(addr) || addrs.contains(addr)) {
                if (isLoopback(addr) && !loopbacks.contains(addr)) {
                    loopbacks << addr;
                    loopbackPort = loopbackPort ? loopbackPort : a.port();
                }
                continue;
            }
            if (first) {
                httpPort = a.port() ? a.port() : 47989;
                first = false;
            }
            addrs << addr;
        }
        if (first && loopbackPort) {
            httpPort = loopbackPort;   // a forward is the only way to the PC known: its port
        }
        if (c.activeHttpsPort) {
            httpsPort = c.activeHttpsPort;
        }
        if (!c.serverCert.isNull()) {
            srvPem = c.serverCert.toPem();
        }
    }
    if (uuid.isEmpty()) {
        *error = QObject::tr("This PC has no ID: It has not answered");
        return false;
    }
    if (srvPem.isEmpty()) {
        *error = QObject::tr("%1 is not paired: Pair it first").arg(name);
        return false;
    }
    if (!srvPem.endsWith('\n')) srvPem += '\n';
    QDir().mkpath(dir + "/servercerts");
    QFile::setPermissions(dir + "/servercerts", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    const QString rel = "servercerts/" + safeName(uuid) + ".pem";
    if (!writeAtomic(dir + "/" + rel, srvPem, QFile::ReadOwner | QFile::WriteOwner | QFile::ReadGroup | QFile::ReadOther,
                     error)) {
        return false;
    }

    QList<HostRecord> all = readHosts(dir + "/hosts.ini");
    // Keep the addresses this PC was known by before: the launcher knows only some of them at a time
    // (mDNS finds one, the other link may be asleep), and the VR client chooses the network path
    // (Wi-Fi or the Steam Frame Wireless Adapter) among all of them
    for (const HostRecord& h : all) {
        if (h.uuid.compare(uuid, Qt::CaseInsensitive) != 0) {
            continue;
        }
        for (const auto& kv : h.fields) {
            if (kv.first != "address" && kv.first != "extra_addresses") {
                continue;
            }
            for (const QString& old : kv.second.split(',', Qt::SkipEmptyParts)) {
                const QString o = plainAddress(old);
                if (isLoopback(o)) {
                    if (!loopbacks.contains(o)) {
                        loopbacks << o;
                    }
                }
                else if (!o.isEmpty() && !addrs.contains(o) && addrs.size() < 8) {
                    addrs << o;
                }
            }
        }
    }
    // Native (lane flat-input): the loopback forwards last, never the first address, at most two
    for (const QString& l : loopbacks.mid(0, 2)) {
        if (addrs.size() < 10) {
            addrs << l;
        }
    }

    HostRecord rec;
    rec.uuid = oneLine(uuid).replace(']', '_');
    rec.fields.append({ "name", oneLine(name) });
    if (!addrs.isEmpty()) {
        rec.fields.append({ "address", addrs.first() });
        if (addrs.size() > 1) {
            rec.fields.append({ "extra_addresses", addrs.mid(1).join(',') });
        }
    }
    if (!mac.isEmpty()) {
        rec.fields.append({ "mac", mac });
    }
    rec.fields.append({ "http_port", QString::number(httpPort) });
    rec.fields.append({ "https_port", QString::number(httpsPort) });
    rec.fields.append({ "cert", rel });

    bool replaced = false;
    for (HostRecord& h : all) {
        if (h.uuid.compare(rec.uuid, Qt::CaseInsensitive) == 0) {
            h = rec;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        all.append(rec);
    }
    QByteArray out = "# Moonlight XR hosts. Pinned server certificates live in servercerts/.\n";
    for (const HostRecord& h : all) {
        out += "\n[" + h.uuid.toUtf8() + "]\n";
        for (const auto& kv : h.fields) {
            out += kv.first.toUtf8() + " = " + kv.second.toUtf8() + "\n";
        }
    }
    if (!writeAtomic(dir + "/hosts.ini", out, QFile::ReadOwner | QFile::WriteOwner, error)) {
        return false;
    }
    qInfo() << "Shared" << name << "(" << uuid << ") with the VR client in" << dir
            << "; address" << (addrs.isEmpty() ? QString("-") : addrs.first());
    return true;
}

// ---- running the client -----------------------------------------------------------

static QString consoleLogPath()
{
    QString d = qEnvironmentVariable("MLXR_LOG_DIR");
    if (d.isEmpty()) {
        d = QDir::homePath() + "/Games/MoonlightXRNative";
    }
    QDir().mkpath(d);
    return d + "/moonlight-console.log";
}

static QString lastErrorLine(const QByteArray& tail)
{
    const QList<QByteArray> lines = tail.split('\n');
    for (int i = lines.size() - 1; i >= 0; i--) {
        int at = lines[i].indexOf("MLXR_ERROR: ");
        if (at >= 0) {
            return QString::fromUtf8(lines[i].mid(at + 12)).trimmed();
        }
    }
    return QString();
}

// In the headset (Game Mode under SteamVR), SteamVR shows this window as the game's flat screen
// in its dashboard, and closes the dashboard when the VR client's session starts; nothing opens
// it again when the client exits, so the headset would show nothing. Ask Steam to put the flat
// screen back up (Steam's own call, through its local debugging port, mlxr-frame-tools cef).
static bool inGameMode()
{
    return qEnvironmentVariable("XDG_CURRENT_DESKTOP") == "gamescope";
}

// The helper (mlxr-frame-tools, next to this binary; its cef mode), or empty when Steam cannot be asked:
// not Game Mode, not started from the Steam shortcut, no helper. MLXR_STEAM_CEF: another one (tests).
static QString steamCefHelper()
{
    bool idOk = false;
    const qulonglong id = qEnvironmentVariable("SteamAppId").trimmed().toULongLong(&idOk);
    QString cef = qEnvironmentVariable("MLXR_STEAM_CEF");
    if (cef.isEmpty()) {
        cef = QCoreApplication::applicationDirPath() + "/mlxr-frame-tools";
    }
    return inGameMode() && idOk && id != 0 && QFileInfo::exists(cef) ? cef : QString();
}

// Native (1.4.0, flat window): MLXR_FLAT_SET_RES=1, off by default until the headset probe says Steam takes any size.
// Steam's game resolution for this app (the size gamescope gives the app's X screen, which the client's flat window
// fills) is set to the stream's size before the client starts, and back to 1920x1080 (what install.sh sets, the size
// this launcher's own window wants) after it. Its own short process, waited for (5 s at the most): not one of the
// flat screen requests that a new stream cancels.
static void flatStreamResolution(const QStringList& arguments, bool flatVr, bool restore)
{
    if (!flatVr || qEnvironmentVariable("MLXR_FLAT_SET_RES") != "1") {
        return;
    }
    const QString tools = steamCefHelper();
    if (tools.isEmpty()) {
        qInfo() << "Flat window: Steam's game resolution not set (MLXR_FLAT_SET_RES=1, but not Game Mode or no SteamAppId)";
        return;
    }
    QString size = "1920x1080";
    if (!restore) {
        const int i = arguments.indexOf("--mode");
        const QStringList m = i >= 0 ? arguments.value(i + 1).split('x') : QStringList();
        if (m.size() < 2 || m[0].toInt() <= 0 || m[1].toInt() <= 0) {
            qInfo() << "Flat window: Steam's game resolution not set (no --mode for the stream's size)";
            return;
        }
        size = QString("%1x%2").arg(m[0].toInt()).arg(m[1].toInt());
    }
    const QString appId = qEnvironmentVariable("SteamAppId").trimmed();
    QProcess p;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove("LD_LIBRARY_PATH");
    env.remove("LD_PRELOAD");
    p.setProcessEnvironment(env);
    p.setProcessChannelMode(QProcess::MergedChannels);
    p.start(tools, { "cef", QString("SteamClient.Apps.SetAppResolutionOverride(%1,'%2')").arg(appId, size) });
    const bool done = p.waitForFinished(5000);
    if (!done) {
        p.kill();
        p.waitForFinished(1000);
    }
    qInfo().noquote() << QString("Flat window: Steam's game resolution for %1 %2 %3 (MLXR_FLAT_SET_RES=1): %4 %5")
                             .arg(appId, restore ? "back to" : "set to", size,
                                  !done ? "no answer in 5 s" : p.exitCode() == 0 ? "done" : "failed",
                                  QString::fromUtf8(p.readAll()).trimmed());
}

// Requests for the flat screen belong to one return from a stream: a stream that starts ends them,
// so nothing opens the dashboard over it. s_flatReturn counts those ends; s_flatHelpers still run.
static int s_flatReturn = 0;
// The headset was off when the last client ended (its MLXR_HEADSET_OFF line)
static std::atomic<bool> s_headsetOff{false};
static QList<QPointer<QProcess>> s_flatHelpers;
// Native (lane flatvr-140): the last client ended in its flat window, docked in SteamVR's theater: this window comes
// back there by itself, and the dashboard is not opened over it (Azahar for Frame: never ShowDashboard in flat)
static bool s_endedInTheater = false;
// The window is still faded after a stream: SteamVR's Now Playing page is asked for first (fadeFlatWindow)
static bool s_pageFirst = false;

static void cancelFlatRequests(const QString& why)
{
    s_flatReturn++;
    s_pageFirst = false;
    int stopped = 0;
    for (const QPointer<QProcess>& p : std::as_const(s_flatHelpers)) {
        if (!p) {
            continue;
        }
        p->disconnect();
        // Its whole process group: the helper's vrcmd ends with it. Nothing waits for them here.
        const qint64 pid = p->processId();
        if (pid > 1) {
            ::kill(-(pid_t)pid, SIGKILL);
            stopped++;
        }
        p->kill();
        if (p->state() == QProcess::NotRunning) {
            p->deleteLater();
        }
        else {
            QObject::connect(p, &QProcess::finished, p, &QObject::deleteLater);
        }
    }
    s_flatHelpers.clear();
    if (stopped) {
        qInfo().noquote() << QString("%1: stopped %2 request(s) for the flat screen").arg(why).arg(stopped);
    }
}

// Runs the helper in the background. line gets each line it prints, done its exit code (-1: crashed
// or not started) and the last line; neither is called once the request was cancelled.
static void runSteamCef(const QString& cef, const QStringList& args, const std::function<void(const QString&)>& line,
                        const std::function<void(int, const QString&)>& done)
{
    static bool s_quitWatched = false;
    if (!s_quitWatched) {
        s_quitWatched = true;
        QObject::connect(qApp, &QCoreApplication::aboutToQuit, qApp, []() { cancelFlatRequests("the launcher quits"); });
    }
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove("LD_LIBRARY_PATH");
    env.remove("LD_PRELOAD"); // Steam's overlay library, which only complains in a helper
    QProcess* p = new QProcess(qApp);
    p->setProcessEnvironment(env);
    p->setProcessChannelMode(QProcess::MergedChannels);
    p->setChildProcessModifier([]() {
        ::setpgid(0, 0);
        prctl(PR_SET_PDEATHSIG, SIGKILL);
    });
    auto last = std::make_shared<QString>();
    auto takeLines = [p, line, last](bool rest) {
        while (p->canReadLine() || (rest && p->bytesAvailable() > 0)) {
            const QString l = QString::fromUtf8(p->readLine()).trimmed();
            if (!l.isEmpty()) {
                *last = l;
                if (line) line(l);
            }
        }
    };
    QObject::connect(p, &QProcess::readyRead, p, [takeLines]() { takeLines(false); });
    QObject::connect(p, &QProcess::finished, p, [p, takeLines, last, done](int code, QProcess::ExitStatus status) {
        takeLines(true);
        s_flatHelpers.removeAll(QPointer<QProcess>(p));
        p->deleteLater();
        done(status == QProcess::NormalExit ? code : -1, *last);
    });
    QObject::connect(p, &QProcess::errorOccurred, p, [p, done](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            s_flatHelpers.removeAll(QPointer<QProcess>(p));
            p->deleteLater();
            done(-1, p->errorString());
        }
    });
    s_flatHelpers.append(QPointer<QProcess>(p));
    p->start(cef, QStringList { "cef" } + args);
}

// ---- 1.4.0 (Dev 5): the launcher steps aside while the client's flat window shows -----------------------
// Owner's run of Dev 4 (2026-12-03): a black flash about every 10 s, SteamVR's keyboard typing one key and the pad
// reaching nothing. gamescope gives the focus (keyboard included) to the newest mapped window of the app among those
// above opacity 0, and every flip moves the keyboard to the other surface (docs: ~/frame-build/research-flat). So while
// the client is in Flat every window of the launcher is unmapped, and nothing of it is shown, raised, activated or
// faded in until the client goes back to VR ("to-vr") or ends. In VR the window stays mapped at opacity 0 as before
// (mlxrhandoff.h, fadeFlatWindow: an unmapped launcher left gamescope with no keyboard surface, and a volume key then
// aborted it); in Flat the client's window is that surface. Every show, hide and opacity change of a launcher window is
// logged. MLXR_LAUNCHER_FLAT_ASIDE=0 leaves the launcher as Dev 4 had it.
static bool s_flatAside = false;     // the launcher's windows are unmapped for the client's flat window
static QPointer<QWindow> s_flatWindow;  // the hand-off's window (watchFlatWindow)

static QString windowName(QWindow* w)
{
    if (w == s_flatWindow || (!s_flatWindow && w == mainWindow())) {
        return "flat window";
    }
    return QString("launcher window \"%1\" (%2)").arg(w->title(), w->metaObject()->className());
}

// App-wide: logs every top-level window's show and hide, hooks its opacity changes, and in Flat undoes a show that
// did not come from the step back (a dialog, a stock handler): such a map would take gamescope's focus at once
class LauncherWindowLog : public QObject
{
public:
    using QObject::QObject;

    static void install()
    {
        static LauncherWindowLog* s_log = nullptr;
        if (!s_log) {
            s_log = new LauncherWindowLog(qApp);
            qApp->installEventFilter(s_log);
        }
    }

    static void watchOpacity(QWindow* w)
    {
        if (!w || w->property("mlxrOpacityLogged").toBool()) {
            return;
        }
        w->setProperty("mlxrOpacityLogged", true);
        QObject::connect(w, &QWindow::opacityChanged, w, [w](qreal o) {
            qInfo().noquote() << QString("%1: opacity %2%3").arg(windowName(w)).arg(o, 0, 'f', 2)
                                     .arg(s_flatAside ? " (unmapped: the client is in Flat)" : "");
        });
    }

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if ((e->type() == QEvent::Show || e->type() == QEvent::Hide) && o->isWindowType()) {
            QWindow* w = static_cast<QWindow*>(o);
            if (w->parent() == nullptr) {
                const bool show = e->type() == QEvent::Show;
                watchOpacity(w);
                qInfo().noquote() << QString("%1: %2, opacity %3%4").arg(windowName(w), show ? "mapped" : "unmapped")
                                         .arg(w->opacity(), 0, 'f', 2).arg(s_flatAside ? " (the client is in Flat)" : "");
                if (show && s_flatAside) {
                    qWarning().noquote() << windowName(w) + ": shown while the client is in Flat; unmapped again";
                    QPointer<QWindow> pw(w);
                    QTimer::singleShot(0, qApp, [pw]() {
                        if (pw && s_flatAside && pw->isVisible()) {
                            pw->setProperty("mlxrAside", true);
                            pw->setOpacity(0.0);
                            pw->setVisible(false);
                        }
                    });
                }
            }
        }
        return false;
    }
};

static bool flatAsideOn()
{
    return qEnvironmentVariable("MLXR_LAUNCHER_FLAT_ASIDE") != "0";
}

// The client's flat window shows: every visible launcher window to opacity 0 and unmapped
static void stepAsideForFlat(const QString& why)
{
    if (s_flatAside || !flatAsideOn()) {
        return;
    }
    LauncherWindowLog::install();
    QList<QWindow*> shown;
    for (QWindow* w : QGuiApplication::topLevelWindows()) {
        if (w->isVisible()) {
            shown << w;
        }
    }
    qInfo().noquote() << QString("flat/VR: the launcher steps aside for Flat (%1): %2 window(s) unmapped; none is shown, "
                                 "raised, activated or faded in until VR or the stream's end").arg(why).arg(shown.size());
    s_flatAside = true;
    for (QWindow* w : shown) {
        LauncherWindowLog::watchOpacity(w);
        w->setProperty("mlxrAsideOpacity", w->opacity());
        w->setProperty("mlxrAside", true);
        w->setOpacity(0.0);   // first, so it is never a focus candidate while it goes
        w->setVisible(false);
    }
}

// Back to what VR (or the end of the stream) has: mapped, at opacity 0 when it was faded for the stream, never raised
// or activated. keepHidden: a stream outside Game Mode, where the stock window is hidden while it runs.
static void stepBackFromFlat(const QString& why, bool keepHidden)
{
    if (!s_flatAside) {
        return;
    }
    s_flatAside = false;
    QList<QWindow*> aside;
    for (QWindow* w : QGuiApplication::topLevelWindows()) {
        if (w->property("mlxrAside").toBool()) {
            aside << w;
            w->setProperty("mlxrAside", QVariant());
        }
    }
    qInfo().noquote() << QString("flat/VR: the launcher steps back (%1): %2 window(s) mapped again%3").arg(why)
                             .arg(keepHidden ? 0 : aside.size())
                             .arg(keepHidden ? " (none: outside Game Mode the window stays hidden for the stream)" : "");
    if (keepHidden) {
        return;
    }
    for (QWindow* w : aside) {
        const bool faded = w->property("mlxrFaded").toBool();
        const QVariant was = w->property("mlxrAsideOpacity");
        w->setOpacity(faded ? 0.0 : was.isValid() ? was.toDouble() : 1.0);
        w->setVisible(true);   // never raised or activated
    }
}

// Moonlight XR Native (lane launcher-return): one request, logged with `when`; also used by the
// flat window watch below once the window has drawn again. "done" says Steam took the call, not that
// the window shows (ShowDashboard answers null either way): the check in the headset below says that.
static void askSteamForFlatScreen(const QString& when)
{
    const QString cef = steamCefHelper();
    if (cef.isEmpty()) {
        return;
    }
    if (s_endedInTheater) {
        qInfo().noquote() << "Flat screen" << when + ": the stream ended in the theater, the dashboard stays closed";
        return;
    }
    if (s_flatAside) {
        qInfo().noquote() << "Flat screen" << when + ": not asked, the client's flat window shows";
        return;
    }
    if (s_pageFirst) {
        qInfo().noquote() << "Flat screen" << when + ": not asked yet, the window is still faded";
        return;
    }
    const QString js = QString("SteamClient.OpenVR.VROverlay.ShowDashboard('valve.steam.desktopgame.%1')")
                           .arg(qEnvironmentVariable("SteamAppId").trimmed());
    runSteamCef(cef, { js }, nullptr, [when](int code, const QString& out) {
        qInfo().noquote() << "Asked Steam to show the flat screen again" << when + ":"
                          << (code == 0 ? "done" : "failed") << out;
    });
}

static void reopenFlatScreen()
{
    // Asked right away the dashboard opens before this window is back up and SteamVR shows
    // nothing in it; so again once the window has been shown and drawn (StreamSegue shows it as
    // soon as this returns; the flat window watch asks once more after its first frame)
    const int token = s_flatReturn;
    for (int ms : { 0, 1000, 2500 }) {
        QTimer::singleShot(ms, qApp, [ms, token]() {
            if (token == s_flatReturn) { // no stream has started meanwhile
                askSteamForFlatScreen(QString("after %1 ms").arg(ms));
            }
        });
    }
}

// ---- Lane launcher-return: the flat window around a hand-off ------------------------
// Owner's run 2026-10-11: after the in-VR Exit the flat window did not come back, although the
// stock handler ran and Steam was asked three times. Nothing in the old log said whether Qt had
// the window shown, exposed and drawn. This watch logs that, and in Game Mode shows the window
// again when it is not back (docs/dev/reports/launcher-return.md).
class FlatWindowWatch : public QObject
{
public:
    explicit FlatWindowWatch(QWindow* window)
        : QObject(window), m_window(window)
    {
        setObjectName("mlxrFlatWindowWatch");
        m_exposed = window->isExposed();
        window->installEventFilter(this);
        connect(window, &QWindow::visibleChanged, this, [this](bool visible) { onVisible(visible); });
        connect(window, &QWindow::activeChanged, this, [this]() {
            log(m_window->isActive() ? "flat window active (has the input focus)" : "flat window inactive");
        });
        if (QQuickWindow* q = qobject_cast<QQuickWindow*>(window)) {
            connect(q, &QQuickWindow::frameSwapped, this, [this]() { onFrame(); });
            connect(q, &QQuickWindow::sceneGraphInvalidated, this, [this]() { log("flat window scene graph released"); });
        }
        m_tick.setInterval(100);
        connect(&m_tick, &QTimer::timeout, this, [this]() { onTick(); });
        log("flat window watched from the hand-off on");
    }

    // A new hand-off: whatever a previous return still had pending must not touch this stream
    void handOff()
    {
        m_return++;
        m_returning = false;
        m_tick.stop();
        if (m_out) { // the fade for this stream comes next, where there is one
            m_out = false;
            m_window->setOpacity(1.0);
        }
        cancelFlatRequests("a stream starts");
    }

    void startReturn()
    {
        m_return++;
        m_returnClock.start();
        m_framesSinceReturn = 0;
        m_attempt = 0;
        m_headsetRuns = m_outRuns = 0;
        m_testMiss = qEnvironmentVariableIntValue("MLXR_LAUNCHER_TEST_RETURN_MISS");
        if (!m_window->isVisible()) {
            // quitAfter (the CLI's stream command): stock quits, or shows the error dialog, without showing it
            m_returning = false;
            log("flat window after the stream stays hidden (stock: the launcher quits after a CLI stream)");
            return;
        }
        m_returning = true;
        log("flat window after the stream");
        m_tickClock.start();
        m_tick.start();
        const int token = m_return;
        QTimer::singleShot(1000, this, [this, token]() { deadline(token, 1); });
        QTimer::singleShot(3000, this, [this, token]() { deadline(token, 2); });
        QTimer::singleShot(6000, this, [this, token]() { deadline(token, 3); });
        check();
    }

protected:
    bool eventFilter(QObject* o, QEvent* e) override
    {
        if (o == m_window) {
            if (e->type() == QEvent::Expose) {
                // QGuiApplication has set isExposed() before it delivers the event
                const bool exposed = m_window->isExposed();
                if (exposed != m_exposed) {
                    m_exposed = exposed;
                    log(exposed ? "flat window exposed" : "flat window no longer exposed");
                    check();
                }
            }
            else if (e->type() == QEvent::PlatformSurface) {
                const auto t = static_cast<QPlatformSurfaceEvent*>(e)->surfaceEventType();
                log(t == QPlatformSurfaceEvent::SurfaceCreated ? "flat window platform surface created"
                                                               : "flat window platform surface about to be destroyed");
            }
        }
        return false;
    }

private:
    QString state() const
    {
        QString s;
        QDebug(&s).nospace() << "visible " << m_window->isVisible() << ", exposed " << m_window->isExposed()
                             << ", active " << m_window->isActive() << ", " << m_window->visibility();
        return s;
    }

    // "<what>: visible true, exposed false, active false, QWindow::FullScreen"
    void log(const QString& what) const
    {
        qInfo().noquote() << what + ": " + state();
    }

    qint64 sinceReturn() const
    {
        return m_returnClock.isValid() ? m_returnClock.elapsed() : -1;
    }

    void onVisible(bool visible)
    {
        if (visible) {
            m_shownClock.start();
            m_framesSinceShow = 0;
            log("flat window shown");
        }
        else if (m_reshowing) {
            log("flat window hidden to show it again");
        }
        else if (m_returning) {
            // Nothing in the launcher hides it after the stream; if this shows up, something did
            log(QString("flat window hidden again %1 ms after the stream").arg(sinceReturn()));
        }
        else {
            log("flat window hidden");
        }
    }

    void onFrame()
    {
        if (m_framesSinceShow++ == 0 && m_shownClock.isValid()) {
            qInfo().noquote() << QString("flat window drew its first frame %1 ms after it was shown").arg(m_shownClock.elapsed());
        }
        m_framesSinceReturn++;
        check();
    }

    // Back = shown, exposed and drawn since the return (or since the last re-show)
    void check()
    {
        if (!m_returning || m_testMiss > 0 || !m_window->isVisible() || !m_window->isExposed() || m_framesSinceReturn == 0) {
            return;
        }
        m_returning = false;
        qInfo().noquote() << QString("flat window exposed after %1 ms and drawn%2").arg(sinceReturn())
                             .arg(m_attempt ? QString(" (shown again %1 time(s))").arg(m_attempt) : QString());
        // The three timed requests may all come before the window is back up; one more now that it is
        askSteamForFlatScreen("once the window had drawn");
        headsetChecks();
    }

    // ---- Is it really shown in the headset? What Qt knows (visible, exposed, drawn) ends at gamescope, and Steam
    // answers ShowDashboard whether or not there was a window to show: on 2026-11-18 all of that was fine and the
    // dashboard had an empty frame, with nothing in the log to say why. So SteamVR is asked what it has of the window
    // (mlxr-frame-tools cef --show, which also asks Steam for it and docks its frame again when the dashboard is open without
    // it). SteamVR puts the dashboard up itself 10 s after a stream's app has gone ("ShowDashboard on app exit" in its
    // log), so what it has before that is only written down (--look); the check is at 12 s, and once more 4 s after the
    // first when that did not find the window. Nothing runs on after them.
    void headsetChecks()
    {
        if (steamCefHelper().isEmpty() || qEnvironmentVariable("MLXR_LAUNCHER_FLAT_CHECK") == "0") {
            return;
        }
        for (int ms : { 1500, 6000 }) {
            if (ms < headsetTimes().first && ms >= sinceReturn()) {
                headsetAt(ms, [this]() { headsetLook(); });
            }
        }
        if (s_headsetOff) {
            qInfo().noquote() << "flat window in the headset: headset off when the stream ended, not checked";
            return;
        }
        if (s_endedInTheater) { // its --show would open the dashboard over the theater
            qInfo().noquote() << "flat window in the headset: the stream ended in the theater, not checked";
            return;
        }
        headsetAt(headsetTimes().first, [this]() { headsetCheck(); });
    }

    // When the check is, after the stream, and how long after it the second one (a test's own: MLXR_LAUNCHER_TEST_FLAT_MS=A,B)
    static QPair<int, int> headsetTimes()
    {
        const QStringList t = qEnvironmentVariable("MLXR_LAUNCHER_TEST_FLAT_MS").split(',');
        return t.size() == 2 ? qMakePair(t[0].toInt(), t[1].toInt()) : qMakePair(12000, 4000);
    }

    // ms after the stream (at once when that has passed), unless another stream has started
    void headsetAt(int ms, std::function<void()> then)
    {
        const int token = m_return;
        QTimer::singleShot(qMax(0, ms - int(sinceReturn())), this, [this, token, then]() {
            if (token == m_return) {
                then();
            }
        });
    }

    void headsetAsk(const QStringList& args, std::function<void(int, const QString&)> done)
    {
        const int token = m_return, stream = s_flatReturn;
        QPointer<QObject> self(this);
        runSteamCef(steamCefHelper(), args, [](const QString& l) {
            qInfo().noquote() << "flat window in the headset:" << l;
        }, [this, self, token, stream, done](int code, const QString& last) {
            if (self && token == m_return && stream == s_flatReturn) {
                done(code, last);
            }
        });
    }

    void headsetLook()
    {
        qInfo().noquote() << QString("flat window in the headset: a reading, %1 ms after the stream, before SteamVR's own "
                                     "dashboard timer").arg(sinceReturn());
        headsetAsk({ "--look", qEnvironmentVariable("SteamAppId").trimmed() }, [this](int code, const QString&) {
            if (code == 14) outAndBack();
        });
    }

    // Steam's overlay page of the app is up in this window's place, empty (fadeFlatWindow says how that comes). The
    // window out of SteamVR's sight and back is a new page to its dashboard, and that one is shown. Twice at the most
    void outAndBack()
    {
        if (m_out || m_outRuns >= 2 || !m_window->isVisible() || !fadesFlatWindow()) {
            return;
        }
        m_outRuns++;
        m_out = true;
        qInfo().noquote() << QString("flat window in the headset: Steam's empty overlay page is up in its place; out and back (%1)")
                                 .arg(m_outRuns);
        m_window->setOpacity(0.0);
        const int token = m_return;
        QTimer::singleShot(400, this, [this, token]() {
            if (token != m_return || !m_out) {
                return;
            }
            m_out = false;
            m_window->setOpacity(1.0);
            QTimer::singleShot(300, this, [this, token]() {
                if (token == m_return) {
                    askSteamForFlatScreen("once the window was back");
                }
            });
        });
    }

    void headsetCheck()
    {
        const int token = m_return, run = ++m_headsetRuns;
        m_headsetBusy = true;
        // The helper ends by itself well before this (its own limits); a vrcmd or a Steam that never answers may not
        QTimer::singleShot(60000, this, [this, token, run]() {
            if (token == m_return && run == m_headsetRuns && m_headsetBusy) {
                m_headsetBusy = false;
                cancelFlatRequests("flat window in the headset: no answer in 60 s, not known whether it shows");
            }
        });
        qInfo().noquote() << QString("flat window in the headset: check %1, %2 ms after the stream").arg(run).arg(sinceReturn());
        headsetAsk({ "--show", qEnvironmentVariable("SteamAppId").trimmed(), "4" }, [this](int code, const QString& last) {
            m_headsetBusy = false;
            headsetChecked(code, last);
        });
    }

    void headsetChecked(int code, const QString& last)
    {
        const QString after = QString("%1 ms after the stream, check %2").arg(sinceReturn()).arg(m_headsetRuns);
        const QString why = code == 10 ? QString("SteamVR has no frame for it") : code == 11 ? QString("asked for and docked again without effect")
                          : code == 13 ? QString("the dashboard is closed, left alone")
                          : code == 14 ? QString("Steam's overlay page is up in its place") : QString("exit %1: %2").arg(code).arg(last);
        if (code == 0) {
            qInfo().noquote() << QString("flat window in the headset: SHOWN (%1)").arg(after);
        }
        else if (m_headsetRuns == 1) {
            qInfo().noquote() << QString("flat window in the headset: not shown yet, looking once more in %1 ms (%2, %3)")
                                     .arg(headsetTimes().second).arg(why, after);
            if (code == 14) {
                outAndBack();
            }
            headsetAt(int(sinceReturn()) + headsetTimes().second, [this]() { headsetCheck(); });
        }
        else if (code == 10 || code == 11 || code == 14) {
            qWarning().noquote() << QString("flat window in the headset: NOT SHOWN, nothing more to try (%1, %2)").arg(why, after);
        }
        else if (code == 13) {
            qInfo().noquote() << QString("flat window in the headset: not shown, %1 (%2)").arg(why, after);
        }
        else {
            qWarning().noquote() << QString("flat window in the headset: not known whether it shows (%1; %2)").arg(why, after);
        }
    }

    void deadline(int token, int step)
    {
        if (token != m_return || !m_returning) {
            return;
        }
        const bool testing = m_testMiss > 0;
        if (testing) {
            m_testMiss--;
        }
        if (step == 3) {
            m_returning = false;
            log(QString("flat window still not exposed and drawn %1 ms after the stream (%2 frames); nothing more to try")
                    .arg(sinceReturn()).arg(m_framesSinceReturn));
            headsetChecks();
            return;
        }
        if (!inGameMode() && !qEnvironmentVariableIsSet("MLXR_LAUNCHER_TEST_RETURN_MISS")) {
            // On a desktop the window manager owns this; stock does nothing more either
            log(QString("flat window not exposed and drawn after %1 ms (%2 frames); not in Game Mode, left to the window manager")
                    .arg(sinceReturn()).arg(m_framesSinceReturn));
            return;
        }
        m_attempt++;
        log(QString("flat window not exposed, showing it again (%1 ms after the stream, %2 frames%3)")
                .arg(sinceReturn()).arg(m_framesSinceReturn).arg(testing ? ", test miss" : ""));
        reshow();
    }

    void reshow()
    {
        if (s_flatAside) {
            log("flat window not shown again: the client's flat window shows");
            return;
        }
        m_framesSinceReturn = 0;
        m_reshowing = true;
        m_window->setVisible(false);
        m_reshowing = false;
        m_window->setVisible(true);
        m_window->raise();
        m_window->requestActivate();
        // main.qml stops polling on the hide and starts it on the show only when active; the
        // app grid must refresh either way (as patch 0003 does after the stream)
        if (!m_window->property("pollingActive").toBool()) {
            if (QQmlEngine* engine = qmlEngine(m_window)) {
                if (ComputerManager* cm = engine->singletonInstance<ComputerManager*>("ComputerManager", "ComputerManager")) {
                    cm->startPolling();
                    m_window->setProperty("pollingActive", true);
                }
            }
        }
        check();
    }

    // A UI thread blocked (in a frame swap, say) draws nothing and runs no timers: the gap shows here
    void onTick()
    {
        const qint64 gap = m_tickClock.restart();
        if (gap > 1000) {
            qInfo().noquote() << QString("flat window: the UI thread did not run for %1 ms (%2 ms after the stream)").arg(gap).arg(sinceReturn());
        }
        if (sinceReturn() > 10000) {
            m_tick.stop();
        }
    }

    QWindow* m_window;
    bool m_exposed = false;
    bool m_returning = false;
    bool m_reshowing = false;
    int m_return = 0;
    int m_attempt = 0;
    int m_testMiss = 0;
    int m_headsetRuns = 0;      // checks in the headset since the return
    int m_outRuns = 0;          // outAndBack's since the return
    bool m_out = false;         // the window is out for it
    bool m_headsetBusy = false; // one of them is running
    int m_framesSinceShow = 0;
    int m_framesSinceReturn = 0;
    QElapsedTimer m_shownClock;
    QElapsedTimer m_returnClock;
    QElapsedTimer m_tickClock;
    QTimer m_tick;
};

static FlatWindowWatch* flatWindowWatchOf(QWindow* window)
{
    // (no Q_OBJECT here, so findChild<FlatWindowWatch*> is not available)
    QObject* o = window ? window->findChild<QObject*>("mlxrFlatWindowWatch", Qt::FindDirectChildrenOnly) : nullptr;
    return dynamic_cast<FlatWindowWatch*>(o);
}

QWindow* mainWindow()
{
    for (QWindow* w : QGuiApplication::topLevelWindows()) {
        if (qobject_cast<QQuickWindow*>(w)) {
            return w;
        }
    }
    return nullptr;
}

void watchFlatWindow(QWindow* window)
{
    if (!window) {
        return;
    }
    s_flatWindow = window;
    LauncherWindowLog::install();
    LauncherWindowLog::watchOpacity(window);
    FlatWindowWatch* w = flatWindowWatchOf(window);
    if (!w) {
        w = new FlatWindowWatch(window);
    }
    w->handOff();
}

void flatWindowReturn(QWindow* window)
{
    if (FlatWindowWatch* w = flatWindowWatchOf(window)) {
        w->startReturn();
    }
}

bool fadesFlatWindow()
{
    return inGameMode() && qEnvironmentVariable("MLXR_LAUNCHER_FADE_WINDOW") != "0";
}

static void setFaded(QWindow* window, bool out)
{
    window->setProperty("mlxrFaded", out);
    // On xcb this sets _NET_WM_WINDOW_OPACITY. gamescope rebuilds its list of windows to show and
    // focus every frame and skips those at opacity 0, so the overlay goes on the next frame.
    window->setOpacity(out ? 0.0 : 1.0);
    qInfo().noquote() << (out ? s_flatAside ? QString("flat window faded out for the stream (unmapped meanwhile: the client is in Flat)")
                                            : QString("flat window faded out for the stream (stays mapped, gamescope keeps a keyboard focus)")
                              : QString("flat window faded back in after the stream"));
}

// SteamVR's dashboard has one frame for this app, with a page for VR (Now Playing), one for this window and one for
// Steam's overlay. When the last one was opened during the stream (a keyboard Steam opens in VR does that, and so can
// the player), SteamVR drops the switch to this window's page as the window comes back: the frame then falls to
// Steam's empty page, and every later request for the window is lost (its page, 2026-12-30: SetPageOverride runs
// before the new page is in). With the frame on Now Playing first the switch goes through. The window stays faded for
// that long, 1.5 s at the most, whatever Steam says.
static void nowPlayingFirst(QWindow* window)
{
    if (s_pageFirst) {
        return;
    }
    s_pageFirst = true;
    const int token = s_flatReturn;
    QPointer<QWindow> w(window);
    auto back = [w, token]() {
        if (token != s_flatReturn || !s_pageFirst) {
            return;
        }
        s_pageFirst = false;
        if (w) {
            setFaded(w, false);
            askSteamForFlatScreen("as the window came back");
        }
    };
    QTimer::singleShot(1500, qApp, back);
    runSteamCef(steamCefHelper(), { "SteamClient.OpenVR.VROverlay.ShowDashboard('system.dashboard.nowplaying')" }, nullptr,
                [back](int code, const QString& out) {
        qInfo().noquote() << "Asked Steam for the Now Playing page before the window comes back:" << (code == 0 ? "done" : "failed") << out;
        QTimer::singleShot(200, qApp, back);
    });
}

void fadeFlatWindow(QWindow* window, bool out)
{
    if (!window || window->property("mlxrFaded").toBool() == out) {
        return;
    }
    if (out && QGuiApplication::platformName() != "xcb") {
        qWarning().noquote() << "the flat window fade needs X11 (Qt platform is"
                             << QGuiApplication::platformName() + "); the window will stay in front";
    }
    if (!out && s_flatAside) {
        // 1.4.0 (Dev 5): never above opacity 0 while the client's flat window shows (the step back does it)
        qInfo().noquote() << "flat window not faded back in: the client's flat window shows";
        return;
    }
    if (!out && !s_endedInTheater && window->isVisible() && !steamCefHelper().isEmpty()) {
        nowPlayingFirst(window);
        return;
    }
    setFaded(window, out);
}

// ---- Lane artemis-settings: Artemis's Smart Clipboard Sync with Apollo ------------------
// Apollo serves actions/clipboard only to a client that streams right now, so the VR client does the
// requests (app/main.c: after the stream is up, before it stops); the launcher owns the desktop
// clipboard and hands the text over in two files in the VR client's config dir (0600).
// Lane clipseal: the files are AES-256-GCM sealed (backend/clipseal.h) under a key made fresh for each
// stream. The key goes to the VR client on its stdin pipe, never to disk, the command line or the
// environment, and is wiped when the stream ends; nothing copied or pasted is written in the clear.
static QString clipboardFile(const char* name)
{
    return nativeConfigDir() + "/" + name;
}

static void wipe(QByteArray& b)
{
    if (!b.isEmpty()) OPENSSL_cleanse(b.data(), (size_t)b.size());
    b.clear();
}

static void clipboardRemoveFiles()
{
    QFile::remove(clipboardFile(MLXR_CLIPSEAL_TO_HOST_FILE));
    QFile::remove(clipboardFile(MLXR_CLIPSEAL_FROM_HOST_FILE));
    // the unencrypted hand-off of 1.2.0 and before
    QFile::remove(clipboardFile(MLXR_CLIPSEAL_LEGACY_TO_HOST_FILE));
    QFile::remove(clipboardFile(MLXR_CLIPSEAL_LEGACY_FROM_HOST_FILE));
}

static void clipboardBeforeStream(const uint8_t* key)
{
    QDir().mkpath(nativeConfigDir());
    clipboardRemoveFiles();
    QClipboard* cb = QGuiApplication::clipboard();
    // tests: MLXR_LAUNCHER_TEST_CLIPBOARD puts text on the clipboard first
    if (cb && qEnvironmentVariableIsSet("MLXR_LAUNCHER_TEST_CLIPBOARD")) {
        cb->setText(qEnvironmentVariable("MLXR_LAUNCHER_TEST_CLIPBOARD"));
    }
    QByteArray text = cb ? cb->text().toUtf8() : QByteArray();
    if (text.size() > (int)MLXR_CLIPSEAL_MAX_TEXT) {
        qWarning().noquote() << "MLXR_LAUNCHER_CLIPBOARD: the clipboard is larger than" << MLXR_CLIPSEAL_MAX_TEXT
                             << "bytes; not handed over";
        wipe(text);
        return;
    }
    QByteArray sealed(text.size() + MLXR_CLIPSEAL_OVERHEAD, '\0');
    size_t sealedLen = 0;
    const int n = text.size();
    const bool ok = mlxr_clipseal_seal(key, MLXR_CLIPSEAL_TO_HOST, text.constData(), (size_t)n,
                                       reinterpret_cast<uint8_t*>(sealed.data()), (size_t)sealed.size(), &sealedLen) == 0;
    wipe(text);
    QString error;
    if (!ok || !writeAtomic(clipboardFile(MLXR_CLIPSEAL_TO_HOST_FILE), sealed.left((int)sealedLen),
                            QFile::ReadOwner | QFile::WriteOwner, &error)) {
        qWarning().noquote() << "MLXR_LAUNCHER_CLIPBOARD: not handed over:" << (ok ? error : QString("sealing failed"));
        return;
    }
    qInfo().noquote() << "MLXR_LAUNCHER_CLIPBOARD: handing" << n << "bytes, sealed, to the VR client for the host";
}

static void clipboardAfterStream(const uint8_t* key)
{
    QFile::remove(clipboardFile(MLXR_CLIPSEAL_TO_HOST_FILE));
    QFile f(clipboardFile(MLXR_CLIPSEAL_FROM_HOST_FILE));
    QByteArray sealed;
    if (f.open(QIODevice::ReadOnly)) {
        sealed = f.read(MLXR_CLIPSEAL_MAX_TEXT + MLXR_CLIPSEAL_OVERHEAD + 1);
        f.close();
    }
    f.remove();
    if (sealed.isEmpty()) {
        const QString none = "MLXR_LAUNCHER_CLIPBOARD: nothing came back from the host";
        QTextStream(stdout) << none << Qt::endl;
        qInfo().noquote() << none;
        return;
    }
    QByteArray text(sealed.size() + 1, '\0');
    size_t len = 0;
    if (mlxr_clipseal_open(key, MLXR_CLIPSEAL_FROM_HOST, reinterpret_cast<const uint8_t*>(sealed.constData()),
                           (size_t)sealed.size(), text.data(), (size_t)text.size(), &len) != 0) {
        const QString bad = "MLXR_LAUNCHER_CLIPBOARD: what came back did not open with this stream's key; ignored";
        QTextStream(stdout) << bad << Qt::endl;
        qWarning().noquote() << bad;
        wipe(text);
        return;
    }
    if (QClipboard* cb = QGuiApplication::clipboard()) {
        cb->setText(QString::fromUtf8(text.constData(), (int)len));
    }
    wipe(text);
    const QString line = QString("MLXR_LAUNCHER_CLIPBOARD: took %1 bytes from the host").arg(len);
    QTextStream(stdout) << line << Qt::endl;
    qInfo().noquote() << line;
}

static int s_streams = 0;

bool streamRunning()
{
    return s_streams > 0;
}

Result run(const Plan& plan, const std::function<void()>& onStarted, const std::function<void()>& onStreaming)
{
    MlxrStreamTest::get()->finishNow();   // lane streamtest-160
    const struct Running { Running() { s_streams++; } ~Running() { s_streams--; } } running;
    Result r;
    cancelFlatRequests("a stream starts");
    s_endedInTheater = false;
    // Native (lane refresh): before the VR client's session starts, so SteamVR runs it at that rate
    if (plan.steamVrRefreshRate > 0) {
        if (plan.profile) {
            setProfileRate(plan.steamVrRefreshRate, plan.pageRefreshRate);
        }
        else {
            setSteamVrRefreshRate(plan.steamVrRefreshRate);
        }
    }
    else {
        steamVrRateBack();
    }
    // Lane clipseal: this stream's clipboard key, in this process's memory only, wiped when run() returns
    struct ClipKey {
        uint8_t key[MLXR_CLIPSEAL_KEY_BYTES];
        bool on = false;
        ~ClipKey()
        {
            if (on) clipboardAfterStream(key);
            OPENSSL_cleanse(key, sizeof(key));
        }
    } clip;
    if (plan.clipboardSync) {
        if (mlxr_clipseal_new_key(clip.key) == 0) {
            clip.on = true;
            clipboardBeforeStream(clip.key);
        }
        else {
            qWarning().noquote() << "MLXR_LAUNCHER_CLIPBOARD: no random key to be had; clipboard sync is off for this stream";
        }
    }
    const QString cmd = commandLine(plan);
    const QString dry = qEnvironmentVariable("MLXR_LAUNCHER_DRYRUN");
    if (!dry.isEmpty()) {
        // Prints what would run instead of running it. "fail:CODE:message" also plays a failing client.
        r.dryRun = true;
        const QString line = "MLXR_LAUNCHER_DRYRUN: " + cmd;
        QTextStream(stdout) << line << Qt::endl;
        qInfo().noquote() << line;
        for (auto it = plan.extraEnv.constBegin(); it != plan.extraEnv.constEnd(); ++it) {
            QTextStream(stdout) << "MLXR_LAUNCHER_DRYRUN_ENV: " << it.key() << "=" << it.value() << Qt::endl;
        }
        const QString outPath = qEnvironmentVariable("MLXR_LAUNCHER_DRYRUN_OUT");
        if (!outPath.isEmpty()) {
            QFile f(outPath);
            if (f.open(QIODevice::Append | QIODevice::Text)) {
                f.write((cmd + "\n").toUtf8());
            }
        }
        if (onStarted) onStarted();
        if (onStreaming) onStreaming();
        if (dry.startsWith("fail:")) {
            const QStringList p = dry.split(':');
            r.exitCode = p.value(1, "1").toInt();
            r.message = p.mid(2).join(':');
        }
        return r;
    }

    QProcess proc;
    proc.setProgram(plan.program);
    // Lane clipseal: the key comes on stdin (written below once the client runs); the flag is added here only,
    // so the command line logged and shown by the dry run is the same as before
    proc.setArguments(clip.on ? plan.arguments + QStringList { "--clipboard-key-stdin" } : plan.arguments);
    proc.setWorkingDirectory(plan.workingDir);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    // What the Steam launch options put there for games, and what this Qt app set for itself,
    // do not belong to the VR client (packaging/moonlight-xr.sh does the same)
    for (const char* v : { "LD_LIBRARY_PATH", "MESA_GL_VERSION_OVERRIDE", "MESA_GLSL_VERSION_OVERRIDE", "QSG_RENDER_LOOP",
                           "QML_DISK_CACHE_PATH", "QT_SCALE_FACTOR", "SDL_VIDEODRIVER", "SDL_VIDEO_WAYLAND_WMCLASS", "SDL_VIDEO_X11_WMCLASS" }) {
        env.remove(v);
    }
    if (qEnvironmentVariableIsEmpty("MLXR_LOG_DIR")) {
        env.insert("MLXR_LOG_DIR", QDir::homePath() + "/Games/MoonlightXRNative");
    }
    for (auto it = plan.extraEnv.constBegin(); it != plan.extraEnv.constEnd(); ++it) {
        env.insert(it.key(), it.value());
    }
    proc.setProcessEnvironment(env);
    // If the launcher dies (closed, killed), the client must not outlive it with the host session running
    proc.setChildProcessModifier([]() { prctl(PR_SET_PDEATHSIG, SIGTERM); });

    QFile log(consoleLogPath());
    log.open(QIODevice::WriteOnly | QIODevice::Truncate);
    log.write(("== " + QDateTime::currentDateTime().toString(Qt::ISODate) + " launcher runs " + cmd + "\n").toUtf8());
    log.flush();

    QByteArray tail;
    bool streaming = false;
    // Native (lane flatvr-140): the client's MLXR_MODE lines, read line by line (a switch can come many times).
    // The flat window shown: its frame docked in SteamVR's theater (Azahar for Frame's StartFlat / ReturnToFlat);
    // before VR again: back into the dashboard, then the client is told (LeaveFlat, 5 s at the most on its side).
    QByteArray modeBuf;
    bool flatDocked = false, wasVr = false, flatAsked = false;
    int toVrSeen = 0; // the client's "to-vr" lines: each answer carries its number, so a late one can't answer the next
    QString lastMode;
    QPointer<QProcess> screenHelper;
    const QString tools = steamCefHelper();
    auto screen = [&](const QStringList& args, std::function<void(int)> done) {
        if (screenHelper) {
            // The one before is superseded: it and its vrcmd go (its own process group), and the object with them
            screenHelper->disconnect();
            const qint64 pid = screenHelper->processId();
            if (pid > 0) ::kill(-(pid_t)pid, SIGKILL);
            screenHelper->kill();
            screenHelper->deleteLater();
        }
        if (tools.isEmpty()) {
            done(-1);
            return;
        }
        QProcess* h = new QProcess(qApp);
        QProcessEnvironment e = QProcessEnvironment::systemEnvironment();
        e.remove("LD_LIBRARY_PATH");
        e.remove("LD_PRELOAD");
        h->setProcessEnvironment(e);
        h->setProcessChannelMode(QProcess::MergedChannels);
        h->setChildProcessModifier([]() {
            setpgid(0, 0); // a group of its own: a superseded helper is killed with its vrcmd
            prctl(PR_SET_PDEATHSIG, SIGKILL);
        });
        QObject::connect(h, &QProcess::finished, h, [h, args, done](int code, QProcess::ExitStatus st) {
            qInfo().noquote() << "flat/VR: screen" << args.join(' ') << "->" << (st == QProcess::NormalExit ? code : -1)
                              << QString::fromUtf8(h->readAll()).trimmed();
            h->deleteLater();
            done(st == QProcess::NormalExit ? code : -1);
        });
        QObject::connect(h, &QProcess::errorOccurred, h, [h, done](QProcess::ProcessError err) {
            if (err == QProcess::FailedToStart) {
                h->deleteLater();
                done(-1);
            }
        });
        screenHelper = h;
        h->start(tools, QStringList { "screen" } + args);
    };
    auto answer = [&](const QByteArray& line) {
        if (proc.state() != QProcess::NotRunning) {
            proc.write(line + "\n");
        }
    };
    const QString appId = qEnvironmentVariable("SteamAppId").trimmed();
    auto onMode = [&](const QString& m) {
        qInfo().noquote() << "flat/VR: the client says" << m;
        lastMode = m;
        // 1.4.0 (Dev 5): the client's window is up and opaque: the launcher's windows go (only now, never at to-flat:
        // until then the launcher's surface may be gamescope's only keyboard focus)
        if (m == "flat") stepAsideForFlat("the client's flat window shows");
        if (m == "flat" && !flatAsked) {
            // A flat start may take a while to show; after VR SteamVR leaves the frame where it was
            flatAsked = true;
            screen(wasVr ? QStringList { "theater", appId, "15", "--after-vr" } : QStringList { "theater", appId, "20" },
                   [&flatDocked](int code) { flatDocked = code == 0 || code == 2; });
        }
        else if (m == "to-vr") {
            flatAsked = false;
            // Mapped again (at opacity 0 once faded) before the client hears it may go on
            stepBackFromFlat("the client goes to VR", streaming && !fadesFlatWindow());
            const int n = ++toVrSeen;
            // Always back into the dashboard, as Azahar for Frame's LeaveFlat: a move to the theater still under way
            // (stopped by screen()) may already have docked it. No overlay: exit 1, harmless. Not in Game Mode: at once.
            screen({ "dashboard", appId }, [&, n](int) {
                flatDocked = false;
                answer("MLXR_MODE_OK leave-flat " + QByteArray::number(n));
            });
        }
        else if (m == "vr") {
            wasVr = true;
        }
        else if (m == "to-flat" && wasVr && !tools.isEmpty()) {
            // As in nowPlayingFirst, before the client's window is a page of that frame; this call opens no dashboard
            runSteamCef(tools, { "SteamClient.OpenVR.VROverlay.SwitchToDashboardOverlay('system.dashboard.nowplaying')" }, nullptr,
                        [](int code, const QString& out) {
                qInfo().noquote() << "flat/VR: asked Steam for the Now Playing page first:" << (code == 0 ? "done" : "failed") << out;
            });
        }
    };
    QObject::connect(&proc, &QProcess::readyRead, [&]() {
        const QByteArray d = proc.readAll();
        log.write(d);
        log.flush();
        if (plan.flatVr) {
            modeBuf += d;
            int nl;
            while ((nl = modeBuf.indexOf('\n')) >= 0) {
                const QByteArray line = modeBuf.left(nl).trimmed();
                modeBuf.remove(0, nl + 1);
                if (line.startsWith("MLXR_MODE ")) onMode(QString::fromUtf8(line.mid(10)).trimmed());
            }
            if (modeBuf.size() > 65536) modeBuf.clear();
        }
        tail += d;
        if (!streaming && tail.contains("MLXR_STREAMING")) {
            streaming = true;
            if (onStreaming) onStreaming();
        }
        if (tail.size() > 32768) {
            tail.remove(0, tail.size() - 16384);
        }
    });
    QEventLoop loop;
    // 1.4.0 (Dev 5): the client ended in Flat (its window is gone): the launcher's back at once, before anything else
    QObject::connect(&proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), &loop,
                     []() { stepBackFromFlat("the client ended", false); });
    QObject::connect(&proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), &loop, &QEventLoop::quit);
    QObject::connect(&proc, &QProcess::errorOccurred, [&](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            loop.quit();
        }
    });
    QObject::connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, &loop, &QEventLoop::quit);

    qInfo().noquote() << "Starting the VR client:" << cmd;
    flatStreamResolution(plan.arguments, plan.flatVr, false);
    const long oomBefore = MlxrReport::oomKills();   // lane sentry-reports: was it the out-of-memory killer?
    proc.start();
    if (!proc.waitForStarted(10000)) {
        flatStreamResolution(plan.arguments, plan.flatVr, true);
        r.startFailed = true;
        r.exitCode = 127;
        r.message = QObject::tr("The VR client could not be started (%1): %2").arg(plan.program, proc.errorString());
        return r;
    }
    // Lane clipseal: the key's one line on the client's stdin, then stdin closed
    if (clip.on) {
        char line[MLXR_CLIPSEAL_KEY_LINE_BYTES + 1];
        mlxr_clipseal_key_line(clip.key, line);
        proc.write(line, (qint64)MLXR_CLIPSEAL_KEY_LINE_BYTES);
        OPENSSL_cleanse(line, sizeof(line));
        proc.waitForBytesWritten(3000);
        // Native (lane flatvr-140): with --mode-stdin the channel stays open for the MLXR_MODE answers
        if (!plan.flatVr) proc.closeWriteChannel();
    }
    if (onStarted) onStarted();
    // The Qt window stays up and answers paints and network replies, but takes no clicks or keys
    // while the headset has the stream (the original does the same while its SDL window runs)
    if (proc.state() != QProcess::NotRunning) {
        loop.exec(QEventLoop::ExcludeUserInputEvents);
    }
    if (proc.state() != QProcess::NotRunning) {
        // The launcher is quitting under a running stream: end the client the way SteamVR quitting does
        qWarning() << "Launcher quitting; asking the VR client to stop";
        proc.terminate();
        if (!proc.waitForFinished(20000)) {
            proc.kill();
            proc.waitForFinished(5000);
        }
    }
    stepBackFromFlat("the stream ended", false);   // also when the client never said it ended (a failed start)
    // Native (lane flatvr-140): a dock still running talks to this run's locals: stopped with it
    if (screenHelper) {
        screenHelper->disconnect();
        screenHelper->kill();
    }
    tail += proc.readAll();
    flatStreamResolution(plan.arguments, plan.flatVr, true);
    // What the headset's cog changed in config.ini. With a profile in force Applied::end does this, once it has put
    // the file back
    if (!plan.profile) {
        MlxrPrefs::get()->reloadAll();
    }
    int crashSignal = 0;
    if (proc.exitStatus() == QProcess::CrashExit) {
        crashSignal = proc.exitCode();   // Qt gives the signal that ended it
        r.crashed = true;
        r.exitCode = -1;
        r.message = QObject::tr("The VR client crashed. See %1").arg(consoleLogPath());
    }
    else {
        r.exitCode = proc.exitCode();
        if (r.exitCode == 11) {
            r.disconnected = true; // not an error: no dialog, the app list shows the app as running
        }
        else if (r.exitCode == 10) {
            // lane sentry-reports (1.4.0): notices, never a crash report. 1.3.4's own line when the PC ended the app as
            // the connection dropped (stream/host_app.h MLXR_HOSTAPP_TEXT_ENDED) says more, so it stays.
            const QString said = lastErrorLine(tail);
            r.message = tail.contains("MLXR_SLEPT: ")
                ? QObject::tr("The headset slept. Start the stream again.")
                : said.startsWith("The PC ended the app") ? said
                : QObject::tr("Stream Ended") + "\n" + QObject::tr("The PC closed the stream or the network dropped.");
        }
        else if (r.exitCode == 3) {
            r.message = QObject::tr("PC Unreachable") + "\n" + QObject::tr("Check that the PC is on and Apollo or Sunshine is running.");
        }
        else if (r.exitCode != 0) {
            r.message = lastErrorLine(tail);
            if (r.message.isEmpty()) {
                r.message = QObject::tr("The VR client stopped with code %1. See %2").arg(r.exitCode).arg(consoleLogPath());
            }
        }
    }
    // The PC has no such app: its id may have changed there. Asked once, and started once with the new one, before
    // anything brings the flat window back
    Plan again = plan;
    again.findApp = nullptr;
    if (r.exitCode == 5 && plan.findApp && plan.findApp(&again)) {
        log.close();
        clip.on = false; // the new start makes its own
        return run(again, nullptr, onStreaming);
    }
    s_headsetOff = tail.contains("MLXR_HEADSET_OFF");
    s_endedInTheater = plan.flatVr && flatDocked && lastMode == "flat";
    log.write(QString("\n== VR client exited: code %1%2\n").arg(r.exitCode).arg(r.crashed ? " (crashed)" : "").toUtf8());
    reopenFlatScreen();
    qInfo().noquote() << "The VR client exited with" << r.exitCode << r.message;
    // lane sentry-reports: a run that did not end cleanly is offered as a crash report (mlxrreport.h)
    MlxrReport::vrClientEnded(r.crashed, crashSignal, oomBefore);
    return r;
}

// ---- first run: the config -------------------------------------------------------

// Game Mode (gamescope) counts as a desktop for Moonlight, so the UI opens windowed at its
// 1280x600, which gamescope letterboxes on its 16:9 screen. Once, the UI display mode is set to
// Moonlight's own Fullscreen there; Settings changes it back as usual.
static void fullScreenInGameMode()
{
    if (qEnvironmentVariable("XDG_CURRENT_DESKTOP") != "gamescope" || !QFileInfo::exists(QSettings().fileName())) {
        return;
    }
    QSettings s;
    if (s.value("mlxr/ui_fullscreen_set", false).toBool()) {
        return;
    }
    s.setValue("uidisplaymode", 2); // StreamingPreferences::UI_FULLSCREEN
    s.setValue("mlxr/ui_fullscreen_set", true);
    s.sync();
    qInfo() << "Game Mode: the UI display mode set to Fullscreen";
}

static void seedOnce();

void seedLauncherConfig()
{
    seedOnce();
    fullScreenInGameMode();
}

static void seedOnce()
{
    if (envSet("MLXR_NO_SEED")) {
        return;
    }
    const QString dest = QSettings().fileName();
    if (QFileInfo::exists(dest)) {
        return; // only ever on the first run
    }
    QString src = qEnvironmentVariable("MLXR_SEED_CONF");
    if (src.isEmpty()) {
        const QString flatpak = QDir::homePath() + "/" + kFlatpakConf;
        const QString native = QDir::homePath() + "/.config/Moonlight Game Streaming Project/Moonlight.conf";
        src = QFileInfo::exists(flatpak) ? flatpak : native;
    }
    // The stream settings for the headset: Moonlight Qt's defaults (or the imported ones) were chosen
    // for a flat window (720p, or 1080p at 144 here). The user changes them in Settings as usual.
    auto headsetDefaults = [](QSettings& s) {
        s.setValue("width", 2560);
        s.setValue("height", 1440);
        s.setValue("fps", 90);
        // Moonlight XR Native (lane launcher2): the same function as the Settings page's
        // reset, so the first run and a later change of resolution agree (98000 for 1440p at 90)
        s.setValue("bitrate", StreamingPreferences::getHandoffDefaultBitrate(2560, 1440, 90, false));
    };
    if (!QFileInfo::exists(src) || QFileInfo(src) == QFileInfo(dest)) {
        QSettings s;
        headsetDefaults(s);
        s.sync();
        qInfo() << "No Moonlight Qt config to import; starting fresh with the headset's stream settings";
        return;
    }
    QDir().mkpath(QFileInfo(dest).absolutePath());
    if (!QFile::copy(src, dest)) {
        qWarning() << "Could not copy" << src << "to" << dest;
        return;
    }
    QFile::setPermissions(dest, QFile::ReadOwner | QFile::WriteOwner);
    // The copy has the identity, the paired PCs (addresses, MACs, pinned certificates, app lists) and
    // every setting; the stream settings are then set for the headset.
    QSettings s;
    headsetDefaults(s);
    s.setValue("hdr", false);
    s.setValue("yuv444", false);
    s.setValue("videocfg", 0);
    s.setValue("audiocfg", 0);
    s.setValue("packetsize", 0);
    s.setValue("mlxr/seeded_from", src);
    s.sync();
    qInfo() << "First run: imported Moonlight Qt's config from" << src << "into" << dest;
}

// ---- self test --------------------------------------------------------------------

// The saved PC (by name or uuid) and its app (by name or id), from the launcher's config
static NvComputer* loadComputer(const QString& spec, NvApp* app, QString* why, bool needApp = true)
{
    const int colon = needApp ? spec.lastIndexOf(':') : -1;
    const QString hostKey = colon < 0 ? spec : spec.left(colon);
    const QString appKey = colon < 0 ? QString() : spec.mid(colon + 1);

    NvComputer* found = nullptr;
    QSettings settings;
    int n = settings.beginReadArray("hosts");
    for (int i = 0; i < n && !found; i++) {
        settings.setArrayIndex(i);
        NvComputer* c = new NvComputer(settings);
        if (c->uuid.compare(hostKey, Qt::CaseInsensitive) == 0 || c->name.compare(hostKey, Qt::CaseInsensitive) == 0) {
            found = c;
        }
        else {
            delete c;
        }
    }
    settings.endArray();
    if (!found) {
        *why = "no saved PC " + hostKey;
        return nullptr;
    }
    for (const NvApp& a : found->appList) {
        if (QString::number(a.id) == appKey || a.name.compare(appKey, Qt::CaseInsensitive) == 0) {
            *app = a;
        }
    }
    if (needApp && !app->id) {
        *why = "no app " + appKey + " on " + found->name;
        delete found;
        return nullptr;
    }
    // The PC would be online and paired here, as the UI only streams from such
    found->state = NvComputer::CS_ONLINE;
    found->pairState = NvComputer::PS_PAIRED;
    if (found->activeAddress.isNull()) {
        found->activeAddress = !found->manualAddress.isNull() ? found->manualAddress : found->localAddress;
    }
    // A saved record has no HTTPS port until the PC has been polled; the UI's own records always have one
    if (found->activeHttpsPort == 0) {
        found->activeHttpsPort = DEFAULT_HTTPS_PORT;
    }
    return found;
}

// Moonlight XR Native (lane launcher2): the default bitrate rule, see the header
int headsetDefaultBitrateKbps(double stockMbps)
{
    return qMin(int(qRound(2.0 * stockMbps * 1000.0 / 500.0)) * 500, kMaxDefaultBitrateKbps);
}

double gameModeScale()
{
    if (!inGameMode()) {
        return 1.0;
    }
    double scale = 1.5;
    bool ok = false;
    const double asked = qEnvironmentVariable("MLXR_LAUNCHER_SCALE").trimmed().toDouble(&ok);
    if (ok && asked == asked) { // not NaN
        scale = asked;
    }
    return qBound(1.0, scale, 2.5);
}

void applyGameModeScale()
{
    // Hand-off mode only: with MLXR_HANDOFF=0 the launcher is stock moonlight-qt. (enabled() needs the
    // QCoreApplication for the client path, which does not exist yet, so only the switch is checked.)
    if (!inGameMode() || qEnvironmentVariable("MLXR_HANDOFF") == "0") {
        return;
    }
    if (qEnvironmentVariableIsSet("QT_SCALE_FACTOR") && qEnvironmentVariable("MLXR_LAUNCHER_SCALE").isEmpty()) {
        return; // the owner's own setting
    }
    qputenv("QT_SCALE_FACTOR", QByteArray::number(gameModeScale(), 'g', 4));
}

QStringList openExternalCommand(const QString& url, bool gameMode, bool steamOnPath)
{
    static const QRegularExpression ok("^https?://[^\\s\"'`\\\\]+$");
    if (!gameMode || !steamOnPath || url.size() > 400 || !ok.match(url).hasMatch()) {
        return QStringList();
    }
    return QStringList{"steam", "steam://openurl/" + url};
}

void openExternalUrl(const QString& url)
{
    const QStringList cmd = openExternalCommand(url, inGameMode(), !QStandardPaths::findExecutable("steam").isEmpty());
    if (cmd.isEmpty()) {
        qInfo().noquote() << "open page:" << url << "(QDesktopServices)";
        QDesktopServices::openUrl(QUrl(url));
        return;
    }
    // Steam's runtime variables are for the games it runs; the steam script wants the host's
    QProcess p;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove("LD_LIBRARY_PATH");
    env.remove("LD_PRELOAD");
    p.setProcessEnvironment(env);
    p.setProgram(cmd[0]);
    p.setArguments(cmd.mid(1));
    const bool started = p.startDetached();
    qInfo().noquote() << "open page:" << url << (started ? "with steam steam://openurl" : "steam did not start");
    if (!started) {
        QDesktopServices::openUrl(QUrl(url));
    }
}

// "bitrate:2560x1440x90[x444]", "scale" and "openurl:<url>" for tests/launcher: no UI, nothing else runs
static int selfTestValue(const QString& spec)
{
    if (spec.startsWith("openurl:")) {
        const QString url = spec.mid(8);
        const QStringList cmd = openExternalCommand(url, inGameMode(), !QStandardPaths::findExecutable("steam").isEmpty());
        QTextStream(stdout) << "SELFTEST: openurl=" << (cmd.isEmpty() ? QString("qt ") + url : cmd.join(' ')) << Qt::endl;
        return 0;
    }
    // Native (lane launcher-bundle, PLAN 6.7): the config.ini keys the Settings page shows through MlxrPrefs.vr
    if (spec == "vrkeys") {
        for (const QString& line : MlxrPrefs::vrKeyTable()) {
            QTextStream(stdout) << line << Qt::endl;
        }
        return 0;
    }
    if (spec == "scale") {
        QTextStream(stdout) << "SELFTEST: scale=" << QByteArray::number(gameModeScale(), 'g', 4)
                            << " QT_SCALE_FACTOR=" << qEnvironmentVariable("QT_SCALE_FACTOR") << Qt::endl;
        return 0;
    }
    const QStringList p = spec.mid(8).split('x');
    if (p.size() < 3) {
        QTextStream(stderr) << "SELFTEST: bitrate:<W>x<H>x<FPS>[x444]" << Qt::endl;
        return 20;
    }
    QTextStream(stdout) << "SELFTEST: bitrate=" << StreamingPreferences::getDefaultBitrate(p[0].toInt(), p[1].toInt(), p[2].toInt(), p.size() > 3 && p[3] == "444")
                        << " handoff=" << (enabled() ? "yes" : "no") << Qt::endl;
    return 0;
}

// "plan:<PC>:<app>": makes the Plan for that stream and says what is in force before it, while it runs and after
// it (settings profiles), the command line, the hints from the check before the stream and the environment for
// the VR client. MLXR_LAUNCHER_TEST_PROFILE_CRASH=1 leaves without ending the profile, as a killed launcher would.
static int selfTestPlan(const QString& spec)
{
    NvApp app;
    QString why;
    NvComputer* found = loadComputer(spec, &app, &why);
    if (!found) {
        QTextStream(stderr) << "SELFTEST: " << why << Qt::endl;
        fflush(stderr);
        _exit(why.startsWith("no app") ? 21 : 20);
    }
    QTextStream out(stdout);
    MlxrProfiles* profiles = MlxrProfiles::get();
    out << "SELFTEST: before: " << profiles->dumpCurrent() << Qt::endl;
    // Native (lane flatvr-140): the app tile's Launch in VR / Launch in Flat before this plan (MLXR_LAUNCHER_TEST_NEXT_START)
    if (qEnvironmentVariableIsSet("MLXR_LAUNCHER_TEST_NEXT_START")) {
        setNextStart(qEnvironmentVariable("MLXR_LAUNCHER_TEST_NEXT_START"));
    }
    {
        const Plan plan = makePlan(*found, app, *StreamingPreferences::get());
        out << "SELFTEST: profile: " << (plan.profile ? plan.profile->profile : QString("none")) << Qt::endl;
        out << "SELFTEST: during: " << profiles->dumpCurrent() << Qt::endl;
        out << "SELFTEST: command: " << commandLine(plan) << Qt::endl;
        for (const QString& hint : plan.hints) {
            out << "SELFTEST: hint: " << hint << Qt::endl;
        }
        for (auto it = plan.extraEnv.constBegin(); it != plan.extraEnv.constEnd(); ++it) {
            out << "SELFTEST: env: " << it.key() << "=" << it.value() << Qt::endl;
        }
        out.flush();
        if (qEnvironmentVariableIsSet("MLXR_LAUNCHER_TEST_PROFILE_CRASH")) {
            fflush(stdout);
            _exit(0);
        }
    }
    out << "SELFTEST: after: " << profiles->dumpCurrent() << Qt::endl;
    out.flush();
    fflush(stdout);
    fflush(stderr);
    _exit(0);
}

int selfTest(const QString& spec)
{
    // Native (lane flatvr-140): "plan2:<PC>:<app>": two plans in a row, their command lines (the tile's one-shot start)
    if (spec.startsWith("plan2:")) {
        NvApp app;
        QString why;
        NvComputer* found = loadComputer(spec.mid(6), &app, &why);
        if (!found) _exit(20);
        if (qEnvironmentVariableIsSet("MLXR_LAUNCHER_TEST_NEXT_START")) setNextStart(qEnvironmentVariable("MLXR_LAUNCHER_TEST_NEXT_START"));
        for (int i = 1; i <= 2; i++) {
            const Plan plan = makePlan(*found, app, *StreamingPreferences::get());
            QTextStream(stdout) << "SELFTEST: command " << i << ": " << commandLine(plan) << Qt::endl;
        }
        fflush(stdout);
        _exit(0);
    }
    // Native (lane streamtest-160): "streamtest:<PC>[:cancel][:then=<PC>][:plan=<app>][:wait=MS][:apply=N]", mlxrstreamtest.h
    if (spec.startsWith("streamtest:")) {
        NvApp none;
        QString why;
        NvComputer* found = loadComputer(spec.section(':', 1, 1), &none, &why, false);
        const QStringList steps = spec.split(':').mid(2);
        const NvComputer* second = nullptr;
        for (const QString& s : steps) {
            if (s.startsWith("then=")) {
                second = loadComputer(s.mid(5), &none, &why, false);
            }
        }
        const int rc = found ? MlxrStreamTest::get()->selfTest(found, second, steps) : 20;
        fflush(stdout);
        fflush(stderr);
        _exit(rc);
    }
    // Native (lane library-160): favourites and the last played, see mlxrlibrary.h
    if (spec.startsWith("library:")) {
        const int rc = MlxrLibrary::get()->selfTest(spec.split(':').mid(1));
        fflush(stdout);
        _exit(rc);
    }
    if (spec.startsWith("profileops:")) {
        return MlxrProfiles::selfTestOps(spec.mid(11));
    }
    if (spec.startsWith("plan:")) {
        return selfTestPlan(spec.mid(5));
    }
    // Native (lane launcher-bundle, PLAN 6.2 and 6.4)
    if (spec == "update" || spec == "onstart" || spec.startsWith("onstart:")) {
        const int rc = spec == "update" ? MlxrUpdate::selfTest() : MlxrOnStart::selfTest(spec);
        fflush(stdout);
        fflush(stderr);
        _exit(rc);
    }
    if (spec == "scale" || spec == "vrkeys" || spec.startsWith("bitrate:") || spec.startsWith("openurl:")) {
        const int rc = selfTestValue(spec);
        fflush(stdout);
        fflush(stderr);
        _exit(rc);
    }
    NvApp app;
    QString why;
    NvComputer* found = loadComputer(spec, &app, &why);
    if (!found) {
        QTextStream(stderr) << "SELFTEST: " << why << Qt::endl;
        fflush(stderr);
        _exit(why.startsWith("no app") ? 21 : 20);
    }
    QTextStream(stdout) << "SELFTEST: " << found->name << " " << found->uuid << " app " << app.id << " " << app.name << Qt::endl;

    Session session(found, app, StreamingPreferences::get());
    QString err, started;
    bool finished = false, deleted = false;
    QEventLoop loop;
    QObject::connect(&session, &Session::displayLaunchError, [&](QString t) { err = t; });
    // Native (lane wave4-launcher): the hints from the check before the stream (the segue's toast)
    QObject::connect(&session, &Session::displayLaunchWarning, [&](QString t) {
        QTextStream(stdout) << "SELFTEST: warning: " << QString(t).replace('\n', " | ") << Qt::endl;
    });
    QObject::connect(&session, &Session::vrStreamStarted, [&]() { started = "yes"; });
    QObject::connect(&session, &Session::sessionFinished, [&](int) { finished = true; });
    QObject::connect(&session, &Session::readyForDeletion, [&]() { deleted = true; loop.quit(); });
    session.exec(nullptr);
    if (!deleted) {
        loop.exec();
    }
    // The requests to Steam after a stream (reopenFlatScreen's first one is a 0 ms timer) are let out before _exit:
    // the helpers die with the launcher, so on a slow runner the test saw none of them
    QCoreApplication::processEvents();
    QElapsedTimer drain;
    drain.start();
    for (QProcess* p : qApp->findChildren<QProcess*>()) {
        if (p->state() != QProcess::NotRunning) {
            p->waitForFinished(qMax(0, 3000 - int(drain.elapsed())));
        }
    }
    QTextStream(stdout) << "SELFTEST: started=" << (started.isEmpty() ? "no" : "yes") << " finished="
                        << (finished ? "yes" : "no") << " error=" << (err.isEmpty() ? "none" : err) << Qt::endl;
    if (envSet("MLXR_LAUNCHER_TEST_AFTER")) {   // the settings after the stream
        QTextStream(stdout) << "SELFTEST: after: " << MlxrProfiles::get()->dumpCurrent() << Qt::endl;
    }
    // Leave without static destructors: a test hook, and some library thread (D-Bus) can hold exit up
    const int code = err.isEmpty() ? 0 : 1;
    fflush(stdout);
    fflush(stderr);
    _exit(code);
}


// ---- UI test hooks ------------------------------------------------------------------

void installTestHooks(QQmlApplicationEngine& engine)
{
    QObject* root = engine.rootObjects().value(0);
    if (!root) {
        return;
    }
    const QString demo = qEnvironmentVariable("MLXR_LAUNCHER_DEMO");
    if (!demo.isEmpty()) {
        const auto start = [&engine, root, demo]() {
            NvApp app;
            QString why;
            NvComputer* c = loadComputer(demo, &app, &why);
            QObject* stack = root->findChild<QObject*>("stackView");
            if (!c || !stack) {
                qWarning() << "MLXR_LAUNCHER_DEMO:" << (c ? "no stackView" : why);
                return;
            }
            Session* session = new Session(c, app, StreamingPreferences::get());
            QQmlEngine::setObjectOwnership(session, QQmlEngine::JavaScriptOwnership);
            QQmlComponent comp(&engine, QUrl("qrc:/gui/StreamSegue.qml"));
            QObject* segue = comp.createWithInitialProperties({ { "appName", app.name }, { "session", QVariant::fromValue(session) } },
                                                             qmlContext(stack));
            if (!segue) {
                qWarning() << "MLXR_LAUNCHER_DEMO:" << comp.errorString();
                return;
            }
            QQmlEngine::setObjectOwnership(segue, QQmlEngine::JavaScriptOwnership);
            QJSValue js = engine.newQObject(stack);
            js.property("push").callWithInstance(js, { engine.newQObject(segue) });
        };
        QTimer::singleShot(800, root, start);
        const int again = qEnvironmentVariableIntValue("MLXR_LAUNCHER_DEMO_AGAIN");
        if (again > 0) {
            QTimer::singleShot(again, root, start);
        }
    }
    MlxrUiHooks::install(engine);
}

}
