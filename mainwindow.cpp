#include "mainwindow.h"
#include "DriveScanner.h"
#include "ReportExporter.h"

#include <QApplication>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QComboBox>
#include <QPushButton>
#include <QProgressBar>
#include <QLabel>
#include <QTableWidget>
#include <QHeaderView>
#include <QStorageInfo>
#include <QtConcurrent>
#include <QFileDialog>
#include <QStandardPaths>
#include <QMessageBox>
#include <QCheckBox>
#include <QFrame>
#include <QMetaObject>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle("Экспресс-сканер съёмных носителей");
    resize(900, 610);
    setupUi();
    applyMinimalistStyle();
    refreshDrives();
}

void MainWindow::setupUi() {
    auto* central = new QWidget(this);
    auto* mainLayout = new QVBoxLayout(central);
    mainLayout->setContentsMargins(20, 18, 20, 16);
    mainLayout->setSpacing(12);

    // 1. Панель выбора носителя
    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(8);

    driveCombo = new QComboBox();
    driveCombo->setMinimumHeight(34);

    refreshBtn = new QPushButton("↻");
    refreshBtn->setFixedSize(34, 34);
    refreshBtn->setToolTip("Обновить список подключённых носителей");

    scanBtn = new QPushButton("Сканировать");
    scanBtn->setObjectName("primaryBtn");
    scanBtn->setMinimumSize(136, 34);

    topBar->addWidget(driveCombo, 1);
    topBar->addWidget(refreshBtn);
    topBar->addWidget(scanBtn);
    mainLayout->addLayout(topBar);

    progressBar = new QProgressBar();
    progressBar->setFixedHeight(4);
    progressBar->setTextVisible(false);
    progressBar->setRange(0, 100);
    progressBar->setValue(0);
    mainLayout->addWidget(progressBar);

    // 2. Карточка вердикта
    verdictCard = new QFrame();
    verdictCard->setObjectName("verdictCard");
    auto* cardLayout = new QVBoxLayout(verdictCard);
    cardLayout->setContentsMargins(16, 12, 16, 12);
    cardLayout->setSpacing(4);

    verdictTitle = new QLabel();
    verdictTitle->setObjectName("verdictTitle");
    verdictAction = new QLabel();
    verdictAction->setWordWrap(true);

    cardLayout->addWidget(verdictTitle);
    cardLayout->addWidget(verdictAction);
    verdictCard->hide();
    mainLayout->addWidget(verdictCard);

    // 3. Панель фильтра над таблицей
    auto* filterBar = new QHBoxLayout();
    auto* tableCaption = new QLabel("Обнаруженные артефакты");
    tableCaption->setObjectName("sectionCaption");

    highRiskOnlyCheck = new QCheckBox("Только высокий и средний риск");
    highRiskOnlyCheck->setEnabled(false);

    filterBar->addWidget(tableCaption);
    filterBar->addStretch();
    filterBar->addWidget(highRiskOnlyCheck);
    mainLayout->addLayout(filterBar);

    // 4. Таблица находок
    findingsTable = new QTableWidget(0, 4);
    findingsTable->setHorizontalHeaderLabels({"Риск", "Категория", "Объект", "Причина срабатывания"});
    findingsTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    findingsTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    findingsTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Interactive);
    findingsTable->setColumnWidth(2, 230);
    findingsTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
    findingsTable->verticalHeader()->setVisible(false);
    findingsTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    findingsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    findingsTable->setShowGrid(false);
    findingsTable->setAlternatingRowColors(true);
    mainLayout->addWidget(findingsTable, 1);

    // 5. Строка состояния и выгрузка отчёта
    auto* bottomBar = new QHBoxLayout();
    statusLabel = new QLabel("Подключите USB-носитель или карту памяти и нажмите «Сканировать»");
    statusLabel->setObjectName("statusLabel");

    exportBtn = new QPushButton("Выгрузить подробный отчёт...");
    exportBtn->setMinimumHeight(32);
    exportBtn->setEnabled(false);

    bottomBar->addWidget(statusLabel, 1);
    bottomBar->addWidget(exportBtn);
    mainLayout->addLayout(bottomBar);

    setCentralWidget(central);

    connect(refreshBtn, &QPushButton::clicked, this, &MainWindow::refreshDrives);
    connect(scanBtn, &QPushButton::clicked, this, &MainWindow::startScan);
    connect(highRiskOnlyCheck, &QCheckBox::toggled, this, &MainWindow::rebuildTable);
    connect(exportBtn, &QPushButton::clicked, this, &MainWindow::exportReport);
    connect(&watcher, &QFutureWatcher<ScanReport>::finished, this, &MainWindow::onScanFinished);
}

void MainWindow::refreshDrives() {
    driveCombo->clear();

    for (const QStorageInfo& storage : QStorageInfo::mountedVolumes()) {
        if (!storage.isValid() || !storage.isReady()) continue;

        QString root = storage.rootPath();
        std::wstring wRoot = root.toStdWString();
        UINT driveType = GetDriveTypeW(wRoot.c_str());

        if (driveType == DRIVE_REMOVABLE || DriveScanner::isUsbFixedDrive(wRoot)) {
            QString name = storage.displayName();
            if (name.isEmpty()) name = "Съёмный диск";
            double gb = storage.bytesTotal() / (1024.0 * 1024.0 * 1024.0);
            QString itemText = QString("%1 (%2) — %3 ГБ").arg(name, root).arg(gb, 0, 'f', 1);
            driveCombo->addItem(itemText, root);
        }
    }

    bool found = driveCombo->count() > 0;
    if (!found) {
        driveCombo->addItem("Съёмные носители не обнаружены", "");
    }
    scanBtn->setEnabled(found);
}

void MainWindow::startScan() {
    QString rootPath = driveCombo->currentData().toString();
    if (rootPath.isEmpty()) return;

    QString driveLabel = driveCombo->currentText();
    hasReport = false;

    scanBtn->setEnabled(false);
    refreshBtn->setEnabled(false);
    exportBtn->setEnabled(false);
    highRiskOnlyCheck->setEnabled(false);
    verdictCard->hide();
    findingsTable->setRowCount(0);

    progressBar->setRange(0, 0);
    statusLabel->setText("Идёт анализ носителя в режиме только чтения...");

    auto future = QtConcurrent::run([this, rootPath, driveLabel]() {
        return DriveScanner::scanDrive(
            rootPath.toStdWString(),
            driveLabel.toStdWString(),
            [this](size_t count, const std::wstring& path) {
                QString qPath = QString::fromStdWString(path);
                QMetaObject::invokeMethod(this, [this, count, qPath]() {
                    onScanProgress(count, qPath);
                }, Qt::QueuedConnection);
            }
            );
    });

    watcher.setFuture(future);
}

void MainWindow::onScanProgress(size_t scannedFiles, const QString& currentFile) {
    statusLabel->setText(QString("Проверено файлов: %1 | %2").arg(scannedFiles).arg(currentFile));
}

void MainWindow::onScanFinished() {
    lastReport = watcher.result();
    hasReport = true;

    progressBar->setRange(0, 100);
    progressBar->setValue(100);
    scanBtn->setEnabled(true);
    refreshBtn->setEnabled(true);
    exportBtn->setEnabled(true);
    highRiskOnlyCheck->setEnabled(!lastReport.findings.empty());

    updateVerdictBanner(lastReport);
    rebuildTable();

    statusLabel->setText(
        QString("Проверено файлов: %1 | Артефактов: %2 | Балл риска: %3 | Время: %4 сек")
            .arg(lastReport.totalFilesScanned)
            .arg(lastReport.findings.size())
            .arg(lastReport.totalRiskScore)
            .arg(lastReport.durationSeconds, 0, 'f', 2)
        );
}

void MainWindow::updateVerdictBanner(const ScanReport& report) {
    QString accent = "#2E7D32";
    if (report.verdict == VerdictType::Quarantine) accent = "#ED6C02";
    else if (report.verdict == VerdictType::DeepForensics) accent = "#D32F2F";

    verdictCard->setStyleSheet(QString(
                                   "#verdictCard { background-color: #FFFFFF; border: 1px solid #D0D7DE; "
                                   "border-left: 5px solid %1; border-radius: 4px; }").arg(accent));

    verdictTitle->setStyleSheet(QString("color: %1; font-weight: 700; font-size: 14px;").arg(accent));
    verdictTitle->setText(QString::fromStdString(ScannerUtils::verdictTitleRu(report.verdict)));
    verdictAction->setText(QString::fromStdString(ScannerUtils::verdictRecommendationRu(report.verdict)));
    verdictCard->show();
}

void MainWindow::rebuildTable() {
    findingsTable->setRowCount(0);
    if (!hasReport) return;

    bool onlyElevated = highRiskOnlyCheck->isChecked();

    for (const auto& f : lastReport.findings) {
        if (onlyElevated && f.risk == RiskLevel::Low) continue;

        int row = findingsTable->rowCount();
        findingsTable->insertRow(row);

        QString riskLabel = QString("%1 (+%2)")
                                .arg(QString::fromStdString(ScannerUtils::riskLevelToRu(f.risk)))
                                .arg(f.score);

        auto* riskItem = new QTableWidgetItem(riskLabel);
        if (f.risk == RiskLevel::High) {
            riskItem->setForeground(QColor("#D32F2F"));
            QFont font = riskItem->font();
            font.setBold(true);
            riskItem->setFont(font);
        } else if (f.risk == RiskLevel::Medium) {
            riskItem->setForeground(QColor("#ED6C02"));
        } else {
            riskItem->setForeground(QColor("#57606A"));
        }

        auto* pathItem = new QTableWidgetItem(QString::fromStdWString(f.filePath));
        pathItem->setToolTip(QString::fromStdWString(f.filePath));

        auto* descItem = new QTableWidgetItem(QString::fromStdString(f.description));
        descItem->setToolTip(QString("SHA-256: %1").arg(QString::fromStdString(f.sha256)));

        findingsTable->setItem(row, 0, riskItem);
        findingsTable->setItem(row, 1, new QTableWidgetItem(QString::fromStdString(f.category)));
        findingsTable->setItem(row, 2, pathItem);
        findingsTable->setItem(row, 3, descItem);
    }
}

void MainWindow::exportReport() {
    if (!hasReport) return;

    // Сохраняем по умолчанию в папку «Документы» на системном диске, не затрагивая проверяемый носитель
    QString defaultDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    QString defaultFile = defaultDir + "/usb_express_report.html";

    QString selectedFilter;
    QString savePath = QFileDialog::getSaveFileName(
        this,
        "Сохранить подробный отчёт",
        defaultFile,
        "HTML отчёт (*.html);;JSON данные (*.json)",
        &selectedFilter
        );

    if (savePath.isEmpty()) return;

    bool ok = false;
    if (savePath.endsWith(".json", Qt::CaseInsensitive)) {
        ok = ReportExporter::exportToJson(lastReport, savePath);
    } else {
        ok = ReportExporter::exportToHtml(lastReport, savePath);
    }

    if (ok) {
        QMessageBox::information(this, "Отчёт сохранён", "Подробный отчёт успешно сохранён:\n" + savePath);
    } else {
        QMessageBox::warning(this, "Ошибка сохранения", "Не удалось записать файл отчёта по указанному пути.");
    }
}

void MainWindow::applyMinimalistStyle() {
    qApp->setStyle("Fusion");
    setStyleSheet(R"(
        QMainWindow { background-color: #F7F8FA; }
        QLabel { color: #1F2328; font-family: 'Segoe UI'; font-size: 13px; }
        #sectionCaption { font-weight: 600; color: #424A53; }
        #statusLabel { color: #656D76; font-size: 12px; }
        QCheckBox { color: #424A53; font-size: 12px; }
        QComboBox {
            background-color: #FFFFFF; border: 1px solid #D0D7DE;
            border-radius: 4px; padding: 4px 10px; color: #1F2328;
        }
        QPushButton {
            background-color: #FFFFFF; border: 1px solid #D0D7DE;
            border-radius: 4px; padding: 4px 12px; color: #1F2328;
        }
        QPushButton:hover { background-color: #F3F4F6; }
        QPushButton:disabled { color: #8C959F; background-color: #F6F8FA; }
        #primaryBtn {
            background-color: #1F2328; color: #FFFFFF; border: none; font-weight: 600;
        }
        #primaryBtn:hover { background-color: #32383F; }
        #primaryBtn:disabled { background-color: #8C959F; color: #FFFFFF; }
        QProgressBar { background-color: #E5E7EB; border: none; border-radius: 2px; }
        QProgressBar::chunk { background-color: #1F2328; border-radius: 2px; }
        QTableWidget {
            background-color: #FFFFFF; alternate-background-color: #FAFBFD;
            border: 1px solid #D0D7DE; border-radius: 4px;
            selection-background-color: #EAF2FF; selection-color: #1F2328;
        }
        QHeaderView::section {
            background-color: #F3F4F6; color: #424A53; font-weight: 600;
            border: none; border-bottom: 1px solid #D0D7DE; padding: 6px 8px;
        }
    )");
}