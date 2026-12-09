#include "hardware.h"
#include <stdexcept>

static void check(bool ok) {
    if (!ok) throw std::runtime_error("hardware plan check failed");
}
int main() {
    using namespace hardware;
    const qint64 gb=1024*MiB, weights=2*gb;
    Device cpu, weak{0,"Vulkan0","Low memory",2*gb,false,{}}, igpu{1,"Vulkan1","iGPU",6*gb,true,{}},
        large{2,"Vulkan2","dGPU",12*gb,false,{}}, medium{3,"Vulkan3","dGPU 2",8*gb,false,{}};
    check(automaticDevice({weak,igpu},weights,16*gb).index==1);
    check(automaticDevice({weak,igpu},weights,3*gb).index==-1);
    check(automaticDevice({igpu,medium,large},weights,20*gb).index==2);
    auto multi=plan(large,weights,32*gb,16,10,0,0);
    check(multi.workers==4 && multi.threads==4);
    check(plan(large,weights,4*gb,16,10,0,0).workers==1);
    check(plan(large,weights,20*gb,2,10,0,0).workers==1);
    auto override=plan(large,weights,20*gb,16,10,4,6);
    check(override.workers==2 && override.threads==6);
    check(plan(cpu,weights,20*gb,16,10,0,0).workers==1);
    check(plan(igpu,weights,20*gb,16,10,0,0).workers==1);
    check(plan(cpu,weights,20*gb,16,10,2,3).workers==2);
    check(plan(cpu,weights,-1,4,10,4,99).threads==4);
}
