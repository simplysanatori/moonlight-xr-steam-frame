// Moonlight XR Native launcher (lane streamtest-160): see mlxrstreamtest.h. GPLv3.
#include "mlxrstreamtest.h"

#include "backend/nvcomputer.h"
#include "mlxrhandoff.h"
#include "mlxrprefs.h"
#include "mlxrprofiles.h"
#include "settings/streamingpreferences.h"

#include <QDebug>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QReadLocker>
#include <QTextStream>
#include <QTimer>

#include <cmath>
#include <csignal>
#include <sys/prctl.h>

MlxrStreamTest* MlxrStreamTest::get()
{
    static MlxrStreamTest* s = new MlxrStreamTest();   // never deleted: its QProcess would kill the client, not end it
    return s;
}

static QString mbps(int kbps)
{
    return QString::number(kbps / 1000.0, 'f', kbps < 10000 && kbps % 1000 ? 1 : 0);
}

int MlxrStreamTest::headsetRate(int fps, bool match, bool customRate)
{
    const int picked = MlxrHandoff::steamVrRateFor(fps, match, customRate);
    if (picked > 0) {
        return picked;
    }
    const int hz = MlxrHandoff::steamVrOwnRate();
    return hz >= 60 ? qMin(hz, MlxrHandoff::kMaxHeadsetFps) : 0;
}

// The settings object that has this property
static QObject* ownerOf(const char* key)
{
    StreamingPreferences* sp = StreamingPreferences::get();
    return sp->metaObject()->indexOfProperty(key) >= 0 ? static_cast<QObject*>(sp) : MlxrPrefs::get();
}

QVariant MlxrStreamTest::inForce(const char* key) const
{
    MlxrProfiles* profiles = MlxrProfiles::get();
    const QVariant own = profiles->value(profiles->profileFor(m_name, QString()), key);
    if (own.isValid()) {
        return own;
    }
    return ownerOf(key)->property(key);
}

void MlxrStreamTest::say(const QString& state, const QString& message)
{
    m_state = state;
    m_message = message;
    emit changed();
}

QString MlxrStreamTest::pcName() const
{
    return m_next ? m_next->name : m_name;
}

void MlxrStreamTest::setComputer(const NvComputer* computer)
{
    if (m_proc) {
        {
            QReadLocker lock(&computer->lock);
            m_next = computer->uuid == m_uuid ? nullptr : std::make_shared<NvComputer>(*computer);
        }
        emit changed();
        return;
    }
    QString error;
    {
        QReadLocker lock(&computer->lock);
        m_uuid = computer->uuid;
        m_name = computer->name;
    }
    m_picks.clear();
    m_applied = -1;
    m_percent = 0;
    if (!MlxrHandoff::exportPairing(*computer, &error)) {
        qWarning().noquote() << "MLXR_STREAM_TEST: the pairing could not be given to the VR client:" << error;
    }
    say(QString(), QString());
}

void MlxrStreamTest::start()
{
    if (m_proc || m_uuid.isEmpty()) {
        return;
    }
    if (MlxrHandoff::streamRunning()) {
        say("done", tr("A stream is running."));
        return;
    }
    m_picks.clear();
    m_applied = -1;
    m_percent = 0;
    m_app = 0;
    m_cancelled = false;
    m_waited = false;
    m_error.clear();
    m_none.clear();
    m_path.clear();
    const int fps = inForce("fps").toInt();
    m_hz = headsetRate(fps, inForce("matchHeadsetFps").toBool(), inForce("customRefreshRate").toString().toDouble() >= 10.0);
    m_hzKnown = m_hz > 0;
    if (!m_hzKnown) {
        m_hz = 90;
    }
    QStringList a { "--stream-test", "--host", m_uuid, "--mode",
                    QString("%1x%2x%3").arg(inForce("width").toInt()).arg(inForce("height").toInt()).arg(fps),
                    "--headset-rate", QString::number(m_hz) };
    const QString path = inForce("networkPath").toString();
    if (path == "auto" || path == "home" || path == "adapter" || path == "usb") {
        a << "--network" << path;
    }
    if (inForce("videoDecoderSelection").toInt() == StreamingPreferences::VDS_FORCE_SOFTWARE) {
        a << "--sw-decode";
    }
    say("testing", QString());
    run(a);
}

void MlxrStreamTest::cancel()
{
    if (!m_proc || m_cancelled) {
        return;
    }
    m_cancelled = true;
    if (m_state == "testing") {
        m_proc->terminate();   // it closes the Desktop, then ends
        say("closing", QString());
    }
}

void MlxrStreamTest::finishNow()
{
    if (!m_proc || m_waited) {
        return;
    }
    cancel();
    QEventLoop loop;
    connect(this, &MlxrStreamTest::changed, &loop, [&]() {
        if (!m_proc) {
            loop.quit();
        }
    });
    QTimer::singleShot(m_waitMs, &loop, [&]() {   // the client's own limit for a PC that is gone is longer
        m_waited = true;
        loop.quit();
    });
    loop.exec(QEventLoop::ExcludeUserInputEvents);
}

void MlxrStreamTest::run(const QStringList& arguments)
{
    m_ended = false;
    const QString program = MlxrHandoff::clientPath();
    m_proc = new QProcess(this);
    m_proc->setProgram(program);
    m_proc->setArguments(arguments);
    m_proc->setWorkingDirectory(QFileInfo(program).absolutePath());
    m_proc->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.remove("LD_LIBRARY_PATH");   // as for a stream (MlxrHandoff::run)
    if (qEnvironmentVariableIsEmpty("MLXR_LOG_DIR")) {
        env.insert("MLXR_LOG_DIR", QDir::homePath() + "/Games/MoonlightXRNative");
    }
    m_proc->setProcessEnvironment(env);
    // The launcher closed or killed in the middle: the client is told to end, and closes the Desktop first
    m_proc->setChildProcessModifier([]() { prctl(PR_SET_PDEATHSIG, SIGTERM); });
    connect(m_proc, &QProcess::readyReadStandardOutput, this, [this]() {
        while (m_proc && m_proc->canReadLine()) {
            line(QString::fromUtf8(m_proc->readLine()).trimmed());
        }
    });
    connect(m_proc, &QProcess::finished, this, [this](int, QProcess::ExitStatus st) { finished(st != QProcess::NormalExit); });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            finished(true);
        }
    });
    qInfo().noquote() << "MLXR_STREAM_TEST: runs" << program << arguments.join(' ');
    m_proc->start(QIODevice::ReadOnly);
}

// "MLXR_TEST word key=value ..." (app/stream_test_run.h)
void MlxrStreamTest::line(const QString& text)
{
    if (!text.startsWith("MLXR_TEST ")) {
        return;
    }
    const QStringList words = text.mid(10).split(' ', Qt::SkipEmptyParts);
    const QString what = words.value(0);
    QHash<QString, QString> v;
    for (int i = 1; i < words.size(); i++) {
        v.insert(words[i].section('=', 0, 0), words[i].section('=', 1));
    }
    if (what == "tick") {
        m_percent = qBound(0, v.value("pct").toInt(), 100);
        emit changed();
        return;
    }
    qInfo().noquote() << "MLXR_STREAM_TEST:" << text.mid(10);
    if (what == "start") {
        m_path = v.value("path");
    }
    else if (what == "opening") {
        m_app = v.value("app").toInt();
    }
    else if (what == "pick") {
        const QStringList size = v.value("size").split('x');
        Pick p;
        p.n = v.value("n").toInt();
        p.width = size.value(0).toInt();
        p.height = size.value(1).toInt();
        p.fps = v.value("fps").toInt();
        p.kbps = v.value("kbps").toInt();
        p.got = v.value("got").toInt();
        p.received = v.value("rx").toDouble();
        p.codec = v.value("codec");
        p.rateProven = v.value("rate_proven") == "1";
        p.bitrateProven = v.value("bitrate_proven") == "1";
        for (Pick& have : m_picks) {
            if (have.n == p.n) {
                have.kinds << v.value("kind");
                return;
            }
        }
        if (p.width > 0 && p.height > 0 && p.fps > 0 && p.kbps > 0) {
            p.kinds << v.value("kind");
            m_picks.append(p);
        }
    }
    else if (what == "none") {
        m_none = v.value("limit");
    }
    else if (what == "error") {
        m_error = v.value("why");
    }
    else if (what == "closing") {
        say("closing", QString());
    }
    else if (what == "end") {
        m_ended = true;
        if (v.value("closed") != "no") {
            m_app = 0;
        }
    }
}

void MlxrStreamTest::finished(bool crashed)
{
    while (m_proc->canReadLine()) {
        line(QString::fromUtf8(m_proc->readLine()).trimmed());
    }
    const bool closer = m_proc->arguments().contains("--stream-test-close");
    m_proc->deleteLater();
    m_proc = nullptr;
    // Ended without its own clean-up: that alone, once
    if (!m_ended && m_app && !closer) {
        m_error = m_cancelled ? QStringLiteral("cancelled") : QStringLiteral("crashed");
        m_picks.clear();
        run({ "--stream-test-close", QString::number(m_app), "--host", m_uuid });
        if (m_proc) {
            say("closing", QString());
        }
        return;
    }
    if (m_error.isEmpty() && m_picks.isEmpty() && m_none.isEmpty()) {
        m_error = m_cancelled ? QStringLiteral("cancelled") : QStringLiteral("crashed");
    }
    qInfo().noquote() << "MLXR_STREAM_TEST: ended" << (crashed ? "by a signal" : "by itself") << m_error;
    // The page is on another PC by now: only what may be left open on this one is said there
    if (m_next) {
        const std::shared_ptr<NvComputer> next = m_next;
        const QString open = m_app ? tr("Desktop may still be open on %1.").arg(m_name) : QString();
        m_next.reset();
        m_app = 0;
        setComputer(next.get());
        if (!open.isEmpty()) {
            say(QString(), open);
        }
        return;
    }
    // PROPOSED text, all of it
    QString text;
    if (m_error == "busy") text = tr("An app is running on %1. Quit it, then test again.").arg(m_name);
    else if (m_error == "unreachable") text = tr("%1 is not answering.").arg(m_name);
    else if (m_error == "no_host") text = tr("%1 is not paired.").arg(m_name);
    else if (m_error == "no_desktop") text = tr("%1 has no Desktop app.").arg(m_name);
    else if (m_error == "launch") text = tr("%1 could not open Desktop.").arg(m_name);
    else if (m_error == "lost") text = tr("The connection to %1 was lost.").arg(m_name);
    else if (m_error == "taken") text = tr("Desktop was closed on %1, or another app was started there.").arg(m_name);
    else if (m_error == "decoder") text = tr("%1 and the headset have no video codec in common.").arg(m_name);
    else if (m_error == "cancelled") text = tr("Cancelled.");
    else if (!m_error.isEmpty()) text = tr("The test stopped by itself.");
    else if (m_none == "network") text = tr("No settings ran well enough. The network was the limit.");
    else if (m_none == "decoder") text = tr("No settings ran well enough. The headset's decoder was the limit.");
    else if (m_none == "pc") text = tr("No settings ran well enough. The PC was the limit.");
    else if (m_none == "little") text = tr("%1 sent too little video to judge. Play a video there, then test again.").arg(m_name);
    else if (!m_none.isEmpty()) text = tr("%1 sent no video.").arg(m_name);
    if (m_app) {
        text += (text.isEmpty() ? "" : " ") + tr("Desktop may still be open on %1.").arg(m_name);
        m_app = 0;
    }
    if (!m_error.isEmpty()) {
        m_picks.clear();
    }
    m_percent = 100;
    say(m_error == "cancelled" && text == tr("Cancelled.") ? QString() : QStringLiteral("done"), text);
}

QVariantList MlxrStreamTest::results() const
{
    QVariantList out;
    for (int i = 0; i < m_picks.size(); i++) {
        const Pick& p = m_picks[i];
        QStringList titles;
        for (const QString& k : p.kinds) {
            titles << (k == "latency" ? tr("Lowest Latency") : k == "picture" ? tr("Best Picture") : tr("Balanced"));
        }
        const QString codec = p.codec == "av1" ? "AV1" : p.codec == "hevc" ? "HEVC" : "H.264";
        QString note;
        if (!p.rateProven && !p.bitrateProven) {
            note = tr("Not proven: the PC only sent %1 fps and %2 Mbps.").arg(qRound(p.received)).arg(mbps(p.got));
        }
        else if (!p.bitrateProven) {
            note = tr("Bitrate not proven: the PC only sent %1 Mbps.").arg(mbps(p.got));
        }
        else if (!p.rateProven) {
            note = tr("Frame rate not proven: the PC only sent %1 fps.").arg(qRound(p.received));
        }
        QVariantMap m;
        m.insert("title", titles.join(" · "));
        m.insert("video", tr("%1x%2, %3 Hz, %4, %5 Mbps").arg(p.width).arg(p.height).arg(p.fps).arg(codec, mbps(p.kbps)));
        m.insert("note", note);
        m.insert("applied", i == m_applied);
        out << m;
    }
    return out;
}

void MlxrStreamTest::apply(int i)
{
    if (m_proc || i < 0 || i >= m_picks.size()) {
        return;
    }
    const Pick& p = m_picks[i];
    QVariantMap v;
    v.insert("width", p.width);
    v.insert("height", p.height);
    v.insert("fps", p.fps);
    // The codec row has no AV1: Automatic takes it when both sides have it, as here
    v.insert("videoCodecConfig", int(p.codec == "av1" ? StreamingPreferences::VCC_AUTO
                                     : p.codec == "hevc" ? StreamingPreferences::VCC_FORCE_HEVC
                                                         : StreamingPreferences::VCC_FORCE_H264));
    v.insert("customRefreshRate", QString());
    // Match headset stays only where it gives the rate that was tested
    v.insert("matchHeadsetFps", inForce("matchHeadsetFps").toBool() && m_hzKnown && p.fps == m_hz);
    // A connection with a bitrate of its own does not use the Video bitrate
    const char* row = m_path == "wifi" ? "bitrateWifi" : m_path == "adapter" ? "bitrateAdapter"
                    : m_path == "wired" ? "bitrateWired" : m_path == "usb" ? "bitrateUsb" : nullptr;
    v.insert(row && inForce(row).toInt() > 0 ? row : "bitrateKbps", p.kbps);

    MlxrProfiles* profiles = MlxrProfiles::get();
    const QString profile = profiles->profileFor(m_name, QString());
    if (!profile.isEmpty()) {
        const QString why = profiles->setValues(profile, v);
        if (why.isEmpty()) {
            m_applied = i;
        }
        say("done", why.isEmpty() ? tr("Saved to the stream profile %1.").arg(profile) : why);
        return;
    }
    StreamingPreferences* sp = StreamingPreferences::get();
    MlxrPrefs* mp = MlxrPrefs::get();
    for (auto it = v.constBegin(); it != v.constEnd(); ++it) {
        const QByteArray key = it.key().toLatin1();
        ownerOf(key.constData())->setProperty(key.constData(), it.value());
    }
    // The Aspect ratio row the size is under, as ui/settings.c's settings_aspect_nearest has it
    static const struct { const char* name; double ratio; } kAspects[] = {
        { "4:3", 4.0 / 3 }, { "16:9", 16.0 / 9 }, { "16:10", 1.6 }, { "21:9", 21.0 / 9 }, { "32:9", 32.0 / 9 } };
    const char* aspect = "16:9";
    double off = 100;
    for (const auto& a : kAspects) {
        const double d = qAbs(std::log(double(p.width) / p.height / a.ratio));
        if (d < off) {
            off = d;
            aspect = a.name;
        }
    }
    mp->aspect = aspect;
    sp->save();
    mp->save();
    mp->saveStreamSize(QString("%1x%2").arg(p.width).arg(p.height), p.width, p.height);
    mp->applySteamVrRate("the stream test's settings");
    emit mp->changed();
    m_applied = i;
    qInfo().noquote() << "MLXR_STREAM_TEST: saved to the settings:" << results().at(i).toMap().value("video").toString();
    say("done", tr("Saved to the video settings."));
}

int MlxrStreamTest::selfTest(const NvComputer* computer, const NvComputer* second, const QStringList& steps)
{
    QTextStream out(stdout);
    setComputer(computer);
    QEventLoop loop;
    bool cancelled = !steps.contains("cancel");
    QString app;
    for (const QString& s : steps) {
        if (s.startsWith("plan=")) {
            app = s.mid(5);
        }
        if (s.startsWith("wait=")) {
            m_waitMs = s.mid(5).toInt();
        }
    }
    bool planned = app.isEmpty();
    // a stream started in the middle of the test, as an app's tile does
    const auto plan = [&]() {
        for (const NvApp& a : computer->appList) {
            if (a.name == app) {
                const MlxrHandoff::Plan p = MlxrHandoff::makePlan(*computer, a, *StreamingPreferences::get());
                out << "SELFTEST: plan: test " << (m_proc ? "runs" : "ended") << ", hints: " << p.hints.join(" | ") << Qt::endl;
                QElapsedTimer again;
                again.start();
                finishNow();   // as the stream itself does next
                out << "SELFTEST: plan: the stream " << (again.elapsed() < m_waitMs / 2 ? "starts at once" : "waits again") << Qt::endl;
                out << "SELFTEST: during: " << MlxrProfiles::get()->dumpCurrent() << Qt::endl;
            }
        }
        cancel();
        if (!m_proc) {
            loop.quit();
        }
    };
    connect(this, &MlxrStreamTest::changed, &loop, [&]() {
        if (m_state == "testing" && m_percent > 0 && !cancelled) {
            cancelled = true;
            cancel();
            if (second) {
                setComputer(second);
                out << "SELFTEST: second PC: name=" << pcName() << " state=" << m_state << Qt::endl;
            }
        }
        if (m_state == "testing" && m_percent > 0 && !planned) {
            planned = true;
            QTimer::singleShot(0, &loop, plan);
        }
        if (!m_proc) {
            loop.quit();
        }
    });
    start();
    if (m_proc) {
        loop.exec();
    }
    if (second) {
        out << "SELFTEST: then: name=" << pcName() << " state=" << m_state << " percent=" << m_percent << " message: "
            << m_message << Qt::endl;
        start();
        if (m_proc) {
            loop.exec();
        }
    }
    out << "SELFTEST: state=" << m_state << " percent=" << m_percent << Qt::endl;
    out << "SELFTEST: message: " << m_message << Qt::endl;
    for (const QString& s : steps) {
        if (s.startsWith("apply=")) {
            apply(s.mid(6).toInt());
            out << "SELFTEST: message: " << m_message << Qt::endl;
        }
    }
    for (const QVariant& r : results()) {
        const QVariantMap m = r.toMap();
        out << "SELFTEST: result: " << m.value("title").toString() << " | " << m.value("video").toString() << " | "
            << m.value("note").toString() << (m.value("applied").toBool() ? " | applied" : "") << Qt::endl;
    }
    out << "SELFTEST: after: " << MlxrProfiles::get()->dumpCurrent() << Qt::endl;
    return 0;
}
