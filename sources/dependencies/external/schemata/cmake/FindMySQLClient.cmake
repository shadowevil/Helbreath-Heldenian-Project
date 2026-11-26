# FindMySQLClient
# ---------------
# Locates Oracle's MySQL C client library. Nothing here is vendored; the
# implementer supplies the headers and the import/shared library.
#
# Override the search with -DMySQLClient_ROOT=<prefix>.
#
# Defines the imported target MySQL::client and sets MySQLClient_FOUND.

find_path(MySQLClient_INCLUDE_DIR
    NAMES mysql.h
    PATH_SUFFIXES mysql mysql/include include/mysql include
    DOC "MySQL client headers")

find_library(MySQLClient_LIBRARY
    NAMES libmysql mysqlclient libmysqlclient
    PATH_SUFFIXES lib lib64 lib/opt mysql/lib
    DOC "MySQL client library")

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(MySQLClient
    REQUIRED_VARS MySQLClient_LIBRARY MySQLClient_INCLUDE_DIR)

if(MySQLClient_FOUND AND NOT TARGET MySQL::client)
    add_library(MySQL::client UNKNOWN IMPORTED)
    set_target_properties(MySQL::client PROPERTIES
        IMPORTED_LOCATION             "${MySQLClient_LIBRARY}"
        INTERFACE_INCLUDE_DIRECTORIES "${MySQLClient_INCLUDE_DIR}")
endif()

mark_as_advanced(MySQLClient_INCLUDE_DIR MySQLClient_LIBRARY)
