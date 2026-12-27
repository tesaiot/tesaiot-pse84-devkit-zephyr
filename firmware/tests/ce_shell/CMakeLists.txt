# Copyright (c) 2025-2026 Wiroon Sriborrirux
# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(bento_ce_shell_test)

set(nsr ${CMAKE_CURRENT_SOURCE_DIR}/../../app_cm33_nsr/src)
target_sources(app PRIVATE src/main.c ${nsr}/ce_mqtt_shell.c
  ${nsr}/ce_pem.c ${nsr}/ce_sensors.c)
target_include_directories(app PRIVATE ${nsr}
  ${CMAKE_CURRENT_SOURCE_DIR}/../../modules/bento_ipc/include)
target_compile_definitions(app PRIVATE CONFIG_BENTO_CE_CA_MAX=1500)

# A certificate made for this build, as a header with its text.
set(gen ${CMAKE_CURRENT_BINARY_DIR}/gen)
file(MAKE_DIRECTORY ${gen})
execute_process(COMMAND openssl req -x509 -newkey rsa:2048 -nodes -keyout ${gen}/key.pem
  -out ${gen}/ca.pem -subj /CN=test -days 2 ERROR_QUIET COMMAND_ERROR_IS_FATAL ANY)
file(REMOVE ${gen}/key.pem)
generate_inc_file_for_target(app ${gen}/ca.pem ${ZEPHYR_BINARY_DIR}/include/generated/test_ca.inc)
