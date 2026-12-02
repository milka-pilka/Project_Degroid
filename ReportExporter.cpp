#include "ReportExporter.h"

#include <QFile>
#include <QTextStream>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>

namespace {

QString escapeHtml(const QString& input) {
    return input.toHtmlEscaped();
}

} // namespace

bool ReportExporter::exportToHtml(const ScanReport& report, const QString& outputPath) {
    QFile file(outputPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }

    QString verdictColor = "#2E7D32";
    if (report.verdict == VerdictType::Quarantine) verdictColor = "#ED6C02";
    else if (report.verdict == VerdictType::DeepForensics) verdictColor = "#D32F2F";

    QTextStream out(&file);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    out.setEncoding(QStringConverter::Utf8);
#else
    out.setCodec("UTF-8");
#endif

    out << "<!DOCTYPE html>\n<html lang=\"ru\">\n<head>\n<meta charset=\"UTF-8\">\n"
        << "<title>Отчёт экспресс-анализа съёмного носителя</title>\n"
        << "<style>\n"
        << "body { font-family: 'Segoe UI', Arial, sans-serif; background: #F7F8FA; color: #1F2328; margin: 32px; }\n"
        << ".container { max-width: 1080px; margin: 0 auto; background: #FFFFFF; border: 1px solid #D0D7DE; border-radius: 6px; padding: 28px; }\n"
        << "h1 { font-size: 20px; margin: 0 0 6px 0; }\n"
        << ".meta { color: #656D76; font-size: 13px; margin-bottom: 20px; }\n"
        << ".verdict { border-left: 5px solid " << verdictColor << "; background: #FAFBFD; border-top: 1px solid #E5E7EB; border-right: 1px solid #E5E7EB; border-bottom: 1px solid #E5E7EB; padding: 14px 18px; margin-bottom: 22px; }\n"
        << ".verdict-title { color: " << verdictColor << "; font-weight: 700; font-size: 15px; margin-bottom: 4px; }\n"
        << ".stats { display: flex; gap: 24px; margin-bottom: 22px; font-size: 13px; }\n"
        << ".stat-box { background: #F3F4F6; padding: 10px 14px; border-radius: 4px; }\n"
        << "table { width: 100%; border-collapse: collapse; font-size: 13px; }\n"
        << "th { text-align: left; background: #F3F4F6; padding: 10px; border-bottom: 1px solid #D0D7DE; }\n"
        << "td { padding: 10px; border-bottom: 1px solid #EAECEF; vertical-align: top; word-break: break-word; }\n"
        << ".risk-high { color: #D32F2F; font-weight: 700; }\n"
        << ".risk-med { color: #ED6C02; font-weight: 600; }\n"
        << ".risk-low { color: #57606A; }\n"
        << ".hash { font-family: Consolas, monospace; font-size: 11px; color: #57606A; }\n"
        << "</style>\n</head>\n<body>\n<div class=\"container\">\n";

    out << "<h1>Протокол экспресс-сканирования съёмного носителя</h1>\n";
    out << "<div class=\"meta\">Носитель: <b>" << escapeHtml(QString::fromStdWString(report.driveLabel))
        << "</b> (" << escapeHtml(QString::fromStdWString(report.drivePath))
        << ") | Дата проверки: " << escapeHtml(QString::fromStdString(report.scanTimestamp)) << "</div>\n";

    out << "<div class=\"verdict\">\n"
        << "<div class=\"verdict-title\">" << escapeHtml(QString::fromStdString(ScannerUtils::verdictTitleRu(report.verdict))) << "</div>\n"
        << "<div>" << escapeHtml(QString::fromStdString(ScannerUtils::verdictRecommendationRu(report.verdict))) << "</div>\n"
        << "</div>\n";

    out << "<div class=\"stats\">\n"
        << "<div class=\"stat-box\">Проверено файлов: <b>" << report.totalFilesScanned << "</b></div>\n"
        << "<div class=\"stat-box\">Проверено папок: <b>" << report.totalDirsScanned << "</b></div>\n"
        << "<div class=\"stat-box\">Выявлено артефактов: <b>" << report.findings.size() << "</b></div>\n"
        << "<div class=\"stat-box\">Интегральный балл риска: <b>" << report.totalRiskScore << "</b></div>\n"
        << "<div class=\"stat-box\">Время анализа: <b>" << QString::number(report.durationSeconds, 'f', 2) << " сек</b></div>\n"
        << "</div>\n";

    if (report.findings.empty()) {
        out << "<p>Подозрительных артефактов, скрытых исполняемых файлов, макросов и признаков автозапуска не обнаружено.</p>\n";
    } else {
        out << "<table>\n<thead><tr>"
            << "<th style=\"width:110px;\">Уровень риска</th>"
            << "<th style=\"width:160px;\">Категория</th>"
            << "<th style=\"width:240px;\">Путь к объекту</th>"
            << "<th>Описание и SHA-256</th>"
            << "</tr></thead>\n<tbody>\n";

        for (const auto& f : report.findings) {
            QString riskClass = (f.risk == RiskLevel::High) ? "risk-high" :
                                    (f.risk == RiskLevel::Medium) ? "risk-med" : "risk-low";

            out << "<tr>\n"
                << "<td class=\"" << riskClass << "\">"
                << escapeHtml(QString::fromStdString(ScannerUtils::riskLevelToRu(f.risk)))
                << " (+" << f.score << ")</td>\n"
                << "<td>" << escapeHtml(QString::fromStdString(f.category)) << "</td>\n"
                << "<td>" << escapeHtml(QString::fromStdWString(f.filePath)) << "</td>\n"
                << "<td>" << escapeHtml(QString::fromStdString(f.description));

            if (!f.sha256.empty()) {
                out << "<br><span class=\"hash\">Размер: "
                    << escapeHtml(QString::fromStdString(ScannerUtils::formatBytes(f.fileSize)))
                    << " | SHA-256: " << escapeHtml(QString::fromStdString(f.sha256)) << "</span>";
            }
            out << "</td>\n</tr>\n";
        }
        out << "</tbody>\n</table>\n";
    }

    out << "</div>\n</body>\n</html>\n";
    return true;
}

bool ReportExporter::exportToJson(const ScanReport& report, const QString& outputPath) {
    QJsonObject root;
    root["drive_path"] = QString::fromStdWString(report.drivePath);
    root["drive_label"] = QString::fromStdWString(report.driveLabel);
    root["timestamp"] = QString::fromStdString(report.scanTimestamp);
    root["duration_seconds"] = report.durationSeconds;
    root["total_files_scanned"] = static_cast<qint64>(report.totalFilesScanned);
    root["total_dirs_scanned"] = static_cast<qint64>(report.totalDirsScanned);
    root["total_risk_score"] = report.totalRiskScore;
    root["verdict"] = QString::fromStdString(ScannerUtils::verdictTitleRu(report.verdict));
    root["recommendation"] = QString::fromStdString(ScannerUtils::verdictRecommendationRu(report.verdict));

    QJsonArray findingsArray;
    for (const auto& f : report.findings) {
        QJsonObject item;
        item["risk"] = QString::fromStdString(ScannerUtils::riskLevelToEn(f.risk));
        item["score"] = f.score;
        item["category"] = QString::fromStdString(f.category);
        item["file_path"] = QString::fromStdWString(f.filePath);
        item["description"] = QString::fromStdString(f.description);
        item["file_size"] = static_cast<qint64>(f.fileSize);
        item["sha256"] = QString::fromStdString(f.sha256);
        item["is_hidden"] = f.isHidden;
        findingsArray.append(item);
    }
    root["findings"] = findingsArray;

    QFile file(outputPath);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
        return false;
    }
    file.write(QJsonDocument(root).toJson(QJsonDocument::Indented));
    return true;
}