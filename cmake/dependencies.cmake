include(FetchContent)

# ---------------------------------------------------------------- SDL3 --------
# Pinned, vendored, statically linked: the one version on every machine.
# Ubuntu 24.04 has no SDL3 package and Arch would track a moving version, so the
# repo owns this dependency. Override the source with -DVRT_SDL3_SOURCE_DIR=...
if(VRT_USE_SYSTEM_SDL3)
    find_package(SDL3 3.4 REQUIRED CONFIG)
    message(STATUS "SDL3: system, ${SDL3_VERSION}")
else()
    set(SDL_SHARED   OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC   ON  CACHE BOOL "" FORCE)
    set(SDL_TESTS    OFF CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL  OFF CACHE BOOL "" FORCE)
    set(SDL_AUDIO    OFF CACHE BOOL "" FORCE)
    set(SDL_HAPTIC   OFF CACHE BOOL "" FORCE)
    set(SDL_SENSOR   OFF CACHE BOOL "" FORCE)
    set(SDL_POWER    OFF CACHE BOOL "" FORCE)
    set(SDL_RENDER   ON  CACHE BOOL "" FORCE)
    set(SDL_JOYSTICK ON  CACHE BOOL "" FORCE)
    # Optional X11 features whose -devel packages are not always installed; not
    # needed by voxelrt and keeping them optional makes the build portable.
    set(SDL_X11_XSCRNSAVER OFF CACHE BOOL "" FORCE)
    set(SDL_X11_XTEST OFF CACHE BOOL "" FORCE)

    if(VRT_SDL3_SOURCE_DIR)
        add_subdirectory(${VRT_SDL3_SOURCE_DIR} ${CMAKE_BINARY_DIR}/_deps/sdl3-build EXCLUDE_FROM_ALL)
    else()
        FetchContent_Declare(SDL3
            GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
            GIT_TAG        release-3.4.20
            GIT_SHALLOW    TRUE)
        FetchContent_MakeAvailable(SDL3)
    endif()
    message(STATUS "SDL3: vendored release-3.4.20 (static)")
endif()
