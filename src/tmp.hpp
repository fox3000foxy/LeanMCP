#pragma once
#include <sys/stat.h>
#include <dirent.h>
#include <ctime>
static bool eligible(const struct stat& s){return S_ISREG(s.st_mode)&&s.st_uid==geteuid()&&s.st_nlink==1&&time(nullptr)-std::max({s.st_atime,s.st_mtime,s.st_ctime})>=7*86400;}
static J* tmp_error(const S& msg){J* r=json_object_new_object();add(r,"error",js(msg));return r;}
static J* inspect_tmp_native(){
 DIR* d=opendir("/tmp");if(!d)throw std::runtime_error("Cannot open /tmp");
 std::vector<std::pair<S,struct stat>> rows;while(auto* e=readdir(d)){S n=e->d_name;if(n=="."||n=="..")continue;struct stat s{};if(!fstatat(dirfd(d),n.c_str(),&s,AT_SYMLINK_NOFOLLOW))rows.emplace_back(n,s);}closedir(d);
 std::sort(rows.begin(),rows.end(),[](auto& a,auto& b){return a.second.st_blocks>b.second.st_blocks;});
 J* r=json_object_new_object();J* arr=json_object_new_array();for(size_t i=0;i<std::min(size_t(100),rows.size());i++){auto& [n,s]=rows[i];J* x=json_object_new_object();add(x,"name",js(n));add(x,"bytes",json_object_new_int64(s.st_blocks*512));add(x,"directory",json_object_new_boolean(S_ISDIR(s.st_mode)));add(x,"eligible",json_object_new_boolean(eligible(s)));add(x,"inode",json_object_new_uint64(s.st_ino));add(x,"device",json_object_new_uint64(s.st_dev));json_object_array_add(arr,x);}add(r,"entries",arr);add(r,"note",js("Directory sizes are not recursive. Only old owned regular files are eligible."));return r;
}
static J* cleanup_tmp_native(J* a){
 S n=str(get(a,"name"));J* i=get(a,"inode"),*v=get(a,"device"),*dry=get(a,"dry_run");
 if(n.empty()||n=="."||n==".."||n.find('/')!=S::npos||n.find('\0')!=S::npos||!i||!v||!json_object_is_type(i,json_type_int)||!json_object_is_type(v,json_type_int)||(dry&&!json_object_is_type(dry,json_type_boolean)))throw std::runtime_error("Invalid cleanup parameters");
 int fd=open("/tmp",O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);if(fd<0)throw std::runtime_error("Cannot open /tmp");
 struct Guard{int fd;~Guard(){close(fd);}} guard{fd};struct stat s{};
 auto match=[&](struct stat& st){return !fstatat(fd,n.c_str(),&st,AT_SYMLINK_NOFOLLOW)&&eligible(st)&&st.st_ino==json_object_get_uint64(i)&&st.st_dev==json_object_get_uint64(v);};
 if(!match(s))return tmp_error("File changed or is not eligible");
 bool preview=!dry||json_object_get_boolean(dry);
 if(!preview){JP check(run_process({"/usr/bin/lsof","-t","--","/tmp/"+n},"/tmp",10,true),json_object_put);if(json_object_get_int(get(check.get(),"exit_code"))!=1||json_object_get_boolean(get(check.get(),"timed_out"))||!str(get(check.get(),"stdout")).empty()||!str(get(check.get(),"stderr")).empty())return tmp_error("Open file or inconclusive lsof check");if(!match(s))return tmp_error("File changed");if(unlinkat(fd,n.c_str(),0))return tmp_error("Removal failed");}
 J* r=json_object_new_object();add(r,preview?"would_remove":"removed",js(n));add(r,"allocated_bytes",json_object_new_int64(s.st_blocks*512));return r;
}
