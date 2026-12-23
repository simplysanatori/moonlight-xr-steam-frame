// Moonlight XR Native launcher (lane library-160): the What's New page's text and whether it was opened, after Moonlight
// XR's WhatsNew.java. The text is CHANGELOG's section of this version, compiled in by launcher/build.sh
// (launcher/whats-new.sh); a version with no section has no page. Added to app/streaming by launcher/build.sh (patch
// 0027). GPLv3.
//
//   mlxr/whats_new_seen = the last version whose page was opened
//
// MLXR_LAUNCHER_WHATSNEW_FILE (tests): another file in place of the compiled in text.
#pragma once

#include <QObject>
#include <QString>

class MlxrWhatsNew : public QObject
{
    Q_OBJECT

    Q_PROPERTY(QString text READ text CONSTANT)          // Markdown, "" for none
    Q_PROPERTY(bool unread READ unread NOTIFY changed)   // there is text and this version's page was never opened

public:
    static MlxrWhatsNew* get();

    QString text() const { return m_text; }
    bool unread() const { return m_unread; }
    // The page was opened
    Q_INVOKABLE void opened();

signals:
    void changed();

private:
    MlxrWhatsNew();
    QString m_text;
    bool m_unread = false;
};
