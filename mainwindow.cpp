#include "mainwindow.h"
#include "DriveScanner.h"
#include "ReportExporter.h"
#include "LoadingScreens.h"

#include <QApplication>
#include <QPalette>
#include <QStyleHints>
#include <QProxyStyle>
#include <QStyleFactory>
#include <QPainter>
#include <QPainterPath>
#include <QStyleOption>
#include <QClipboard>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QComboBox>
#include <QListView>
#include <QScrollArea>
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
#include <QLineEdit>
#include <QTextEdit>
#include <QSplitter>
#include <QFrame>
#include <QSet>
#include <QDesktopServices>
#include <QUrl>
#include <QResizeEvent>
#include <QMetaObject>
#include <QElapsedTimer>
#include <algorithm>

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace {

QElapsedTimer g_uiProgressThrottle;

class CleanArrowProxyStyle : public QProxyStyle {
public:
    explicit CleanArrowProxyStyle(QStyle* baseStyle = nullptr) : QProxyStyle(baseStyle) {}

    void drawPrimitive(PrimitiveElement element,
                       const QStyleOption* option,
                       QPainter* painter,
                       const QWidget* widget = nullptr) const override {
        if (element == PE_IndicatorArrowDown) {
            painter->save();
            painter->setRenderHint(QPainter::Antialiasing, true);

            QRect r = option->rect;
            double cx = r.center().x();
            double cy = r.center().y();

            QPainterPath path;
            path.moveTo(cx - 4.5, cy - 2.0);
            path.lineTo(cx, cy + 3.0);
            path.lineTo(cx + 4.5, cy - 2.0);

            QPen pen((option->state & State_Enabled) ? QColor("#0039A6") : QColor("#94A3B8"), 2.0);
            pen.setCapStyle(Qt::RoundCap);
            pen.setJoinStyle(Qt::RoundJoin);
            painter->setPen(pen);
            painter->drawPath(path);
            painter->restore();
            return;
        }
        QProxyStyle::drawPrimitive(element, option, painter, widget);
    }
};

void fixComboBoxPopup(QComboBox* combo) {
    if (!combo) return;

    auto* view = new QListView(combo);
    view->setUniformItemSizes(true);
    view->setSpacing(2);
    view->setFrameShape(QFrame::NoFrame);
    view->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    view->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);

    QPalette pal;
    pal.setColor(QPalette::Base, QColor("#FFFFFF"));
    pal.setColor(QPalette::AlternateBase, QColor("#F8FAFC"));
    pal.setColor(QPalette::Text, QColor("#0F172A"));
    pal.setColor(QPalette::Window, QColor("#FFFFFF"));
    pal.setColor(QPalette::WindowText, QColor("#0F172A"));
    pal.setColor(QPalette::Highlight, QColor("#DBEAFE"));
    pal.setColor(QPalette::HighlightedText, QColor("#0039A6"));
    view->setPalette(pal);

    view->setStyleSheet(
        "QListView {"
        "  background-color: #FFFFFF;"
        "  color: #0F172A;"
        "  border: 1.5px solid #0039A6;"
        "  border-radius: 8px;"
        "  outline: 0;"
        "  padding: 4px;"
        "}"
        "QListView::item {"
        "  min-height: 32px;"
        "  padding: 4px 12px;"
        "  border-radius: 5px;"
        "  background-color: transparent;"
        "  color: #0F172A;"
        "}"
        "QListView::item:hover, QListView::item:selected {"
        "  background-color: #DBEAFE;"
        "  color: #0039A6;"
        "}"
        );

    combo->setView(view);
    if (QWidget* popupContainer = view->parentWidget()) {
        popupContainer->setWindowFlags(Qt::Popup | Qt::FramelessWindowHint | Qt::NoDropShadowWindowHint);
        popupContainer->setAttribute(Qt::WA_TranslucentBackground, true);
        popupContainer->setStyleSheet("background: transparent; border: none;");
    }
}

} // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle("АПК Экспресс-контроля съёмных носителей");
    setMinimumSize(1160, 740);
    setWindowState(Qt::WindowMaximized);
    setupUi();
    applyTricolorStyle();
    refreshDrives();
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    if (scanOverlay) {
        scanOverlay->setGeometry(rect());
    }
}

void MainWindow::setupUi() {
    auto* central = new QWidget(this);
    auto* rootLayout = new QVBoxLayout(central);
    rootLayout->setContentsMargins(0, 0, 0, 0);
    rootLayout->setSpacing(0);

    // 1. АНИМИРОВАННАЯ ШАПКА В СТИЛЕ ТРИКОЛОРА
    auto* headerFrame = new AnimatedHeaderWidget();
    auto* headerLayout = new QVBoxLayout(headerFrame);
    headerLayout->setContentsMargins(96, 20, 32, 20);
    headerLayout->setSpacing(6);

    auto* titleRow = new QHBoxLayout();
    auto* appTitle = new QLabel("ЭКСПРЕСС-СКАНЕР СЪЁМНЫХ НОСИТЕЛЕЙ");
    appTitle->setObjectName("headerTitle");

    auto* modeBadge = new QLabel("● МОНИТОРИНГ АКТИВЕН  |  ТОЛЬКО ДЛЯ ЧТЕНИЯ");
    modeBadge->setObjectName("headerBadge");

    titleRow->addWidget(appTitle);
    titleRow->addStretch();
    titleRow->addWidget(modeBadge);

    auto* appSubtitle = new QLabel(
        "Автоматизированное выявление вредоносных артефактов, автозапуска, макросов, скрытых объектов и подмены расширений"
        );
    appSubtitle->setObjectName("headerSubtitle");

    headerLayout->addLayout(titleRow);
    headerLayout->addWidget(appSubtitle);
    rootLayout->addWidget(headerFrame);

    auto* stripeWhite = new QFrame();
    stripeWhite->setFixedHeight(4);
    stripeWhite->setStyleSheet("background-color: #FFFFFF; border-top: 1px solid #E2E8F0;");

    auto* stripeBlue = new QFrame();
    stripeBlue->setFixedHeight(6);
    stripeBlue->setStyleSheet("background-color: #0039A6;");

    auto* stripeRed = new QFrame();
    stripeRed->setFixedHeight(6);
    stripeRed->setStyleSheet("background-color: #D52B1E; border-bottom: 1px solid #991B1B;");

    rootLayout->addWidget(stripeWhite);
    rootLayout->addWidget(stripeBlue);
    rootLayout->addWidget(stripeRed);

    auto* bodyWidget = new QWidget();
    auto* mainLayout = new QVBoxLayout(bodyWidget);
    mainLayout->setContentsMargins(28, 18, 28, 18);
    mainLayout->setSpacing(14);

    // 2. ПАНЕЛЬ ВЫБОРА НОСИТЕЛЯ И ЗАПУСКА
    auto* controlCard = new QFrame();
    controlCard->setObjectName("panelCard");

    auto* controlLayout = new QVBoxLayout(controlCard);
    controlLayout->setContentsMargins(20, 14, 20, 14);
    controlLayout->setSpacing(10);

    auto* topBar = new QHBoxLayout();
    topBar->setSpacing(14);

    auto* driveCaption = new QLabel("Целевой носитель:");
    driveCaption->setObjectName("boldLabel");

    driveCombo = new QComboBox();
    driveCombo->setMinimumHeight(44);
    fixComboBoxPopup(driveCombo);

    refreshBtn = new QPushButton("↻ Обновить");
    refreshBtn->setMinimumHeight(44);
    refreshBtn->setToolTip("Пересканировать список подключённых накопителей и карт памяти");

    scanBtn = new QPushButton("▶  Запустить экспресс-анализ");
    scanBtn->setObjectName("primaryBtn");
    scanBtn->setMinimumSize(270, 44);

    topBar->addWidget(driveCaption);
    topBar->addWidget(driveCombo, 1);
    topBar->addWidget(refreshBtn);
    topBar->addWidget(scanBtn);

    driveMetaLabel = new QLabel("Файловая система: — | Доступный объём: —");
    driveMetaLabel->setObjectName("mutedLabel");

    progressBar = new QProgressBar();
    progressBar->setFixedHeight(10);
    progressBar->setTextVisible(false);
    progressBar->setRange(0, 100);
    progressBar->setValue(0);

    controlLayout->addLayout(topBar);
    controlLayout->addWidget(driveMetaLabel);
    controlLayout->addWidget(progressBar);
    mainLayout->addWidget(controlCard);

    // 3. ПАНЕЛЬ ТЕЛЕМЕТРИИ (4 КАРТОЧКИ ПОКАЗАТЕЛЕЙ)
    auto* kpiLayout = new QHBoxLayout();
    kpiLayout->setSpacing(16);

    auto createKpiCard = [](const QString& title, const QString& accentHex,
                            QLabel*& valueOut, QLabel*& subOut, const QString& initialSub) {
        auto* card = new QFrame();
        card->setObjectName("kpiCard");
        card->setStyleSheet(QString(
                                "#kpiCard { "
                                "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #FFFFFF, stop:1 #F8FAFC); "
                                "  border: 1px solid #CBD5E1; "
                                "  border-top: 5px solid %1; "
                                "  border-bottom: 2.5px solid #B8C4D4; "
                                "  border-radius: 8px; "
                                "}").arg(accentHex));

        auto* lay = new QVBoxLayout(card);
        lay->setContentsMargins(18, 12, 18, 12);
        lay->setSpacing(4);

        auto* lblTitle = new QLabel(title);
        lblTitle->setObjectName("kpiTitle");

        valueOut = new QLabel("0");
        valueOut->setObjectName("kpiValue");
        valueOut->setStyleSheet(QString("color: %1; font-size: 26px; font-weight: 800; background: transparent;").arg(accentHex));

        subOut = new QLabel(initialSub);
        subOut->setObjectName("kpiSub");

        lay->addWidget(lblTitle);
        lay->addWidget(valueOut);
        lay->addWidget(subOut);
        return card;
    };

    QLabel* dummySub1 = nullptr;
    QLabel* dummySub2 = nullptr;

    kpiLayout->addWidget(createKpiCard("ПРОВЕРЕНО ОБЪЕКТОВ", "#0039A6", kpiScannedValue, kpiScannedSub, "Файлов: 0 | Папок: 0"));
    kpiLayout->addWidget(createKpiCard("КРИТИЧЕСКИЕ УГРОЗЫ", "#D52B1E", kpiHighValue, dummySub1, "Маскировка, автозапуск, подмена"));
    kpiLayout->addWidget(createKpiCard("ПОДОЗРИТЕЛЬНЫЕ / СКРЫТЫЕ", "#D97706", kpiMedLowValue, dummySub2, "Макросы, ярлыки, скрытые атрибуты"));
    kpiLayout->addWidget(createKpiCard("ИНДЕКС РИСКА", "#1E293B", kpiScoreValue, kpiTimeSub, "Время анализа: 0.00 сек"));

    mainLayout->addLayout(kpiLayout);

    // 4. КАРТОЧКА ИТОГОВОГО ВЕРДИКТА И РЕКОМЕНДАЦИИ
    verdictCard = new QFrame();
    verdictCard->setObjectName("verdictCard");

    auto* vLayout = new QHBoxLayout(verdictCard);
    vLayout->setContentsMargins(20, 12, 20, 12);
    vLayout->setSpacing(18);

    verdictBadge = new QLabel("СТАТУС");
    verdictBadge->setAlignment(Qt::AlignCenter);
    verdictBadge->setFixedSize(134, 44);

    auto* vTextLayout = new QVBoxLayout();
    vTextLayout->setSpacing(4);
    verdictTitle = new QLabel();
    verdictTitle->setObjectName("verdictTitle");
    verdictAction = new QLabel();
    verdictAction->setWordWrap(true);
    vTextLayout->addWidget(verdictTitle);
    vTextLayout->addWidget(verdictAction);

    auto* meterLayout = new QVBoxLayout();
    meterLayout->setSpacing(6);
    auto* meterCaption = new QLabel("Шкала критичности:");
    meterCaption->setObjectName("mutedLabel");
    riskMeterBar = new QProgressBar();
    riskMeterBar->setFixedSize(210, 14);
    riskMeterBar->setRange(0, 100);
    riskMeterBar->setTextVisible(false);
    meterLayout->addWidget(meterCaption);
    meterLayout->addWidget(riskMeterBar);

    vLayout->addWidget(verdictBadge);
    vLayout->addLayout(vTextLayout, 1);
    vLayout->addLayout(meterLayout);
    verdictCard->hide();
    mainLayout->addWidget(verdictCard);

    // 5. ПАНЕЛЬ ФИЛЬТРАЦИИ И ПОИСКА
    auto* filterBar = new QHBoxLayout();
    filterBar->setSpacing(12);

    searchEdit = new QLineEdit();
    searchEdit->setPlaceholderText("Поиск по имени файла, пути или описанию угрозы...");
    searchEdit->setMinimumHeight(40);
    searchEdit->setClearButtonEnabled(true);

    riskFilterCombo = new QComboBox();
    riskFilterCombo->setMinimumHeight(40);
    riskFilterCombo->setMinimumWidth(220);
    riskFilterCombo->addItem("Все уровни риска", "ALL");
    riskFilterCombo->addItem("Только критические", "HIGH");
    riskFilterCombo->addItem("Критические и средние", "ELEVATED");
    fixComboBoxPopup(riskFilterCombo);

    categoryFilterCombo = new QComboBox();
    categoryFilterCombo->setMinimumHeight(40);
    categoryFilterCombo->setMinimumWidth(250);
    categoryFilterCombo->addItem("Все категории артефактов", "ALL");
    fixComboBoxPopup(categoryFilterCombo);

    filterBar->addWidget(searchEdit, 1);
    filterBar->addWidget(riskFilterCombo);
    filterBar->addWidget(categoryFilterCombo);
    mainLayout->addLayout(filterBar);

    // 6. РАБОЧАЯ ОБЛАСТЬ: ТАБЛИЦА НАХОДОК + ИНСПЕКТОР ДЕТАЛЕЙ
    auto* splitter = new QSplitter(Qt::Horizontal);
    splitter->setHandleWidth(10);

    auto* tableCard = new QFrame();
    tableCard->setObjectName("panelCard");
    auto* tableCardLayout = new QVBoxLayout(tableCard);
    tableCardLayout->setContentsMargins(2, 2, 2, 2);

    findingsTable = new QTableWidget(0, 5);
    findingsTable->setHorizontalHeaderLabels({"Риск", "Баллы", "Категория", "Имя объекта", "Описание выявленного артефакта"});
    findingsTable->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Interactive);
    findingsTable->setColumnWidth(0, 105);
    findingsTable->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Interactive);
    findingsTable->setColumnWidth(1, 75);
    findingsTable->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Interactive);
    findingsTable->setColumnWidth(2, 210);
    findingsTable->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Interactive);
    findingsTable->setColumnWidth(3, 210);
    findingsTable->horizontalHeader()->setSectionResizeMode(4, QHeaderView::Stretch);
    findingsTable->verticalHeader()->setVisible(false);
    findingsTable->verticalHeader()->setDefaultSectionSize(38);
    findingsTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    findingsTable->setSelectionMode(QAbstractItemView::SingleSelection);
    findingsTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    findingsTable->setShowGrid(false);
    findingsTable->setAlternatingRowColors(true);
    findingsTable->setFrameShape(QFrame::NoFrame);
    tableCardLayout->addWidget(findingsTable);

    auto* inspectorFrame = new QFrame();
    inspectorFrame->setObjectName("inspectorCard");
    auto* inspectorOuterLayout = new QVBoxLayout(inspectorFrame);
    inspectorOuterLayout->setContentsMargins(18, 14, 18, 14);
    inspectorOuterLayout->setSpacing(10);

    auto* inspHeader = new QLabel("ИНСПЕКТОР АРТЕФАКТА");
    inspHeader->setObjectName("inspectorHeader");
    inspectorOuterLayout->addWidget(inspHeader);

    auto* inspScroll = new QScrollArea();
    inspScroll->setWidgetResizable(true);
    inspScroll->setFrameShape(QFrame::NoFrame);
    inspScroll->setStyleSheet("QScrollArea { background: transparent; } QScrollArea > QWidget > QWidget { background: transparent; }");

    auto* inspContent = new QWidget();
    auto* inspLayout = new QVBoxLayout(inspContent);
    inspLayout->setContentsMargins(0, 4, 6, 4);
    inspLayout->setSpacing(12);

    inspectorTitleLabel = new QLabel("Выберите строку в таблице");
    inspectorTitleLabel->setObjectName("inspectorFileTitle");
    inspectorTitleLabel->setWordWrap(true);
    inspectorTitleLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    inspLayout->addWidget(inspectorTitleLabel);

    auto* metaGrid = new QGridLayout();
    metaGrid->setHorizontalSpacing(16);
    metaGrid->setVerticalSpacing(10);

    auto* lblCatKey = new QLabel("Категория:");
    lblCatKey->setObjectName("mutedLabel");
    inspectorCategoryLabel = new QLabel("—");
    inspectorCategoryLabel->setObjectName("boldLabel");
    inspectorCategoryLabel->setWordWrap(true);
    inspectorCategoryLabel->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);

    auto* lblSizeKey = new QLabel("Размер:");
    lblSizeKey->setObjectName("mutedLabel");
    inspectorSizeLabel = new QLabel("—");
    inspectorSizeLabel->setObjectName("boldLabel");

    auto* lblAttrKey = new QLabel("Скрыт / Системный:");
    lblAttrKey->setObjectName("mutedLabel");
    inspectorAttrLabel = new QLabel("—");
    inspectorAttrLabel->setObjectName("boldLabel");
    inspectorAttrLabel->setWordWrap(true);

    metaGrid->addWidget(lblCatKey, 0, 0, Qt::AlignTop);
    metaGrid->addWidget(inspectorCategoryLabel, 0, 1, Qt::AlignTop);
    metaGrid->addWidget(lblSizeKey, 1, 0, Qt::AlignTop);
    metaGrid->addWidget(inspectorSizeLabel, 1, 1, Qt::AlignTop);
    metaGrid->addWidget(lblAttrKey, 2, 0, Qt::AlignTop);
    metaGrid->addWidget(inspectorAttrLabel, 2, 1, Qt::AlignTop);
    metaGrid->setColumnMinimumWidth(0, 145);
    metaGrid->setColumnStretch(1, 1);
    inspLayout->addLayout(metaGrid);

    auto* pathBlock = new QVBoxLayout();
    pathBlock->setSpacing(5);
    auto* pathCaption = new QLabel("Полный путь на носителе:");
    pathCaption->setObjectName("mutedLabel");
    inspectorPathEdit = new QLineEdit();
    inspectorPathEdit->setMinimumHeight(38);
    inspectorPathEdit->setReadOnly(true);
    inspectorPathEdit->setPlaceholderText("—");
    pathBlock->addWidget(pathCaption);
    pathBlock->addWidget(inspectorPathEdit);
    inspLayout->addLayout(pathBlock);

    auto* hashBlock = new QVBoxLayout();
    hashBlock->setSpacing(5);
    auto* hashCaption = new QLabel("Контрольная сумма файла:");
    hashCaption->setObjectName("mutedLabel");
    auto* hashRow = new QHBoxLayout();
    hashRow->setSpacing(8);
    inspectorHashEdit = new QLineEdit();
    inspectorHashEdit->setMinimumHeight(38);
    inspectorHashEdit->setReadOnly(true);
    inspectorHashEdit->setPlaceholderText("—");
    copyHashBtn = new QPushButton("Копировать");
    copyHashBtn->setMinimumHeight(38);
    copyHashBtn->setEnabled(false);
    hashRow->addWidget(inspectorHashEdit, 1);
    hashRow->addWidget(copyHashBtn);
    hashBlock->addWidget(hashCaption);
    hashBlock->addLayout(hashRow);
    inspLayout->addLayout(hashBlock);

    auto* descBlock = new QVBoxLayout();
    descBlock->setSpacing(5);
    auto* descCaption = new QLabel("Детализация срабатывания:");
    descCaption->setObjectName("mutedLabel");
    inspectorDescEdit = new QTextEdit();
    inspectorDescEdit->setMinimumHeight(85);
    inspectorDescEdit->setReadOnly(true);
    inspectorDescEdit->setPlaceholderText("Подробная техническая информация о выбранном файле...");
    descBlock->addWidget(descCaption);
    descBlock->addWidget(inspectorDescEdit, 1);
    inspLayout->addLayout(descBlock, 1);

    inspScroll->setWidget(inspContent);
    inspectorOuterLayout->addWidget(inspScroll, 1);

    splitter->addWidget(tableCard);
    splitter->addWidget(inspectorFrame);
    splitter->setStretchFactor(0, 62);
    splitter->setStretchFactor(1, 38);
    mainLayout->addWidget(splitter, 1);

    // 7. НИЖНЯЯ ПАНЕЛЬ ДЕЙСТВИЙ И ЭКСПОРТА
    auto* bottomBar = new QHBoxLayout();
    bottomBar->setSpacing(14);

    statusLabel = new QLabel("Готов к работе. Подключите съёмный носитель для экспресс-проверки.");
    statusLabel->setObjectName("mutedLabel");

    previewBtn = new QPushButton("Открыть веб-отчёт в браузере");
    previewBtn->setMinimumHeight(44);
    previewBtn->setEnabled(false);

    exportBtn = new QPushButton("Сохранить отчёт в файл...");
    exportBtn->setObjectName("secondaryBlueBtn");
    exportBtn->setMinimumHeight(44);
    exportBtn->setEnabled(false);

    bottomBar->addWidget(statusLabel, 1);
    bottomBar->addWidget(previewBtn);
    bottomBar->addWidget(exportBtn);
    mainLayout->addLayout(bottomBar);

    rootLayout->addWidget(bodyWidget, 1);
    setCentralWidget(central);

    scanOverlay = new ScanLoadingOverlay(this);

    connect(refreshBtn, &QPushButton::clicked, this, &MainWindow::refreshDrives);
    connect(scanBtn, &QPushButton::clicked, this, &MainWindow::startScan);
    connect(searchEdit, &QLineEdit::textChanged, this, &MainWindow::rebuildTable);
    connect(riskFilterCombo, &QComboBox::currentIndexChanged, this, &MainWindow::rebuildTable);
    connect(categoryFilterCombo, &QComboBox::currentIndexChanged, this, &MainWindow::rebuildTable);
    connect(findingsTable, &QTableWidget::itemSelectionChanged, this, &MainWindow::onTableSelectionChanged);
    connect(copyHashBtn, &QPushButton::clicked, this, &MainWindow::copySelectedHash);
    connect(previewBtn, &QPushButton::clicked, this, &MainWindow::openHtmlInBrowser);
    connect(exportBtn, &QPushButton::clicked, this, &MainWindow::exportReport);
    connect(&watcher, &QFutureWatcher<ScanReport>::finished, this, &MainWindow::onScanFinished);

    connect(driveCombo, &QComboBox::currentIndexChanged, this, [this](int idx) {
        if (idx < 0) return;
        QString root = driveCombo->currentData().toString();
        if (root.isEmpty()) {
            driveMetaLabel->setText("Файловая система: — | Доступный объём: —");
            return;
        }
        QStorageInfo info(root);
        if (info.isValid() && info.isReady()) {
            double totalGb = info.bytesTotal() / (1024.0 * 1024.0 * 1024.0);
            double freeGb = info.bytesAvailable() / (1024.0 * 1024.0 * 1024.0);
            driveMetaLabel->setText(
                QString("Файловая система: %1 | Занято: %2 ГБ из %3 ГБ | Режим доступа: только для чтения")
                    .arg(QString::fromLatin1(info.fileSystemType()))
                    .arg(totalGb - freeGb, 0, 'f', 2)
                    .arg(totalGb, 0, 'f', 2)
                );
        }
    });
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
            if (name.isEmpty()) name = "Съёмный накопитель";
            double gb = storage.bytesTotal() / (1024.0 * 1024.0 * 1024.0);
            QString itemText = QString("%1 (%2) — %3 ГБ").arg(name, root).arg(gb, 0, 'f', 1);
            driveCombo->addItem(itemText, root);
        }
    }

    bool found = driveCombo->count() > 0;
    if (!found) {
        driveCombo->addItem("Съёмные носители не обнаружены", "");
        driveMetaLabel->setText("Подключите накопитель или карту памяти и нажмите «Обновить»");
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
    previewBtn->setEnabled(false);
    exportBtn->setEnabled(false);
    verdictCard->hide();
    findingsTable->setRowCount(0);
    displayedFindingIndices.clear();
    clearInspector();

    progressBar->setRange(0, 100);
    progressBar->setValue(35);
    statusLabel->setText("Выполняется экспресс-сканирование носителя...");
    g_uiProgressThrottle.start();

    if (scanOverlay) {
        scanOverlay->startAnimation(driveLabel);
    }

    auto future = QtConcurrent::run([this, rootPath, driveLabel]() {
        return DriveScanner::scanDrive(
            rootPath.toStdWString(),
            driveLabel.toStdWString(),
            [this](size_t count, const std::wstring& path) {
                if (g_uiProgressThrottle.isValid() && g_uiProgressThrottle.elapsed() < 100) {
                    return;
                }
                g_uiProgressThrottle.restart();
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
    kpiScannedValue->setText(QString::number(scannedFiles));
    progressBar->setValue(std::min(90, 35 + static_cast<int>(scannedFiles % 55)));
    statusLabel->setText(QString("Проверено файлов: %1 | Текущий объект: %2").arg(scannedFiles).arg(currentFile));
    if (scanOverlay && scanOverlay->isVisible()) {
        scanOverlay->updateProgress(scannedFiles, currentFile);
    }
}

void MainWindow::onScanFinished() {
    lastReport = watcher.result();
    hasReport = true;

    auto finalizeUi = [this]() {
        progressBar->setRange(0, 100);
        progressBar->setValue(100);
        scanBtn->setEnabled(true);
        refreshBtn->setEnabled(true);
        previewBtn->setEnabled(true);
        exportBtn->setEnabled(true);

        updateTelemetryCards(lastReport);
        updateVerdictBanner(lastReport);
        populateCategoryFilter(lastReport);
        rebuildTable();

        statusLabel->setText(
            QString("Проверка завершена за %1 сек | Проверено файлов: %2 | Обнаружено артефактов: %3")
                .arg(lastReport.durationSeconds, 0, 'f', 2)
                .arg(lastReport.totalFilesScanned)
                .arg(lastReport.findings.size())
            );
    };

    if (scanOverlay) {
        scanOverlay->updateProgress(lastReport.totalFilesScanned, "Проверка завершена");
        scanOverlay->finishAnimation(finalizeUi);
    } else {
        finalizeUi();
    }
}

void MainWindow::updateTelemetryCards(const ScanReport& report) {
    int highCount = 0;
    int medLowCount = 0;
    for (const auto& f : report.findings) {
        if (f.risk == RiskLevel::High) ++highCount;
        else ++medLowCount;
    }

    kpiScannedValue->setText(QString::number(report.totalFilesScanned + report.totalDirsScanned));
    kpiScannedSub->setText(QString("Файлов: %1 | Папок: %2")
                               .arg(report.totalFilesScanned)
                               .arg(report.totalDirsScanned));

    kpiHighValue->setText(QString::number(highCount));
    kpiMedLowValue->setText(QString::number(medLowCount));
    kpiScoreValue->setText(QString::number(report.totalRiskScore));
    kpiTimeSub->setText(QString("Время анализа: %1 сек").arg(report.durationSeconds, 0, 'f', 2));
}

void MainWindow::updateVerdictBanner(const ScanReport& report) {
    QString accent = "#15803D";
    QString badgeBg = "#DCFCE7";
    QString badgeText = "БЕЗОПАСНО";

    if (report.verdict == VerdictType::Quarantine) {
        accent = "#D97706";
        badgeBg = "#FEF3C7";
        badgeText = "ВНИМАНИЕ";
    } else if (report.verdict == VerdictType::DeepForensics) {
        accent = "#D52B1E";
        badgeBg = "#FEE2E2";
        badgeText = "УГРОЗА";
    }

    verdictCard->setStyleSheet(QString(
                                   "#verdictCard { "
                                   "  background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #FFFFFF, stop:1 #F8FAFC); "
                                   "  border: 1px solid #CBD5E1; "
                                   "  border-left: 8px solid %1; "
                                   "  border-bottom: 2.5px solid #B8C4D4; "
                                   "  border-radius: 8px; "
                                   "}").arg(accent));

    verdictBadge->setStyleSheet(QString(
                                    "background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #FFFFFF, stop:0.25 %1, stop:1 %1); "
                                    "color: %2; font-weight: 800; font-size: 12.5px; "
                                    "border-radius: 6px; border: 1.5px solid %2; border-bottom: 2.5px solid %2;").arg(badgeBg, accent));
    verdictBadge->setText(badgeText);

    verdictTitle->setStyleSheet(QString("color: %1; font-weight: 800; font-size: 16.5px; background: transparent;").arg(accent));
    verdictTitle->setText(QString::fromStdString(ScannerUtils::verdictTitleRu(report.verdict)));
    verdictAction->setText(QString::fromStdString(ScannerUtils::verdictRecommendationRu(report.verdict)));

    int cappedScore = std::min(100, report.totalRiskScore);
    riskMeterBar->setValue(cappedScore);
    riskMeterBar->setStyleSheet(QString(
                                    "QProgressBar { background-color: #E2E8F0; border: 1px solid #CBD5E1; border-radius: 6px; } "
                                    "QProgressBar::chunk { background-color: %1; border-radius: 5px; }").arg(accent));

    verdictCard->show();
}

void MainWindow::populateCategoryFilter(const ScanReport& report) {
    categoryFilterCombo->blockSignals(true);
    categoryFilterCombo->clear();
    categoryFilterCombo->addItem("Все категории артефактов", "ALL");

    QSet<QString> uniqueCategories;
    for (const auto& f : report.findings) {
        uniqueCategories.insert(QString::fromStdString(f.category));
    }
    for (const QString& cat : uniqueCategories) {
        categoryFilterCombo->addItem(cat, cat);
    }
    categoryFilterCombo->blockSignals(false);
}

void MainWindow::rebuildTable() {
    findingsTable->setUpdatesEnabled(false);
    findingsTable->setRowCount(0);
    displayedFindingIndices.clear();
    clearInspector();

    if (!hasReport) {
        findingsTable->setUpdatesEnabled(true);
        return;
    }

    QString query = searchEdit->text().trimmed();
    QString riskFilter = riskFilterCombo->currentData().toString();
    QString catFilter = categoryFilterCombo->currentData().toString();

    for (size_t i = 0; i < lastReport.findings.size(); ++i) {
        const auto& f = lastReport.findings[i];

        if (riskFilter == "HIGH" && f.risk != RiskLevel::High) continue;
        if (riskFilter == "ELEVATED" && f.risk == RiskLevel::Low) continue;

        QString qCat = QString::fromStdString(f.category);
        if (catFilter != "ALL" && qCat != catFilter) continue;

        QString qName = QString::fromStdWString(f.fileName);
        QString qPath = QString::fromStdWString(f.filePath);
        QString qDesc = QString::fromStdString(f.description);

        if (!query.isEmpty()) {
            bool match = qName.contains(query, Qt::CaseInsensitive) ||
                         qPath.contains(query, Qt::CaseInsensitive) ||
                         qDesc.contains(query, Qt::CaseInsensitive);
            if (!match) continue;
        }

        displayedFindingIndices.push_back(i);
        int row = findingsTable->rowCount();
        findingsTable->insertRow(row);

        auto* riskItem = new QTableWidgetItem(QString::fromStdString(ScannerUtils::riskLevelToRu(f.risk)));
        auto* scoreItem = new QTableWidgetItem(QString("+%1").arg(f.score));
        scoreItem->setTextAlignment(Qt::AlignCenter);

        if (f.risk == RiskLevel::High) {
            riskItem->setForeground(QColor("#D52B1E"));
            scoreItem->setForeground(QColor("#D52B1E"));
            QFont boldFont = riskItem->font();
            boldFont.setBold(true);
            riskItem->setFont(boldFont);
            scoreItem->setFont(boldFont);
        } else if (f.risk == RiskLevel::Medium) {
            riskItem->setForeground(QColor("#D97706"));
            scoreItem->setForeground(QColor("#D97706"));
        } else {
            riskItem->setForeground(QColor("#0039A6"));
            scoreItem->setForeground(QColor("#475569"));
        }

        auto* catItem = new QTableWidgetItem(qCat);
        auto* nameItem = new QTableWidgetItem(qName);
        auto* descItem = new QTableWidgetItem(qDesc);

        catItem->setForeground(QColor("#0F172A"));
        nameItem->setForeground(QColor("#0F172A"));
        descItem->setForeground(QColor("#1E293B"));

        findingsTable->setItem(row, 0, riskItem);
        findingsTable->setItem(row, 1, scoreItem);
        findingsTable->setItem(row, 2, catItem);
        findingsTable->setItem(row, 3, nameItem);
        findingsTable->setItem(row, 4, descItem);
    }

    findingsTable->resizeColumnToContents(0);
    findingsTable->resizeColumnToContents(1);
    findingsTable->resizeColumnToContents(2);
    findingsTable->setUpdatesEnabled(true);

    if (!displayedFindingIndices.empty()) {
        findingsTable->selectRow(0);
    }
}

void MainWindow::onTableSelectionChanged() {
    auto selected = findingsTable->selectionModel()->selectedRows();
    if (selected.isEmpty() || !hasReport) {
        clearInspector();
        return;
    }

    int row = selected.first().row();
    if (row < 0 || static_cast<size_t>(row) >= displayedFindingIndices.size()) {
        clearInspector();
        return;
    }

    const auto& f = lastReport.findings[displayedFindingIndices[row]];
    inspectorTitleLabel->setText(QString::fromStdWString(f.fileName));
    inspectorCategoryLabel->setText(QString::fromStdString(f.category));
    inspectorSizeLabel->setText(f.fileSize > 0
                                    ? QString::fromStdString(ScannerUtils::formatBytes(f.fileSize))
                                    : "Директория / 0 Б");
    inspectorAttrLabel->setText(f.isHidden ? "Да (обнаружен атрибут)" : "Нет");
    inspectorPathEdit->setText(QString::fromStdWString(f.filePath));
    inspectorHashEdit->setText(f.sha256.empty() ? "Не применимо (папка)" : QString::fromStdString(f.sha256));
    copyHashBtn->setEnabled(!f.sha256.empty());
    inspectorDescEdit->setPlainText(QString::fromStdString(f.description));
}

void MainWindow::clearInspector() {
    inspectorTitleLabel->setText("Выберите объект в таблице");
    inspectorCategoryLabel->setText("—");
    inspectorSizeLabel->setText("—");
    inspectorAttrLabel->setText("—");
    inspectorPathEdit->clear();
    inspectorHashEdit->clear();
    copyHashBtn->setEnabled(false);
    inspectorDescEdit->clear();
}

void MainWindow::copySelectedHash() {
    if (!inspectorHashEdit->text().isEmpty()) {
        QGuiApplication::clipboard()->setText(inspectorHashEdit->text());
        statusLabel->setText("Контрольная сумма скопирована в буфер обмена.");
    }
}

void MainWindow::openHtmlInBrowser() {
    if (!hasReport) return;
    QString tempPath = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + "/usb_express_report_preview.html";
    if (ReportExporter::exportToHtml(lastReport, tempPath)) {
        QDesktopServices::openUrl(QUrl::fromLocalFile(tempPath));
    } else {
        QMessageBox::warning(this, "Ошибка", "Не удалось сформировать временный веб-отчёт.");
    }
}

void MainWindow::exportReport() {
    if (!hasReport) return;

    QString defaultDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    QString defaultFile = defaultDir + "/otchet_proverki_nositelya.xlsx";

    // DontUseNativeDialog исключает задержку от подгрузки сторонних расширений Проводника Windows
    QString savePath = QFileDialog::getSaveFileName(
        this,
        "Сохранить подробный отчёт",
        defaultFile,
        "Электронная таблица (*.xlsx);;Веб-страница отчёта (*.html);;Структурированные данные (*.json)",
        nullptr,
        QFileDialog::DontUseNativeDialog
        );

    if (savePath.isEmpty()) return;

    bool ok = false;
    if (savePath.endsWith(".json", Qt::CaseInsensitive)) {
        ok = ReportExporter::exportToJson(lastReport, savePath);
    } else if (savePath.endsWith(".html", Qt::CaseInsensitive) || savePath.endsWith(".htm", Qt::CaseInsensitive)) {
        ok = ReportExporter::exportToHtml(lastReport, savePath);
    } else {
        if (!savePath.endsWith(".xlsx", Qt::CaseInsensitive)) {
            savePath += ".xlsx";
        }
        ok = ReportExporter::exportToExcel(lastReport, savePath);
    }

    if (ok) {
        QMessageBox::information(this, "Отчёт сохранён", "Подробный протокол проверки сохранён:\n" + savePath);
    } else {
        QMessageBox::warning(this, "Ошибка сохранения", "Не удалось записать файл отчёта.");
    }
}

void MainWindow::applyTricolorStyle() {
    qApp->setStyle(new CleanArrowProxyStyle(QStyleFactory::create("Fusion")));

#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
    QGuiApplication::styleHints()->setColorScheme(Qt::ColorScheme::Light);
#endif

    QPalette lightPalette;
    lightPalette.setColor(QPalette::Window, QColor("#E8EEF6"));
    lightPalette.setColor(QPalette::WindowText, QColor("#0F172A"));
    lightPalette.setColor(QPalette::Base, QColor("#FFFFFF"));
    lightPalette.setColor(QPalette::AlternateBase, QColor("#F8FAFC"));
    lightPalette.setColor(QPalette::ToolTipBase, QColor("#FFFFFF"));
    lightPalette.setColor(QPalette::ToolTipText, QColor("#0F172A"));
    lightPalette.setColor(QPalette::Text, QColor("#0F172A"));
    lightPalette.setColor(QPalette::Button, QColor("#FFFFFF"));
    lightPalette.setColor(QPalette::ButtonText, QColor("#0F172A"));
    lightPalette.setColor(QPalette::BrightText, QColor("#D52B1E"));
    lightPalette.setColor(QPalette::Highlight, QColor("#DBEAFE"));
    lightPalette.setColor(QPalette::HighlightedText, QColor("#0F172A"));
    qApp->setPalette(lightPalette);

    setStyleSheet(R"(
        QMainWindow {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #E4ECF7, stop:1 #EDF2F9);
        }
        QLabel { color: #0F172A; font-family: 'Segoe UI'; font-size: 14px; background: transparent; }
        #boldLabel { font-weight: 700; color: #0F172A; font-size: 14px; }
        #mutedLabel { color: #475569; font-size: 13px; }

        #headerTitle { color: #FFFFFF; font-size: 21px; font-weight: 800; letter-spacing: 0.7px; background: transparent; }
        #headerSubtitle { color: #DBEAFE; font-size: 13.5px; background: transparent; }
        #headerBadge {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #FFFFFF, stop:1 #EFF6FF);
            color: #0039A6;
            font-weight: 800; font-size: 12px;
            padding: 6px 14px;
            border: 1px solid #BFDBFE;
            border-bottom: 2px solid #93C5FD;
            border-radius: 6px;
        }

        #panelCard, #inspectorCard {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #FFFFFF, stop:1 #F8FAFC);
            border: 1px solid #CBD5E1;
            border-top: 1px solid #FFFFFF;
            border-bottom: 2.5px solid #B8C4D4;
            border-radius: 8px;
        }
        #kpiTitle { color: #475569; font-size: 12px; font-weight: 800; letter-spacing: 0.4px; }
        #kpiSub { color: #64748B; font-size: 12px; }
        #inspectorHeader {
            color: #0039A6; font-size: 13.5px; font-weight: 800;
            border-bottom: 2.5px solid #D52B1E; padding-bottom: 6px;
        }
        #inspectorFileTitle {
            background-color: #EFF6FF;
            color: #0039A6;
            font-weight: 800;
            font-size: 14.5px;
            padding: 8px 12px;
            border-left: 4px solid #0039A6;
            border-radius: 4px;
        }

        QLineEdit {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #F8FAFC, stop:0.15 #FFFFFF, stop:1 #FFFFFF);
            border: 1px solid #CBD5E1;
            border-top: 1.5px solid #B8C4D4;
            border-radius: 8px;
            padding: 6px 12px;
            color: #0F172A;
            font-size: 14px;
        }
        QLineEdit:focus { border: 1.5px solid #0039A6; background: #FFFFFF; }

        QComboBox {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #FFFFFF, stop:1 #F1F5F9);
            border: 1px solid #CBD5E1;
            border-bottom: 2.5px solid #B0BDCE;
            border-radius: 8px;
            padding: 6px 36px 6px 14px;
            color: #0F172A;
            font-size: 14px;
            font-weight: 500;
        }
        QComboBox:hover {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #FFFFFF, stop:1 #E8EEF6);
            border-color: #94A3B8;
        }
        QComboBox:focus, QComboBox:on {
            border: 1.5px solid #0039A6;
        }
        QComboBox::drop-down {
            subcontrol-origin: border;
            subcontrol-position: top right;
            width: 34px;
            border-left: 1px solid #E2E8F0;
            border-top-right-radius: 8px;
            border-bottom-right-radius: 8px;
            background: transparent;
        }
        QComboBox::down-arrow {
            width: 14px;
            height: 14px;
        }

        QTextEdit {
            background: #F8FAFC;
            border: 1px solid #CBD5E1;
            border-top: 1.5px solid #B8C4D4;
            border-radius: 8px;
            padding: 8px;
            color: #0F172A;
            font-size: 13.5px;
        }

        QPushButton {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #FFFFFF, stop:1 #E8EEF6);
            border: 1px solid #CBD5E1;
            border-bottom: 2.5px solid #AEBCCE;
            border-radius: 8px;
            padding: 6px 18px;
            color: #0F172A;
            font-weight: 600;
            font-size: 14px;
        }
        QPushButton:hover {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #FFFFFF, stop:1 #DCE5F2);
            border-color: #94A3B8;
        }
        QPushButton:pressed {
            background: #DCE5F2;
            border-bottom: 1px solid #94A3B8;
            padding-top: 8px;
        }
        QPushButton:disabled { color: #94A3B8; background: #F1F5F9; border-bottom: 1px solid #CBD5E1; }

        #primaryBtn {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #1456CC, stop:0.5 #0039A6, stop:1 #002875);
            color: #FFFFFF;
            border: 1px solid #002875;
            border-top: 1px solid #5B94FF;
            border-bottom: 3px solid #001B52;
            font-weight: 700;
            font-size: 14.5px;
        }
        #primaryBtn:hover {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #1E63E0, stop:0.5 #0042BF, stop:1 #00318F);
        }
        #primaryBtn:pressed {
            background: #002875;
            border-bottom: 1px solid #001B52;
            padding-top: 8px;
        }
        #primaryBtn:disabled { background: #94A3B8; border: none; color: #FFFFFF; }

        #secondaryBlueBtn {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #F5F9FF, stop:1 #DBEAFE);
            color: #0039A6;
            border: 1px solid #60A5FA;
            border-bottom: 2.5px solid #2563EB;
            font-weight: 700;
            font-size: 14px;
        }
        #secondaryBlueBtn:hover {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #EFF6FF, stop:1 #BFDBFE);
        }
        #secondaryBlueBtn:pressed {
            background: #BFDBFE;
            border-bottom: 1px solid #2563EB;
            padding-top: 8px;
        }

        QProgressBar {
            background-color: #E2E8F0;
            border: 1px solid #CBD5E1;
            border-radius: 5px;
        }
        QProgressBar::chunk {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #F87171, stop:0.4 #D52B1E, stop:1 #991B1B);
            border-radius: 4px;
        }

        QTableWidget {
            background-color: #FFFFFF;
            alternate-background-color: #F8FAFC;
            color: #0F172A;
            border: none;
            border-radius: 6px;
            font-size: 13.5px;
            selection-background-color: #DBEAFE;
            selection-color: #0F172A;
            outline: 0;
        }
        QTableWidget::item {
            color: #0F172A;
            padding: 5px 10px;
            border-bottom: 1px solid #F1F5F9;
        }
        QTableWidget::item:selected {
            background-color: #DBEAFE;
            color: #0F172A;
        }
        QHeaderView::section {
            background: qlineargradient(x1:0, y1:0, x2:0, y2:1, stop:0 #FFFFFF, stop:1 #E8EEF6);
            color: #0039A6;
            font-weight: 800;
            font-size: 13.5px;
            border: none;
            border-right: 1px solid #DCE5F2;
            border-bottom: 2.5px solid #0039A6;
            padding: 10px 12px;
        }
    )");
}