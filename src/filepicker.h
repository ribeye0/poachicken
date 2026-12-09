#pragma once
#include "storagepaths.h"
#include <QFileDialog>
#ifdef Q_OS_WIN
#include <shobjidl.h>
#endif

enum class PickInput { Media, Folder, Model };

inline QString pickInput(QWidget *parent, const QString &title, PickInput kind,
                         const QString &mediaFilter = {}) {
#ifdef Q_OS_WIN
    // Qt's widget-based picker saves its history under HKCU/Software/QtProject.
    // Use the Windows shell picker directly for portable builds and suppress recent items.
    if (!portableRoot().isEmpty()) {
        const HRESULT init = CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        IFileOpenDialog *dialog = nullptr;
        QString path;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&dialog)))) {
            FILEOPENDIALOGOPTIONS options{};
            dialog->GetOptions(&options);
            dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT |
                               (kind == PickInput::Folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
            dialog->SetTitle(reinterpret_cast<LPCWSTR>(title.utf16()));
            const COMDLG_FILTERSPEC media[] = {
                {L"Audio / Video",L"*.mp4;*.mkv;*.mov;*.webm;*.avi;*.mp3;*.m4a;*.flac;*.ogg;*.wav"},
                {L"*.*",L"*.*"}
            };
            const COMDLG_FILTERSPEC model[] = {{L"Whisper GGML",L"*.bin"}};
            if (kind == PickInput::Model) dialog->SetFileTypes(1,model);
            if (kind == PickInput::Media) dialog->SetFileTypes(2,media);
            IShellItem *item = nullptr;
            if (SUCCEEDED(dialog->Show(reinterpret_cast<HWND>(parent->winId()))) &&
                SUCCEEDED(dialog->GetResult(&item))) {
                PWSTR selected = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&selected))) {
                    path = QDir::fromNativeSeparators(QString::fromWCharArray(selected));
                    CoTaskMemFree(selected);
                }
                item->Release();
            }
            dialog->Release();
        }
        if (SUCCEEDED(init)) CoUninitialize();
        return path;
    }
#endif
    if (kind == PickInput::Folder)
        return QFileDialog::getExistingDirectory(parent,title,{},QFileDialog::ShowDirsOnly | QFileDialog::DontUseNativeDialog);
    return QFileDialog::getOpenFileName(parent,title,{},
        kind == PickInput::Model ? QStringLiteral("Whisper GGML (*.bin)") : mediaFilter,nullptr,QFileDialog::DontUseNativeDialog);
}
