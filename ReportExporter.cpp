#include "ReportExporter.h"

#include <QFile>
#include <QTextStream>
#include <QByteArray>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <vector>
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace {

QString escapeHtml(const QString& input) {
    return input.toHtmlEscaped();
}

QString escapeXml(const QString& input) {
    QString out;
    out.reserve(input.size() + 16);
    for (QChar ch : input) {
        ushort u = ch.unicode();
        if (u < 0x20 && u != 0x09 && u != 0x0A && u != 0x0D) {
            continue;
        }
        switch (u) {
        case '&':  out += "&amp;"; break;
        case '<':  out += "&lt;"; break;
        case '>':  out += "&gt;"; break;
        case '"':  out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default:   out += ch; break;
        }
    }
    return out;
}

// Расчёт высоты строки в пунктах с учётом переноса длинного текста
int computeWrappedRowHeight(const QString& text, int charsPerLine, int minHeight = 32, int lineHeight = 20) {
    if (text.isEmpty() || charsPerLine <= 0) return minHeight;
    int lines = 1;
    int currentLineLen = 0;
    for (QChar ch : text) {
        if (ch == '\n') {
            ++lines;
            currentLineLen = 0;
        } else {
            ++currentLineLen;
            if (currentLineLen >= charsPerLine) {
                ++lines;
                currentLineLen = 0;
            }
        }
    }
    return std::max(minHeight, lines * lineHeight + 14);
}

class SimpleZipBuilder {
public:
    void addFile(const QString& fileNameUtf8, const QByteArray& data) {
        Entry entry;
        entry.name = fileNameUtf8.toUtf8();
        entry.data = data;
        entry.crc32 = computeCrc32(data);
        entry.localHeaderOffset = static_cast<uint32_t>(buffer.size());

        appendLe32(buffer, 0x04034b50);
        appendLe16(buffer, 20);
        appendLe16(buffer, 0x0800);
        appendLe16(buffer, 0);
        appendLe16(buffer, 0x0000);
        appendLe16(buffer, 0x0021);
        appendLe32(buffer, entry.crc32);
        appendLe32(buffer, static_cast<uint32_t>(entry.data.size()));
        appendLe32(buffer, static_cast<uint32_t>(entry.data.size()));
        appendLe16(buffer, static_cast<uint16_t>(entry.name.size()));
        appendLe16(buffer, 0);
        buffer.append(entry.name);
        buffer.append(entry.data);

        entries.push_back(std::move(entry));
    }

    QByteArray finalize() {
        uint32_t centralDirOffset = static_cast<uint32_t>(buffer.size());

        for (const auto& entry : entries) {
            appendLe32(buffer, 0x02014b50);
            appendLe16(buffer, 20);
            appendLe16(buffer, 20);
            appendLe16(buffer, 0x0800);
            appendLe16(buffer, 0);
            appendLe16(buffer, 0x0000);
            appendLe16(buffer, 0x0021);
            appendLe32(buffer, entry.crc32);
            appendLe32(buffer, static_cast<uint32_t>(entry.data.size()));
            appendLe32(buffer, static_cast<uint32_t>(entry.data.size()));
            appendLe16(buffer, static_cast<uint16_t>(entry.name.size()));
            appendLe16(buffer, 0);
            appendLe16(buffer, 0);
            appendLe16(buffer, 0);
            appendLe16(buffer, 0);
            appendLe32(buffer, 0);
            appendLe32(buffer, entry.localHeaderOffset);
            buffer.append(entry.name);
        }

        uint32_t centralDirSize = static_cast<uint32_t>(buffer.size()) - centralDirOffset;

        appendLe32(buffer, 0x06054b50);
        appendLe16(buffer, 0);
        appendLe16(buffer, 0);
        appendLe16(buffer, static_cast<uint16_t>(entries.size()));
        appendLe16(buffer, static_cast<uint16_t>(entries.size()));
        appendLe32(buffer, centralDirSize);
        appendLe32(buffer, centralDirOffset);
        appendLe16(buffer, 0);

        return buffer;
    }

private:
    struct Entry {
        QByteArray name;
        QByteArray data;
        uint32_t crc32 = 0;
        uint32_t localHeaderOffset = 0;
    };

    QByteArray buffer;
    std::vector<Entry> entries;

    static void appendLe16(QByteArray& arr, uint16_t val) {
        arr.append(static_cast<char>(val & 0xFF));
        arr.append(static_cast<char>((val >> 8) & 0xFF));
    }

    static void appendLe32(QByteArray& arr, uint32_t val) {
        arr.append(static_cast<char>(val & 0xFF));
        arr.append(static_cast<char>((val >> 8) & 0xFF));
        arr.append(static_cast<char>((val >> 16) & 0xFF));
        arr.append(static_cast<char>((val >> 24) & 0xFF));
    }

    static uint32_t computeCrc32(const QByteArray& data) {
        uint32_t crc = 0xFFFFFFFFu;
        for (unsigned char byte : data) {
            crc ^= byte;
            for (int bit = 0; bit < 8; ++bit) {
                crc = (crc & 1u) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
            }
        }
        return ~crc;
    }
};

QString xmlStringCell(const QString& cellRef, int styleIdx, const QString& text) {
    return QString("<c r=\"%1\" s=\"%2\" t=\"inlineStr\"><is><t>%3</t></is></c>")
    .arg(cellRef)
        .arg(styleIdx)
        .arg(escapeXml(text));
}

QString xmlEmptyStyledCell(const QString& cellRef, int styleIdx) {
    return QString("<c r=\"%1\" s=\"%2\"/>").arg(cellRef).arg(styleIdx);
}

QString xmlNumberCell(const QString& cellRef, int styleIdx, double value) {
    return QString("<c r=\"%1\" s=\"%2\"><v>%3</v></c>")
    .arg(cellRef)
        .arg(styleIdx)
        .arg(QString::number(value, 'g', 12));
}

} // namespace

bool ReportExporter::exportToExcel(const ScanReport& report, const QString& outputPath) {
    const QString contentTypes =
        R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>)"
        R"(<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">)"
        R"(<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>)"
        R"(<Default Extension="xml" ContentType="application/xml"/>)"
        R"(<Override PartName="/xl/workbook.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.sheet.main+xml"/>)"
        R"(<Override PartName="/xl/worksheets/sheet1.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/>)"
        R"(<Override PartName="/xl/worksheets/sheet2.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.worksheet+xml"/>)"
        R"(<Override PartName="/xl/styles.xml" ContentType="application/vnd.openxmlformats-officedocument.spreadsheetml.styles+xml"/>)"
        R"(</Types>)";

    const QString rootRels =
        R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>)"
        R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">)"
        R"(<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/officeDocument" Target="xl/workbook.xml"/>)"
        R"(</Relationships>)";

    const QString workbookRels =
        R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>)"
        R"(<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">)"
        R"(<Relationship Id="rId1" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet1.xml"/>)"
        R"(<Relationship Id="rId2" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/worksheet" Target="worksheets/sheet2.xml"/>)"
        R"(<Relationship Id="rId3" Type="http://schemas.openxmlformats.org/officeDocument/2006/relationships/styles" Target="styles.xml"/>)"
        R"(</Relationships>)";

    const QString workbookXml =
        R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>)"
        R"(<workbook xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main" xmlns:r="http://schemas.openxmlformats.org/officeDocument/2006/relationships">)"
        R"(<sheets>)"
        R"(<sheet name="Сводка проверки" sheetId="1" r:id="rId1"/>)"
        R"(<sheet name="Обнаруженные артефакты" sheetId="2" r:id="rId2"/>)"
        R"(</sheets>)"
        R"(</workbook>)";

    // Индексы стилей cellXfs:
    // 0: обычный текст с отступом (белый фон)
    // 1: синяя шапка таблицы (белый жирный шрифт, по центру)
    // 2: название параметра (полужирный, светло-серый фон, с отступом)
    // 3: критический риск (красный жирный на светло-красном фоне, с отступом)
    // 4: средний риск / предупреждение (янтарный жирный на светло-жёлтом фоне, с отступом)
    // 5: низкий риск / инфо (синий жирный на голубом фоне, с отступом)
    // 6: безопасно (зелёный жирный на светло-зелёном фоне, с отступом)
    // 7: число / размер по центру (белый фон)
    // 8: главный заголовок протокола (14pt белый жирный на синем)
    // 9: подзаголовок протокола с красной полосой триколора (10pt тёмно-синий курсив)
    // 10: обычный текст с отступом (зебра — мягкий светло-серый фон)
    // 11: число / размер по центру (зебра)
    // 12: пустой разделитель без рамок
    const QString stylesXml =
        R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>)"
        R"(<styleSheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">)"
        R"(<fonts count="8">)"
        R"(<font><sz val="11"/><name val="Segoe UI"/><color rgb="FF0F172A"/></font>)"
        R"(<font><b/><sz val="11"/><name val="Segoe UI"/><color rgb="FFFFFFFF"/></font>)"
        R"(<font><b/><sz val="11"/><name val="Segoe UI"/><color rgb="FF0F172A"/></font>)"
        R"(<font><b/><sz val="11"/><name val="Segoe UI"/><color rgb="FFB91C1C"/></font>)"
        R"(<font><b/><sz val="11"/><name val="Segoe UI"/><color rgb="FFB45309"/></font>)"
        R"(<font><b/><sz val="11"/><name val="Segoe UI"/><color rgb="FF15803D"/></font>)"
        R"(<font><b/><sz val="14"/><name val="Segoe UI"/><color rgb="FFFFFFFF"/></font>)"
        R"(<font><i/><sz val="10"/><name val="Segoe UI"/><color rgb="FF1E3A8A"/></font>)"
        R"(</fonts>)"
        R"(<fills count="9">)"
        R"(<fill><patternFill patternType="none"/></fill>)"
        R"(<fill><patternFill patternType="gray125"/></fill>)"
        R"(<fill><patternFill patternType="solid"><fgColor rgb="FF0039A6"/><bgColor indexed="64"/></patternFill></fill>)"
        R"(<fill><patternFill patternType="solid"><fgColor rgb="FFF1F5F9"/><bgColor indexed="64"/></patternFill></fill>)"
        R"(<fill><patternFill patternType="solid"><fgColor rgb="FFFEE2E2"/><bgColor indexed="64"/></patternFill></fill>)"
        R"(<fill><patternFill patternType="solid"><fgColor rgb="FFFEF3C7"/><bgColor indexed="64"/></patternFill></fill>)"
        R"(<fill><patternFill patternType="solid"><fgColor rgb="FFDCFCE7"/><bgColor indexed="64"/></patternFill></fill>)"
        R"(<fill><patternFill patternType="solid"><fgColor rgb="FFEFF6FF"/><bgColor indexed="64"/></patternFill></fill>)"
        R"(<fill><patternFill patternType="solid"><fgColor rgb="FFF8FAFC"/><bgColor indexed="64"/></patternFill></fill>)"
        R"(</fills>)"
        R"(<borders count="4">)"
        R"(<border><left/><right/><top/><bottom/><diagonal/></border>)"
        R"(<border>)"
        R"(<left style="thin"><color rgb="FFCBD5E1"/></left>)"
        R"(<right style="thin"><color rgb="FFCBD5E1"/></right>)"
        R"(<top style="thin"><color rgb="FFCBD5E1"/></top>)"
        R"(<bottom style="thin"><color rgb="FFCBD5E1"/></bottom>)"
        R"(<diagonal/>)"
        R"(</border>)"
        R"(<border>)"
        R"(<left style="thin"><color rgb="FF0039A6"/></left>)"
        R"(<right style="thin"><color rgb="FF0039A6"/></right>)"
        R"(<top style="thin"><color rgb="FF0039A6"/></top>)"
        R"(<bottom style="medium"><color rgb="FFD52B1E"/></bottom>)"
        R"(<diagonal/>)"
        R"(</border>)"
        R"(<border>)"
        R"(<left style="thin"><color rgb="FF002875"/></left>)"
        R"(<right style="thin"><color rgb="FF002875"/></right>)"
        R"(<top style="thin"><color rgb="FF002875"/></top>)"
        R"(<bottom style="medium"><color rgb="FF002875"/></bottom>)"
        R"(<diagonal/>)"
        R"(</border>)"
        R"(</borders>)"
        R"(<cellStyleXfs count="1"><xf numFmtId="0" fontId="0" fillId="0" borderId="0"/></cellStyleXfs>)"
        R"(<cellXfs count="13">)"
        R"(<xf numFmtId="0" fontId="0" fillId="0" borderId="1" xfId="0" applyFont="1" applyBorder="1" applyAlignment="1"><alignment horizontal="left" vertical="center" indent="1" wrapText="1"/></xf>)"
        R"(<xf numFmtId="0" fontId="1" fillId="2" borderId="3" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="center" vertical="center" wrapText="1"/></xf>)"
        R"(<xf numFmtId="0" fontId="2" fillId="3" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="left" vertical="center" indent="1" wrapText="1"/></xf>)"
        R"(<xf numFmtId="0" fontId="3" fillId="4" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="left" vertical="center" indent="1" wrapText="1"/></xf>)"
        R"(<xf numFmtId="0" fontId="4" fillId="5" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="left" vertical="center" indent="1" wrapText="1"/></xf>)"
        R"(<xf numFmtId="0" fontId="2" fillId="7" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="left" vertical="center" indent="1" wrapText="1"/></xf>)"
        R"(<xf numFmtId="0" fontId="5" fillId="6" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="left" vertical="center" indent="1" wrapText="1"/></xf>)"
        R"(<xf numFmtId="0" fontId="0" fillId="0" borderId="1" xfId="0" applyFont="1" applyBorder="1" applyAlignment="1"><alignment horizontal="center" vertical="center"/></xf>)"
        R"(<xf numFmtId="0" fontId="6" fillId="2" borderId="3" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="left" vertical="center" indent="1"/></xf>)"
        R"(<xf numFmtId="0" fontId="7" fillId="7" borderId="2" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="left" vertical="center" indent="1"/></xf>)"
        R"(<xf numFmtId="0" fontId="0" fillId="8" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="left" vertical="center" indent="1" wrapText="1"/></xf>)"
        R"(<xf numFmtId="0" fontId="0" fillId="8" borderId="1" xfId="0" applyFont="1" applyFill="1" applyBorder="1" applyAlignment="1"><alignment horizontal="center" vertical="center"/></xf>)"
        R"(<xf numFmtId="0" fontId="0" fillId="0" borderId="0" xfId="0"/>)"
        R"(</cellXfs>)"
        R"(<cellStyles count="1"><cellStyle name="Normal" xfId="0" builtinId="0"/></cellStyles>)"
        R"(</styleSheet>)";

    // Лист 1: Сводка проверки
    int verdictStyle = 6;
    if (report.verdict == VerdictType::Quarantine) verdictStyle = 4;
    else if (report.verdict == VerdictType::DeepForensics) verdictStyle = 3;

    int highCount = 0;
    int medCount = 0;
    int lowCount = 0;
    for (const auto& f : report.findings) {
        if (f.risk == RiskLevel::High) ++highCount;
        else if (f.risk == RiskLevel::Medium) ++medCount;
        else ++lowCount;
    }

    QString sheet1;
    sheet1 += R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>)";
    sheet1 += R"(<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">)";
    sheet1 += R"(<cols><col min="1" max="1" width="38" customWidth="1"/><col min="2" max="2" width="84" customWidth="1"/></cols>)";
    sheet1 += R"(<sheetData>)";

    // Шапка протокола (строки 1–3)
    sheet1 += R"(<row r="1" ht="40" customHeight="1">)";
    sheet1 += xmlStringCell("A1", 8, "ПРОТОКОЛ ЭКСПРЕСС-КОНТРОЛЯ СЪЁМНОГО НОСИТЕЛЯ");
    sheet1 += xmlEmptyStyledCell("B1", 8);
    sheet1 += "</row>";

    sheet1 += R"(<row r="2" ht="26" customHeight="1">)";
    sheet1 += xmlStringCell("A2", 9, "Автоматизированная проверка безопасности в режиме «только для чтения»");
    sheet1 += xmlEmptyStyledCell("B2", 9);
    sheet1 += "</row>";

    sheet1 += R"(<row r="3" ht="12" customHeight="1">)";
    sheet1 += xmlEmptyStyledCell("A3", 12);
    sheet1 += xmlEmptyStyledCell("B3", 12);
    sheet1 += "</row>";

    auto addSummaryRowText = [&](int r, int kStyle, const QString& key, int vStyle, const QString& val, int customHt = 30) {
        int finalHt = std::max(customHt, computeWrappedRowHeight(val, 72, customHt, 21));
        sheet1 += QString("<row r=\"%1\" ht=\"%2\" customHeight=\"1\">").arg(r).arg(finalHt);
        sheet1 += xmlStringCell(QString("A%1").arg(r), kStyle, key);
        sheet1 += xmlStringCell(QString("B%1").arg(r), vStyle, val);
        sheet1 += "</row>";
    };

    auto addSummaryRowNum = [&](int r, int kStyle, const QString& key, int vStyle, double val, int customHt = 30) {
        sheet1 += QString("<row r=\"%1\" ht=\"%2\" customHeight=\"1\">").arg(r).arg(customHt);
        sheet1 += xmlStringCell(QString("A%1").arg(r), kStyle, key);
        sheet1 += xmlNumberCell(QString("B%1").arg(r), vStyle, val);
        sheet1 += "</row>";
    };

    QString verdictText = QString::fromStdString(ScannerUtils::verdictTitleRu(report.verdict));
    QString recText = QString::fromStdString(ScannerUtils::verdictRecommendationRu(report.verdict));

    addSummaryRowText(4, 1, "ПАРАМЕТР ПРОВЕРКИ", 1, "ЗНАЧЕНИЕ", 34);
    addSummaryRowText(5, 2, "Целевой съёмный носитель", 0, QString::fromStdWString(report.driveLabel), 32);
    addSummaryRowText(6, 2, "Точка монтирования (путь)", 10, QString::fromStdWString(report.drivePath), 30);
    addSummaryRowText(7, 2, "Дата и время сканирования", 0, QString::fromStdString(report.scanTimestamp), 30);
    addSummaryRowNum(8, 2, "Длительность анализа (сек)", 10, QString::number(report.durationSeconds, 'f', 2).toDouble(), 30);
    addSummaryRowNum(9, 2, "Проверено файлов", 0, static_cast<double>(report.totalFilesScanned), 30);
    addSummaryRowNum(10, 2, "Проверено директорий", 10, static_cast<double>(report.totalDirsScanned), 30);
    addSummaryRowNum(11, 2, "Всего обнаружено артефактов", 0, static_cast<double>(report.findings.size()), 30);
    addSummaryRowNum(12, 2, "Критических угроз", highCount > 0 ? 3 : 10, highCount, 30);
    addSummaryRowNum(13, 2, "Подозрительных (средний риск)", medCount > 0 ? 4 : 0, medCount, 30);
    addSummaryRowNum(14, 2, "Низкий риск (скрытые атрибуты)", 10, lowCount, 30);
    addSummaryRowNum(15, 2, "Интегральный балл риска", verdictStyle, report.totalRiskScore, 32);
    addSummaryRowText(16, 2, "Итоговый вердикт", verdictStyle, verdictText, 36);
    addSummaryRowText(17, 2, "Рекомендация по действиям", verdictStyle, recText, 54);

    sheet1 += R"(</sheetData>)";
    sheet1 += R"(<mergeCells count="2"><mergeCell ref="A1:B1"/><mergeCell ref="A2:B2"/></mergeCells>)";
    sheet1 += R"(<pageMargins left="0.5" right="0.5" top="0.6" bottom="0.6" header="0.3" footer="0.3"/>)";
    sheet1 += R"(<pageSetup orientation="landscape" paperSize="9" fitToWidth="1" fitToHeight="1"/>)";
    sheet1 += R"(</worksheet>)";

    // Лист 2: Обнаруженные артефакты
    QString sheet2;
    sheet2 += R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?>)";
    sheet2 += R"(<worksheet xmlns="http://schemas.openxmlformats.org/spreadsheetml/2006/main">)";
    sheet2 += R"(<sheetViews><sheetView workbookViewId="0"><pane ySplit="2" topLeftCell="A3" activePane="bottomLeft" state="frozen"/></sheetView></sheetViews>)";
    sheet2 += R"(<cols>)"
              R"(<col min="1" max="1" width="18" customWidth="1"/>)"
              R"(<col min="2" max="2" width="11" customWidth="1"/>)"
              R"(<col min="3" max="3" width="28" customWidth="1"/>)"
              R"(<col min="4" max="4" width="30" customWidth="1"/>)"
              R"(<col min="5" max="5" width="48" customWidth="1"/>)"
              R"(<col min="6" max="6" width="58" customWidth="1"/>)"
              R"(<col min="7" max="7" width="18" customWidth="1"/>)"
              R"(<col min="8" max="8" width="68" customWidth="1"/>)"
              R"(</cols>)";
    sheet2 += R"(<sheetData>)";

    // Заголовок листа 2
    sheet2 += R"(<row r="1" ht="38" customHeight="1">)";
    sheet2 += xmlStringCell("A1", 8, "РЕЕСТР ОБНАРУЖЕННЫХ АРТЕФАКТОВ И ПОДОЗРИТЕЛЬНЫХ ОБЪЕКТОВ");
    sheet2 += xmlEmptyStyledCell("B1", 8);
    sheet2 += xmlEmptyStyledCell("C1", 8);
    sheet2 += xmlEmptyStyledCell("D1", 8);
    sheet2 += xmlEmptyStyledCell("E1", 8);
    sheet2 += xmlEmptyStyledCell("F1", 8);
    sheet2 += xmlEmptyStyledCell("G1", 8);
    sheet2 += xmlEmptyStyledCell("H1", 8);
    sheet2 += "</row>";

    // Шапка таблицы (строка 2)
    sheet2 += R"(<row r="2" ht="34" customHeight="1">)";
    sheet2 += xmlStringCell("A2", 1, "Уровень риска");
    sheet2 += xmlStringCell("B2", 1, "Баллы");
    sheet2 += xmlStringCell("C2", 1, "Категория");
    sheet2 += xmlStringCell("D2", 1, "Имя объекта");
    sheet2 += xmlStringCell("E2", 1, "Полный путь на носителе");
    sheet2 += xmlStringCell("F2", 1, "Причина срабатывания");
    sheet2 += xmlStringCell("G2", 1, "Размер");
    sheet2 += xmlStringCell("H2", 1, "Контрольная сумма файла");
    sheet2 += "</row>";

    int rowNum = 3;
    if (report.findings.empty()) {
        sheet2 += R"(<row r="3" ht="36" customHeight="1">)";
        sheet2 += xmlStringCell("A3", 6, "Чисто");
        sheet2 += xmlNumberCell("B3", 7, 0);
        sheet2 += xmlStringCell("C3", 0, "—");
        sheet2 += xmlStringCell("D3", 0, "—");
        sheet2 += xmlStringCell("E3", 0, QString::fromStdWString(report.drivePath));
        sheet2 += xmlStringCell("F3", 0, "Подозрительных артефактов не обнаружено");
        sheet2 += xmlStringCell("G3", 7, "—");
        sheet2 += xmlStringCell("H3", 0, "—");
        sheet2 += "</row>";
        rowNum = 4;
    } else {
        for (size_t i = 0; i < report.findings.size(); ++i) {
            const auto& f = report.findings[i];
            bool isEven = (i % 2 == 1);
            int textStyle = isEven ? 10 : 0;
            int centerStyle = isEven ? 11 : 7;

            int riskStyle = 5;
            if (f.risk == RiskLevel::High) riskStyle = 3;
            else if (f.risk == RiskLevel::Medium) riskStyle = 4;

            QString qCat = QString::fromStdString(f.category);
            QString qName = QString::fromStdWString(f.fileName);
            QString qPath = QString::fromStdWString(f.filePath);
            QString qDesc = QString::fromStdString(f.description);
            QString sizeStr = f.fileSize > 0
                                  ? QString::fromStdString(ScannerUtils::formatBytes(f.fileSize))
                                  : "Папка / 0 Б";
            QString shaStr = f.sha256.empty() ? "Не применимо" : QString::fromStdString(f.sha256);

            int rowHeight = std::max({
                36,
                computeWrappedRowHeight(qCat, 24, 36, 19),
                computeWrappedRowHeight(qName, 26, 36, 19),
                computeWrappedRowHeight(qPath, 42, 36, 19),
                computeWrappedRowHeight(qDesc, 50, 36, 19)
            });

            sheet2 += QString("<row r=\"%1\" ht=\"%2\" customHeight=\"1\">").arg(rowNum).arg(rowHeight);
            sheet2 += xmlStringCell(QString("A%1").arg(rowNum), riskStyle, QString::fromStdString(ScannerUtils::riskLevelToRu(f.risk)));
            sheet2 += xmlNumberCell(QString("B%1").arg(rowNum), centerStyle, f.score);
            sheet2 += xmlStringCell(QString("C%1").arg(rowNum), textStyle, qCat);
            sheet2 += xmlStringCell(QString("D%1").arg(rowNum), textStyle, qName);
            sheet2 += xmlStringCell(QString("E%1").arg(rowNum), textStyle, qPath);
            sheet2 += xmlStringCell(QString("F%1").arg(rowNum), textStyle, qDesc);
            sheet2 += xmlStringCell(QString("G%1").arg(rowNum), centerStyle, sizeStr);
            sheet2 += xmlStringCell(QString("H%1").arg(rowNum), textStyle, shaStr);
            sheet2 += "</row>";
            ++rowNum;
        }
    }

    int lastDataRow = std::max(3, rowNum - 1);
    sheet2 += QString("</sheetData>");
    sheet2 += QString("<autoFilter ref=\"A2:H%1\"/>").arg(lastDataRow);
    sheet2 += R"(<mergeCells count="1"><mergeCell ref="A1:H1"/></mergeCells>)";
    sheet2 += R"(<pageMargins left="0.4" right="0.4" top="0.5" bottom="0.5" header="0.3" footer="0.3"/>)";
    sheet2 += R"(<pageSetup orientation="landscape" paperSize="9" fitToWidth="1" fitToHeight="0"/>)";
    sheet2 += R"(</worksheet>)";

    SimpleZipBuilder zip;
    zip.addFile("[Content_Types].xml", contentTypes.toUtf8());
    zip.addFile("_rels/.rels", rootRels.toUtf8());
    zip.addFile("xl/_rels/workbook.xml.rels", workbookRels.toUtf8());
    zip.addFile("xl/workbook.xml", workbookXml.toUtf8());
    zip.addFile("xl/styles.xml", stylesXml.toUtf8());
    zip.addFile("xl/worksheets/sheet1.xml", sheet1.toUtf8());
    zip.addFile("xl/worksheets/sheet2.xml", sheet2.toUtf8());

    QFile file(outputPath);
    if (!file.open(QIODevice::WriteOnly)) {
        return false;
    }
    file.write(zip.finalize());
    return true;
}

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
            << "<th>Описание и контрольная сумма</th>"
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
                    << " | Контрольная сумма: " << escapeHtml(QString::fromStdString(f.sha256)) << "</span>";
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