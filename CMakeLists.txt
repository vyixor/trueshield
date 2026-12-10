cmake_minimum_required(VERSION 3.16)
project(TrueShield LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)   # auto-runs Qt's meta-object compiler for Q_OBJECT classes
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS  Widgets Network Core Gui LinguistTools)

set(TS_FILES
    translations/trueshield_fr.ts
    translations/trueshield_es.ts
)

# add WIN32 next to tueshield in the add_executable function here in production to hide console, remove it in development to show console for debugging
add_executable(trueshield WIN32
    main.cpp
    mainwindow.cpp
    mainwindow.h
    scangauge.cpp
    scangauge.h
    scanworker.cpp
    scanworker.h
    quarantinemanager.cpp
    quarantinemanager.h
    clickablecard.h
    startupmanager.cpp
    startupmanager.h
    startupmanagerdialog.cpp
    startupmanagerdialog.h
    drivediagnosticsdialog.cpp
    drivediagnosticsdialog.h
    systemrepair.cpp
    systemrepair.h
    systemrepairdialog.cpp
    systemrepairdialog.h
    spinnerwidget.cpp
    spinnerwidget.h
    chkdskworker.cpp
    chkdskworker.h
    chkdskdialog.cpp
    chkdskdialog.h
    ntfsundelete.cpp
    ntfsundelete.h
    ntfsundeleteworker.cpp
    ntfsundeleteworker.h
    photorecworker.cpp
    photorecworker.h
    driverecoverydialog.cpp
    driverecoverydialog.h
    driverbackupandinstalldialog.h driverbackupandinstalldialog.cpp
    junkcleanerdialog.h junkcleanerdialog.cpp
    drivetoast.h drivetoast.cpp
    threatwindow.h threatwindow.cpp
    UiIPC.h UiIPC.cpp
    taskdialog.cpp taskdialog.h
    app.rc
    TrueShield.ico
    langsettings.h
    resources.qrc
)

qt_add_translations(trueshield
    TS_FILES ${TS_FILES}
)

# Define the static library
add_library(ScanWorkerLib STATIC
    scanworker.cpp
    scanworker.h
    quarantinemanager.cpp
    quarantinemanager.h
)

add_subdirectory(TrueShield_Service)

# Link common dependencies for all platforms
target_link_libraries(trueshield PRIVATE
    Qt6::Widgets Qt6::Network
)

# CRITICAL FIX: Link Qt6::Core so it gets QObject, QProcess, etc.
target_link_libraries(ScanWorkerLib PUBLIC
    Qt6::Core Qt6::Network
)

# Export include directories so the Service can see scanworker.h
target_include_directories(ScanWorkerLib PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}
)

# Add Windows-specific system libraries
if(WIN32)
    target_link_libraries(trueshield PRIVATE
        shell32
    )
endif()

# Copy the stylesheet next to the built binary so the dev fallback
# path in mainwindow.cpp (QFile "style.qss") finds it.
add_custom_command(TARGET trueshield POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy
        ${CMAKE_SOURCE_DIR}/style.qss
        $<TARGET_FILE_DIR:trueshield>/style.qss
)