find_path(READLINE_INCLUDE_DIR readline/readline.h
  PATHS
    /opt/homebrew/opt/readline/include
    /usr/local/opt/readline/include
  NO_DEFAULT_PATH
)

find_path(READLINE_INCLUDE_DIR readline/readline.h
  PATHS
    /usr/include
    /usr/local/include
)

find_library(READLINE_LIBRARY NAMES readline
  PATHS
    /opt/homebrew/opt/readline/lib
    /usr/local/opt/readline/lib
  NO_DEFAULT_PATH
)

find_library(READLINE_LIBRARY NAMES readline
  PATHS
    /usr/lib
    /usr/local/lib
)

include(FindPackageHandleStandardArgs)
find_package_handle_standard_args(Readline DEFAULT_MSG READLINE_LIBRARY READLINE_INCLUDE_DIR)

mark_as_advanced(READLINE_INCLUDE_DIR READLINE_LIBRARY)
