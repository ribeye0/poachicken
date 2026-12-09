#pragma once
#include <QList>
#include <QString>
#include <algorithm>

struct Device {
    int index = -1;
    QString backend = "CPU", description = "CPU";
    qint64 freeBytes = -1;
    bool integrated = false;
    QString key;
};

namespace hardware {
constexpr qint64 MiB = 1024 * 1024;
constexpr int maxWorkers = 4;

// Reserve space for the display and estimate Whisper's per-context compute buffers.
inline int memorySlots(qint64 available, qint64 reserve, qint64 perWorker) {
    if (available < 0) return 1;
    return int(std::clamp((available - reserve) / perWorker, qint64(0), qint64(maxWorkers)));
}

inline Device automaticDevice(const QList<Device> &devices, qint64 modelBytes, qint64 ram) {
    Device chosen;
    for (const Device &d : devices) {
        if (!memorySlots(d.freeBytes, 768 * MiB, modelBytes + 768 * MiB)) continue;
        if (d.integrated && !memorySlots(ram, 1024 * MiB, 2 * modelBytes + 768 * MiB)) continue;
        if (chosen.index < 0 || (chosen.integrated && !d.integrated) ||
            (chosen.integrated == d.integrated && d.freeBytes > chosen.freeBytes))
            chosen = d;
    }
    return chosen;
}

struct Plan { int workers, threads; };

inline Plan plan(const Device &device, qint64 modelBytes, qint64 ram, int logicalThreads,
                 int files, int jobLimit, int threadLimit) {
    const bool discrete = device.index >= 0 && !device.integrated;
    int workers = jobLimit ? jobLimit : (discrete ? maxWorkers : 1);
    // On integrated GPUs both the model loader and the device draw on system RAM.
    const qint64 hostPerWorker = modelBytes * (device.integrated ? 2 : 1) + 768 * MiB;
    workers = std::min({workers, files, memorySlots(ram, 1024 * MiB, hostPerWorker),
                        logicalThreads / (threadLimit ? threadLimit : 2)});
    if (device.index >= 0)
        workers = std::min(workers, memorySlots(device.freeBytes, 768 * MiB, modelBytes + 768 * MiB));
    workers = std::max(1, workers);
    const int threads = threadLimit ? std::min(threadLimit, logicalThreads)
                                   : std::clamp(logicalThreads / workers, 1, 8);
    return {workers, threads};
}
} // namespace hardware
