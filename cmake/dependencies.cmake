# All third-party libraries, pinned (design 11.2). Each one belongs to exactly one module (4.2);
# nothing enters vx_core except glm and EnTT.
include(FetchContent)
set(FETCHCONTENT_QUIET OFF)

# --- system pieces -----------------------------------------------------------------------------

# Headers are pinned below; only the loader itself comes from the system.
find_library(VX_VULKAN_LOADER NAMES vulkan vulkan-1)
if(NOT VX_VULKAN_LOADER)
    message(FATAL_ERROR
        "libvulkan was not found. Install the Vulkan loader development package:\n"
        "  Fedora: sudo dnf install vulkan-loader-devel\n"
        "  Ubuntu: sudo apt install libvulkan-dev")
endif()

# --- sources -----------------------------------------------------------------------------------

function(vx_declare name repo tag)
    FetchContent_Declare(${name}
        GIT_REPOSITORY https://github.com/${repo}.git
        GIT_TAG ${tag}
        GIT_SHALLOW ON
        GIT_PROGRESS ON
        SYSTEM
        ${ARGN})
endfunction()

vx_declare(glm            g-truc/glm                                1.0.3)
vx_declare(entt           skypjack/entt                             v3.16.0)
vx_declare(vulkan_headers KhronosGroup/Vulkan-Headers               v1.4.350)
vx_declare(vk_bootstrap   charles-lunarg/vk-bootstrap               v1.4.350)
vx_declare(vma            GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator v3.4.0)

# The script language (design v3 4.9, ADR-0040). The repository has no build files that we could use.
vx_declare(lua            lua/lua                                   v5.4.9)

# stb has no releases, so it is pinned by commit (a hash cannot be cloned shallowly).
FetchContent_Declare(stb
    GIT_REPOSITORY https://github.com/nothings/stb.git
    GIT_TAG 21866938dc8288aec83f31bb02e655a0d3847cd7
    SYSTEM)

# One header; the release archive is far smaller than the repository.
FetchContent_Declare(json
    URL https://github.com/nlohmann/json/releases/download/v3.12.0/json.tar.xz
    URL_HASH SHA256=42f6e95cad6ec532fd372391373363b62a14af6d771056dbfc86160e6dfff7aa
    SYSTEM)

# One header out of a repository of many megabytes. It has no releases, so it is pinned by commit.
FetchContent_Declare(ogt_vox
    URL https://raw.githubusercontent.com/jpaver/opengametools/17b41f906392dba8636a70554f0b21d3739ca514/src/ogt_vox.h
    URL_HASH SHA256=933a9251a0241333280f30a89bb09a7c726c93c622696334c7d081ccf8a18b74
    DOWNLOAD_NO_EXTRACT ON
    SYSTEM)

FetchContent_MakeAvailable(glm entt vulkan_headers json ogt_vox)

# vk-bootstrap looks for Vulkan::Headers itself and uses the pinned ones made available above.
set(VK_BOOTSTRAP_TEST OFF CACHE BOOL "" FORCE)
set(VK_BOOTSTRAP_INSTALL OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(vk_bootstrap vma stb lua)

add_library(vx_stb INTERFACE)
target_include_directories(vx_stb SYSTEM INTERFACE "${stb_SOURCE_DIR}")

# Lua as C++, so that its errors are exceptions, which clean up our objects on their way. Without the parts that reach
# files, other programs or the insides of Lua: scripts must not have them, so they are not even here.
set(VX_LUA_FILES lapi lauxlib lbaselib lcode lcorolib lctype ldebug ldo ldump lfunc lgc llex lmathlib lmem lobject
    lopcodes lparser lstate lstring lstrlib ltable ltablib ltm lundump lutf8lib lvm lzio)
list(TRANSFORM VX_LUA_FILES PREPEND "${lua_SOURCE_DIR}/")
list(TRANSFORM VX_LUA_FILES APPEND ".c")
add_library(vx_lua STATIC ${VX_LUA_FILES})
set_source_files_properties(${VX_LUA_FILES} PROPERTIES LANGUAGE CXX)
target_include_directories(vx_lua SYSTEM PUBLIC "${lua_SOURCE_DIR}")
target_compile_options(vx_lua PRIVATE -w)
foreach(part IN ITEMS "lstrlib;STRING_LIBRARY" "ltablib;TABLE_LIBRARY" "lstate;STATE")
    list(GET part 0 file)
    list(GET part 1 name)
    set_property(SOURCE "${lua_SOURCE_DIR}/${file}.c" PROPERTY COMPILE_OPTIONS
        -include "${CMAKE_SOURCE_DIR}/src/script_lua/time_limit.h" "-DVX_LUA_${name}")
endforeach()

add_library(vx_ogt_vox INTERFACE)
target_include_directories(vx_ogt_vox SYSTEM INTERFACE "${ogt_vox_SOURCE_DIR}")

add_library(vx_vulkan INTERFACE)
target_link_libraries(vx_vulkan INTERFACE Vulkan::Headers "${VX_VULKAN_LOADER}")

# --- window and GUI ----------------------------------------------------------------------------

if(VX_ENABLE_PRESENT)
    # SDL is only used for window, events, surface, folder dialog and paths, so the rest stays out of the build.
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
    foreach(subsystem AUDIO GPU RENDER CAMERA JOYSTICK HAPTIC HIDAPI POWER SENSOR TRAY)
        set(SDL_${subsystem} OFF CACHE BOOL "" FORCE)
    endforeach()
    set(SDL_DIALOG ON CACHE BOOL "" FORCE) # was OFF before projects existed: replace the cached value
    foreach(unused X11_XSCRNSAVER X11_XTEST KMSDRM FRIBIDI LIBTHAI IBUS)
        set(SDL_${unused} OFF CACHE BOOL "" FORCE)
    endforeach()
    vx_declare(sdl3 libsdl-org/SDL release-3.4.20)
    FetchContent_MakeAvailable(sdl3)

    vx_declare(imgui ocornut/imgui v1.93.1-docking)
    FetchContent_MakeAvailable(imgui)  # no CMakeLists.txt upstream: this only downloads

    # The core library is shared by vx_present and vx_editor; the backends belong to vx_present.
    add_library(vx_imgui STATIC
        "${imgui_SOURCE_DIR}/imgui.cpp"
        "${imgui_SOURCE_DIR}/imgui_draw.cpp"
        "${imgui_SOURCE_DIR}/imgui_tables.cpp"
        "${imgui_SOURCE_DIR}/imgui_widgets.cpp"
        "${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp")
    target_include_directories(vx_imgui SYSTEM PUBLIC "${imgui_SOURCE_DIR}" "${imgui_SOURCE_DIR}/misc/cpp")
    target_compile_definitions(vx_imgui PUBLIC IMGUI_DISABLE_OBSOLETE_FUNCTIONS)

    if(VX_ENABLE_EDITOR)
        # The move gizmo. Its releases lag behind Dear ImGui, so this is a commit that matches the version above.
        FetchContent_Declare(imguizmo
            GIT_REPOSITORY https://github.com/CedricGuillemet/ImGuizmo.git
            GIT_TAG 5b473bc30438dc128520b90b688745bca85c4a91
            SOURCE_SUBDIR do-not-add-its-own-build
            SYSTEM)
        FetchContent_MakeAvailable(imguizmo)
        add_library(vx_imguizmo STATIC "${imguizmo_SOURCE_DIR}/src/ImGuizmo.cpp")
        target_include_directories(vx_imguizmo SYSTEM PUBLIC "${imguizmo_SOURCE_DIR}/src")
        target_link_libraries(vx_imguizmo PUBLIC vx_imgui)
    endif()

    add_library(vx_imgui_backends STATIC
        "${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp"
        "${imgui_SOURCE_DIR}/backends/imgui_impl_vulkan.cpp")
    target_include_directories(vx_imgui_backends SYSTEM PUBLIC "${imgui_SOURCE_DIR}/backends")
    target_link_libraries(vx_imgui_backends PUBLIC vx_imgui vx_vulkan SDL3::SDL3-static)
endif()
