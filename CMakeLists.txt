cmake_minimum_required(VERSION 3.21)
project(p407 VERSION 0.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

find_package(Qt6 6.10 REQUIRED COMPONENTS Core Gui Quick QuickControls2 Test)
qt_standard_project_setup(REQUIRES 6.10)
if(QT_KNOWN_POLICY_QTP0004)
    qt_policy(SET QTP0004 NEW)
endif()

# Jezgra bez sučelja: dekoder, ISO-TP i radne niti.
qt_add_library(p407core STATIC
    src/decoder.h src/decoder.cpp
    src/kwplink.h src/kwplink.cpp
    src/diagworker.h src/diagworker.cpp
    src/broadcastlistener.h src/broadcastlistener.cpp
    src/detector.h src/detector.cpp
    src/faulthistory.h src/faulthistory.cpp
    src/carfile.h src/carfile.cpp
)
target_include_directories(p407core PUBLIC src)
target_link_libraries(p407core PUBLIC Qt6::Core)
target_compile_options(p407core PRIVATE -Wall -Wextra)

qt_add_executable(p407
    src/main.cpp
    src/caninterfaces.h src/caninterfaces.cpp
)
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(p407
    URI P407
    VERSION 1.0
    SOURCES
        src/backend.h src/backend.cpp
        src/models.h src/models.cpp
        src/history.h src/history.cpp
        src/timechart.h src/timechart.cpp
    QML_FILES
        qml/Theme.qml
        qml/Main.qml
        qml/ConnectBar.qml
        qml/ConnectHelp.qml
        qml/OverviewPage.qml
        qml/ParametersPage.qml
        qml/ChangesPage.qml
        qml/EcusPage.qml
        qml/FaultCard.qml
        qml/ParameterList.qml
        qml/ChartList.qml
)
qt_add_resources(p407 "data" PREFIX "/" FILES
    data/bsi_params.json data/live_params.json data/dtc_names.json data/prijevod_hr.json
    data/ecus.json data/ecu_zones.json data/can_is.json)
target_include_directories(p407 PRIVATE src)
target_compile_options(p407 PRIVATE -Wall -Wextra)
target_link_libraries(p407 PRIVATE p407core Qt6::Gui Qt6::Quick Qt6::QuickControls2)
install(TARGETS p407 RUNTIME DESTINATION bin)

enable_testing()
qt_add_executable(tst_core tests/tst_core.cpp)
target_link_libraries(tst_core PRIVATE p407core Qt6::Test)
target_compile_definitions(tst_core PRIVATE
    DATA_DIR="${CMAKE_SOURCE_DIR}/data" FIXTURES="${CMAKE_SOURCE_DIR}/tests/fixtures")
add_test(NAME core COMMAND tst_core)

# Svaki scenarij dobiva svoj izolirani vcan0, pa smiju ići paralelno (ctest -j).
qt_add_executable(tst_vcan tests/tst_vcan.cpp)
target_link_libraries(tst_vcan PRIVATE p407core Qt6::Test)
target_compile_definitions(tst_vcan PRIVATE DATA_DIR="${CMAKE_SOURCE_DIR}/data")
foreach(scenario bsiSession lateAndPendingReplies bsiReconnects stopDoesNotWaitForTimeout engineOnlyWhileStationary
         bsiStopsWhenMoving scansEcus watchesCabinEcu watchesUnknownSoftware watchEndsWhenMoving
         clearsFaults refusesToClear detectsPairs)
    add_test(NAME vcan.${scenario}
        COMMAND ${CMAKE_SOURCE_DIR}/tests/with_vcan.sh $<TARGET_FILE:tst_vcan> ${scenario})
    set_tests_properties(vcan.${scenario} PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 40)
endforeach()
