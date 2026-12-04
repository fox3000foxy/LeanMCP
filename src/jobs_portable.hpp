#pragma once
#include <sys/resource.h>
#include <sys/file.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>
// Portable backend is deliberately restricted to process lifetimes outside
// systemd service cgroups. A fork cannot escape its parent's cgroup.
static bool portable_safe(){
 std::ifstream f("/proc/self/cgroup");S line;
 while(std::getline(f,line))if(line.find(".service")!=S::npos)return false;
 return true;
}
static S portable_starttime(pid_t pid){
 std::ifstream f("/proc/"+std::to_string(pid)+"/stat");S line;std::getline(f,line);
 auto end=line.rfind(')');if(end==S::npos)return "";
 std::istringstream ss(line.substr(end+2));S field;
 for(int i=3;i<=22;i++){if(!(ss>>field))return "";if(i==22)return field;}
 return "";
}
static S portable_path(const S& id,const S& ext){return jobs_dir()+"/"+id+ext;}
static void portable_write_status(const S& id,int code){
 S file=portable_path(id,".exit"),tmp=file+".tmp";
 int fd=open(tmp.c_str(),O_WRONLY|O_CREAT|O_TRUNC|O_CLOEXEC,0600);
 if(fd<0)return;S data=std::to_string(code)+"\n";
 if(write(fd,data.data(),data.size())==(ssize_t)data.size()&&fsync(fd)==0){close(fd);rename(tmp.c_str(),file.c_str());}else{close(fd);unlink(tmp.c_str());}
}
static J* portable_start(const S& id,const S& cmd,const S& cwd,int timeout,int memory){
 if(!portable_safe())throw std::runtime_error("unsupported: portable fork backend cannot escape a systemd service cgroup");
 S dir=jobs_dir();int fd=open((dir+"/"+id+".log").c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
 if(fd<0)throw std::runtime_error("cannot create job log");
 int pipefd[2];if(pipe2(pipefd,O_CLOEXEC)!=0){close(fd);throw std::runtime_error("cannot create startup pipe");}
 pid_t pid=fork();if(pid<0){close(fd);close(pipefd[0]);close(pipefd[1]);throw std::runtime_error("fork failed");}
 if(pid==0){
  // Do not retain MCP client/listener sockets in detached descendants.
  for(int n=3;n<1024;n++)if(n!=fd&&n!=pipefd[1])close(n);
  pid_t supervisor=fork();if(supervisor<0)_exit(125);
  if(supervisor>0)_exit(0);
  if(setsid()<0)_exit(125);
  pid_t worker=fork();if(worker<0)_exit(125);
  if(worker==0){
   close(pipefd[1]);if(chdir(cwd.c_str())!=0)_exit(126);
   struct rlimit limit{};limit.rlim_cur=limit.rlim_max=1048576;setrlimit(RLIMIT_FSIZE,&limit);
   limit.rlim_cur=limit.rlim_max=(rlim_t)memory*1024*1024;setrlimit(RLIMIT_AS,&limit);
   dup2(fd,STDOUT_FILENO);dup2(fd,STDERR_FILENO);close(fd);
   execl("/bin/bash","bash","--noprofile","--norc","-c",cmd.c_str(),(char*)nullptr);_exit(127);
  }
  close(fd);S data=std::to_string((long long)getpid());write(pipefd[1],data.data(),data.size());close(pipefd[1]);
  int status=0;bool finished=false;for(int i=0;i<timeout*10;i++){
   pid_t w=waitpid(worker,&status,WNOHANG);if(w==worker){finished=true;break;}if(w<0)break;
   usleep(100000);
  }
  if(!finished){signal(SIGTERM,SIG_IGN);kill(-getpgrp(),SIGTERM);usleep(200000);kill(worker,SIGKILL);waitpid(worker,&status,0);portable_write_status(id,124);_exit(124);}
  portable_write_status(id,WIFEXITED(status)?WEXITSTATUS(status):128+WTERMSIG(status));_exit(0);
 }
 close(fd);close(pipefd[1]);char buf[64]{};ssize_t n=read(pipefd[0],buf,sizeof(buf)-1);close(pipefd[0]);int status=0;waitpid(pid,&status,0);
 if(n<=0)throw std::runtime_error("portable supervisor failed");
 S supervisor(buf,n);J* meta=json_object_new_object();add(meta,"id",js(id));add(meta,"backend",js("portable-fork"));add(meta,"supervisor_pid",js(supervisor));add(meta,"supervisor_starttime",js(portable_starttime((pid_t)std::atoi(supervisor.c_str()))));add(meta,"timeout",json_object_new_int(timeout));add(meta,"memory_mb",json_object_new_int(memory));return meta;
}
