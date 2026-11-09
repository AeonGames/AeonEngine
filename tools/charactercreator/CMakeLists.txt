add_executable(charactercreator Main.cpp CreatorWindow.cpp PreviewWindow.cpp)
target_include_directories(charactercreator PRIVATE "${CMAKE_SOURCE_DIR}/include"
                                                   "${CMAKE_BINARY_DIR}/engine")
target_link_libraries(charactercreator PRIVATE AeonEngine Qt6::Widgets)
target_compile_definitions(charactercreator PRIVATE AEON_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
                                                                                                     AEON_BINARY_DIR="${CMAKE_BINARY_DIR}")
get_property(CHARACTER_CREATOR_PLUGINS GLOBAL PROPERTY PLUGINS)
add_dependencies(charactercreator game-assets ${CHARACTER_CREATOR_PLUGINS})
if(MSVC)
    set_target_properties(charactercreator PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(VCPKG_INSTALLED_DIR AND VCPKG_TARGET_TRIPLET)
        set_target_properties(charactercreator PROPERTIES
            VS_DEBUGGER_ENVIRONMENT "QT_PLUGIN_PATH=${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/$<$<CONFIG:Debug>:debug/>/Qt6/plugins")
    endif()
endif()
if(APPLE)
    target_link_libraries(charactercreator PRIVATE "-framework QuartzCore" "-framework AppKit")
    add_custom_command(TARGET charactercreator POST_BUILD
        COMMAND codesign --force --deep --sign -
                        --entitlements ${CMAKE_SOURCE_DIR}/tools/worldeditor/worldeditor.entitlements
                        --timestamp=none $<TARGET_FILE:charactercreator>
        VERBATIM)
endif()