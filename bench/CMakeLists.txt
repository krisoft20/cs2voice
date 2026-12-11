add_executable(bench bench.cpp swingfit.cpp storebench.cpp eventsbench.cpp cheatbench.cpp mapsbench.cpp)
target_link_libraries(bench PRIVATE core)