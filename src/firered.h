#pragma once
#include <QList>
#include <QString>
#include <functional>
#include <memory>

struct FireRedVadSettings {
    static constexpr double defaultThreshold = 0.30;
    static constexpr int defaultSilenceMs = 350;
    static constexpr int minSilenceMs = 10;
    static constexpr int maxSilenceMs = 2000;
    double threshold = defaultThreshold;
    int silenceMs = defaultSilenceMs;
};

struct SpeechSpan {
    int begin, end; // milliseconds on the original audio timeline
};

namespace firered_vk { struct Device; }

class FireRedVad {
public:
    FireRedVad();
    ~FireRedVad();
    void releaseDevice();
    QList<SpeechSpan> detectSpeech(const qint16 *samples, int count, const QString &device,
                                  const FireRedVadSettings &settings, const std::function<void()> &checkCancel, QString &backend);
private:
#ifdef POACHICKEN_VAD_VULKAN
    QString previousDevice;
    std::unique_ptr<firered_vk::Device> gpu;
#endif
};
