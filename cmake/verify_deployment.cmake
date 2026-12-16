cmake_minimum_required(VERSION 3.24)

if(NOT DEFINED PLANFORGE_INSTALL_PREFIX OR NOT IS_DIRECTORY "${PLANFORGE_INSTALL_PREFIX}")
  message(FATAL_ERROR "Set PLANFORGE_INSTALL_PREFIX to an existing deployed application directory.")
endif()
file(REAL_PATH "${PLANFORGE_INSTALL_PREFIX}" deploy_prefix)

if(CMAKE_HOST_WIN32)
  set(application "${deploy_prefix}/bin/planforge.exe")
  set(platform_plugin qwindows.dll)
  set(sqlite_plugin qsqlite.dll)
  set(runtime_path "PATH=$ENV{SystemRoot}/System32;$ENV{SystemRoot}")
elseif(CMAKE_HOST_APPLE)
  set(application "${deploy_prefix}/planforge.app/Contents/MacOS/planforge")
  set(platform_plugin libqcocoa.dylib)
  set(sqlite_plugin libqsqlite.dylib)
  set(runtime_path "PATH=/usr/bin:/bin:/usr/sbin:/sbin")
elseif(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
  set(application "${deploy_prefix}/bin/planforge")
  set(platform_plugin libqxcb.so)
  set(sqlite_plugin libqsqlite.so)
  set(runtime_path "PATH=/usr/bin:/bin")
else()
  message(FATAL_ERROR "Deployment validation supports Windows, macOS, and Linux hosts.")
endif()

if(NOT EXISTS "${application}")
  message(FATAL_ERROR "Deployed executable is missing: ${application}")
endif()
file(GLOB_RECURSE sql_drivers LIST_DIRECTORIES false "${deploy_prefix}/${sqlite_plugin}")
if(sql_drivers)
  message(FATAL_ERROR "Native desktop unexpectedly ships SQLite")
endif()
foreach(plugin IN ITEMS "${platform_plugin}")
  file(GLOB_RECURSE matches LIST_DIRECTORIES false "${deploy_prefix}/${plugin}")
  if(NOT matches)
    message(FATAL_ERROR "Deployed plugin is missing: ${plugin}")
  endif()
  message(STATUS "Found deployed plugin: ${matches}")
endforeach()

# Do not allow the development kit's environment to hide missing deployed libraries.
foreach(option IN ITEMS --version --help --check-engine)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env
      --unset=QT_PLUGIN_PATH --unset=QT_QPA_PLATFORM_PLUGIN_PATH --unset=QTDIR
      --unset=LD_LIBRARY_PATH --unset=DYLD_LIBRARY_PATH --unset=QT_QPA_PLATFORM
      "${runtime_path}" "${application}" "${option}"
    WORKING_DIRECTORY "${deploy_prefix}"
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE errors
    TIMEOUT 30 ENCODING UTF-8)
  if(NOT result STREQUAL "0")
    message(FATAL_ERROR "Deployed application ${option} failed (${result}): ${errors}")
  endif()
  if(option STREQUAL "--version" AND NOT output MATCHES "Planforge 0\\.1\\.0")
    message(FATAL_ERROR "Unexpected deployed application version: ${output}")
  endif()
  if(option STREQUAL "--help" AND NOT output MATCHES "project")
    message(FATAL_ERROR "Deployed application help is incomplete: ${output}")
  endif()
  message(STATUS "Deployed application ${option}: passed")
endforeach()
message(STATUS "Deployment validation passed for native PFL.")
