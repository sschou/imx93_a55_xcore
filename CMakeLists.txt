cmake_minimum_required(VERSION 3.16)
project(xcore-app VERSION 1.0 LANGUAGES C)

# for generate clang helper
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Generated files must not land in the source tree. Configure with:
#   cmake -S . -B build && cmake --build build
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR
        "In-source builds are not allowed. Use: cmake -S . -B build")
endif()

# Keep build outputs together inside the build directory.
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)

add_compile_definitions(_POSIX_C_SOURCE=200809L)

if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options(-Wall -Wextra)
endif()

include(GNUInstallDirs)

# Build parameters. Override on the command line, for example:
#   cmake -S . -B build -DSERVICE_RPMSG_DST_ADDR=0x520
set(XCORE_RPMSG_CTRL_PATH "/dev/rpmsg_ctrl0" CACHE STRING
    "RPMsg control device used to create the endpoints")
set(MSGQ_DEPTH "10" CACHE STRING
    "Telemetry queue depth (the default system limit is 10)")

# The two programs use separate endpoints. These must match the M33
# firmware. Names are at most 31 characters. A destination address must
# not be 0xFFFFFFFF.
set(RPMSG_NAME "rpmsg-cm33" CACHE STRING "Endpoint name")
set(HEARTBEAT_RPMSG_SRC_ADDR "0x48" CACHE STRING
    "Local address of the heartbeat endpoint (0xFFFFFFFF: kernel chooses)")
set(HEARTBEAT_RPMSG_DST_ADDR "0x40" CACHE STRING
    "M33 endpoint address for heartbeats")

set(SERVICE_RPMSG_SRC_ADDR "0x58" CACHE STRING
    "Local address of the service endpoint (0xFFFFFFFF: kernel chooses)")
set(SERVICE_RPMSG_DST_ADDR "0x50" CACHE STRING
    "M33 endpoint address for telemetry and commands")

# Telemetry storage. The DB path and commit batching are defaults for
# the service program (see src/appl/service/telemetry_db.c).
set(XCORE_DB_PATH "/var/lib/xcore/telemetry.db" CACHE STRING
    "SQLite database file written by the service program")
set(TELEMETRY_COMMIT_ROWS "30" CACHE STRING
    "Commit the open transaction after this many rows")
set(TELEMETRY_COMMIT_INTERVAL_MS "5000" CACHE STRING
    "Commit the open transaction when its oldest row is this old")

find_package(Threads REQUIRED)

# nanopb runtime (target library from the nanopb-runtime recipe).
find_package(nanopb CONFIG REQUIRED)

# SQLite (imported target SQLite::SQLite3).
find_package(SQLite3 REQUIRED)

# POSIX message queues live in librt on glibc older than 2.34.
find_library(XCORE_RT_LIBRARY rt)

# Layers, bottom to top: drivers, middleware, application.
add_subdirectory(src/util)
add_subdirectory(src/drivers)
add_subdirectory(src/middleware)
add_subdirectory(src/appl)
