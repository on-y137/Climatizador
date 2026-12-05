#pragma once

#include "runtime.h"

// Estos identificadores se guardan en NVS y se usan para los textos del panel.
enum class Notice : uint8_t {
    RelayFault, SettingsFault, WaterFault, InteriorFault, WaterOverheat, AirOverheat,
    OneDht, TemperatureDisagreement, CheckingTemperature, HumidityDifference,
    LocalHumidity, HeatingLimit, UnmetGoal, ClockUnsynced, HistoryFault, NvsFault, DisplayFault,
    HeatingPause, Count // Identificador conservado para leer los avisos de pausas anteriores.
};
static_assert(static_cast<unsigned>(Notice::Count) <= 32);

constexpr uint32_t noticeBit(Notice notice) { return 1u << static_cast<unsigned>(notice); }

struct ActiveNotices {
    uint32_t mask = 0;
    uint16_t humidityDifference10 = 0;
    uint16_t localHumidity10 = 0;
};

ActiveNotices controlNotices(const Snapshot& snapshot, bool clockReady, bool historyReady,
                             bool settingsReady, bool displayReady);

struct NoticeEntry {
    uint32_t epoch = 0;
    uint16_t value10 = 0;
    Notice code = Notice::Count;
};

struct NoticeHistory {
    static constexpr unsigned Capacity = 10;
    uint32_t count = 0;
    NoticeEntry entries[Capacity]{};

    bool recordNew(const ActiveNotices& active, uint32_t previous, uint32_t epoch);
    bool valid() const;
};
static_assert(sizeof(NoticeEntry) == 8 && sizeof(NoticeHistory) == 84, "Formato de avisos en NVS");

class NoticeLog {
public:
    void begin();
    NoticeHistory history() const;
    void observe(const ActiveNotices& active, uint32_t epoch, uint64_t now);
    void flush(uint64_t now);

private:
    NoticeHistory history_;
    uint32_t previous_ = 0;
    uint64_t nextSave_ = 0;
    bool pending_ = false;
};
