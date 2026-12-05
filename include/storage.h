#pragma once

#include "history_format.h"
#include "runtime.h"

struct HistoryWindow {
    uint32_t newestSequence;
    uint64_t now;
    uint64_t cutoff;
};

class Storage {
public:
    void tick(uint64_t now);
    bool filesystemReady() const;
    bool healthy() const;
    bool historyReady() const;
    HistoryWindow window(uint64_t now, unsigned hours) const;
    bool readGroup(uint32_t group, uint64_t cutoff, HistoryFormat::Record* records) const;

private:
    struct IndexEntry {
        uint32_t lastSequence;
        uint64_t lastTime;
    };

    bool mount();
    bool recover();
    bool append(uint64_t now);

    IndexEntry index_[Config::HistorySegments]{};
    uint32_t lastSequence_ = 0;
    uint64_t baseTime_ = 0;
    uint64_t nextMount_ = 0;
    uint64_t nextSample_ = Config::HistoryIntervalMs;
    bool filesystemReady_ = false;
    bool historyReady_ = false;
    bool lastWriteOk_ = false;
    bool newBoot_ = true;
};
