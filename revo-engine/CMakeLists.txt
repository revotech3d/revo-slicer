cmake_minimum_required(VERSION 3.16)
project(revo_engine C CXX)
if(MSVC)
  add_compile_definitions(_USE_MATH_DEFINES _CRT_SECURE_NO_WARNINGS)
endif()
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_executable(revo-engine
  src/main.cpp
  src/gcode.cpp
  src/modules/adaptive_temperature.cpp
  src/modules/motor_resonance.cpp
  src/modules/flow_limit.cpp
  src/modules/travel.cpp
  src/modules/order.cpp
  src/modules/strength.cpp
  src/modules/ramp.cpp
  src/modules/link.cpp
  src/modules/glide.cpp
  src/modules/flow_move.cpp
  src/modules/smooth.cpp
  src/modules/arc.cpp
  src/modules/live.cpp
  src/arrange/arrange.cpp
  src/belt/belt.cpp
  src/nonplanar/field.cpp
  src/nonplanar/nonplanar.cpp
  src/licence.cpp
  src/third_party/ed25519/ed25519.c
  src/third_party/ed25519/fe25519.c
  src/third_party/ed25519/ge25519.c
  src/third_party/ed25519/sc25519.c
  src/third_party/ed25519/sha512-blocks.c
  src/third_party/ed25519/sha512-hash.c
  src/third_party/ed25519/verify.c)
if(MSVC)
  target_compile_options(revo-engine PRIVATE /W3 /utf-8)
  set_property(TARGET revo-engine PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
else()
  target_compile_options(revo-engine PRIVATE $<$<COMPILE_LANGUAGE:CXX>:-Wall -Wextra>)
endif()
