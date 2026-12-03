#pragma once

#include "ScannerTypes.h"
#include <QString>

class ReportExporter {
public:
    ReportExporter() = default;

    static bool exportToExcel(const ScanReport& report, const QString& outputPath);
    static bool exportToHtml(const ScanReport& report, const QString& outputPath);
    static bool exportToJson(const ScanReport& report, const QString& outputPath);
};