# Makes stand-ins for the programs of evaluation packages.

function(kobo_evaluation_files stage kit)
    if(kit STREQUAL "qt5")
        file(WRITE "${stage}/.kobo/KoboRoot.tgz" "installer")
    else()
        file(WRITE "${stage}/.kobo/Kobo.tgz" "installer")
    endif()
    set(release "${stage}/.adds/kobalt/releases/current")
    file(WRITE "${release}/manifest.json" "{\"target\":\"${kit}\"}")
    file(WRITE "${release}/package/libraries/kobalt.so"
        "the host cannot report whether the reader is busy\nthe sync server has no progress\n")
    foreach(part ifo idx dict)
        file(WRITE "${stage}/.adds/kobalt/dictionaries/validation-dictionary/kobalt-validation.${part}" "dictionary")
    endforeach()
    file(WRITE "${stage}/kobalt-eval/kobalt-benchmark.kepub.epub" "fixture")
endfunction()

# Appends `text`, with the escapes of printf, to `program`.
function(append_bytes program text)
    execute_process(COMMAND printf "${text}" OUTPUT_FILE "${program}.text" COMMAND_ERROR_IS_FATAL ANY)
    execute_process(COMMAND "${CMAKE_COMMAND}" -E cat "${program}" "${program}.text"
        OUTPUT_FILE "${program}.joined" COMMAND_ERROR_IS_FATAL ANY)
    file(RENAME "${program}.joined" "${program}")
    file(REMOVE "${program}.text")
endfunction()

# Appends the entries that Qt writes for embedded files with these names: the
# length, a hash and the name in UTF-16.
function(append_embedded_files program)
    foreach(name IN LISTS ARGN)
        string(LENGTH "${name}" length)
        math(EXPR high "${length} / 8")
        math(EXPR low "${length} % 8")
        string(REGEX REPLACE "(.)" "\\\\000\\1" name "${name}")
        append_bytes("${program}" "\\000\\0${high}${low}hash${name}")
    endforeach()
endfunction()
