#pragma once
#include "firered.h"
#include <algorithm>

namespace quality {
struct Window {
    int begin, end;
    bool overlapsPrevious, overlapsNext, hasSpeech;
};

inline QList<Window> planWindows(const QList<SpeechSpan> &speech, int duration) {
    QList<SpeechSpan> gaps;
    int prevEnd = 0;
    for (const auto &span : speech) {
        if (span.begin-prevEnd >= 350) gaps.append({prevEnd,span.begin});
        prevEnd = span.end;
    }
    if (duration-prevEnd >= 350) gaps.append({prevEnd,duration});

    QList<Window> windows;
    qsizetype nextGap = 0, nextSpeech = 0;
    int begin = 0;
    bool overlap = false;
    while (begin < duration) {
        int cap = std::min(begin+30000,duration);
        int end = cap;
        bool hard = false;
        if (cap < duration) {
            hard = true;
            for (; nextGap < gaps.size(); ++nextGap) {
                const auto &gap = gaps[nextGap];
                if (gap.begin+150 > cap) break;
                if (cap <= gap.end-150) {
                    end = cap;
                    hard = false;
                    break; // The same gap may contain the next window boundary too.
                }
                const int cut = gap.begin < begin ? gap.end-150 : (gap.begin+gap.end)/2;
                if (cut > begin+((overlap || gap.begin < begin) ? 2000 : 0)) {
                    end = cut;
                    hard = false;
                }
            }
        }
        while (nextSpeech < speech.size() && speech[nextSpeech].end <= begin) ++nextSpeech;
        windows.append({begin,end,overlap,hard,nextSpeech < speech.size() && speech[nextSpeech].begin < end});
        begin = hard ? end-2000 : end;
        overlap = hard;
    }
    return windows;
}

} // namespace quality
