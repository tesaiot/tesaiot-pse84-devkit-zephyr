# SPDX-License-Identifier: Apache-2.0

cmake_minimum_required(VERSION 3.20.0)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(storage_resilience_factory_reset)
include(../common/encrypted_files/qspi_geometry.cmake)
target_sources(app PRIVATE ../common/encrypted_files/main.c)
target_compile_definitions(app PRIVATE
  EF_ALGORITHM=1 EF_KEY_BITS=256 EF_NAME="AES256_GCM_LIFECYCLE"
  EF_KEY_ID=0x2701 EF_COUNTER_UID=0x45465327ULL EF_LIFECYCLE=1)
set_property(TARGET zephyr_property_target APPEND PROPERTY TFM_CMAKE_OPTIONS
  -DPROJECT_CONFIG_HEADER_FILE=${CMAKE_CURRENT_SOURCE_DIR}/../common/encrypted_files/config_tfm.h)
include(../common/encrypted_files/tfm_config.cmake)
