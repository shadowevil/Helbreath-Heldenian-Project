# FindMariaDBClient
# -----------------
# Locates MariaDB Connector/C. Nothing here is vendored; the implementer
# supplies the headers and the import/shared library.
#
# Override the search with -DMariaDBClient_ROOT=<prefix>.
#
# Defines the imported target MariaDB::client and sets MariaDBClient_FOUND.

find_path(MariaDBClient_INCLUDE_DIR
    NAMES mysql.h
    PATH_SUFFIXES mysql mariadb include/mysql include/mariadb mariadb/include include
    DOC "MariaDB Connector/C headers")

find_library(MariaDBClient_LIBRARY
    NAMES mariadb libmariadb mariadbclient
    PATH_SUFFIXES lib lib64 mariadb/lib
    DOC "MariaDB Connector/C library")

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(MariaDBClient
    REQUIRED_VARS MariaDBClient_LIBRARY MariaDBClient_INCLUDE_DIR)

if(MariaDBClient_FOUND AND NOT TARGET MariaDB::client)
    add_library(MariaDB::client UNKNOWN IMPORTED)
    set_target_properties(MariaDB::client PROPERTIES
        IMPORTED_LOCATION             "${MariaDBClient_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${MariaDBClient_INCLUDE_DIR}")
endif()

mark_as_advanced(MariaDBClient_INCLUDE_DIR MariaDBClient_LIBRARY)
