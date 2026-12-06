cmake_minimum_required(VERSION 3.23)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR AND NOT DEFINED CMAKE_PROJECT_TOP_LEVEL_INCLUDES)
  set(CMAKE_PROJECT_TOP_LEVEL_INCLUDES "${CMAKE_CURRENT_LIST_DIR}/cmake/dependencies.cmake")
endif()

project(constpython VERSION 0.0.1 LANGUAGES CXX)

add_library(constpython INTERFACE)

target_compile_features(constpython INTERFACE cxx_std_23)

file(GLOB_RECURSE YK_CONSTPYTHON_HEADERS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/*.hpp)

target_sources(constpython INTERFACE FILE_SET HEADERS BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/include FILES ${YK_CONSTPYTHON_HEADERS})

add_library(yk::constpython ALIAS constpython)

if(PROJECT_IS_TOP_LEVEL)
  enable_testing()
  add_subdirectory(tests)
endif()

option(CONSTPYTHON_INSTALL "generate install rules for constpython" ${PROJECT_IS_TOP_LEVEL})

if(CONSTPYTHON_INSTALL)
  include(GNUInstallDirs)
  include(CMakePackageConfigHelpers)

  install(TARGETS constpython EXPORT constpython_targets FILE_SET HEADERS)
  install(EXPORT constpython_targets DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/constpython FILE constpython-targets.cmake NAMESPACE yk::)

  configure_package_config_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/constpython-config.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/constpython-config.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/constpython
  )
  install(FILES ${CMAKE_CURRENT_BINARY_DIR}/constpython-config.cmake DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/constpython)
endif()
