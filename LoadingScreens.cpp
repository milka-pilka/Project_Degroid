#include "LoadingScreens.h"

#include <QPainter>
#include <QPainterPath>
#include <QConicalGradient>
#include <QLinearGradient>
#include <QGuiApplication>
#include <QScreen>
#include <QPropertyAnimation>
#include <QGraphicsOpacityEffect>
#include <QPixmap>
#include <QPaintEvent>
#include <cmath>
#include <algorithm>

namespace {
constexpr double kPi = 3.14159265358979323846;

QPixmap* g_overlayBackdrop = nullptr;

QRectF centeredCardRect(int w, int h) {
    QRectF card(0, 0, 520, 330);
    card.moveCenter(QPointF(w / 2.0, h / 2.0));
    return card;
}
} // namespace

// =============================================================================
// 1. StartupSplashScreen (ЭКРАН ЗАГРУЗКИ И ЗАПУСКА)
// =============================================================================

StartupSplashScreen::StartupSplashScreen(QWidget* parent)
    : QWidget(parent, Qt::SplashScreen | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint) {
    setAttribute(Qt::WA_TranslucentBackground);
    setFixedSize(600, 350);

    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        QRect screenGeom = screen->availableGeometry();
        move(screenGeom.center() - rect().center());
    }

    bootSteps = {
        "Инициализация подсистемы Win32 Storage & DeviceIoControl...",
        "Активация защиты от записи (Hardware Read-Only Guard)...",
        "Загрузка сигнатур PE/MZ заголовков и анализатора иконок...",
        "Подключение эвристик VBA-макросов и скрипт-детектора...",
        "Инициализация COM-интерфейса IShellLinkW для проверки ярлыков...",
        "Комплекс готов к работе. Запуск главного меню..."
    };

    connect(&animTimer, &QTimer::timeout, this, &StartupSplashScreen::onAnimTick);
    connect(&stepTimer, &QTimer::timeout, this, &StartupSplashScreen::onStepTick);
}

void StartupSplashScreen::startSequence(std::function<void()> onCompleted) {
    completionCallback = std::move(onCompleted);
    currentStepIndex = 0;
    currentProgress = 0;
    targetProgress = 18;

    show();
    animTimer.start(25);
    stepTimer.start(300);
}

void StartupSplashScreen::onAnimTick() {
    radarAngle = std::fmod(radarAngle + 5.5, 360.0);
    pulsePhase += 0.11;

    if (currentProgress < targetProgress) {
        currentProgress = std::min(targetProgress, currentProgress + 3);
    }
    update();
}

void StartupSplashScreen::onStepTick() {
    ++currentStepIndex;
    if (currentStepIndex < bootSteps.size()) {
        targetProgress = static_cast<int>(((currentStepIndex + 1) * 100.0) / bootSteps.size());
    } else {
        stepTimer.stop();
        currentProgress = 100;
        update();

        QTimer::singleShot(220, this, [this]() {
            auto* effect = new QGraphicsOpacityEffect(this);
            setGraphicsEffect(effect);

            auto* fade = new QPropertyAnimation(effect, "opacity", this);
            fade->setDuration(240);
            fade->setStartValue(1.0);
            fade->setEndValue(0.0);
            connect(fade, &QPropertyAnimation::finished, this, [this]() {
                animTimer.stop();
                hide();
                if (completionCallback) {
                    completionCallback();
                }
                deleteLater();
            });
            fade->start(QAbstractAnimation::DeleteWhenStopped);
        });
    }
}

void StartupSplashScreen::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    QRectF cardRect(8, 8, width() - 16, height() - 16);
    QPainterPath cardPath;
    cardPath.addRoundedRect(cardRect, 10, 10);

    QLinearGradient bgGrad(cardRect.topLeft(), cardRect.bottomRight());
    bgGrad.setColorAt(0.0, QColor("#002266"));
    bgGrad.setColorAt(0.55, QColor("#0039A6"));
    bgGrad.setColorAt(1.0, QColor("#09193A"));
    p.fillPath(cardPath, bgGrad);

    p.save();
    p.setClipPath(cardPath);

    p.setPen(QPen(QColor(255, 255, 255, 14), 1));
    for (int x = 20; x < width(); x += 28) {
        p.drawLine(x, 0, x, height());
    }
    for (int y = 20; y < height(); y += 28) {
        p.drawLine(0, y, width(), y);
    }

    double stripeY = cardRect.top();
    p.fillRect(QRectF(cardRect.left(), stripeY, cardRect.width(), 5), QColor("#FFFFFF"));
    p.fillRect(QRectF(cardRect.left(), stripeY + 5, cardRect.width(), 5), QColor("#0039A6"));
    p.fillRect(QRectF(cardRect.left(), stripeY + 10, cardRect.width(), 5), QColor("#D52B1E"));
    p.restore();

    p.setPen(QPen(QColor(255, 255, 255, 65), 1.2));
    p.drawPath(cardPath);

    QPointF radarCenter(118, 170);
    double maxR = 64.0;

    for (int i = 1; i <= 3; ++i) {
        double r = (maxR / 3.0) * i;
        p.setPen(QPen(QColor(255, 255, 255, 50), 1));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(radarCenter, r, r);
    }

    p.setPen(QPen(QColor(255, 255, 255, 30), 1));
    p.drawLine(QPointF(radarCenter.x() - maxR, radarCenter.y()), QPointF(radarCenter.x() + maxR, radarCenter.y()));
    p.drawLine(QPointF(radarCenter.x(), radarCenter.y() - maxR), QPointF(radarCenter.x(), radarCenter.y() + maxR));

    QConicalGradient sweep(radarCenter, -radarAngle);
    sweep.setColorAt(0.0, QColor(213, 43, 30, 200));
    sweep.setColorAt(0.18, QColor(96, 165, 250, 95));
    sweep.setColorAt(0.35, QColor(255, 255, 255, 0));
    sweep.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(sweep);
    p.drawEllipse(radarCenter, maxR, maxR);

    double pulseR = 11.0 + 2.5 * std::sin(pulsePhase);
    p.setBrush(QColor("#FFFFFF"));
    p.setPen(QPen(QColor("#D52B1E"), 2.5));
    p.drawEllipse(radarCenter, pulseR, pulseR);

    QRectF textArea(210, 58, cardRect.right() - 230, 195);

    QRectF badgeRect(textArea.left(), textArea.top(), 185, 22);
    p.setBrush(QColor("#D52B1E"));
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(badgeRect, 3, 3);
    p.setPen(QColor("#FFFFFF"));
    p.setFont(QFont("Segoe UI", 8, QFont::Bold));
    p.drawText(badgeRect, Qt::AlignCenter, "ЗАГРУЗКА МОДУЛЕЙ ЗАЩИТЫ");

    p.setPen(QColor("#FFFFFF"));
    p.setFont(QFont("Segoe UI", 16, QFont::Bold));
    p.drawText(QRectF(textArea.left(), textArea.top() + 32, textArea.width(), 56),
               Qt::TextWordWrap, "ЭКСПРЕСС-СКАНЕР\nСЪЁМНЫХ НОСИТЕЛЕЙ");

    p.setPen(QColor("#BFDBFE"));
    p.setFont(QFont("Segoe UI", 9));
    p.drawText(QRectF(textArea.left(), textArea.top() + 94, textArea.width(), 40),
               Qt::TextWordWrap, "Анализ USB-накопителей, карт памяти и внешних дисков без изменения данных");

    int safeIdx = std::min(currentStepIndex, static_cast<int>(bootSteps.size()) - 1);
    p.setPen(QColor("#E2E8F0"));
    p.setFont(QFont("Consolas", 8));
    p.drawText(QRectF(textArea.left(), textArea.top() + 144, textArea.width(), 38),
               Qt::TextWordWrap, "> " + bootSteps[safeIdx]);

    QRectF barBg(28, cardRect.bottom() - 42, cardRect.width() - 40, 8);
    p.setBrush(QColor(255, 255, 255, 35));
    p.setPen(Qt::NoPen);
    p.drawRoundedRect(barBg, 4, 4);

    double fillWidth = barBg.width() * (currentProgress / 100.0);
    if (fillWidth > 0) {
        QRectF barFill(barBg.left(), barBg.top(), fillWidth, barBg.height());
        QLinearGradient barGrad(barFill.topLeft(), barFill.topRight());
        barGrad.setColorAt(0.0, QColor("#FFFFFF"));
        barGrad.setColorAt(0.55, QColor("#60A5FA"));
        barGrad.setColorAt(1.0, QColor("#D52B1E"));
        p.setBrush(barGrad);
        p.drawRoundedRect(barFill, 4, 4);
    }

    p.setPen(QColor("#93C5FD"));
    p.setFont(QFont("Segoe UI", 8));
    p.drawText(QRectF(28, cardRect.bottom() - 28, 280, 18), Qt::AlignLeft, "Инициализация ядра анализа...");

    p.setPen(QColor("#FFFFFF"));
    p.setFont(QFont("Segoe UI", 8, QFont::Bold));
    p.drawText(QRectF(cardRect.right() - 120, cardRect.bottom() - 28, 100, 18),
               Qt::AlignRight, QString("%1%").arg(currentProgress));
}

// =============================================================================
// 2. AnimatedHeaderWidget (ЗАЦИКЛЕННАЯ АНИМАЦИЯ В ГЛАВНОМ МЕНЮ)
// =============================================================================

AnimatedHeaderWidget::AnimatedHeaderWidget(QWidget* parent) : QFrame(parent) {
    connect(&animTimer, &QTimer::timeout, this, &AnimatedHeaderWidget::onAnimTick);
    animTimer.start(40);
}

void AnimatedHeaderWidget::onAnimTick() {
    if (!isVisible() || (window() && window()->isMinimized())) {
        return;
    }
    wavePhase += 0.065;
    if (wavePhase > 2.0 * kPi * 100.0) {
        wavePhase = std::fmod(wavePhase, 2.0 * kPi);
    }
    scannerAngle = std::fmod(scannerAngle + 3.6, 360.0);
    pulsePhase += 0.10;
    update();
}

void AnimatedHeaderWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);

    QLinearGradient bg(0, 0, width(), height());
    bg.setColorAt(0.0, QColor("#002266"));
    bg.setColorAt(0.5, QColor("#0039A6"));
    bg.setColorAt(1.0, QColor("#0B2354"));
    p.fillRect(rect(), bg);

    p.setPen(QPen(QColor(255, 255, 255, 12), 1));
    for (int x = 0; x < width(); x += 36) {
        p.drawLine(x, 0, x, height());
    }
    for (int y = 0; y < height(); y += 18) {
        p.drawLine(0, y, width(), y);
    }

    auto drawWave = [&](double amplitude, double freq, double speedMult, double yOffset, const QColor& color, double lineWidth) {
        QPainterPath path;
        for (int x = 0; x <= width(); x += 14) {
            double y = height() * yOffset +
                       amplitude * std::sin(x * freq + wavePhase * speedMult) +
                       (amplitude * 0.45) * std::cos(x * freq * 0.5 - wavePhase * speedMult * 0.7);
            if (x == 0) path.moveTo(x, y);
            else path.lineTo(x, y);
        }
        p.setPen(QPen(color, lineWidth));
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    };

    drawWave(9.0, 0.008, 1.0, 0.35, QColor(255, 255, 255, 38), 1.8);
    drawWave(11.0, 0.006, -0.8, 0.55, QColor(96, 165, 250, 50), 2.0);
    drawWave(8.0, 0.010, 1.3, 0.75, QColor(213, 43, 30, 75), 2.2);

    QPointF emblemCenter(44, height() / 2.0);
    double rOuter = 22.0;

    p.setPen(QPen(QColor(255, 255, 255, 60), 1.2));
    p.setBrush(QColor(0, 24, 72, 140));
    p.drawEllipse(emblemCenter, rOuter, rOuter);

    p.setPen(QPen(QColor(255, 255, 255, 40), 1.0));
    p.drawEllipse(emblemCenter, rOuter * 0.6, rOuter * 0.6);

    QConicalGradient sweep(emblemCenter, -scannerAngle);
    sweep.setColorAt(0.0, QColor(213, 43, 30, 210));
    sweep.setColorAt(0.22, QColor(255, 255, 255, 90));
    sweep.setColorAt(0.4, QColor(255, 255, 255, 0));
    sweep.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(sweep);
    p.drawEllipse(emblemCenter, rOuter - 1, rOuter - 1);

    double coreR = 4.5 + 1.3 * std::sin(pulsePhase);
    p.setBrush(QColor("#FFFFFF"));
    p.setPen(QPen(QColor("#D52B1E"), 1.5));
    p.drawEllipse(emblemCenter, coreR, coreR);
}

// =============================================================================
// 3. ScanLoadingOverlay (ЭКРАН ВО ВРЕМЯ СКАНИРОВАНИЯ НОСИТЕЛЯ)
// =============================================================================

ScanLoadingOverlay::ScanLoadingOverlay(QWidget* parent) : QWidget(parent) {
    hide();
    connect(&animTimer, &QTimer::timeout, this, &ScanLoadingOverlay::onAnimTick);
}

void ScanLoadingOverlay::startAnimation(const QString& driveName) {
    targetDriveName = driveName;
    currentFilePath = "Инициализация обхода файловой системы...";
    scannedCount = 0;
    isFinishing = false;
    radarAngle = 0.0;
    pulsePhase = 0.0;

    delete g_overlayBackdrop;
    g_overlayBackdrop = nullptr;
    if (parentWidget()) {
        setGeometry(parentWidget()->rect());
        QPixmap snap = parentWidget()->grab();
        if (!snap.isNull()) {
            QPainter pSnap(&snap);
            pSnap.fillRect(snap.rect(), QColor(15, 23, 42, 175));
            pSnap.end();
            g_overlayBackdrop = new QPixmap(std::move(snap));
        }
    }

    setAttribute(Qt::WA_OpaquePaintEvent, g_overlayBackdrop != nullptr);
    setGraphicsEffect(nullptr);
    raise();
    show();

    elapsedTimer.start();
    animTimer.start(33);
}

void ScanLoadingOverlay::updateProgress(size_t filesScanned, const QString& currentPath) {
    scannedCount = filesScanned;
    currentFilePath = currentPath;
    QRect dirtyCard = centeredCardRect(width(), height()).toAlignedRect().adjusted(-4, -4, 4, 4);
    update(dirtyCard);
}

void ScanLoadingOverlay::finishAnimation(std::function<void()> onHidden) {
    isFinishing = true;
    currentFilePath = "Формирование итогового вердикта и расчёт индекса риска...";
    QRect dirtyCard = centeredCardRect(width(), height()).toAlignedRect().adjusted(-4, -4, 4, 4);
    update(dirtyCard);

    qint64 elapsed = elapsedTimer.elapsed();
    int holdMs = (elapsed < 450) ? static_cast<int>(450 - elapsed) : 80;

    QTimer::singleShot(holdMs, this, [this, onHidden]() {
        animTimer.stop();
        hide();
        delete g_overlayBackdrop;
        g_overlayBackdrop = nullptr;
        if (onHidden) {
            onHidden();
        }
    });
}

void ScanLoadingOverlay::onAnimTick() {
    radarAngle = std::fmod(radarAngle + 8.5, 360.0);
    pulsePhase += 0.16;
    QRect dirtyCard = centeredCardRect(width(), height()).toAlignedRect().adjusted(-4, -4, 4, 4);
    update(dirtyCard);
}

void ScanLoadingOverlay::paintEvent(QPaintEvent* event) {
    QPainter p(this);
    QRect dirty = event ? event->rect() : rect();

    if (g_overlayBackdrop && !g_overlayBackdrop->isNull() && g_overlayBackdrop->size() == size()) {
        p.drawPixmap(dirty, *g_overlayBackdrop, dirty);
    } else {
        p.fillRect(dirty, QColor(15, 23, 42, 175));
    }

    QRectF card = centeredCardRect(width(), height());
    if (!dirty.intersects(card.toAlignedRect().adjusted(-6, -6, 6, 6))) {
        return;
    }

    p.setRenderHint(QPainter::Antialiasing, true);

    QPainterPath cardPath;
    cardPath.addRoundedRect(card, 10, 10);
    p.fillPath(cardPath, QColor("#FFFFFF"));

    p.save();
    p.setClipPath(cardPath);
    p.fillRect(QRectF(card.left(), card.top(), card.width(), 44), QColor("#0039A6"));
    p.fillRect(QRectF(card.left(), card.top() + 44, card.width(), 3), QColor("#FFFFFF"));
    p.fillRect(QRectF(card.left(), card.top() + 47, card.width(), 4), QColor("#D52B1E"));
    p.restore();

    p.setPen(QPen(QColor("#CBD5E1"), 1.2));
    p.drawPath(cardPath);

    p.setPen(QColor("#FFFFFF"));
    p.setFont(QFont("Segoe UI", 11, QFont::Bold));
    p.drawText(QRectF(card.left() + 18, card.top(), card.width() - 36, 44),
               Qt::AlignVCenter | Qt::AlignLeft,
               isFinishing ? "АНАЛИЗ ЗАВЕРШЁН — ПОДГОТОВКА ОТЧЁТА" : "ВЫПОЛНЯЕТСЯ ЭКСПРЕСС-СКАНИРОВАНИЕ");

    QPointF center(card.center().x(), card.top() + 135);
    double rMax = 56.0;

    for (int i = 1; i <= 3; ++i) {
        double r = (rMax / 3.0) * i;
        p.setPen(QPen(QColor(0, 57, 166, 45), 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(center, r, r);
    }

    p.setPen(QPen(QColor(0, 57, 166, 30), 1));
    p.drawLine(QPointF(center.x() - rMax, center.y()), QPointF(center.x() + rMax, center.y()));
    p.drawLine(QPointF(center.x(), center.y() - rMax), QPointF(center.x(), center.y() + rMax));

    QConicalGradient sweep(center, -radarAngle);
    sweep.setColorAt(0.0, QColor(0, 57, 166, 175));
    sweep.setColorAt(0.16, QColor(213, 43, 30, 95));
    sweep.setColorAt(0.32, QColor(0, 57, 166, 0));
    sweep.setColorAt(1.0, QColor(0, 57, 166, 0));
    p.setPen(Qt::NoPen);
    p.setBrush(sweep);
    p.drawEllipse(center, rMax, rMax);

    double blipAlpha = 140 + 110 * std::sin(pulsePhase * 1.5);
    p.setBrush(QColor(213, 43, 30, static_cast<int>(blipAlpha)));
    p.drawEllipse(QPointF(center.x() + 26, center.y() - 18), 3.5, 3.5);
    p.setBrush(QColor(0, 57, 166, static_cast<int>(blipAlpha)));
    p.drawEllipse(QPointF(center.x() - 31, center.y() + 21), 3.5, 3.5);

    double coreR = 10.0 + 2.0 * std::sin(pulsePhase);
    p.setBrush(QColor("#0039A6"));
    p.setPen(QPen(QColor("#FFFFFF"), 2));
    p.drawEllipse(center, coreR, coreR);

    p.setPen(QColor("#0F172A"));
    p.setFont(QFont("Segoe UI", 10, QFont::Bold));
    p.drawText(QRectF(card.left() + 20, card.top() + 202, card.width() - 40, 22),
               Qt::AlignCenter, "Носитель: " + targetDriveName);

    double sec = elapsedTimer.isValid() ? (elapsedTimer.elapsed() / 1000.0) : 0.0;
    QString statsLine = QString("Проверено файлов: %1   |   Время: %2 сек")
                            .arg(scannedCount)
                            .arg(sec, 0, 'f', 1);
    p.setPen(QColor("#0039A6"));
    p.setFont(QFont("Segoe UI", 10, QFont::Bold));
    p.drawText(QRectF(card.left() + 20, card.top() + 226, card.width() - 40, 22),
               Qt::AlignCenter, statsLine);

    QRectF pathBox(card.left() + 22, card.top() + 256, card.width() - 44, 30);
    p.setBrush(QColor("#F1F5F9"));
    p.setPen(QPen(QColor("#CBD5E1"), 1));
    p.drawRoundedRect(pathBox, 4, 4);

    QFontMetrics fm(QFont("Consolas", 8));
    QString elidedPath = fm.elidedText(currentFilePath, Qt::ElideMiddle, static_cast<int>(pathBox.width() - 16));
    p.setPen(QColor("#475569"));
    p.setFont(QFont("Consolas", 8));
    p.drawText(pathBox, Qt::AlignCenter, elidedPath);

    p.setPen(QColor("#64748B"));
    p.setFont(QFont("Segoe UI", 8));
    p.drawText(QRectF(card.left() + 20, card.bottom() - 28, card.width() - 40, 18),
               Qt::AlignCenter, "Содержимое носителя не изменяется • Проверка PE, LNK, VBA и атрибутов");
}