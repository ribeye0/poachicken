#pragma once
#include "common.h"
#include <functional>

QString importModel(const QString &source, const std::function<bool()> &cancelled);

bool verifyModel(const QString &path, const QString &precision, SubtitleTask task, const std::function<bool()> &cancelled);

QString downloadModel(const QString &precision, SubtitleTask task, const QString &provider,
                      const std::function<bool()> &cancelled, const std::function<void(const QString &)> &onSource,
                      const std::function<void(qint64,qint64)> &progress);
