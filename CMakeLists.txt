cmake_minimum_required(VERSION 3.16)
project(FreeWillsAllusion VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_AUTOUIC ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(QT NAMES Qt6 Qt5 REQUIRED COMPONENTS Widgets Concurrent)
find_package(Qt${QT_VERSION_MAJOR} REQUIRED COMPONENTS Widgets Concurrent)

set(PROJECT_SOURCES
    main.cpp
    mainwindow.h
    mainwindow.cpp
    DriveScanner.h
    DriveScanner.cpp
    ReportExporter.h
    ReportExporter.cpp
    ScannerTypes.h
    scannertypes.cpp
)

if(${QT_VERSION_MAJOR} GREATER_EQUAL 6)
    qt_add_executable(FreeWillsAllusion
        MANUAL_FINALIZATION
        ${PROJECT_SOURCES}
        LoadingScreens.h LoadingScreens.cpp
        app_icon.rc
    )
    qt_add_resources(FreeWillsAllusion "app_resources"
        PREFIX "/"
        FILES
            icon.png
    )
else()
    add_executable(FreeWillsAllusion
        ${PROJECT_SOURCES}
    )
endif()

# Скрываем фоновое консольное окно в Windows
set_target_properties(FreeWillsAllusion PROPERTIES WIN32_EXECUTABLE TRUE)

target_compile_definitions(FreeWillsAllusion PRIVATE UNICODE _UNICODE)

target_link_libraries(FreeWillsAllusion PRIVATE
    Qt${QT_VERSION_MAJOR}::Widgets
    Qt${QT_VERSION_MAJOR}::Concurrent
    ole32
    uuid
    shell32
    advapi32
)

if(QT_VERSION_MAJOR EQUAL 6)
    qt_finalize_executable(FreeWillsAllusion)
endif()