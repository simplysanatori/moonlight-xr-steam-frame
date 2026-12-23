// Moonlight XR Native launcher (lane library-160): see mlxrwhatsnew.h. GPLv3.
#include "mlxrwhatsnew.h"
#include "mlxrversion.h"

#include <QDebug>
#include <QFile>
#include <QSettings>

static const char* const kSeen = "mlxr/whats_new_seen";

MlxrWhatsNew* MlxrWhatsNew::get()
{
    static MlxrWhatsNew* s_Me = nullptr;
    if (!s_Me) {
        s_Me = new MlxrWhatsNew();
    }
    return s_Me;
}

MlxrWhatsNew::MlxrWhatsNew()
{
    QFile f(qEnvironmentVariable("MLXR_LAUNCHER_WHATSNEW_FILE", ":/res/mlxr_whatsnew.md"));
    if (f.open(QIODevice::ReadOnly)) {
        m_text = QString::fromUtf8(f.readAll()).trimmed();
    }
    m_unread = !m_text.isEmpty() && QSettings().value(kSeen).toString() != MLXR_VERSION;
}

void MlxrWhatsNew::opened()
{
    if (!m_unread) {
        return;
    }
    m_unread = false;
    QSettings().setValue(kSeen, MLXR_VERSION);
    qInfo() << "What's New opened for" << MLXR_VERSION;
    emit changed();
}
