cmake_minimum_required(VERSION 3.21)
project(LocalMapEnhanced VERSION 1.3.0 LANGUAGES CXX)

if(DEFINED ENV{SKYRIM_FOLDER} AND IS_DIRECTORY "$ENV{SKYRIM_FOLDER}/Data")
    set(OUTPUT_FOLDER "$ENV{SKYRIM_FOLDER}/Data")
endif()
if(DEFINED ENV{SKYRIM_MODS_FOLDER} AND IS_DIRECTORY "$ENV{SKYRIM_MODS_FOLDER}")
    set(OUTPUT_FOLDER "$ENV{SKYRIM_MODS_FOLDER}/${PROJECT_NAME}")
endif()

if(DEFINED ENV{CommonLibSSEPath})
    file(TO_CMAKE_PATH "$ENV{CommonLibSSEPath}" CLIB_SOURCE_DIR)
elseif(IS_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibSSE-NG")
    set(CLIB_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/extern/CommonLibSSE-NG")
elseif(IS_DIRECTORY "F:/Modding/SkyrimDev/CommonLibSSE-NG")
    set(CLIB_SOURCE_DIR "F:/Modding/SkyrimDev/CommonLibSSE-NG")
endif()

if(NOT CLIB_SOURCE_DIR OR NOT EXISTS "${CLIB_SOURCE_DIR}/cmake/CommonLibSSE.cmake")
    message(FATAL_ERROR
        "CommonLibSSE-NG 7.x checkout not found. Set the CommonLibSSEPath environment "
        "variable, or place a checkout at extern/CommonLibSSE-NG.")
endif()

message(STATUS "CommonLibSSE-NG: ${CLIB_SOURCE_DIR}")

set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_SE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_AE ON CACHE BOOL "" FORCE)
set(ENABLE_SKYRIM_VR OFF CACHE BOOL "" FORCE)

add_subdirectory("${CLIB_SOURCE_DIR}" CommonLibSSE-NG)
include("${CLIB_SOURCE_DIR}/cmake/CommonLibSSE.cmake")

find_package(PolyHook_2 CONFIG REQUIRED)

add_commonlibsse_plugin(${PROJECT_NAME} MINIMUM_SKSE_VERSION 0.0.0 SOURCES
    src/plugin.cpp
    src/Settings.cpp
    src/RenderTargetUpscaler.cpp
    src/LocalMapLookShader.cpp
    src/LocalMapLayout.cpp
    src/LocalMapRefreshHook.cpp
    src/LocalMapSmoothing.cpp
    src/LocalizationManager.cpp
    src/InputHook.cpp
    src/ImGui/Renderer.cpp
    src/ImGui/SettingsMenu.cpp
)

target_compile_features(${PROJECT_NAME} PRIVATE cxx_std_23)
target_precompile_headers(${PROJECT_NAME} PRIVATE src/PCH.h)

target_compile_options(${PROJECT_NAME} PRIVATE /Zi)
target_link_options(${PROJECT_NAME} PRIVATE /DEBUG /OPT:REF /OPT:ICF)
target_include_directories(${PROJECT_NAME} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_link_libraries(${PROJECT_NAME} PRIVATE PolyHook_2::PolyHook_2)
target_compile_definitions(${PROJECT_NAME} PRIVATE _SILENCE_STDEXT_ARR_ITERS_DEPRECATION_WARNING)

find_package(Git QUIET)
set(LME_BUILDINFO_DIR "${CMAKE_CURRENT_BINARY_DIR}/buildinfo")
add_custom_target(${PROJECT_NAME}_BuildInfo
    COMMAND "${CMAKE_COMMAND}"
        "-DSRC=${CMAKE_CURRENT_SOURCE_DIR}"
        "-DOUT=${LME_BUILDINFO_DIR}"
        "-DGIT=${GIT_EXECUTABLE}"
        "-DPROJECT_NAME=${PROJECT_NAME}"
        "-DPROJECT_VERSION=${PROJECT_VERSION}"
        "-DPROJECT_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}"
        "-DPROJECT_VERSION_MINOR=${PROJECT_VERSION_MINOR}"
        "-DPROJECT_VERSION_PATCH=${PROJECT_VERSION_PATCH}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/BuildInfo.cmake"
    BYPRODUCTS "${LME_BUILDINFO_DIR}/version.rc" "${LME_BUILDINFO_DIR}/include/BuildInfo.h"
    VERBATIM)
add_dependencies(${PROJECT_NAME} ${PROJECT_NAME}_BuildInfo)
target_sources(${PROJECT_NAME} PRIVATE "${LME_BUILDINFO_DIR}/version.rc")
target_include_directories(${PROJECT_NAME} PRIVATE "${LME_BUILDINFO_DIR}/include")

if(DEFINED OUTPUT_FOLDER)
    set(DLL_FOLDER "${OUTPUT_FOLDER}/SKSE/Plugins")
    message(STATUS "SKSE plugin output folder: ${DLL_FOLDER}")
    add_custom_command(
        TARGET "${PROJECT_NAME}"
        POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${DLL_FOLDER}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:${PROJECT_NAME}>" "${DLL_FOLDER}/$<TARGET_FILE_NAME:${PROJECT_NAME}>"
        VERBATIM
    )
    if(CMAKE_BUILD_TYPE STREQUAL "Debug")
        add_custom_command(
            TARGET "${PROJECT_NAME}"
            POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_PDB_FILE:${PROJECT_NAME}>" "${DLL_FOLDER}/$<TARGET_PDB_FILE_NAME:${PROJECT_NAME}>"
            VERBATIM
        )
    endif()
endif()

set(PDB_ARCHIVE "${CMAKE_SOURCE_DIR}/pdb-archive/${PROJECT_VERSION}")
add_custom_command(
    TARGET "${PROJECT_NAME}"
    POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${PDB_ARCHIVE}"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_PDB_FILE:${PROJECT_NAME}>" "${PDB_ARCHIVE}/$<TARGET_PDB_FILE_NAME:${PROJECT_NAME}>"
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:${PROJECT_NAME}>" "${PDB_ARCHIVE}/$<TARGET_FILE_NAME:${PROJECT_NAME}>"
    VERBATIM
)
