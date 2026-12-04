#pragma once
#include <cstring>
#include <spawn.h>
#include <poll.h>
#include <fcntl.h>
#include <sys/wait.h>
#include <filesystem>
#include <chrono>
#include <vector>
#include <stdexcept>
extern char **environ;
static const std::map<S,std::vector<S>> commands={
{"disk",{"/usr/bin/df","-h"}},{"memory",{"/usr/bin/free","-h"}},{"uptime",{"/usr/bin/uptime"}},{"kernel",{"/usr/bin/uname","-a"}},{"processes",{"/usr/bin/ps","-eo","pid,comm,pcpu,pmem","--sort=-pcpu"}},{"vms",{"/usr/bin/virsh","-r","list","--all"}},{"services",{"/usr/bin/systemctl","list-units","--type=service","--no-pager"}}};
static J* run_process(std::vector<S> args,S cwd,int timeout,bool shell){
 int a[2],b[2];if(pipe2(a,O_CLOEXEC))throw std::runtime_error("pipe failed");if(pipe2(b,O_CLOEXEC)){close(a[0]);close(a[1]);throw std::runtime_error("pipe failed");}
 std::vector<S> env; if(shell){for(char** p=environ;*p;p++){S v=*p;S k=v.substr(0,v.find('='));if(k!="MCP_TOKEN"&&k!="MCP_ENABLE_SHELL"&&k!="BASH_ENV"&&k!="ENV")env.push_back(v);}}else env={"PATH=/usr/bin:/bin","LANG=C.UTF-8","HOME=/tmp","SYSTEMD_PAGER=cat"};
 std::vector<char*> av,ev;for(auto& x:args)av.push_back(x.data());av.push_back(nullptr);for(auto& x:env)ev.push_back(x.data());ev.push_back(nullptr);
 posix_spawn_file_actions_t fa;posix_spawn_file_actions_init(&fa);
 posix_spawn_file_actions_addopen(&fa,0,"/dev/null",O_RDONLY,0);
 posix_spawn_file_actions_adddup2(&fa,a[1],1);posix_spawn_file_actions_adddup2(&fa,shell?b[1]:a[1],2);
 posix_spawn_file_actions_addchdir_np(&fa,cwd.c_str());
 posix_spawnattr_t attr;posix_spawnattr_init(&attr);posix_spawnattr_setflags(&attr,POSIX_SPAWN_SETSID);
 pid_t pid;int e=posix_spawn(&pid,av[0],&fa,&attr,av.data(),ev.data());posix_spawnattr_destroy(&attr);posix_spawn_file_actions_destroy(&fa);close(a[1]);close(b[1]);
 if(e){close(a[0]);close(b[0]);throw std::runtime_error(strerror(e));}
 for(int fd:{a[0],b[0]})fcntl(fd,F_SETFL,fcntl(fd,F_GETFL)|O_NONBLOCK);
 pollfd fds[2]={{a[0],POLLIN,0},{b[0],POLLIN,0}};S out[2];bool truncated=false,timed=false,done=false;int status=0;size_t cap=shell?65536:32768;
 auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(timeout);
 while(!done||fds[0].fd>=0||fds[1].fd>=0){
 if(std::chrono::steady_clock::now()>=deadline){timed=true;kill(-pid,SIGKILL);break;}
 poll(fds,2,1);
 for(int i=0;i<2;i++)if(fds[i].fd>=0&&fds[i].revents){char buf[8192];auto n=read(fds[i].fd,buf,sizeof(buf));if(n>0){size_t take=std::min(size_t(n),cap-out[i].size());out[i].append(buf,take);truncated|=take<size_t(n);}else if(n==0||(errno!=EAGAIN&&errno!=EINTR)){close(fds[i].fd);fds[i].fd=-1;}}
 if(!done&&waitpid(pid,&status,WNOHANG)==pid)done=true;
 }
 for(auto& f:fds)if(f.fd>=0)close(f.fd);
 if(!done)while(waitpid(pid,&status,0)<0&&errno==EINTR){}
 J* r=json_object_new_object();if(!shell&&timed){add(r,"error",js("timeout"));return r;}
 add(r,"exit_code",json_object_new_int(WIFEXITED(status)?WEXITSTATUS(status):-WTERMSIG(status)));add(r,"truncated",json_object_new_boolean(truncated));
 if(shell){add(r,"timed_out",json_object_new_boolean(timed));add(r,"stdout",js(out[0]));add(r,"stderr",js(out[1]));}else add(r,"output",js(out[0]));return r;
}
#include "tmp.hpp"
#include "jobs.hpp"
static J* call_tool(J* params){
 S name=str(get(params,"name"));J* a=get(params,"arguments");
 if(name=="start_job")return start_job(a);
 if(name=="get_job")return job_status(str(get(a,"id")));
 if(name=="stop_job")return stop_job(a);
 if(name=="list_jobs")return list_jobs();
 if(name=="job_logs")return job_logs(a);
 if(name=="inspect_tmp")return inspect_tmp_native();
 if(name=="cleanup_tmp")return cleanup_tmp_native(a);
 if(name=="list_commands"){J* r=json_object_new_object();for(auto& [k,v]:commands){S s;for(auto& x:v){if(!s.empty())s+=" ";s+=x;}add(r,k.c_str(),js(s));}return r;}
 if(name=="execute_command"){auto it=commands.find(str(get(a,"action")));if(it==commands.end())throw std::runtime_error("Unknown action");return run_process(it->second,"/tmp",15,false);}
 if(name=="execute_shell"&&getenv("MCP_ENABLE_SHELL")&&S(getenv("MCP_ENABLE_SHELL"))=="1"){
 S cmd=str(get(a,"command"));J* t=get(a,"timeout");int64_t timeout=t?json_object_get_int64(t):30;J* c=get(a,"cwd");S cwd=c?str(c):"/tmp";
 if(trim(cmd).empty()||cmd.size()>32768||cmd.find('\0')!=S::npos||timeout<1||timeout>120||(t&&!json_object_is_type(t,json_type_int)))throw std::runtime_error("Invalid command or timeout");
 if(cwd=="~"||cwd.starts_with("~/"))cwd=S(getenv("HOME")?getenv("HOME"):"")+cwd.substr(1);
 cwd=std::filesystem::canonical(cwd).string();if(!std::filesystem::is_directory(cwd))throw std::runtime_error("cwd must be a directory");
 return run_process({"/bin/bash","--noprofile","--norc","-c",cmd},cwd,timeout,true);
 }
 throw std::runtime_error("Tool not implemented or disabled");
}
