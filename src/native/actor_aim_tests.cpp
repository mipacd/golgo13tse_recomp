#include "actor_aim_fixture.hpp"
int main(int argc,char** argv){
    try{
        if(argc!=2)throw std::runtime_error("Expected assets");
        golgo13::native::test::actor_aim::run(argv[1]);
    }catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
