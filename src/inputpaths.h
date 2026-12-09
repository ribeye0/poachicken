#pragma once
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QUrl>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shellapi.h>
#endif

// Read paths before conversion through the Windows ANSI code page. Qt may also
// consume GUI options; retain the original slots so those options stay removed.
class StartupArguments {
public:
    StartupArguments(int argc, char **argv) {
#ifdef Q_OS_WIN
        int count = 0;
        if (auto args = CommandLineToArgvW(GetCommandLineW(), &count)) {
            for (int i = 0; i < count; ++i) wide.append(QString::fromWCharArray(args[i]));
            LocalFree(args);
        }
        original = QList<char *>(argv, argv + argc);
#else
        Q_UNUSED(argc);
        Q_UNUSED(argv);
#endif
    }

    QStringList afterQt(int argc, char **argv) const {
#ifdef Q_OS_WIN
        if (!wide.isEmpty()) {
            if (argc == original.size()) return wide;
            if (wide.size() == original.size()) {
                QStringList remaining;
                for (int i = 0; i < argc; ++i) {
                    const auto slot = original.indexOf(argv[i]);
                    if (slot < 0) return QCoreApplication::arguments();
                    remaining.append(wide.at(slot));
                }
                return remaining;
            }
        }
#else
        Q_UNUSED(argc);
        Q_UNUSED(argv);
#endif
        return QCoreApplication::arguments();
    }
private:
#ifdef Q_OS_WIN
    QStringList wide;
    QList<char *> original;
#endif
};

inline QString mediaInputPath(QString value) {
#ifdef Q_OS_WIN
    // Windows filenames cannot contain quotes. Explorer's “Copy as path”
    // can supply them as literal data when another application forwards a path.
    if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
        value = value.mid(1, value.size() - 2);
    if (value.startsWith("file:", Qt::CaseInsensitive)) {
        const QUrl url(value, QUrl::StrictMode);
        if (url.isValid() && url.isLocalFile() && !url.hasQuery() && !url.hasFragment())
            value = url.toLocalFile();
    }
    return QDir::fromNativeSeparators(value);
#else
    return value;
#endif
}

inline QStringList uniqueMediaPaths(const QStringList &values) {
    QStringList paths;
    QSet<QString> seen;
    for (const auto &value : values) {
        if (value.isEmpty()) continue;
        const auto path = QDir::cleanPath(QFileInfo(mediaInputPath(value)).absoluteFilePath());
#ifdef Q_OS_WIN
        const auto key = path.toCaseFolded();
#else
        const auto &key = path;
#endif
        if (!seen.contains(key)) {
            paths.append(path);
            seen.insert(key);
        }
    }
    return paths;
}
