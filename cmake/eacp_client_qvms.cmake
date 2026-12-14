# ioquake3-eacp: this build's QVMs, where the game data setup finds them
# (code/eacp/GameData.h). On the Q3A demo data the engine runs on these, copied
# into <fs_homedatapath>/demoq3/vm, since the demo pak's own are 1.11-era and
# do not load.
#
# Windows and Linux find them next to the executable (<config>/baseq3/vm, as
# add_qvm puts them and the install tree has them); the macOS app carries them
# in Contents/Resources/baseq3/vm. Included after basegame.cmake, which defines
# the QVM targets.

if(NOT BUILD_CLIENT OR NOT BUILD_GAME_QVMS)
    return()
endif()

set(_qeacp_qvm_targets
    ${CGAME_MODULE_QVM_BASEGAME}
    ${GAME_MODULE_QVM_BASEGAME}
    ${UI_MODULE_QVM_BASEGAME})

# Built whenever the client is, so the app is never without them
add_dependencies(${EACP_CLIENT_BINARY} ${_qeacp_qvm_targets})

if(APPLE)
    set(_qeacp_qvm_dir ${CMAKE_BINARY_DIR}/$<CONFIG>/${BASEGAME}/vm)
    set(_qeacp_bundle_vm_dir "$<TARGET_BUNDLE_CONTENT_DIR:${EACP_CLIENT_BINARY}>/Resources/${BASEGAME}/vm")

    add_custom_command(TARGET ${EACP_CLIENT_BINARY} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${_qeacp_bundle_vm_dir}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${_qeacp_qvm_dir}/${CGAME_MODULE}.qvm"
            "${_qeacp_qvm_dir}/${GAME_MODULE}.qvm"
            "${_qeacp_qvm_dir}/${UI_MODULE}.qvm"
            "${_qeacp_bundle_vm_dir}/"
        COMMENT "Copying the QVMs into ${EACP_CLIENT_BINARY}.app"
        VERBATIM)

    unset(_qeacp_qvm_dir)
    unset(_qeacp_bundle_vm_dir)
endif()

if(EMSCRIPTEN)
    # A page has no directory beside its executable: the QVMs are embedded in
    # the in-memory file system at /baseq3/vm, the install path's (fs_basepath
    # is / there), where the game data setup finds them.
    set(_qeacp_qvm_dir ${CMAKE_BINARY_DIR}/${CMAKE_BUILD_TYPE}/${BASEGAME}/vm)

    target_link_options(${EACP_CLIENT_BINARY} PRIVATE
        "SHELL:--embed-file \"${_qeacp_qvm_dir}@/${BASEGAME}/vm\"")
    set_property(TARGET ${EACP_CLIENT_BINARY} APPEND PROPERTY LINK_DEPENDS
        "${_qeacp_qvm_dir}/${CGAME_MODULE}.qvm"
        "${_qeacp_qvm_dir}/${GAME_MODULE}.qvm"
        "${_qeacp_qvm_dir}/${UI_MODULE}.qvm")

    unset(_qeacp_qvm_dir)
endif()

unset(_qeacp_qvm_targets)
