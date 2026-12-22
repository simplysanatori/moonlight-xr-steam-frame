// Moonlight XR Native launcher: Back up and Restore on the Settings page. New file, added to app/streaming by
// launcher/build.sh (patch 0024). GPLv3.
//
// One JSON file holds the flat window's own settings, the VR client's config.ini, bindings.ini, flatvr.ini and the
// stream profiles. Only what is named in mlxrbackup.cpp's lists goes in: never the pairing keys and certificates, the
// paired PCs (their names included, so not which PC uses which profile), the last PC and app, tokens, crash reports
// or logs. A restore takes a file from ~/Documents by name, checks all of it before writing anything, saves the
// settings in force to another backup first and puts everything back when any write fails. The Q_INVOKABLEs are
// MlxrPrefs' (mlxrprefs.h).
#pragma once

#include <QString>
#include <QStringList>

namespace MlxrBackup {

// ~/Documents
QString folder();
// The backups there, newest first (file names only)
QStringList list();
// Writes a new backup, never over one there; its file name in *name. "" or why it could not be done
QString create(QString* name, const QString& suffix = QString());
// Restores the backup of that file name; the copy of what was there in *copy. "" or why it could not be done
QString restore(const QString& name, QString* copy);

} // namespace MlxrBackup
