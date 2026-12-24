# Distributed under the OSI-approved BSD 3-Clause License.  See accompanying
# file LICENSE.rst or https://cmake.org/licensing for details.

cmake_minimum_required(VERSION 4.3.1)

# Reject any attempt to use a toolchain file. We must not use one because
# we could be downloading it here. If the CMAKE_TOOLCHAIN_FILE environment
# variable is set, the cache variable will have been initialized from it.
unset(CMAKE_TOOLCHAIN_FILE CACHE)
unset(ENV{CMAKE_TOOLCHAIN_FILE})

# We name the project and the target for the ExternalProject_Add() call
# to something that will highlight to the user what we are working on if
# something goes wrong and an error message is produced.

project(orc_luau-populate NONE)



include(ExternalProject)
ExternalProject_Add(orc_luau-populate
                     "UPDATE_DISCONNECTED" "False" "DOWNLOAD_EXTRACT_TIMESTAMP" "TRUE" "EXTERNALPROJECT_INTERNAL_ARGUMENT_SEPARATOR" "URL" "https://github.com/luau-lang/luau/archive/refs/tags/0.749.tar.gz" "URL_HASH" "SHA256=ba0305786382ea428a79cf6db3a89fef7ae56e129e188cd7d0d791949c21f031" "SOURCE_SUBDIR" "orc-download-only"
                    SOURCE_DIR          "/Users/stoersender/Documents/dev/Rea-Sixty/extension/build-nobridge/_deps/orc_luau-src"
                    BINARY_DIR          "/Users/stoersender/Documents/dev/Rea-Sixty/extension/build-nobridge/_deps/orc_luau-build"
                    CONFIGURE_COMMAND   ""
                    BUILD_COMMAND       ""
                    INSTALL_COMMAND     ""
                    TEST_COMMAND        ""
                    USES_TERMINAL_DOWNLOAD  YES
                    USES_TERMINAL_UPDATE    YES
                    USES_TERMINAL_PATCH     YES
)


