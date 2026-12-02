#include "ScannerTypes.h"
#include <cstdio>

namespace ScannerUtils {

std::string riskLevelToRu(RiskLevel level) {
    switch (level) {
    case RiskLevel::High:   return "Критический";
    case RiskLevel::Medium: return "Средний";
    case RiskLevel::Low:    return "Низкий";
    }
    return "Неизвестно";
}

std::string riskLevelToEn(RiskLevel level) {
    switch (level) {
    case RiskLevel::High:   return "HIGH";
    case RiskLevel::Medium: return "MEDIUM";
    case RiskLevel::Low:    return "LOW";
    }
    return "LOW";
}

VerdictType evaluateVerdict(int totalScore, const std::vector<Finding>& findings) {
    bool hasCritical = false;
    for (const auto& f : findings) {
        if (f.risk == RiskLevel::High) {
            hasCritical = true;
            break;
        }
    }

    if (hasCritical || totalScore > 55) {
        return VerdictType::DeepForensics;
    }
    if (totalScore >= 16) {
        return VerdictType::Quarantine;
    }
    return VerdictType::Clean;
}

std::string verdictTitleRu(VerdictType verdict) {
    switch (verdict) {
    case VerdictType::Clean:
        return "ВЕРДИКТ: УГРОЗ НЕ ОБНАРУЖЕНО";
    case VerdictType::Quarantine:
        return "ВЕРДИКТ: ОБНАРУЖЕНЫ ПОДОЗРИТЕЛЬНЫЕ АРТЕФАКТЫ";
    case VerdictType::DeepForensics:
        return "ВЕРДИКТ: ВЫСОКИЙ РИСК ВРЕДОНОСНОЙ АКТИВНОСТИ";
    }
    return "";
}

std::string verdictRecommendationRu(VerdictType verdict) {
    switch (verdict) {
    case VerdictType::Clean:
        return "Рекомендация: ПРОПУСТИТЬ — носитель соответствует профилю безопасного использования.";
    case VerdictType::Quarantine:
        return "Рекомендация: КАРАНТИН — изолировать носитель и запретить подключение к рабочим станциям.";
    case VerdictType::DeepForensics:
        return "Рекомендация: КАРАНТИН + УГЛУБЛЁННАЯ ЭКСПЕРТИЗА — выявлены признаки маскировки, макросов или автозапуска.";
    }
    return "";
}

std::string formatBytes(uint64_t bytes) {
    const char* units[] = {"Б", "КБ", "МБ", "ГБ", "ТБ"};
    int unitIdx = 0;
    double size = static_cast<double>(bytes);
    while (size >= 1024.0 && unitIdx < 4) {
        size /= 1024.0;
        ++unitIdx;
    }
    char buf[64];
    if (unitIdx == 0) {
        std::snprintf(buf, sizeof(buf), "%llu %s", static_cast<unsigned long long>(bytes), units[unitIdx]);
    } else {
        std::snprintf(buf, sizeof(buf), "%.2f %s", size, units[unitIdx]);
    }
    return std::string(buf);
}

} // namespace ScannerUtils