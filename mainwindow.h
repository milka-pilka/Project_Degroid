#pragma once

#include "ScannerTypes.h"
#include <QMainWindow>
#include <QFutureWatcher>

class QComboBox;
class QPushButton;
class QProgressBar;
class QFrame;
class QLabel;
class QTableWidget;
class QCheckBox;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override = default;

private slots:
    void refreshDrives();
    void startScan();
    void onScanProgress(size_t scannedFiles, const QString& currentFile);
    void onScanFinished();
    void rebuildTable();
    void exportReport();

private:
    void setupUi();
    void applyMinimalistStyle();
    void updateVerdictBanner(const ScanReport& report);

    QComboBox* driveCombo = nullptr;
    QPushButton* refreshBtn = nullptr;
    QPushButton* scanBtn = nullptr;
    QProgressBar* progressBar = nullptr;

    QFrame* verdictCard = nullptr;
    QLabel* verdictTitle = nullptr;
    QLabel* verdictAction = nullptr;

    QCheckBox* highRiskOnlyCheck = nullptr;
    QTableWidget* findingsTable = nullptr;

    QLabel* statusLabel = nullptr;
    QPushButton* exportBtn = nullptr;

    QFutureWatcher<ScanReport> watcher;
    ScanReport lastReport;
    bool hasReport = false;
};