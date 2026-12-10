add_dolphin_test(BigPictureControllerTest BigPictureControllerTest.cpp)
add_dolphin_test(BigPictureInputTest BigPictureInputTest.cpp)
add_dolphin_test(BigPictureBindingsTest BigPictureBindingsTest.cpp)
add_dolphin_test(BigPictureCommandLineTest BigPictureCommandLineTest.cpp)
if(NOT MSVC)
  target_compile_options(BigPictureCommandLineTest PRIVATE -fexceptions)
endif()
add_dolphin_test(SettingsServiceTest SettingsServiceTest.cpp)
add_dolphin_test(GitHubReleaseTest GitHubReleaseTest.cpp)
add_dolphin_test(UpdaterZipTest
  UpdaterZipTest.cpp
  ${CMAKE_SOURCE_DIR}/Source/Core/UpdaterCommon/UpdaterZip.cpp
)
