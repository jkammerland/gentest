# The default branch's harness workflow configures this path against an installation.
cmake_minimum_required(VERSION 3.31)
project(network_harness LANGUAGES CXX)

include(CTest)
add_subdirectory(../15_network_harness 15_network_harness)
