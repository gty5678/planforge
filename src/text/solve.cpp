#include "planforge/text/protocol.h"
namespace pf::text {
ScheduleResult solve(const Input &input){
    auto result=SchedulingEngine::calculate(input.model,input.options);
    result.inputDigest=fingerprint(input);
    result.producerBuild=capabilities()["engine_build"].toString();
    return result;
}
}
