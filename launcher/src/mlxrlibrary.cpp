// Moonlight XR Native launcher (lane library-160): see mlxrlibrary.h. GPLv3.
#include "mlxrlibrary.h"
#include "mlxrhandoff.h"

#include "backend/nvcomputer.h"

#include <QDebug>
#include <QRegularExpression>
#include <QSettings>
#include <QTextStream>
#include <QThreadPool>

#include <algorithm>
#include <climits>
#include <numeric>

// The PC's settings key, or "" for a uuid that cannot be one
static QString keyFor(const QString& uuid, const char* what)
{
    static const QRegularExpression re("\\A[A-Za-z0-9_-]{1,128}\\z");
    return re.match(uuid).hasMatch() ? QString("mlxrlibrary/%1/%2").arg(uuid, QLatin1String(what)) : QString();
}

static QStringList load(const QString& uuid, const char* what)
{
    const QString key = keyFor(uuid, what);
    return key.isEmpty() ? QStringList() : QSettings().value(key).toStringList();
}

static void save(const QString& uuid, const char* what, const QStringList& names)
{
    const QString key = keyFor(uuid, what);
    if (key.isEmpty()) {
        return;
    }
    if (names.isEmpty()) {
        QSettings().remove(key);
    }
    else {
        QSettings().setValue(key, names);
    }
}

MlxrLibrary* MlxrLibrary::get()
{
    static MlxrLibrary* s_Me = nullptr;
    if (!s_Me) {
        s_Me = new MlxrLibrary();
    }
    return s_Me;
}

MlxrLibrary::Order MlxrLibrary::order(const QStringList& names, const QStringList& stars, const QStringList& recent)
{
    QStringList first;   // the last played that are in the list and not favourites
    for (const QString& name : recent) {
        if (first.size() < kShown && names.contains(name) && !stars.contains(name) && !first.contains(name)) {
            first << name;
        }
    }
    auto rank = [&](int i) {
        if (stars.contains(names[i])) {
            return -1;
        }
        const int r = int(first.indexOf(names[i]));
        return r < 0 ? INT_MAX : r;
    };
    Order o;
    o.at.resize(names.size());
    std::iota(o.at.begin(), o.at.end(), 0);
    std::stable_sort(o.at.begin(), o.at.end(), [&](int a, int b) { return rank(a) < rank(b); });
    for (int i : o.at) {
        const int r = rank(i);
        o.marks << (r < 0 ? Mark::Favourite : r == INT_MAX ? Mark::None : Mark::Recent);
    }
    return o;
}

MlxrLibrary::Order MlxrLibrary::orderFor(const QString& uuid, const QStringList& names) const
{
    if (!MlxrHandoff::enabled()) {
        return order(names, {}, {});
    }
    return order(names, load(uuid, "stars"), load(uuid, "recent"));
}

bool MlxrLibrary::starred(const QString& uuid, const QString& name) const
{
    return load(uuid, "stars").contains(name);
}

void MlxrLibrary::setStarred(const QString& uuid, const QString& name, bool on)
{
    QStringList stars = load(uuid, "stars");
    if (name.isEmpty() || stars.contains(name) == on) {
        return;
    }
    if (on) {
        stars << name;
    }
    else {
        stars.removeAll(name);
    }
    save(uuid, "stars", stars);
    emit changed(uuid);
}

void MlxrLibrary::played(const QString& uuid, const QString& name)
{
    if (name.isEmpty()) {
        return;
    }
    QStringList recent = load(uuid, "recent");
    recent.removeAll(name);
    recent.prepend(name);
    save(uuid, "recent", recent.mid(0, kHistory));
    emit changed(uuid);
}

void MlxrLibrary::forget(const QString& uuid)
{
    save(uuid, "stars", {});
    save(uuid, "recent", {});
}

void MlxrLibrary::wake(NvComputer* computer)
{
    if (qEnvironmentVariable("MLXR_LAUNCHER_WAKE") == "0") {
        qInfo().noquote() << "MLXR_LAUNCHER_LIBRARY: wake" << computer->name << "(not sent)";
        return;
    }
    QThreadPool::globalInstance()->start([computer]() { computer->wake(); });
}

int MlxrLibrary::selfTest(const QStringList& steps)
{
    QTextStream out(stdout);
    const QString uuid = steps.value(0);
    for (const QString& step : steps.mid(1)) {
        const QString op = step.section('=', 0, 0), arg = step.section('=', 1);
        if (op == "star" || op == "unstar") {
            setStarred(uuid, arg, op == "star");
        }
        else if (op == "play") {
            played(uuid, arg);
        }
        else if (op == "forget") {
            forget(uuid);
        }
        else if (op == "list") {
            const QStringList names = arg.split('|');
            const Order o = orderFor(uuid, names);
            QStringList shown;
            for (int i = 0; i < o.at.size(); i++) {
                shown << names[o.at[i]] + (o.marks[i] == Mark::Favourite ? "*" : o.marks[i] == Mark::Recent ? "+" : "");
            }
            out << "SELFTEST: library " << shown.join(' ') << " kept=" << load(uuid, "recent").size() << Qt::endl;
        }
        else {
            out << "SELFTEST: library: no step " << op << Qt::endl;
            return 22;
        }
    }
    return 0;
}
