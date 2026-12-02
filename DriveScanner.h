#pragma once

#include "ScannerTypes.h"
#include <filesystem>
#include <functional>

class DriveScanner {
public:
    using ProgressCallback = std::function<void(size_t scannedFiles, const std::wstring& currentPath)>;

    static bool isUsbFixedDrive(const std::wstring& rootPath);
    static ScanReport scanDrive(const std::wstring& rootPath,
                                const std::wstring& driveLabel,
                                ProgressCallback onProgress = nullptr);

private:
    static std::string computeSha256(const std::filesystem::path& filePath);
    static bool isPEExecutable(const std::filesystem::path& filePath);
    static bool hasDisguisedOfficeIcon(const std::filesystem::path& exePath, std::string& iconHint);
    static bool hasOfficeMacros(const std::filesystem::path& filePath);
    static bool checkSuspiciousExtension(const std::filesystem::path& filePath, std::string& reason);
    static void inspectAutorunInf(const std::filesystem::path& filePath,
                                  const std::filesystem::path& rootDir,
                                  std::vector<Finding>& findings);
    static void inspectShortcutLnk(const std::filesystem::path& lnkPath, std::vector<Finding>& findings);
    static void inspectScriptContent(const std::filesystem::path& scriptPath, std::vector<Finding>& findings);
};