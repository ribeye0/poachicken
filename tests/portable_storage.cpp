#include "storagepaths.h"
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <cstdio>

int main(int argc, char **argv) {
    QTemporaryDir profile;
    if (!profile.isValid()) return 1;
    const auto decoy = profile.path().toUtf8();
    qputenv("XDG_CONFIG_HOME",decoy);
    qputenv("XDG_DATA_HOME",decoy);
    qputenv("XDG_CACHE_HOME",decoy);
    // As in the real entry points, configure the environment before Qt starts.
    if (portableRoot().isEmpty() || !preparePortableStorage().isEmpty()) return 1;
    QCoreApplication app(argc,argv);
    app.setApplicationName("poachicken");
    QDir root(QCoreApplication::applicationDirPath());
    if (!root.cdUp() || root.path() != portableRoot()) return 1;
    if (settingsFilePath() != root.filePath("data/settings.ini") ||
        modelDirectory() != root.filePath("models") ||
        batchDirectory() != root.filePath("data/batches") ||
        downloadCacheDirectory() != root.filePath("cache/downloads"))
        return 1;

    QTemporaryDir work(workDirTemplate());
    QTemporaryFile implicitTemp; // Qt helpers and child tools inherit the portable temp root.
    if (!work.isValid() || !implicitTemp.open()) return 1;
    const QDir temp(root.filePath("cache/tmp"));
    if (QFileInfo(work.path()).absoluteDir() != temp || QFileInfo(implicitTemp).absoluteDir() != temp)
        return 1;
#ifndef Q_OS_WIN
    QSettings picker(QSettings::UserScope,"QtProject");
    if (QFileInfo(picker.fileName()).absoluteDir() != QDir(root.filePath("data")))
        return 1;
#endif
    std::puts("Portable preferences, models, receipts, download cache and temporary files use the package root.");
    return 0;
}
