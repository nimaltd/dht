cmake_minimum_required(VERSION 3.16)

# For a CMake project that does not use libnima. In your CMakeLists.txt:
#
#   add_subdirectory(osal)
#   add_subdirectory(dht)
#   target_link_libraries(${CMAKE_PROJECT_NAME} nimaltd::dht)
#
# INTERFACE on purpose, the same kind of target libnima writes: dht.c is
# compiled as part of your own target, so it finds main.h and the HAL with your
# include paths and defines. The host tests are a project of their own, in test/.

add_library(dht_lib INTERFACE)
add_library(nimaltd::dht ALIAS dht_lib)

target_sources(dht_lib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src/dht.c)
target_include_directories(dht_lib INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_features(dht_lib INTERFACE c_std_11)

# dht_read() waits through osal. Add it to the build as well, with
# add_subdirectory(osal), before or after this one.
target_link_libraries(dht_lib INTERFACE nimaltd::osal)
