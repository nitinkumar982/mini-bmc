cmake_minimum_required(VERSION 3.16)
project(minibmc VERSION 1.0.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra -Wshadow -Wconversion -Wno-sign-conversion)

option(MINIBMC_SANITIZE "Build with ASan + UBSan" OFF)
if(MINIBMC_SANITIZE)
  add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
  add_link_options(-fsanitize=address,undefined)
endif()

find_package(Threads REQUIRED)

add_library(minibmc STATIC
  src/hal_i2c_linux.c
  src/hal_i2c_sim.c
  src/bme280.c
  src/ina219.c
  src/sensors.c
  src/bmc_state.c
  src/config.c
  src/ipmi.c
  src/ipmi_server.c
  src/redfish.c
  src/redfish_server.c)
target_include_directories(minibmc PUBLIC include)
target_link_libraries(minibmc PUBLIC Threads::Threads m)

add_executable(minibmcd src/main.c)
target_link_libraries(minibmcd PRIVATE minibmc)

add_executable(bmc-cli tools/bmc_cli.c)
target_link_libraries(bmc-cli PRIVATE minibmc)

install(TARGETS minibmcd bmc-cli RUNTIME DESTINATION bin)
install(FILES config/minibmc.conf DESTINATION etc/minibmc)

enable_testing()
find_package(PkgConfig QUIET)
if(PkgConfig_FOUND)
  pkg_check_modules(CMOCKA QUIET cmocka)
endif()
if(CMOCKA_FOUND)
  foreach(t bme280 ina219 ipmi redfish poller config)
    add_executable(test_${t} tests/test_${t}.c)
    target_include_directories(test_${t} PRIVATE ${CMOCKA_INCLUDE_DIRS})
    target_link_libraries(test_${t} PRIVATE minibmc ${CMOCKA_LIBRARIES})
    add_test(NAME ${t} COMMAND test_${t})
  endforeach()
else()
  message(WARNING "cmocka not found - unit tests disabled (apt install libcmocka-dev)")
endif()
