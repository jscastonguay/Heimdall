cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(heimdall)

target_sources(app PRIVATE
  src/device_name.c
  src/io.c
  src/main.c
  src/mqtt_client.c
  src/mqtt_config.c
  src/network.c
  src/network_config.c
  src/storage.c
  src/web.c
)

set(gen_dir ${ZEPHYR_BINARY_DIR}/include/generated/)

set(version_header ${CMAKE_CURRENT_SOURCE_DIR}/src/version.h)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${version_header})
file(STRINGS ${version_header} version_define REGEX "^#define HEIMDALL_VERSION ")
string(REGEX MATCH "\"([^\"]+)\"" version_match "${version_define}")
if(NOT CMAKE_MATCH_1)
  message(FATAL_ERROR "HEIMDALL_VERSION is missing from src/version.h")
endif()
set(HEIMDALL_VERSION ${CMAKE_MATCH_1})
if(CONFIG_EXTRA_EXCEPTION_INFO)
  set(HEIMDALL_VERSION "${HEIMDALL_VERSION}-debug")
endif()

configure_file(src/index.html ${gen_dir}/index.html @ONLY)
generate_inc_file_for_target(app ${gen_dir}/index.html ${gen_dir}/index.html.inc)

zephyr_linker_sources(SECTIONS sections-rom.ld)
zephyr_linker_section_ifdef(CONFIG_HTTP_SERVER
  NAME http_resource_desc_heimdall_http_service
  KVMA RAM_REGION GROUP RODATA_REGION
)
