#pragma once
#include "storagepaths.h"
#include <QFileDialog>
#ifdef Q_OS_WIN
#include <shobjidl.h>
#endif

enum class PickInput { Media, Folder, Model };

inline QStringList pickInput(QWidget *parent, const QString &title, PickInput kind,
                         const QString &mediaFilter = {}) {
#ifdef Q_OS_WIN
    // Qt's widget-based picker saves its history under HKCU/Software/QtProject.
    // Use the Windows shell picker directly for portable builds and suppress recent items.
    if (!portableRoot().isEmpty()) {
        const HRESULT init = CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
        IFileOpenDialog *dialog = nullptr;
        QStringList paths;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog,nullptr,CLSCTX_INPROC_SERVER,
                                       IID_PPV_ARGS(&dialog)))) {
            FILEOPENDIALOGOPTIONS options{};
            dialog->GetOptions(&options);
            dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR | FOS_DONTADDTORECENT |
                               (kind == PickInput::Media ? FOS_ALLOWMULTISELECT : 0) |
                               (kind == PickInput::Folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST));
            dialog->SetTitle(reinterpret_cast<LPCWSTR>(title.utf16()));
            const COMDLG_FILTERSPEC media[] = {
                {L"Audio / Video",L"*.mp4;*.mkv;*.mov;*.webm;*.avi;*.mp3;*.m4a;*.flac;*.ogg;*.wav"},
                {L"*.*",L"*.*"}
            };
            const COMDLG_FILTERSPEC model[] = {{L"Whisper GGML",L"*.bin"}};
            if (kind == PickInput::Model) dialog->SetFileTypes(1,model);
            if (kind == PickInput::Media) dialog->SetFileTypes(2,media);
            IShellItemArray *items = nullptr;
            if (SUCCEEDED(dialog->Show(reinterpret_cast<HWND>(parent->winId()))) &&
                SUCCEEDED(dialog->GetResults(&items))) {
                DWORD count = 0;
                items->GetCount(&count);
                for (DWORD i = 0; i < count; ++i) {
                    IShellItem *item = nullptr;
                    if (FAILED(items->GetItemAt(i,&item))) continue;
                    PWSTR selected = nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH,&selected))) {
                        paths.append(QDir::fromNativeSeparators(QString::fromWCharArray(selected)));
                        CoTaskMemFree(selected);
                    }
                    item->Release();
                }
                items->Release();
            }
            dialog->Release();
        }
        if (SUCCEEDED(init)) CoUninitialize();
        return paths;
    }
#endif
    if (kind == PickInput::Media)
        return QFileDialog::getOpenFileNames(parent,title,{},mediaFilter,nullptr,QFileDialog::DontUseNativeDialog);
    const QString path = kind == PickInput::Folder
        ? QFileDialog::getExistingDirectory(parent,title,{},QFileDialog::ShowDirsOnly | QFileDialog::DontUseNativeDialog)
        : QFileDialog::getOpenFileName(parent,title,{},"Whisper GGML (*.bin)",nullptr,QFileDialog::DontUseNativeDialog);
    return path.isEmpty() ? QStringList{} : QStringList{path};
}
