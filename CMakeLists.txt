cmake_minimum_required(VERSION 3.24)
project(ArkitaCutlists LANGUAGES CXX)
if(MSVC AND CMAKE_CL_SHOWINCLUDES_PREFIX MATCHES "Remarque")
    # Correct CMake's CP437 decoding of the French MSVC include prefix.
    string(REPLACE "┬á" " " CMAKE_CL_SHOWINCLUDES_PREFIX "${CMAKE_CL_SHOWINCLUDES_PREFIX}")
    set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "${CMAKE_CL_SHOWINCLUDES_PREFIX}")
endif()

set(ARKITA_SDK_DIR "" CACHE PATH "Directory containing arkita-extension-v1.h with inspect_model")
if(NOT EXISTS "${ARKITA_SDK_DIR}/arkita-extension-v1.h")
    message(FATAL_ERROR "Set ARKITA_SDK_DIR to the Arkita SDK header directory.")
endif()
find_package(Qt6 6.12 REQUIRED COMPONENTS Widgets)

add_library(ArkitaCutlists MODULE src/Extension.cpp src/CutList.cpp)
target_include_directories(ArkitaCutlists PRIVATE "${ARKITA_SDK_DIR}")
target_link_libraries(ArkitaCutlists PRIVATE Qt6::Widgets)
target_compile_features(ArkitaCutlists PRIVATE cxx_std_20)
if(MSVC)
    target_compile_options(ArkitaCutlists PRIVATE /utf-8 /W4 /permissive-)
endif()

set(ARKITA_HOST_APP "" CACHE PATH "Optional Arkita App source directory for integration tests")
set(ARKITA_HOST_BUILD "" CACHE PATH "Arkita Windows Release build containing NativeUnits, NativeGeometryMath and ArkitaManifold")
if(ARKITA_HOST_APP AND ARKITA_HOST_BUILD)
    enable_testing()
    find_package(Qt6 REQUIRED COMPONENTS Network OpenGL OpenGLWidgets)
    find_package(Qt6ZlibPrivate 6.12 REQUIRED)
    add_executable(CutlistsIntegration tests/Integration.cpp
        "${ARKITA_HOST_APP}/src/extensions/ExtensionManager.cpp"
        "${ARKITA_HOST_APP}/src/document/WorkOffsetGeometry.cpp"
        "${ARKITA_HOST_APP}/src/document/WorkCatalogueMigration.cpp"
        "${ARKITA_HOST_APP}/src/document/WorkSolidTools.cpp"
        "${ARKITA_HOST_APP}/src/document/WorkComponents.cpp"
        "${ARKITA_HOST_APP}/src/document/schema_engine/SchemaEngine.cpp"
        "${ARKITA_HOST_APP}/src/document/document_graph/DocumentGraph.cpp")
    file(GLOB arkita_schemas CONFIGURE_DEPENDS "${ARKITA_HOST_APP}/schemas/document/*.schema.json")
    qt_add_resources(CutlistsIntegration documentSchemas PREFIX "/archita/document-schemas"
        BASE "${ARKITA_HOST_APP}/schemas/document" FILES ${arkita_schemas})
    target_include_directories(CutlistsIntegration PRIVATE "${ARKITA_HOST_APP}/src"
        "${ARKITA_HOST_APP}/src/document/schema_engine/include"
        "${ARKITA_HOST_APP}/.tools/jsoncons-qt/include")
    target_include_directories(CutlistsIntegration SYSTEM PRIVATE "${ARKITA_HOST_APP}/.tools/boost"
        "${ARKITA_HOST_APP}/.tools/jsoncons/include"
        "${ARKITA_HOST_APP}/third_party/manifold/include"
        "${ARKITA_HOST_BUILD}/third_party/manifold/include")
    target_compile_features(CutlistsIntegration PRIVATE cxx_std_20)
    target_compile_definitions(CutlistsIntegration PRIVATE ARKITA_EXTENSION_TEST_FIXTURES)
    target_compile_options(CutlistsIntegration PRIVATE /utf-8 /bigobj)
    target_link_libraries(CutlistsIntegration PRIVATE Qt6::Widgets Qt6::Network Qt6::OpenGL Qt6::OpenGLWidgets
        Qt6::ZlibPrivate Crypt32 Wintrust
        "${ARKITA_HOST_BUILD}/NativeUnits.lib"
        "${ARKITA_HOST_BUILD}/NativeGeometryMath.lib"
        "${ARKITA_HOST_BUILD}/third_party/manifold/ArkitaManifold.lib")
    add_dependencies(CutlistsIntegration ArkitaCutlists)
    add_test(NAME cutlists_integration COMMAND CutlistsIntegration "$<TARGET_FILE:ArkitaCutlists>")
    set_tests_properties(cutlists_integration PROPERTIES
        TIMEOUT 40
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:Qt6::Core>")
endif()
