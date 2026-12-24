# Distributed under the OSI-approved BSD 3-Clause License.  See accompanying
# file LICENSE.rst or https://cmake.org/licensing for details.

cmake_minimum_required(VERSION ${CMAKE_VERSION}) # this file comes with cmake

# If CMAKE_DISABLE_SOURCE_CHANGES is set to true and the source directory is an
# existing directory in our source tree, calling file(MAKE_DIRECTORY) on it
# would cause a fatal error, even though it would be a no-op.
if(NOT EXISTS "/Users/stoersender/Documents/dev/Rea-Sixty/extension/build-nobridge/_deps/orc_luau-src")
  file(MAKE_DIRECTORY "/Users/stoersender/Documents/dev/Rea-Sixty/extension/build-nobridge/_deps/orc_luau-src")
endif()
file(MAKE_DIRECTORY
  "/Users/stoersender/Documents/dev/Rea-Sixty/extension/build-nobridge/_deps/orc_luau-build"
  "/Users/stoersender/Documents/dev/Rea-Sixty/extension/build-nobridge/_deps/orc_luau-subbuild/orc_luau-populate-prefix"
  "/Users/stoersender/Documents/dev/Rea-Sixty/extension/build-nobridge/_deps/orc_luau-subbuild/orc_luau-populate-prefix/tmp"
  "/Users/stoersender/Documents/dev/Rea-Sixty/extension/build-nobridge/_deps/orc_luau-subbuild/orc_luau-populate-prefix/src/orc_luau-populate-stamp"
  "/Users/stoersender/Documents/dev/Rea-Sixty/extension/build-nobridge/_deps/orc_luau-subbuild/orc_luau-populate-prefix/src"
  "/Users/stoersender/Documents/dev/Rea-Sixty/extension/build-nobridge/_deps/orc_luau-subbuild/orc_luau-populate-prefix/src/orc_luau-populate-stamp"
)

set(configSubDirs )
foreach(subDir IN LISTS configSubDirs)
    file(MAKE_DIRECTORY "/Users/stoersender/Documents/dev/Rea-Sixty/extension/build-nobridge/_deps/orc_luau-subbuild/orc_luau-populate-prefix/src/orc_luau-populate-stamp/${subDir}")
endforeach()
if(cfgdir)
  file(MAKE_DIRECTORY "/Users/stoersender/Documents/dev/Rea-Sixty/extension/build-nobridge/_deps/orc_luau-subbuild/orc_luau-populate-prefix/src/orc_luau-populate-stamp${cfgdir}") # cfgdir has leading slash
endif()
