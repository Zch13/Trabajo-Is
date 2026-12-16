cmake_minimum_required(VERSION 3.16)
project(sgcict CXX C)
set(CMAKE_CXX_STANDARD 17)

# Crow (https://github.com/CrowCpp/Crow) y ODPI-C (https://github.com/oracle/odpi)
find_package(Crow REQUIRED)

# ODPI-C: clonar el repositorio en ./odpi
file(GLOB ODPI_SRC odpi/src/*.c)
add_library(odpic STATIC ${ODPI_SRC})
target_include_directories(odpic PUBLIC odpi/include odpi/src)
find_package(Threads REQUIRED)
target_link_libraries(odpic PUBLIC ${CMAKE_DL_LIBS} Threads::Threads)

add_executable(sgcict main.cpp)
target_link_libraries(sgcict PRIVATE Crow::Crow odpic)
