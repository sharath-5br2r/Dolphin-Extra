dolphin_fetchcontent_declare(
  glslang
  GIT_REPOSITORY https://github.com/KhronosGroup/glslang.git
  GIT_SHALLOW TRUE
  GIT_TAG master
  #GIT_TAG d1af4663be4afac702c852479b233a93272165b9 # 16.7.0
)

set(ENABLE_PCH OFF)
set(BUILD_EXTERNAL OFF)
set(SKIP_GLSLANG_INSTALL ON)
set(ENABLE_GLSLANG_BINARIES OFF)
set(ENABLE_HLSL OFF)
set(ENABLE_OPT OFF)
set(ENABLE_CTEST OFF)
set(ENABLE_EXCEPTIONS OFF)

FetchContent_MakeAvailable(glslang)

if(TARGET glslang)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND
     NOT CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    # Silence warnings on glslang by flagging it as a system include,
    # *without* changing the include order to not conflict with system libraries,
    # which seems to only happen on clang.
    target_compile_options(glslang INTERFACE "--system-header-prefix=glslang/")
  else()
    # Silence warnings on glslang by flagging it as a system include
    set_target_properties(glslang PROPERTIES SYSTEM TRUE)
  endif()
endif()

# Only built for SlangCompileTest; its C API shim trips MSVC's /WX on strncpy (C4996).
if (TARGET glslang-default-resource-limits)
  dolphin_disable_warnings(glslang-default-resource-limits)
endif()
