cmake_minimum_required(VERSION 3.15)

file(STRINGS "${CMAKE_SOURCE_DIR}/VERSION" UNI_VERSION)
# VERSION may carry a SemVer pre-release/build suffix (e.g. 0.2.0-rc.1); strip it
# for project(), which only accepts a numeric major[.minor[.patch[.tweak]]].
string(REGEX REPLACE "[-+].*$" "" UNI_VERSION_NUMERIC "${UNI_VERSION}")
project(UNI VERSION ${UNI_VERSION_NUMERIC} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Build with TLS (uWS::SSLApp) by default. Turn OFF for plain HTTP when a host
# terminates TLS at its edge and proxies HTTP to the container (e.g. Render):
#   cmake --preset conan-release -DUNI_ENABLE_SSL=OFF
option(UNI_ENABLE_SSL "Build the server with TLS (uWS::SSLApp)" ON)

# Exclude dev-only content (e.g. mods/test) from the build. The Docker image
# configures this ON so test content never reaches production.
option(UNI_PROD_BUILD "Exclude dev-only content from the build" OFF)
if(UNI_PROD_BUILD)
    add_compile_definitions(UNI_PROD_BUILD)
endif()

# --- Contract code generation (hatchbed/asyncapi_gencpp) ---
# Fetches the generator at configure time, then runs it as a pre-build step.
# Source of truth: contract/asyncapi.yaml
# Output:          ${CMAKE_BINARY_DIR}/generated/ws/messages.h  (namespace ws::)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

include(FetchContent)
FetchContent_Declare(
    asyncapi_gencpp
    GIT_REPOSITORY https://github.com/hatchbed/asyncapi_gencpp.git
    GIT_TAG        fe77883cdc9a648ff95bb08a47c9decced393452
    GIT_SHALLOW    FALSE
)
# Populate only (no add_subdirectory), the package is ROS-specific and only
# the Python generator script is needed here. MakeAvailable would call
# add_subdirectory and pull in its ROS-specific CMake, so the single-argument
# FetchContent_Populate is intentional; CMP0169 OLD allows it without warnings.
if(POLICY CMP0169)
    cmake_policy(SET CMP0169 OLD)
endif()
FetchContent_GetProperties(asyncapi_gencpp)
if(NOT asyncapi_gencpp_POPULATED)
    FetchContent_Populate(asyncapi_gencpp)
endif()

set(WS_CONTRACT_YAML   "${CMAKE_SOURCE_DIR}/contract/asyncapi.yaml")
set(WS_GEN_SCRIPT      "${asyncapi_gencpp_SOURCE_DIR}/src/asyncapi_gencpp.py")
# The script writes: {outdir}/{prefix}/messages.h  (one .h per schema + master messages.h)
set(WS_MESSAGES_H      "${CMAKE_BINARY_DIR}/generated/ws/messages.h")

add_custom_command(
    OUTPUT  "${WS_MESSAGES_H}"
    COMMAND ${CMAKE_COMMAND} -E echo ""
    COMMAND ${CMAKE_COMMAND} -E echo "-- Generating WebSocket payload structs from asyncapi.yaml"
    COMMAND "${Python3_EXECUTABLE}" "${WS_GEN_SCRIPT}"
            "${WS_CONTRACT_YAML}" "ws" "${CMAKE_BINARY_DIR}/generated"
    DEPENDS "${WS_CONTRACT_YAML}" "${WS_GEN_SCRIPT}"
)
add_custom_target(gen_ws_messages DEPENDS "${WS_MESSAGES_H}")

# --- Validation constants (common/contract.hpp) ---
# Derives <common/contract.hpp> (namespace contract::) from the same AsyncAPI
# constraint schemas the frontend reads, so the backend's validation limits are
# never hand-maintained. Mirrors the ws-message generation above.
# Source of truth: contract/asyncapi.yaml
# Output:          ${CMAKE_BINARY_DIR}/generated/common/contract.hpp
set(CONTRACT_HPP_SCRIPT "${CMAKE_SOURCE_DIR}/scripts/generate_contract_hpp.py")
set(CONTRACT_HPP_OUT    "${CMAKE_BINARY_DIR}/generated/common/contract.hpp")
add_custom_command(
    OUTPUT  "${CONTRACT_HPP_OUT}"
    COMMAND ${CMAKE_COMMAND} -E echo ""
    COMMAND ${CMAKE_COMMAND} -E echo "-- Generating validation constants from asyncapi.yaml"
    COMMAND "${Python3_EXECUTABLE}" "${CONTRACT_HPP_SCRIPT}"
            "${WS_CONTRACT_YAML}" "${CONTRACT_HPP_OUT}"
    DEPENDS "${WS_CONTRACT_YAML}" "${CONTRACT_HPP_SCRIPT}"
)
add_custom_target(gen_contract_hpp DEPENDS "${CONTRACT_HPP_OUT}")

# --- WebSocket action constants (ws/actions.hpp) ---
# Derives <ws/actions.hpp> (namespace ws::) from the channel publish/subscribe
# lists in the AsyncAPI contract. Replaces the hand-maintained ClientAction
# struct and ServerAction enum that previously lived in include/common/ws.hpp.
# Source of truth: contract/asyncapi.yaml
# Output:          ${CMAKE_BINARY_DIR}/generated/ws/actions.hpp
set(WS_ACTIONS_HPP_SCRIPT "${CMAKE_SOURCE_DIR}/scripts/generate_ws_hpp.py")
set(WS_ACTIONS_HPP_OUT    "${CMAKE_BINARY_DIR}/generated/ws/actions.hpp")
add_custom_command(
    OUTPUT  "${WS_ACTIONS_HPP_OUT}"
    COMMAND ${CMAKE_COMMAND} -E echo ""
    COMMAND ${CMAKE_COMMAND} -E echo "-- Generating WebSocket action constants from asyncapi.yaml"
    COMMAND "${Python3_EXECUTABLE}" "${WS_ACTIONS_HPP_SCRIPT}"
            "${WS_CONTRACT_YAML}" "${WS_ACTIONS_HPP_OUT}"
    DEPENDS "${WS_CONTRACT_YAML}" "${WS_ACTIONS_HPP_SCRIPT}"
)
add_custom_target(gen_ws_actions_hpp DEPENDS "${WS_ACTIONS_HPP_OUT}")

# --- Localized email copy (common/email_copy.hpp) ---
# Derives <common/email_copy.hpp> (namespace email_copy::) from the
# 'email_*'-prefixed keys in the frontend's translated message bundles, so
# outbound transactional email never hand-duplicates UI copy.
# Source of truth: frontend/messages/<locale>.json
# Output:          ${CMAKE_BINARY_DIR}/generated/common/email_copy.hpp
set(EMAIL_COPY_HPP_SCRIPT  "${CMAKE_SOURCE_DIR}/scripts/generate_email_copy_hpp.py")
set(EMAIL_MESSAGES_DIR     "${CMAKE_SOURCE_DIR}/frontend/messages")
set(EMAIL_COPY_HPP_OUT     "${CMAKE_BINARY_DIR}/generated/common/email_copy.hpp")
file(GLOB EMAIL_MESSAGES_JSON CONFIGURE_DEPENDS "${EMAIL_MESSAGES_DIR}/*.json")
add_custom_command(
    OUTPUT  "${EMAIL_COPY_HPP_OUT}"
    COMMAND ${CMAKE_COMMAND} -E echo ""
    COMMAND ${CMAKE_COMMAND} -E echo "-- Generating localized email copy from frontend/messages"
    COMMAND "${Python3_EXECUTABLE}" "${EMAIL_COPY_HPP_SCRIPT}"
            "${EMAIL_MESSAGES_DIR}" "${EMAIL_COPY_HPP_OUT}"
    DEPENDS "${EMAIL_MESSAGES_JSON}" "${EMAIL_COPY_HPP_SCRIPT}"
)
add_custom_target(gen_email_copy_hpp DEPENDS "${EMAIL_COPY_HPP_OUT}")

add_library(uni_generated INTERFACE)
target_include_directories(uni_generated INTERFACE "${CMAKE_BINARY_DIR}/generated")
add_dependencies(uni_generated
    gen_ws_messages
    gen_contract_hpp
    gen_ws_actions_hpp
    gen_email_copy_hpp
)

find_package(Threads REQUIRED)
find_package(OpenSSL REQUIRED)
find_package(ZLIB REQUIRED)
find_package(libuv REQUIRED)
find_package(uwebsockets REQUIRED)
find_package(SQLite3 REQUIRED)
find_package(jwt-cpp REQUIRED)
find_package(nlohmann_json REQUIRED)
find_package(CURL REQUIRED)
find_package(glaze REQUIRED)

# --- Engine expression and schema libraries ---
file(GLOB UNI_EXPR_SOURCES CONFIGURE_DEPENDS "src/match/expr/*.cpp")
add_library(uni_expr STATIC ${UNI_EXPR_SOURCES})
target_include_directories(uni_expr PUBLIC include)
target_link_libraries(uni_expr PUBLIC nlohmann_json::nlohmann_json uni_generated)

file(GLOB UNI_CARDSCHEMA_SOURCES CONFIGURE_DEPENDS "src/match/cardschema/*.cpp")
add_library(uni_cardschema STATIC ${UNI_CARDSCHEMA_SOURCES})
target_include_directories(uni_cardschema PRIVATE include src)
target_link_libraries(uni_cardschema PUBLIC uni_expr nlohmann_json::nlohmann_json)

# --- Base library ---
# Persistence, hashing and the storage layer shared by the loader, the match
# engine and the app.
add_library(uni_base STATIC
    src/common/crypto_hash.cpp
    src/common/db_worker.cpp
    src/common/tick_metrics.cpp
    src/database.cpp
    src/workshop/bundle.cpp
    src/workshop/object_store.cpp
    src/workshop/workshop_store.cpp
)
target_include_directories(uni_base PUBLIC include PRIVATE src)
target_link_libraries(uni_base PUBLIC
    uni_generated
    Threads::Threads
    OpenSSL::Crypto
    SQLite::SQLite3
    nlohmann_json::nlohmann_json
)

# --- Shared content library ---
# The one loader the server and the mod tool run: mod_loader + semantic
# validator and their modload helpers. `uni_tests` and `uni_mods` link this
# target so `uni_mods verify` cannot drift from the server's scan.
file(GLOB UNI_MODLOAD_SOURCES CONFIGURE_DEPENDS "src/match/modload/*.cpp")
add_library(uni_modload STATIC ${UNI_MODLOAD_SOURCES} src/match/status_tokens.cpp)
target_include_directories(uni_modload PUBLIC include PRIVATE src)
target_link_libraries(uni_modload PUBLIC uni_base uni_cardschema nlohmann_json::nlohmann_json)

# --- Match library ---
# The engine, rules pipeline, session and view layer.
file(GLOB_RECURSE UNI_MATCH_SOURCES CONFIGURE_DEPENDS "src/match/*.cpp")
list(FILTER UNI_MATCH_SOURCES EXCLUDE REGEX "src/match/(expr|cardschema|modload)/")
list(FILTER UNI_MATCH_SOURCES EXCLUDE REGEX "src/match/status_tokens\\.cpp$")
add_library(uni_match STATIC ${UNI_MATCH_SOURCES})
target_include_directories(uni_match PUBLIC include PRIVATE src)
target_compile_definitions(uni_match PUBLIC UNI_ENABLE_SSL=$<BOOL:${UNI_ENABLE_SSL}>)
target_link_libraries(uni_match PUBLIC
    uni_modload
    nlohmann_json::nlohmann_json
    glaze::glaze
    uwebsockets::uwebsockets
    usockets::usockets
    OpenSSL::SSL
    OpenSSL::Crypto
    Threads::Threads
    ZLIB::ZLIB
)

# --- App library ---
# Controllers, services, transport and the remaining server code.
file(GLOB_RECURSE UNI_APP_SOURCES CONFIGURE_DEPENDS "src/*.cpp")
list(FILTER UNI_APP_SOURCES EXCLUDE REGEX "src/match/")
list(FILTER UNI_APP_SOURCES EXCLUDE REGEX "src/main\\.cpp$")
list(FILTER UNI_APP_SOURCES EXCLUDE REGEX "src/common/email_sender\\.cpp$")
list(FILTER UNI_APP_SOURCES EXCLUDE REGEX "src/common/(crypto_hash|db_worker|tick_metrics)\\.cpp$")
list(FILTER UNI_APP_SOURCES EXCLUDE REGEX "src/database\\.cpp$")
list(FILTER UNI_APP_SOURCES EXCLUDE REGEX "src/workshop/(bundle|object_store|workshop_store)\\.cpp$")
add_library(uni_app STATIC ${UNI_APP_SOURCES})
target_include_directories(uni_app PUBLIC include PRIVATE src)
target_link_libraries(uni_app PUBLIC
    uni_match
    Threads::Threads
    OpenSSL::SSL
    OpenSSL::Crypto
    ZLIB::ZLIB
    libuv::uv_a
    uwebsockets::uwebsockets
    usockets::usockets
    SQLite::SQLite3
    jwt-cpp::jwt-cpp
    nlohmann_json::nlohmann_json
    glaze::glaze
)

# --- Mod tooling ---
file(GLOB UNI_MODS_CORE_SOURCES CONFIGURE_DEPENDS "tools/uni_mods/*.cpp")
list(FILTER UNI_MODS_CORE_SOURCES EXCLUDE REGEX "tools/uni_mods/main\\.cpp$")
add_library(uni_mods_core STATIC ${UNI_MODS_CORE_SOURCES})
target_include_directories(uni_mods_core PUBLIC tools PRIVATE src)
target_link_libraries(uni_mods_core PUBLIC uni_modload)

add_executable(uni_mods tools/uni_mods/main.cpp)
target_link_libraries(uni_mods PRIVATE uni_mods_core)

# --- Main Executable ---
add_executable(uni_server src/main.cpp src/common/email_sender.cpp)

# --- Fix for Winsock conflicts on Windows ---
if(WIN32)
    target_compile_definitions(uni_server PRIVATE WIN32_LEAN_AND_MEAN)
endif()

target_compile_definitions(uni_server PRIVATE UNI_HAS_LIBCURL=1)

target_include_directories(uni_server PRIVATE include src)

target_link_libraries(uni_server PRIVATE uni_app CURL::libcurl)

# --- Copy the runtime assets next to the executable ---
# The server resolves the certificates, .env file and public/ folder starting from
# the current working directory. By copying them next to the binary, the executable can
# be launched either from the project root or directly from its own build folder
# (e.g. build/Release/).
#
# Note: the presence of the files is evaluated at configuration time (CMake), so
# the certificates, .env and public/ must be generated BEFORE `cmake --preset`. The setup
# script creates them in the correct order.
set(RUNTIME_FILES cert.pem key.pem .env)
foreach(asset IN LISTS RUNTIME_FILES)
    if(EXISTS "${CMAKE_SOURCE_DIR}/${asset}")
        add_custom_command(TARGET uni_server POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E echo ""
            COMMAND ${CMAKE_COMMAND} -E echo "-- Copying ${asset}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                    "${CMAKE_SOURCE_DIR}/${asset}"
                    "$<TARGET_FILE_DIR:uni_server>/${asset}"
        )
    else()
        message(WARNING "Runtime asset '${asset}' not found: it will not be copied next to the executable.")
    endif()
endforeach()

if(EXISTS "${CMAKE_SOURCE_DIR}/public")
    # Symlink rather than copy: a `copy_directory` snapshot only refreshes on
    # the next `cmake --build`, so `npm run watch` rebuilds (which write
    # straight into the root public/) never reached the binary's runtime
    # public/ without manually rebuilding/restarting the server. A symlink
    # means the running server always sees whatever's on disk at
    # ${CMAKE_SOURCE_DIR}/public live, no rebuild needed. `rm -rf` first
    # since create_symlink refuses to overwrite an existing path (e.g. a
    # leftover directory copy from before this change).
    add_custom_target(sync_public ALL
        COMMAND ${CMAKE_COMMAND} -E echo ""
        COMMAND ${CMAKE_COMMAND} -E echo "-- Symlinking public/ next to the executable"
        COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_FILE_DIR:uni_server>/public"
        COMMAND ${CMAKE_COMMAND} -E create_symlink
                "${CMAKE_SOURCE_DIR}/public"
                "$<TARGET_FILE_DIR:uni_server>/public"
    )
    add_dependencies(sync_public uni_server)
else()
    message(WARNING "Folder 'public/' not found: build the frontend first (cd frontend && npm run build).")
endif()

# --- Unit tests (doctest) ---
# On by default so the test TUs land in compile_commands.json and clangd/LSP can
# resolve <doctest/doctest.h>. Configure with -DUNI_BUILD_TESTS=OFF for a lighter
# build (skips the doctest dependency and the uni_tests target). Each tested
# module is compiled into uni_tests alongside the test sources (the main
# executable's TU carries main(), so it cannot be linked here).
option(UNI_BUILD_TESTS "Build the C++ unit tests (doctest)" ON)
if(UNI_BUILD_TESTS)
    find_package(doctest REQUIRED)
    enable_testing()

    file(GLOB_RECURSE TEST_SOURCES CONFIGURE_DEPENDS "tests/unit/*.cpp")
    add_executable(uni_tests
        ${TEST_SOURCES}
        src/common/email_sender.cpp
    )
    target_include_directories(uni_tests PRIVATE include src tools)
    target_link_libraries(uni_tests PRIVATE
        doctest::doctest
        uni_app
        uni_mods_core
    )

    add_test(NAME unit COMMAND uni_tests)
endif()

# --- Perf benches (uni_bench) ---
# Perf-checker-first: establishes M1 baselines in tests/perf/baselines/ before
# any hot-path change. bench_match_tick links the real view layer so the
# per-tick emit path is measured against the actual BuildSnapshot / Wrap code;
# bench_payload drives a real 16-seat match for the wire bytes.
add_executable(uni_bench
    tests/perf/bench_main.cpp
    tests/perf/bench_db.cpp
    tests/perf/bench_ws_parse.cpp
    tests/perf/bench_snapshot.cpp
    tests/perf/bench_match_tick.cpp
    tests/perf/bench_payload.cpp
)
target_include_directories(uni_bench PRIVATE include src tests/perf)
target_link_libraries(uni_bench PRIVATE uni_match libuv::uv_a)

# --- Memory/latency soak (uni_soak) ---
# N headless bot lobbies through the real engine, view projector and wire dump.
# Reports RSS and heap per lobby, step latency and bytes per lobby. Not built
# by default; `cmake --build --preset release --target uni_soak`.
add_executable(uni_soak EXCLUDE_FROM_ALL tests/perf/soak_main.cpp)
target_include_directories(uni_soak PRIVATE include src tests/perf)
target_link_libraries(uni_soak PRIVATE uni_match libuv::uv_a)

message(STATUS "Configuration complete for system: ${CMAKE_SYSTEM_NAME}")