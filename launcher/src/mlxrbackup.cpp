// Moonlight XR Native launcher: see mlxrbackup.h. GPLv3.
#include "mlxrbackup.h"
#include "mlxrbindings.h"
#include "mlxrhandoff.h"
#include "mlxrprefs.h"
#include "mlxrprofiles.h"

#include "settings/streamingpreferences.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>

#include <cmath>

namespace {

const char* const kApp = "Moonlight XR Settings";
const int kVersion = 1;
const qint64 kMaxFile = 512 * 1024;
const qint64 kMaxBindings = 64 * 1024;

// ---- what a backup holds: allow lists, nothing else is read or written ---------------------------------

// The launcher's own settings (QSettings). kind 'b' bool, 'i' int in lo..hi, 's' text matching pattern.
// Not here, on purpose: certificate, key, hosts (the pairing and the PCs), mlxr/last_pc, mlxr/on_start_pc and
// mlxr/on_start_app (PC names), the profile bookkeeping, the update check's and first run's state.
struct Own {
    const char* key;
    char kind;
    int lo, hi;
    const char* pattern;
};
const Own kOwn[] = {
    { "width", 'i', 256, 8192, nullptr },
    { "height", 'i', 256, 8192, nullptr },
    { "fps", 'i', 10, 1000, nullptr },
    { "bitrate", 'i', 500, 500000, nullptr },
    { "unlockbitrate", 'b', 0, 0, nullptr },
    { "vsync", 'b', 0, 0, nullptr },
    { "gameopts", 'b', 0, 0, nullptr },
    { "hostaudio", 'b', 0, 0, nullptr },
    { "multicontroller", 'b', 0, 0, nullptr },
    { "mdns", 'b', 0, 0, nullptr },
    { "quitAppAfter", 'b', 0, 0, nullptr },
    { "mouseacceleration", 'b', 0, 0, nullptr },
    { "abstouchmode", 'b', 0, 0, nullptr },
    { "framepacing", 'b', 0, 0, nullptr },
    { "connwarnings", 'b', 0, 0, nullptr },
    { "richpresence", 'b', 0, 0, nullptr },
    { "gamepadmouse", 'b', 0, 0, nullptr },
    { "packetsize", 'i', 0, 65535, nullptr },
    { "detectnetblocking", 'b', 0, 0, nullptr },
    { "showperfoverlay", 'b', 0, 0, nullptr },
    { "audiocfg", 'i', 0, 2, nullptr },
    { "hdr", 'b', 0, 0, nullptr },
    { "yuv444", 'b', 0, 0, nullptr },
    { "videocfg", 'i', 0, 4, nullptr },
    { "videodec", 'i', 0, 2, nullptr },
    { "windowmode", 'i', 0, 2, nullptr },
    { "uidisplaymode", 'i', 0, 2, nullptr },
    { "language", 'i', 0, 100, nullptr },
    { "swapmousebuttons", 'b', 0, 0, nullptr },
    { "muteonfocusloss", 'b', 0, 0, nullptr },
    { "backgroundgamepad", 'b', 0, 0, nullptr },
    { "reversescroll", 'b', 0, 0, nullptr },
    { "swapfacebuttons", 'b', 0, 0, nullptr },
    { "capturesyskeys", 'i', 0, 2, nullptr },
    { "keepawake", 'b', 0, 0, nullptr },
    { "networkPath", 's', 0, 0, "auto|home|adapter|usb" },
    { "mlxr/frame_pacing", 's', 0, 0, "latency|balanced|smoothness" },
    { "mlxr/ultra_low_latency", 'b', 0, 0, nullptr },
    { "mlxr/virtual_display", 'b', 0, 0, nullptr },
    { "mlxr/scale_factor", 'i', 20, 200, nullptr },
    { "mlxr/custom_refresh_rate", 's', 0, 0, "(\\d{2,3}(\\.\\d{1,3})?)?" },
    { "mlxr/match_headset_fps", 'b', 0, 0, nullptr },
    { "mlxr/full_range", 'b', 0, 0, nullptr },
    { "mlxr/rumble", 'b', 0, 0, nullptr },
    { "mlxr/deadzone", 'i', -20, 20, nullptr },
    { "mlxr/mouse_nav_buttons", 'b', 0, 0, nullptr },
    { "mlxr/clipboard_sync", 'b', 0, 0, nullptr },
    { "mlxr/quick_resume", 'b', 0, 0, nullptr },
    { "mlxr/preflight", 'b', 0, 0, nullptr },
    { "mlxr/check_updates", 'b', 0, 0, nullptr },
    { "mlxr/on_start", 's', 0, 0, "none|desktop|app" },
};

// config.ini: the keys of MlxrPrefs' table (vrKeyTable()) and these, which have rows of their own.
// Not here: [stream] host and app, [vr] opentrack_host (a PC's address), [debug], what the headset keeps by itself,
// [vr] eye_calibration (made for one person's eyes in one headset)
// and the [screen.<hash>] sections of single apps (they are keyed by PC and app). Their looks,
// [screen.look.<hash>], are a part of their own ("looks"), there when there are any.
const char* const kIniKeys[] = {
    "stream.aspect", "stream.resolution", "stream.custom_width", "stream.custom_height", "stream.fps",
    "stream.bitrate_kbps", "stream.codec", "stream.network_path",
    "stream.doff_disconnect", "stream.idle_disconnect", "stream.bitrate_wifi", "stream.bitrate_adapter",
    "stream.bitrate_wired", "stream.bitrate_usb", "stream.rfi_idr_ms", "stream.failover", "stream.failover_burst_ms",
    "vr.keyboard_keymap", "vr.controller_model", "vr.flip_face_buttons", "vr.pad_mouse_chord", "vr.pad_mouse_scroll",
    "vr.pad_arbitration", "vr.pad_gyro", "vr.notices", "vr.lightgun", "vr.scroll_speed", "vr.background_dim",
    "vr.void_color", "vr.first_run_shown", "vr.pad_card", "vr.head_look", "vr.head_look_px_deg", "vr.opentrack",
    "vr.opentrack_port", "vr.pointer_source", "vr.mouse_mode", "vr.back_as_guide", "vr.head_dwell_ms",
    "vr.assist_dot_size", "vr.assist_headset_button", "vr.assist_dwell_style", "vr.steam_controller_pointer",
    "vr.env_res_auto", "display.zoom", "display.stats", "screen.height_cm", "screen.azimuth_deg", "screen.tilt_deg",
    "screen.rotate_deg", "3d.separation", "3d.convergence", "3d.stereo", "3d.eye_balance", "3d.stereo_source",
    "3d.sbs_full", "3d.edge_sharpness", "3d.depth_scale", "3d.depth_global", "3d.motion_reset", "3d.steady_depth",
    "3d.ipd_aware", "ui.language", "rooms.room_4_brightness", "rooms.room_4_glow", "rooms.room_4_light",
    "rooms.room_4_screen", "rooms.room_4_seat", "rooms.room_5_brightness", "rooms.room_5_glow", "rooms.room_5_light",
    "rooms.room_5_screen", "rooms.room_5_seat", "rooms.room_6_brightness", "rooms.room_6_glow", "rooms.room_6_light",
    "rooms.room_6_screen", "rooms.room_6_seat", "screen.split_two", "screen.split_three", "screen.split_wide",
    "vr.passthrough_window_place",
};

QStringList iniIds()
{
    QStringList ids;
    for (const QString& line : MlxrPrefs::vrKeyTable()) {
        ids << line.section(' ', 0, 0);
    }
    for (const char* k : kIniKeys) {
        if (!ids.contains(QLatin1String(k))) {
            ids << QLatin1String(k);
        }
    }
    return ids;
}

// A config.ini value as these keys take them: one short word, a number, a size, a ratio or a colour
bool iniValueOk(const QString& v)
{
    static const QRegularExpression re("\\A[A-Za-z0-9_.:#+-]{0,64}\\z");
    return re.match(v).hasMatch();
}

// The same for one key: where the split screens are is a line of numbers (xr/core/xr_split.h splitFormat and
// splitFormatAuto, SPLIT_TEXT_MAX), and where the passthrough window is another (xr_passwin.h, PASSWIN_TEXT_MAX)
bool iniValueOk(const QString& id, const QString& v)
{
    static const QRegularExpression split("\\A(auto)?[0-9 ;-]*\\z"), place("\\A[0-9 -]{0,63}\\z");
    if (id == "vr.passthrough_window_place") {
        return place.match(v).hasMatch();
    }
    return id.startsWith("screen.split_") ? v.size() < 200 && split.match(v).hasMatch() : iniValueOk(v);
}

// Native (lane perapp-160): the apps' own looks, "hash" -> { key: value }. Which keys a look has is the VR client's
// (ui/settings.c LOOK_KEYS), and it ignores any other, so here a key is one word of the kind it writes.
const int kMaxLooks = 32;
const int kMaxLookKeys = 32;

bool lookOk(const QString& hash, const QJsonValue& v)
{
    static const QRegularExpression name("\\A[0-9a-f]{8}\\z"), key("\\A[a-z0-9_]{1,40}\\z");
    const QJsonObject o = v.toObject();
    if (!name.match(hash).hasMatch() || !v.isObject() || o.size() > kMaxLookKeys) {
        return false;
    }
    for (auto it = o.constBegin(); it != o.constEnd(); ++it) {
        if (!key.match(it.key()).hasMatch() || !it.value().isString() || !iniValueOk(it.value().toString())) {
            return false;
        }
    }
    return true;
}

bool textOk(const QString& t)
{
    for (const QChar c : t) {
        if (c.unicode() < 0x20 && c != '\n' && c != '\r' && c != '\t') {
            return false;
        }
    }
    return true;
}

// ---- files --------------------------------------------------------------------------------------------

struct Raw {
    QString path;
    bool existed = false;
    QByteArray data;
};

bool readRaw(const QString& path, Raw* r)
{
    r->path = path;
    QFile f(path);
    r->existed = f.exists();
    if (!r->existed) {
        return true;
    }
    if (!f.open(QIODevice::ReadOnly)) {
        return false;
    }
    r->data = f.readAll();
    return f.error() == QFileDevice::NoError;
}

bool writeRaw(const QString& path, const QByteArray& data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    const bool existed = QFileInfo::exists(path);
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
        return false;
    }
    if (!existed) {
        QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
    }
    return true;
}

bool putRaw(const Raw& r)
{
    Raw now;
    if (readRaw(r.path, &now) && now.existed == r.existed && now.data == r.data) {
        return true;
    }
    return r.existed ? writeRaw(r.path, r.data) : (QFile::remove(r.path) || !QFile::exists(r.path));
}

// The active lines of an ini text, "section.key" -> value (the last one wins, as the VR client reads them)
QMap<QString, QString> activeLines(const QByteArray& text)
{
    QMap<QString, QString> m;
    QString section;
    for (const QString& raw : QString::fromUtf8(text).split('\n')) {
        QString line = raw.trimmed();
        if (line.startsWith(QChar(0xFEFF))) {
            line = line.mid(1);
        }
        if (line.startsWith('[') && line.contains(']')) {
            section = line.mid(1, line.indexOf(']') - 1).trimmed().toLower();
            continue;
        }
        const int eq = line.indexOf('=');
        if (eq > 0 && !line.startsWith('#') && !line.startsWith(';')) {
            m.insert(section + "." + line.left(eq).trimmed().toLower(), line.mid(eq + 1).trimmed());
        }
    }
    return m;
}

const char* const kLookSection = "screen.look.";

QJsonObject looksIn(const QMap<QString, QString>& lines)
{
    QMap<QString, QJsonObject> looks;
    for (auto it = lines.constBegin(); it != lines.constEnd(); ++it) {
        const QString hash = it.key().section('.', 2, 2);
        const QString key = it.key().section('.', 3);
        if (!it.key().startsWith(kLookSection)) {
            continue;
        }
        QJsonObject o = looks.value(hash);
        o.insert(key, it.value());
        if (lookOk(hash, o) && (looks.contains(hash) || looks.size() < kMaxLooks)) {
            looks.insert(hash, o);
        }
    }
    QJsonObject out;
    for (auto it = looks.constBegin(); it != looks.constEnd(); ++it) {
        out.insert(it.key(), it.value());
    }
    return out;
}

// The looks of config.ini replaced with the backup's
bool putLooks(const QString& path, const QJsonObject& looks)
{
    Raw r;
    if (!readRaw(path, &r)) {
        return false;
    }
    if (looksIn(activeLines(r.data)) == looks) {
        return true;
    }
    QByteArrayList keep;
    bool in = false;
    for (const QByteArray& bytes : r.data.split('\n')) {
        const QString line = QString::fromUtf8(bytes).trimmed();
        if (line.startsWith('[') && line.contains(']')) {
            in = line.mid(1, line.indexOf(']') - 1).trimmed().toLower().startsWith(kLookSection);
        }
        if (!in) {
            keep << bytes;
        }
    }
    while (!keep.isEmpty() && keep.last().trimmed().isEmpty()) {
        keep.removeLast();
    }
    QByteArray text = keep.join('\n') + (keep.isEmpty() ? "" : "\n");
    for (auto it = looks.constBegin(); it != looks.constEnd(); ++it) {
        text += "\n[" + QByteArray(kLookSection) + it.key().toUtf8() + "]\n";
        const QJsonObject o = it.value().toObject();
        for (auto k = o.constBegin(); k != o.constEnd(); ++k) {
            text += k.key().toUtf8() + " = " + k.value().toString().toUtf8() + "\n";
        }
    }
    return writeRaw(path, text);
}

// Takes a key's active lines out, so that the default is in force again
bool dropIniKey(const QString& path, const QString& id)
{
    Raw r;
    if (!readRaw(path, &r) || !r.existed) {
        return !r.existed;
    }
    QByteArrayList keep;
    QString section;
    bool dropped = false;
    for (const QByteArray& bytes : r.data.split('\n')) {
        const QString line = QString::fromUtf8(bytes).trimmed();
        if (line.startsWith('[') && line.contains(']')) {
            section = line.mid(1, line.indexOf(']') - 1).trimmed().toLower();
        }
        const int eq = line.indexOf('=');
        if (eq > 0 && !line.startsWith('#') && !line.startsWith(';') &&
            section + "." + line.left(eq).trimmed().toLower() == id) {
            dropped = true;
            continue;
        }
        keep << bytes;
    }
    return !dropped || writeRaw(path, keep.join('\n'));
}

// ---- the launcher's settings --------------------------------------------------------------------------

// The stored value as the backup's JSON holds it, undefined when it is not one the key takes
QJsonValue ownValue(const Own& o, const QVariant& v)
{
    const QString s = v.toString();
    if (o.kind == 'b') {
        return s == "true" || s == "false" ? QJsonValue(s == "true") : QJsonValue(QJsonValue::Undefined);
    }
    if (o.kind == 'i') {
        bool ok = false;
        const int n = s.toInt(&ok);
        return ok && n >= o.lo && n <= o.hi ? QJsonValue(n) : QJsonValue(QJsonValue::Undefined);
    }
    const QRegularExpression re("\\A(?:" + QString::fromLatin1(o.pattern) + ")\\z");
    return re.match(s).hasMatch() ? QJsonValue(s) : QJsonValue(QJsonValue::Undefined);
}

bool ownJsonOk(const Own& o, const QJsonValue& v)
{
    if (o.kind == 'b') {
        return v.isBool();
    }
    if (o.kind == 'i') {
        const double d = v.toDouble();
        return v.isDouble() && d == std::floor(d) && d >= o.lo && d <= o.hi;
    }
    return v.isString() && !ownValue(o, v.toString()).isUndefined();
}

// ---- the file ------------------------------------------------------------------------------------------

QString compose(QJsonObject* out)
{
    QJsonObject settings;
    QSettings s;
    s.sync();
    for (const Own& o : kOwn) {
        if (s.contains(o.key)) {
            const QJsonValue v = ownValue(o, s.value(o.key));
            if (!v.isUndefined()) {
                settings.insert(o.key, v);
            }
        }
    }

    const QString dir = MlxrHandoff::nativeConfigDir();
    Raw ini, keep, bind;
    if (!readRaw(dir + "/config.ini", &ini) || !readRaw(dir + "/config.keep.ini", &keep) || !readRaw(dir + "/bindings.ini", &bind)) {
        return QObject::tr("The settings files could not be read.");
    }
    const QMap<QString, QString> lines = activeLines(ini.data);
    const QMap<QString, QString> kept = activeLines(keep.data);
    QJsonObject config;
    for (const QString& id : iniIds()) {
        QString v;
        if (lines.contains(id)) {
            v = lines.value(id);
        }
        else if (MlxrPrefs::isKeptKey(id) && kept.contains(id)) {
            v = kept.value(id);
        }
        else {
            continue;
        }
        if (iniValueOk(id, v)) {
            config.insert(id, v);
        }
    }

    QJsonObject flat;
    flat.insert("start_mode", MlxrHandoff::flatVrStartMode());
    flat.insert("flat_window", MlxrHandoff::flatVrWindowOn());

    out->insert("app", kApp);
    out->insert("version", kVersion);
    out->insert("settings", settings);
    out->insert("config", config);
    out->insert("flatvr", flat);
    const QJsonObject looks = looksIn(lines);
    if (!looks.isEmpty()) {   // a version without them refuses a part it does not know
        out->insert("looks", looks);
    }
    out->insert("profiles", MlxrProfiles::get()->backupProfiles());
    if (bind.existed) {
        const QString text = QString::fromUtf8(bind.data);
        if (bind.data.size() > kMaxBindings || text.toUtf8() != bind.data || !textOk(text)) {
            return QObject::tr("bindings.ini is too large or is not text.");
        }
        out->insert("bindings", text);
    }
    return QString();
}

// Every part of a read file, before anything is written
QString check(const QJsonObject& o)
{
    const QString bad = QObject::tr("This is not a settings backup, or it was changed.");
    if (o.value("app").toString() != kApp) {
        return bad;
    }
    if (o.value("version").toDouble() != kVersion) {
        return QObject::tr("This backup is from another version of the app.");
    }
    static const QStringList top = { "app", "version", "settings", "config", "flatvr", "profiles", "bindings", "looks" };
    for (const QString& k : o.keys()) {
        if (!top.contains(k)) {
            return bad;
        }
    }
    if (!o.value("settings").isObject() || !o.value("config").isObject() || !o.value("flatvr").isObject() ||
        !o.value("profiles").isArray()) {
        return bad;
    }
    const QJsonObject settings = o.value("settings").toObject();
    for (auto it = settings.constBegin(); it != settings.constEnd(); ++it) {
        bool ok = false;
        for (const Own& own : kOwn) {
            if (it.key() == QLatin1String(own.key)) {
                ok = ownJsonOk(own, it.value());
                break;
            }
        }
        if (!ok) {
            return bad;
        }
    }
    const QStringList ids = iniIds();
    const QJsonObject config = o.value("config").toObject();
    for (auto it = config.constBegin(); it != config.constEnd(); ++it) {
        if (!ids.contains(it.key()) || !it.value().isString() || !iniValueOk(it.key(), it.value().toString())) {
            return bad;
        }
    }
    const QJsonObject flat = o.value("flatvr").toObject();
    const QString mode = flat.value("start_mode").toString();
    if (flat.size() != 2 || (mode != "last" && mode != "vr" && mode != "flat") || !flat.value("flat_window").isBool()) {
        return bad;
    }
    if (!MlxrProfiles::backupProfilesOk(o.value("profiles").toArray())) {
        return bad;
    }
    if (o.contains("looks")) {
        const QJsonObject looks = o.value("looks").toObject();
        if (!o.value("looks").isObject() || looks.size() > kMaxLooks) {
            return bad;
        }
        for (auto it = looks.constBegin(); it != looks.constEnd(); ++it) {
            if (!lookOk(it.key(), it.value())) {
                return bad;
            }
        }
    }
    if (o.contains("bindings")) {
        const QJsonValue b = o.value("bindings");
        if (!b.isString() || b.toString().toUtf8().size() > kMaxBindings || !textOk(b.toString())) {
            return bad;
        }
    }
    return QString();
}

// Writes a checked file's contents; false at the first write that fails
bool apply(const QJsonObject& o)
{
    QSettings s;
    const QJsonObject settings = o.value("settings").toObject();
    for (const Own& own : kOwn) {
        if (settings.contains(own.key)) {
            s.setValue(own.key, settings.value(own.key).toVariant());
        }
        else {
            s.remove(own.key);
        }
    }
    s.sync();
    if (s.status() != QSettings::NoError) {
        return false;
    }

    const QString dir = MlxrHandoff::nativeConfigDir();
    const QString ini = dir + "/config.ini";
    const QString keep = dir + "/config.keep.ini";
    const QJsonObject config = o.value("config").toObject();
    for (const QString& id : iniIds()) {
        const QString section = id.section('.', 0, 0);
        const QString key = id.section('.', 1);
        const bool copy = MlxrPrefs::isKeptKey(id) && QFile::exists(keep);
        const QMap<QString, QString> now = activeLines([&ini] { Raw r; readRaw(ini, &r); return r.data; }());
        if (config.contains(id)) {
            const QString v = config.value(id).toString();
            if ((!now.contains(id) || now.value(id) != v) && !MlxrPrefs::setIniValue(ini, section, key, v)) {
                return false;
            }
            if (copy && !MlxrPrefs::setIniValue(keep, section, key, v)) {
                return false;
            }
        }
        else if (!dropIniKey(ini, id) || (copy && !dropIniKey(keep, id))) {
            return false;
        }
    }

    // a backup without looks or bindings was made where there were none
    if (!putLooks(ini, o.value("looks").toObject())) {
        return false;
    }
    if (!putRaw({ dir + "/bindings.ini", o.contains("bindings"), o.value("bindings").toString().toUtf8() })) {
        return false;
    }
    const QJsonObject flat = o.value("flatvr").toObject();
    const QString mode = flat.value("start_mode").toString();
    const bool window = flat.value("flat_window").toBool();
    if (mode != MlxrHandoff::flatVrStartMode() && !MlxrHandoff::setFlatVrStartMode(mode)) {
        return false;
    }
    if (window != MlxrHandoff::flatVrWindowOn() && !MlxrHandoff::setFlatVrWindow(window)) {
        return false;
    }
    // tests/launcher: a write that fails here, after all the others
    if (qEnvironmentVariableIsSet("MLXR_LAUNCHER_TEST_RESTORE_FAIL")) {
        return false;
    }
    return MlxrProfiles::get()->setBackupProfiles(o.value("profiles").toArray(), true);
}

} // namespace

QString MlxrBackup::folder()
{
    return QDir::homePath() + "/Documents";
}

QStringList MlxrBackup::list()
{
    const QDir dir(folder());
    return dir.entryList({ QString(kApp) + " *.json" }, QDir::Files | QDir::NoSymLinks, QDir::Time);
}

QString MlxrBackup::create(QString* name, const QString& suffix)
{
    if (MlxrHandoff::streamRunning()) {
        return QObject::tr("End the stream first.");
    }
    QJsonObject o;
    const QString why = compose(&o);
    if (!why.isEmpty()) {
        return why;
    }
    const QByteArray data = QJsonDocument(o).toJson(QJsonDocument::Indented);
    if (data.size() > kMaxFile) {
        return QObject::tr("The settings are too large to back up.");
    }
    const QString base = QString(kApp) + " " + QDateTime::currentDateTime().toString("yyyy-MM-dd") + suffix;
    QString file = base + ".json";
    for (int n = 2; QFileInfo::exists(folder() + "/" + file) && n < 1000; n++) {
        file = base + QString(" (%1).json").arg(n);
    }
    if (QFileInfo::exists(folder() + "/" + file) || !writeRaw(folder() + "/" + file, data)) {
        return QObject::tr("Could not write to Documents.");
    }
    *name = file;
    qInfo().noquote() << "MLXR_LAUNCHER_BACKUP: wrote" << file;
    return QString();
}

QString MlxrBackup::restore(const QString& name, QString* copy)
{
    if (MlxrHandoff::streamRunning()) {
        return QObject::tr("End the stream first.");
    }
    if (name.contains('/') || !name.startsWith(QString(kApp) + " ") || !name.endsWith(".json")) {
        return QObject::tr("This is not a settings backup, or it was changed.");
    }
    const QFileInfo info(folder() + "/" + name);
    if (info.isSymLink() || !info.isFile()) {
        return QObject::tr("The backup is not there any more.");
    }
    if (info.size() > kMaxFile) {
        return QObject::tr("This is not a settings backup, or it was changed.");
    }
    QFile f(info.filePath());
    if (!f.open(QIODevice::ReadOnly)) {
        return QObject::tr("The backup could not be read.");
    }
    QJsonParseError parse;
    const QJsonDocument doc = QJsonDocument::fromJson(f.read(kMaxFile + 1), &parse);
    if (parse.error != QJsonParseError::NoError || !doc.isObject()) {
        return QObject::tr("This is not a settings backup, or it was changed.");
    }
    const QJsonObject o = doc.object();
    QString why = check(o);
    if (!why.isEmpty()) {
        return why;
    }

    // the copy of what was there, and the same as it stands for putting back
    why = create(copy, " before restore");
    if (!why.isEmpty()) {
        return why;
    }
    const QString dir = MlxrHandoff::nativeConfigDir();
    Raw files[4];
    const char* const names[4] = { "/config.ini", "/config.keep.ini", "/bindings.ini", "/flatvr.ini" };
    for (int i = 0; i < 4; i++) {
        if (!readRaw(dir + names[i], &files[i])) {
            return QObject::tr("The settings files could not be read.");
        }
    }
    QMap<QString, QVariant> own;
    QSettings s;
    for (const Own& k : kOwn) {
        if (s.contains(k.key)) {
            own.insert(k.key, s.value(k.key));
        }
    }
    const QJsonArray profiles = MlxrProfiles::get()->backupProfiles();

    const bool ok = apply(o);
    if (!ok) {
        bool back = true;
        for (const Own& k : kOwn) {
            if (own.contains(k.key)) {
                s.setValue(k.key, own.value(k.key));
            }
            else {
                s.remove(k.key);
            }
        }
        s.sync();
        back &= s.status() == QSettings::NoError;
        for (const Raw& r : files) {
            back &= putRaw(r);
        }
        back &= MlxrProfiles::get()->setBackupProfiles(profiles, false);
        why = back ? QObject::tr("Could not restore. Nothing was changed.")
                   : QObject::tr("Could not restore. What was there is in %1.").arg(*copy);
    }

    StreamingPreferences::get()->reload();
    MlxrPrefs::get()->reloadAll();
    // reload() writes the default file where there is none, so not where there never was one
    if (files[2].existed || QFile::exists(dir + "/bindings.ini")) {
        MlxrBindings::get()->reload();
    }
    qInfo().noquote() << "MLXR_LAUNCHER_BACKUP:" << (ok ? "restored" : "could not restore") << name;
    return why;
}

// ---- the Settings page's calls (mlxrprefs.h) -----------------------------------------------------------

QVariantMap MlxrPrefs::backUpSettings()
{
    QString file;
    const QString why = MlxrBackup::create(&file);
    return { { "error", why }, { "file", file } };
}

QStringList MlxrPrefs::settingsBackups() const
{
    return MlxrBackup::list();
}

QVariantMap MlxrPrefs::restoreSettings(const QString& name)
{
    QString copy;
    const QString why = MlxrBackup::restore(name, &copy);
    return { { "error", why }, { "copy", copy } };
}
