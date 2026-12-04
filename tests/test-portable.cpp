#define main leanmcp_main
#include "../src/main.cpp"
#undef main
#include "../src/jobs_portable.hpp"
int main(){
 auto begin=std::chrono::steady_clock::now();
 S id=job_id();JP j(portable_start(id,"echo PORTABLE_OK; sleep 2; exit 9","/tmp",10,128),json_object_put);
 if(std::chrono::steady_clock::now()-begin>std::chrono::seconds(1))return 2;
 std::cout<<dump(j.get())<<std::endl;
 for(int i=0;i<50&&!std::filesystem::exists(portable_path(id,".exit"));i++)usleep(100000);
 std::ifstream f(portable_path(id,".exit"));int code=-1;f>>code;
 if(code!=9)return 3;
 std::ifstream log(portable_path(id,".log"));S line;std::getline(log,line);if(line!="PORTABLE_OK")return 4;
 std::cout<<"PORTABLE_PASS"<<std::endl;return 0;
}
