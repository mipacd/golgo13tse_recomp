#include <kos.h>
#include <cstdio>
#include "native_probe.hpp"
#include "actor_aim_fixture.hpp"
KOS_INIT_FLAGS(INIT_DEFAULT);
extern "C" {volatile NativeConsoleProbe golgo_native_console_probe{};}
namespace {
void* run(void*){
    auto& probe=golgo_native_console_probe;
    try{
        probe.updates=golgo13::native::test::actor_aim::run("/cd");
        probe.loops=1;probe.status=0;
    }catch(const std::exception& error){probe.status=4;std::printf("Native actor aim probe failed: %s\n",error.what());}
    while(true)thd_sleep(1000);
    return nullptr;
}
}
int main(int,char**){
    golgo_native_console_probe.status=1;
    kthread_attr_t attributes{};attributes.stack_size=1024*1024;
    attributes.prio=PRIO_DEFAULT;attributes.label="Native actor aim probe";
    auto* worker=thd_create_ex(&attributes,run,nullptr);
    if(!worker){golgo_native_console_probe.status=4;return 1;}
    thd_join(worker,nullptr);return 0;
}
