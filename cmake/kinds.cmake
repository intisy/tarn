# The extractor registry, generated from the files under src/extractors/ and checked against src/kinds.def, so adding
# a fact kind is one extractor file and one kinds.def line (spec 6.1). Sets TARN_EXTRACTOR_SOURCES and
# TARN_GENERATED_FOLDER, which holds extractor_registry.h and extractor_registry.c.

file(GLOB TARN_EXTRACTOR_SOURCES CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/src/extractors/*.c)
list(SORT TARN_EXTRACTOR_SOURCES)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${PROJECT_SOURCE_DIR}/src/kinds.def)

set(TARN_GENERATED_FOLDER ${CMAKE_CURRENT_BINARY_DIR}/generated)
set(tarn_extractor_names)
set(tarn_extractor_declarations "")
set(tarn_extractor_entries "")
foreach(source IN LISTS TARN_EXTRACTOR_SOURCES)
    get_filename_component(name ${source} NAME_WE)
    if(NOT name MATCHES "^[a-z][a-z0-9_]*$")
        message(FATAL_ERROR "the extractor file ${source} needs a name of lowercase letters, digits and underscores")
    endif()
    list(APPEND tarn_extractor_names ${name})
    string(APPEND tarn_extractor_declarations "extern const tarn_extractor tarn_extractor_${name};\n")
    string(APPEND tarn_extractor_entries "    &tarn_extractor_${name},\n")
endforeach()
list(LENGTH tarn_extractor_names tarn_extractor_count)

file(STRINGS ${PROJECT_SOURCE_DIR}/src/kinds.def tarn_kind_lines REGEX "^TARN_(POSTING_)?KIND\\(")
foreach(line IN LISTS tarn_kind_lines)
    if(NOT line MATCHES "^TARN_(POSTING_)?KIND\\(([a-z0-9_]+), \"([a-z-]+)\", \"([a-z0-9_ ]+)\", \"([a-z_ ]*)\"\\)$")
        message(FATAL_ERROR "src/kinds.def: a line reads TARN_KIND(<C name>, \"<kind>\", \"<extractor> ...\", \"<columns>\"): ${line}")
    endif()
    set(tarn_kind ${CMAKE_MATCH_3})
    if(CMAKE_MATCH_1 AND NOT "${CMAKE_MATCH_4} ${CMAKE_MATCH_5}" MATCHES "^[a-z0-9_]+ [a-z_]+$")
        message(FATAL_ERROR "src/kinds.def: the posting kind ${tarn_kind} needs one extractor and one column: ${line}")
    endif()
    string(REPLACE " " ";" tarn_kind_extractors "${CMAKE_MATCH_4}")
    foreach(extractor IN LISTS tarn_kind_extractors)
        if(NOT extractor IN_LIST tarn_extractor_names)
            message(FATAL_ERROR "src/kinds.def: the kind ${tarn_kind} names the extractor ${extractor}, and no src/extractors/${extractor}.c exists")
        endif()
    endforeach()
endforeach()

file(CONFIGURE OUTPUT ${TARN_GENERATED_FOLDER}/extractor_registry.h CONTENT
"#ifndef TARN_EXTRACTOR_REGISTRY_H
#define TARN_EXTRACTOR_REGISTRY_H

#define TARN_EXTRACTOR_COUNT @tarn_extractor_count@

#endif
")
file(CONFIGURE OUTPUT ${TARN_GENERATED_FOLDER}/extractor_registry.c CONTENT
"#include \"extractor.h\"

@tarn_extractor_declarations@
const tarn_extractor *const tarn_extractors[TARN_EXTRACTOR_COUNT + 1] = {
@tarn_extractor_entries@    NULL};

const size_t tarn_extractor_count = TARN_EXTRACTOR_COUNT;
")
