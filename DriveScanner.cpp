#include "DriveScanner.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>

#include <QCryptographicHash>

#include <vector>
#include <array>
#include <thread>
#include <atomic>
#include <mutex>
#include <chrono>
#include <cmath>
#include <ctime>
#include <cstring>
#include <algorithm>
#include <cwctype>

namespace {

std::wstring toLowerW(const std::wstring& s) {
    std::wstring res = s;
    std::transform(res.begin(), res.end(), res.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return res;
}

std::wstring extractExtensionW(const std::wstring& fileName) {
    size_t dot = fileName.find_last_of(L'.');
    if (dot == std::wstring::npos || dot == 0) return L"";
    return toLowerW(fileName.substr(dot));
}

bool isStandardOsServiceDir(const std::wstring& lowerDirName) {
    return lowerDirName == L"system volume information" ||
           lowerDirName == L".spotlight-v100" ||
           lowerDirName == L".fseventsd" ||
           lowerDirName == L".trashes" ||
           lowerDirName == L".temporaryitems" ||
           lowerDirName == L"$recycle.bin";
}

bool isBenignOsMetadataFile(const std::wstring& lowerFileName) {
    return lowerFileName == L".ds_store" ||
           lowerFileName == L".store.db" ||
           lowerFileName == L"thumbs.db" ||
           lowerFileName == L"desktop.ini" ||
           lowerFileName == L"indexervolumeguid" ||
           lowerFileName == L"wpsettings.dat";
}

bool hasDoubleDisguisedExtension(const std::wstring& lowerName) {
    static const std::vector<std::wstring> decoyExts = {
        L".pdf", L".doc", L".docx", L".xls", L".xlsx", L".ppt", L".pptx",
        L".txt", L".rtf", L".jpg", L".jpeg", L".png", L".mp4", L".mp3",
        L".zip", L".rar", L".7z"
    };
    static const std::vector<std::wstring> execExts = {
        L".exe", L".scr", L".pif", L".com", L".bat", L".cmd",
        L".vbs", L".vbe", L".js", L".jse", L".ps1", L".hta", L".wsf"
    };

    size_t lastDot = lowerName.find_last_of(L'.');
    if (lastDot == std::wstring::npos || lastDot == 0) return false;

    std::wstring lastExt = lowerName.substr(lastDot);
    bool isExec = std::find(execExts.begin(), execExts.end(), lastExt) != execExts.end();
    if (!isExec) return false;

    std::wstring stem = lowerName.substr(0, lastDot);
    size_t prevDot = stem.find_last_of(L'.');
    if (prevDot == std::wstring::npos) return false;

    std::wstring prevExt = stem.substr(prevDot);
    return std::find(decoyExts.begin(), decoyExts.end(), prevExt) != decoyExts.end();
}

bool isExecutableOrScriptExt(const std::wstring& ext) {
    static const std::vector<std::wstring> exts = {
        L".exe", L".dll", L".scr", L".pif", L".com", L".msi",
        L".bat", L".cmd", L".ps1", L".vbs", L".vbe", L".js", L".jse", L".wsf", L".hta"
    };
    return std::find(exts.begin(), exts.end(), ext) != exts.end();
}

bool isMacroCapableExt(const std::wstring& ext) {
    static const std::vector<std::wstring> exts = {
        L".docm", L".xlsm", L".pptm", L".dotm", L".xltm", L".doc", L".xls", L".ppt", L".docx", L".xlsx"
    };
    return std::find(exts.begin(), exts.end(), ext) != exts.end();
}

bool bufferContainsAsciiCaseInsensitive(const uint8_t* data, size_t len, const char* needle) {
    size_t nLen = std::strlen(needle);
    if (nLen == 0 || len < nLen) return false;
    for (size_t i = 0; i <= len - nLen; ++i) {
        bool ok = true;
        for (size_t j = 0; j < nLen; ++j) {
            char c1 = static_cast<char>(std::tolower(data[i + j]));
            char c2 = static_cast<char>(std::tolower(static_cast<unsigned char>(needle[j])));
            if (c1 != c2) {
                ok = false;
                break;
            }
        }
        if (ok) return true;
    }
    return false;
}

bool bufferContainsUtf16LeCaseInsensitive(const uint8_t* data, size_t len, const char* asciiNeedle) {
    size_t nLen = std::strlen(asciiNeedle);
    size_t byteNeedleLen = nLen * 2;
    if (nLen == 0 || len < byteNeedleLen) return false;
    for (size_t i = 0; i <= len - byteNeedleLen; ++i) {
        bool ok = true;
        for (size_t j = 0; j < nLen; ++j) {
            if (data[i + j * 2 + 1] != 0) {
                ok = false;
                break;
            }
            char c1 = static_cast<char>(std::tolower(data[i + j * 2]));
            char c2 = static_cast<char>(std::tolower(static_cast<unsigned char>(asciiNeedle[j])));
            if (c1 != c2) {
                ok = false;
                break;
            }
        }
        if (ok) return true;
    }
    return false;
}

double computeShannonEntropy(const uint8_t* data, size_t len) {
    if (len == 0) return 0.0;
    std::array<size_t, 256> freq{};
    for (size_t i = 0; i < len; ++i) {
        ++freq[data[i]];
    }
    double entropy = 0.0;
    const double invLen = 1.0 / static_cast<double>(len);
    for (size_t count : freq) {
        if (count > 0) {
            double p = count * invLen;
            entropy -= p * std::log2(p);
        }
    }
    return entropy;
}

// Подсчёт SHA-256 без повторного открытия файла (использует уже открытый HANDLE и прочитанный заголовок)
std::string computeSha256SinglePass(const std::wstring& filePath,
                                    HANDLE existingHandle,
                                    const uint8_t* prefixData,
                                    size_t prefixLen) {
    QCryptographicHash hash(QCryptographicHash::Sha256);

    HANDLE hFile = existingHandle;
    bool openedHere = false;

    if (hFile != INVALID_HANDLE_VALUE) {
        if (prefixData && prefixLen > 0) {
            hash.addData(reinterpret_cast<const char*>(prefixData), static_cast<int>(prefixLen));
        }
    } else {
        hFile = CreateFileW(
            filePath.c_str(),
            GENERIC_READ,
            FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr,
            OPEN_EXISTING,
            FILE_FLAG_SEQUENTIAL_SCAN,
            nullptr
            );
        if (hFile == INVALID_HANDLE_VALUE) {
            return {};
        }
        openedHere = true;
    }

    std::vector<char> ioBuf(131072);
    DWORD bytesRead = 0;
    while (ReadFile(hFile, ioBuf.data(), static_cast<DWORD>(ioBuf.size()), &bytesRead, nullptr) && bytesRead > 0) {
        hash.addData(ioBuf.data(), static_cast<int>(bytesRead));
    }

    if (openedHere) {
        CloseHandle(hFile);
    }

    return hash.result().toHex().toStdString();
}

std::string currentTimestampRu() {
    std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
    localtime_s(&tmBuf, &now);
    char buf[32];
    std::strftime(buf, sizeof(buf), "%d.%m.%Y %H:%M:%S", &tmBuf);
    return std::string(buf);
}

struct DirEntry {
    std::wstring path;
    bool insideOsServiceDir = false;
};

struct FileCandidate {
    std::wstring fileName;
    std::wstring fullPath;
    uint64_t fileSize = 0;
    bool isHiddenOrSys = false;
    bool insideOsServiceDir = false;
};

} // namespace

bool DriveScanner::isUsbFixedDrive(const std::wstring& rootPath) {
    if (rootPath.size() < 2) return false;
    std::wstring volumePath = L"\\\\.\\" + rootPath.substr(0, 2);

    HANDLE hDevice = CreateFileW(
        volumePath.c_str(),
        0,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        OPEN_EXISTING,
        0,
        nullptr
        );
    if (hDevice == INVALID_HANDLE_VALUE) return false;

    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;

    std::array<uint8_t, 1024> buffer{};
    DWORD bytesReturned = 0;
    bool isUsb = false;

    if (DeviceIoControl(hDevice,
                        IOCTL_STORAGE_QUERY_PROPERTY,
                        &query,
                        sizeof(query),
                        buffer.data(),
                        static_cast<DWORD>(buffer.size()),
                        &bytesReturned,
                        nullptr)) {
        auto* desc = reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR*>(buffer.data());
        if (desc->BusType == BusTypeUsb) {
            isUsb = true;
        }
    }

    CloseHandle(hDevice);
    return isUsb;
}

ScanReport DriveScanner::scanDrive(const std::wstring& rootPath,
                                   const std::wstring& driveLabel,
                                   ProgressCallback progressCallback) {
    auto startTime = std::chrono::steady_clock::now();

    ScanReport report;
    report.drivePath = rootPath;
    report.driveLabel = driveLabel;
    report.scanTimestamp = currentTimestampRu();

    std::wstring cleanRoot = rootPath;
    while (!cleanRoot.empty() && (cleanRoot.back() == L'\\' || cleanRoot.back() == L'/')) {
        cleanRoot.pop_back();
    }

    std::vector<FileCandidate> filesToInspect;
    filesToInspect.reserve(2048);

    std::vector<DirEntry> dirStack;
    dirStack.push_back(DirEntry{cleanRoot, false});

    auto lastUiNotify = std::chrono::steady_clock::now();
    size_t enumeratedFiles = 0;

    // Фаза 1: Быстрый системный обход каталогов
    while (!dirStack.empty()) {
        DirEntry current = std::move(dirStack.back());
        dirStack.pop_back();

        std::wstring searchPattern = current.path + L"\\*";
        WIN32_FIND_DATAW findData{};
        HANDLE hFind = FindFirstFileExW(
            searchPattern.c_str(),
            FindExInfoBasic,
            &findData,
            FindExSearchNameMatch,
            nullptr,
            FIND_FIRST_EX_LARGE_FETCH
            );

        if (hFind == INVALID_HANDLE_VALUE) continue;

        do {
            const wchar_t* name = findData.cFileName;
            if (name[0] == L'.' && (name[1] == L'\0' || (name[1] == L'.' && name[2] == L'\0'))) {
                continue;
            }

            std::wstring wName(name);
            std::wstring fullPath = current.path + L"\\" + wName;
            bool isDir = (findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
            bool isHiddenOrSys = (findData.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM)) != 0;

            if (isDir) {
                ++report.totalDirsScanned;
                std::wstring lowerDir = toLowerW(wName);
                bool isServiceDir = current.insideOsServiceDir || isStandardOsServiceDir(lowerDir);

                if (!isServiceDir && (isHiddenOrSys || (!wName.empty() && wName[0] == L'.'))) {
                    Finding f;
                    f.risk = RiskLevel::Medium;
                    f.score = 20;
                    f.category = "Скрытая директория";
                    f.fileName = wName;
                    f.filePath = fullPath;
                    f.description = "Пользовательская папка имеет атрибут «Скрытый» или «Системный»";
                    f.fileSize = 0;
                    f.isHidden = true;
                    report.findings.push_back(std::move(f));
                }

                dirStack.push_back(DirEntry{std::move(fullPath), isServiceDir});
            } else {
                ++report.totalFilesScanned;
                ++enumeratedFiles;

                uint64_t fSize = (static_cast<uint64_t>(findData.nFileSizeHigh) << 32) | findData.nFileSizeLow;
                filesToInspect.push_back(FileCandidate{
                    std::move(wName),
                    std::move(fullPath),
                    fSize,
                    isHiddenOrSys,
                    current.insideOsServiceDir
                });

                if (progressCallback && (enumeratedFiles % 50 == 0)) {
                    auto now = std::chrono::steady_clock::now();
                    if (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastUiNotify).count() >= 100) {
                        lastUiNotify = now;
                        progressCallback(enumeratedFiles, filesToInspect.back().fullPath);
                    }
                }
            }
        } while (FindNextFileW(hFind, &findData));

        FindClose(hFind);
    }

    // Фаза 2: Многопоточный контент-анализ с однократным открытием файла
    const size_t totalCandidates = filesToInspect.size();
    std::atomic<size_t> nextIdx{0};
    std::atomic<size_t> processedCount{0};
    std::mutex findingsMutex;
    std::mutex progressMutex;

    unsigned int threadCount = std::min(6u, std::max(2u, std::thread::hardware_concurrency()));
    if (totalCandidates < 8) threadCount = 1;

    auto workerFunc = [&]() {
        std::vector<uint8_t> headBuf(65536);

        while (true) {
            size_t idx = nextIdx.fetch_add(1, std::memory_order_relaxed);
            if (idx >= totalCandidates) break;

            const auto& item = filesToInspect[idx];
            std::wstring lowerName = toLowerW(item.fileName);
            std::wstring ext = extractExtensionW(lowerName);

            bool detected = false;
            RiskLevel risk = RiskLevel::Low;
            int score = 0;
            std::string category;
            std::string description;

            HANDLE openHandle = INVALID_HANDLE_VALUE;
            DWORD headBytesRead = 0;

            // 1. Файл автозапуска autorun.inf
            if (lowerName == L"autorun.inf") {
                detected = true;
                risk = RiskLevel::High;
                score = 65;
                category = "Автозапуск носителя";
                description = "Обнаружен конфигурационный файл автозапуска autorun.inf, используемый для старта вредоносного кода.";
            }
            // 2. Двойное маскировочное расширение
            else if (hasDoubleDisguisedExtension(lowerName)) {
                detected = true;
                risk = RiskLevel::High;
                score = 75;
                category = "Маскировка расширения";
                description = "Исполняемый файл замаскирован под документ или медиафайл с помощью двойного расширения.";
            }
            // 3. Ярлыки (.lnk)
            else if (ext == L".lnk") {
                bool suspiciousLnk = false;
                openHandle = CreateFileW(item.fullPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
                if (openHandle != INVALID_HANDLE_VALUE) {
                    if (ReadFile(openHandle, headBuf.data(), static_cast<DWORD>(headBuf.size()), &headBytesRead, nullptr) && headBytesRead > 0) {
                        const char* suspiciousTokens[] = {"cmd.exe", "powershell", "mshta", "wscript", "cscript", "rundll32", "regsvr32"};
                        for (const char* tok : suspiciousTokens) {
                            if (bufferContainsAsciiCaseInsensitive(headBuf.data(), headBytesRead, tok) ||
                                bufferContainsUtf16LeCaseInsensitive(headBuf.data(), headBytesRead, tok)) {
                                suspiciousLnk = true;
                                break;
                            }
                        }
                    }
                }

                detected = true;
                if (suspiciousLnk || item.isHiddenOrSys) {
                    risk = RiskLevel::High;
                    score = 70;
                    category = "Вредоносный ярлык";
                    description = "Ярлык LNK содержит вызов системного интерпретатора команд (cmd/PowerShell/скрипт) или скрыт.";
                } else {
                    risk = RiskLevel::Medium;
                    score = 25;
                    category = "Подозрительный ярлык";
                    description = "На съёмном носителе обнаружен файл ярлыка (.lnk), требующий проверки целевого пути.";
                }
            }
            // 4. Исполняемые файлы и сценарии
            else if (isExecutableOrScriptExt(ext)) {
                bool suspiciousPayload = false;
                double entropy = 0.0;

                openHandle = CreateFileW(item.fullPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
                if (openHandle != INVALID_HANDLE_VALUE) {
                    if (ReadFile(openHandle, headBuf.data(), static_cast<DWORD>(headBuf.size()), &headBytesRead, nullptr) && headBytesRead > 0) {
                        if (headBytesRead >= 2 && headBuf[0] == 'M' && headBuf[1] == 'Z') {
                            entropy = computeShannonEntropy(headBuf.data(), headBytesRead);
                            if (entropy > 7.25) suspiciousPayload = true;
                        } else {
                            const char* scriptTokens[] = {"invoke-expression", "frombase64string", "wscript.shell", "urldownloadtofile", "shellexecute", "powershell"};
                            for (const char* tok : scriptTokens) {
                                if (bufferContainsAsciiCaseInsensitive(headBuf.data(), headBytesRead, tok) ||
                                    bufferContainsUtf16LeCaseInsensitive(headBuf.data(), headBytesRead, tok)) {
                                    suspiciousPayload = true;
                                    break;
                                }
                            }
                        }
                    }
                }

                detected = true;
                if (item.isHiddenOrSys || item.insideOsServiceDir || suspiciousPayload) {
                    risk = RiskLevel::High;
                    score = 65;
                    category = "Опасный исполняемый объект";
                    description = (item.isHiddenOrSys || item.insideOsServiceDir)
                                      ? "Исполняемый файл или сценарий скрыт либо спрятан в служебном каталоге ОС."
                                      : "Исполняемый модуль или сценарий содержит признаки упаковки (высокая энтропия) либо скрытой загрузки.";
                } else {
                    risk = RiskLevel::Medium;
                    score = 30;
                    category = "Исполняемый файл / сценарий";
                    description = "Обнаружен исполняемый файл или командный сценарий на внешнем носителе.";
                }
            }
            // 5. Офисные документы с макросами
            else if (isMacroCapableExt(ext)) {
                bool hasMacro = (ext == L".docm" || ext == L".xlsm" || ext == L".pptm" || ext == L".dotm" || ext == L".xltm");
                if (!hasMacro && item.fileSize > 0 && item.fileSize <= 15 * 1024 * 1024) {
                    openHandle = CreateFileW(item.fullPath.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
                    if (openHandle != INVALID_HANDLE_VALUE) {
                        if (ReadFile(openHandle, headBuf.data(), static_cast<DWORD>(headBuf.size()), &headBytesRead, nullptr) && headBytesRead > 0) {
                            if (bufferContainsAsciiCaseInsensitive(headBuf.data(), headBytesRead, "vbaProject.bin") ||
                                bufferContainsAsciiCaseInsensitive(headBuf.data(), headBytesRead, "_VBA_PROJECT")) {
                                hasMacro = true;
                            }
                        }
                    }
                }

                if (hasMacro) {
                    detected = true;
                    risk = RiskLevel::Medium;
                    score = 40;
                    category = "Документ с макросами VBA";
                    description = "Офисный документ содержит встроенные макросы, способные выполнять код при открытии.";
                }
            }

            // 6. Пользовательский скрытый файл
            if (!detected &&
                !item.insideOsServiceDir &&
                !isBenignOsMetadataFile(lowerName) &&
                (item.isHiddenOrSys || (!item.fileName.empty() && item.fileName[0] == L'.'))) {
                detected = true;
                risk = RiskLevel::Low;
                score = 15;
                category = "Скрытый файл";
                description = "Файл имеет атрибут «Скрытый» или «Системный» на съёмном носителе.";
            }

            if (detected) {
                Finding f;
                f.risk = risk;
                f.score = score;
                f.category = std::move(category);
                f.fileName = item.fileName;
                f.filePath = item.fullPath;
                f.description = std::move(description);
                f.fileSize = item.fileSize;
                f.isHidden = item.isHiddenOrSys;
                f.sha256 = computeSha256SinglePass(item.fullPath, openHandle, headBuf.data(), headBytesRead);

                std::lock_guard<std::mutex> lock(findingsMutex);
                report.findings.push_back(std::move(f));
            }

            if (openHandle != INVALID_HANDLE_VALUE) {
                CloseHandle(openHandle);
            }

            size_t done = processedCount.fetch_add(1, std::memory_order_relaxed) + 1;
            if (progressCallback && (done % 40 == 0 || done == totalCandidates)) {
                std::lock_guard<std::mutex> lock(progressMutex);
                auto now = std::chrono::steady_clock::now();
                if (done == totalCandidates ||
                    std::chrono::duration_cast<std::chrono::milliseconds>(now - lastUiNotify).count() >= 100) {
                    lastUiNotify = now;
                    progressCallback(done, item.fullPath);
                }
            }
        }
    };

    std::vector<std::thread> workers;
    workers.reserve(threadCount);
    for (unsigned int t = 0; t < threadCount; ++t) {
        workers.emplace_back(workerFunc);
    }
    for (auto& t : workers) {
        t.join();
    }

    std::sort(report.findings.begin(), report.findings.end(), [](const Finding& a, const Finding& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.filePath < b.filePath;
    });

    int totalScore = 0;
    bool hasHigh = false;
    for (const auto& f : report.findings) {
        totalScore += f.score;
        if (f.risk == RiskLevel::High) hasHigh = true;
    }

    report.totalRiskScore = totalScore;
    if (report.findings.empty()) {
        report.verdict = VerdictType::Clean;
    } else if (hasHigh) {
        report.verdict = VerdictType::DeepForensics;
    } else {
        report.verdict = VerdictType::Quarantine;
    }

    auto endTime = std::chrono::steady_clock::now();
    report.durationSeconds = std::chrono::duration<double>(endTime - startTime).count();
    return report;
}