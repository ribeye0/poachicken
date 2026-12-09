#pragma once
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>
#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <cstdlib>
#else
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>
#endif

// Resolve the real executable before Qt initializes its platform plugins.
// This works for the Linux launcher symlink, Windows shortcuts and CLI workers.
inline const QString &portableRoot() {
    static const QString root = []() -> QString {
        QString executable;
#ifdef Q_OS_WIN
        wchar_t path[32768];
        const DWORD n = GetModuleFileNameW(nullptr,path,32768);
        if (n && n < 32768) executable = QString::fromWCharArray(path,int(n));
#elif defined(Q_OS_LINUX)
        executable = QFileInfo("/proc/self/exe").canonicalFilePath();
#endif
        if (executable.isEmpty() && QCoreApplication::instance())
            executable = QCoreApplication::applicationFilePath();
        if (executable.isEmpty()) return {};
        const auto bin = QFileInfo(executable).absoluteDir();
        // Every portable executable lives in app/. A missing top-level launcher
        // must not silently change where a directly launched CLI stores data.
        if (bin.dirName().compare("app",Qt::CaseInsensitive) != 0) return {};
        return QDir::cleanPath(bin.absoluteFilePath(".."));
    }();
    return root;
}

inline QDir toolDirectory() {
    return QDir(portableRoot().isEmpty() ? QCoreApplication::applicationDirPath() : portableRoot());
}

inline QString settingsFilePath() {
    if (!portableRoot().isEmpty()) return toolDirectory().filePath("data/settings.ini");
#ifdef Q_OS_WIN
    const auto location = QStandardPaths::AppDataLocation;
#else
    const auto location = QStandardPaths::AppConfigLocation;
#endif
    return QDir(QStandardPaths::writableLocation(location)).filePath("settings.ini");
}

inline QString modelDirectory() {
    if (!portableRoot().isEmpty()) return toolDirectory().filePath("models");
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath("models");
}

inline QString downloadCacheDirectory() {
    if (!portableRoot().isEmpty()) return toolDirectory().filePath("cache/downloads");
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
}

inline QString batchDirectory() {
    if (!portableRoot().isEmpty()) return toolDirectory().filePath("data/batches");
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath("batches");
}

inline QString workDirTemplate() {
    const QDir temp(portableRoot().isEmpty() ? QDir::tempPath() : toolDirectory().filePath("cache/tmp"));
    return temp.filePath("poachicken-XXXXXX");
}

// Hold a shared lease until process exit. The updater takes the exclusive lease
// only while switching versions. Independent CLI jobs also protect their binaries.
inline bool holdRuntimeLease(const QString &path) {
#ifdef Q_OS_WIN
    const auto native=QDir::toNativeSeparators(path).toStdWString();
    const HANDLE file=CreateFileW(native.c_str(),GENERIC_READ|GENERIC_WRITE,FILE_SHARE_READ|FILE_SHARE_WRITE,
                                  nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return false;
    OVERLAPPED position{};
    if(LockFileEx(file,LOCKFILE_FAIL_IMMEDIATELY,0,1,0,&position)) return true;
    CloseHandle(file);
#else
    const int file=::open(QFile::encodeName(path).constData(),O_RDWR|O_CREAT|O_CLOEXEC,0600);
    if(file<0) return false;
    if(::flock(file,LOCK_SH|LOCK_NB)==0) return true;
    ::close(file);
#endif
    return false;
}

// These settings apply only to this process and its children.
inline QString preparePortableStorage(bool takeLease = true) {
    if (portableRoot().isEmpty()) return {};
    const auto root = toolDirectory();
    const QString cache = root.filePath("cache"), temp = root.filePath("cache/tmp"), data = root.filePath("data");
#ifdef Q_OS_WIN
    const auto nativeTemp = QDir::toNativeSeparators(temp).toStdWString();
    _wputenv_s(L"TEMP",nativeTemp.c_str());
    _wputenv_s(L"TMP",nativeTemp.c_str());
#else
    qputenv("TMPDIR",temp.toUtf8());
    qputenv("XDG_CACHE_HOME",cache.toUtf8());
    qputenv("MESA_SHADER_CACHE_DIR",cache.toUtf8());
    qputenv("__GL_SHADER_DISK_CACHE_PATH",cache.toUtf8());
#endif
#ifndef Q_OS_WIN
    // Qt's widget file picker explicitly uses native format (a .conf file on Linux).
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,data);
#endif
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat,QSettings::UserScope,data);
    for (const auto &dir : {data,modelDirectory(),downloadCacheDirectory(),temp}) {
        if (!QDir().mkpath(dir) || !QFileInfo(dir).isWritable()) return QDir::toNativeSeparators(dir);
    }
    if(takeLease){
        static const bool held=holdRuntimeLease(root.filePath("cache/runtime.lock"));
        if(!held) return root.filePath("cache/runtime.lock");
    }
    return {};
}
