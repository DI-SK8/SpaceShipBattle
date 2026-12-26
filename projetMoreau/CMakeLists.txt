cmake_minimum_required(VERSION 3.22)
project(projetMoreau C)

set(CMAKE_C_STANDARD 11)

find_package(OpenSSL REQUIRED)

add_executable(projetMoreau main.c
        main.c
        src/db_auth.h
        src/db_auth.c

        config/config_exemple.h
        config/config.h

        src/db_stats.h
        src/db_stats.c

        src/db_hof.h
        src/db_hof.c

        src/db_init.h
        src/db_init.c

        protocol/game_protocol.h
        protocol/game_protocol.c

        gameMotors/game_world.h
        gameMotors/game_world.c
)

target_include_directories(projetMoreau PRIVATE src)
target_link_libraries(projetMoreau PRIVATE OpenSSL::Crypto sqlite3 m)
