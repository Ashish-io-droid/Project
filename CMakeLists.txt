cmake_minimum_required(VERSION 3.16)
project(InMemoryCache VERSION 1.0.0 LANGUAGES CXX)

# ─── C++17 Standard ──────────────────────────────────────────────
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# ─── Compiler Warnings ───────────────────────────────────────────
if(MSVC)
    add_compile_options(/W4 /permissive-)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()

# ─── Include Directories ─────────────────────────────────────────
include_directories(${PROJECT_SOURCE_DIR}/include)

# ─── Header-Only Library (Data Structures + Cache) ───────────────
# All core components are header-only templates, so we use INTERFACE library
add_library(cache_lib INTERFACE)
target_include_directories(cache_lib INTERFACE ${PROJECT_SOURCE_DIR}/include)

# ─── Test Executables ────────────────────────────────────────────

add_executable(test_dll tests/test_doubly_linked_list.cpp)
target_link_libraries(test_dll PRIVATE cache_lib)

add_executable(test_hashmap tests/test_hash_map.cpp)
target_link_libraries(test_hashmap PRIVATE cache_lib)

add_executable(test_lru tests/test_lru.cpp)
target_link_libraries(test_lru PRIVATE cache_lib)

add_executable(test_lfu tests/test_lfu.cpp)
target_link_libraries(test_lfu PRIVATE cache_lib)

add_executable(test_arc tests/test_arc.cpp)
target_link_libraries(test_arc PRIVATE cache_lib)

add_executable(test_cache tests/test_cache.cpp)
target_link_libraries(test_cache PRIVATE cache_lib)

add_executable(test_hot_swap tests/test_hot_swap.cpp)
target_link_libraries(test_hot_swap PRIVATE cache_lib)

add_executable(test_sharded tests/test_sharded_cache.cpp)
target_link_libraries(test_sharded PRIVATE cache_lib)
if(NOT MSVC)
    target_link_libraries(test_sharded PRIVATE pthread)
endif()

# ─── Main Executables ────────────────────────────────────────────

add_executable(cache_demo src/main.cpp)
target_link_libraries(cache_demo PRIVATE cache_lib)
if(NOT MSVC)
    target_link_libraries(cache_demo PRIVATE pthread)
endif()

add_executable(cache_benchmark src/benchmark/main.cpp)
target_link_libraries(cache_benchmark PRIVATE cache_lib)
if(NOT MSVC)
    target_link_libraries(cache_benchmark PRIVATE pthread)
endif()

# ─── CTest Integration ──────────────────────────────────────────
enable_testing()
add_test(NAME DoublyLinkedList COMMAND test_dll)
add_test(NAME HashMap COMMAND test_hashmap)
add_test(NAME LRUPolicy COMMAND test_lru)
add_test(NAME LFUPolicy COMMAND test_lfu)
add_test(NAME ARCPolicy COMMAND test_arc)
add_test(NAME CacheEngine COMMAND test_cache)
add_test(NAME HotSwap COMMAND test_hot_swap)
add_test(NAME ShardedCache COMMAND test_sharded)

# ─── Convenience target: run all tests ───────────────────────────
add_custom_target(run_tests
    COMMAND ${CMAKE_CTEST_COMMAND} --output-on-failure --verbose
    DEPENDS test_dll test_hashmap test_lru test_lfu test_arc test_cache test_hot_swap test_sharded
    COMMENT "Running all 162 unit tests..."
)
