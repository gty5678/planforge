file(GLOB sources "${ROOT}/src/ui/pfl*.cpp" "${ROOT}/src/ui/pfl*.h"
  "${ROOT}/src/charts/*.cpp" "${ROOT}/src/network_data.cpp")
list(FILTER sources EXCLUDE REGEX "/(legacy_data|pfl_dialog)[.]cpp$")
foreach(source IN LISTS sources)
  file(READ "${source}" body)
  if(body MATCHES "(SchedulingEngine::|criticalPath *[(]|crewPlannedWorkIntervals *[(]|resourceCalendar *[(]|(solve|report) *[(]input|text::(solve|report) *[(])")
    message(FATAL_ERROR "Native UI references a computation API in ${source}")
  endif()
endforeach()
