#pragma once
#include <QStringList>
#include <stdexcept>
#include <utility>

// Keep details such as filenames intact when the GUI changes language.
struct WorkerError : std::runtime_error {
    WorkerError(const QString &text, QStringList fields)
        : std::runtime_error((fields.size() == 1 ? text.arg(fields[0]) : text.arg(fields.value(0),fields.value(1))).toStdString()),
          source(text), arguments(std::move(fields)) {}
    QString source;
    QStringList arguments;
};
