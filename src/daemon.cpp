#include "config.hpp"
#include "window_match.hpp"
#ifndef TDESVC_VERSION
#define TDESVC_VERSION "unknown"
#endif
#include <X11/SM/SMlib.h>
#include <X11/ICE/ICElib.h>
#include <xcb/xcb.h>
#include <sys/file.h>
#include <sys/wait.h>
#include <sys/prctl.h>
#include <poll.h>
#include <signal.h>
#include <chrono>
#include <deque>
#include <thread>
#include <pwd.h>
using Clock=std::chrono::steady_clock;
using Time=Clock::time_point;
using namespace std::chrono_literals;
static volatile sig_atomic_t stop_signal=0;
static void signal_stop(int s){stop_signal=s;}
static void cloexec(int fd){int n=fcntl(fd,F_GETFD);if(n<0||fcntl(fd,F_SETFD,n|FD_CLOEXEC)<0) throw std::runtime_error(err("FD_CLOEXEC"));}
static void closefd(int &fd){if(fd>=0){close(fd);fd=-1;}}
static void note(const std::string &s){std::cerr<<"tde-servicesd: "<<s<<'\n';}

// Register as a real XSMP client. Saving a session is not logging out;
// only Die, broken ICE/X11 connections, or explicit shutdown stop services.
struct Session {
    SmcConn sm=nullptr;IceConn ice=nullptr;xcb_connection_t *x=nullptr;
    bool die=false,broken=false,frozen=false,standalone=false;
    int smfd=-1,xfd=-1;
    static void save(SmcConn c,SmPointer p,int,Bool shutdown,int,Bool){auto &s=*static_cast<Session*>(p);s.frozen=shutdown;SmcSaveYourselfDone(c,True);}
    static void died(SmcConn,SmPointer p){static_cast<Session*>(p)->die=true;}
    static void resume(SmcConn,SmPointer p){static_cast<Session*>(p)->frozen=false;}
    static void ice_error(IceConn){} // ProcessMessages reports the broken connection.
    void connect_session(bool headless){standalone=headless;if(headless)return;
        if(env("DISPLAY").empty()||env("SESSION_MANAGER").empty())throw std::runtime_error("DISPLAY and SESSION_MANAGER must be inherited from a running TDE session (use --standalone only for explicit non-session testing)");
        x=xcb_connect(nullptr,nullptr);if(!x||xcb_connection_has_error(x))throw std::runtime_error("cannot connect to session X server");xfd=xcb_get_file_descriptor(x);cloexec(xfd);
        IceSetIOErrorHandler(ice_error);SmcCallbacks cb{};cb.save_yourself={save,this};cb.die={died,this};cb.save_complete={resume,this};cb.shutdown_cancelled={resume,this};char *id=nullptr;char error[512]{};
        sm=SmcOpenConnection(nullptr,nullptr,SmProtoMajor,SmProtoMinor,SmcSaveYourselfProcMask|SmcDieProcMask|SmcSaveCompleteProcMask|SmcShutdownCancelledProcMask,&cb,nullptr,&id,sizeof(error),error);free(id);if(!sm)throw std::runtime_error(std::string("XSMP connection failed: ")+error);ice=SmcGetIceConnection(sm);smfd=IceConnectionNumber(ice);cloexec(smfd);
        std::string program="tde-servicesd";auto *pw=getpwuid(getuid());std::string user=pw?pw->pw_name:std::to_string(getuid());unsigned char restart=SmRestartNever;
        SmPropValue pval{static_cast<int>(program.size()),program.data()},uval{static_cast<int>(user.size()),user.data()},rval{1,&restart};
        SmProp p1{const_cast<char*>(SmProgram),const_cast<char*>(SmARRAY8),1,&pval},p2{const_cast<char*>(SmUserID),const_cast<char*>(SmARRAY8),1,&uval},p3{const_cast<char*>(SmRestartStyleHint),const_cast<char*>(SmCARD8),1,&rval},p4{const_cast<char*>(SmRestartCommand),const_cast<char*>(SmLISTofARRAY8),1,&pval},p5{const_cast<char*>(SmCloneCommand),const_cast<char*>(SmLISTofARRAY8),1,&pval};SmProp *props[]={&p1,&p2,&p3,&p4,&p5};SmcSetProperties(sm,5,props);note("registered with XSMP session manager");
    }
    void event(int fd,short re){if(fd==smfd){if(re&(POLLIN|POLLHUP|POLLERR)){auto result=IceProcessMessages(ice,nullptr,nullptr);if(result!=IceProcessMessagesSuccess){broken=true;smfd=-1;}}if(re&POLLNVAL){broken=true;smfd=-1;}}else if(fd==xfd){if(re&(POLLHUP|POLLERR|POLLNVAL)){broken=true;xfd=-1;}else if(re&POLLIN){while(auto *e=xcb_poll_for_event(x))free(e);if(xcb_connection_has_error(x)){broken=true;xfd=-1;}}}}
    ~Session(){if(sm&&!broken)SmcCloseConnection(sm,0,nullptr);if(x)xcb_disconnect(x);}
};
struct Service {
    Spec spec,active;
    pid_t pid=0,pgid=0,proxy_pid=0;
    xcb_window_t proxy_window=0;
    std::string tray_state="inactive";
    Env active_env;
    Time next_tray{};
    bool tray_undocked=false,proxy_recover=false;
    int output=-1, exec_status=-1;
    std::string state="stopped",last="-",pending="",wait_reason;
    Time deadline{},next{};
    bool forced=false,failed_exit=false;
    std::deque<Time> attempts;
};
struct Client {int fd;Time deadline;};
struct Manager {
    Paths paths;Session session;Env baseline=get_env();std::map<std::string,Service> services;
    std::unique_ptr<WindowProbe> windows;
    int lockfd=-1,listener=-1;bool own_socket=false,quitting=false,unclean=false;Time quit_deadline{};std::vector<Client> clients;
    void init(bool headless){paths.prepare();lockfd=open(paths.lock.c_str(),O_RDWR|O_CREAT|O_CLOEXEC|O_NOFOLLOW,0600);if(lockfd<0)throw std::runtime_error(err("open lock"));if(flock(lockfd,LOCK_EX|LOCK_NB)<0)throw std::runtime_error("a supervisor is already running for this display");for(auto &[id,s]:load_specs(paths)){Service v;v.spec=std::move(s);services.emplace(id,std::move(v));}for(auto &[id,s]:services)(void)enabled(paths,id,s.spec);
        session.connect_session(headless);if(prctl(PR_SET_CHILD_SUBREAPER,1)<0)throw std::runtime_error(err("PR_SET_CHILD_SUBREAPER"));
        listener=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC|SOCK_NONBLOCK,0);if(listener<0)throw std::runtime_error(err("socket"));auto addr=address(paths.socket);if(unlink(paths.socket.c_str())<0&&errno!=ENOENT)throw std::runtime_error(err("remove stale socket"));if(bind(listener,reinterpret_cast<sockaddr*>(&addr),sizeof(addr))<0)throw std::runtime_error(err("bind"));own_socket=true;if(chmod(paths.socket.c_str(),0600)<0||listen(listener,16)<0)throw std::runtime_error(err("listen"));
        // Queue every autostart root before expanding Requires or launching any
        // service, so After cannot depend on map/filename iteration order.
        auto now=Clock::now();Strings roots;
        for(auto &[id,s]:services)if(enabled(paths,id,s.spec)) {
            queue(s,now+std::chrono::seconds(s.spec.autostart_delay));roots.push_back(id);
        }
        for(const auto &id:roots)queue_requires(id,now);
        advance_starts(now);
        note("ready at "+paths.socket.string());
    }
    ~Manager(){for(auto &c:clients)close(c.fd);closefd(listener);if(own_socket)unlink(paths.socket.c_str());closefd(lockfd);for(auto &[id,s]:services){closefd(s.output);closefd(s.exec_status);}}
    bool group_alive(const Service &s){if(!s.pgid)return false;if(kill(-s.pgid,0)==0)return true;return errno==EPERM;}
    void group_signal(Service &s,int sig){if(s.pgid && kill(-s.pgid,sig)<0 && errno!=ESRCH)note(err("signal group "+std::to_string(s.pgid)));}
    void append_log(const std::string &id,Service &s,const char *data,size_t len){if(!s.active.logging)return;auto file=paths.log(id);try{while(len){int fd=open(file.c_str(),O_WRONLY|O_APPEND|O_CREAT|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK,0600);if(fd<0)throw std::runtime_error(err("open log"));struct stat st{};if(fstat(fd,&st)<0||!S_ISREG(st.st_mode)){close(fd);throw std::runtime_error("log is not a regular file");}size_t used=static_cast<size_t>(st.st_size);if(used>=s.active.maxsize){close(fd);if(s.active.keep>0){for(int i=s.active.keep;i>1;--i){auto from=file.string()+"."+std::to_string(i-1),to=file.string()+"."+std::to_string(i);if(rename(from.c_str(),to.c_str())<0&&errno!=ENOENT)throw std::runtime_error(err("rotate log"));}if(rename(file.c_str(),(file.string()+".1").c_str())<0)throw std::runtime_error(err("rotate log"));}else if(unlink(file.c_str())<0)throw std::runtime_error(err("truncate log"));continue;}auto n=std::min(len,s.active.maxsize-used);ssize_t wr=write(fd,data,n);int saved=errno;close(fd);errno=saved;if(wr<=0)throw std::runtime_error(err("write log"));data+=wr;len-=static_cast<size_t>(wr);}}catch(const std::exception &e){note(id+": "+e.what()+"; disabling logging for this run");s.active.logging=false;}}
    void mark(const std::string &id,Service &s,const std::string &message){auto now=std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());char ts[32]{};struct tm tm{};localtime_r(&now,&tm);strftime(ts,sizeof(ts),"%Y-%m-%d %H:%M:%S",&tm);std::string line=std::string("\n[")+ts+"] [supervisor] "+message+"\n";append_log(id,s,line.data(),line.size());}
    void drain(const std::string &id,Service &s){if(s.output<0)return;char data[8192];for(int i=0;i<32;++i){ssize_t n=read(s.output,data,sizeof(data));if(n>0)append_log(id,s,data,n);else if(n==0){closefd(s.output);return;}else if(errno==EINTR)continue;else if(errno==EAGAIN||errno==EWOULDBLOCK)return;else{closefd(s.output);return;}}}
    void failed_start(const std::string &id,Service &s,const std::string &why){s.state="failed";s.last=why;s.pending.clear();s.wait_reason.clear();mark(id,s,why);note(id+": "+why);}
    // "running" means successful exec of a foreground program, not that
    // its application-specific initialization or network service is ready.
    bool satisfied(const Service &s) const {
        return s.state=="completed" || (s.state=="running"&&s.active.type!="oneshot");
    }
    bool start_pending(const Service &s) const {
        return s.state=="waiting"||s.state=="starting"||s.state=="backoff"||
            (s.state=="running"&&s.active.type=="oneshot")||
            s.state=="stopping";
    }
    void queue(Service &s,Time due) {
        s.state="waiting";s.pending.clear();s.next=due;s.wait_reason="queued";s.last="-";
    }
    void queue_requires(const std::string &id,Time now) {
        for(const auto &dep:services.at(id).spec.required) {
            auto &target=services.at(dep);
            if(satisfied(target)||start_pending(target)||target.pgid)continue;
            target.attempts.clear();queue(target,now);queue_requires(dep,now);
        }
    }
    void request_start(const std::string &id,Service &s,Time now) {
        queue(s,now);queue_requires(id,now);
    }
    void advance_starts(Time now) {
        if(quitting||session.frozen||session.die||session.broken)return;
        for(auto &[id,s]:services) {
            if(s.state!="waiting")continue;
            bool wait=false;
            for(const auto &dep:s.spec.required) {
                const auto &target=services.at(dep);
                if(satisfied(target))continue;
                if(start_pending(target)){if(!wait)s.wait_reason="waiting for required service "+dep;wait=true;continue;}
                s.active=s.spec;
                failed_start(id,s,"required service "+dep+" is "+target.state);break;
            }
            if(s.state!="waiting"||wait)continue;
            for(const auto &dep:s.spec.after) {
                if(start_pending(services.at(dep))){s.wait_reason="waiting after "+dep;wait=true;break;}
            }
            if(wait)continue;
            if(now<s.next){s.wait_reason="autostart delay";continue;}
            launch(id,s);
        }
    }
    void launch(const std::string &id,Service &s){if(quitting||session.frozen||s.pgid)return;s.active=s.spec;s.pending.clear();s.wait_reason.clear();s.forced=false;s.failed_exit=false;Env e=baseline;auto home=e["HOME"];for(auto &[k,v]:s.active.vars)e[k]=replace_home(v,home);Strings a;try{a=launch_argv(s.active,home,e);if(s.active.tray_mode=="proxy") {
            (void)std::regex(replace_home(s.active.tray_window,home));
            // Never inspect a different X session from the application.
            auto value=[&](const std::string &key){auto it=e.find(key);return it==e.end()?std::string():it->second;};
            if(value("DISPLAY")!=env("DISPLAY")||value("XAUTHORITY")!=env("XAUTHORITY"))throw std::runtime_error("proxy requires the current session DISPLAY and XAUTHORITY");
        }}catch(const std::exception &ex){failed_start(id,s,ex.what());return;}auto work=s.active.working.empty()?home:replace_home(s.active.working,home);Strings ev;for(auto &[k,v]:e)ev.push_back(k+"="+v);std::vector<char*> av,ep;for(auto &v:a)av.push_back(v.data());av.push_back(nullptr);for(auto &v:ev)ep.push_back(v.data());ep.push_back(nullptr);
        int pipefd[2]={-1,-1};if(s.active.logging&&pipe2(pipefd,O_CLOEXEC)<0){failed_start(id,s,err("pipe"));return;}if(pipefd[0]>=0&&fcntl(pipefd[0],F_SETFL,O_NONBLOCK)<0){close(pipefd[0]);close(pipefd[1]);failed_start(id,s,err("pipe nonblocking"));return;}
        int nullfd=open("/dev/null",O_RDWR|O_CLOEXEC);if(nullfd<0){closefd(pipefd[0]);closefd(pipefd[1]);failed_start(id,s,err("open /dev/null"));return;}
        int execfd[2];if(pipe2(execfd,O_CLOEXEC|O_NONBLOCK)<0){auto why=err("exec status pipe");closefd(nullfd);closefd(pipefd[0]);closefd(pipefd[1]);failed_start(id,s,why);return;}
        pid_t parent=getpid(),pid=fork();
        if(pid==0) {
            close(execfd[0]);
            auto fail=[&](int code){char byte=1;while(write(execfd[1],&byte,1)<0&&errno==EINTR){}_exit(code);};
            if(setpgid(0,0)<0)fail(126);
            signal(SIGTERM,SIG_DFL);signal(SIGINT,SIG_DFL);signal(SIGHUP,SIG_DFL);signal(SIGPIPE,SIG_DFL);
            if(prctl(PR_SET_PDEATHSIG,SIGTERM)<0||getppid()!=parent)fail(126);
            int out=pipefd[1]>=0?pipefd[1]:nullfd;
            if(dup2(nullfd,STDIN_FILENO)<0||dup2(out,STDOUT_FILENO)<0||dup2(out,STDERR_FILENO)<0)fail(126);
            closefd(pipefd[0]);closefd(pipefd[1]);closefd(nullfd);
            if(chdir(work.c_str())<0){dprintf(2,"chdir %s: %s\n",work.c_str(),strerror(errno));fail(126);}
            environ=ep.data();execvp(av[0],av.data());dprintf(2,"exec %s: %s\n",av[0],strerror(errno));fail(127);
        }
        int fork_errno=errno;closefd(nullfd);closefd(pipefd[1]);closefd(execfd[1]);
        if(pid<0){closefd(pipefd[0]);closefd(execfd[0]);errno=fork_errno;failed_start(id,s,err("fork"));return;}
        if(setpgid(pid,pid)<0&&errno!=EACCES&&errno!=ESRCH)note(err("setpgid"));
        s.pid=pid;s.pgid=pid;s.output=pipefd[0];s.exec_status=execfd[0];s.active_env=e;
        s.proxy_pid=0;s.proxy_window=0;s.next_tray=Clock::now();s.tray_undocked=false;s.proxy_recover=false;
        s.tray_state=s.active.tray_mode=="proxy"?"waiting for window":"inactive";s.state="starting";s.last="-";
        mark(id,s,"started PID "+std::to_string(pid));

    }
    void confirm_exec(Service &s) {
        if(s.exec_status<0)return;
        char byte;ssize_t n=read(s.exec_status,&byte,1);
        if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR))return;
        closefd(s.exec_status);
        // A byte means an explicit pre-exec/exec error. Leave the state
        // starting until reap() records the child's exit and restart policy.
        if(n==0&&s.state=="starting"&&s.pid)s.state="running";
    }
    void finish(const std::string &id,Service &s){drain(id,s);closefd(s.output);closefd(s.exec_status);s.wait_reason.clear();s.pid=0;s.pgid=0;s.proxy_pid=0;s.proxy_window=0;s.tray_state="inactive";s.active_env.clear();s.forced=false;auto pending=s.pending;s.pending.clear();if(quitting){s.state="stopped";return;}if(pending=="manual"){s.state="backoff";s.pending="manual";s.next=Clock::now();return;}if(pending=="auto"){auto now=Clock::now();while(!s.attempts.empty()&&now-s.attempts.front()>=std::chrono::seconds(s.active.interval))s.attempts.pop_front();if(s.attempts.size()>=static_cast<size_t>(s.active.limit)){s.state="failed";mark(id,s,"restart rate limit reached");s.last+="; restart rate limit reached";return;}s.state="backoff";s.pending="auto";s.next=now+std::chrono::seconds(s.active.delay);return;}if(pending=="stop")s.state="stopped";else s.state=s.failed_exit?"failed":s.active.type=="oneshot"?"completed":"exited";}
    void stop(const std::string &id,Service &s,const std::string &after="stop"){s.pending=after;s.wait_reason.clear();if(!s.pgid){if(after=="manual"&&!quitting){s.state="backoff";s.next=Clock::now();}else{s.state="stopped";s.pending.clear();}return;}if(s.state!="stopping"){s.state="stopping";s.deadline=Clock::now()+std::chrono::seconds(s.active.timeout);s.forced=false;group_signal(s,SIGTERM);mark(id,s,"sent SIGTERM to process group");}}
    void tray_status(const std::string &id,Service &s,const std::string &state) {
        if(s.tray_state==state)return;
        s.tray_state=state;mark(id,s,"tray: "+state);
    }
    void attach_proxy(const std::string &id,Service &s,xcb_window_t wid,bool hidden) {
        auto a=proxy_argv(s.active,s.active_env["HOME"],s.active_env,wid,hidden);
        Strings ev;for(const auto &[k,v]:s.active_env)ev.push_back(k+"="+v);
        std::vector<char*> av,ep;for(auto &v:a)av.push_back(v.data());av.push_back(nullptr);for(auto &v:ev)ep.push_back(v.data());ep.push_back(nullptr);
        // The helper shares the service's process group but is not its leader.
        // A proxy failure must not change the application's restart state.
        pid_t parent=getpid(),pid=fork();
        if(pid==0){if(setpgid(0,s.pgid)<0)_exit(126);signal(SIGTERM,SIG_DFL);signal(SIGINT,SIG_DFL);signal(SIGHUP,SIG_DFL);signal(SIGPIPE,SIG_DFL);if(prctl(PR_SET_PDEATHSIG,SIGTERM)<0||getppid()!=parent)_exit(126);int fd=open("/dev/null",O_RDWR|O_CLOEXEC);if(fd<0||dup2(fd,0)<0||dup2(fd,1)<0||dup2(fd,2)<0)_exit(126);close(fd);environ=ep.data();execv(av[0],av.data());_exit(127);}
        if(pid<0)throw std::runtime_error(err("fork tray proxy"));
        if(setpgid(pid,s.pgid)<0&&errno!=EACCES&&errno!=ESRCH)note(err("setpgid tray proxy"));
        s.proxy_pid=pid;s.proxy_window=wid;s.proxy_recover=false;
        tray_status(id,s,"proxy started (window "+std::to_string(wid)+", PID "+std::to_string(pid)+")");
    }
    void tick_tray(const std::string &id,Service &s,Time now) {
        if(s.state!="running"||!s.pid||s.active.tray_mode!="proxy"||quitting||session.frozen||now<s.next_tray)return;
        s.next_tray=now+500ms;
        try {
            if(!windows||!windows->healthy())windows=std::make_unique<WindowProbe>();
            if(s.proxy_window&&!windows->owns_window(s.proxy_window,s.pgid)) {
                // The old window disappeared or its XID was reused. Never act on it.
                if(s.proxy_pid)kill(s.proxy_pid,SIGTERM);
                s.proxy_window=0;s.tray_undocked=false;s.proxy_recover=false;
            }
            if(s.proxy_pid||s.tray_undocked)return;
            if(s.proxy_window&&s.proxy_recover) {
                bool hidden=windows->map_state(s.proxy_window)==XCB_MAP_STATE_UNMAPPED;
                if(hidden)windows->restore(s.proxy_window); // recover accessibility even if exec fails
                attach_proxy(id,s,s.proxy_window,hidden);return;
            }
            auto candidates=windows->matching(s.pgid,s.active,s.active_env["HOME"]);
            if(candidates.size()!=1){tray_status(id,s,candidates.empty()?"waiting for matching owned window":"ambiguous: multiple matching owned windows");return;}
            // Recheck identity immediately before passing an explicit XID to the helper.
            auto wid=candidates.front().id;if(!windows->owns_window(wid,s.pgid))return;
            attach_proxy(id,s,wid,s.active.tray_start_hidden);
        }catch(const std::exception &e){tray_status(id,s,std::string("unavailable: ")+e.what());s.next_tray=now+5s;}
    }
    void proxy_exited(const std::string &id,Service &s,int status) {
        s.proxy_pid=0;
        if(s.state!="running"||quitting)return;
        bool clean=WIFEXITED(status)&&WEXITSTATUS(status)==0;
        // Explicit Undock exits normally after restoring the window. Respect it.
        // A crash (or a clean exit with the window still hidden) is recoverable.
        bool same=windows&&windows->healthy()&&windows->owns_window(s.proxy_window,s.pgid);
        if(!same){s.proxy_window=0;s.proxy_recover=false;s.tray_undocked=false;}
        else if(clean&&windows->map_state(s.proxy_window)!=XCB_MAP_STATE_UNMAPPED){s.tray_undocked=true;s.proxy_recover=false;}
        else{s.proxy_recover=true;s.tray_undocked=false;}
        tray_status(id,s,s.tray_undocked?"undocked":"proxy exited; waiting to recover");s.next_tray=Clock::now()+2s;
    }
    void reap(){int status;pid_t pid;while((pid=waitpid(-1,&status,WNOHANG))>0){for(auto &[id,s]:services){if(s.proxy_pid==pid){proxy_exited(id,s,status);break;}if(s.pid==pid){s.pid=0;s.failed_exit=!WIFEXITED(status)||WEXITSTATUS(status)!=0;s.last=WIFEXITED(status)?"exit="+std::to_string(WEXITSTATUS(status)):WIFSIGNALED(status)?"signal="+std::to_string(WTERMSIG(status)):"unknown exit";mark(id,s,s.last);if(s.state!="stopping"){s.pending=(!quitting&&(s.active.restart=="always"||(s.active.restart=="on-failure"&&s.failed_exit)))?"auto":"";if(group_alive(s)){s.state="stopping";s.deadline=Clock::now()+std::chrono::seconds(s.active.timeout);s.forced=false;group_signal(s,SIGTERM);mark(id,s,"leader exited; cleaning remaining process group");}}if(!group_alive(s))finish(id,s);break;}}}}
    void tick() {
        reap();auto now=Clock::now();
        for(auto &[id,s]:services) {
            confirm_exec(s);
            if(s.state=="stopping") {
                if(!s.pid&&!group_alive(s)){finish(id,s);continue;}
                if(!s.forced&&now>=s.deadline){group_signal(s,SIGKILL);s.forced=true;mark(id,s,"stop timeout; sent SIGKILL");}
            }
        }
        reap();
        if(!quitting&&!session.frozen&&!session.die&&!session.broken) {
            // Collect due restarts before expanding their prerequisites.
            // This preserves the ordering of simultaneous restart requests.
            Strings roots;
            for(auto &[id,s]:services)if(s.state=="backoff"&&now>=s.next) {
                if(s.pending=="auto")s.attempts.push_back(now);
                queue(s,now);roots.push_back(id);
            }
            for(const auto &id:roots)queue_requires(id,now);
            advance_starts(now);
        }
        for(auto &[id,s]:services)tick_tray(id,s,now);
    }
    void shutdown(){if(quitting)return;quitting=true;quit_deadline=Clock::now()+32s;note("stopping all services");for(auto &[id,s]:services)stop(id,s);}
    bool finished(){if(!quitting)return false;bool alive=false;for(auto &[id,s]:services)if(s.pgid)alive=true;if(alive&&Clock::now()>=quit_deadline){for(auto &[id,s]:services)group_signal(s,SIGKILL);unclean=true;note("shutdown deadline reached; processes may remain");return true;}return !alive;}
    Service &lookup(const std::string &id){auto it=services.find(id);if(it==services.end())throw std::runtime_error("unknown service: "+id);return it->second;}
    void reload() {
        auto all=load_specs(paths);for(auto &[id,s]:all)(void)enabled(paths,id,s);
        for(const auto &[id,s]:services) {
            bool queued=s.state=="waiting"||s.state=="backoff"||(s.state=="stopping"&&(s.pending=="auto"||s.pending=="manual"));
            if(!all.count(id)) {
                if(s.pgid||queued)throw std::runtime_error("stop service before removing its definition: "+id);
                continue;
            }
            const auto &candidate=all.at(id);
            if(queued&&(candidate.required!=s.spec.required||candidate.after!=s.spec.after))
                throw std::runtime_error("stop pending service before changing its dependencies: "+id);
        }
        for(auto i=services.begin();i!=services.end();)if(!all.count(i->first))i=services.erase(i);else ++i;
        for(auto &[id,s]:all)services[id].spec=std::move(s);
    }
    std::string command(const Strings &a){if(a.empty())throw std::runtime_error("empty command");auto cmd=a[0];auto arity=[&](size_t n){if(a.size()!=n)throw std::runtime_error("wrong number of arguments for "+cmd);};std::ostringstream o;
        if(cmd=="list"){arity(1);o<<"SERVICE\tSTATE\tAUTOSTART\tPID\tTYPE\tTRAY\n";for(auto &[id,s]:services)o<<id<<'\t'<<s.state<<'\t'<<(enabled(paths,id,s.spec)?"enabled":"disabled")<<'\t'<<(s.pid?std::to_string(s.pid):"-")<<'\t'<<s.spec.type<<'\t'<<s.spec.tray_mode<<'\n';return o.str();}
        if(cmd=="daemon-status"){arity(1);o<<"pid="<<getpid()<<"\nsession="<<(session.standalone?"standalone":"xsmp")<<"\ndisplay="<<env("DISPLAY")<<"\nstate="<<(quitting?"stopping":session.frozen?"saving":"ready")<<"\nconfig="<<paths.config.string()<<"\nlogs="<<paths.logs.string()<<"\nsocket="<<paths.socket.string()<<'\n';return o.str();}
        if(cmd=="status"){arity(2);auto &s=lookup(a[1]);o<<"service="<<a[1]<<"\nname="<<s.spec.title<<"\ndescription="<<s.spec.description<<"\ntype="<<s.spec.type<<"\ntray="<<s.spec.tray_mode<<"\ntray_icon="<<s.spec.tray_icon<<"\ntray_state="<<s.tray_state<<"\ntray_pid="<<s.proxy_pid<<"\ntray_window="<<s.proxy_window<<"\nstate="<<s.state<<"\nwait_reason="<<s.wait_reason<<"\nrequires="<<join_ids(s.spec.required)<<"\nafter="<<join_ids(s.spec.after)<<"\nautostart_delay="<<s.spec.autostart_delay<<"\nautostart="<<(enabled(paths,a[1],s.spec)?"enabled":"disabled")<<"\npid="<<s.pid<<"\npgid="<<s.pgid<<"\nlast="<<s.last<<'\n';return o.str();}
        if(cmd=="environment"){arity(1);for(auto &[k,v]:baseline)o<<k<<'='<<quote(v)<<'\n';return o.str();}
        if(cmd=="shutdown"){arity(1);shutdown();return "shutdown requested\n";}
        if(quitting||session.frozen||session.die||session.broken)throw std::runtime_error("session is shutting down or saving; changes are temporarily blocked");
        if(cmd=="reload"){arity(1);reload();return "definitions reloaded\n";}
        if(cmd=="import-environment"){if(a.size()<4||(a.size()-1)%3)throw std::runtime_error("invalid environment import");Env newenv=baseline;for(size_t i=1;i<a.size();i+=3){auto k=a[i];if(!valid_key(k)||(a[i+1]!="set"&&a[i+1]!="unset"))throw std::runtime_error("invalid environment entry");if(k=="DISPLAY"||k=="SESSION_MANAGER"||k=="XDG_RUNTIME_DIR"||k=="HOME"||k=="XDG_CONFIG_HOME"||k=="XDG_STATE_HOME")throw std::runtime_error("cannot change session identity/path: "+k);if(a[i+1]=="set")newenv[k]=a[i+2];else newenv.erase(k);}baseline.swap(newenv);return "environment updated for future launches\n";}
        arity(2);auto id=a[1];auto &s=lookup(id);
        if(cmd=="enable"||cmd=="disable"){set_enabled(paths,id,cmd=="enable");return id+": "+(cmd=="enable"?"enabled":"disabled")+" for future sessions\n";}
        if(cmd=="start"){if(s.pgid)throw std::runtime_error("service already running or stopping: "+id);s.attempts.clear();request_start(id,s,Clock::now());advance_starts(Clock::now());if(s.state=="failed")throw std::runtime_error(s.last);return id+": launch requested\n";}
        if(cmd=="stop"){stop(id,s);return id+": stop requested\n";}
        if(cmd=="restart"){s.attempts.clear();stop(id,s,"manual");return id+": restart requested\n";}
        throw std::runtime_error("unknown command: "+cmd);
    }
    void accept_clients(){for(int i=0;i<16;++i){int fd=accept4(listener,nullptr,nullptr,SOCK_CLOEXEC|SOCK_NONBLOCK);if(fd<0){if(errno!=EAGAIN&&errno!=EWOULDBLOCK&&errno!=EINTR)note(err("accept"));break;}struct ucred cr{};socklen_t n=sizeof(cr);if(clients.size()>=32||getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&cr,&n)<0||cr.uid!=getuid()){close(fd);continue;}clients.push_back({fd,Clock::now()+2s});}}
    void handle_client(int fd){try{auto a=decode(recv_packet(fd));std::string response;try{response=encode({"ok",command(a)});}catch(const std::exception &e){response=encode({"error",e.what()});}send_packet(fd,response);}catch(const std::exception &e){note(e.what());}close(fd);for(auto &c:clients)if(c.fd==fd){c.fd=-1;break;}}
    void loop(){while(!finished()){if(stop_signal||session.die||session.broken)shutdown();tick();if(finished())break;std::vector<pollfd> p;auto add=[&](int fd){if(fd>=0)p.push_back({fd,POLLIN,0});};add(listener);if(!quitting){add(session.smfd);add(session.xfd);}for(auto &[id,s]:services)add(s.output);for(auto &c:clients)add(c.fd);int n=poll(p.data(),p.size(),100);if(n<0&&errno!=EINTR)throw std::runtime_error(err("poll"));if(n>0){for(auto &v:p){if(!v.revents)continue;if(v.fd==listener){accept_clients();continue;}if(!quitting&&(v.fd==session.smfd||v.fd==session.xfd)){session.event(v.fd,v.revents);if(session.die||session.broken)shutdown();continue;}bool found=false;for(auto &[id,s]:services)if(s.output==v.fd){drain(id,s);found=true;break;}if(!found)for(auto &c:clients)if(c.fd==v.fd){handle_client(v.fd);break;}}}auto now=Clock::now();for(auto &c:clients)if(c.fd>=0&&now>=c.deadline)closefd(c.fd);clients.erase(std::remove_if(clients.begin(),clients.end(),[](auto &c){return c.fd<0;}),clients.end());}}
};
int main(int argc,char **argv){bool headless=false;if(argc==2&&std::string(argv[1])=="--standalone")headless=true;else if(argc==2&&std::string(argv[1])=="--version"){std::cout<<"tde-servicesd "<<TDESVC_VERSION<<'\n';return 0;}else if(argc!=1){std::cerr<<"usage: tde-servicesd [--standalone|--version]\n";return 2;}umask(077);struct sigaction sa{};sa.sa_handler=signal_stop;sigemptyset(&sa.sa_mask);sigaction(SIGTERM,&sa,nullptr);sigaction(SIGINT,&sa,nullptr);sigaction(SIGHUP,&sa,nullptr);signal(SIGPIPE,SIG_IGN);try{Manager m;try{m.init(headless);m.loop();return m.unclean?1:0;}catch(const std::exception &e){note(e.what());m.shutdown();while(!m.finished()){for(auto &[id,s]:m.services)m.drain(id,s);m.tick();std::this_thread::sleep_for(50ms);}return 1;}}catch(const std::exception &e){note(e.what());return 1;}}
