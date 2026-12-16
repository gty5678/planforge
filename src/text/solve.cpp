#include "planforge/text/pfl.h"
namespace pf::text {
ScheduleResult solve(const Input &input){
    auto result=SchedulingEngine::calculate(input.model,input.options);
    result.inputDigest=fingerprint(input);
    return result;
}
}
