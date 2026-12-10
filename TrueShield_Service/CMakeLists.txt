find_package(Qt6 REQUIRED COMPONENTS Core)

set(PROJECT_SOURCES
    main.cpp
    filemonitor.cpp
    filemonitor.h
    tempmonitor.cpp
    tempmonitor.h
    registrymonitor.cpp
    registrymonitor.h
    scanqueuemanager.cpp
    scanqueuemanager.h
    drivemonitor.cpp
    drivemonitor.h
    ServiceIPC.cpp
    ServiceIPC.h
    tssvc.rc
)

# Notice there is NO 'WIN32' flag here right now. 
# This leaves the console window visible temporarily so you can see your qDebug() alerts while testing add it in production!
add_executable(tssvc WIN32 ${PROJECT_SOURCES})

target_link_libraries(tssvc PRIVATE advapi32
    Qt6::Core Qt6::Network ScanWorkerLib
)