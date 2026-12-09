#include "qualitywindows.h"

int main() {
    const auto paused = quality::planWindows({{0,5000},{95000,100000}},100000);
    if (paused.size() != 4 || !paused.front().hasSpeech || !paused.back().hasSpeech) return 1;
    for (int i = 0; i < paused.size(); ++i) {
        const auto &w = paused[i];
        if (w.begin != i*30000 || w.end != std::min(100000,(i+1)*30000)
            || w.overlapsNext || w.overlapsPrevious) return 2;
    }
    const auto continuous = quality::planWindows({{0,65000}},65000);
    if (continuous.size() != 3 || continuous[1].begin != 28000 || continuous[2].begin != 56000
        || !continuous[1].overlapsPrevious || !continuous[1].overlapsNext) return 3;
    const auto shortPause = quality::planWindows({{0,29500},{30500,70000}},70000);
    if (shortPause.size() != 3 || shortPause[1].end != 60000) return 4;
    return 0;
}
