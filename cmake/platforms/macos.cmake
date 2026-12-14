# macOS specific settings

if(NOT APPLE)
    return()
endif()

enable_language(OBJC)

list(APPEND SYSTEM_PLATFORM_SOURCES ${SOURCE_DIR}/sys/sys_osx.m)

list(APPEND COMMON_LIBRARIES "-framework Cocoa")
list(APPEND CLIENT_LIBRARIES "-framework IOKit")

# CMAKE_OSX_DEPLOYMENT_TARGET and CMAKE_OSX_ARCHITECTURES are cache defaults set
# in the top-level CMakeLists.txt before project(), so eacp is built the same way.
# The client's .app (ioquake3-eacp.app) is set up in eacp_client.cmake.

if(NOT "$ENV{APPLE_CERTIFICATE_ID}" STREQUAL "")
    list(APPEND POST_CONFIGURE_FUNCTIONS codesign)

    function(codesign)
        set(DEV_ID "Developer ID Application")

        get_directory_property(INSTALL_TARGETS DIRECTORY
            ${CMAKE_SOURCE_DIR} BUILDSYSTEM_TARGETS)

        # Code sign everything that will be installed
        foreach(TARGET IN LISTS INSTALL_TARGETS)
            get_target_property(DESTINATION ${TARGET} INSTALL_DESTINATION)
            if(NOT DESTINATION)
                continue()
            endif()

            add_custom_command(TARGET ${TARGET} POST_BUILD
                COMMAND codesign --force --deep --options runtime
                    --entitlements ${CMAKE_SOURCE_DIR}/cmake/entitlements.plist
                    --sign "$ENV{APPLE_CERTIFICATE_ID}"
                    "$<TARGET_FILE:${TARGET}>"
                COMMENT "Code Signing for macOS: $<TARGET_FILE_BASE_NAME:${TARGET}>")
        endforeach()
    endfunction()
endif()

set(CPACK_GENERATOR "DragNDrop")

set(CPACK_DMG_VOLUME_NAME "${PROJECT_NAME} Installer")
set(CPACK_DMG_BACKGROUND_IMAGE "${CMAKE_SOURCE_DIR}/misc/macos/macos-dmg-background.png")
set(CPACK_DMG_SUBDIRECTORY "${CLIENT_NAME}")

configure_file(
  "${CMAKE_SOURCE_DIR}/misc/macos/macos-dmg-setup.applescript.in"
  "${CMAKE_BINARY_DIR}/macos-dmg-setup.applescript"
  @ONLY
)

set(CPACK_DMG_DS_STORE_SETUP_SCRIPT "${CMAKE_BINARY_DIR}/macos-dmg-setup.applescript")
