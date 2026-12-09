#pragma once
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>
#include <cstring>
#include <cstdlib>
#include <cstdint>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>
#include <map>
#include <regex>
#include <algorithm>
#include <fstream>
namespace fs = std::filesystem;
using Strings = std::vector<std::string>;
using Env = std::map<std::string, std::string>;
extern char **environ;
constexpr size_t MAX_PACKET = 65536;
inline std::string env(const char *k) { const char *v = getenv(k); return v ? v : ""; }
inline std::string err(const std::string &what) { return what + ": " + strerror(errno); }
inline bool valid_name(const std::string &s) { return s.size() <= 80 && std::regex_match(s, std::regex("[A-Za-z0-9][A-Za-z0-9_.-]*")); }
inline bool valid_key(const std::string &s) { return std::regex_match(s, std::regex("[A-Za-z_][A-Za-z0-9_]*")); }
inline std::string trim(const std::string &s) { auto a=s.find_first_not_of(" \t\r\n"); return a==std::string::npos ? "" : s.substr(a,s.find_last_not_of(" \t\r\n")-a+1); }
inline Env get_env() { Env e; for (char **p=environ; *p; ++p) {std::string s=*p; auto i=s.find('='); if(i!=std::string::npos) e[s.substr(0,i)]=s.substr(i+1); } return e; }
inline std::string quote(const std::string &s) { std::string r="'"; for(char c:s) { if(c=='\'') r+="'\\''"; else r+=c; } return r+"'"; }
inline std::string encode(const Strings &v) { std::string s; for(auto &x:v) {s+=x; s+='\0';} if(s.size()>MAX_PACKET) throw std::runtime_error("IPC packet too large"); return s; }
inline Strings decode(const std::string &s) { Strings v; size_t i=0; while(i<s.size()) { auto n=s.find('\0',i); if(n==std::string::npos) throw std::runtime_error("invalid IPC packet"); v.push_back(s.substr(i,n-i)); i=n+1; } return v; }
inline void private_dir(const fs::path &p) { if(mkdir(p.c_str(),0700)<0 && errno!=EEXIST) throw std::runtime_error(err("mkdir "+p.string())); struct stat st{}; if(lstat(p.c_str(),&st)<0 || !S_ISDIR(st.st_mode) || st.st_uid!=getuid() || (st.st_mode&077)!=0) throw std::runtime_error("not a private user directory (0700 required): "+p.string()); }
inline std::string display_key() { auto s=env("DISPLAY"); if(s.empty()) return "standalone"; auto i=s.rfind(':'); if(i!=std::string::npos) {auto dot=s.find('.',i); if(dot!=std::string::npos && dot+1<s.size() && std::all_of(s.begin()+dot+1,s.end(),[](char c){return c>='0'&&c<='9';})) s.resize(dot);} uint64_t h=14695981039346656037ULL; for(unsigned char c:s) {h^=c;h*=1099511628211ULL;} std::ostringstream o;o<<"display-"<<std::hex<<std::setw(16)<<std::setfill('0')<<h;return o.str(); }
struct Paths {
    fs::path runtime,config,state,logs,socket,lock;
    Paths() { auto home=env("HOME"); if(home.empty() || home[0]!='/') throw std::runtime_error("HOME must be absolute"); auto c=env("XDG_CONFIG_HOME"),s=env("XDG_STATE_HOME"),r=env("XDG_RUNTIME_DIR"); if(c.empty() || c[0]!='/') c=home+"/.config";if(s.empty() || s[0]!='/') s=home+"/.local/state";config=fs::path(c)/"tde-services";state=fs::path(s)/"tde-services";logs=state/display_key();if(!r.empty() && r[0]=='/') {struct stat st{};if(lstat(r.c_str(),&st)==0 && S_ISDIR(st.st_mode) && st.st_uid==getuid() && !(st.st_mode&077)) runtime=fs::path(r)/"tde-services"; } if(runtime.empty()) runtime=fs::path("/tmp")/("tde-services-"+std::to_string(getuid()));runtime/=display_key();socket=runtime/"control.sock";lock=runtime/"daemon.lock";}
    void prepare() const { private_dir(runtime.parent_path()); private_dir(runtime);fs::create_directories(config.parent_path());private_dir(config);private_dir(config/"services");private_dir(config/"overrides");fs::create_directories(state.parent_path());private_dir(state);private_dir(logs); }
    fs::path log(const std::string &name) const { if(!valid_name(name)) throw std::runtime_error("invalid service name");return logs/(name+".log"); }
};
inline sockaddr_un address(const fs::path &p) { sockaddr_un a{}; a.sun_family=AF_UNIX; auto s=p.string(); if(s.size()>=sizeof(a.sun_path)) throw std::runtime_error("IPC socket path too long: "+s); memcpy(a.sun_path,s.c_str(),s.size()+1);return a; }
inline void send_packet(int fd,const std::string &s) { ssize_t n=send(fd,s.data(),s.size(),MSG_NOSIGNAL);if(n<0 || static_cast<size_t>(n)!=s.size()) throw std::runtime_error(err("IPC send")); }
inline std::string recv_packet(int fd) { std::string s(MAX_PACKET,'\0');ssize_t n=recv(fd,s.data(),s.size(),MSG_TRUNC);if(n<=0) throw std::runtime_error(n==0?"IPC peer closed":err("IPC receive"));if(static_cast<size_t>(n)>s.size()) throw std::runtime_error("IPC packet too large");s.resize(n);return s; }
inline std::string replace_home(std::string s,const std::string &home) { std::string r; for(size_t i=0;i<s.size();++i) { if(s[i]=='%' && i+1<s.size()) { if(s[i+1]=='h') {r+=home;++i;continue;} if(s[i+1]=='%') {r+='%';++i;continue;} }r+=s[i]; }return r; }
