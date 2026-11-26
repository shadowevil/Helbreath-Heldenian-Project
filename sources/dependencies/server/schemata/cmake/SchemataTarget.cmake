# Shared target configuration: warnings, conformance flags, IDE grouping.

function(schemata_configure_target target)
    if(MSVC)
        target_compile_options(${target} PRIVATE
            /W4                  # high warning level
            /permissive-         # standard conformance
            /Zc:__cplusplus      # report the real __cplusplus value
            /Zc:preprocessor     # conformant preprocessor
            /Zc:inline           # discard unreferenced internal functions
            /utf-8               # source and execution charset
            /MP                  # parallel compilation
            /EHsc)               # standard C++ exception model
        if(SCHEMATA_WERROR)
            target_compile_options(${target} PRIVATE /WX)
        endif()
        # Debuggable Debug and Release builds, with the debug information in a
        # PDB rather than in the objects (/Zi, not /Z7). Embedded, it is
        # copied into every object of an archive -- half as much archive
        # again, measured on sch_cored.lib -- where a PDB holds each type once.
        #
        # The format comes from the flags or from the format property,
        # whichever CMP0141 said where the language was enabled: at the
        # top-level project(), which is ours only when we are the top level.
        # CMake leaves CMAKE_MSVC_DEBUG_INFORMATION_FORMAT_DEFAULT set and
        # non-empty exactly when that was NEW (and unset before 3.25).
        #
        # Ours, the property is set and pins a PDB whatever the flags or
        # -DCMAKE_MSVC_DEBUG_INFORMATION_FORMAT ask. Vendored, the parent's
        # choice stands where it made one: its CMAKE_MSVC_DEBUG_INFORMATION_FORMAT
        # under NEW, so a parent that asks for Embedded gets /Z7 in every
        # configuration; its flags under OLD, where the property is ignored. A
        # parent under NEW that chose nothing gets the PDB.
        if(SCHEMATA_STANDALONE OR NOT DEFINED CMAKE_MSVC_DEBUG_INFORMATION_FORMAT)
            set_target_properties(${target} PROPERTIES MSVC_DEBUG_INFORMATION_FORMAT
                "$<$<CONFIG:Debug,Release,RelWithDebInfo>:ProgramDatabase>")
        endif()
        # Where the property is ignored (OLD), Release says /Zi itself, as it
        # always has: the default Release flags carry no debug information.
        # Under NEW it does not, so a parent's own Release format draws no
        # D9025 from ours; the property above gives Release /Zi when it pins.
        if(NOT CMAKE_MSVC_DEBUG_INFORMATION_FORMAT_DEFAULT)
            target_compile_options(${target} PRIVATE $<$<CONFIG:Release>:/Zi>)
        endif()
        get_target_property(_type ${target} TYPE)
        if(_type STREQUAL "STATIC_LIBRARY")
            schemata_archive_pdb(${target})
        endif()
        # Linker options only apply to things that are actually linked; a
        # static archive is assembled by the librarian, not the linker.
        if(_type STREQUAL "EXECUTABLE" OR _type STREQUAL "SHARED_LIBRARY")
            target_link_options(${target} PRIVATE
                $<$<CONFIG:Release>:/DEBUG>
                $<$<CONFIG:Release>:/OPT:REF>
                $<$<CONFIG:Release>:/OPT:ICF>)
        endif()
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic
            -Wnon-virtual-dtor
            -Wcast-align
            -Wunused
            -Woverloaded-virtual
            -Wdouble-promotion)

        # Shadowing: locals only.
        #
        # GCC's plain -Wshadow also reports a scoped enumerator that shares a
        # name with something at namespace scope, so `ColumnType::timestamp`
        # is flagged for shadowing the `schemata::timestamp` alias. Nothing
        # can confuse the two -- an enum class enumerator is unreachable
        # unqualified -- and the alternative is renaming one of them to suit
        # one compiler. Clang and MSVC do not report it at all.
        #
        # -Wshadow=local keeps the case that finds real bugs, a local hiding
        # another local or a parameter, and drops the namespace-scope case
        # that only produces this false positive here.
        if(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
            target_compile_options(${target} PRIVATE -Wshadow=local)
        else()
            target_compile_options(${target} PRIVATE -Wshadow)
        endif()

        if(SCHEMATA_WERROR)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
    endif()

    set_target_properties(${target} PROPERTIES
        FOLDER                   "Schemata"
        POSITION_INDEPENDENT_CODE ON)
endfunction()

# An archive's compiler PDB: named after the archive and written beside it,
# sch_cored.lib's as sch_cored.pdb, so the two travel and install together.
#
# A static archive holds no debug information of its own. With /Zi its
# objects name the PDB the compiler wrote, and the linker of whatever links
# the archive reads it -- from the path the objects recorded, or failing that
# from beside the archive. Without it the link warns LNK4099 and the program
# cannot be stepped into Schemata. Left unnamed, the PDB took a generator's
# default name and place, and nothing installed it.
#
# The archive's name and directories are read when this is called, so set
# them first: OUTPUT_NAME and ARCHIVE_OUTPUT_DIRECTORY, and per configuration
# OUTPUT_NAME_<CONFIG>, <CONFIG>_POSTFIX and ARCHIVE_OUTPUT_DIRECTORY_<CONFIG>
# for every configuration this build knows of (CMAKE_CONFIGURATION_TYPES or
# CMAKE_BUILD_TYPE).
function(schemata_archive_pdb target)
    if(NOT MSVC)
        return()
    endif()
    get_target_property(_name ${target} OUTPUT_NAME)
    if(NOT _name)
        set(_name ${target})
    endif()
    # Where the archive goes. A multi-config generator appends the
    # configuration to both alike.
    get_target_property(_dir ${target} ARCHIVE_OUTPUT_DIRECTORY)
    if(NOT _dir)
        set(_dir "${CMAKE_CURRENT_BINARY_DIR}")
    endif()
    set_target_properties(${target} PROPERTIES
        COMPILE_PDB_NAME             "${_name}"
        COMPILE_PDB_OUTPUT_DIRECTORY "${_dir}")

    # And per configuration: the postfix (Debug's `d`), and a name or a
    # directory given for that configuration alone. A per-configuration
    # directory has no configuration appended, for the archive or the PDB.
    set(_configs ${CMAKE_CONFIGURATION_TYPES} ${CMAKE_BUILD_TYPE})
    if(_configs)
        list(REMOVE_DUPLICATES _configs)
    endif()
    foreach(_config IN LISTS _configs)
        string(TOUPPER "${_config}" _upper)
        get_target_property(_config_name ${target} OUTPUT_NAME_${_upper})
        if(NOT _config_name)
            set(_config_name "${_name}")
        endif()
        get_target_property(_postfix ${target} ${_upper}_POSTFIX)
        if(NOT _postfix)
            set(_postfix "")
        endif()
        set_target_properties(${target} PROPERTIES
            COMPILE_PDB_NAME_${_upper} "${_config_name}${_postfix}")
        get_target_property(_config_dir ${target} ARCHIVE_OUTPUT_DIRECTORY_${_upper})
        if(_config_dir)
            set_target_properties(${target} PROPERTIES
                COMPILE_PDB_OUTPUT_DIRECTORY_${_upper} "${_config_dir}")
        endif()
    endforeach()
endfunction()

# Install an archive's PDB beside the archive. OPTIONAL, because a
# configuration built without debug information (MinSizeRel) has none.
function(schemata_install_pdb target)
    if(NOT MSVC)
        return()
    endif()
    install(FILES "$<TARGET_FILE_DIR:${target}>/$<TARGET_FILE_BASE_NAME:${target}>.pdb"
            DESTINATION "${CMAKE_INSTALL_LIBDIR}"
            OPTIONAL)
endfunction()

# Mirror the on-disk layout into Solution Explorer / IDE folder views.
function(schemata_source_groups target)
    get_target_property(_sources ${target} SOURCES)
    if(_sources)
        source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${_sources})
    endif()
endfunction()
