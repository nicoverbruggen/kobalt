# Parsed-book compatibility is explicit, not a fingerprint of build inputs.
# Retain the beta 7 policy token so compatible updates can reuse its caches.
# Change only the affected parser's format in document_cache.h.
set(layout_policy "849b421de582bf6b89f84263eab8e27dabd97cc0a8cfc807504f170a6ac35b2a")

# Bump for shaping or layout changes outside CREngine's formatting version.
# RC2 consolidates the changes since RC1 (51), including justification, font
# fallback, writing modes, SVG sizing, table selectors and geometry, and
# language-specific hyphenation. Repaginate without discarding parsed books.
# Reserve 100 for the final 1.0 release.
set(rendering_version 90)
file(GLOB cache_patterns CONFIGURE_DEPENDS
    "${KOBALT_ROOT}/assets/hyph/*.pattern" "${KOBALT_ROOT}/assets/hyph/*.khg")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${cache_patterns})
set(cache_hashes "${rendering_version};")
foreach(input IN LISTS cache_patterns)
    file(SHA256 "${input}" digest)
    file(RELATIVE_PATH name "${KOBALT_ROOT}" "${input}")
    string(APPEND cache_hashes "${name}:${digest};")
endforeach()
string(SHA256 rendering_policy "${cache_hashes}")
