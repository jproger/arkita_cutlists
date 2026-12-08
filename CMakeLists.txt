cmake_minimum_required(VERSION 3.24)
project(ArkitaCutlists LANGUAGES CXX)
if(MSVC AND CMAKE_CL_SHOWINCLUDES_PREFIX MATCHES "Remarque")
    # Correct CMake's CP437 decoding of the French MSVC include prefix.
    string(REPLACE "┬á" " " CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_CL_SHOWINCLUDES_PREFIX}")
    set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "${CMAKE_CL_SHOWINCLUDES_PREFIX}")
endif()

find_package(Qt6 6.12.0 EXACT REQUIRED COMPONENTS Widgets)
find_package(Qt6ZlibPrivate 6.12.0 EXACT QUIET)
if(TARGET Qt6::ZlibPrivate)
    set(cutlists_zlib Qt6::ZlibPrivate)
else()
    find_package(ZLIB REQUIRED)
    set(cutlists_zlib ZLIB::ZLIB)
endif()

add_library(CutlistsReport STATIC src/CutList.cpp src/WorkModel.cpp src/JsonInput.cpp src/Preview.cpp src/Export.cpp
    src/SheetLayout.cpp src/SheetPreview.cpp)
target_include_directories(CutlistsReport PUBLIC src)
target_link_libraries(CutlistsReport PUBLIC Qt6::Widgets PRIVATE ${cutlists_zlib})
target_compile_features(CutlistsReport PUBLIC cxx_std_20)

add_executable(ArkitaCutlists WIN32 src/Main.cpp)
target_link_libraries(ArkitaCutlists PRIVATE CutlistsReport ${cutlists_zlib})
target_compile_definitions(ArkitaCutlists PRIVATE CUTLISTS_ZLIB_PROVIDER="${cutlists_zlib}")
if(MSVC)
    foreach(target IN ITEMS CutlistsReport ArkitaCutlists)
        target_compile_options(${target} PRIVATE /utf-8 /W4 /permissive-)
    endforeach()
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(CutlistsIntegration tests/Integration.cpp)
    target_link_libraries(CutlistsIntegration PRIVATE CutlistsReport)
    if(MSVC)
        target_compile_options(CutlistsIntegration PRIVATE /utf-8)
    endif()
    add_dependencies(CutlistsIntegration ArkitaCutlists)
    add_test(NAME cutlists_exe COMMAND CutlistsIntegration "$<TARGET_FILE:ArkitaCutlists>"
        "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/cabinet.arkt")
    set_tests_properties(cutlists_exe PROPERTIES TIMEOUT 30
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
endif()
