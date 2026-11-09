find_package(assimp CONFIG QUIET)
find_package(LibArchive QUIET)
find_package(yaml-cpp CONFIG QUIET)
find_package(SQLite3 QUIET)
find_package(PNG QUIET)
if(NOT TARGET assimp::assimp OR NOT LibArchive_FOUND OR NOT yaml-cpp_FOUND
   OR NOT SQLite3_FOUND OR NOT PNG_FOUND)
  message(STATUS "SIDEKICK importer disabled: install assimp, libarchive, yaml-cpp, SQLite3 and libpng")
  return()
endif()

add_library(SideKick SHARED SideKickLibrary.cpp Plugin.cpp)
target_include_directories(SideKick PRIVATE "${CMAKE_SOURCE_DIR}/include"
                                          "${CMAKE_BINARY_DIR}/engine"
                                          "${CMAKE_BINARY_DIR}/proto"
                                          ${LibArchive_INCLUDE_DIRS})
if(TARGET SQLite3::SQLite3)
  set(SIDEKICK_SQLITE_TARGET SQLite3::SQLite3)
else()
  set(SIDEKICK_SQLITE_TARGET SQLite::SQLite3)
endif()
if(TARGET yaml-cpp::yaml-cpp)
  set(SIDEKICK_YAML_TARGET yaml-cpp::yaml-cpp)
else()
  set(SIDEKICK_YAML_TARGET yaml-cpp)
endif()
target_link_libraries(SideKick PRIVATE AeonEngine ProtoBufClasses assimp::assimp
                                     ${LibArchive_LIBRARIES} ${SIDEKICK_YAML_TARGET}
                                     ${SIDEKICK_SQLITE_TARGET} PNG::PNG)
if(MSVC)
  target_compile_definitions(SideKick PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS DLL_EXPORT)
elseif(MINGW OR MSYS)
  set_target_properties(SideKick PROPERTIES PREFIX "")
endif()
set_property(GLOBAL APPEND PROPERTY PLUGINS SideKick)