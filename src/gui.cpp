#include "common.h"
#include "inputpaths.h"
#include "updatecontrols.h"
#include "hardware.h"
#include "firered.h"
#include "subtitles.h"
#include <QTranslator>
#include <QLibraryInfo>
#include <QLocale>
#include <QApplication>
#include <QCheckBox>
#include <algorithm>
#include <QCloseEvent>
#include <QComboBox>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include "filepicker.h"
#include <QFormLayout>
#include <QFontDatabase>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QSignalBlocker>
#include <QThread>
#include <QFrame>
#include <QGroupBox>
#include <QIcon>
#include <QMap>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QMessageBox>
#include <QProcess>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QScreen>
#include <QScrollArea>
#include <QSet>
#include <QPlainTextEdit>
#include <QSaveFile>
#include <QUuid>
#include <QTemporaryDir>
#include <QTimer>
#include <QVBoxLayout>

class Window : public QWidget {
public:
    explicit Window(const QStringList &initial) {
        setAcceptDrops(true);
        resize(590,440);
        setMinimumWidth(470);
        auto *layout = new QVBoxLayout(this);
        layout->setContentsMargins(28,24,28,24);
        layout->setSpacing(12);
        auto *heading = new QHBoxLayout;
        title.setStyleSheet("font-size:23px;font-weight:600");
        heading->addWidget(&title,1);
        language.addItem("繁體中文","zh_TW");
        language.addItem("简体中文","zh_CN");
        language.setCurrentIndex(prefs.value("uiLanguage").toString() == "zh_CN" ? 1 : 0);
        heading->addWidget(&language);
        layout->addLayout(heading);
        auto *taskRow = new QHBoxLayout;
        taskLabel.setBuddy(&subtitleTask);
        subtitleTask.addItem(QString{}, "translate");
        subtitleTask.addItem(QString{}, "transcribe");
        taskRow->addWidget(&taskLabel);
        taskRow->addWidget(&subtitleTask);
        taskRow->addStretch();
        layout->addLayout(taskRow);
        choose.setMinimumHeight(80);
        choose.setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Minimum);
        choose.setStyleSheet("QPushButton {border:1px dashed #61838c;border-radius:8px;padding:12px;}");
        auto *inputRow = new QHBoxLayout;
        inputRow->addWidget(&choose,1);
        inputRow->addWidget(&chooseDirectory);
        layout->addLayout(inputRow);
        auto *storageRow = new QHBoxLayout;
        storageRow->addWidget(&storageLabel);
        storageLocation.addItem(QString{},"media");
        storageLocation.addItem(QString{},"tool-sub");
        storageLocation.setCurrentIndex(prefs.value("subtitleLocation").toString() == "tool-sub" ? 1 : 0);
        storageLabel.setBuddy(&storageLocation);
        storageRow->addWidget(&storageLocation);
        storageRow->addStretch();
        layout->addLayout(storageRow);
        destination.setTextFormat(Qt::PlainText);
        destination.setWordWrap(true);
        destination.setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(&destination);
        auto *formatRow = new QHBoxLayout;
        formatRow->addWidget(&formatLabel);
        const auto saved = prefs.value("formats",QStringList{subtitleFormats.first()}).toStringList();
        for (const QString &fmt : subtitleFormats) {
            auto *box = new QCheckBox(fmt.toUpper());
            box->setChecked(saved.contains(fmt));
            formatBoxes.append(box);
            formatRow->addWidget(box);
        }
        formatRow->addStretch();
        formatRow->addWidget(&traditional);
        layout->addLayout(formatRow);
        auto *modelSummary = new QHBoxLayout;
        modelSummary->addWidget(&modelState,1);
        manageModel.setCheckable(true);
        modelSummary->addWidget(&manageModel);
        advanced.setCheckable(true);
        modelSummary->addWidget(&advanced);
        layout->addLayout(modelSummary);
        auto *modelOptions = new QVBoxLayout(&modelPanel);
        modelOptions->setContentsMargins(0,0,0,0);
        auto *modelRow = new QHBoxLayout;
        modelRow->addWidget(&modelLabel);
        modelLabel.setBuddy(&precision);
        precision.addItem(QString{}, "q8");
        precision.addItem("F16", "f16");
        loadPrecision();
        modelRow->addWidget(&precision);
        modelRow->addStretch();
        modelRow->addWidget(&chooseModel);
        modelRow->addWidget(&checkModel);
        modelRow->addWidget(&modelFolder);
        modelOptions->addLayout(modelRow);
        auto *sourceRow = new QHBoxLayout;
        sourceLabel.setBuddy(&downloadSource);
        sourceRow->addWidget(&sourceLabel);
        sourceRow->addWidget(&downloadSource);
        sourceRow->addStretch();
        sourceRow->addWidget(&repairModel);
        modelOptions->addLayout(sourceRow);
        layout->addWidget(&modelPanel);
        connect(&manageModel,&QPushButton::toggled,this,[this]{ updateButtons(); });
        connect(&downloadSource,&QComboBox::currentIndexChanged,this,[this] {
            prefs.setValue("downloadSource",downloadSource.currentData());
        });
        auto *settings = new QWidget;
        auto *options = new QVBoxLayout(settings);
        auto *row = new QHBoxLayout;
        options->setContentsMargins(0,0,0,0);
        options->addLayout(row);
        row->setContentsMargins(0,0,0,0);
        devices.addItem(QString{}, "auto");
        devices.addItem(QString{}, "cpu");
        const QString deviceKey=prefs.value("hardware/device","auto").toString();
        if (deviceKey!="auto" && deviceKey!="cpu") {
            // A folder can be dropped before the asynchronous probe finishes.
            devices.addItem(deviceKey,"pending");
            devices.setItemData(2,deviceKey,DeviceKeyRole);
            devices.setCurrentIndex(2);
        } else devices.setCurrentIndex(devices.findData(deviceKey));
        row->addWidget(&devices);
        row->addWidget(&refresh);
        bool hasOpenCC = !programPath("opencc").isEmpty();
        traditional.setChecked(hasOpenCC && prefs.value("traditional",false).toBool());
        traditional.setEnabled(hasOpenCC);
        connect(&traditional,&QCheckBox::toggled,this,[this](bool on){ prefs.setValue("traditional",on); if (!outputs.isEmpty()) selectFiles(inputs); });
        auto *form = new QFormLayout;
        form->setContentsMargins(0,0,0,0);
        form->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
        threadCount.setRange(0,std::clamp(QThread::idealThreadCount(),1,512));
        jobCount.setRange(0,hardware::maxWorkers);
        threadCount.setValue(prefs.value("hardware/threads",0).toInt());
        jobCount.setValue(prefs.value("hardware/jobs",0).toInt());
        for (auto choice : {"auto","cpu","vulkan"}) vad.addItem(QString{},choice);
        vad.setCurrentIndex(std::max(0,vad.findData(prefs.value("hardware/vad","auto"))));
        form->addRow(&threadLabel,&threadCount);
        form->addRow(&jobsLabel,&jobCount);
        auto *vadRow = new QHBoxLayout;
        vadRow->addWidget(&vad);
        vadRow->addWidget(&vadOptions);
        form->addRow(&vadLabel,vadRow);
        vadLabel.setBuddy(&vad);
        bool ok = false;
        const double storedThreshold = prefs.value("vad/threshold").toDouble(&ok);
        if (ok && storedThreshold >= 0 && storedThreshold <= 1) vadSettings.threshold = storedThreshold;
        const int storedSilence = prefs.value("vad/silenceMs").toInt(&ok);
        if (ok && storedSilence >= FireRedVadSettings::minSilenceMs && storedSilence <= FireRedVadSettings::maxSilenceMs)
            vadSettings.silenceMs = storedSilence;
        connect(&vadOptions,&QPushButton::clicked,this,&Window::editVadSettings);
        options->addLayout(form);
        hardwareInfo.setTextFormat(Qt::PlainText);
        hardwareInfo.setWordWrap(true);
        options->addWidget(&hardwareInfo);
        options->addWidget(&resetHardware,0,Qt::AlignLeft);
        if (!portableRoot().isEmpty()) {
            updates = new UpdateControls([this]{ close(); },settings);
            options->addWidget(updates);
        }
        layout->addWidget(settings);
        settings->hide();
        connect(&advanced,&QPushButton::toggled,this,[this,settings,layout](bool expanded) {
            const bool normalWindow = !isMaximized() && !isFullScreen();
            if (expanded)
                collapsedSize = normalWindow ? size() : normalGeometry().size();
            settings->setVisible(expanded);
            if (!expanded && normalWindow && collapsedSize.isValid()) {
                layout->activate();
                updateMinimumHeight(collapsedSize.width());
                resize(collapsedSize);
            }
        });
        layout->addStretch();
        status.setTextFormat(Qt::PlainText);
        status.setWordWrap(true);
        status.setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(&status);
        layout->addWidget(&bar);
        auto *buttons = new QHBoxLayout;
        buttons->addWidget(&primary);
        buttons->addWidget(&cancel);
        buttons->addWidget(&repeat);
        buttons->addWidget(&details);
        layout->addLayout(buttons);
        primary.setMinimumHeight(38);
        primary.setStyleSheet("QPushButton:enabled {background:#196675;color:white;border:0;border-radius:6px;padding:8px 16px;font-weight:600;}");
        details.hide();
        cancel.hide();
        repeat.hide();
        bar.hide();
        auto changedHardware = [this] {
            if (!outputs.isEmpty()) selectFiles(inputs);
            prefs.setValue("hardware/device",selectedDeviceKey());
            prefs.setValue("hardware/threads",threadCount.value());
            prefs.setValue("hardware/jobs",jobCount.value());
            prefs.setValue("hardware/vad",vad.currentData());
            actualDevice.clear();
            updateHardwareInfo();
        };
        connect(&devices,&QComboBox::currentIndexChanged,this,changedHardware);
        connect(&threadCount,&QSpinBox::valueChanged,this,changedHardware);
        connect(&jobCount,&QSpinBox::valueChanged,this,changedHardware);
        connect(&vad,&QComboBox::currentIndexChanged,this,changedHardware);
        connect(&resetHardware,&QPushButton::clicked,this,[this,changedHardware] {
            devices.setCurrentIndex(devices.findData("auto"));
            threadCount.setValue(0);
            jobCount.setValue(0);
            vad.setCurrentIndex(0);
            changedHardware();
        });
        updateModel();
        connect(&precision,&QComboBox::currentIndexChanged,this,[this] {
            prefs.setValue(precisionKey(),precision.currentData());
            updateModel();
            selectFiles(inputs);
        });
        connect(&subtitleTask,&QComboBox::currentIndexChanged,this,[this] {
            loadPrecision();
            updateModel();
            selectFiles(inputs);
            changeLanguage();
        });
        selectFiles(initial);
        changeLanguage();
        connect(&language,&QComboBox::currentIndexChanged,this,[this] {
            prefs.setValue("uiLanguage",language.currentData());
            changeLanguage();
        });
        connect(&storageLocation,&QComboBox::currentIndexChanged,this,[this] {
            prefs.setValue("subtitleLocation",storageLocation.currentData());
            selectFiles(inputs);
        });
        for (auto *box : formatBoxes) {
            connect(box,&QCheckBox::toggled,this,[this] {
                prefs.setValue("formats",selectedFormats());
                if (!outputs.isEmpty() || batchFinished) selectFiles(inputs);
                else { updateDestination(); updateButtons(); }
            });
        }
        connect(&choose,&QPushButton::clicked,this,[this] {
            const auto paths = pickInput(this,ui("選擇影音檔（可多選）"),PickInput::Media,ui("影音檔 (*.mp4 *.mkv *.mov *.webm *.avi *.mp3 *.m4a *.flac *.ogg *.wav);;所有檔案 (*)"));
            if (!paths.isEmpty()) selectFiles(paths);
        });
        connect(&chooseDirectory,&QPushButton::clicked,this,[this] {
            const auto paths = pickInput(this,ui("選擇影音資料夾"),PickInput::Folder);
            if (!paths.isEmpty()) selectFiles(paths);
        });
        connect(&details,&QPushButton::clicked,this,[this] {
            QStringList problems;
            for (const auto &failure : failures) {
                QString message = failure["source"].toString(failure["message"].toString());
                auto args = failure["args"].toArray();
                message = ui(message);
                if (args.size() == 1) message = message.arg(args[0].toString());
                if (args.size() == 2) message = message.arg(args[0].toString(),args[1].toString());
                problems << failure["file"].toString() + "\n" + message;
            }
            QDialog report(this);
            report.setWindowTitle(ui("失敗清單"));
            QVBoxLayout layout(&report);
            QLabel heading(ui("未完成 %1 個檔案").arg(failures.size()));
            QPlainTextEdit entries;
            entries.setReadOnly(true);
            entries.setPlainText(problems.join("\n\n"));
            QDialogButtonBox buttons(QDialogButtonBox::Close);
            connect(&buttons,&QDialogButtonBox::rejected,&report,&QDialog::reject);
            layout.addWidget(&heading);
            layout.addWidget(&entries);
            layout.addWidget(&buttons);
            report.resize(540,320);
            report.exec();
        });
        connect(&chooseModel,&QPushButton::clicked,this,[this] {
            QString path = pickInput(this,ui(japanese() ? "選擇日文轉錄模型的 GGML 權重" : "選擇此日譯中模型的 GGML 權重"),PickInput::Model).value(0);
            if (path.isEmpty()) return;
            if (portableRoot().isEmpty()) selectImportedModel(path);
            else {
                importSource = path;
                begin(Import);
            }
        });
        connect(&refresh,&QPushButton::clicked,this,[this] { probeDevices(); });
        connect(&checkModel,&QPushButton::clicked,this,[this] {
            afterProbe=Idle;
            loadPrecision();
            updateModel();
            if (precision.currentData() != "custom") { begin(Verify); return; }
            updateHardwareInfo();
            updateButtons();
            if (model.isEmpty()) showMissingModel();
            else setStatus("已找到模型：%1",{QDir::toNativeSeparators(QDir::cleanPath(model))});
        });
        connect(&repairModel,&QPushButton::clicked,this,[this]{ begin(Download); });
        connect(&modelFolder,&QPushButton::clicked,this,[this] {
            const QDir dir(modelDirectory());
            if (!dir.mkpath(".") || !QDesktopServices::openUrl(QUrl::fromLocalFile(dir.absolutePath())))
                setStatus("請開啟模型資料夾：%1",{QDir::toNativeSeparators(dir.absolutePath())});
        });
        connect(&primary,&QPushButton::clicked,this,[this] {
            if (!outputs.isEmpty()) showResults();
            else begin(model.isEmpty() ? Download : Translate);
        });
        connect(&cancel,&QPushButton::clicked,this,[this] { requestCancel(); });
        connect(&repeat,&QPushButton::clicked,this,[this]{ begin(Translate,batchFinished && failures.isEmpty()); });
        connect(&worker,&QProcess::readyReadStandardOutput,this,[this]{ readEvents(); });
        connect(&worker,&QProcess::readyReadStandardError,this,[this]{ log = (log + worker.readAllStandardError()).right(1600); });
        connect(&worker,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
            if (error == QProcess::FailedToStart) { setStatus("無法啟動 poachicken-cli，請檢查程式安裝。"); finish(); }
        });
        connect(&worker,&QProcess::finished,this,[this](int code,QProcess::ExitStatus exit) {
            readEvents();
            auto previousJob = job;
            if (!cancelRequested && exit == QProcess::CrashExit)
                setStatus("推論程序意外結束。可重新偵測顯卡，或在處理設定中選擇 CPU。");
            else if (!cancelRequested && code && !reportedError)
                setStatus("處理失敗：%1",{QString::fromUtf8(log).right(350)});
            if (cancelRequested) {
                if (batchInput() && previousJob == Translate)
                    setStatus("已取消。已完成 %1 個檔案。",{QString::number(batchCompleted)});
                else setStatus("已取消。");
            }
            finish();
            if (!closing && !cancelRequested && previousJob == Translate && !blockedOutput.isEmpty() && !useToolFolder()) {
                offerSubFolder();
                return;
            }
            if (previousJob == Translate && allReused && !closing && !cancelRequested && !outputs.isEmpty()) showResults();
            if (!closing && !cancelRequested && previousJob == Translate && !pendingTracks.isEmpty())
                QTimer::singleShot(0,this,[this]{ askTrack(); });
        });
        connect(&probe,&QProcess::finished,this,[this](int code,QProcess::ExitStatus exit){
            completeProbe(code==0 && exit==QProcess::NormalExit);
        });
        connect(&probe,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
            if (error==QProcess::FailedToStart) completeProbe(false);
        });
        probeDevices();
        QTimer::singleShot(0,this,[this] {
            if (prefs.value("modelPromptSeen",false).toBool()) return;
            prefs.setValue("modelPromptSeen",true);
            if (job != Idle || afterProbe != Idle || closing) return;
            askFirstDownload();
        });
    }
protected:
    bool event(QEvent *e) override {
        const bool handled = QWidget::event(e);
        if ((e->type() == QEvent::LayoutRequest || e->type() == QEvent::Resize || e->type() == QEvent::Show)
                && isVisible() && layout())
            updateMinimumHeight(width());
        return handled;
    }
    bool acceptsDrop(const QMimeData *mime) const {
        if (closing || (job != Idle && (job != Download || cancelRequested))) return false;
        const auto urls = mime->urls();
        return !urls.isEmpty() && std::all_of(urls.cbegin(),urls.cend(),[](const QUrl &url){ return url.isLocalFile(); });
    }
    void dragEnterEvent(QDragEnterEvent *e) override {
        if (acceptsDrop(e->mimeData())) e->acceptProposedAction();
    }
    void dropEvent(QDropEvent *e) override {
        if (!acceptsDrop(e->mimeData())) return;
        QStringList paths;
        for (const auto &url : e->mimeData()->urls()) paths.append(url.toLocalFile());
        const bool pendingDownload = afterProbe == Download;
        selectFiles(paths);
        if (pendingDownload) afterProbe = Download;
        e->acceptProposedAction();
    }
    void closeEvent(QCloseEvent *e) override {
        if (job != Idle) { closing = true; requestCancel(); e->ignore(); }
        else QWidget::closeEvent(e);
    }
private:
    void updateMinimumHeight(int windowWidth) {
        // A wrapped status or destination can need more than one line. The
        // ordinary layout minimum ignores this extra height at the current width.
        const int minimum = std::max(layout()->totalMinimumSize().height(),
                                     layout()->totalMinimumHeightForWidth(windowWidth));
        if (minimum != minimumHeight()) setMinimumHeight(minimum);
    }
    QSettings prefs{settingsFilePath(),QSettings::IniFormat};
    enum Job { Idle, Translate, Download, Verify, Import };
    Job job = Idle;
    UpdateControls *updates = nullptr;
    QWidget modelPanel;
    QPushButton choose, chooseDirectory, primary, cancel, repeat, refresh, chooseModel, checkModel, modelFolder, details;
    QLabel sourceLabel, taskLabel, status, destination, title, formatLabel, storageLabel, modelLabel;
    QPushButton advanced, manageModel, repairModel;
    QLabel modelState;
    QSize collapsedSize;
    QComboBox downloadSource, subtitleTask, language, storageLocation, precision;
    QList<QCheckBox *> formatBoxes;
    QTranslator catalog, qtCatalog;
    QString statusSource;
    QStringList statusArgs, outputs;
    static constexpr int DeviceKeyRole = Qt::UserRole+1;
    QComboBox devices, vad;
    QSpinBox threadCount, jobCount;
    QLabel threadLabel, jobsLabel, vadLabel, hardwareInfo;
    QPushButton resetHardware, vadOptions;
    FireRedVadSettings vadSettings;
    void editVadSettings() {
        QDialog dialog(this);
        dialog.setWindowTitle(ui("FireRedVAD 偵測參數"));
        QVBoxLayout layout(&dialog);
        layout.setContentsMargins(20,18,20,16);
        layout.setSpacing(16);

        QScrollArea scroll;
        scroll.setFrameShape(QFrame::NoFrame);
        scroll.setWidgetResizable(true);
        scroll.setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        auto *fields = new QWidget;
        auto *sections = new QVBoxLayout(fields);
        sections->setContentsMargins(0,0,0,0);
        sections->setSpacing(8);
        auto addSetting = [&](const QString &name, QWidget *editor, const QString &description) {
            auto *heading = new QHBoxLayout;
            auto *label = new QLabel(name);
            auto font = label->font();
            font.setBold(true);
            label->setFont(font);
            label->setBuddy(editor);
            heading->addWidget(label);
            heading->addStretch();
            heading->addWidget(editor);
            sections->addLayout(heading);

            auto *hint = new QLabel(description);
            hint->setWordWrap(true);
            editor->setAccessibleDescription(description);
            sections->addWidget(hint);
        };
        QDoubleSpinBox threshold;
        threshold.setRange(0.00,1.00);
        threshold.setDecimals(2);
        threshold.setSingleStep(0.01);
        threshold.setValue(vadSettings.threshold);
        addSetting(ui("語音門檻"),&threshold,ui("調低可偵測較小聲的台詞，也較容易把雜音算作語音。"));
        sections->addSpacing(14);
        QSpinBox silence;
        silence.setRange(FireRedVadSettings::minSilenceMs,FireRedVadSettings::maxSilenceMs);
        silence.setSingleStep(10);
        silence.setSuffix(ui(" 毫秒"));
        silence.setValue(vadSettings.silenceMs);
        addSetting(ui("分段靜音時長"),&silence,ui("停頓達到這個時長才結束語音段。調高可讓短暫停頓留在同一段。"));
        threshold.setMinimumWidth(silence.sizeHint().expandedTo(threshold.sizeHint()).width());
        silence.setMinimumWidth(threshold.minimumWidth());
        sections->addStretch();
        scroll.setWidget(fields);
        layout.addWidget(&scroll,1);
        QDialogButtonBox buttons;
        auto *reset = buttons.addButton(ui("還原預設值"),QDialogButtonBox::ResetRole);
        buttons.addButton(ui("套用"),QDialogButtonBox::AcceptRole)->setDefault(true);
        buttons.addButton(ui("取消"),QDialogButtonBox::RejectRole);
        layout.addWidget(&buttons);

        // Measure wrapped explanations at their opening width; keep the footer
        // accessible by scrolling the fields on shorter displays.
        const auto margins = layout.contentsMargins();
        const int sideMargins = margins.left()+margins.right();
        const auto available = screen()->availableGeometry().size();
        const int minWidth = sideMargins + std::max(fields->minimumSizeHint().width(),buttons.minimumSizeHint().width());
        dialog.setMinimumWidth(minWidth);
        const int width = std::max(minWidth,std::min(available.width()-32,sideMargins+dialog.fontMetrics().height()*18));
        const int height = sections->totalHeightForWidth(width-sideMargins) + margins.top()+margins.bottom()
                         + layout.spacing()+buttons.sizeHint().height();
        dialog.resize(width,std::min(height,available.height()-64));
        connect(reset,&QPushButton::clicked,&dialog,[&] {
            threshold.setValue(FireRedVadSettings::defaultThreshold);
            silence.setValue(FireRedVadSettings::defaultSilenceMs);
        });
        connect(&buttons,&QDialogButtonBox::accepted,&dialog,&QDialog::accept);
        connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        threshold.setFocus();
        if (dialog.exec() != QDialog::Accepted) return;
        if (threshold.value() == vadSettings.threshold && silence.value() == vadSettings.silenceMs) return;
        vadSettings.threshold = threshold.value();
        vadSettings.silenceMs = silence.value();
        prefs.setValue("vad/threshold",vadSettings.threshold);
        prefs.setValue("vad/silenceMs",vadSettings.silenceMs);
        if (!outputs.isEmpty() || batchFinished) selectFiles(inputs);
    }
    QList<Device> inventory;
    int logicalThreads = 1, actualThreads = 1, actualWorkers = 1;
    qint64 availableRam = -1;
    bool haveInventory = false;
    QString actualDevice, actualVad;
    QString selectedDeviceKey() const {
        const QString key=devices.currentData(DeviceKeyRole).toString();
        return key.isEmpty() ? devices.currentData().toString() : key;
    }
    void updateHardwareInfo() {
        if (!actualDevice.isEmpty()) {
            QString text=ui("本次使用 %1 · %2 個程序 · 每程序 %3 條執行緒")
                .arg(actualDevice).arg(actualWorkers).arg(actualThreads);
            if (!actualVad.isEmpty()) text+="\nFireRedVAD · "+actualVad;
            hardwareInfo.setText(text);
            return;
        }
        if (!haveInventory) {
            hardwareInfo.setText(ui("開始時會重新偵測可用資源。"));
            return;
        }
        const qint64 expected=modelBytes(precision.currentData().toString(),task());
        const qint64 bytes=model.isEmpty() ? expected
                                           : QFileInfo(model).size();
        Device device;
        if (devices.currentData()=="auto") device=hardware::automaticDevice(inventory,bytes,availableRam);
        else for (const auto &d : inventory)
            if (QString::number(d.index)==devices.currentData().toString()) device=d;
        const auto plan=hardware::plan(device,bytes,availableRam,logicalThreads,
            batchInput() || inputs.isEmpty() ? hardware::maxWorkers : 1,jobCount.value(),threadCount.value());
        hardwareInfo.setText(ui("預估使用 %1 · 最多 %2 個程序 · 每程序 %3 條執行緒")
            .arg(device.description).arg(plan.workers).arg(plan.threads));
    }
    QProgressBar bar;
    QCheckBox traditional;
    QProcess worker, probe;
    QTemporaryDir scratch{workDirTemplate()};
    QStringList inputs;
    QString model, track;
    bool batchInput() const { return directoryInput || inputs.size() > 1; }
    QJsonArray pendingTracks;
    bool directoryInput = false, batchFinished = false, allReused = false;
    int batchCompleted = 0, batchIndex = 0, batchTotal = 0;
    int parallelWorkers=0, parallelFinished=0;
    QMap<int,int> activeProgress;
    QMap<int,QString> activeFiles;
    bool probing=false, redoAfterProbe=false;
    Job afterProbe=Idle;
    QString cliProgram;
    QString currentFile, batchDecisionPath, blockedOutput, modelCandidate;
    QSet<QString> invalidModels;
    bool redoRequested = false, temporarySubFolder = false;
    int receiptWarnings = 0;
    bool japanese() const { return subtitleTask.currentData()=="transcribe"; }
    SubtitleTask task() const { return japanese() ? SubtitleTask::Transcribe : SubtitleTask::Translate; }
    QString importedModelKey() const { return japanese() ? "ja760Model" : "model"; }
    QString importSource;
    QString importedModelPath() const {
        const auto path = prefs.value(importedModelKey()).toString();
        if (portableRoot().isEmpty() || path.isEmpty()) return path;
        if (QDir::isAbsolutePath(path) || QDir::cleanPath(path).startsWith("../")) return {};
        return QDir(modelDirectory()).filePath(path);
    }
    void selectImportedModel(const QString &path) {
        prefs.setValue(importedModelKey(),portableRoot().isEmpty() ? path : QDir(modelDirectory()).relativeFilePath(path));
        prefs.setValue(precisionKey(),"custom");
        loadPrecision();
        updateModel();
        selectFiles(inputs);
    }
    QString precisionKey() const { return japanese() ? "ja760Precision" : "modelPrecision"; }
    void loadPrecision() {
        const QSignalBlocker block(precision);
        const int custom=precision.findData("custom");
        if (custom>=0) precision.removeItem(custom);
        const QString imported=importedModelPath();
        if (QFileInfo(imported).isFile()) precision.addItem(QFileInfo(imported).fileName(),"custom");
        precision.setCurrentIndex(std::max(0,precision.findData(prefs.value(precisionKey(),"q8"))));
    }
    void updateModel() {
        const QString choice=precision.currentData().toString();
        if (choice == "custom") {
            modelCandidate.clear();
            const auto path = importedModelPath();
            model = QFileInfo(path).isReadable() ? path : QString{};
        } else {
            modelCandidate = localModelCandidate(choice,task());
            model = invalidModels.contains(modelCandidate) ? QString{} : modelPath(choice,task());
        }
    }
    QList<QJsonObject> failures;
    QByteArray buffer, log;
    qint64 duration = 0;
    QString activeDevice, activeDownloadSource;
    bool cancelRequested = false, closing = false, reportedError = false;

    QStringList selectedFormats() const {
        QStringList selected;
        for (auto *box : formatBoxes) if (box->isChecked()) selected.append(box->text().toLower());
        return selected;
    }
    static QString ui(const QString &source) {
        return QCoreApplication::translate("Poachicken",source.toUtf8().constData());
    }
    void setStatus(const QString &source, QStringList args = {}) {
        statusSource = source;
        statusArgs = std::move(args);
        renderStatus();
    }
    void renderStatus() {
        QString message = ui(statusSource);
        switch (statusArgs.size()) {
        case 1: message = message.arg(statusArgs[0]); break;
        case 2: message = message.arg(statusArgs[0],statusArgs[1]); break;
        case 3: message = message.arg(statusArgs[0],statusArgs[1],statusArgs[2]); break;
        case 4: message = message.arg(statusArgs[0],statusArgs[1],statusArgs[2],statusArgs[3]); break;
        }
        if (batchInput() && job == Translate && !currentFile.isEmpty())
            message.prepend(ui("第 %1 / %2 個　%3").arg(QString::number(batchIndex),QString::number(batchTotal),currentFile) + "\n");
        if (batchFinished && receiptWarnings)
            message += "\n" + ui("有 %1 個檔案未能保存續跑紀錄。").arg(receiptWarnings);
        status.setText(message);
    }
    bool useToolFolder() const { return storageLocation.currentData().toString() == "tool-sub"; }
    QString outputFolder() const {
        if (useToolFolder()) return toolDirectory().filePath("sub");
        return directoryInput ? inputs.value(0) : QFileInfo(inputs.value(0)).absolutePath();
    }
    void updateDestination() {
        QString text;
        if (selectedFormats().isEmpty()) text = ui("請至少選擇一種輸出格式。");
        else if (inputs.size() > 1 && !useToolFolder())
            text = ui("字幕分別存到各影音檔旁");
        else if (useToolFolder() || (!directoryInput && !inputs.isEmpty()))
            text = ui("字幕資料夾　%1").arg(QDir::toNativeSeparators(outputFolder()));
        destination.setText(text);
        destination.setVisible(!text.isEmpty());
    }
    void updateInputCaption() {
        const auto input = inputs.value(0);
        QString name = QFileInfo(input).fileName();
        if (name.isEmpty()) name = QDir::toNativeSeparators(input);
        if (inputs.size() > 1) name = ui("已選取 %1 個檔案").arg(inputs.size());
        else if (directoryInput) {
            const auto parent = QFileInfo(input).dir().dirName();
            if (!parent.isEmpty()) name = parent + " / " + name;
            name = choose.fontMetrics().elidedText(name,Qt::ElideMiddle,std::max(220,choose.width()-32));
            name += "\n" + ui(job == Translate || !outputs.isEmpty() ? "包含子資料夾" : "已選資料夾，按下開始後會包含子資料夾");
        }
        choose.setText(inputs.isEmpty() ? ui("拖入影音檔或資料夾，或按這裡選檔（可多選）") : name.replace('&',"&&"));
    }
    void populateDownloadSources(QComboBox &box, const QString &selected) {
        const QSignalBlocker block(box);
        box.clear();
        box.addItem(ui("自動（Hugging Face 優先）"),"auto");
        box.addItem("Hugging Face","huggingface");
        box.addItem(ui("ModelScope（大陸可直連）"),"modelscope");
        box.setCurrentIndex(std::max(0,box.findData(selected)));
    }
    void askFirstDownload() {
        QDialog prompt(this);
        prompt.setWindowTitle(ui("準備字幕模型"));
        QVBoxLayout layout(&prompt);
        QComboBox taskChoice, source;
        for (int i=0;i<subtitleTask.count();++i) taskChoice.addItem(subtitleTask.itemText(i));
        taskChoice.setCurrentIndex(subtitleTask.currentIndex());
        QFormLayout form;
        form.addRow(ui("字幕任務"),&taskChoice);
        QLabel question, sourceTitle(ui("下載來源"));
        question.setWordWrap(true);
        form.addRow(&question);
        populateDownloadSources(source,downloadSource.currentData().toString());
        form.addRow(&sourceTitle,&source);
        layout.addLayout(&form);
        QLabel hint(ui("也可以稍後下載，或自行將模型放入模型資料夾，再按「重新檢查」。"));
        hint.setWordWrap(true);
        layout.addWidget(&hint);
        QDialogButtonBox buttons;
        auto *now = buttons.addButton(ui("現在下載"),QDialogButtonBox::AcceptRole);
        auto *later = buttons.addButton(ui("稍後"),QDialogButtonBox::RejectRole);
        layout.addWidget(&buttons);
        auto updateChoice = [&] {
            subtitleTask.setCurrentIndex(taskChoice.currentIndex());
            const bool missing = model.isEmpty();
            const auto choice = precision.currentData().toString();
            const QString name = choice == "custom" ? QFileInfo(model).fileName()
                : (japanese() ? QStringLiteral("Whisper JA 760M") : ui("海南雞飯")) + " " + choice.toUpper();
            const qint64 bytes = missing ? modelBytes(choice,task()) : QFileInfo(model).size();
            question.setText(ui("%1 · %2 GB").arg(name,QString::number(bytes/1e9,'f',2)) +
                             (missing ? QString{} : "\n" + modelState.text()));
            now->setText(ui(missing ? "現在下載" : "使用此模型"));
            later->setVisible(missing);
            sourceTitle.setVisible(missing);
            source.setVisible(missing);
            hint.setVisible(missing);
            if (missing) { later->setDefault(true); later->setFocus(); }
            else now->setDefault(true);
        };
        connect(&taskChoice,&QComboBox::currentIndexChanged,&prompt,updateChoice);
        now->setAutoDefault(false);
        later->setDefault(true);
        later->setFocus();
        connect(&buttons,&QDialogButtonBox::accepted,&prompt,&QDialog::accept);
        connect(&buttons,&QDialogButtonBox::rejected,&prompt,&QDialog::reject);
        updateChoice();
        const bool accepted = prompt.exec() == QDialog::Accepted;
        downloadSource.setCurrentIndex(downloadSource.findData(source.currentData()));
        if (accepted && model.isEmpty()) begin(Download);
    }
    void changeLanguage() {
        const auto locale = language.currentData().toString();
        QLocale::setDefault(QLocale(locale));
        qApp->removeTranslator(&catalog);
        qApp->removeTranslator(&qtCatalog);
        if (qtCatalog.load("qtbase_" + locale,QLibraryInfo::path(QLibraryInfo::TranslationsPath)))
            qApp->installTranslator(&qtCatalog);
        if (locale == "zh_CN" && catalog.load(":/i18n/poachicken_zh_CN.qm"))
            qApp->installTranslator(&catalog);
        setWindowTitle(ui(japanese() ? "白斬雞 Poachicken · 日文原文" : "白斬雞 Poachicken · 日語轉中文"));
        title.setText(ui(japanese() ? "日語音訊轉日文字幕" : "日語音訊轉中文字幕"));
        taskLabel.setText(ui("字幕任務"));
        subtitleTask.setItemText(0,ui("翻譯成中文"));
        subtitleTask.setItemText(1,ui("轉錄日文"));
        subtitleTask.setItemData(1,"efwkjn/whisper-ja-760M",Qt::ToolTipRole);
        language.setAccessibleName(ui("介面語言"));
        language.setToolTip(ui("介面語言"));
        choose.setAccessibleName(ui("選擇影音檔"));
        updateInputCaption();
        chooseDirectory.setText(ui("選擇資料夾…"));
        details.setText(ui("失敗清單"));
        formatLabel.setText(ui("輸出格式"));
        modelLabel.setText(ui(japanese() ? "轉錄模型" : "翻譯模型"));
        precision.setAccessibleName(modelLabel.text());
        precision.setItemText(0,ui("Q8（預設）"));
        storageLabel.setText(ui("字幕儲存位置"));
        storageLocation.setAccessibleName(storageLabel.text());
        storageLocation.setItemText(0,ui("與影音檔同一資料夾"));
        storageLocation.setItemText(1,ui("工具旁的 sub 資料夾"));
        advanced.setText(ui("處理設定"));
        sourceLabel.setText(ui("下載來源"));
        populateDownloadSources(downloadSource,prefs.value("downloadSource",defaultDownloadSource).toString());
        threadLabel.setText(ui("每程序 CPU 執行緒"));
        jobsLabel.setText(ui("批次程序數上限"));
        vadLabel.setText(ui("FireRedVAD 運算裝置"));
        vadOptions.setText(ui("偵測參數…"));
        jobCount.setSpecialValueText(ui("自動"));
        threadCount.setSpecialValueText(ui("自動"));
        vad.setItemText(0,ui("自動"));
        vad.setItemText(1,"CPU FP32");
        vad.setItemText(2,ui("優先使用 Vulkan FP16"));
        resetHardware.setText(ui("還原硬體自動設定"));
        updateHardwareInfo();
        traditional.setText(ui("輸出繁體字型"));
        traditional.setToolTip(programPath("opencc").isEmpty() ? ui("安裝 OpenCC 後即可使用") : QString{});
        devices.setItemText(devices.findData("auto"),ui("自動選擇顯卡或 CPU"));
        devices.setItemText(devices.findData("cpu"),ui("CPU（較慢）"));
        cancel.setText(ui("取消"));
        manageModel.setText(ui("管理模型"));
        refresh.setText(ui("重新偵測"));
        checkModel.setText(ui("重新檢查"));
        checkModel.setToolTip(ui("官方模型會依 SHA-256 驗證內容"));
        repairModel.setText(ui("重新下載模型"));
        modelFolder.setText(ui("模型資料夾"));
        modelFolder.setToolTip(QDir::toNativeSeparators(modelDirectory()));
        chooseModel.setText(ui("匯入模型…"));
        updateDestination();
        updateButtons();
        renderStatus();
    }
    void populateDevices(const QJsonObject &report) {
        const QString saved=selectedDeviceKey();
        const QSignalBlocker guard(devices);
        devices.clear();
        devices.addItem(ui("自動選擇顯卡或 CPU"),"auto");
        inventory.clear();
        for (auto v : report["devices"].toArray()) {
            const auto d = v.toObject();
            auto index = d["index"].toInt();
            auto name = d["name"].toString();
            auto key = d["key"].toString();
            devices.addItem(name,QString::number(index));
            devices.setItemData(devices.count()-1,key,DeviceKeyRole);
            inventory.append({index,{},name,d["free_bytes"].toInteger(-1),d["integrated"].toBool(),key});
        }
        logicalThreads=std::max(1,report["logical_threads"].toInt(1));
        availableRam=report["available_ram"].toInteger(-1);
        haveInventory=true;
        devices.addItem(ui("CPU（較慢）"),"cpu");
        int choice = saved=="cpu" ? devices.findData("cpu") : devices.findData(saved,DeviceKeyRole);
        if (std::count_if(inventory.begin(),inventory.end(),[&](const auto &d){return d.key==saved;})>1)
            choice=0;
        devices.setCurrentIndex(std::max(0,choice));
        prefs.setValue("hardware/device",selectedDeviceKey());
        updateHardwareInfo();
    }
    void completeProbe(bool success) {
        if (!probing) return;
        const auto report=QJsonDocument::fromJson(probe.readAllStandardOutput()).object();
        success = success && report["event"]=="devices";
        const QString cpuWorker=programPath("poachicken-cli-cpu");
        if (!success && !cpuWorker.isEmpty() && cliProgram!=cpuWorker) {
            cliProgram=cpuWorker;
            probe.start(cliProgram,{"--devices"});
            return;
        }
        probing=false;
        if (success) populateDevices(report);
        Job pending=afterProbe;
        afterProbe=Idle;
        if (pending!=Idle && !closing) begin(pending,redoAfterProbe);
        else updateButtons();
    }
    void probeDevices() {
        if (probing) return;
        probing=true;
        if(updates) updates->setBusy(true);
        cliProgram=programPath("poachicken-cli");
        probe.start(cliProgram,{"--devices"});
    }
    void selectFiles(const QStringList &paths) {
        auto selected = uniqueMediaPaths(paths);
        if (selected.size() > 1 && std::any_of(selected.cbegin(),selected.cend(),
                [](const QString &path){ return QFileInfo(path).isDir(); })) {
            setStatus("請選擇多個檔案或單一資料夾。");
            return;
        }
        const QFileInfo first(selected.value(0));
        const bool missing = selected.size() == 1 && !first.isFile() && !first.isDir();
        if (temporarySubFolder) {
            const QSignalBlocker block(storageLocation);
            storageLocation.setCurrentIndex(prefs.value("subtitleLocation") == "tool-sub" ? 1 : 0);
            temporarySubFolder = false;
        }
        afterProbe=Idle;
        directoryInput = selected.size() == 1 && first.isDir();
        inputs = missing ? QStringList{} : selected;
        batchFinished = allReused = false; currentFile.clear(); failures.clear(); details.hide();
        track.clear(); outputs.clear(); repeat.hide();
        if (job!=Download) bar.hide();
        actualDevice.clear();
        updateHardwareInfo();
        updateInputCaption();
        choose.setToolTip(inputs.join(u'\n').toHtmlEscaped().prepend("<qt><pre>").append("</pre></qt>"));
        if (inputs.isEmpty()) choose.setToolTip({});
        updateDestination();
        if (job==Download) { updateButtons(); return; }
        if (missing)
            setStatus("找不到影音檔：%1",{QDir::toNativeSeparators(first.absoluteFilePath())});
        else if (!model.isEmpty()) setStatus(inputs.isEmpty() ? "請選擇影音檔或資料夾。" : "已就緒，可按開始。");
        else showMissingModel();
        updateButtons();
    }
    void showMissingModel() {
        setStatus("尚未找到完整的模型。可以下載，或將 %1 放入「模型資料夾」後按「重新檢查」。",
                  {publishedModelName(precision.currentData().toString(),task())});
    }
    void updateButtons() {
        bool idle = job == Idle;
        if (updates) updates->setBusy(!idle || probing || afterProbe!=Idle);
        const QString action = japanese() ? (batchInput() ? "開始批次轉錄" : "產生日文字幕")
                                          : (batchInput() ? "開始批次翻譯" : "產生中文字幕");
        const bool invalid = invalidModels.contains(modelCandidate);
        modelState.setText(invalid ? ui("模型驗證失敗") : model.isEmpty() ? ui("尚未準備模型") :
            ui(japanese() ? "日文轉錄模型已就緒" : "中文翻譯模型已就緒"));
        modelState.setToolTip(QDir::toNativeSeparators(model.isEmpty() ? modelCandidate : model));
        manageModel.setVisible(!model.isEmpty());
        modelPanel.setVisible(model.isEmpty() || manageModel.isChecked());
        traditional.setVisible(!japanese());
        const bool results = idle && !outputs.isEmpty();
        repeat.setVisible(results);
        repeat.setText(ui(batchInput() ? (batchFinished && failures.isEmpty() ? "全部重做" : "繼續處理") : "重新處理"));
        primary.setText(results ? ui("查看字幕") : invalid ? ui("重新下載模型") : model.isEmpty() ? ui("下載模型（%1 GB）").arg(
            QString::number(modelBytes(precision.currentData().toString(),task())/1e9,'f',2)) : ui(action));
        primary.setEnabled(idle && (results || model.isEmpty() || (!inputs.isEmpty() && !selectedFormats().isEmpty())));
        for (auto *w : {&choose,&chooseDirectory,&refresh,&checkModel,&modelFolder}) w->setEnabled(idle);
        repairModel.setVisible(invalid && !outputs.isEmpty());
        repairModel.setEnabled(idle);
        subtitleTask.setEnabled(idle);
        downloadSource.setEnabled(idle);
        chooseModel.setEnabled(idle);
        devices.setEnabled(idle);
        resetHardware.setEnabled(idle);
        threadCount.setEnabled(idle);
        jobCount.setEnabled(idle);
        vad.setEnabled(idle);
        vadOptions.setEnabled(idle);
        precision.setEnabled(idle);
        storageLocation.setEnabled(idle);
        for (auto *box : formatBoxes) box->setEnabled(idle);
        traditional.setEnabled(idle && !japanese() && !programPath("opencc").isEmpty());
        cancel.setVisible(!idle); cancel.setEnabled(!cancelRequested);
    }
    void begin(Job next, bool redo = false) {
        if (job != Idle) return;
        if (probing) {
            redoAfterProbe=redo;
            afterProbe=next;
            setStatus("正在偵測處理裝置…");
            return;
        }
        if (!scratch.isValid()) { setStatus("無法建立工作暫存目錄。"); return; }
        const auto selectionFile = scratch.filePath("selection.json");
        if (next == Translate && inputs.size() > 1) {
            // A large Explorer selection can exceed the Windows command-line limit.
            QSaveFile list(selectionFile);
            const auto json = QJsonDocument(QJsonArray::fromStringList(inputs)).toJson(QJsonDocument::Compact);
            if (!list.open(QIODevice::WriteOnly) || list.write(json) != json.size() || !list.commit()) {
                setStatus("無法儲存所選檔案清單。");
                return;
            }
        }
        QFile::remove(scratch.filePath("stop"));
        job = next; updateInputCaption(); cancelRequested = reportedError = false;
        buffer.clear(); log.clear(); blockedOutput.clear();
        if (next == Translate) {
            redoRequested = redo;
            actualDevice.clear(); actualVad.clear();
            parallelWorkers=parallelFinished=0;
            activeProgress.clear(); activeFiles.clear(); bar.setToolTip({});
            batchFinished = allReused = false; batchCompleted = 0; receiptWarnings = 0; currentFile.clear();
            failures.clear(); details.hide(); pendingTracks = {}; outputs.clear(); repeat.hide(); updateDestination();
        }
        bar.setRange(0,0); bar.show(); updateButtons();
        QStringList args{"--cancel-file",scratch.filePath("stop"),"--task",subtitleTask.currentData().toString()};
        if (next == Import) {
            setStatus("正在匯入模型…");
            args << "--import-model" << importSource;
        } else if (next == Verify) {
            setStatus("正在驗證模型內容（SHA-256）…");
            args << "--verify-model" << "--precision" << precision.currentData().toString();
        } else if (next == Download) {
            activeDownloadSource.clear();
            setStatus(QFileInfo::exists(sourceWeightsPath(task())) ? "正在驗證及準備模型…" : "正在連線下載模型…");
            args << "--download-model" << "--download-source" << downloadSource.currentData().toString() << "--precision" << precision.currentData().toString();
        } else {
            setStatus(directoryInput ? "正在掃描資料夾…" : "正在讀取音軌…");
            QString selection = devices.currentData().toString();
            if (selection == "cpu") args << "--cpu";
            else if (selection != "auto") {
                const auto key=selectedDeviceKey();
                const bool duplicate=std::count_if(inventory.begin(),inventory.end(),[&](const auto &d){return d.key==key;})>1;
                if (duplicate) args << "--device" << selection;
                else args << "--device-key" << key;
            }
            if (threadCount.value()) args << "--threads" << QString::number(threadCount.value());
            if (jobCount.value()) args << "--jobs" << QString::number(jobCount.value());
            args << "--mode" << defaultProcessingMode << "--vad" << vad.currentData().toString()
                 << "--vad-threshold" << QString::number(vadSettings.threshold,'f',2)
                 << "--vad-silence-ms" << QString::number(vadSettings.silenceMs);
            if (useToolFolder()) args << "--output-dir" << outputFolder();
            if (!japanese() && traditional.isChecked()) args << "--traditional";
            if (batchInput()) {
                batchDecisionPath = scratch.filePath(QUuid::createUuid().toString(QUuid::WithoutBraces));
                if (redo) args << "--redo";
                else args << "--batch-decision" << batchDecisionPath;
            }
            if (!track.isEmpty()) args << "--track" << track;
            args << "--format" << selectedFormats().join(',') << "--model" << model;
            if (inputs.size() > 1) args << "--input-list" << selectionFile;
            else args << "--" << inputs.first();
        }
        worker.start(cliProgram,args);
    }
    void offerSubFolder() {
        QMessageBox box(this);
        box.setWindowTitle(ui("字幕資料夾無法寫入"));
        box.setTextFormat(Qt::PlainText);
        box.setText(ui("無法寫入 %1。要將這次字幕改存到 %2 並繼續處理嗎？")
                    .arg(QDir::toNativeSeparators(blockedOutput),
                         QDir::toNativeSeparators(toolDirectory().filePath("sub"))));
        auto *useSub = box.addButton(ui("改存到 sub 並繼續"),QMessageBox::AcceptRole);
        box.addButton(ui("取消"),QMessageBox::RejectRole);
        box.exec();
        if (box.clickedButton() != useSub) return;
        // Keep the selected track and formats. This recovery applies to the current
        // selection without overwriting the user's saved default.
        const QSignalBlocker block(storageLocation);
        temporarySubFolder = true;
        storageLocation.setCurrentIndex(storageLocation.findData("tool-sub"));
        updateDestination();
        begin(Translate,redoRequested);
    }
    void requestCancel() {
        QFile marker(scratch.filePath("stop"));
        if (marker.open(QIODevice::WriteOnly)) {
            cancelRequested = true; cancel.setEnabled(false); setStatus("正在取消…");
        } else setStatus("無法寫入取消訊號。");
    }
    void finish() {
        job = Idle; updateInputCaption(); bar.hide(); updateButtons(); renderStatus();
        if (batchInput()) {
            details.setVisible(!failures.isEmpty());
        }
        if (closing) QTimer::singleShot(0,this,[this]{ close(); });
    }
    void showResults() {
        QDialog dialog(this);
        dialog.setWindowTitle(ui("查看字幕"));
        dialog.resize(520,340);
        QVBoxLayout layout(&dialog);
        QListWidget list;
        const QDir base(outputFolder());
        QStringList paths = outputs;
        paths.sort();
        for (const auto &path : paths) {
            auto *item = new QListWidgetItem(QDir::toNativeSeparators(base.relativeFilePath(path)),&list);
            item->setData(Qt::UserRole,path);
            item->setToolTip(QDir::toNativeSeparators(path));
        }
        list.setAccessibleName(ui("選取字幕以開啟所在資料夾"));
        layout.addWidget(&list);
        list.setCurrentRow(0);
        QDialogButtonBox buttons;
        auto *open = buttons.addButton(ui("開啟所在資料夾"),QDialogButtonBox::ActionRole);
        buttons.addButton(ui("關閉"),QDialogButtonBox::RejectRole);
        auto openLocation = [&] {
            if (!list.currentItem()) return;
            const auto dir = QFileInfo(list.currentItem()->data(Qt::UserRole).toString()).absolutePath();
            if (!QDesktopServices::openUrl(QUrl::fromLocalFile(dir)))
                QMessageBox::information(&dialog,ui("字幕資料夾"),QDir::toNativeSeparators(dir));
        };
        connect(open,&QPushButton::clicked,&dialog,openLocation);
        connect(&list,&QListWidget::itemClicked,&dialog,openLocation);
        connect(&buttons,&QDialogButtonBox::rejected,&dialog,&QDialog::reject);
        layout.addWidget(&buttons);
        dialog.exec();
    }
    void askTrack() {
        QStringList labels;
        for (auto v : pendingTracks) {
            auto s = v.toObject(); auto tags = s["tags"].toObject();
            labels << QString("#%1　%2　%3　%4").arg(s["index"].toInt()).arg(tags["language"].toString(),tags["title"].toString(),s["codec_name"].toString());
        }
        bool ok = false;
        auto answer = QInputDialog::getItem(this,ui("選擇音軌"),ui("哪一條是日語音軌？"),labels,0,false,&ok);
        if (ok) {
            track = QString::number(pendingTracks[labels.indexOf(answer)].toObject()["index"].toInt());
            begin(Translate);
        }
    }
    void askResume(int reused, int pending) {
        QMessageBox box(this);
        box.setWindowTitle(ui("繼續上次批次"));
        box.setText(ui("已有 %1 個檔案完成，字幕與本次設定相符。另有 %2 個候選檔案待檢查。")
                    .arg(reused).arg(pending));
        auto *resume = box.addButton(ui("繼續處理"),QMessageBox::AcceptRole);
        auto *redo = box.addButton(ui("全部重做"),QMessageBox::ActionRole);
        box.addButton(ui("取消"),QMessageBox::RejectRole);
        box.setDefaultButton(resume);
        box.exec();
        if (box.clickedButton() != resume && box.clickedButton() != redo) { requestCancel(); return; }
        const QByteArray choice = box.clickedButton() == redo ? "redo" : "resume";
        QSaveFile answer(batchDecisionPath);
        if (!answer.open(QIODevice::WriteOnly) || answer.write(choice) != choice.size() || !answer.commit())
            requestCancel();
    }
    void readEvents() {
        buffer += worker.readAllStandardOutput();
        qsizetype end;
        while ((end = buffer.indexOf('\n')) >= 0) {
            auto obj = QJsonDocument::fromJson(buffer.left(end)).object();
            buffer.remove(0,end+1);
            QString type = obj["event"].toString();
            if (type == "tracks") pendingTracks = obj["streams"].toArray();
            if (type == "done" || type == "batch-resume") {
                for (const auto path : obj["outputs"].toArray()) outputs.append(path.toString());
                if (type == "done" && batchInput()) ++batchCompleted;
            }
            if (cancelRequested) continue;
            if (type == "batch-file-error" && obj["phase"] == "probe") {
                failures.append(obj);
                continue;
            }
            if (type == "batch-review") askResume(obj["reused"].toInt(),obj["pending"].toInt());
            if (type == "batch-resume") batchCompleted += obj["reused"].toInt();
            if (type == "receipt-warning") ++receiptWarnings;
            if (type == "batch-scan")
                setStatus("正在掃描資料夾，已找到 %1 個可處理的檔案…",{QString::number(obj["found"].toInt())});
            if (type=="hardware" || type=="running") {
                actualDevice=obj["device"].toString();
                actualThreads=obj["threads"].toInt(1);
                if (type=="hardware") actualWorkers=obj["workers"].toInt(1);
                updateHardwareInfo();
            }
            if (type=="vad") {
                actualVad=obj["backend"].toString();
                updateHardwareInfo();
            }
            if (type == "batch-pool") {
                actualWorkers=obj["workers"].toInt(1);
                updateHardwareInfo();
                parallelWorkers=obj["workers"].toInt();
                batchTotal=obj["total"].toInt();
            }
            if (parallelWorkers && (type=="batch-pool" || type=="batch-file" || type=="done" ||
                type=="batch-file-error" || type=="decode" || type=="progress" || type=="running" || type=="loading")) {
                const int index=obj["index"].toInt();
                if (type=="batch-file") activeFiles[index]=obj["file"].toString();
                if (type=="progress") activeProgress[index]=obj["percent"].toInt();
                if (type=="batch-file-error") failures.append(obj);
                if (type=="done" || type=="batch-file-error") {
                    ++parallelFinished;
                    activeProgress.remove(index);
                    activeFiles.remove(index);
                }
                qint64 progress=100LL*parallelFinished;
                for (int percent : activeProgress) progress+=percent;
                bar.setRange(0,100);
                bar.setValue(int(progress/batchTotal));
                bar.setToolTip(activeFiles.values().join('\n'));
                setStatus("批次處理 · %1 個程序 · 已處理 %2 / %3 個檔案",
                    {QString::number(parallelWorkers),QString::number(parallelFinished),QString::number(batchTotal)});
                continue;
            }
            if (batchInput() && type=="done") continue;
            if (type == "batch-file") {
                currentFile = obj["file"].toString();
                batchIndex = obj["index"].toInt();
                batchTotal = obj["total"].toInt();
                bar.setRange(0,0);
                setStatus("正在讀取音軌…");
            }
            if (type == "batch-file-error") failures.append(obj);
            if (type == "batch-done") {
                batchFinished = true;
                allReused = obj["reused"].toInt() > 0 && obj["reused"].toInt() == obj["total"].toInt();
                currentFile.clear();
                reportedError = obj["failed"].toInt() > 0;
                if (obj["total"].toInt() == 0)
                    setStatus(directoryInput ? "資料夾內沒有含音軌的影音檔。" : "所選檔案沒有可處理的音軌。");
                else if (obj["reused"].toInt())
                    setStatus("新完成 %1 個，沿用 %2 個，失敗 %3 個，略過 %4 個。",
                        {QString::number(obj["completed"].toInt()),QString::number(obj["reused"].toInt()),
                         QString::number(obj["failed"].toInt()),QString::number(obj["skipped"].toInt())});
                else setStatus("完成 %1 個檔案，失敗 %2 個，略過 %3 個。",
                    {QString::number(obj["completed"].toInt()),QString::number(obj["failed"].toInt()),QString::number(obj["skipped"].toInt())});
            }
            if (type == "decode") setStatus("正在解碼音軌…");
            if (type == "loading") setStatus(japanese() ? "正在載入轉錄模型…" : "正在載入翻譯模型…");
            if (type == "running") {
                duration = obj["duration_ms"].toInteger();
                activeDevice = obj["device"].toString();
                setStatus(japanese() ? "正在轉錄 · %1" : "正在翻譯 · %1",{activeDevice});
            }
            if (type == "progress") {
                int pct = obj["percent"].toInt();
                bar.setRange(0,100); bar.setValue(pct);
                auto clock = [](qint64 seconds){return QString("%1:%2").arg(seconds/60).arg(seconds%60,2,10,QChar('0'));};
                setStatus(japanese() ? "正在轉錄　%1 / %2　·　%3" : "正在翻譯　%1 / %2　·　%3",{clock(duration*pct/100000),clock(duration/1000),activeDevice});
            }
            if (type == "download-source") {
                activeDownloadSource=obj["source"].toString();
                setStatus("正在連線至 %1…",{activeDownloadSource});
            }
            if (type == "download") {
                auto bytes = obj["bytes"].toInteger(); auto size = obj["size"].toInteger();
                bar.setRange(0,100); bar.setValue(int(bytes*100/size));
                if (bytes == size) setStatus("正在驗證及準備模型…");
                else setStatus("%1　%2 / %3 MB",{activeDownloadSource,QString::number(bytes/1000000),QString::number(size/1000000)});
            }
            if (type == "model-imported") {
                selectImportedModel(obj["model"].toString());
                setStatus("已匯入模型。");
            }
            if (type == "model-invalid") {
                reportedError = true;
                invalidModels.insert(obj["model"].toString());
                updateModel();
                setStatus("模型未通過驗證。請按「重新下載模型」修復。");
            }
            if (type == "model-missing") {
                reportedError = true;
                updateModel();
                showMissingModel();
            }
            if (type == "model-ready") {
                invalidModels.remove(obj["model"].toString());
                updateModel();
                if (job == Verify) setStatus("模型已通過 SHA-256 驗證。");
                else setStatus(japanese() ? "模型已就緒，可以開始轉錄。" : "模型已就緒，可以開始翻譯。");
            }
            if (type == "done") {
                if (outputs.isEmpty()) outputs.append(obj["output"].toString());
                updateDestination();
                setStatus("已完成 %1 段字幕 · %2",{QString::number(obj["cues"].toInt()),activeDevice});

            }
            if (type == "error") {
                if (obj["code"] == "output-unwritable") blockedOutput = obj["directory"].toString();
                reportedError = true;
                QStringList args;
                for (auto arg : obj["args"].toArray()) args.append(arg.toString());
                setStatus(obj["source"].toString(obj["message"].toString()),args);
            }
        }
    }
};
int main(int argc,char **argv) {
    StartupArguments startup(argc,argv);
    const bool health = argc==3 && QByteArray(argv[1])=="--update-health";
    const auto blocked = preparePortableStorage(!health);
    QApplication app(argc,argv);
    if (health) return blocked.isEmpty() && QString::fromLatin1(argv[2])==QStringLiteral(POACHICKEN_VERSION) ? 0 : 1;
    if (!blocked.isEmpty()) {
        QMessageBox::critical(nullptr,"Poachicken", blocked.endsWith("/runtime.lock") ? QStringLiteral("無法鎖定程式目錄，請在更新完成後重新開啟。") : QStringLiteral("無法寫入免安裝資料夾：%1。請將整個程式移到可寫入的位置。").arg(blocked));
        return 1;
    }
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/poachicken-256.png")));
    app.setApplicationName("poachicken");
    const QString fontPath = app.applicationDirPath() + "/share/fonts/NotoSansCJK-Regular.ttc";
    if (QFileInfo::exists(fontPath)) {
        const int id = QFontDatabase::addApplicationFont(fontPath);
        if (id >= 0) {
            auto font = app.font();
            auto families = font.families();
            families.append("Noto Sans CJK TC");
            font.setFamilies(families);
            app.setFont(font);
        }
    }
    Window window(startup.afterQt(argc,argv).mid(1));
    window.show();
    const QByteArray ticket=qgetenv("POACHICKEN_UPDATE_STARTUP");
    if (!portableRoot().isEmpty() && ticket.size()==32 && QByteArray::fromHex(ticket).toHex()==ticket) {
        qunsetenv("POACHICKEN_UPDATE_STARTUP");
        QTimer::singleShot(0,&window,[ticket]{
            QFile ack(toolDirectory().filePath("cache/updates/start-"+QString::fromLatin1(ticket)+".ok"));
            ack.open(QIODevice::WriteOnly | QIODevice::NewOnly);
        });
    }
    return app.exec();
}
