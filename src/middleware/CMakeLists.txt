add_library(xcore STATIC xcore/xcore.c)

target_include_directories(xcore PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)

# PRIVATE: xcore sees the driver headers, the layer above does not
target_link_libraries(xcore PRIVATE rpmsg_dev timeutil)
