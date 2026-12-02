#include "DriveScanner.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <winioctl.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <objbase.h>

#include <QFile>
#include <QCryptographicHash>
#include <QDateTime>

#include <fstream>
#include <sstream>
#include <algorithm>
#include <cctype>
#include <chrono>

namespace fs = std::filesystem;

namespace {

struct ComInitGuard {
    HRESULT hr;
    ComInitGuard() : hr(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) {}
    ~ComInitGuard() {
        if (SUCCEEDED(hr)) {
            CoUninitialize();
        }
    }
};

std::string toLowerAscii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return s;
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int sizeNeeded = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string result(sizeNeeded, 0);
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), result.data(), sizeNeeded, nullptr, nullptr);
    return result;
}

std::string readTextFileNormalized(const fs::path& p) {
    std::ifstream file(p, std::ios::binary);
    if (!file) return {};
    std::vector<unsigned char> raw((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (raw.empty()) return {};

    // Поддержка UTF-16 LE BOM (часто встречается в autorun.inf на Windows)
    if (raw.size() >= 2 && raw[0] == 0xFF && raw[1] == 0xFE) {
        std::wstring ws;
        for (size_t i = 2; i + 1 < raw.size(); i += 2) {
            wchar_t wc = static_cast<wchar_t>(raw[i] | (raw[i + 1] << 8));
            ws.push_back(wc);
        }
        return wideToUtf8(ws);
    }

    // Пропускаем UTF-8 BOM при наличии
    size_t offset = (raw.size() >= 3 && raw[0] == 0xEF && raw[1] == 0xBB && raw[2] == 0xBF) ? 3 : 0;
    return std::string(reinterpret_cast<const char*>(raw.data() + offset), raw.size() - offset);
}

} // namespace

bool DriveScanner::isUsbFixedDrive(const std::wstring& rootPath) {
    if (rootPath.size() < 2) return false;
    std::wstring devicePath = L"\\\\.\\" + rootPath.substr(0, 2);
    HANDLE hDevice = CreateFileW(devicePath.c_str(), 0, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                 nullptr, OPEN_EXISTING, 0, nullptr);
    if (hDevice == INVALID_HANDLE_VALUE) return false;

    STORAGE_PROPERTY_QUERY query{};
    query.PropertyId = StorageDeviceProperty;
    query.QueryType = PropertyStandardQuery;

    BYTE buffer[1024]{};
    DWORD bytesReturned = 0;
    bool isUsb = false;
    if (DeviceIoControl(hDevice, IOCTL_STORAGE_QUERY_PROPERTY, &query, sizeof(query),
                        buffer, sizeof(buffer), &bytesReturned, nullptr)) {
        auto* desc = reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR*>(buffer);
        isUsb = (desc->BusType == BusTypeUsb);
    }
    CloseHandle(hDevice);
    return isUsb;
}

std::string DriveScanner::computeSha256(const fs::path& filePath) {
    QFile file(QString::fromStdWString(filePath.wstring()));
    if (!file.open(QIODevice::ReadOnly)) {
        return "недоступен";
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (hash.addData(&file)) {
        return hash.result().toHex().toStdString();
    }
    return "ошибка расчёта";
}

bool DriveScanner::isPEExecutable(const fs::path& filePath) {
    std::ifstream file(filePath, std::ios::binary);
    if (!file) return false;

    char mz[2] = {0};
    file.read(mz, 2);
    if (file.gcount() != 2 || mz[0] != 'M' || mz[1] != 'Z') return false;

    file.seekg(0x3C, std::ios::beg);
    uint32_t peOffset = 0;
    file.read(reinterpret_cast<char*>(&peOffset), sizeof(peOffset));
    if (!file || peOffset > 1024 * 1024) return true; // MZ уже есть

    file.seekg(peOffset, std::ios::beg);
    char peSig[4] = {0};
    file.read(peSig, 4);
    if (file.gcount() == 4 && peSig[0] == 'P' && peSig[1] == 'E' && peSig[2] == 0 && peSig[3] == 0) {
        return true;
    }
    return true;
}

bool DriveScanner::hasDisguisedOfficeIcon(const fs::path& exePath, std::string& iconHint) {
    HICON hLargeIcon = nullptr;
    UINT extracted = ExtractIconExW(exePath.c_str(), 0, &hLargeIcon, nullptr, 1);
    if (extracted == 0 || !hLargeIcon) {
        return false;
    }

    ICONINFO iconInfo{};
    bool suspicious = false;
    if (GetIconInfo(hLargeIcon, &iconInfo) && iconInfo.hbmColor) {
        BITMAP bmp{};
        GetObjectW(iconInfo.hbmColor, sizeof(BITMAP), &bmp);
        int width = bmp.bmWidth;
        int height = std::abs(bmp.bmHeight);

        if (width > 0 && height > 0 && width <= 256 && height <= 256) {
            BITMAPINFO bi{};
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = width;
            bi.bmiHeader.biHeight = -height;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;

            std::vector<uint8_t> pixels(width * height * 4, 0);
            HDC hdc = GetDC(nullptr);
            if (GetDIBits(hdc, iconInfo.hbmColor, 0, height, pixels.data(), &bi, DIB_RGB_COLORS)) {
                int wordBluePixels = 0;
                int excelGreenPixels = 0;
                int pdfRedPixels = 0;
                int nonTransparent = 0;

                for (size_t i = 0; i + 3 < pixels.size(); i += 4) {
                    uint8_t b = pixels[i];
                    uint8_t g = pixels[i + 1];
                    uint8_t r = pixels[i + 2];
                    uint8_t a = pixels[i + 3];
                    if (a < 40) continue;
                    ++nonTransparent;

                    // Палитра иконки MS Word (синий спектр)
                    if (b > 145 && r < 75 && g >= 50 && g <= 155 && (b > g + 25)) {
                        ++wordBluePixels;
                    }
                    // Палитра иконки MS Excel (зелёный спектр)
                    else if (g > 115 && r < 70 && b < 95 && (g > r + 40)) {
                        ++excelGreenPixels;
                    }
                    // Палитра иконки Adobe PDF (красный спектр)
                    else if (r > 165 && g < 70 && b < 70) {
                        ++pdfRedPixels;
                    }
                }

                if (nonTransparent > 20) {
                    double blueRatio = static_cast<double>(wordBluePixels) / nonTransparent;
                    double greenRatio = static_cast<double>(excelGreenPixels) / nonTransparent;
                    double redRatio = static_cast<double>(pdfRedPixels) / nonTransparent;

                    if (blueRatio > 0.25) {
                        iconHint = "Исполняемый файл использует иконку в цветовой палитре документа MS Word";
                        suspicious = true;
                    } else if (greenRatio > 0.25) {
                        iconHint = "Исполняемый файл использует иконку в цветовой палитре таблицы MS Excel";
                        suspicious = true;
                    } else if (redRatio > 0.25) {
                        iconHint = "Исполняемый файл использует иконку в цветовой палитре документа PDF";
                        suspicious = true;
                    }
                }
            }
            ReleaseDC(nullptr, hdc);
        }
    }

    if (iconInfo.hbmColor) DeleteObject(iconInfo.hbmColor);
    if (iconInfo.hbmMask) DeleteObject(iconInfo.hbmMask);
    DestroyIcon(hLargeIcon);
    return suspicious;
}

bool DriveScanner::hasOfficeMacros(const fs::path& filePath) {
    std::ifstream file(filePath, std::ios::binary);
    if (!file) return false;

    std::vector<char> buffer(512 * 1024);
    file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    std::string content(buffer.data(), static_cast<size_t>(file.gcount()));

    // OOXML (.docm, .xlsm, .pptm или переименованный .docx)
    if (content.find("vbaProject.bin") != std::string::npos) {
        return true;
    }
    // Старый бинарный формат OLE2 (.doc, .xls)
    if (content.find("_VBA_PROJECT") != std::string::npos ||
        content.find("Macros") != std::string::npos) {
        return true;
    }
    return false;
}

bool DriveScanner::checkSuspiciousExtension(const fs::path& filePath, std::string& reason) {
    std::wstring wname = filePath.filename().wstring();
    if (wname.find(L'\u202E') != std::wstring::npos || wname.find(L'\u202D') != std::wstring::npos) {
        reason = "Обнаружен управляющий символ Unicode (RLO-спуфинг) для визуальной подмены расширения";
        return true;
    }

    std::string name = toLowerAscii(wideToUtf8(wname));
    const std::vector<std::string> execExts = {
        ".exe", ".scr", ".bat", ".cmd", ".vbs", ".vbe", ".js", ".jse", ".ps1", ".hta", ".pif", ".com"
    };
    const std::vector<std::string> decoyExts = {
        ".pdf", ".doc", ".docx", ".xls", ".xlsx", ".ppt", ".pptx", ".txt", ".rtf", ".jpg", ".jpeg", ".png", ".mp4"
    };

    for (const auto& ext : execExts) {
        if (name.size() > ext.size() && name.compare(name.size() - ext.size(), ext.size(), ext) == 0) {
            std::string basePart = name.substr(0, name.size() - ext.size());
            // Удаляем пробелы в конце базового имени (приём "report.pdf      .exe")
            while (!basePart.empty() && basePart.back() == ' ') {
                basePart.pop_back();
            }
            for (const auto& decoy : decoyExts) {
                if (basePart.size() > decoy.size() &&
                    basePart.compare(basePart.size() - decoy.size(), decoy.size(), decoy) == 0) {
                    reason = "Двойное расширение: маскировка исполняемого файла под документ (" + name + ")";
                    return true;
                }
            }
        }
    }
    return false;
}

void DriveScanner::inspectAutorunInf(const fs::path& filePath,
                                     const fs::path& rootDir,
                                     std::vector<Finding>& findings) {
    std::string text = readTextFileNormalized(filePath);
    if (text.empty()) return;

    std::istringstream stream(text);
    std::string line;
    bool foundCommand = false;

    while (std::getline(stream, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::string low = toLowerAscii(line);

        // Убираем пробелы в начале строки
        size_t firstNonSpace = low.find_first_not_of(" \t");
        if (firstNonSpace == std::string::npos || low[firstNonSpace] == ';') continue;
        low = low.substr(firstNonSpace);

        if (low.rfind("open=", 0) == 0 ||
            low.rfind("shellexecute=", 0) == 0 ||
            low.find("command=") != std::string::npos) {
            foundCommand = true;
            Finding f;
            f.filePath = filePath.wstring();
            f.fileName = filePath.filename().wstring();
            f.category = "Автозапуск (autorun.inf)";
            f.description = "Обнаружена директива автоматического запуска: «" + line + "»";
            f.risk = RiskLevel::High;
            f.score = 75;
            findings.push_back(std::move(f));
        }
    }

    if (!foundCommand) {
        Finding f;
        f.filePath = filePath.wstring();
        f.fileName = filePath.filename().wstring();
        f.category = "Автозапуск (autorun.inf)";
        f.description = "На носителе присутствует конфигурационный файл autorun.inf";
        f.risk = RiskLevel::Medium;
        f.score = 35;
        findings.push_back(std::move(f));
    }
    (void)rootDir;
}

void DriveScanner::inspectShortcutLnk(const fs::path& lnkPath, std::vector<Finding>& findings) {
    IShellLinkW* psl = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_IShellLinkW, reinterpret_cast<void**>(&psl));
    if (FAILED(hr) || !psl) return;

    IPersistFile* ppf = nullptr;
    hr = psl->QueryInterface(IID_IPersistFile, reinterpret_cast<void**>(&ppf));
    if (SUCCEEDED(hr) && ppf) {
        if (SUCCEEDED(ppf->Load(lnkPath.c_str(), STGM_READ))) {
            wchar_t targetPath[MAX_PATH]{};
            wchar_t args[1024]{};
            psl->GetPath(targetPath, MAX_PATH, nullptr, SLGP_RAWPATH);
            psl->GetArguments(args, 1024);

            std::string targetUtf8 = wideToUtf8(targetPath);
            std::string argsUtf8 = wideToUtf8(args);
            std::string combinedLow = toLowerAscii(targetUtf8 + " " + argsUtf8);

            bool isDangerousTarget =
                combinedLow.find("cmd.exe") != std::string::npos ||
                combinedLow.find("powershell") != std::string::npos ||
                combinedLow.find("mshta") != std::string::npos ||
                combinedLow.find("wscript") != std::string::npos ||
                combinedLow.find("cscript") != std::string::npos ||
                combinedLow.find("rundll32") != std::string::npos ||
                combinedLow.find(".bat") != std::string::npos ||
                combinedLow.find(".vbs") != std::string::npos ||
                combinedLow.find(".ps1") != std::string::npos ||
                combinedLow.find(".exe") != std::string::npos;

            Finding f;
            f.filePath = lnkPath.wstring();
            f.fileName = lnkPath.filename().wstring();
            f.category = "Ярлык (.lnk)";
            if (isDangerousTarget) {
                f.description = "Ярлык запускает интерпретатор или исполняемый файл: " + targetUtf8 +
                                (argsUtf8.empty() ? "" : (" [аргументы: " + argsUtf8 + "]"));
                f.risk = RiskLevel::High;
                f.score = 65;
            } else {
                f.description = "Обнаружен ярлык на съёмном носителе (цель: " +
                                (targetUtf8.empty() ? "не указана" : targetUtf8) + ")";
                f.risk = RiskLevel::Medium;
                f.score = 20;
            }
            findings.push_back(std::move(f));
        }
        ppf->Release();
    }
    psl->Release();
}

void DriveScanner::inspectScriptContent(const fs::path& scriptPath, std::vector<Finding>& findings) {
    std::ifstream file(scriptPath, std::ios::binary);
    if (!file) return;

    std::vector<char> buffer(256 * 1024);
    file.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
    std::string content = toLowerAscii(std::string(buffer.data(), static_cast<size_t>(file.gcount())));

    const std::vector<std::string> suspiciousTokens = {
        "encodedcommand", "invoke-expression", "iex ", "iex(", "wscript.shell",
        "createobject", "downloadstring", "downloadfile", "powershell",
        "hidden", "bypass", "reg add", "schtasks", "net user", "curl ", "bitsadmin"
    };

    std::vector<std::string> matched;
    for (const auto& token : suspiciousTokens) {
        if (content.find(token) != std::string::npos) {
            matched.push_back(token);
        }
    }

    Finding f;
    f.filePath = scriptPath.wstring();
    f.fileName = scriptPath.filename().wstring();
    f.category = "Исполняемый скрипт";

    if (!matched.empty()) {
        f.description = "В скрипте обнаружены потенциально вредоносные конструкции (" + matched[0] + ")";
        f.risk = RiskLevel::High;
        f.score = 60;
    } else {
        f.description = "Обнаружен сценарий (" + wideToUtf8(scriptPath.extension().wstring()) + ") на съёмном носителе";
        f.risk = RiskLevel::Medium;
        f.score = 30;
    }
    findings.push_back(std::move(f));
}

ScanReport DriveScanner::scanDrive(const std::wstring& rootPath,
                                   const std::wstring& driveLabel,
                                   ProgressCallback onProgress) {
    ComInitGuard comGuard;
    auto startTime = std::chrono::steady_clock::now();

    ScanReport report;
    report.drivePath = rootPath;
    report.driveLabel = driveLabel;
    report.scanTimestamp = QDateTime::currentDateTime().toString("dd.MM.yyyy HH:mm:ss").toStdString();

    fs::path root(rootPath);
    std::error_code ec;
    auto opts = fs::directory_options::skip_permission_denied;

    for (fs::recursive_directory_iterator it(root, opts, ec);
         it != fs::recursive_directory_iterator();
         it.increment(ec)) {
        if (ec) {
            ec.clear();
            continue;
        }

        const fs::path currentPath = it->path();
        const std::wstring wName = currentPath.filename().wstring();

        // Исключаем легитимные служебные каталоги Windows
        if (wName == L"System Volume Information" || wName == L"$RECYCLE.BIN" || wName == L"$Recycle.Bin") {
            it.disable_recursion_pending();
            continue;
        }

        DWORD attrs = GetFileAttributesW(currentPath.c_str());
        bool isHiddenOrSys = (attrs != INVALID_FILE_ATTRIBUTES) &&
                             ((attrs & FILE_ATTRIBUTE_HIDDEN) || (attrs & FILE_ATTRIBUTE_SYSTEM));

        bool isDir = it->is_directory(ec);
        if (isDir) {
            report.totalDirsScanned++;
            if (isHiddenOrSys) {
                Finding f;
                f.filePath = currentPath.wstring();
                f.fileName = wName;
                f.category = "Скрытая директория";
                f.description = "Папка имеет атрибут «Скрытый» или «Системный»";
                f.isHidden = true;
                f.risk = RiskLevel::Medium;
                f.score = 20;
                report.findings.push_back(std::move(f));
            }
            continue;
        }

        if (!it->is_regular_file(ec)) continue;

        report.totalFilesScanned++;
        if (onProgress && (report.totalFilesScanned % 25 == 0)) {
            onProgress(report.totalFilesScanned, currentPath.wstring());
        }

        uint64_t fSize = it->file_size(ec);
        if (ec) {
            fSize = 0;
            ec.clear();
        }

        size_t findingsBeforeFile = report.findings.size();

        if (isHiddenOrSys) {
            Finding f;
            f.filePath = currentPath.wstring();
            f.fileName = wName;
            f.category = "Скрытый файл";
            f.description = "Файл имеет атрибут «Скрытый» или «Системный»";
            f.isHidden = true;
            f.risk = RiskLevel::Low;
            f.score = 10;
            report.findings.push_back(std::move(f));
        }

        std::string lowerName = toLowerAscii(wideToUtf8(wName));
        std::string ext = toLowerAscii(wideToUtf8(currentPath.extension().wstring()));

        // 1. Проверка autorun.inf
        if (lowerName == "autorun.inf") {
            inspectAutorunInf(currentPath, root, report.findings);
        }

        // 2. Проверка двойного расширения и RLO-спуфинга
        std::string extReason;
        if (checkSuspiciousExtension(currentPath, extReason)) {
            Finding f;
            f.filePath = currentPath.wstring();
            f.fileName = wName;
            f.category = "Двойное расширение / Спуфинг";
            f.description = extReason;
            f.risk = RiskLevel::High;
            f.score = 70;
            report.findings.push_back(std::move(f));
        }

        // 3. Проверка исполняемых PE-файлов (MZ)
        bool isPE = isPEExecutable(currentPath);
        if (isPE) {
            if (ext != ".exe" && ext != ".dll" && ext != ".scr" && ext != ".sys" && ext != ".msi") {
                Finding f;
                f.filePath = currentPath.wstring();
                f.fileName = wName;
                f.category = "Подмена типа файла";
                f.description = "Файл имеет расширение «" + ext + "», но содержит заголовок исполняемого PE-файла (MZ)";
                f.risk = RiskLevel::High;
                f.score = 80;
                report.findings.push_back(std::move(f));
            } else {
                std::string iconHint;
                if (hasDisguisedOfficeIcon(currentPath, iconHint)) {
                    Finding f;
                    f.filePath = currentPath.wstring();
                    f.fileName = wName;
                    f.category = "Маскировка иконки";
                    f.description = iconHint;
                    f.risk = RiskLevel::High;
                    f.score = 80;
                    report.findings.push_back(std::move(f));
                } else if (isHiddenOrSys || currentPath.parent_path() == root) {
                    Finding f;
                    f.filePath = currentPath.wstring();
                    f.fileName = wName;
                    f.category = "Подозрительный .exe";
                    f.description = isHiddenOrSys
                                        ? "Исполняемый файл находится в скрытой области"
                                        : "Исполняемый файл расположен в корне съёмного носителя";
                    f.risk = RiskLevel::Medium;
                    f.score = 30;
                    report.findings.push_back(std::move(f));
                }
            }
        }

        // 4. Проверка ярлыков .lnk
        if (ext == ".lnk") {
            inspectShortcutLnk(currentPath, report.findings);
        }

        // 5. Проверка скриптов
        if (ext == ".ps1" || ext == ".vbs" || ext == ".vbe" || ext == ".js" ||
            ext == ".jse" || ext == ".bat" || ext == ".cmd" || ext == ".hta" || ext == ".wsf") {
            inspectScriptContent(currentPath, report.findings);
        }

        // 6. Проверка макросов в документах Office
        if (ext == ".doc" || ext == ".docm" || ext == ".docx" ||
            ext == ".xls" || ext == ".xlsm" || ext == ".xlsx" ||
            ext == ".ppt" || ext == ".pptm") {
            if (hasOfficeMacros(currentPath)) {
                Finding f;
                f.filePath = currentPath.wstring();
                f.fileName = wName;
                f.category = "Макросы Office";
                f.description = "В документе обнаружен встроенный исполняемый VBA-макрос";
                f.risk = RiskLevel::Medium;
                f.score = 45;
                report.findings.push_back(std::move(f));
            }
        }

        // Для всех находок по этому файлу проставляем размер и SHA-256
        if (report.findings.size() > findingsBeforeFile) {
            std::string sha = computeSha256(currentPath);
            for (size_t i = findingsBeforeFile; i < report.findings.size(); ++i) {
                report.findings[i].fileSize = fSize;
                report.findings[i].sha256 = sha;
                report.findings[i].isHidden = isHiddenOrSys;
            }
        }
    }

    int totalScore = 0;
    for (const auto& f : report.findings) {
        totalScore += f.score;
    }

    auto endTime = std::chrono::steady_clock::now();
    report.durationSeconds = std::chrono::duration<double>(endTime - startTime).count();
    report.totalRiskScore = totalScore;
    report.verdict = ScannerUtils::evaluateVerdict(totalScore, report.findings);

    return report;
}