find_package(CUDAToolkit 13.0 REQUIRED)
if(CUDAToolkit_VERSION VERSION_LESS 13.0)
    message(FATAL_ERROR "CUDA toolkit ${CUDAToolkit_VERSION} is older than the team floor (13.0).")
endif()
if(NOT CUDAToolkit_VERSION VERSION_EQUAL "13.0.88")
    message(STATUS "CUDA toolkit ${CUDAToolkit_VERSION} found (team baseline is 13.0.88; "
                   "newer is allowed, CI pins the floor).")
endif()
# CUDA 13.0 supports host GCC up to 15.x; newer toolkits support newer GCCs.
if(CUDAToolkit_VERSION VERSION_LESS "13.4" AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU"
   AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16)
    message(WARNING
        "CUDA ${CUDAToolkit_VERSION} does not support GCC ${CMAKE_CXX_COMPILER_VERSION} as host "
        "compiler. Install a GCC <= 15 and pass it via NVCC_CCBIN/-DCMAKE_CUDA_HOST_COMPILER.")
endif()
if(NOT DEFINED CMAKE_CUDA_ARCHITECTURES OR CMAKE_CUDA_ARCHITECTURES STREQUAL "")
    set(CMAKE_CUDA_ARCHITECTURES "86;89" CACHE STRING "" FORCE)
endif()
message(STATUS "CUDA architectures: ${CMAKE_CUDA_ARCHITECTURES}")
