# Woolang
#
cmake_minimum_required (VERSION 3.10)

project ("Woolang")

####################################################################################################

option(BUILD_SHARED_LIBS                "Build woo as shared lib." ON)

option(WO_BUILD_FOR_COVERAGE_TEST       "Build woo for code coverage test." OFF)
option(WO_BUILD_FOR_ASAN_TEST           "Build woo for code asan test." OFF)

option(WO_DISABLE_COMPILER              "Only keep the runtime, which helps to reduce the file size." OFF)
option(WO_MAKE_OUTPUT_IN_SAME_PATH      "Build woo lib and driver and output in same path." OFF)
option(WO_USE_WOORT_DIRECTLY            "Use the woort library directly, without going through woodyn." ON)
if (NOT WO_USE_WOORT_DIRECTLY)
    option(WO_USE_OS_DYLIB_LOADER       "Allow to use the system's dynamic library loading interfaces." ON)

    if (NOT WO_DISABLE_COMPILER)
        # The compiler generates code through IRv2, which woodyn does not export.
        message(FATAL_ERROR
            "The compiler needs WO_USE_WOORT_DIRECTLY=ON: woodyn does not export the IRv2 interface. "
            "Build the runtime alone with WO_DISABLE_COMPILER=ON.")
    endif()
endif()

####################################################################################################

if (WO_MAKE_OUTPUT_IN_SAME_PATH)
    set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/build")
    set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/build")
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/build")
    set(LIBRARY_OUTPUT_PATH "${CMAKE_CURRENT_SOURCE_DIR}/build")
endif()

if(APPLE)
    set(CMAKE_INSTALL_RPATH "@executable_path")
else()
    set(CMAKE_INSTALL_RPATH "$ORIGIN")
endif()
set(CMAKE_BUILD_WITH_INSTALL_RPATH ON)

add_library(woolang_options INTERFACE)
target_compile_features(woolang_options INTERFACE cxx_std_17)
target_include_directories(woolang_options INTERFACE "include")

if (WO_USE_WOORT_DIRECTLY)
    if (EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/3rd/woort/.git")
        # IRv2 is not in a WooRT release yet: the compiler is built against the
        # 3rd/woort checkout as it is. Sync it to the release branch again once
        # a release with woort_irv2.h is out.

        # message(STATUS "WooRT already exists, syncing to the latest release branch.")

        # execute_process(
        #     COMMAND git fetch origin +refs/heads/release:refs/remotes/origin/release
        #     COMMAND git checkout -f -B release origin/release
        #     WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/3rd/woort
        #     RESULTS_VARIABLE WO_WOORT_SYNC_RESULTS)

        # if ("${WO_WOORT_SYNC_RESULTS}" STREQUAL "0;0")
            set(WO_CLONE_WOORT_RESULT 0)
        # else()
        #     set(WO_CLONE_WOORT_RESULT 1)
        # endif()
    else()
        message(STATUS "Fetching WooRT.")

        execute_process(
            COMMAND git clone --branch release --depth 1 https://git.cinogama.net/cinogamaproject/woort.git 
            WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/3rd
            RESULT_VARIABLE WO_CLONE_WOORT_RESULT)
    endif()

    execute_process(
        COMMAND git submodule update --init --recursive --force 
        WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}/3rd/woort
        RESULT_VARIABLE WO_CLONE_WOORT_SUBMODULE_RESULT)

    if ((WO_CLONE_WOORT_RESULT EQUAL 0) OR (WO_CLONE_WOORT_SUBMODULE_RESULT EQUAL 0))
        message(STATUS "WooRT is ready.")
    else()
        message(FATAL_ERROR 
            "Failed to fetch WooRT, please check the error message above.")
    endif()

    add_subdirectory("3rd/woort")
    target_include_directories(woolang_options 
        AFTER INTERFACE "3rd/woort/include")
else()
    target_include_directories(woolang_options 
        AFTER INTERFACE "3rd/woodyn/include/woort")
endif()

if (MSVC)
    target_compile_options(woolang_options INTERFACE "/utf-8")
    target_compile_definitions(woolang_options INTERFACE -D_CRT_SECURE_NO_WARNINGS)
else()
    target_compile_options(woolang_options INTERFACE -fno-exceptions)
endif ()

if(UNIX)
    if(WO_BUILD_FOR_COVERAGE_TEST)
        target_compile_options(woolang_options INTERFACE "-fprofile-arcs")
        target_compile_options(woolang_options INTERFACE "-ftest-coverage")
        target_link_options(woolang_options INTERFACE "-fprofile-arcs")
        target_link_options(woolang_options INTERFACE "-ftest-coverage")
    endif()
endif()
if (WO_BUILD_FOR_ASAN_TEST)
    if(MSVC)
        target_compile_options(woolang_options INTERFACE "/fsanitize=address")
        target_link_options(woolang_options INTERFACE "/fsanitize=address")
    else()
        target_compile_options(woolang_options INTERFACE "-fsanitize=address")
        target_link_options(woolang_options INTERFACE "-fsanitize=address")
    endif()
endif()

if (BUILD_SHARED_LIBS)
    target_compile_definitions(woolang_options INTERFACE -DWO_SHARED_LIB -DWOORT_SHARED_LIB)
else ()
    target_compile_definitions(woolang_options INTERFACE -DWO_STATIC_LIB -DWOORT_STATIC_LIB)
endif ()

add_subdirectory ("src")
add_subdirectory ("driver")
