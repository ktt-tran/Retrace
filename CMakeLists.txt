cmake_minimum_required(VERSION 3.21)
project(Veritas3D VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

option(VERITAS_BUILD_TESTS "Build unit tests" ON)
option(VERITAS_BUILD_APP "Build the Qt desktop application" ON)
option(VERITAS_REQUIRE_SQLCIPHER "Fail configuration if SQLCipher is not found" ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets OpenGL OpenGLWidgets Test)
find_package(assimp CONFIG REQUIRED)

# ---- SQLCipher (vcpkg: sqlcipher::sqlcipher, Linux: pkg-config sqlcipher) ----
find_package(sqlcipher CONFIG QUIET)
find_package(unofficial-sqlcipher CONFIG QUIET)
if(TARGET sqlcipher::sqlcipher)
    set(VERITAS_SQL_LIB sqlcipher::sqlcipher)
elseif(TARGET unofficial::sqlcipher::sqlcipher)
    set(VERITAS_SQL_LIB unofficial::sqlcipher::sqlcipher)
else()
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(SQLCIPHER IMPORTED_TARGET sqlcipher)
    endif()
    if(SQLCIPHER_FOUND)
        set(VERITAS_SQL_LIB PkgConfig::SQLCIPHER)
    elseif(VERITAS_REQUIRE_SQLCIPHER)
        message(FATAL_ERROR "SQLCipher not found. Install it (vcpkg install sqlcipher / apt install libsqlcipher-dev) "
                            "or configure with -DVERITAS_REQUIRE_SQLCIPHER=OFF for an UNENCRYPTED dev build.")
    else()
        message(WARNING "Building WITHOUT SQLCipher: case databases will NOT be encrypted.")
        find_package(SQLite3 REQUIRED)
        set(VERITAS_SQL_LIB SQLite::SQLite3)
        set(VERITAS_NO_SQLCIPHER ON)
    endif()
endif()

if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# ---- Engine library: everything except the Qt widgets ----
add_library(veritas_engine STATIC
    src/core/Math.h
    src/core/Uuid.h
    src/core/DatabaseManager.h        src/core/DatabaseManager.cpp
    src/core/CryptoVault.h            src/core/CryptoVault.cpp
    src/core/CaseManager.h            src/core/CaseManager.cpp
    src/core/IPCWorkerClient.h        src/core/IPCWorkerClient.cpp
    src/viewport/Mesh.h
    src/viewport/CollisionWorld.h     src/viewport/CollisionWorld.cpp
    src/viewport/SceneLoader.h        src/viewport/SceneLoader.cpp
    src/viewport/CameraController.h   src/viewport/CameraController.cpp
    src/viewport/LightingSystem.h     src/viewport/LightingSystem.cpp
    src/forensics/ScaleCalibrator.h   src/forensics/ScaleCalibrator.cpp
    src/forensics/EvidencePinTool.h   src/forensics/EvidencePinTool.cpp
    src/forensics/MeasurementTool.h   src/forensics/MeasurementTool.cpp
    src/forensics/TrajectoryTool.h    src/forensics/TrajectoryTool.cpp
    src/simulation/TimelineEngine.h   src/simulation/TimelineEngine.cpp
    src/simulation/ActorManager.h     src/simulation/ActorManager.cpp
    src/training/TrainingManager.h    src/training/TrainingManager.cpp
    src/simulation/AnimationSystem.h  src/simulation/AnimationSystem.cpp
    src/simulation/NavMeshRouter.h    src/simulation/NavMeshRouter.cpp
)
target_include_directories(veritas_engine PUBLIC src)
target_link_libraries(veritas_engine PUBLIC Qt6::Core Qt6::Gui ${VERITAS_SQL_LIB} assimp::assimp)
if(VERITAS_NO_SQLCIPHER)
    target_compile_definitions(veritas_engine PUBLIC VERITAS_NO_SQLCIPHER=1)
else()
    target_compile_definitions(veritas_engine PUBLIC SQLITE_HAS_CODEC=1)
endif()
target_compile_definitions(veritas_engine PUBLIC
    VERITAS_WORKER_DIR="${CMAKE_CURRENT_SOURCE_DIR}/worker")

if(VERITAS_BUILD_APP)
    qt_add_executable(Veritas3D WIN32
        src/main.cpp
        src/viewport/ViewportWidget.h     src/viewport/ViewportWidget.cpp
        src/ui/MainWindow.h               src/ui/MainWindow.cpp
        src/ui/EvidenceDock.h             src/ui/EvidenceDock.cpp
        src/ui/PropertiesDock.h           src/ui/PropertiesDock.cpp
        src/ui/TimelineDock.h             src/ui/TimelineDock.cpp
        src/ui/TrainingDock.h             src/ui/TrainingDock.cpp
        src/ui/ReconstructionDialog.h     src/ui/ReconstructionDialog.cpp
        src/ui/ReportExporter.h           src/ui/ReportExporter.cpp
        src/ui/CaseDialogs.h              src/ui/CaseDialogs.cpp
    )
    target_link_libraries(Veritas3D PRIVATE veritas_engine Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets)
    # Ship the Python worker next to the executable (IPCWorkerClient looks there first).
    add_custom_command(TARGET Veritas3D POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/worker $<TARGET_FILE_DIR:Veritas3D>/worker)
    install(TARGETS Veritas3D RUNTIME DESTINATION .)
    install(DIRECTORY worker/ DESTINATION worker PATTERN "__pycache__" EXCLUDE PATTERN "tests" EXCLUDE)
    if(WIN32)
        install(FILES $<TARGET_RUNTIME_DLLS:Veritas3D> DESTINATION .)
        # Bundle Qt DLLs/plugins into the install tree: cmake --install build --prefix dist
        find_program(WINDEPLOYQT windeployqt HINTS ${Qt6_DIR}/../../../bin ${Qt6_DIR}/../../../tools/Qt6/bin)
        if(WINDEPLOYQT)
            install(CODE "execute_process(COMMAND \"${WINDEPLOYQT}\" --no-translations \"\${CMAKE_INSTALL_PREFIX}/Veritas3D.exe\")")
        endif()
    endif()
endif()

if(VERITAS_BUILD_TESTS)
    enable_testing()
    foreach(t test_core test_forensics test_simulation test_training)
        add_executable(${t} tests/${t}.cpp)
        target_link_libraries(${t} PRIVATE veritas_engine Qt6::Test)
        add_test(NAME ${t} COMMAND ${t})
    endforeach()
    if(VERITAS_BUILD_APP)
        add_executable(test_report tests/test_report.cpp src/ui/ReportExporter.cpp)
        target_link_libraries(test_report PRIVATE veritas_engine Qt6::Widgets Qt6::Test)
        add_test(NAME test_report COMMAND test_report)
        set_tests_properties(test_report PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
        # GUI smoke test (needs a display; on Linux CI run ctest under xvfb-run).
        add_executable(test_ui tests/test_ui.cpp
            src/viewport/ViewportWidget.cpp src/ui/MainWindow.cpp src/ui/EvidenceDock.cpp src/ui/PropertiesDock.cpp
            src/ui/TimelineDock.cpp src/ui/TrainingDock.cpp src/ui/ReconstructionDialog.cpp src/ui/ReportExporter.cpp src/ui/CaseDialogs.cpp)
        target_link_libraries(test_ui PRIVATE veritas_engine Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Test)
        add_test(NAME test_ui COMMAND test_ui)
    endif()
endif()
