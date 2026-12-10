add_library(updatercommon
  Platform.h
  UI.h
  UpdaterCommon.cpp
  UpdaterCommon.h
  UpdaterZip.cpp
  UpdaterZip.h
)

target_link_libraries(updatercommon PRIVATE
  uicommon
  MINIZIP::minizip-ng
  cpp-optparse
  fmt::fmt
)

if(MSVC)
  # Add precompiled header
  target_link_libraries(updatercommon PRIVATE use_pch)
endif()
