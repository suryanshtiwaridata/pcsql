cmake_minimum_required(VERSION 3.15)
project(pcsql LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# ── Fetch pybind11 ──────────────────────────────────────────────────────────
include(FetchContent)

FetchContent_Declare(
    pybind11
    GIT_REPOSITORY https://github.com/pybind/pybind11.git
    GIT_TAG        v2.12.0
)
FetchContent_MakeAvailable(pybind11)

# ── Fetch nlohmann/json ─────────────────────────────────────────────────────
FetchContent_Declare(
    json
    GIT_REPOSITORY https://github.com/nlohmann/json.git
    GIT_TAG        v3.11.3
)
FetchContent_MakeAvailable(json)

# ── Sources ─────────────────────────────────────────────────────────────────
set(PCSQL_SOURCES
    src/cpp/bindings.cpp
)

# ── pybind11 module ─────────────────────────────────────────────────────────
pybind11_add_module(_pcsql ${PCSQL_SOURCES})

target_include_directories(_pcsql PRIVATE
    ${CMAKE_SOURCE_DIR}/src/cpp
)

target_link_libraries(_pcsql PRIVATE
    nlohmann_json::nlohmann_json
)

# ── Install into the Python package ─────────────────────────────────────────
install(TARGETS _pcsql DESTINATION pcsql)
