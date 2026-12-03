#pragma once

#include "ScannerTypes.h"
#include <string>
#include <functional>

class DriveScanner {
public:
    using ProgressCallback = std::function<void(size_t, const std::wstring&)>;

    static bool isUsbFixedDrive(const std::wstring& rootPath);
    static ScanReport scanDrive(const std::wstring& rootPath,
                                const std::wstring& driveLabel,
                                ProgressCallback progressCallback = nullptr);
};