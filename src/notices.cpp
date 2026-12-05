#include "notices.h"
#include <algorithm>

ActiveNotices controlNotices(const Snapshot& snapshot, bool clockReady, bool historyReady,
                             bool settingsReady, bool displayReady) {
    ActiveNotices active;
    const auto& c = snapshot.control;
    const auto& m = snapshot.measurements;
    const auto add = [&active](Notice notice) { active.mask |= noticeBit(notice); };
    switch (c.mode) {
        case ControlMode::RelayFault: add(Notice::RelayFault); break;
        case ControlMode::SettingsFault: add(Notice::SettingsFault); break;
        case ControlMode::WaterFault: add(Notice::WaterFault); break;
        case ControlMode::InteriorFault: add(Notice::InteriorFault); break;
        case ControlMode::WaterOverheat: add(Notice::WaterOverheat); break;
        case ControlMode::AirOverheat: add(Notice::AirOverheat); break;
        default: break;
    }

    if (hasReading(m.dht[0].state) != hasReading(m.dht[1].state)) add(Notice::OneDht);
    if (m.temperatureDisagreement) add(Notice::TemperatureDisagreement);
    if (m.checkingTemperature) add(Notice::CheckingTemperature);
    if (m.humidityDifference >= Config::AvisoDiferenciaHumedadPp) {
        active.humidityDifference10 = static_cast<uint16_t>(std::lround(m.humidityDifference * 10));
        add(Notice::HumidityDifference);
    }
    if (m.highestHumidity >= Config::HumidityCeiling) {
        active.localHumidity10 = static_cast<uint16_t>(std::lround(m.highestHumidity * 10));
        add(Notice::LocalHumidity);
    }
    if ((c.needsAir || c.needsHumidity) &&
        (c.mode == ControlMode::WaterCeiling || c.mode == ControlMode::AirMargin || c.mode == ControlMode::HumidityMargin))
        add(Notice::HeatingLimit);
    if (c.unmet) add(Notice::UnmetGoal);
    if (!clockReady) add(Notice::ClockUnsynced);
    if (!historyReady) add(Notice::HistoryFault);
    if (!settingsReady) add(Notice::NvsFault);
    if (!displayReady) add(Notice::DisplayFault);
    return active;
}

bool NoticeHistory::recordNew(const ActiveNotices& active, uint32_t previous, uint32_t epoch) {
    const uint32_t added = active.mask & ~previous;
    for (unsigned i = 0; i < static_cast<unsigned>(Notice::Count); ++i) {
        const auto code = static_cast<Notice>(i);
        if (!(added & noticeBit(code))) continue;
        uint16_t value = 0;
        if (code == Notice::HumidityDifference) value = active.humidityDifference10;
        if (code == Notice::LocalHumidity) value = active.localHumidity10;
        count = std::min(count + 1, uint32_t(Capacity));
        std::move_backward(entries, entries + count - 1, entries + count);
        entries[0] = {epoch, value, code};
    }
    return added != 0;
}

bool NoticeHistory::valid() const {
    if (count > Capacity) return false;
    for (unsigned i = 0; i < count; ++i) {
        const auto& entry = entries[i];
        if (entry.code >= Notice::Count || entry.value10 > 1000 ||
            (entry.epoch && (entry.epoch < Config::EpochMin || entry.epoch >= Config::EpochMax))) return false;
    }
    return true;
}
