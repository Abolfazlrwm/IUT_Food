#include "notificationsound.h"

#ifdef IUT_HAVE_MULTIMEDIA
// The lazily built effects live for the whole session, keyed by their
// qrc source; play() in the header fills this on first use.
QHash<QUrl, QSoundEffect *> NotificationSound::m_effects;
#endif
