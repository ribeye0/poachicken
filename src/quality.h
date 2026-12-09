#pragma once
#include <stdexcept>

#include "subtitles.h"
#include "firered.h"
#include <whisper.h>

struct WhisperInferenceError : std::runtime_error { using std::runtime_error::runtime_error; };

// These hooks belong to our pinned whisper.cpp window-scheduler patch.
extern "C" void poachicken_set_overlap(whisper_context *, int centiseconds);
extern "C" int poachicken_short_tail_first(whisper_context *);

QList<Cue> translateQuality(whisper_context *ctx, whisper_full_params params,
                            const float *samples, int count, const QList<SpeechSpan> &speech,
                            const std::function<void()> &checkCancel,
                            const std::function<void(int)> &progress);
