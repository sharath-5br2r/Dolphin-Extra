dolphin_fetchcontent_declare(
  mgba
  GIT_REPOSITORY https://github.com/mgba-emu/mgba.git
  # Note: GIT_SHALLOW would fail because this isn't a tag.
  GIT_TAG master
  #GIT_TAG 0b40863f64d0940f333fa1c638e75f86f8a26a33
)

set(LIBMGBA_ONLY ON)
set(SKIP_LIBRARY OFF)
set(USE_LZMA ON)

FetchContent_MakeAvailable(mgba)

# Use `crc32` function from zlib rather than a handrolled one.
target_compile_definitions(mgba PRIVATE HAVE_CRC32)
target_link_libraries(mgba ZLIB::ZLIB)


if(NOT MSVC)
  target_compile_options(mgba PRIVATE -Wno-unused-parameter -Wno-unused-result -Wno-unused-variable)
endif()
target_compile_options(mgba PRIVATE $<$<C_COMPILER_ID:Clang>:-Wno-incompatible-pointer-types>)

# We use these API features to load BIOS, ROM and save files.
target_compile_definitions(mgba INTERFACE ENABLE_VFS ENABLE_DIRECTORIES)


if(ANDROID)
  # We use VFileFromFD API with OpenAndroidContent.
  target_compile_definitions(mgba INTERFACE ENABLE_VFS_FD)
  # Missing function.
  target_compile_definitions(mgba PRIVATE -Dfutimes=futimens)
endif()

add_library(mGBA::mgba ALIAS mgba)
