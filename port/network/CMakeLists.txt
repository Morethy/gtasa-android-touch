cmake_minimum_required(VERSION 3.22)

project(samp_net CXX)

find_package(Threads REQUIRED)

add_library(samp_net STATIC
    samp_protocol.cpp
    samp_auth.cpp
    samp_tables.cpp
    samp_client.cpp
    samp_session.cpp)

target_include_directories(samp_net PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${CMAKE_CURRENT_SOURCE_DIR}/..")
target_compile_features(samp_net PUBLIC cxx_std_17)
target_link_libraries(samp_net PUBLIC Threads::Threads)
