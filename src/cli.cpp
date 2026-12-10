#include "common.hpp"
#include <sys/time.h>
#ifndef TDESVC_VERSION
#define TDESVC_VERSION "unknown"
#endif
static void usage(){std::cout<<"tdesvc " TDESVC_VERSION "\n"
"  list | daemon-status | reload | shutdown | environment\n"
"  start|stop|restart|status|enable|disable SERVICE\n"
"  new|remove SERVICE\n"
"  logs [-f] SERVICE\n"
"  import-environment NAME [NAME ...]\n"
"  paths | --version | --help\n";}
static std::string request(const Paths &p,const Strings &a){int fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);if(fd<0)throw std::runtime_error(err("socket"));try{struct timeval timeout{5,0};setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&timeout,sizeof(timeout));setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof(timeout));auto addr=address(p.socket);if(connect(fd,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))<0)throw std::runtime_error(err("connect "+p.socket.string()));send_packet(fd,encode(a));auto b=decode(recv_packet(fd));close(fd);fd=-1;if(b.size()!=2)throw std::runtime_error("invalid IPC response");if(b[0]!="ok")throw std::runtime_error(b[1]);return b[1];}catch(...){if(fd>=0)close(fd);throw;}}
// Publish a complete definition without replacing an existing file, even if
// another CLI instance creates the same service concurrently.
static void new_service(const Paths &p,const std::string &name) {
    if(!valid_name(name)) throw std::runtime_error("invalid service name");
    fs::create_directories(p.config.parent_path());
    private_dir(p.config);
    auto dir=p.config/"services";
    private_dir(dir);
    auto dst=dir/(name+".service");
    const std::string body=
        "[Service]\nName="+name+"\n"
        "Description=\n"
        "# Type=simple (default), desktop (GUI), or oneshot (complete on exit 0).\n"
        "# Replace this no-op with the foreground command to supervise.\n"
        "ExecStart=/bin/true\n"
        "WorkingDirectory=%h\n"
        "# Environment=KEY=value\n"
        "# Requires=another-service\n"
        "# After=another-service\n"
        "Restart=no\n"
        "RestartDelay=2\n"
        "RestartLimit=5\n"
        "RestartInterval=60\n"
        "StopTimeout=5\n"
        "# Type=desktop\n\n"
        "# GUI tray options (uncomment the Type line above and this section).\n"
        "# [Tray]\n"
        "# Mode=proxy\n"
        "# Icon=utilities-terminal\n"
        "# MatchProcess=true\n"
        "# WindowClass=MyApplication\n"
        "# WindowInstance=myapplication\n"
        "# WindowMatch=^My Application$\n"
        "# StartHidden=true\n"
        "# OnTop=false\n\n"
        "[Session]\nAutostart=false\nAutostartDelay=0\n\n"
        "[Logging]\nEnabled=true\nMaxSize=5M\nKeepFiles=3\n";
    auto pattern=(dir/".new-XXXXXX").string();
    std::vector<char> tmp(pattern.begin(),pattern.end());
    tmp.push_back(0);
    int fd=mkstemp(tmp.data());
    if(fd<0) throw std::runtime_error(err("create service template"));
    try {
        size_t pos=0;
        while(pos<body.size()) {
            ssize_t n=write(fd,body.data()+pos,body.size()-pos);
            if(n<0 && errno==EINTR) continue;
            if(n<=0) throw std::runtime_error(err("write service template"));
            pos+=static_cast<size_t>(n);
        }
        int result=close(fd);
        fd=-1;
        if(result<0) throw std::runtime_error(err("close service template"));
        if(link(tmp.data(),dst.c_str())<0) {
            if(errno==EEXIST) throw std::runtime_error("service already exists: "+dst.string());
            throw std::runtime_error(err("create "+dst.string()));
        }
    } catch(...) {
        if(fd>=0) close(fd);
        unlink(tmp.data());
        throw;
    }
    unlink(tmp.data());
    std::cout<<dst.string()<<'\n';
}
// Removal is performed only against a live supervisor. Hide the definition,
// ask the daemon to reload (which rejects active/queued services), and
// restore it without overwriting a concurrent replacement if reload fails.
static void remove_service(const Paths &p,const std::string &name) {
    if(!valid_name(name)) throw std::runtime_error("invalid service name");
    (void)request(p,{"daemon-status"});
    auto dst=p.config/"services"/(name+".service");
    struct stat st{};
    if(lstat(dst.c_str(),&st)<0) throw std::runtime_error(err("open "+dst.string()));
    if(!S_ISREG(st.st_mode)) throw std::runtime_error("not a regular definition: "+dst.string());
    auto pattern=(dst.parent_path()/".remove-XXXXXX").string();
    std::vector<char> tmp(pattern.begin(),pattern.end());tmp.push_back(0);
    int fd=mkstemp(tmp.data());
    if(fd<0) throw std::runtime_error(err("reserve removal backup"));
    if(close(fd)<0) {unlink(tmp.data());throw std::runtime_error("cannot close removal backup");}
    if(rename(dst.c_str(),tmp.data())<0) {
        auto message=err("stage definition removal");unlink(tmp.data());throw std::runtime_error(message);
    }
    try { (void)request(p,{"reload"}); }
    catch(const std::exception &e) {
        std::string message=e.what();
        if(link(tmp.data(),dst.c_str())<0)
            throw std::runtime_error(message+"; definition preserved at "+tmp.data()+"; restore manually");
        unlink(tmp.data());
        // If a reply was lost after reload committed, re-load the restored file.
        try {(void)request(p,{"reload"});} catch(...) {}
        throw std::runtime_error(message+"; definition restored");
    }
    if(unlink(tmp.data())<0)
        throw std::runtime_error("definition removed but backup remains at "+std::string(tmp.data()));
    if(unlink((p.config/"overrides"/name).c_str())<0 && errno!=ENOENT)
        throw std::runtime_error("definition removed but autostart override could not be removed");
    std::cout<<name<<": removed (logs retained)\n";
}
int main(int argc,char **argv){try{if(argc==1||std::string(argv[1])=="--help"){usage();return argc==1?2:0;}std::string cmd=argv[1];if(cmd=="--version"){std::cout<<"tdesvc "<<TDESVC_VERSION<<'\n';return 0;}Paths p;if(cmd=="new"){if(argc!=3)throw std::runtime_error("usage: tdesvc new SERVICE");new_service(p,argv[2]);return 0;}if(cmd=="remove"){if(argc!=3)throw std::runtime_error("usage: tdesvc remove SERVICE");remove_service(p,argv[2]);return 0;}if(cmd=="paths"&&argc==2){std::cout<<"config="<<p.config.string()<<"\nlogs="<<p.logs.string()<<"\nsocket="<<p.socket.string()<<'\n';return 0;}if(cmd=="logs"){bool follow=argc==4&&std::string(argv[2])=="-f";if((!follow&&argc!=3)||(argc==3&&std::string(argv[2])=="-f"))throw std::runtime_error("usage: tdesvc logs [-f] SERVICE");auto file=p.log(argv[follow?3:2]).string();if(follow)execlp("tail","tail","-n","80","-F","--",file.c_str(),static_cast<char*>(nullptr));else execlp("tail","tail","-n","80","--",file.c_str(),static_cast<char*>(nullptr));throw std::runtime_error(err("tail"));}Strings args{cmd};if(cmd=="import-environment"){if(argc<3)throw std::runtime_error("provide at least one environment variable name");for(int i=2;i<argc;++i){if(!valid_key(argv[i]))throw std::runtime_error("invalid variable name");const char *v=getenv(argv[i]);args.insert(args.end(),{argv[i],v?"set":"unset",v?v:""});}}else for(int i=2;i<argc;++i)args.emplace_back(argv[i]);std::cout<<request(p,args);return 0;}catch(const std::exception &e){std::cerr<<"tdesvc: "<<e.what()<<'\n';return 1;}}
