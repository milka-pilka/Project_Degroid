#pragma once

#include <QWidget>
#include <QFrame>
#include <QTimer>
#include <QElapsedTimer>
#include <QStringList>
#include <functional>

// =============================================================================
// 1. ЭКРАН ЗАГРУЗКИ ПРИ ЗАПУСКЕ ПРИЛОЖЕНИЯ
// =============================================================================
class StartupSplashScreen : public QWidget {
    Q_OBJECT

public:
    explicit StartupSplashScreen(QWidget* parent = nullptr);
    void startSequence(std::function<void()> onCompleted);

protected:
    void paintEvent(QPaintEvent* event) override;

private slots:
    void onAnimTick();
    void onStepTick();

private:
    QTimer animTimer;
    QTimer stepTimer;
    double radarAngle = 0.0;
    double pulsePhase = 0.0;
    int currentProgress = 0;
    int targetProgress = 0;
    int currentStepIndex = 0;
    QStringList bootSteps;
    std::function<void()> completionCallback;
};

// =============================================================================
// 2. ЗАЦИКЛЕННАЯ АНИМАЦИЯ В ШАПКЕ ГЛАВНОГО МЕНЮ (ТРИКОЛОР + РАДАР)
// =============================================================================
class AnimatedHeaderWidget : public QFrame {
    Q_OBJECT

public:
    explicit AnimatedHeaderWidget(QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent* event) override;

private slots:
    void onAnimTick();

private:
    QTimer animTimer;
    double wavePhase = 0.0;
    double scannerAngle = 0.0;
    double pulsePhase = 0.0;
};

// =============================================================================
// 3. АНИМИРОВАННЫЙ ОВЕРЛЕЙ ВО ВРЕМЯ СКАНИРОВАНИЯ НОСИТЕЛЯ
// =============================================================================
class ScanLoadingOverlay : public QWidget {
    Q_OBJECT

public:
    explicit ScanLoadingOverlay(QWidget* parent = nullptr);

    void startAnimation(const QString& driveName);
    void updateProgress(size_t filesScanned, const QString& currentPath);
    void finishAnimation(std::function<void()> onHidden);

protected:
    void paintEvent(QPaintEvent* event) override;

private slots:
    void onAnimTick();

private:
    QTimer animTimer;
    QElapsedTimer elapsedTimer;

    double radarAngle = 0.0;
    double pulsePhase = 0.0;

    QString targetDriveName;
    QString currentFilePath;
    size_t scannedCount = 0;
    bool isFinishing = false;
};