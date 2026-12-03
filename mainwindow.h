#pragma once

#include "ScannerTypes.h"
#include <QMainWindow>
#include <QFutureWatcher>
#include <vector>

class QComboBox;
class QPushButton;
class QProgressBar;
class QFrame;
class QLabel;
class QTableWidget;
class QLineEdit;
class QTextEdit;
class ScanLoadingOverlay;

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override = default;

protected:
    void resizeEvent(QResizeEvent* event) override;

private slots:
    void refreshDrives();
    void startScan();
    void onScanProgress(size_t scannedFiles, const QString& currentFile);
    void onScanFinished();
    void rebuildTable();
    void onTableSelectionChanged();
    void copySelectedHash();
    void openHtmlInBrowser();
    void exportReport();

private:
    void setupUi();
    void applyTricolorStyle();
    void updateTelemetryCards(const ScanReport& report);
    void updateVerdictBanner(const ScanReport& report);
    void populateCategoryFilter(const ScanReport& report);
    void clearInspector();

    QComboBox* driveCombo = nullptr;
    QLabel* driveMetaLabel = nullptr;
    QPushButton* refreshBtn = nullptr;
    QPushButton* scanBtn = nullptr;
    QProgressBar* progressBar = nullptr;

    QLabel* kpiScannedValue = nullptr;
    QLabel* kpiScannedSub = nullptr;
    QLabel* kpiHighValue = nullptr;
    QLabel* kpiMedLowValue = nullptr;
    QLabel* kpiScoreValue = nullptr;
    QLabel* kpiTimeSub = nullptr;

    QFrame* verdictCard = nullptr;
    QLabel* verdictBadge = nullptr;
    QLabel* verdictTitle = nullptr;
    QLabel* verdictAction = nullptr;
    QProgressBar* riskMeterBar = nullptr;

    QLineEdit* searchEdit = nullptr;
    QComboBox* riskFilterCombo = nullptr;
    QComboBox* categoryFilterCombo = nullptr;

    QTableWidget* findingsTable = nullptr;
    QLabel* inspectorTitleLabel = nullptr;
    QLabel* inspectorCategoryLabel = nullptr;
    QLabel* inspectorSizeLabel = nullptr;
    QLabel* inspectorAttrLabel = nullptr;
    QLineEdit* inspectorPathEdit = nullptr;
    QLineEdit* inspectorHashEdit = nullptr;
    QPushButton* copyHashBtn = nullptr;
    QTextEdit* inspectorDescEdit = nullptr;

    QLabel* statusLabel = nullptr;
    QPushButton* previewBtn = nullptr;
    QPushButton* exportBtn = nullptr;

    ScanLoadingOverlay* scanOverlay = nullptr;

    QFutureWatcher<ScanReport> watcher;
    ScanReport lastReport;
    bool hasReport = false;
    std::vector<size_t> displayedFindingIndices;
};