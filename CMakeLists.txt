cmake_minimum_required(VERSION 3.21)

project(
    minimidi
    VERSION 0.10.0
    DESCRIPTION "Standalone zero-dependency C++20 Standard MIDI File (SMF) wire library"
    LANGUAGES CXX
)

option(MINIMIDI_BUILD_TESTS "Build minimidi unit and malformed-SMF test suite" OFF)
option(MINIMIDI_BUILD_BENCHMARKS "Build minimidi throughput benchmarks" OFF)
option(MINIMIDI_INSTALL "Install minimidi headers and CMake package config" ${PROJECT_IS_TOP_LEVEL})

include(GNUInstallDirs)

add_library(minimidi INTERFACE)
add_library(minimidi::minimidi ALIAS minimidi)

target_compile_features(minimidi INTERFACE cxx_std_20)
target_include_directories(
    minimidi
    INTERFACE
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)

if(MINIMIDI_INSTALL)
    include(CMakePackageConfigHelpers)

    install(
        DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/include/minimidi"
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}"
    )

    install(
        TARGETS minimidi
        EXPORT minimidiTargets
    )

    install(
        EXPORT minimidiTargets
        FILE minimidiTargets.cmake
        NAMESPACE minimidi::
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/minimidi"
    )

    configure_package_config_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/minimidiConfig.cmake.in"
        "${CMAKE_CURRENT_BINARY_DIR}/minimidiConfig.cmake"
        INSTALL_DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/minimidi"
        NO_SET_AND_CHECK_MACRO
        NO_CHECK_REQUIRED_COMPONENTS_MACRO
    )

    write_basic_package_version_file(
        "${CMAKE_CURRENT_BINARY_DIR}/minimidiConfigVersion.cmake"
        VERSION ${PROJECT_VERSION}
        COMPATIBILITY SameMinorVersion
        ARCH_INDEPENDENT
    )

    install(
        FILES
            "${CMAKE_CURRENT_BINARY_DIR}/minimidiConfig.cmake"
            "${CMAKE_CURRENT_BINARY_DIR}/minimidiConfigVersion.cmake"
        DESTINATION "${CMAKE_INSTALL_LIBDIR}/cmake/minimidi"
    )
endif()

if(MINIMIDI_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(MINIMIDI_BUILD_BENCHMARKS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bench/CMakeLists.txt")
    add_subdirectory(bench)
endif()
