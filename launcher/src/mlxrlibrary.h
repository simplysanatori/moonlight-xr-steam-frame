// Moonlight XR Native launcher (lane library-160): favourites and the last played apps of each PC, and the order the app
// grid shows them in. After Moonlight XR's Library.java, with sorting in place of its tabs. Added to app/streaming by
// launcher/build.sh (patch 0026). GPLv3.
//
//   mlxrlibrary/<PC's uuid>/stars   the favourites' names
//   mlxrlibrary/<PC's uuid>/recent  the names of the apps that streamed, newest first, kHistory at most
//
// Names, not ids: Sunshine and Apollo give an app a new id when it is edited (MlxrHandoff's findApp), and the stream
// profiles and On start go by name too. Deleting the PC deletes them. Off with the hand-off (stock's grid then).
#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

class NvComputer;

class MlxrLibrary : public QObject
{
    Q_OBJECT

public:
    static MlxrLibrary* get();

    enum class Mark { None, Recent, Favourite };
    struct Order {
        QVector<int> at;       // the places in the given list, in the order to show them
        QVector<Mark> marks;   // for each of those, its mark on the tile
    };

    static constexpr int kHistory = 20;   // kept
    static constexpr int kShown = 5;      // of those, how many come first in the grid (favourites not counted)

    // Pure: favourites first, then the last played, newest first, then the rest; otherwise the given order stays
    static Order order(const QStringList& names, const QStringList& stars, const QStringList& recent);
    // For this PC, from the settings
    Order orderFor(const QString& uuid, const QStringList& names) const;

    bool starred(const QString& uuid, const QString& name) const;
    void setStarred(const QString& uuid, const QString& name, bool on);
    // The app's stream reached the headset
    void played(const QString& uuid, const QString& name);
    void forget(const QString& uuid);

    // moonlight-qt's own Wake-on-LAN, off this thread as its Wake PC does. MLXR_LAUNCHER_WAKE=0 (tests): only logged
    static void wake(NvComputer* computer);

    // MLXR_LAUNCHER_SELFTEST=library:<uuid>[:star=A][:unstar=A][:play=A][:forget][:list=A|B|C]...
    int selfTest(const QStringList& steps);

signals:
    void changed(const QString& uuid);

private:
    MlxrLibrary() = default;
};
