# Distributed under the OSI-approved BSD 3-Clause License.  See accompanying
# file Copyright.txt or https://cmake.org/licensing for details.

cmake_minimum_required(VERSION 3.22.1)

# We name the project and the target for the ExternalProject_Add() call
# to something that will highlight to the user what we are working on if
# something goes wrong and an error message is produced.

project(orc_luau-populate NONE)



include(ExternalProject)
ExternalProject_Add(orc_luau-populate
                     "UPDATE_DISCONNECTED" "False" "URL" "https://github.com/luau-lang/luau/archive/refs/tags/0.749.tar.gz" "URL_HASH" "SHA256=ba0305786382ea428a79cf6db3a89fef7ae56e129e188cd7d0d791949c21f031" "SOURCE_SUBDIR" "orc-download-only"
                    SOURCE_DIR          "/src/extension/build-linux/_deps/orc_luau-src"
                    BINARY_DIR          "/src/extension/build-linux/_deps/orc_luau-build"
                    CONFIGURE_COMMAND   ""
                    BUILD_COMMAND       ""
                    INSTALL_COMMAND     ""
                    TEST_COMMAND        ""
                    USES_TERMINAL_DOWNLOAD  YES
                    USES_TERMINAL_UPDATE    YES
)


