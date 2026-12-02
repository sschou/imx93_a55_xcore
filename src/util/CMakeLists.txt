# Small helpers that every layer may use. It sits below the driver layer.
add_library(timeutil STATIC timeutil.c)

target_include_directories(timeutil PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
