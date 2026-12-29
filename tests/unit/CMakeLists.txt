cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(heimdall_unit_tests)

target_sources(app PRIVATE
  src/main.c
  ../../src/device_name.c
  ../../src/mqtt_config.c
  ../../src/network_config.c
)
target_include_directories(app PRIVATE ../../src)
