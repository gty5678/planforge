# Qt enables /utf-8 after CMake's compiler-identification step. On localized
# MSVC this can change /showIncludes encoding, invalidating Ninja's detected
# prefix. Probe with the same encoding flags as actual project compilation.
set(_pf_probe_dir "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/planforge-include-probe")
file(MAKE_DIRECTORY "${_pf_probe_dir}")
file(WRITE "${_pf_probe_dir}/pf_include_probe.h" "// Include dependency probe\n")
file(WRITE "${_pf_probe_dir}/probe.cpp" "#include \"pf_include_probe.h\"\n")
execute_process(
    COMMAND "${CMAKE_CXX_COMPILER}" /nologo /utf-8 /showIncludes /EP "${_pf_probe_dir}/probe.cpp"
    OUTPUT_VARIABLE _pf_probe_stdout ERROR_VARIABLE _pf_probe_stderr
    RESULT_VARIABLE _pf_probe_result ENCODING UTF-8)
if(NOT _pf_probe_result EQUAL 0)
    message(FATAL_ERROR "MSVC include dependency probe failed: ${_pf_probe_stderr}")
endif()
set(_pf_probe_output "${_pf_probe_stdout}\n${_pf_probe_stderr}")
string(REGEX MATCH "(^|[\r\n])([^\r\n]+:[ \t]+)[A-Za-z]:[/\\][^\r\n]*pf_include_probe.h" _pf_match "${_pf_probe_output}")
if(NOT _pf_match)
    message(FATAL_ERROR "Cannot detect MSVC /utf-8 include prefix: ${_pf_probe_output}")
endif()
string(STRIP "${CMAKE_MATCH_2}" CMAKE_CL_SHOWINCLUDES_PREFIX)
set(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "${CMAKE_CL_SHOWINCLUDES_PREFIX}")
