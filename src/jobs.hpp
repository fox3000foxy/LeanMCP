#pragma once
#include <sys/stat.h>
#include <cerrno>
#include <climits>
// Linux systemd-user backend. A backend is advertised only when explicitly enabled.
static S jobs_dir(){
 const char* home=getenv("HOME");if(!home||!*home)throw std::runtime_error("HOME unavailable");
 S dir=S(home)+"/.local/state/leanmcp/jobs";
 std::filesystem::create_directories(dir);
 chmod(dir.c_str(),0700);
 return dir;
}
static S job_id(){return "leanmcp-"+sid();}
static bool valid_job(const S& id){if(id.size()!=40||id.substr(0,8)!="leanmcp-")return false;for(size_t i=8;i<id.size();++i)if(!std::isxdigit((unsigned char)id[i]))return false;return true;}
static S user_bus(){if(getenv("MCP_JOBS_DISABLE_SYSTEMD")&&S(getenv("MCP_JOBS_DISABLE_SYSTEMD"))=="1")throw std::runtime_error("unsupported: systemd backend disabled; no safe portable backend installed");S runtime="/run/user/"+std::to_string(getuid());if(!std::filesystem::exists(runtime+"/bus"))throw std::runtime_error("unsupported: systemd user bus unavailable");return runtime;}
static std::vector<S> systemd_env(){S runtime=user_bus();return {"XDG_RUNTIME_DIR="+runtime,"DBUS_SESSION_BUS_ADDRESS=unix:path="+runtime+"/bus"};}
static J* job_exec(std::vector<S> args,int timeout=10){
 // env(1) supplies a valid user bus even when LeanMCP is a system service.
 auto env=systemd_env();std::vector<S> cmd={"/usr/bin/env"};cmd.insert(cmd.end(),env.begin(),env.end());cmd.insert(cmd.end(),args.begin(),args.end());
 return run_process(cmd,"/tmp",timeout,false);
}
static S job_output(J* r){return str(get(r,"output"));}
static void require_ok(J* r,const S& action){if(json_object_get_int(get(r,"exit_code"))!=0){S msg=job_output(r);json_object_put(r);throw std::runtime_error(action+" failed: "+msg.substr(0,500));}json_object_put(r);}
#include "jobs_portable.hpp"
static J* job_status(const S& id){
 if(!valid_job(id))throw std::runtime_error("invalid job id");
 S path=jobs_dir()+"/"+id+".json";std::ifstream f(path);if(!f)throw std::runtime_error("job not found");
 S metadata((std::istreambuf_iterator<char>(f)),{});JP r(json_tokener_parse(metadata.c_str()),json_object_put);if(!r)throw std::runtime_error("corrupt job metadata");
 if(str(get(r.get(),"backend"))=="portable-fork"){
  S exitfile=portable_path(id,".exit");
  if(std::filesystem::exists(exitfile)){std::ifstream ex(exitfile);int code=-1;ex>>code;add(r.get(),"state",js(code==0?"completed":"failed"));add(r.get(),"exit_code",json_object_new_int(code));}
  else {S pidstr=str(get(r.get(),"supervisor_pid"));pid_t pid=(pid_t)std::atoi(pidstr.c_str());
   bool same=pid>1&&!str(get(r.get(),"supervisor_starttime")).empty()&&portable_starttime(pid)==str(get(r.get(),"supervisor_starttime"));
   add(r.get(),"state",js(same?"running":"unknown"));}

  return json_object_get(r.get());
 }
 JP p(job_exec({"/usr/bin/systemctl","--user","show",id+".service","--property=ActiveState","--property=SubState","--property=Result","--property=ExecMainCode","--property=ExecMainStatus","--no-pager"}),json_object_put);
 add(r.get(),"systemd",js(job_output(p.get()).substr(0,4096)));
 if(json_object_get_int(get(p.get(),"exit_code"))!=0) add(r.get(),"status_error",js("systemd status unavailable"));
 add(r.get(),"query_exit_code",json_object_new_int(json_object_get_int(get(p.get(),"exit_code"))));
 return json_object_get(r.get());
}
static J* start_job(J* a){
 if(!getenv("MCP_ENABLE_SHELL")||S(getenv("MCP_ENABLE_SHELL"))!="1"||!getenv("MCP_ENABLE_JOBS")||S(getenv("MCP_ENABLE_JOBS"))!="1")throw std::runtime_error("jobs disabled");
 S command=str(get(a,"command"));S cwd=str(get(a,"cwd"));if(cwd.empty())cwd="/tmp";
 if(command.empty()||command.size()>16384||command.find('\0')!=S::npos)throw std::runtime_error("invalid command");
 cwd=std::filesystem::canonical(cwd).string();if(!std::filesystem::is_directory(cwd))throw std::runtime_error("invalid cwd");
 J* t=get(a,"timeout");int timeout=t?json_object_get_int(t):3600;if((t&&!json_object_is_type(t,json_type_int))||timeout<1||timeout>86400)throw std::runtime_error("invalid timeout");
 J* mem=get(a,"memory_mb");int memory=mem?json_object_get_int(mem):512;if((mem&&!json_object_is_type(mem,json_type_int))||memory<32||memory>32768)throw std::runtime_error("invalid memory limit");
 S dir=jobs_dir(),id=job_id(),file=dir+"/"+id+".json";
 // A writable job store is required before accepting any work.
 {S probe=dir+"/.probe-"+sid();int testfd=open(probe.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);if(testfd<0)throw std::runtime_error("job store is not writable");if(write(testfd,"ok",2)!=2){close(testfd);unlink(probe.c_str());throw std::runtime_error("job store write failed");}if(fsync(testfd)!=0){close(testfd);unlink(probe.c_str());throw std::runtime_error("job store sync failed");}close(testfd);unlink(probe.c_str());}
 // Probe user manager; fall back only when process cgroup is safe.
 bool use_systemd=true;
 try{require_ok(job_exec({"/usr/bin/systemctl","--user","show-environment"}),"systemd user manager");}catch(...){use_systemd=false;}
 if(!use_systemd){
  JP meta(portable_start(id,command,cwd,timeout,memory),json_object_put);
  int fd=open(file.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
  if(fd<0)throw std::runtime_error("portable metadata creation failed");
  S serialized=dump(meta.get());bool ok=write(fd,serialized.data(),serialized.size())==(ssize_t)serialized.size()&&fsync(fd)==0;close(fd);
  if(!ok){unlink(file.c_str());throw std::runtime_error("portable metadata persistence failed");}
  return json_object_get(meta.get());
 }
 // A systemd user service runs outside the MCP service cgroup; stdout/stderr
 // are appended to a per-job file, bounded by LimitFSIZE (1 MiB).
 // A process exceeding the file-size limit may receive SIGXFSZ.
 // Job metadata contains no command or secrets.
 std::vector<S> args={"/usr/bin/systemd-run","--user","--unit="+id,"--property=WorkingDirectory="+cwd,"--property=RuntimeMaxSec="+std::to_string(timeout)+"s","--property=MemoryMax="+std::to_string(memory)+"M","--property=TasksMax=128","--property=LimitFSIZE=1048576","--property=KillMode=control-group","--property=StandardOutput=append:"+dir+"/"+id+".log","--property=StandardError=append:"+dir+"/"+id+".log","/bin/bash","--noprofile","--norc","-c",command};
 JP r(job_exec(args,15),json_object_put);if(json_object_get_int(get(r.get(),"exit_code"))!=0)throw std::runtime_error("start failed: "+job_output(r.get()).substr(0,500));
 J* meta=json_object_new_object();add(meta,"id",js(id));add(meta,"backend",js("systemd-user"));add(meta,"cwd",js(cwd));add(meta,"timeout",json_object_new_int(timeout));add(meta,"memory_mb",json_object_new_int(memory));
 // Exclusive metadata creation avoids overwriting existing job records.
 int fd=open(file.c_str(),O_WRONLY|O_CREAT|O_EXCL|O_CLOEXEC,0600);
 if(fd<0){JP ignored(job_exec({"/usr/bin/systemctl","--user","stop",id+".service"}),json_object_put);json_object_put(meta);throw std::runtime_error("cannot persist job metadata; stop attempted");}
 S serialized=dump(meta);ssize_t n=write(fd,serialized.data(),serialized.size());int sync_error=fsync(fd);int close_error=close(fd);
 if(n!=(ssize_t)serialized.size()||sync_error!=0||close_error!=0){unlink(file.c_str());JP ignored(job_exec({"/usr/bin/systemctl","--user","stop",id+".service"}),json_object_put);json_object_put(meta);throw std::runtime_error("incomplete job metadata; stop attempted");}
 return meta;
}
static J* stop_job(J* a){S id=str(get(a,"id"));JP check(job_status(id),json_object_put);
 if(str(get(check.get(),"backend"))=="portable-fork"){
  S pidstr=str(get(check.get(),"supervisor_pid"));pid_t pid=(pid_t)std::atoi(pidstr.c_str());
  if(pid<=1||pidstr!=std::to_string(pid))throw std::runtime_error("invalid supervisor PID");
  S expected=str(get(check.get(),"supervisor_starttime"));
  if(expected.empty()||portable_starttime(pid)!=expected)throw std::runtime_error("portable supervisor no longer matches recorded process; refusing to signal reused PID");
  if(kill(-pid,SIGTERM)!=0&&errno!=ESRCH)throw std::runtime_error("cannot stop portable job");
  return job_status(id);
 }
 require_ok(job_exec({"/usr/bin/systemctl","--user","stop",id+".service"}),"stop");return job_status(id);}
static J* list_jobs(){J* r=json_object_new_array();for(const auto& entry:std::filesystem::directory_iterator(jobs_dir())){
 S name=entry.path().filename().string();if(!entry.is_regular_file()||!name.ends_with(".json"))continue;
 S id=name.substr(0,name.size()-5);if(valid_job(id))json_object_array_add(r,js(id));
 if(json_object_array_length(r)>=256)break;
 }return r;}

static J* job_logs(J* a){
 S id=str(get(a,"id"));JP check(job_status(id),json_object_put);
 J* n=get(a,"bytes");int bytes=n?json_object_get_int(n):16384;
 if((n&&!json_object_is_type(n,json_type_int))||bytes<1||bytes>65536)throw std::runtime_error("invalid bytes");
 S path=jobs_dir()+"/"+id+".log";std::ifstream f(path,std::ios::binary);
 S output;if(f){f.seekg(0,std::ios::end);auto size=f.tellg();if(size>0){auto begin=std::max<std::streamoff>(0,std::streamoff(size)-bytes);f.seekg(begin);output.assign(std::istreambuf_iterator<char>(f),{});}}
 J* r=json_object_new_object();add(r,"id",js(id));add(r,"output",js(output));add(r,"truncated",json_object_new_boolean(f&&std::filesystem::file_size(path)>(size_t)bytes));return r;
}
