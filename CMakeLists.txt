cmake_minimum_required(VERSION 3.21)
project(pinfeed VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 REQUIRED COMPONENTS Widgets Sql Concurrent)
qt_standard_project_setup()

# Everything but main(): the tests link the same code. OBJECT, not STATIC:
# from a static library the linker would drop the embedded schema.sql,
# which nothing references by symbol.
add_library(pinfeed_core OBJECT
    app/src/Pin.h
    app/src/Ranker.h
    app/src/Ranker.cpp
    app/src/PinStore.h
    app/src/PinStore.cpp
    app/src/MasonryView.h
    app/src/MasonryView.cpp
    app/src/MainWindow.h
    app/src/MainWindow.cpp
    app/resources.qrc
)
target_include_directories(pinfeed_core PUBLIC app/src)
target_link_libraries(pinfeed_core PUBLIC Qt6::Widgets Qt6::Sql Qt6::Concurrent)
# A prototype runs the Python half straight from the source tree.
target_compile_definitions(pinfeed_core PUBLIC
    PINFEED_ML_DIR="${CMAKE_CURRENT_SOURCE_DIR}/ml"
    PINFEED_VERSION="${PROJECT_VERSION}")

add_executable(pinfeed app/src/main.cpp)
target_link_libraries(pinfeed PRIVATE pinfeed_core)

include(CTest)
if(BUILD_TESTING)
    add_executable(pinfeed_tests app/tests/test_app.cpp)
    target_link_libraries(pinfeed_tests PRIVATE pinfeed_core)
    add_test(NAME app COMMAND pinfeed_tests)
    set_tests_properties(app PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    find_package(Python3 COMPONENTS Interpreter)
    if(Python3_FOUND)
        add_test(NAME ml COMMAND ${Python3_EXECUTABLE} -I -m unittest discover -s tests
                 WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/ml)
    endif()
endif()
