cmake_minimum_required(VERSION 3.21)
project(hoard VERSION 0.7.4 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Sql Concurrent LinguistTools)
qt_standard_project_setup()

# Everything but main(): the tests link the same code. OBJECT, not STATIC:
# from a static library the linker would drop the embedded schema.sql,
# which nothing references by symbol.
add_library(hoard_core OBJECT
    app/src/Pin.h
    app/src/Ranker.h
    app/src/Ranker.cpp
    app/src/PinStore.h
    app/src/PinStore.cpp
    app/src/MasonryView.h
    app/src/MasonryView.cpp
    app/src/MainWindow.h
    app/src/MainWindow.cpp
    app/src/Library.h
    app/src/Library.cpp
    app/src/Dialogs.h
    app/src/Dialogs.cpp
    app/resources.qrc
)
target_include_directories(hoard_core PUBLIC app/src)
# English is the source language; the rest is translated, compiled by
# lrelease and built in under :/i18n. `cmake --build build -t update_translations`
# refreshes the .ts files from the code - but rewrites every line of them;
# they are formatted by hand.
qt_add_translations(hoard_core
    TS_FILES app/translations/hoard_pl.ts app/translations/hoard_de.ts app/translations/hoard_da.ts
             app/translations/hoard_ru.ts
    PLURALS_TS_FILE app/translations/hoard_en.ts
    RESOURCE_PREFIX /i18n
    LUPDATE_OPTIONS -no-obsolete)
target_link_libraries(hoard_core PUBLIC Qt6::Widgets Qt6::Sql Qt6::Concurrent)
# Run from the build folder, HOARD finds the Python half in the source tree;
# an installed one has its own, and needs no path of the build machine.
option(HOARD_SOURCE_ML "Look for the Python half in this source tree" ON)
target_compile_definitions(hoard_core PUBLIC
    HOARD_ML_DIR="$<$<BOOL:${HOARD_SOURCE_ML}>:${CMAKE_CURRENT_SOURCE_DIR}/ml>"
    HOARD_VERSION="${PROJECT_VERSION}")

add_executable(hoard app/src/main.cpp)
target_link_libraries(hoard PRIVATE hoard_core)

# Installed as GNOME expects it, under the app ID. The Python half goes to
# <prefix>/share/hoard, where the binary looks for it before the source tree.
include(GNUInstallDirs)
set(HOARD_APP_ID io.github.re_v0.Hoard)
install(TARGETS hoard RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/${HOARD_APP_ID}.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/${HOARD_APP_ID}.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES data/icons/hicolor/scalable/apps/${HOARD_APP_ID}.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES data/icons/hicolor/symbolic/apps/${HOARD_APP_ID}-symbolic.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/symbolic/apps)
install(DIRECTORY ml/hoard_ml DESTINATION ${CMAKE_INSTALL_DATADIR}/hoard/ml
        PATTERN "__pycache__" EXCLUDE)
install(FILES schema.sql sources.json DESTINATION ${CMAKE_INSTALL_DATADIR}/hoard)
install(FILES LICENSE NOTICE.md DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/hoard)
install(DIRECTORY LICENSES DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/hoard)

include(CTest)
if(BUILD_TESTING)
    add_executable(hoard_tests app/tests/test_app.cpp)
    target_link_libraries(hoard_tests PRIVATE hoard_core)
    add_test(NAME app COMMAND hoard_tests)
    set_tests_properties(app PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;HOARD_ML_DIR=${CMAKE_CURRENT_SOURCE_DIR}/ml")

    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME ml COMMAND ${Python3_EXECUTABLE} -I -m unittest discover -s tests
                 WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/ml)
    endif()
endif()
