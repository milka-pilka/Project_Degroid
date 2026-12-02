#pragma once

#include <string>
#include <vector>
#include <cstdint>
//раздаем уровни опастности
enum class RiskLevel {
    Low,
    Medium,
    High
};
//выдаем вердикт
enum class VerdictType {
    Clean,              // Пропустить
    Quarantine,         // Карантин
    DeepForensics       // Карантин + углублённая экспертиза
};

struct Finding {
    std::wstring filePath;
    std::wstring fileName;
    std::string category;
    std::string description;
    std::string sha256;
    uint64_t fileSize = 0;
    bool isHidden = false;
    RiskLevel risk = RiskLevel::Low;
    int score = 0;
};

struct ScanReport {
    std::wstring drivePath;
    std::wstring driveLabel;
    std::string scanTimestamp;
    double durationSeconds = 0.0;
    size_t totalFilesScanned = 0;
    size_t totalDirsScanned = 0;
    int totalRiskScore = 0;
    VerdictType verdict = VerdictType::Clean;
    std::vector<Finding> findings;
};

namespace ScannerUtils {
std::string riskLevelToRu(RiskLevel level);
std::string riskLevelToEn(RiskLevel level);
VerdictType evaluateVerdict(int totalScore, const std::vector<Finding>& findings);
std::string verdictTitleRu(VerdictType verdict);
std::string verdictRecommendationRu(VerdictType verdict);
std::string formatBytes(uint64_t bytes);
}