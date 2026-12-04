#include <json-c/json.h>
#include <openssl/crypto.h>
#include <openssl/rand.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <unistd.h>
#include <algorithm>
#include <atomic>
#include <charconv>
#include <csignal>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <memory>
#include <poll.h>
#include <chrono>
using S=std::string;
using J=json_object;
using JP=std::unique_ptr<J,decltype(&json_object_put)>;
static volatile sig_atomic_t running=1;
static std::atomic<int> active{0};
static std::mutex mu;
static std::map<S,std::chrono::steady_clock::time_point> sessions;
static S token,tools;
static void stop(int){running=0;}
static J* get(J* j,const char* k){J* v=nullptr; if(j)json_object_object_get_ex(j,k,&v);return v;}
static S str(J* j){return j&&json_object_is_type(j,json_type_string)?json_object_get_string(j):"";}
static void add(J* j,const char* k,J* v){json_object_object_add(j,k,v);}
static J* js(const S& s){
 S clean;for(size_t i=0;i<s.size();){unsigned c=(unsigned char)s[i];size_t n=c<128?1:c>=194&&c<=223?2:c>=224&&c<=239?3:c>=240&&c<=244?4:0;bool ok=n&&i+n<=s.size();for(size_t k=1;ok&&k<n;k++)ok=((unsigned char)s[i+k]&192)==128;if(ok&&n>=3){unsigned b=(unsigned char)s[i+1];ok=!(c==224&&b<160)&&!(c==237&&b>=160)&&!(c==240&&b<144)&&!(c==244&&b>=144);}if(ok){clean.append(s,i,n);i+=n;}else{clean+="\xef\xbf\xbd";i++;}}return json_object_new_string_len(clean.data(),clean.size());}
// Work around json-c 0.18 strict parsing of raw non-ASCII bytes.
// Escape valid Unicode scalars inside JSON strings without changing their value.
static bool ascii_json(const S& input,S& out){
 bool quoted=false,escaped=false;
 const char* hex="0123456789abcdef";
 auto emit=[&](unsigned v){out+="\\u";for(int shift=12;shift>=0;shift-=4)out+=hex[(v>>shift)&15];};
 out.reserve(input.size());
 for(size_t i=0;i<input.size();){
  unsigned c=(unsigned char)input[i++];
  if(c<128){
   out+=char(c);
   if(quoted){if(escaped)escaped=false;else if(c=='\\')escaped=true;else if(c=='"')quoted=false;}
   else if(c=='"')quoted=true;
   continue;
  }
  if(!quoted||escaped)return false;
  unsigned n=c>=194&&c<=223?2:c>=224&&c<=239?3:c>=240&&c<=244?4:0;
  if(!n||i+n-1>input.size())return false;
  unsigned v=c&((1u<<(7-n))-1);
  for(unsigned k=1;k<n;k++){unsigned b=(unsigned char)input[i++];if((b&192)!=128)return false;v=(v<<6)|(b&63);}
  if(v<(n==2?128u:n==3?2048u:65536u)||v>0x10ffff||(v>=0xd800&&v<=0xdfff))return false;
  if(v<=0xffff)emit(v);else{v-=0x10000;emit(0xd800+(v>>10));emit(0xdc00+(v&1023));}
 }
 return true;
}
static S dump(J* j){return json_object_to_json_string_ext(j,JSON_C_TO_STRING_PLAIN);}
static S lower(S s){for(char& c:s)c=std::tolower((unsigned char)c);return s;}
static S trim(S s){auto a=s.find_first_not_of(" \t\r\n");if(a==S::npos)return "";return s.substr(a,s.find_last_not_of(" \t\r\n")-a+1);}
static bool sendall(int fd,const S& s){size_t i=0;while(i<s.size()){auto n=send(fd,s.data()+i,s.size()-i,MSG_NOSIGNAL);if(n<=0)return false;i+=n;}return true;}
static void reply(int fd,int code,const S& body="",const S& type="text/plain",const S& extra=""){
 S reason=code==200?"OK":code==202?"Accepted":code==400?"Bad Request":code==401?"Unauthorized":code==403?"Forbidden":code==404?"Not Found":code==405?"Method Not Allowed":code==406?"Not Acceptable":code==415?"Unsupported Media Type":code==503?"Service Unavailable":"Error";
 sendall(fd,"HTTP/1.1 "+std::to_string(code)+" "+reason+"\r\nContent-Type: "+type+"\r\nCache-Control: no-store\r\nConnection: close\r\nContent-Length: "+std::to_string(body.size())+"\r\n"+extra+"\r\n"+body);
}
static S decode(const S& s){S out;for(size_t i=0;i<s.size();i++){if(s[i]=='+' )out+=' ';else if(s[i]=='%'&&i+2<s.size()){unsigned v=0;auto r=std::from_chars(s.data()+i+1,s.data()+i+3,v,16);if(r.ec!=std::errc{}||r.ptr!=s.data()+i+3)return "";out+=char(v);i+=2;}else out+=s[i];}return out;}
static bool auth(const S& path){auto p=path.find('?');if(p==S::npos)return false;std::istringstream q(path.substr(p+1));S f,v;int fields=0,count=0;while(std::getline(q,f,'&')){if(++fields>16)return false;auto eq=f.find('=');if(eq!=S::npos&&decode(f.substr(0,eq))=="token"){auto x=decode(f.substr(eq+1));if(!x.empty()){v=x;count++;}}}return count==1&&v.size()==token.size()&&CRYPTO_memcmp(v.data(),token.data(),token.size())==0;}
static S sid(){unsigned char b[16];if(RAND_bytes(b,16)!=1)return "";const char* h="0123456789abcdef";S s;for(auto c:b){s+=h[c>>4];s+=h[c&15];}return s;}
#include "runner.hpp"
static void handle(int fd){
 timeval tv{5,0};setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&tv,sizeof(tv));setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&tv,sizeof(tv));
 S data;char buf[8192];size_t end;
 while((end=data.find("\r\n\r\n"))==S::npos){auto n=recv(fd,buf,sizeof(buf),0);if(n<=0)return;data.append(buf,n);if(data.size()>32768){reply(fd,400);return;}}
 std::istringstream in(data.substr(0,end));S method,path,version,line;in>>method>>path>>version;std::getline(in,line);std::map<S,S> headers;
 while(std::getline(in,line)){auto p=line.find(':');if(p==S::npos){reply(fd,400);return;}auto k=lower(trim(line.substr(0,p)));if(headers.count(k)){
    if(k=="accept" || k=="accept-encoding" || k=="cache-control"){
        headers[k]+=", "+trim(line.substr(p+1));
        continue;
    }
    std::cerr<<"HTTP 400: duplicate singleton header"<<std::endl;
    reply(fd,400,"Duplicate header");
    return;
}headers[k]=trim(line.substr(p+1));}
 if(!auth(path)){reply(fd,401,"Unauthorized");return;}if(path.substr(0,path.find('?'))!="/mcp"){reply(fd,404);return;}
 if(headers.count("transfer-encoding")){reply(fd,400);return;}
 S session=headers["mcp-session-id"];
 S pv=headers["mcp-protocol-version"];if(!pv.empty()&&pv!="2024-11-05"&&pv!="2025-03-26"&&pv!="2025-06-18"&&pv!="2025-11-25"){reply(fd,400,"Unsupported protocol version");return;}
 if(headers.count("origin")&&headers["origin"]!="https://mcp.fox3000foxy.com"&&headers["origin"]!="http://127.0.0.1"&&headers["origin"]!="http://localhost"){reply(fd,403,"Forbidden origin");return;}
 {std::lock_guard lock(mu);auto now=std::chrono::steady_clock::now();for(auto it=sessions.begin();it!=sessions.end();){if(now-it->second>std::chrono::minutes(30))it=sessions.erase(it);else ++it;}if(sessions.count(session))sessions[session]=now;}

 if(method=="DELETE"){std::lock_guard lock(mu);reply(fd,sessions.erase(session)?200:404);return;}
 if(method=="GET"){if(headers["accept"].find("text/event-stream")==S::npos){reply(fd,406);return;} {std::lock_guard lock(mu);if(!sessions.count(session)){reply(fd,404);return;}}
 // Optional standalone stream is not advertised: MCP permits HTTP 405.
 reply(fd,405);return;}
 if(method!="POST"){reply(fd,405);return;}
 if(headers["accept"].find("application/json")==S::npos||headers["accept"].find("text/event-stream")==S::npos){reply(fd,406);return;}
 if(trim(headers["content-type"].substr(0,headers["content-type"].find(';')))!="application/json"){reply(fd,415);return;}
 size_t len=0;auto cl=headers["content-length"];auto parsed=std::from_chars(cl.data(),cl.data()+cl.size(),len);if(parsed.ec!=std::errc{}||parsed.ptr!=cl.data()+cl.size()||len>262144){reply(fd,400);return;}
 S body=data.substr(end+4);while(body.size()<len){auto n=recv(fd,buf,std::min(sizeof(buf),len-body.size()),0);if(n<=0)return;body.append(buf,n);}body.resize(len);
 S normalized;if(!ascii_json(body,normalized)){reply(fd,400,"Invalid UTF-8");return;}
 auto* tok=json_tokener_new_ex(32);json_tokener_set_flags(tok,JSON_TOKENER_STRICT|JSON_TOKENER_VALIDATE_UTF8);JP req(json_tokener_parse_ex(tok,normalized.data(),normalized.size()),json_object_put);auto err=json_tokener_get_error(tok);json_tokener_free(tok);
 if(err!=json_tokener_success||!req||!json_object_is_type(req.get(),json_type_object)){
    std::cerr<<"HTTP 400: JSON parse error: "<<json_tokener_error_desc(err)<<std::endl;
    reply(fd,400,"Invalid JSON");
    return;
}
 S m=str(get(req.get(),"method"));J* id=get(req.get(),"id");if(str(get(req.get(),"jsonrpc"))!="2.0"||m.empty()){reply(fd,400);return;}
 if(m!="initialize"){std::lock_guard lock(mu);if(!sessions.count(session)){reply(fd,404);return;}}
 if(!id){reply(fd,202);return;}
 JP out(json_object_new_object(),json_object_put);add(out.get(),"jsonrpc",js("2.0"));add(out.get(),"id",json_object_get(id));J* result=json_object_new_object();S extra;
 if(m=="initialize"){
  S pv=str(get(get(req.get(),"params"),"protocolVersion"));if(pv!="2024-11-05"&&pv!="2025-03-26"&&pv!="2025-06-18"&&pv!="2025-11-25")pv="2025-11-25";
  session=sid();{std::lock_guard lock(mu);
   if(session.empty()){std::cerr<<"MCP session ID generation failed"<<std::endl;json_object_put(result);reply(fd,503);return;}
   if(sessions.size()>=128){
    auto oldest=std::min_element(sessions.begin(),sessions.end(),[](const auto& a,const auto& b){return a.second<b.second;});
    if(oldest!=sessions.end()){sessions.erase(oldest);std::cerr<<"MCP session limit reached: evicted least recently used session"<<std::endl;}
   }
   sessions[session]=std::chrono::steady_clock::now();
  }
  extra="Mcp-Session-Id: "+session+"\r\n";add(result,"protocolVersion",js(pv));add(result,"capabilities",json_tokener_parse("{\"tools\":{\"listChanged\":false}}"));add(result,"serverInfo",json_tokener_parse("{\"name\":\"Linux diagnostics\",\"version\":\"0.1.4-native-dev\"}"));
 }else if(m=="tools/list"){add(result,"tools",json_tokener_parse(tools.c_str()));}
 else if(m=="tools/call"){ J* value=nullptr;bool error=false;try{value=call_tool(get(req.get(),"params"));}catch(const std::exception& e){error=true;value=js(e.what());} J* content=json_object_new_array();J* item=json_object_new_object();add(item,"type",js("text"));add(item,"text",js(error?str(value):dump(value)));json_object_array_add(content,item);add(result,"content",content);add(result,"isError",json_object_new_boolean(error));if(!error)add(result,"structuredContent",value);else json_object_put(value);}
 else if(m!="ping"){json_object_put(result);result=nullptr;J* e=json_object_new_object();add(e,"code",json_object_new_int(-32601));add(e,"message",js("Method not implemented"));add(out.get(),"error",e);}
 if(result)add(out.get(),"result",result);
 reply(fd,200,"event: message\r\ndata: "+dump(out.get())+"\r\n\r\n","text/event-stream",extra);
}
int main(int argc,char** argv){
 if(geteuid()==0)return 1;
 const char* t=getenv("MCP_TOKEN");if(!t||S(t).size()<43){std::cerr<<"Missing strong test token\n";return 1;}token=t;
 std::ifstream f("tools.json");tools=S(std::istreambuf_iterator<char>(f),{});JP schema(json_tokener_parse(tools.c_str()),json_object_put);if(!schema||!json_object_is_type(schema.get(),json_type_array))return 1;
 if(!getenv("MCP_ENABLE_SHELL")||S(getenv("MCP_ENABLE_SHELL"))!="1"){for(size_t i=0;i<json_object_array_length(schema.get());i++){if(str(get(json_object_array_get_idx(schema.get(),i),"name"))=="execute_shell"){json_object_array_del_idx(schema.get(),i,1);break;}}tools=dump(schema.get());}
 int port=argc>1?atoi(argv[1]):8766;if(port<1024||port>65535)return 1;
 int fd=socket(AF_INET,SOCK_STREAM|SOCK_CLOEXEC,0);if(fd<0)return 1;int reuse=1;setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&reuse,sizeof(reuse));sockaddr_in a{};a.sin_family=AF_INET;a.sin_port=htons(port);a.sin_addr.s_addr=htonl(INADDR_LOOPBACK);if(bind(fd,(sockaddr*)&a,sizeof(a))||listen(fd,32)){perror("bind/listen");return 1;}
 signal(SIGTERM,stop);signal(SIGINT,stop);std::cout<<"Native MCP experimental on 127.0.0.1:"<<port<<std::endl;
 while(running){fd_set fs;FD_ZERO(&fs);FD_SET(fd,&fs);timeval tv{1,0};if(select(fd+1,&fs,nullptr,nullptr,&tv)<=0)continue;int c=accept4(fd,nullptr,nullptr,SOCK_CLOEXEC);if(c<0)continue;while(running&&active.load()>=16)std::this_thread::sleep_for(std::chrono::milliseconds(10));if(!running){close(c);break;}active++;std::thread([c]{try{handle(c);}catch(const std::exception& e){std::cerr<<"MCP request exception: "<<e.what()<<std::endl;}catch(...){std::cerr<<"MCP request unknown exception"<<std::endl;}close(c);active--;}).detach();}
 close(fd);while(active)std::this_thread::sleep_for(std::chrono::milliseconds(20));
}
