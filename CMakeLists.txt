#
# You can build the examples and tests of this project on the desktop using the
# Arduino Emulator with cmake using the following commands:
#
#  mkdir build
#  cd build
#  cmake ..
#  make
#  ctest --output-on-failure -j4
#
# Use -DFETCHCONTENT_SOURCE_DIR_ARDUINO_EMULATOR=<path> to build with a local
# checkout of the Arduino Emulator.
#

cmake_minimum_required(VERSION 3.16)

# set the project name
project(tinyredis CXX C)

# define location for header files
add_library(tinyredis INTERFACE)
target_include_directories(tinyredis INTERFACE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(tinyredis INTERFACE ARDUINO IS_DESKTOP)
target_compile_features(tinyredis INTERFACE cxx_std_11)

# Examples and tests are only built if this is the main project
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
  set(TINYREDIS_MAIN ON)
else()
  set(TINYREDIS_MAIN OFF)
endif()
option(TINYREDIS_BUILD_EXAMPLES "Build the examples" ${TINYREDIS_MAIN})
option(TINYREDIS_BUILD_TESTS "Build the tests" ${TINYREDIS_MAIN})

if(TINYREDIS_BUILD_EXAMPLES OR TINYREDIS_BUILD_TESTS)
  if(NOT TARGET arduino_emulator)
    include(FetchContent)
    # Build with the Arduino Emulator: we do not need https
    set(USE_HTTPS OFF CACHE BOOL "Https Support of the Arduino Emulator")
    FetchContent_Declare(arduino_emulator GIT_REPOSITORY "https://github.com/pschatzmann/Arduino-Emulator.git" GIT_TAG main)
    FetchContent_MakeAvailable(arduino_emulator)
  endif()
endif()

if(TINYREDIS_BUILD_EXAMPLES)
  add_subdirectory(examples)
endif()

if(TINYREDIS_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
