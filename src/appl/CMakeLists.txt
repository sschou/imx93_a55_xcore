# Shared by both programs.
add_library(app_common STATIC common/msgq.c common/stopsig.c)

target_include_directories(app_common PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_compile_definitions(app_common PRIVATE MSGQ_DEPTH=${MSGQ_DEPTH}U)

target_link_libraries(app_common PUBLIC xcore Threads::Threads)
target_link_libraries(app_common PRIVATE timeutil)
if(XCORE_RT_LIBRARY)
    target_link_libraries(app_common PUBLIC ${XCORE_RT_LIBRARY})
endif()

# ---- Telemetry decode and storage (xcore_service only) -------------
# report.pb.c/.pb.h are generated from proto/report.proto into the build
# directory. The generator runs on the build host. In Yocto the recipe
# passes -DNANOPB_GENERATOR=${STAGING_BINDIR_NATIVE}/nanopb_generator.py;
# elsewhere it is searched in PATH (pip install nanopb).
# Kept out of app_common so the critical heartbeat never links them.
find_program(NANOPB_GENERATOR NAMES nanopb_generator.py)
if(NOT NANOPB_GENERATOR)
    message(FATAL_ERROR
        "nanopb_generator.py not found. Set -DNANOPB_GENERATOR=<path>")
endif()

set(REPORT_PROTO_DIR ${CMAKE_SOURCE_DIR}/proto)
set(REPORT_PB_DIR    ${CMAKE_CURRENT_BINARY_DIR}/generated)
file(MAKE_DIRECTORY ${REPORT_PB_DIR})

add_custom_command(
    OUTPUT  ${REPORT_PB_DIR}/report.pb.c ${REPORT_PB_DIR}/report.pb.h
    COMMAND ${NANOPB_GENERATOR}
            -I ${REPORT_PROTO_DIR}
            -D ${REPORT_PB_DIR}
            ${REPORT_PROTO_DIR}/report.proto
    DEPENDS ${REPORT_PROTO_DIR}/report.proto
    COMMENT "nanopb: generating report.pb.c/.pb.h"
    VERBATIM)

add_library(report_pb STATIC
    ${REPORT_PB_DIR}/report.pb.c
    ${REPORT_PB_DIR}/report.pb.h)
target_include_directories(report_pb PUBLIC ${REPORT_PB_DIR})
# Static: three small files, and the image needs no runtime package.
target_link_libraries(report_pb PUBLIC nanopb::protobuf-nanopb-static)

# Heartbeat
add_executable(xcore_heartbeat
    heartbeat/heartbeat.c)
target_link_libraries(xcore_heartbeat PRIVATE app_common xcore timeutil)
target_compile_definitions(xcore_heartbeat PRIVATE
    RPMSG_NAME="${RPMSG_NAME}"
    HEARTBEAT_RPMSG_SRC_ADDR=${HEARTBEAT_RPMSG_SRC_ADDR}U
    HEARTBEAT_RPMSG_DST_ADDR=${HEARTBEAT_RPMSG_DST_ADDR}U)

# General command/data service, telemetry now, commands later.
add_executable(xcore_service
    service/telemetry.c
    service/telemetry_db.c
    service/crash_report.c
    service/service.c)
target_link_libraries(xcore_service PRIVATE
    app_common xcore timeutil report_pb SQLite::SQLite3)
target_compile_definitions(xcore_service PRIVATE
    RPMSG_NAME="${RPMSG_NAME}"
    SERVICE_RPMSG_SRC_ADDR=${SERVICE_RPMSG_SRC_ADDR}U
    SERVICE_RPMSG_DST_ADDR=${SERVICE_RPMSG_DST_ADDR}U
    XCORE_DB_PATH="${XCORE_DB_PATH}"
    TELEMETRY_COMMIT_ROWS=${TELEMETRY_COMMIT_ROWS}U
    TELEMETRY_COMMIT_INTERVAL_MS=${TELEMETRY_COMMIT_INTERVAL_MS}U)

install(TARGETS xcore_heartbeat xcore_service
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
