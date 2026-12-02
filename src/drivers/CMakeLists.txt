add_library(rpmsg_dev STATIC rpmsg/rpmsg_dev.c)

target_include_directories(rpmsg_dev PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

target_link_libraries(rpmsg_dev PRIVATE timeutil)

target_compile_definitions(rpmsg_dev PRIVATE
    RPMSG_DEV_CTRL_PATH="${XCORE_RPMSG_CTRL_PATH}")
