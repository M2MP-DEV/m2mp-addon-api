# SPDX-License-Identifier: MIT
# The engine-free core of M2MP Addon API. Add it from the host's build:
#   set(M2MP_ADDON_RAPIDJSON_DIR /path/to/include)   # optional; without it the build fetches RapidJSON
#   set(M2MP_ADDON_LUA_INCLUDE_DIR /path/to/lua/include)   # the host's Lua 5.0 headers; enables the quest sandbox
#   add_subdirectory(path/to/m2mp-addon-api/core m2mp_addon_core)
#   target_link_libraries(host PRIVATE m2mp_addon_core)
cmake_minimum_required(VERSION 3.16)
if(NOT PROJECT_NAME)
  project(m2mp_addon_core CXX)
endif()

set(M2MP_ADDON_SOURCES src/resolve.cpp src/proto_check.cpp src/reload.cpp src/loader.cpp src/events.cpp src/channel.cpp)
if(M2MP_ADDON_LUA_INCLUDE_DIR)
  file(TO_CMAKE_PATH "${M2MP_ADDON_LUA_INCLUDE_DIR}" M2MP_ADDON_LUA_INCLUDE_DIR)   # a Windows path with backslashes
  # The quest sandbox needs the host's Lua 5.0 headers; the host links its own Lua library.
  list(APPEND M2MP_ADDON_SOURCES src/lua_sandbox.cpp src/quest_policy.cpp)
endif()
add_library(m2mp_addon_core STATIC ${M2MP_ADDON_SOURCES})
target_compile_features(m2mp_addon_core PUBLIC cxx_std_17)
target_include_directories(m2mp_addon_core PUBLIC include)
if(M2MP_ADDON_LUA_INCLUDE_DIR)
  target_include_directories(m2mp_addon_core SYSTEM PUBLIC ${M2MP_ADDON_LUA_INCLUDE_DIR})
endif()

if(M2MP_ADDON_RAPIDJSON_DIR)
  target_include_directories(m2mp_addon_core SYSTEM PUBLIC ${M2MP_ADDON_RAPIDJSON_DIR})
else()
  include(FetchContent)
  # Pinned commit: the v1.1.0 release (2016) no longer compiles with current GCC (GenericStringRef::operator=).
  FetchContent_Declare(rapidjson
    URL https://github.com/Tencent/rapidjson/archive/297637bc0a0f00dc504dbc1a47ebdaa577f8ae19.tar.gz
    URL_HASH SHA256=104f57d1512da80740a3eca7d7b2acee7f749d79dbf15328ad1869c5c962011b)
  FetchContent_GetProperties(rapidjson)
  if(NOT rapidjson_POPULATED)
    FetchContent_Populate(rapidjson)
  endif()
  target_include_directories(m2mp_addon_core SYSTEM PUBLIC ${rapidjson_SOURCE_DIR}/include)
endif()

if(NOT M2MP_ADDON_NO_TESTS)
  enable_testing()
  add_executable(m2mp_addon_resolve_cases ../tests/cpp/resolve_cases_runner.cpp)
  target_link_libraries(m2mp_addon_resolve_cases PRIVATE m2mp_addon_core)
  add_test(NAME resolve_cases COMMAND m2mp_addon_resolve_cases ${CMAKE_CURRENT_SOURCE_DIR}/../spec/resolve_cases.json)
  foreach(name proto_check_test reload_chain_test loader_test events_test channel_test)
    add_executable(m2mp_addon_${name} ../tests/cpp/${name}.cpp)
    target_link_libraries(m2mp_addon_${name} PRIVATE m2mp_addon_core)
    add_test(NAME ${name} COMMAND m2mp_addon_${name})
  endforeach()
endif()
