cmake_minimum_required(VERSION 3.22)
project(KobaltKobo LANGUAGES C CXX)
get_filename_component(KOBALT_ROOT "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)
include("${KOBALT_ROOT}/cmake/targets/kobo.cmake")
