#include "notices.h"
#include "logging.h"
#include <Preferences.h>

namespace {
constexpr char Namespace[] = "climate";
constexpr char Key[] = "notice_log";
constexpr uint32_t IntervaloEscrituraMs = 30000;
portMUX_TYPE noticeLock = portMUX_INITIALIZER_UNLOCKED;
}

void NoticeLog::begin() {
    Preferences nvs;
    NoticeHistory stored;
    if (nvs.begin(Namespace, true) && nvs.isKey(Key) && nvs.getBytesLength(Key) == sizeof(stored) &&
        nvs.getBytes(Key, &stored, sizeof(stored)) == sizeof(stored) && stored.valid())
        history_ = stored;
}

NoticeHistory NoticeLog::history() const {
    portENTER_CRITICAL(&noticeLock);
    const auto copy = history_;
    portEXIT_CRITICAL(&noticeLock);
    return copy;
}

void NoticeLog::observe(const ActiveNotices& active, uint32_t epoch, uint64_t now) {
    if (active.mask & ~previous_) {
        portENTER_CRITICAL(&noticeLock);
        history_.recordNew(active, previous_, epoch);
        portEXIT_CRITICAL(&noticeLock);
        pending_ = true;
    }
    previous_ = active.mask;
    if (pending_ && now >= nextSave_) flush(now);
}

void NoticeLog::flush(uint64_t now) {
    if (!pending_) return;
    nextSave_ = now + IntervaloEscrituraMs;
    const auto copy = history();
    Preferences nvs;
    if (nvs.begin(Namespace, false) && nvs.putBytes(Key, &copy, sizeof(copy)) == sizeof(copy))
        pending_ = false;
    else
        logMessage(Level::Warn, "AVISOS", "No se pudo guardar el historial de avisos. Se reintentará.");
}
