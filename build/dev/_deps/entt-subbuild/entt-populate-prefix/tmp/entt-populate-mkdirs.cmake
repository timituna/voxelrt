# Distributed under the OSI-approved BSD 3-Clause License.  See accompanying
# file Copyright.txt or https://cmake.org/licensing for details.

cmake_minimum_required(VERSION 3.5)

file(MAKE_DIRECTORY
  "/home/berkan/voxel-app/build/dev/_deps/entt-src"
  "/home/berkan/voxel-app/build/dev/_deps/entt-build"
  "/home/berkan/voxel-app/build/dev/_deps/entt-subbuild/entt-populate-prefix"
  "/home/berkan/voxel-app/build/dev/_deps/entt-subbuild/entt-populate-prefix/tmp"
  "/home/berkan/voxel-app/build/dev/_deps/entt-subbuild/entt-populate-prefix/src/entt-populate-stamp"
  "/home/berkan/voxel-app/build/dev/_deps/entt-subbuild/entt-populate-prefix/src"
  "/home/berkan/voxel-app/build/dev/_deps/entt-subbuild/entt-populate-prefix/src/entt-populate-stamp"
)

set(configSubDirs )
foreach(subDir IN LISTS configSubDirs)
    file(MAKE_DIRECTORY "/home/berkan/voxel-app/build/dev/_deps/entt-subbuild/entt-populate-prefix/src/entt-populate-stamp/${subDir}")
endforeach()
if(cfgdir)
  file(MAKE_DIRECTORY "/home/berkan/voxel-app/build/dev/_deps/entt-subbuild/entt-populate-prefix/src/entt-populate-stamp${cfgdir}") # cfgdir has leading slash
endif()
