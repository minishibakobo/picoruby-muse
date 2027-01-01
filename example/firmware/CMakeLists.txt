cmake_minimum_required(VERSION 3.16)

list(APPEND EXTRA_COMPONENT_DIRS ${CMAKE_CURRENT_LIST_DIR}/../components/muse_ruby)
set(PRODUCT_CONTROL_COMPONENT muse_ruby)
set(PRODUCT_CONTROL_EXTENSION_HEADER muse_ruby.h)
set(PRODUCT_CONTROL_EXTENSION_IMPL muse_ruby.inc)

include($ENV{MUSE_SDK}/esp32/cmake/project.cmake)
# ESP-IDF writes into it, on each computer in its own way: build.sh gives it a copy of the one here.
idf_build_set_property(DEPENDENCIES_LOCK $ENV{MUSE_LOCK})
project(muse-picoruby)
include($ENV{MUSE_SDK}/esp32/cmake/validate_config.cmake)
