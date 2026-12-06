include(CTest)

find_package(Catch2 CONFIG REQUIRED)

function(yk_constpython_add_test test_name)
  set(target_name yk_constpython_${test_name}_test)
  add_executable(${target_name} ${test_name}.cpp)
  # user-generated static_assert messages carry the Python exception into the compiler diagnostic
  target_compile_features(${target_name} PRIVATE cxx_std_26)
  target_link_libraries(${target_name} PRIVATE constpython Catch2::Catch2WithMain)
  # interpreting a program at compile time takes far more steps than the compilers allow by default
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    target_compile_options(${target_name} PRIVATE -fconstexpr-steps=1000000000)
  elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(${target_name} PRIVATE -fconstexpr-loop-limit=100000000 -fconstexpr-ops-limit=4294967296)
  endif()
  add_test(NAME ${target_name} COMMAND ${target_name})
endfunction()

yk_constpython_add_test(checked)
yk_constpython_add_test(run)
