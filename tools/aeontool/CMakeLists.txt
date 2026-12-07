# Copyright (C) 2016,2018,2024,2025 Rodrigo Jose Hernandez Cordoba
#
# Licensed under the Apache License, Version 2.0 (the "License"); you may not
# use this file except in compliance with the License. You may obtain a copy of
# the License at
#
# http://www.apache.org/licenses/LICENSE-2.0
#
# Unless required by applicable law or agreed to in writing, software
# distributed under the License is distributed on an "AS IS" BASIS, WITHOUT
# WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied. See the
# License for the specific language governing permissions and limitations under
# the License.
include(${CMAKE_SOURCE_DIR}/cmake/base64.cmake)
find_package(PNG REQUIRED)
find_package(SQLite3 REQUIRED)
# FindSQLite3 only defines SQLite3::SQLite3 from CMake 4.3 on, before that the
# imported target is named SQLite::SQLite3.
if(NOT TARGET SQLite3::SQLite3 AND TARGET SQLite::SQLite3)
  add_library(SQLite3::SQLite3 ALIAS SQLite::SQLite3)
endif()
set(AEONTOOL_HEADERS
  Tool.h
  Convert.h
  Pack.h
  Base64.h
  Index.h
  MaterialGraphTool.h
  Sidekick.h
  SidekickDatabase.h
)
set(AEONTOOL_SOURCES
  Main.cpp
  Convert.cpp
  Pack.cpp
  Base64.cpp
  Index.cpp
  MaterialGraphTool.cpp
  Sidekick.cpp
  SidekickDatabase.cpp
)

include_directories(${ZLIB_INCLUDE_DIR}
                    ${PROTOBUF_INCLUDE_DIR}
                    ${PNG_PNG_INCLUDE_DIR}
                    ${CMAKE_SOURCE_DIR}/include
                    ${CMAKE_BINARY_DIR}/proto
                    ${CMAKE_BINARY_DIR}/engine)

add_executable(aeontool ${AEONTOOL_HEADERS} ${AEONTOOL_SOURCES})
target_link_libraries(aeontool ProtoBufClasses AeonEngine ${ZLIB_LIBRARIES}
                      ${PNG_LIBRARIES} SQLite3::SQLite3)
if(MSVC)
  set_target_properties(
    aeontool
    PROPERTIES COMPILE_FLAGS "-WX -D_CRT_SECURE_NO_WARNINGS")
endif()

add_b64_decode_target(decode_game_textures
    "${CMAKE_SOURCE_DIR}/game/images/olivedrab.png.b64"
)
