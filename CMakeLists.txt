cmake_minimum_required(VERSION 3.16)
project(minicc CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
add_compile_options(-Wall -Wextra)

add_executable(minicc
  src/main.cpp src/parser.cpp src/irgen.cpp src/ir.cpp
  src/ssa.cpp src/opt.cpp src/codegen.cpp)

enable_testing()
add_test(NAME regression
         COMMAND bash ${CMAKE_SOURCE_DIR}/scripts/run_tests.sh $<TARGET_FILE:minicc>
         WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_test(NAME differential-fuzz
         COMMAND python3 ${CMAKE_SOURCE_DIR}/scripts/fuzz.py --minicc $<TARGET_FILE:minicc> --count 50
         WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
