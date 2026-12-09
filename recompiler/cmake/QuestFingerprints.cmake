function(rbrew_hash_text path output)
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" content)
    string(REPLACE "\r\n" "\n" content "${content}")
    string(SHA256 hash "${content}")
    set(${output} "${hash}" PARENT_SCOPE)
endfunction()

function(rbrew_codegen_source_id root output)
    file(GLOB_RECURSE sources CONFIGURE_DEPENDS RELATIVE "${root}"
        "${root}/src/*.cpp" "${root}/src/*.hpp" "${root}/include/*.hpp")
    list(SORT sources)
    set(hashes "")
    foreach(source IN LISTS sources)
        rbrew_hash_text("${root}/${source}" hash)
        string(APPEND hashes "${source}:${hash}\n")
    endforeach()
    string(SHA256 hash "${hashes}")
    set(${output} "${hash}" PARENT_SCOPE)
endfunction()

function(rbrew_quest_fingerprints port manifest output_abi output_codegen)
    set(abi_inputs
        android/launcher/quest_contract.h
        include/splat_cpu_state.h
        runtime/game_revision.h
        runtime/memory_layout.h
        runtime/rbrew_diagnostics.h
        runtime/rebrewu_coverage.h
        runtime/rebrewu_runtime.h
    )
    set(hashes "")
    foreach(header IN LISTS abi_inputs)
        rbrew_hash_text("${port}/${header}" hash)
        string(APPEND hashes "${header}:${hash}\n")
    endforeach()
    string(SHA256 abi "${hashes}")
    rbrew_codegen_source_id("${port}/.." generator)
    rbrew_hash_text("${manifest}" manifest_hash)
    string(SHA256 codegen "${generator}:${manifest_hash}")
    set(${output_abi} "${abi}" PARENT_SCOPE)
    set(${output_codegen} "${codegen}" PARENT_SCOPE)
endfunction()
