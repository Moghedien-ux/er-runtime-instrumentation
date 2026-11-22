cmake_minimum_required(VERSION 4.3)
project(ER_Cheat)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(FetchContent)

FetchContent_Declare(
        minhook
        GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
        GIT_TAG master
        GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(minhook)

add_library(ER_Cheat SHARED main.cpp)

target_include_directories(ER_Cheat PRIVATE ${minhook_SOURCE_DIR}/include)
target_link_libraries(ER_Cheat PRIVATE minhook)