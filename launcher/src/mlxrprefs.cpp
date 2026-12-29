// Moonlight XR Native launcher: see mlxrprefs.h. GPLv3.
#include "mlxrprefs.h"
#include "mlxrhandoff.h"
#include "settings/streamingpreferences.h"
#include "backend/nvcomputer.h"

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QFileInfo>
#include <QDir>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QTimer>
#include <QtMath>

#include <sched.h>
#include <unistd.h>

static const char* const kPacing[] = { "latency", "balanced", "smoothness" };

// ---- Native (lane launcher-bundle, PLAN 6.7): the rest of the VR client's config.ini -------------------------
// The keys of ui/settings.c's TABLE a user would set that had no row on the page. Left out on purpose: [debug]; the
// state the headset keeps by itself (stream host and app, cog_tab, hand_hint_seen, zoom_x and zoom_y); the stream's
// basics, which the page's own rows pass as flags (resolution, fps, bitrate_kbps, codec,
// network_path); the screen's placement (height, azimuth, tilt, rotate: set by grabbing it; back_*: the
// placement the bar's Bring here switch goes back to from Desk) and the
// rooms' own look (room_N_*: the Room tab). The test compares this table with
// `mlxr-settings-dump --table`, so a range or default changed there shows up.
namespace {
struct VrKey {
    const char* id;     // section.key
    char kind;          // 'b' bool, 'i' int, 'e' enum
    int def, lo, hi;    // enum: def is the index
    const char* names;  // enum names, '|' between them
};
const VrKey kVrKeys[] = {
    { "stream.virtual_surround", 'b', 0, 0, 1, nullptr },
    { "stream.microphone", 'b', 0, 0, 1, nullptr },
    { "stream.vpn_only_away", 'b', 1, 0, 1, nullptr },   // Native (lane vpn-fallback)
    // Native (lane hdr10): 10-bit video and HDR, as ui/settings.c (kept in config.keep.ini too, isKeepKey)
    { "stream.ten_bit", 'b', 0, 0, 1, nullptr },
    { "stream.hdr", 'b', 0, 0, 1, nullptr },
    { "stream.hdr_white", 'i', 0, 0, 480, nullptr },
    { "stream.hdr_black", 'i', 0, -50, 50, nullptr },
    { "stream.hdr_saturation", 'i', 100, 0, 150, nullptr },
    { "vr.pointer", 'b', 1, 0, 1, nullptr },
    { "vr.pointer_sleep", 'b', 1, 0, 1, nullptr },
    { "vr.show_ray", 'b', 1, 0, 1, nullptr },
    { "vr.pointer_dot", 'b', 1, 0, 1, nullptr },
    { "vr.keyboard_layout", 'e', 0, 0, 1, "compact|full" },
    { "vr.keyboard_hold_ms", 'i', 500, 200, 1500, nullptr },
    { "vr.type_text", 'b', 0, 0, 1, nullptr },   // Native (1.6.0)
    { "vr.accent_keys", 'e', 0, 0, 1, "text|compose" },   // Native (lane hosttext-160)
    { "vr.head_aim", 'b', 0, 0, 1, nullptr },
    { "vr.head_aim_sensitivity", 'i', 8, 1, 30, nullptr },
    { "vr.head_aim_deadzone", 'i', 2, 0, 20, nullptr },
    { "vr.gamepad_toggle", 'e', 0, 0, 2, "menu_grip|sticks|triggers_grips" },
    { "vr.rumble_mix", 'e', 0, 0, 1, "both|split" },
    { "vr.rumble_intensity", 'i', 100, 0, 100, nullptr },
    { "vr.pad_grip", 'e', 0, 0, 2, "bumpers|none|stick_clicks" },
    { "vr.pad_gyro_ratchet", 'e', 0, 0, 1, "always|stick_touch" },
    { "vr.click_sound", 'b', 1, 0, 1, nullptr },
    { "vr.click_steadiness", 'e', 1, 0, 2, "off|normal|steady" },
    { "vr.mouse_switching", 'b', 1, 0, 1, nullptr },
    { "vr.lightgun_reload", 'b', 0, 0, 1, nullptr },
    { "vr.lightgun_recoil", 'b', 1, 0, 1, nullptr },
    { "vr.gaze", 'b', 0, 0, 1, nullptr },
    { "vr.hand_tracking", 'b', 0, 0, 1, nullptr },
    { "vr.passthrough", 'b', 0, 0, 1, nullptr },
    // Native (1.3.4): I Understand on the passthrough sheets
    { "vr.passthrough_controllers_ok", 'b', 0, 0, 1, nullptr },
    { "vr.passthrough_glow_ok", 'b', 0, 0, 1, nullptr },
    { "vr.environment", 'e', 0, 0, 5, "auto|passthrough|void|home_theater|grand_cinema|synthwave" },
    // Native (1.3.3, issue #6; ncnn): ZipDepth Full by default, ZipDepth Light (zipdepth-light) the smaller map, EdgePad (edgepad), as
    // ui/settings.c DEPTH_NAMES; MiDaS was dropped with the ncnn runtime, and an old "midas" value reads as zipdepth,
    // 1.4.0's ZipDepth Light (zipdepth-int8) as zipdepth-light
    { "vr.depth_source", 'e', 0, 0, 8, "zipdepth|off|flat|ramp|blob|eyetest|shifttest|zipdepth-light|edgepad" },
    { "vr.env_res", 'e', 1, 0, 3, "low|standard|high|ultra" },
    { "vr.picture_brightness", 'i', 0, -50, 50, nullptr },
    { "vr.picture_contrast", 'i', 100, 50, 150, nullptr },
    { "vr.picture_gamma", 'i', 100, 50, 200, nullptr },
    { "vr.picture_saturation", 'i', 100, 0, 200, nullptr },
    { "display.head_locked", 'b', 0, 0, 1, nullptr },
    { "display.head_follow", 'b', 0, 0, 1, nullptr },
    { "display.follow_leash_deg", 'i', 25, 10, 60, nullptr },
    { "display.sharpening", 'e', 1, 0, 2, "off|normal|quality" },
    { "display.supersampling", 'e', 1, 0, 2, "off|normal|quality" },
    // Native (1.3.4): Foveated rendering; auto is the never-chosen default (off in 1.3.4), as ui/settings.c
    { "display.foveated", 'e', 0, 0, 2, "auto|on|off" },
    // Native (1.4.0): Use all CPU cores, as ui/settings.c (kept in config.keep.ini too, kKeepKeys)
    { "display.cpu_all_cores", 'b', 1, 0, 1, nullptr },
    // Native (lane flatfix2): the Wi-Fi adapter hotspot off while streaming, as ui/settings.c (kept in config.keep.ini)
    { "network.hotspot_off", 'b', 1, 0, 1, nullptr },
    { "display.vr_rate_restart", 'b', 1, 0, 1, nullptr },   // Native (lane vrrate)
    { "display.picture_filter", 'b', 1, 0, 1, nullptr },
    { "display.chroma_from_luma", 'b', 1, 0, 1, nullptr },
    { "display.stats_style", 'e', 0, 0, 3, "full|hud|lite|graphs" },
    // Native (lane stats-view): where the stats go, and which side of the wrist
    { "display.stats_position", 'e', 0, 0, 3, "front|left|right|both" },
    { "display.stats_wrist_side", 'e', 0, 0, 1, "back|inside" },
    { "display.session_history", 'b', 1, 0, 1, nullptr },   // Native (lane diag-160)
    { "display.glow", 'b', 0, 0, 1, nullptr },
    { "display.glow_level", 'i', 50, 0, 100, nullptr },
    { "display.glow_spread", 'i', 50, 10, 100, nullptr },   // native (issue #7)
    { "display.screen_light", 'b', 1, 0, 1, nullptr },
    { "screen.distance_cm", 'i', 300, 20, 800, nullptr },
    { "screen.width_cm", 'i', 300, 80, 800, nullptr },
    { "screen.curve", 'i', 0, 0, 100, nullptr },
    { "screen.per_app", 'b', 1, 0, 1, nullptr },
    { "screen.angular_lock", 'b', 1, 0, 1, nullptr },
    // Native 1.6.0: the controllers' mouse and gamepad tuning, the picture's edges and the lower bitrate offer
    { "vr.mouse_speed", 'i', 100, 25, 400, nullptr },
    { "vr.pad_deadzone_left", 'i', -1, -1, 30, nullptr },
    { "vr.pad_deadzone_right", 'i', -1, -1, 30, nullptr },
    { "vr.pad_trigger_left", 'i', 0, 0, 90, nullptr },
    { "vr.pad_trigger_right", 'i', 0, 0, 90, nullptr },
    { "vr.pad_curve_left", 'e', 0, 0, 2, "linear|precise|fast" },
    { "vr.pad_curve_right", 'e', 0, 0, 2, "linear|precise|fast" },
    { "vr.pad_rumble_left", 'i', 100, 0, 100, nullptr },
    { "vr.pad_rumble_right", 'i', 100, 0, 100, nullptr },
    { "vr.gyro_mouse", 'e', 0, 0, 2, "off|on|trigger" },
    { "vr.gyro_mouse_speed", 'i', 100, 10, 400, nullptr },
    { "vr.pad_trackpad", 'e', 0, 0, 1, "gamepad|mouse" },
    { "vr.pc_keys_position", 'e', 0, 0, 2, "panel|wrist|floating" },   // Native (lane deck-160)
    { "vr.pc_keys_wrist", 'e', 0, 0, 1, "left|right" },   // Native (lane pckeys-160)
    { "vr.motion_aim", 'b', 0, 0, 1, nullptr },   // Native (lane motionaim-160)
    { "vr.motion_aim_speed", 'i', 100, 10, 400, nullptr },
    { "vr.keyboard", 'e', 0, 0, 2, "moonlight|steam|full_keyboard" },   // Native (lane steamkb-160)
    { "vr.wrist_glance", 'b', 0, 0, 1, nullptr },   // Native (lane wristglance-160)
    { "vr.point_hand", 'e', 0, 0, 2, "either|right|left" },   // Native (lane onehand-160)
    { "vr.controllers_start", 'e', 0, 0, 1, "pointer|gamepad" },   // Native (lane ft-aim)
    { "vr.motion_aim_hand", 'e', 0, 0, 1, "right|left" },
    { "vr.motion_aim_vertical", 'i', 100, 10, 200, nullptr },
    { "vr.motion_aim_accel", 'i', 0, 0, 200, nullptr },
    { "vr.motion_aim_deadzone", 'i', 1, 0, 10, nullptr },
    { "vr.stick_mouse_speed", 'i', 1200, 200, 4000, nullptr },
    { "vr.reverse_scroll_mouse", 'b', 0, 0, 1, nullptr },   // Native (lane mouse-160)
    { "vr.reverse_scroll_sticks", 'b', 0, 0, 1, nullptr },
    { "vr.swap_mouse_buttons", 'b', 0, 0, 1, nullptr },
    { "screen.crop_left", 'i', 0, 0, 25, nullptr },
    { "screen.crop_right", 'i', 0, 0, 25, nullptr },
    { "screen.crop_top", 'i', 0, 0, 25, nullptr },
    { "screen.crop_bottom", 'i', 0, 0, 25, nullptr },
    { "screen.edge_fade", 'i', 0, 0, 100, nullptr },
    { "stream.lower_bitrate_offer", 'b', 1, 0, 1, nullptr },
    { "stream.reconnect_longer", 'b', 0, 0, 1, nullptr },   // Native (1.6.0)
    { "stream.reconnect_wake", 'b', 0, 0, 1, nullptr },
    { "screen.split", 'e', 0, 0, 3, "off|two|three|wide-centre" },
    { "screen.per_app_look", 'b', 0, 0, 1, nullptr },   // Native (lane perapp-160)
    { "screen.corner_radius", 'i', 0, 0, 25, nullptr },   // Native (lane looks-160)
    { "3d.steady_depth", 'b', 0, 0, 1, nullptr },   // Native (lane depth3d-160)
    { "3d.swap_eyes", 'b', 0, 0, 1, nullptr },
    { "vr.env_res_auto", 'b', 0, 0, 1, nullptr },
    { "vr.passthrough_window", 'b', 0, 0, 1, nullptr },   // Native (lane pass-160)
    { "screen.shape", 'e', 0, 0, 5, "auto|4:3|16:10|16:9|21:9|32:9" },   // Native (lane detect-160)
    { "3d.pair_notice", 'b', 0, 0, 1, nullptr },   // Native (lane detect-160)
};

// Native (lane laser-mouse, 1.4.0): the keys older versions drop from config.ini, which the VR client keeps in
// config.keep.ini too (ui/settings.c KEEP_KEYS): read from there when config.ini has no line for one, and the copy
// there kept up to date
static bool isKeepKey(const QString& id)
{
    return id == QLatin1String("vr.mouse_switching") || id == QLatin1String("display.cpu_all_cores") ||
           id == QLatin1String("display.vr_rate_restart") ||
           id == QLatin1String("stream.ten_bit") || id == QLatin1String("stream.hdr") ||
           id == QLatin1String("stream.hdr_white") || id == QLatin1String("stream.hdr_black") ||
           id == QLatin1String("stream.hdr_saturation") || id == QLatin1String("stream.microphone") ||
           id == QLatin1String("network.hotspot_off");
}

const VrKey* findVrKey(const QString& id)
{
    for (const VrKey& k : kVrKeys) {
        if (id == QLatin1String(k.id)) {
            return &k;
        }
    }
    return nullptr;
}

QStringList vrNames(const VrKey& k)
{
    return k.names ? QString::fromLatin1(k.names).split('|') : QStringList();
}

QString vrDefault(const VrKey& k)
{
    switch (k.kind) {
    case 'b': return k.def ? "true" : "false";
    case 'e': return vrNames(k).value(k.def);
    default: return QString::number(k.def);
    }
}

// ui/settings.c parse_bool
int vrParseBool(const QString& v)
{
    const QString s = v.toLower();
    if (s == "true" || s == "on" || s == "yes" || s == "1" || s == "y") return 1;
    if (s == "false" || s == "off" || s == "no" || s == "0" || s == "n") return 0;
    return -1;
}
}

bool MlxrPrefs::isKeptKey(const QString& id)
{
    return isKeepKey(id);
}

QString MlxrPrefs::vrNormalize(const QString& id, const QString& raw)
{
    const VrKey* k = findVrKey(id);
    if (!k) {
        return QString();
    }
    const QString v = raw.trimmed();
    if (k->kind == 'b') {
        const int b = vrParseBool(v);
        return b < 0 ? vrDefault(*k) : (b ? "true" : "false");
    }
    if (k->kind == 'e') {
        const QStringList names = vrNames(*k);
        for (const QString& n : names) {
            if (n.compare(v, Qt::CaseInsensitive) == 0) return n;
        }
        if (id == QLatin1String("display.stats_position") && v.compare("wrist", Qt::CaseInsensitive) == 0) return "left";   // as ui/settings.c
        if (id == QLatin1String("vr.depth_source")) {
            if (v.compare("midas", Qt::CaseInsensitive) == 0) {
                return QStringLiteral("zipdepth");
            }
            if (v.compare("zipdepth-int8", Qt::CaseInsensitive) == 0) {
                return QStringLiteral("zipdepth-light");
            }
            // 1.4.0's numbers, as ui/settings.c DEPTH_OLD_INDEX: 8 was zipdepth-int8
            static const int kDepthOldIndex[] = { 0, 0, 1, 2, 3, 4, 5, 6, 7 };
            bool ok = false;
            const int i = v.toInt(&ok);
            return ok && i >= 0 && i < int(sizeof(kDepthOldIndex) / sizeof(kDepthOldIndex[0]))
                ? names[kDepthOldIndex[i]] : vrDefault(*k);
        }
        bool ok = false;
        const int i = v.toInt(&ok);
        return ok && i >= 0 && i < names.size() ? names[i] : vrDefault(*k);
    }
    // the VR client's strtol: a whole number (a unit or a fraction is not taken), held to the range
    bool ok = false;
    const qlonglong n = v.toLongLong(&ok);
    if (!ok) {
        return vrDefault(*k);
    }
    return QString::number(qBound(qlonglong(k->lo), n, qlonglong(k->hi)));
}

QStringList MlxrPrefs::vrKeyTable()
{
    QStringList out;
    for (const VrKey& k : kVrKeys) {
        const bool range = k.kind == 'i';
        out << QString("%1 %2 %3 %4 %5 %6").arg(QLatin1String(k.id), QString(QChar(k.kind)), vrDefault(k),
                                                range ? QString::number(k.lo) : "-", range ? QString::number(k.hi) : "-",
                                                k.names ? QString::fromLatin1(k.names) : "-");
    }
    return out;
}

QVariantMap MlxrPrefs::vr() const
{
    QVariantMap m;
    for (const VrKey& k : kVrKeys) {
        const QString v = m_vr.value(k.id, vrDefault(k));
        if (k.kind == 'b') m.insert(k.id, v == "true");
        else if (k.kind == 'i') m.insert(k.id, v.toInt());
        else m.insert(k.id, v);
    }
    return m;
}

void MlxrPrefs::setVr(const QString& id, const QVariant& value)
{
    if (!findVrKey(id)) {
        qWarning().noquote() << "MlxrPrefs: no config key" << id;
        return;
    }
    QString raw = value.toString();
    if (value.typeId() == QMetaType::Bool) {
        raw = value.toBool() ? "true" : "false";
    }
    else if (value.typeId() == QMetaType::Double) {
        raw = QString::number(qRound64(value.toDouble()));
    }
    const QString v = vrNormalize(id, raw);
    if (m_vr.value(id) != v) {
        m_vr[id] = v;
        emit changed();
    }
}


MlxrPrefs* MlxrPrefs::get()
{
    static MlxrPrefs* s_Prefs = nullptr;
    if (!s_Prefs) {
        s_Prefs = new MlxrPrefs();
    }
    return s_Prefs;
}

MlxrPrefs::MlxrPrefs(QObject* parent) : QObject(parent)
{
    load();
    // Native (lane wave4c-usb): a cable plugged in after the app started shows up within ten seconds
    rescanUsb();
    QTimer* usbTimer = new QTimer(this);
    usbTimer->setInterval(10000);
    connect(usbTimer, &QTimer::timeout, this, &MlxrPrefs::rescanUsb);
    usbTimer->start();
    // Native (lane rate-match): the saved rate into SteamVR as the launcher starts, not only when a stream
    // starts: SteamVR has been seen to start the client's session on the old rate after a write just before it.
    // Dry runs (the tests) leave it to the hand-off.
    if (!qEnvironmentVariableIsSet("MLXR_LAUNCHER_DRYRUN")) {
        QTimer::singleShot(0, this, [this]() { applySteamVrRate("launcher start"); });
    }
}

void MlxrPrefs::applySteamVrRate(const QString& why)
{
    const StreamingPreferences* p = StreamingPreferences::get();
    if (p == nullptr) {
        return;
    }
    MlxrHandoff::setSteamVrRefreshRateEarly(MlxrHandoff::steamVrRateFor(p->fps, matchHeadsetFps, refreshRate() > 0), why);
}

QString MlxrPrefs::usbCableInterface(const QString& netRoot)
{
    const QDir dir(netRoot);
    const QStringList names = dir.entryList(QDir::AllEntries | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString& name : names) {
        bool usb = name.startsWith("usb");
        if (!usb) {
            QFile u(netRoot + "/" + name + "/uevent");
            usb = u.open(QIODevice::ReadOnly) && QString::fromUtf8(u.readAll()).contains("DEVTYPE=gadget");
        }
        if (!usb) {
            continue;
        }
        QFile c(netRoot + "/" + name + "/carrier");
        if (c.open(QIODevice::ReadOnly) && QString::fromUtf8(c.readAll()).trimmed() == "1") {
            return name;
        }
    }
    return QString();
}

void MlxrPrefs::rescanUsb()
{
    const QString root = qEnvironmentVariable("MLXR_LAUNCHER_NET_ROOT", "/sys/class/net");
    const QString name = usbCableInterface(root);
    const bool now = !name.isEmpty();
    if (now == m_usbCable && m_usbScanned) {
        return;
    }
    m_usbCable = now;
    m_usbScanned = true;
    qInfo().noquote() << "MLXR_LAUNCHER_USB:" << (now ? QString("cable on ") + name : QString("no cable"));
    emit usbCableChanged();
}

void MlxrPrefs::saveStreamSize(const QString& resolution, int customWidth, int customHeight)
{
    const QString ini = configIniPath();
    // the VR client's defaults (ui/settings.c) when config.ini or the key is absent
    const auto put = [&ini](const char* key, const QString& value, const char* def) {
        if (iniValue(ini, "stream", key, def).trimmed().compare(value, Qt::CaseInsensitive) != 0) {
            setIniValue(ini, "stream", key, value);
        }
    };
    put("resolution", resolution.trimmed().toLower(), "2560x1440");
    if (resolution.trimmed().compare("custom", Qt::CaseInsensitive) == 0) {
        put("custom_width", QString::number(qBound(256, customWidth, 8192)), "2560");
        put("custom_height", QString::number(qBound(256, customHeight, 8192)), "1440");
    }
}

QString MlxrPrefs::configIniPath() const
{
    return MlxrHandoff::nativeConfigDir() + "/config.ini";
}

int MlxrPrefs::strengthFromSeparation(int sep)
{
    return qBound(1, qRound(sep * 100.0 / 15.0), 100);
}

int MlxrPrefs::separationFromStrength(int strength)
{
    return qBound(0, qRound(strength * 15.0 / 100.0), 15);
}

// Native (lane aspect-ratio): [stream] aspect as the VR client reads it (ui/settings.c ASPECT_NAMES, by name or
// index); anything else is its default, 16:9
static QString normalizeAspect(const QString& raw)
{
    static const char* const kNames[] = { "4:3", "16:9", "16:10", "21:9", "32:9" };
    const QString v = raw.trimmed().toLower();
    bool isNum = false;
    const int n = v.toInt(&isNum);
    for (int i = 0; i < 5; i++) {
        if (v == kNames[i] || (isNum && n == i)) {
            return kNames[i];
        }
    }
    return QStringLiteral("16:9");
}

static bool iniBool(const QString& v)
{
    const QString s = v.trimmed().toLower();
    return s == "true" || s == "1" || s == "on" || s == "yes";
}

// PC VR was taken out (SteamVR takes the headset over and cannot stream beside Moonlight): the keys an
// older version saved for it are dropped when the settings are read and again when they are saved
static void dropPcvrKeys(QSettings& s)
{
    for (const char* k : { "mlxr/pcvr_client", "mlxr/pcvr_client_name", "mlxr/pcvr_app", "mlxr/pcvr_app_name" }) {
        s.remove(k);
    }
}

void MlxrPrefs::load()
{
    QSettings s;
    dropPcvrKeys(s);
    framePacing = s.value("mlxr/frame_pacing", "balanced").toString();
    bool known = false;
    for (const char* p : kPacing) {
        known |= framePacing == p;
    }
    if (!known) {
        framePacing = "balanced";
    }
    ultraLowLatency = s.value("mlxr/ultra_low_latency", false).toBool();
    virtualDisplay = s.value("mlxr/virtual_display", false).toBool();
    scaleFactor = qBound(20, s.value("mlxr/scale_factor", 100).toInt(), 200);
    customRefreshRate = s.value("mlxr/custom_refresh_rate", "").toString().trimmed();
    matchHeadsetFps = s.value("mlxr/match_headset_fps", true).toBool();
    fullRange = s.value("mlxr/full_range", false).toBool();
    rumble = s.value("mlxr/rumble", true).toBool();
    deadzone = qBound(-20, s.value("mlxr/deadzone", 0).toInt(), 20);
    mouseNavButtons = s.value("mlxr/mouse_nav_buttons", true).toBool();
    networkPath = s.value("networkPath", "auto").toString();
    if (networkPath != "home" && networkPath != "adapter" && networkPath != "usb") {
        networkPath = "auto";
    }
    clipboardSync = s.value("mlxr/clipboard_sync", false).toBool();
    quickResume = s.value("mlxr/quick_resume", false).toBool();
    preflight = s.value("mlxr/preflight", true).toBool();
    // Native (lane launcher-bundle, PLAN 6.2, 6.4)
    checkUpdates = s.value("mlxr/check_updates", true).toBool();
    onStart = s.value("mlxr/on_start", "none").toString();
    if (onStart != "desktop" && onStart != "app") {
        onStart = "none";
    }
    onStartPc = s.value("mlxr/on_start_pc", "").toString();
    onStartApp = s.value("mlxr/on_start_app", "").toString();

    // The VR client's defaults (ui/settings.c) when config.ini or the key is absent
    const QString ini = configIniPath();
    perfOverlay = iniBool(iniValue(ini, "display", "stats", "false"));
    renderMode = iniBool(iniValue(ini, "3d", "stereo", "true")) ? 1 : 0;
    const int sep = iniValue(ini, "3d", "separation", "-1").toInt();
    strengthIsDefault = sep < 0;
    // the depth model's own: ZipDepth 6; shown as Artemis's scale
    strength = strengthFromSeparation(sep < 0 ? 6 : sep);
    const int conv = iniValue(ini, "3d", "convergence", "-1").toInt();
    convergenceIsDefault = conv < 0;
    convergence = conv < 0 ? 50 : qBound(0, conv, 100);
    // the VR client holds these to their ranges and takes anything else as its default
    bool balanceOk = false;
    const int balance = iniValue(ini, "3d", "eye_balance", "0").trimmed().toInt(&balanceOk);
    eyeBalance = balanceOk ? qBound(-100, balance, 100) : 0;
    bool dimOk = false;
    const int dim = iniValue(ini, "vr", "background_dim", "0").trimmed().toInt(&dimOk);
    backgroundDim = dimOk ? qBound(0, dim, 100) : 0;
    voidColor = iniValue(ini, "vr", "void_color", "#000000").trimmed();
    if (!QRegularExpression("^#?([0-9a-fA-F]{3}|[0-9a-fA-F]{6})$").match(voidColor).hasMatch()) {
        voidColor = "#000000";
    }
    // the VR client takes the name or its index; anything else is its default, depth
    const QString src = iniValue(ini, "3d", "stereo_source", "depth").trimmed().toLower();
    stereoSource = (src == "sbs" || src == "1") ? "sbs" : (src == "top-bottom" || src == "2") ? "top-bottom" : "depth";
    sbsFull = iniBool(iniValue(ini, "3d", "sbs_full", "false"));
    // Native (lane aspect-ratio): the VR client's names; anything else is its default, 16:9
    aspect = normalizeAspect(iniValue(ini, "stream", "aspect", "16:9"));
    // the VR client holds it to 0..100 and takes anything else as its default, 0
    bool edgeOk = false;
    const int edge = iniValue(ini, "3d", "edge_sharpness", "0").trimmed().toInt(&edgeOk);
    edgeSharpness = edgeOk ? qBound(0, edge, 100) : 0;
    // 0..50, the same way
    bool motionOk = false;
    const int motion = iniValue(ini, "3d", "motion_reset", "0").trimmed().toInt(&motionOk);
    motionReset = motionOk ? qBound(0, motion, 50) : 0;
    // 0..200, default 100
    bool scaleOk = false, globalOk = false;
    const int scale = iniValue(ini, "3d", "depth_scale", "100").trimmed().toInt(&scaleOk);
    const int global = iniValue(ini, "3d", "depth_global", "100").trimmed().toInt(&globalOk);
    depthScale = scaleOk ? qBound(0, scale, 200) : 100;
    depthGlobal = globalOk ? qBound(0, global, 200) : 100;
    flipFaceButtons = iniBool(iniValue(ini, "vr", "flip_face_buttons", "false"));
    keyboardKeymap = iniValue(ini, "vr", "keyboard_keymap", "qwerty").trimmed().toLower();
    if (!QStringList({ "azerty", "qwertz", "russian", "ukrainian", "korean", "japanese" }).contains(keyboardKeymap)) {
        keyboardKeymap = "qwerty";
    }
    // the VR client takes the name or its index; anything else is its default, all
    const QString nt = iniValue(ini, "vr", "notices", "all").trimmed().toLower();
    notices = (nt == "important" || nt == "1") ? "important" : (nt == "off" || nt == "2") ? "off" : "all";
    // the VR client takes the name, its old index, or the true and false the key was a switch with;
    // generic (2), the controller lane fix-polish took out, is the Frame's there and here
    const QString cm = iniValue(ini, "vr", "controller_model", "off").trimmed().toLower();
    controllerModel = (cm == "frame" || cm == "1" || cm == "true" || cm == "on" || cm == "yes" || cm == "y"
                       || cm == "generic" || cm == "2") ? "frame"
                    : (cm == "gun" || cm == "3") ? "gun"
                    : (cm == "custom" || cm == "4") ? "custom" : "off";
    // the VR client's limits, held to its range
    doffDisconnect = qBound(0, iniValue(ini, "stream", "doff_disconnect", "60").trimmed().toInt(), 3600);
    idleDisconnect = qBound(0, iniValue(ini, "stream", "idle_disconnect", "0").trimmed().toInt(), 1440);
    // Native (lane wave4b-abr): the per-path start bitrates, the VR client's rule: 0, or 500..500000 kbps
    auto pathBitrate = [&ini](const char* key) {
        const int v = iniValue(ini, "stream", key, "0").trimmed().toInt();
        return v <= 0 ? 0 : qBound(500, v, 500000);
    };
    bitrateWifi = pathBitrate("bitrate_wifi");
    bitrateAdapter = pathBitrate("bitrate_adapter");
    bitrateWired = pathBitrate("bitrate_wired");
    bitrateUsb = pathBitrate("bitrate_usb");
    // Native (lane wave1-burst): not a number is the VR client's default
    bool idrOk = false;
    const int idrMs = iniValue(ini, "stream", "rfi_idr_ms", "500").trimmed().toInt(&idrOk);
    rfiIdrMs = idrOk ? qBound(0, idrMs, 5000) : 500;
    // Native (lane wave1-failover): off unless the file says on; a length that is not a number is the default
    pathFailover = iniBool(iniValue(ini, "stream", "failover", "off"));
    bool foOk = false;
    const int foMs = iniValue(ini, "stream", "failover_burst_ms", "3000").trimmed().toInt(&foOk);
    failoverBurstMs = foOk ? qBound(500, foMs, 9000) : 3000;

    // the VR client's names, anything else is its default
    // the VR client holds it to 25..400 and takes anything else as its default, 100
    bool speedOk = false;
    const int speed = iniValue(ini, "vr", "scroll_speed", "100").trimmed().toInt(&speedOk);
    scrollSpeed = speedOk ? qBound(25, speed, 400) : 100;
    // the VR client holds it to 100..400 and takes anything else as its default, 100
    bool zoomOk = false;
    const int zoomPct = iniValue(ini, "display", "zoom", "100").trimmed().toInt(&zoomOk);
    zoom = zoomOk ? qBound(100, zoomPct, 400) : 100;
    padMouseChord = iniValue(ini, "vr", "pad_mouse_chord", "start_hold").trimmed().toLower();
    if (padMouseChord != "start_back" && padMouseChord != "off") {
        padMouseChord = "start_hold";
    }
    padMouseScroll = iniValue(ini, "vr", "pad_mouse_scroll", "right").trimmed().toLower();
    if (padMouseScroll != "left" && padMouseScroll != "none") {
        padMouseScroll = "right";
    }
    padArbitration = iniValue(ini, "vr", "pad_arbitration", "pointer").trimmed().toLower();
    if (padArbitration != "also_gamepad" && padArbitration != "sleep") {
        padArbitration = "pointer";
    }
    // the VR client takes the name or its index; anything else is its default, auto
    const QString pc = iniValue(ini, "vr", "pad_card", "auto").trimmed().toLower();
    padCard = (pc == "on" || pc == "1") ? "on" : (pc == "off" || pc == "2") ? "off" : "auto";
    firstRunShown = iniBool(iniValue(ini, "vr", "first_run_shown", "false"));
    // the VR client takes the name or its index, anything else is its default
    const QString lg = iniValue(ini, "vr", "lightgun", "auto").trimmed().toLower();
    lightgun = (lg == "on" || lg == "1") ? "on" : (lg == "off" || lg == "2") ? "off" : "auto";
    const QString pg = iniValue(ini, "vr", "pad_gyro", "off").trimmed().toLower();
    padGyro = (pg == "controller" || pg == "1") ? "controller" : (pg == "head" || pg == "2") ? "head" : "off";
    loadHeadInput(ini); // Native (lane wave4-headinput)

    // the VR client's spelling; anything else is its default, auto
    headsetLanguage = normalizeLanguage(iniValue(ini, "ui", "language", "auto"));

    // Native (lane launcher-bundle, PLAN 6.7): the rest, as the VR client reads them. Native (1.3.3): active
    // lines only, as the client does: a commented-out line is an older version's default (1.3.2 wrote
    // "#depth_source = zipdepth" where the default is zipdepth)
    m_vr.clear();
    for (const VrKey& k : kVrKeys) {
        const QString id = QLatin1String(k.id);
        const int dot = id.indexOf('.');
        QString v = iniValue(ini, id.left(dot), id.mid(dot + 1), vrDefault(k), false);
        // Native (lane laser-mouse): a key older versions drop when they save (ui/settings.c KEEP_KEYS): with no
        // line for it in config.ini at all, set or commented out, the VR client takes config.keep.ini's, so the
        // page shows that one too
        static const QString kNone = QStringLiteral("\x01none");
        if (isKeepKey(id) && iniValue(ini, id.left(dot), id.mid(dot + 1), kNone) == kNone) {
            v = iniValue(MlxrHandoff::nativeConfigDir() + "/config.keep.ini", id.left(dot), id.mid(dot + 1), v, false);
        }
        m_vr[id] = vrNormalize(id, v);
    }
    m_iniVr = m_vr;

    m_iniPerfOverlay = perfOverlay;
    m_iniRenderMode = renderMode;
    m_iniStrength = strength;
    m_iniStrengthDefault = strengthIsDefault;
    m_iniConvergence = convergence;
    m_iniConvergenceDefault = convergenceIsDefault;
    m_iniEyeBalance = eyeBalance;
    m_iniBackgroundDim = backgroundDim;
    m_iniVoidColor = voidColor;
    m_iniStereoSource = stereoSource;
    m_iniSbsFull = sbsFull;
    m_iniAspect = aspect;
    m_iniEdgeSharpness = edgeSharpness;
    m_iniMotionReset = motionReset;
    m_iniDepthScale = depthScale;
    m_iniDepthGlobal = depthGlobal;
    m_iniFlip = flipFaceButtons;
    m_iniKeymap = keyboardKeymap;
    m_iniNotices = notices;
    m_iniScrollSpeed = scrollSpeed;
    m_iniZoom = zoom;
    m_iniControllerModel = controllerModel;
    m_iniDoff = doffDisconnect;
    m_iniIdle = idleDisconnect;
    m_iniBitrateWifi = bitrateWifi;
    m_iniBitrateAdapter = bitrateAdapter;
    m_iniBitrateWired = bitrateWired;
    m_iniBitrateUsb = bitrateUsb;
    m_iniRfiIdr = rfiIdrMs;
    m_iniFailover = pathFailover;
    m_iniFailoverBurst = failoverBurstMs;
    m_iniPadMouseChord = padMouseChord;
    m_iniPadMouseScroll = padMouseScroll;
    m_iniPadArbitration = padArbitration;
    m_iniHeadsetLanguage = headsetLanguage;
    m_iniPadCard = padCard;
    m_iniFirstRunShown = firstRunShown;
    m_iniLightgun = lightgun;
    m_iniPadGyro = padGyro;
}

void MlxrPrefs::save()
{
    QSettings s;
    s.setValue("mlxr/frame_pacing", framePacing);
    s.setValue("mlxr/ultra_low_latency", ultraLowLatency);
    s.setValue("mlxr/virtual_display", virtualDisplay);
    s.setValue("mlxr/scale_factor", qBound(20, scaleFactor, 200));
    s.setValue("mlxr/custom_refresh_rate", customRefreshRate.trimmed());
    s.setValue("mlxr/match_headset_fps", matchHeadsetFps);
    s.setValue("mlxr/full_range", fullRange);
    s.setValue("mlxr/rumble", rumble);
    s.setValue("mlxr/deadzone", qBound(-20, deadzone, 20));
    s.setValue("mlxr/mouse_nav_buttons", mouseNavButtons);
    s.setValue("networkPath", networkPath);
    s.setValue("mlxr/clipboard_sync", clipboardSync);
    s.setValue("mlxr/quick_resume", quickResume);
    s.setValue("mlxr/preflight", preflight);
    dropPcvrKeys(s);
    s.setValue("mlxr/check_updates", checkUpdates);
    s.setValue("mlxr/on_start", onStart);
    s.setValue("mlxr/on_start_pc", onStartPc);
    s.setValue("mlxr/on_start_app", onStartApp);
    s.sync();

    // Only what changed here: the headset may have changed the others since (the cog saves the file)
    const QString ini = configIniPath();
    if (perfOverlay != m_iniPerfOverlay) {
        setIniValue(ini, "display", "stats", perfOverlay ? "true" : "false");
    }
    if (renderMode != m_iniRenderMode) {
        setIniValue(ini, "3d", "stereo", renderMode ? "true" : "false");
    }
    if (strength != m_iniStrength || strengthIsDefault != m_iniStrengthDefault) {
        setIniValue(ini, "3d", "separation", strengthIsDefault ? "-1" : QString::number(separationFromStrength(strength)));
    }
    if (convergence != m_iniConvergence || convergenceIsDefault != m_iniConvergenceDefault) {
        setIniValue(ini, "3d", "convergence", convergenceIsDefault ? "-1" : QString::number(qBound(0, convergence, 100)));
    }
    if (eyeBalance != m_iniEyeBalance) {
        setIniValue(ini, "3d", "eye_balance", QString::number(qBound(-100, eyeBalance, 100)));
    }
    if (backgroundDim != m_iniBackgroundDim) {
        setIniValue(ini, "vr", "background_dim", QString::number(qBound(0, backgroundDim, 100)));
    }
    if (voidColor != m_iniVoidColor) {
        setIniValue(ini, "vr", "void_color", voidColor);
    }
    if (stereoSource != m_iniStereoSource) {
        setIniValue(ini, "3d", "stereo_source", stereoSource);
    }
    if (sbsFull != m_iniSbsFull) {
        setIniValue(ini, "3d", "sbs_full", sbsFull ? "true" : "false");
    }
    if (aspect != m_iniAspect) {
        setIniValue(ini, "stream", "aspect", normalizeAspect(aspect));
    }
    if (edgeSharpness != m_iniEdgeSharpness) {
        setIniValue(ini, "3d", "edge_sharpness", QString::number(qBound(0, edgeSharpness, 100)));
    }
    if (motionReset != m_iniMotionReset) {
        setIniValue(ini, "3d", "motion_reset", QString::number(qBound(0, motionReset, 50)));
    }
    if (depthScale != m_iniDepthScale) {
        setIniValue(ini, "3d", "depth_scale", QString::number(qBound(0, depthScale, 200)));
    }
    if (depthGlobal != m_iniDepthGlobal) {
        setIniValue(ini, "3d", "depth_global", QString::number(qBound(0, depthGlobal, 200)));
    }
    if (flipFaceButtons != m_iniFlip) {
        setIniValue(ini, "vr", "flip_face_buttons", flipFaceButtons ? "true" : "false");
    }
    if (keyboardKeymap != m_iniKeymap) {
        setIniValue(ini, "vr", "keyboard_keymap", keyboardKeymap);
    }
    if (notices != m_iniNotices) {
        setIniValue(ini, "vr", "notices", notices);
    }
    if (scrollSpeed != m_iniScrollSpeed) {
        setIniValue(ini, "vr", "scroll_speed", QString::number(qBound(25, scrollSpeed, 400)));
    }
    if (zoom != m_iniZoom) {
        setIniValue(ini, "display", "zoom", QString::number(qBound(100, zoom, 400)));
    }
    if (controllerModel != m_iniControllerModel) {
        setIniValue(ini, "vr", "controller_model", controllerModel);
    }
    if (doffDisconnect != m_iniDoff) {
        setIniValue(ini, "stream", "doff_disconnect", QString::number(qBound(0, doffDisconnect, 3600)));
    }
    if (idleDisconnect != m_iniIdle) {
        setIniValue(ini, "stream", "idle_disconnect", QString::number(qBound(0, idleDisconnect, 1440)));
    }
    // Native (lane wave4b-abr)
    const auto writeBitrate = [&ini](const char* key, int now, int was) {
        if (now != was) setIniValue(ini, "stream", key, QString::number(now <= 0 ? 0 : qBound(500, now, 500000)));
    };
    writeBitrate("bitrate_wifi", bitrateWifi, m_iniBitrateWifi);
    writeBitrate("bitrate_adapter", bitrateAdapter, m_iniBitrateAdapter);
    writeBitrate("bitrate_wired", bitrateWired, m_iniBitrateWired);
    writeBitrate("bitrate_usb", bitrateUsb, m_iniBitrateUsb);
    if (rfiIdrMs != m_iniRfiIdr) {
        setIniValue(ini, "stream", "rfi_idr_ms", QString::number(qBound(0, rfiIdrMs, 5000)));
    }
    if (pathFailover != m_iniFailover) {
        setIniValue(ini, "stream", "failover", pathFailover ? "on" : "off");
    }
    if (failoverBurstMs != m_iniFailoverBurst) {
        setIniValue(ini, "stream", "failover_burst_ms", QString::number(qBound(500, failoverBurstMs, 9000)));
    }
    if (padMouseChord != m_iniPadMouseChord) {
        setIniValue(ini, "vr", "pad_mouse_chord", padMouseChord);
    }
    if (padMouseScroll != m_iniPadMouseScroll) {
        setIniValue(ini, "vr", "pad_mouse_scroll", padMouseScroll);
    }
    if (padArbitration != m_iniPadArbitration) {
        setIniValue(ini, "vr", "pad_arbitration", padArbitration);
    }
    if (headsetLanguage != m_iniHeadsetLanguage) {
        setIniValue(ini, "ui", "language", normalizeLanguage(headsetLanguage));
    }
    if (padCard != m_iniPadCard) {
        setIniValue(ini, "vr", "pad_card", padCard);
    }
    if (firstRunShown != m_iniFirstRunShown) {
        setIniValue(ini, "vr", "first_run_shown", firstRunShown ? "true" : "false");
    }
    if (lightgun != m_iniLightgun) {
        setIniValue(ini, "vr", "lightgun", lightgun);
    }
    if (padGyro != m_iniPadGyro) {
        setIniValue(ini, "vr", "pad_gyro", padGyro);
    }
    // Native (lane launcher-bundle, PLAN 6.7)
    for (auto it = m_vr.constBegin(); it != m_vr.constEnd(); ++it) {
        if (it.value() != m_iniVr.value(it.key())) {
            const int dot = it.key().indexOf('.');
            setIniValue(ini, it.key().left(dot), it.key().mid(dot + 1), it.value());
            // Native (lane laser-mouse): and its copy in config.keep.ini, where there is one, so an older
            // version's save of config.ini does not bring back the value the copy had before this change
            const QString keep = MlxrHandoff::nativeConfigDir() + "/config.keep.ini";
            if (isKeepKey(it.key()) && QFile::exists(keep)) {
                setIniValue(keep, it.key().left(dot), it.key().mid(dot + 1), it.value());
            }
        }
    }
    m_iniVr = m_vr;
    saveHeadInput(ini); // Native (lane wave4-headinput)
    m_iniPerfOverlay = perfOverlay;
    m_iniRenderMode = renderMode;
    m_iniStrength = strength;
    m_iniStrengthDefault = strengthIsDefault;
    m_iniConvergence = convergence;
    m_iniConvergenceDefault = convergenceIsDefault;
    m_iniEyeBalance = eyeBalance;
    m_iniBackgroundDim = backgroundDim;
    m_iniVoidColor = voidColor;
    m_iniStereoSource = stereoSource;
    m_iniSbsFull = sbsFull;
    m_iniAspect = aspect;
    m_iniEdgeSharpness = edgeSharpness;
    m_iniMotionReset = motionReset;
    m_iniDepthScale = depthScale;
    m_iniDepthGlobal = depthGlobal;
    m_iniFlip = flipFaceButtons;
    m_iniKeymap = keyboardKeymap;
    m_iniNotices = notices;
    m_iniScrollSpeed = scrollSpeed;
    m_iniZoom = zoom;
    m_iniControllerModel = controllerModel;
    m_iniDoff = doffDisconnect;
    m_iniIdle = idleDisconnect;
    m_iniBitrateWifi = bitrateWifi;
    m_iniBitrateAdapter = bitrateAdapter;
    m_iniBitrateWired = bitrateWired;
    m_iniBitrateUsb = bitrateUsb;
    m_iniRfiIdr = rfiIdrMs;
    m_iniFailover = pathFailover;
    m_iniFailoverBurst = failoverBurstMs;
    m_iniPadMouseChord = padMouseChord;
    m_iniPadMouseScroll = padMouseScroll;
    m_iniPadArbitration = padArbitration;
    m_iniHeadsetLanguage = headsetLanguage;
    m_iniPadCard = padCard;
    m_iniFirstRunShown = firstRunShown;
    m_iniLightgun = lightgun;
    m_iniPadGyro = padGyro;
}

// ---- Native (lane launcher-bundle, PLAN 6.4): the On start rows ------------------------------------------------

bool MlxrPrefs::fullKeyboardFound() const
{
    const QString env = qEnvironmentVariable("MLXR_FULL_KEYBOARD");
    if (!env.isEmpty()) return QFileInfo(env).isExecutable();
    if (QFileInfo(QDir::homePath() + QStringLiteral("/.local/bin/framekeyboard")).isExecutable()) return true;
    const QStringList pids = QDir(QStringLiteral("/proc")).entryList({QStringLiteral("[0-9]*")}, QDir::Dirs);
    for (const QString& pid : pids) {
        QFile f(QStringLiteral("/proc/%1/comm").arg(pid));
        if (f.open(QIODevice::ReadOnly) && f.readAll().trimmed() == "framekeyboard") return true;
    }
    return false;
}

QVariantList MlxrPrefs::onStartChoices() const
{
    QVariantList out;
    QSettings settings;
    const int n = settings.beginReadArray("hosts");
    for (int i = 0; i < n; i++) {
        settings.setArrayIndex(i);
        NvComputer c(settings);
        for (const NvApp& a : c.appList) {
            out << QVariantMap { { "pc", c.name }, { "app", a.name } };
        }
    }
    settings.endArray();
    return out;
}

QString MlxrPrefs::lastPc() const
{
    return QSettings().value("mlxr/last_pc", "").toString();
}

QString MlxrPrefs::normalizeLanguage(const QString& v)
{
    static const QRegularExpression re(QStringLiteral("^([A-Za-z]{2,3})(?:[-_]([A-Za-z]{2,4}))?$"));
    const QRegularExpressionMatch m = re.match(v.trimmed());
    if (!m.hasMatch()) {
        return QStringLiteral("auto");
    }
    const QString lang = m.captured(1).toLower();
    return m.captured(2).isEmpty() ? lang : lang + "-" + m.captured(2).toUpper();
}

void MlxrPrefs::reloadAll()
{
    load();
    emit changed();
}

QVector<MlxrPrefs::IniEntry> MlxrPrefs::profileIniEntries() const
{
    // The same text save() writes for each of these keys
    return {
        { "display", "stats", perfOverlay ? "true" : "false" },
        { "3d", "stereo", renderMode ? "true" : "false" },
        { "3d", "separation", strengthIsDefault ? QString("-1") : QString::number(separationFromStrength(strength)) },
        { "3d", "convergence", convergenceIsDefault ? QString("-1") : QString::number(qBound(0, convergence, 100)) },
        { "3d", "edge_sharpness", QString::number(qBound(0, edgeSharpness, 100)) },
        { "3d", "motion_reset", QString::number(qBound(0, motionReset, 50)) },
        { "3d", "depth_scale", QString::number(qBound(0, depthScale, 200)) },
        { "3d", "depth_global", QString::number(qBound(0, depthGlobal, 200)) },
        { "3d", "stereo_source", stereoSource },
        { "3d", "sbs_full", sbsFull ? "true" : "false" },
        { "stream", "rfi_idr_ms", QString::number(qBound(0, rfiIdrMs, 5000)) },
        { "3d", "eye_balance", QString::number(qBound(-100, eyeBalance, 100)) },
        { "stream", "bitrate_wifi", QString::number(bitrateWifi <= 0 ? 0 : qBound(500, bitrateWifi, 500000)) },
        { "stream", "bitrate_adapter", QString::number(bitrateAdapter <= 0 ? 0 : qBound(500, bitrateAdapter, 500000)) },
        { "stream", "bitrate_wired", QString::number(bitrateWired <= 0 ? 0 : qBound(500, bitrateWired, 500000)) },
        { "stream", "bitrate_usb", QString::number(bitrateUsb <= 0 ? 0 : qBound(500, bitrateUsb, 500000)) },
        { "vr", "lightgun", lightgun },
        { "vr", "pad_gyro", padGyro },
        { "vr", "flip_face_buttons", flipFaceButtons ? "true" : "false" },
        { "vr", "notices", notices },
        { "vr", "scroll_speed", QString::number(qBound(25, scrollSpeed, 400)) },
        { "stream", "doff_disconnect", QString::number(qBound(0, doffDisconnect, 3600)) },
        { "stream", "idle_disconnect", QString::number(qBound(0, idleDisconnect, 1440)) },
        { "vr", "pad_mouse_chord", padMouseChord },
        { "vr", "pad_mouse_scroll", padMouseScroll },
        { "vr", "pad_arbitration", padArbitration },
        // the table's keys a profile holds (profileVrIds)
        { "vr", "pad_deadzone_left", m_vr.value("vr.pad_deadzone_left") },
        { "vr", "pad_deadzone_right", m_vr.value("vr.pad_deadzone_right") },
        { "vr", "pad_trigger_left", m_vr.value("vr.pad_trigger_left") },
        { "vr", "pad_trigger_right", m_vr.value("vr.pad_trigger_right") },
        { "vr", "pad_curve_left", m_vr.value("vr.pad_curve_left") },
        { "vr", "pad_curve_right", m_vr.value("vr.pad_curve_right") },
        { "vr", "pad_rumble_left", m_vr.value("vr.pad_rumble_left") },
        { "vr", "pad_rumble_right", m_vr.value("vr.pad_rumble_right") },
        { "vr", "gyro_mouse", m_vr.value("vr.gyro_mouse") },
        { "vr", "gyro_mouse_speed", m_vr.value("vr.gyro_mouse_speed") },
        { "vr", "pad_trackpad", m_vr.value("vr.pad_trackpad") },
        { "vr", "motion_aim", m_vr.value("vr.motion_aim") },
        { "vr", "motion_aim_speed", m_vr.value("vr.motion_aim_speed") },
        { "vr", "point_hand", m_vr.value("vr.point_hand") },
        { "vr", "controllers_start", m_vr.value("vr.controllers_start") },
        { "vr", "motion_aim_vertical", m_vr.value("vr.motion_aim_vertical") },
        { "vr", "motion_aim_accel", m_vr.value("vr.motion_aim_accel") },
        { "vr", "motion_aim_deadzone", m_vr.value("vr.motion_aim_deadzone") },
        { "vr", "stick_mouse_speed", m_vr.value("vr.stick_mouse_speed") },
        { "vr", "type_text", m_vr.value("vr.type_text") },
        { "stream", "lower_bitrate_offer", m_vr.value("stream.lower_bitrate_offer") },
        { "stream", "reconnect_longer", m_vr.value("stream.reconnect_longer") },
        { "stream", "reconnect_wake", m_vr.value("stream.reconnect_wake") },
        { "3d", "steady_depth", m_vr.value("3d.steady_depth") },
        { "3d", "swap_eyes", m_vr.value("3d.swap_eyes") },
        { "screen", "shape", m_vr.value("screen.shape") },
    };
}

// Native (lane wave4-headinput): the head and pointer input keys, read as the VR client reads them
// (ui/settings.c: a switch takes true/1/on/yes, a number is held to its range and anything else is
// its default) and written only when this page changed them
void MlxrPrefs::loadHeadInput(const QString& ini)
{
    headLook = iniBool(iniValue(ini, "vr", "head_look", "false"));
    bool pxOk = false;
    const int px = iniValue(ini, "vr", "head_look_px_deg", "8").trimmed().toInt(&pxOk);
    headLookPxDeg = pxOk ? qBound(1, px, 30) : 8;
    opentrack = iniBool(iniValue(ini, "vr", "opentrack", "false"));
    opentrackHost = iniValue(ini, "vr", "opentrack_host", "").trimmed();
    bool portOk = false;
    const int port = iniValue(ini, "vr", "opentrack_port", "4242").trimmed().toInt(&portOk);
    opentrackPort = portOk && port >= 1 && port <= 65535 ? port : 4242;
    m_iniHeadLook = headLook;
    m_iniHeadLookPxDeg = headLookPxDeg;
    m_iniOpentrack = opentrack;
    m_iniOpentrackHost = opentrackHost;
    m_iniOpentrackPort = opentrackPort;
    const QString ps = iniValue(ini, "vr", "pointer_source", "controller").trimmed().toLower();
    pointerSource = (ps == "head" || ps == "1") ? "head" : (ps == "gaze" || ps == "2") ? "gaze" : "controller";
    m_iniPointerSource = pointerSource;
    // Native (lane headinput-finish, PLAN 4b.10)
    const QString mm = iniValue(ini, "vr", "mouse_mode", "absolute").trimmed().toLower();
    mouseMode = (mm == "relative" || mm == "1") ? "relative" : "absolute";
    m_iniMouseMode = mouseMode;
    backAsGuide = iniBool(iniValue(ini, "vr", "back_as_guide", "false"));
    m_iniBackAsGuide = backAsGuide;
    // Native (lane a11y-tab): the dwell click, as ui/settings.c reads it: 0 or less off, else 400..2000;
    // anything unreadable is the default, off
    bool dwellOk = false;
    const int dwell = iniValue(ini, "vr", "head_dwell_ms", "0").trimmed().toInt(&dwellOk);
    headDwellMs = !dwellOk || dwell <= 0 ? 0 : qBound(400, dwell, 2000);
    m_iniHeadDwellMs = headDwellMs;
    // Native (lane a11y-2): the head and eye pointer's dot size, as ui/settings.c reads it (50..300,
    // anything unreadable the default, 100)
    bool dotOk = false;
    const int dot = iniValue(ini, "vr", "assist_dot_size", "100").trimmed().toInt(&dotOk);
    assistDotSize = dotOk ? qBound(50, dot, 300) : 100;
    m_iniAssistDotSize = assistDotSize;
    assistHeadsetButton = iniBool(iniValue(ini, "vr", "assist_headset_button", "false"));
    m_iniAssistHeadsetButton = assistHeadsetButton;
    // Native (lane radial-dwell): the dwell click's style, as ui/settings.c reads it (a name or its index)
    const QString ds = iniValue(ini, "vr", "assist_dwell_style", "simple").trimmed().toLower();
    assistDwellStyle = (ds == "radial" || ds == "1") ? "radial" : "simple";
    m_iniAssistDwellStyle = assistDwellStyle;
}

void MlxrPrefs::saveHeadInput(const QString& ini)
{
    if (headLook != m_iniHeadLook) {
        setIniValue(ini, "vr", "head_look", headLook ? "true" : "false");
    }
    if (headLookPxDeg != m_iniHeadLookPxDeg) {
        setIniValue(ini, "vr", "head_look_px_deg", QString::number(qBound(1, headLookPxDeg, 30)));
    }
    if (opentrack != m_iniOpentrack) {
        setIniValue(ini, "vr", "opentrack", opentrack ? "true" : "false");
    }
    if (opentrackHost.trimmed() != m_iniOpentrackHost) {
        setIniValue(ini, "vr", "opentrack_host", opentrackHost.trimmed());
    }
    if (opentrackPort != m_iniOpentrackPort) {
        setIniValue(ini, "vr", "opentrack_port", QString::number(opentrackPort >= 1 && opentrackPort <= 65535 ? opentrackPort : 4242));
    }
    m_iniHeadLook = headLook;
    m_iniHeadLookPxDeg = headLookPxDeg;
    m_iniOpentrack = opentrack;
    m_iniOpentrackHost = opentrackHost.trimmed();
    m_iniOpentrackPort = opentrackPort;
    if (pointerSource != m_iniPointerSource) {
        setIniValue(ini, "vr", "pointer_source", pointerSource);
    }
    m_iniPointerSource = pointerSource;
    if (mouseMode != m_iniMouseMode) {
        setIniValue(ini, "vr", "mouse_mode", mouseMode == "relative" ? "relative" : "absolute");
    }
    m_iniMouseMode = mouseMode;
    if (backAsGuide != m_iniBackAsGuide) {
        setIniValue(ini, "vr", "back_as_guide", backAsGuide ? "true" : "false");
    }
    m_iniBackAsGuide = backAsGuide;
    if (headDwellMs != m_iniHeadDwellMs) {
        setIniValue(ini, "vr", "head_dwell_ms", QString::number(headDwellMs <= 0 ? 0 : qBound(400, headDwellMs, 2000)));
    }
    m_iniHeadDwellMs = headDwellMs;
    if (assistDotSize != m_iniAssistDotSize) {
        setIniValue(ini, "vr", "assist_dot_size", QString::number(qBound(50, assistDotSize, 300)));
    }
    m_iniAssistDotSize = assistDotSize;
    if (assistHeadsetButton != m_iniAssistHeadsetButton) {
        setIniValue(ini, "vr", "assist_headset_button", assistHeadsetButton ? "true" : "false");
    }
    m_iniAssistHeadsetButton = assistHeadsetButton;
    if (assistDwellStyle != m_iniAssistDwellStyle) {
        setIniValue(ini, "vr", "assist_dwell_style", assistDwellStyle == "radial" ? "radial" : "simple");
    }
    m_iniAssistDwellStyle = assistDwellStyle;
}

int MlxrPrefs::headsetMaxFps() const
{
    return MlxrHandoff::kMaxHeadsetFps;
}

double MlxrPrefs::refreshRate() const
{
    bool ok = false;
    const double r = customRefreshRate.trimmed().toDouble(&ok);
    if (!ok || r < 10.0) {
        return 0;
    }
    return qMin(r, double(headsetMaxFps()));
}

QStringList MlxrPrefs::clientArgs() const
{
    QStringList a;
    if (framePacing != "balanced") {
        a << "--pacing" << framePacing;
    }
    if (ultraLowLatency) {
        a << "--video-priority" << "rt";
    }
    if (virtualDisplay) {
        a << "--virtual-display";
    }
    if (scaleFactor != 100) {
        a << "--scale-factor" << QString::number(qBound(20, scaleFactor, 200));
    }
    if (const double r = refreshRate(); r > 0) {
        a << "--refresh-rate" << QString::number(r, 'f', 3).remove(QRegularExpression("\\.?0+$"));
    }
    else if (matchHeadsetFps) {
        a << "--fps" << "match"; // the VR client resolves the headset's rate before the launch
    }
    if (fullRange) {
        a << "--full-range";
    }
    if (!rumble) {
        a << "--no-rumble";
    }
    if (deadzone != 0) {
        a << "--deadzone" << QString::number(deadzone);
    }
    if (!mouseNavButtons) {
        a << "--no-mouse-nav-buttons";
    }
    if (clipboardSync) {
        a << "--clipboard-sync";
    }
    return a;
}

// ---- the headset's Wi-Fi, for the Network connection row -------------------------------

QString MlxrPrefs::wifiLabelFromIw(const QString& iw)
{
    // Interface blocks: "Interface wlan0" ... "ssid X" ... "type managed" ... "channel 140 (5700 MHz)"
    QString ssid, type;
    int mhz = 0;
    QString found;
    auto finish = [&]() {
        if (found.isEmpty() && type == "managed" && !ssid.isEmpty()) {
            const QString band = mhz <= 0 ? QString() : mhz < 3000 ? "2.4 GHz" : mhz < 5925 ? "5 GHz" : "6 GHz";
            found = band.isEmpty() ? QString("Wi-Fi (%1)").arg(ssid) : QString("Wi-Fi (%1, %2)").arg(ssid, band);
        }
        ssid.clear();
        type.clear();
        mhz = 0;
    };
    static const QRegularExpression chan("^channel\\s+\\d+\\s+\\((\\d+)\\s*MHz\\)");
    for (const QString& raw : iw.split('\n')) {
        const QString t = raw.trimmed();
        if (t.startsWith("Interface ") || t.startsWith("Unnamed/") || t.startsWith("phy#")) {
            finish();
        }
        else if (t.startsWith("ssid ")) {
            ssid = t.mid(5).trimmed();
        }
        else if (t.startsWith("type ")) {
            type = t.mid(5).trimmed();
        }
        else if (const QRegularExpressionMatch m = chan.match(t); m.hasMatch()) {
            mhz = m.captured(1).toInt();
        }
    }
    finish();
    return found.isEmpty() ? QString("Wi-Fi") : found;
}

QString MlxrPrefs::wifiLabel() const
{
    QString text;
    const QString file = qEnvironmentVariable("MLXR_LAUNCHER_IW_FILE");
    if (!file.isEmpty()) {
        QFile f(file);
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            text = QString::fromUtf8(f.readAll());
        }
    }
    else {
        QProcess p;
        QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
        env.remove("LD_LIBRARY_PATH");
        p.setProcessEnvironment(env);
        p.start("iw", { "dev" });
        if (p.waitForFinished(1500)) {
            text = QString::fromUtf8(p.readAllStandardOutput());
        }
        else {
            p.kill();
            p.waitForFinished(500);
        }
    }
    const QString label = wifiLabelFromIw(text);
    qInfo().noquote() << "MLXR_LAUNCHER_WIFI:" << label;
    return label;
}

// ---- config.ini ----------------------------------------------------------------------

static QRegularExpression keyLine(const QString& key)
{
    return QRegularExpression("^\\s*(#\\s*)?" + QRegularExpression::escape(key) + "\\s*=\\s*(.*?)\\s*$");
}

QString MlxrPrefs::iniValue(const QString& path, const QString& section, const QString& key, const QString& def,
                            bool commentedCounts)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return def;
    }
    const QRegularExpression re = keyLine(key);
    QString cur, commented, activeVal;
    bool haveCommented = false, haveActive = false;
    for (const QString& raw : QString::fromUtf8(f.readAll()).split('\n')) {
        const QString line = raw.trimmed();
        if (line.startsWith('[') && line.endsWith(']')) {
            cur = line.mid(1, line.size() - 2).trimmed();
            continue;
        }
        if (cur.compare(section, Qt::CaseInsensitive) != 0) {
            continue;
        }
        const QRegularExpressionMatch m = re.match(raw);
        if (!m.hasMatch()) {
            continue;
        }
        if (m.captured(1).isEmpty()) {
            activeVal = m.captured(2); // an active line wins (the last one, as the VR client reads them in order)
            haveActive = true;
            continue;
        }
        if (!haveCommented) {
            commented = m.captured(2);
            haveCommented = true;
        }
    }
    return haveActive ? activeVal : haveCommented && commentedCounts ? commented : def;
}

bool MlxrPrefs::setIniValue(const QString& path, const QString& section, const QString& key, const QString& value)
{
    QStringList lines;
    {
        QFile f(path);
        if (f.open(QIODevice::ReadOnly | QIODevice::Text)) {
            lines = QString::fromUtf8(f.readAll()).split('\n');
            if (!lines.isEmpty() && lines.last().isEmpty()) {
                lines.removeLast();
            }
        }
    }
    const QRegularExpression re = keyLine(key);
    const QString want = key + " = " + value;
    QString cur;
    int sectionEnd = -1, active = -1, commented = -1;
    bool inSection = false;
    for (int i = 0; i < lines.size(); i++) {
        const QString t = lines[i].trimmed();
        if (t.startsWith('[') && t.endsWith(']')) {
            inSection = t.mid(1, t.size() - 2).trimmed().compare(section, Qt::CaseInsensitive) == 0;
            if (inSection) {
                sectionEnd = i + 1;
            }
            continue;
        }
        if (!inSection) {
            continue;
        }
        if (!t.isEmpty()) {
            sectionEnd = i + 1;
        }
        const QRegularExpressionMatch m = re.match(lines[i]);
        if (m.hasMatch()) {
            if (m.captured(1).isEmpty()) {
                active = i;
            }
            else if (commented < 0) {
                commented = i;
            }
        }
    }
    if (active >= 0) {
        lines[active] = want;
    }
    else if (commented >= 0) {
        lines[commented] = want;
    }
    else if (sectionEnd >= 0) {
        lines.insert(sectionEnd, want);
    }
    else {
        if (!lines.isEmpty() && !lines.last().trimmed().isEmpty()) {
            lines << QString();
        }
        lines << "[" + section + "]" << want;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    const bool existed = QFileInfo::exists(path);
    QSaveFile out(path);
    if (!out.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }
    out.write((lines.join('\n') + "\n").toUtf8());
    if (!out.commit()) {
        return false;
    }
    if (!existed) {
        QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    }
    return true;
}

// Native (1.4.0): whether the session left out some of the online CPUs (SteamOS 0.5.11 starts Steam apps on CPUs 0-4
// of the Frame's 8). The launcher has the session's own mask (it never widens it), the same one the VR client starts
// with; only then is Use all CPU cores shown
bool MlxrPrefs::cpuLimited() const
{
    cpu_set_t set;
    CPU_ZERO(&set);
    const long online = sysconf(_SC_NPROCESSORS_ONLN);
    if (sched_getaffinity(0, sizeof set, &set) != 0 || online <= 0 || online > CPU_SETSIZE) return false;
    int n = 0;
    for (int c = 0; c < online; c++) n += CPU_ISSET(c, &set) ? 1 : 0;
    return n > 0 && n < online;
}
