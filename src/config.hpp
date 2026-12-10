#pragma once
#include "common.hpp"
#include <functional>
struct Spec {
    std::string title, description, working;
    std::string type="simple", tray_mode="none", tray_icon, tray_window, tray_class, tray_instance;
    bool tray_start_hidden=true, tray_ontop=false;
    Strings args, required, after;
    Env vars;
    std::string restart="no";
    int delay=2, limit=5, interval=60, timeout=5, keep=3, autostart_delay=0;
    size_t maxsize=5*1024*1024;
    bool autostart=false, logging=true;
};
inline int number(const std::string &s,int min,int max) { size_t n=0;long long v=std::stoll(s,&n);if(n!=s.size() || v<min || v>max) throw std::runtime_error("invalid number: "+s);return static_cast<int>(v); }
inline bool boolean(const std::string &s) { if(s=="true"||s=="yes"||s=="1") return true;if(s=="false"||s=="no"||s=="0") return false;throw std::runtime_error("invalid boolean: "+s); }
inline size_t bytes(std::string s) { size_t mul=1;if(!s.empty() && (s.back()=='K'||s.back()=='M'||s.back()=='G')) {mul=s.back()=='K'?1024:s.back()=='M'?1024*1024:1024ULL*1024*1024;s.pop_back();} size_t v=static_cast<size_t>(number(s,1,1024*1024*1024))*mul;if(v<1024||v>1024ULL*1024*1024) throw std::runtime_error("MaxSize must be between 1K and 1G (use K, M or G suffix)");return v; }
// Shell-like quoting, but no shell, expansion, globbing, substitution or operators.
inline Strings argv_parse(const std::string &s) { Strings a;std::string w;char q=0;bool started=false;for(size_t i=0;i<s.size();++i) {char c=s[i];if(c=='\\' && q!='\'') {if(++i==s.size()) throw std::runtime_error("trailing backslash in ExecStart");w+=s[i];started=true;} else if(q) {if(c==q) q=0;else w+=c;} else if(c=='\''||c=='"') {q=c;started=true;} else if(c==' '||c=='\t') {if(started) {a.push_back(w);w.clear();started=false;}} else {w+=c;started=true;} }if(q) throw std::runtime_error("unclosed quote in ExecStart");if(started) a.push_back(w);if(a.empty()||a[0].empty()) throw std::runtime_error("empty ExecStart");return a; }
// Dependencies use service identifiers (the filename without .service), not display names.
inline Strings dependency_ids(std::string value) {
    std::replace(value.begin(),value.end(),',',' ');
    std::istringstream input(value);Strings ids;std::string id;
    while(input>>id) {
        if(!valid_name(id))throw std::runtime_error("invalid dependency identifier: "+id);
        if(std::find(ids.begin(),ids.end(),id)!=ids.end())throw std::runtime_error("duplicate dependency: "+id);
        ids.push_back(id);
    }
    return ids;
}
inline std::string join_ids(const Strings &ids) {
    std::string value;for(const auto &id:ids){if(!value.empty())value+=' ';value+=id;}return value;
}
inline Spec parse_spec(std::istream &in,const fs::path &p) { Spec c;c.title=p.stem();std::string line,section;unsigned ln=0;std::map<std::string,bool> seen;while(std::getline(in,line)) {++ln;line=trim(line);if(line.empty()||line[0]=='#'||line[0]==';') continue;try {if(line.front()=='['&&line.back()==']') {section=line.substr(1,line.size()-2);if(section!="Service"&&section!="Session"&&section!="Logging"&&section!="Tray") throw std::runtime_error("unknown section "+section);continue;}auto eq=line.find('=');if(eq==std::string::npos) throw std::runtime_error("expected key=value");auto k=trim(line.substr(0,eq)),v=trim(line.substr(eq+1));auto full=section+"."+k;if(full!="Service.Environment" && !seen.emplace(full,true).second) throw std::runtime_error("duplicate key "+full);
        if(full=="Service.Name") c.title=v;else if(full=="Service.Description") c.description=v;else if(full=="Service.Type") {if(v!="simple"&&v!="desktop"&&v!="oneshot") throw std::runtime_error("unknown Service.Type (expected simple, desktop or oneshot)");c.type=v;}else if(full=="Service.Requires") c.required=dependency_ids(v);else if(full=="Service.After") c.after=dependency_ids(v);else if(full=="Service.ExecStart") c.args=argv_parse(v);else if(full=="Service.WorkingDirectory") c.working=v;else if(full=="Service.Restart") {if(v!="no"&&v!="on-failure"&&v!="always") throw std::runtime_error("unknown Restart policy");c.restart=v;}else if(full=="Service.RestartDelay") c.delay=number(v,1,3600);else if(full=="Service.RestartLimit") c.limit=number(v,1,100);else if(full=="Service.RestartInterval") c.interval=number(v,1,86400);else if(full=="Service.StopTimeout") c.timeout=number(v,1,30);else if(full=="Service.Environment") {auto n=v.find('=');if(n==std::string::npos||!valid_key(v.substr(0,n))) throw std::runtime_error("expected Environment=KEY=value");c.vars[v.substr(0,n)]=v.substr(n+1);}else if(full=="Session.Autostart") c.autostart=boolean(v);else if(full=="Session.AutostartDelay") c.autostart_delay=number(v,0,3600);else if(full=="Tray.Mode") {if(v!="none"&&v!="native"&&v!="proxy") throw std::runtime_error("unknown Tray.Mode (expected none, native or proxy)");c.tray_mode=v;}else if(full=="Tray.Icon") c.tray_icon=v;else if(full=="Tray.WindowMatch") {if(!v.empty())(void)std::regex(v);c.tray_window=v;}else if(full=="Tray.WindowClass") c.tray_class=v;else if(full=="Tray.WindowInstance") c.tray_instance=v;else if(full=="Tray.MatchProcess") {if(!boolean(v))throw std::runtime_error("Tray.MatchProcess cannot be disabled");}else if(full=="Tray.StartHidden") c.tray_start_hidden=boolean(v);else if(full=="Tray.OnTop") c.tray_ontop=boolean(v);else if(full=="Logging.Enabled") c.logging=boolean(v);else if(full=="Logging.MaxSize") c.maxsize=bytes(v);else if(full=="Logging.KeepFiles") c.keep=number(v,0,20);else throw std::runtime_error("unknown key "+full);
    } catch(const std::exception &e) {throw std::runtime_error(p.string()+":"+std::to_string(ln)+": "+e.what());}}
    if(c.type=="oneshot"&&c.restart=="always") throw std::runtime_error(p.string()+": Type=oneshot does not support Restart=always (use no or on-failure)");
    if(c.args.empty()) throw std::runtime_error(p.string()+": ExecStart is required");
    if(c.tray_mode!="none" && c.type!="desktop") throw std::runtime_error(p.string()+": Tray.Mode requires Service.Type=desktop");
    if(c.tray_mode!="proxy") {
        for(const auto &key : {std::string("Tray.Icon"), std::string("Tray.WindowMatch"), std::string("Tray.WindowClass"), std::string("Tray.WindowInstance"), std::string("Tray.MatchProcess"), std::string("Tray.StartHidden"), std::string("Tray.OnTop")})
            if(seen.count(key)) throw std::runtime_error(p.string()+": "+key+" requires Tray.Mode=proxy");
    }
    return c; }
inline Spec load_spec(const fs::path &p) { std::ifstream in(p);if(!in) throw std::runtime_error("cannot read "+p.string());return parse_spec(in,p); }
inline std::string find_program(const std::string &name,const Env &environment) {
    if(name.empty()) return {};
    if(name.find('/')!=std::string::npos) return access(name.c_str(),X_OK)==0?name:std::string();
    std::vector<std::string> dirs;
    auto append_path=[&](const std::string &value) { size_t start=0;while(start<=value.size()){size_t end=value.find(':',start);std::string dir=value.substr(start,end==std::string::npos?std::string::npos:end-start);if(!dir.empty())dirs.push_back(dir);if(end==std::string::npos)break;start=end+1;} };
    auto path=environment.find("PATH");if(path!=environment.end())append_path(path->second);
    for(const auto &key : {std::string("TDEDIR")}) {auto it=environment.find(key);if(it!=environment.end()&&!it->second.empty())dirs.push_back(it->second+"/bin");}
    auto tdedirs=environment.find("TDEDIRS");if(tdedirs!=environment.end()){size_t start=0;while(start<=tdedirs->second.size()){size_t end=tdedirs->second.find(':',start);std::string dir=tdedirs->second.substr(start,end==std::string::npos?std::string::npos:end-start);if(!dir.empty())dirs.push_back(dir+"/bin");if(end==std::string::npos)break;start=end+1;}}
    dirs.push_back("/opt/trinity/bin");dirs.push_back("/usr/local/bin");dirs.push_back("/usr/bin");
    for(const auto &dir:dirs){auto candidate=(fs::path(dir)/name).string();if(access(candidate.c_str(),X_OK)==0)return candidate;}
    return {};
}
inline Strings launch_argv(const Spec &s,const std::string &home,const Env &) {
    Strings command=s.args;
    for(auto &arg:command)arg=replace_home(arg,home);
    return command;
}
inline Strings proxy_argv(const Spec &s,const std::string &home,const Env &environment,uint32_t wid,bool hidden) {
    if(!wid)throw std::runtime_error("proxy requires a verified X11 window ID");
    auto helper=find_program("ksystraycmd",environment);
    if(helper.empty())throw std::runtime_error("Tray.Mode=proxy requires ksystraycmd (install the TDE tdebase-trinity-bin package)");
    Strings result{helper};
    if(hidden)result.push_back("--hidden");
    result.push_back("--wid");result.push_back(std::to_string(wid));
    if(!s.tray_icon.empty()){result.push_back("--icon");result.push_back(replace_home(s.tray_icon,home));result.push_back("--ownicon");}
    if(s.tray_ontop)result.push_back("--ontop");
    return result;
}
using Specs=std::map<std::string,Spec>;
// Validate the combined ordering graph even when an entry is disabled. A
// Requires edge also implies start ordering. Reject the entire candidate set
// before it can replace the live definitions, including on removal.
inline void validate_dependencies(const Specs &specs) {
    std::map<std::string,int> color;
    Strings path;
    std::function<void(const std::string &)> visit=[&](const std::string &id) {
        if(color[id]==2)return;
        if(color[id]==1) {
            auto begin=std::find(path.begin(),path.end(),id);std::string cycle;
            for(auto i=begin;i!=path.end();++i)cycle+=*i+" -> ";
            throw std::runtime_error("dependency cycle: "+cycle+id);
        }
        color[id]=1;path.push_back(id);
        const auto &s=specs.at(id);
        auto edge=[&](const std::string &target,const char *kind) {
            if(!specs.count(target))throw std::runtime_error(id+": "+kind+" references unknown service: "+target);
            visit(target);
        };
        for(const auto &target:s.required)edge(target,"Requires");
        for(const auto &target:s.after)edge(target,"After");
        path.pop_back();color[id]=2;
    };
    for(const auto &[id,s]:specs)visit(id);
}
inline Specs read_specs(const fs::path &dir,const fs::path &skip={}) {
    Specs out;
    for(const auto &entry:fs::directory_iterator(dir)) {
        if(entry.path().extension()!=".service"||entry.path()==skip)continue;
        if(!entry.is_regular_file())throw std::runtime_error("not a regular service file: "+entry.path().string());
        auto id=entry.path().stem().string();if(!valid_name(id))throw std::runtime_error("invalid service name: "+id);
        out.emplace(id,load_spec(entry.path()));
    }
    return out;
}
inline Specs load_specs(const Paths &p) {
    auto out=read_specs(p.config/"services");validate_dependencies(out);return out;
}
inline bool enabled(const Paths &p,const std::string &id,const Spec &s) { std::ifstream in(p.config/"overrides"/id);if(!in) return s.autostart;std::string v;std::getline(in,v);return boolean(v); }
inline void set_enabled(const Paths &p,const std::string &id,bool on) { auto dst=p.config/"overrides"/id;auto tmp=dst.string()+".tmp-XXXXXX";std::vector<char> buf(tmp.begin(),tmp.end());buf.push_back(0);int fd=mkstemp(buf.data());if(fd<0) throw std::runtime_error(err("create override"));const char *v=on?"true\n":"false\n";size_t len=strlen(v);bool ok=write(fd,v,len)==static_cast<ssize_t>(len);if(close(fd)<0) ok=false;if(ok && rename(buf.data(),dst.c_str())==0) return;unlink(buf.data());throw std::runtime_error("cannot write enable override"); }
