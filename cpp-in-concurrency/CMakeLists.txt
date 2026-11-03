cmake_minimum_required(VERSION 4.2.2)
project(cpp_in_concurrency)

set(CMAKE_CXX_STANDARD 17)

# 自动收集每个章节的源文件并构建
function(add_chapter name)
    file(GLOB_RECURSE sources CONFIGURE_DEPENDS "${name}/*.cpp")
    file(GLOB_RECURSE headers CONFIGURE_DEPENDS "${name}/*.h") # 收集所有目录的 .h

    if(NOT sources)
        return()
    endif()

    add_executable(${name} ${sources} ${headers})

    # 关键在这里：把 include 目录和当前章节根目录都加进去
    target_include_directories(${name} PRIVATE
            ${CMAKE_CURRENT_SOURCE_DIR}/${name}/include
            ${CMAKE_CURRENT_SOURCE_DIR}/${name}
    )
endfunction()

add_chapter(chapter02)
add_chapter(chapter04)
add_chapter(chapter05)
add_chapter(chapter06)
add_chapter(chapter07)
add_chapter(chapter09)
