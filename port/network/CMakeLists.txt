cmake_minimum_required(VERSION 3.22)

project(samp_net CXX)

add_library(samp_net STATIC
    samp_protocol.cpp
    samp_auth.cpp
    samp_tables.cpp
    samp_client.cpp)

target_include_directories(samp_net PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(samp_net PUBLIC cxx_std_17)
