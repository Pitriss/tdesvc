#pragma once
#include "config.hpp"
#include <xcb/xcb.h>
#include <memory>
#include <functional>
#include <poll.h>
#include <chrono>
#include <limits>

// The window title is data, never a regular expression supplied by the window.
// Escape regexp characters and the service file's percent substitutions.
inline std::string exact_window_title(const std::string &title) {
    std::string out="^";
    for(unsigned char c:title) {
        if(c<32 || c==127) {const char *hex="0123456789ABCDEF";out+="\\x";out+=hex[c>>4];out+=hex[c&15];}
        else {if(std::string("\\.^$|()[]{}*+?").find(c)!=std::string::npos)out+='\\';if(c=='%')out+='%';out+=static_cast<char>(c);}
    }
    return out+"$";
}
struct WindowIdentity {xcb_window_t id=0;pid_t pid=0;std::string title,instance,klass;};
class WindowProbe {
    template<class T> using Reply=std::unique_ptr<T,decltype(&free)>;
    template<class T> static Reply<T> own(T *p){return Reply<T>(p,free);}
    xcb_connection_t *x_=nullptr;
    xcb_window_t root_=0;
    std::map<std::string,xcb_atom_t> atoms_;
    xcb_atom_t atom(const std::string &name) {
        auto it=atoms_.find(name);if(it!=atoms_.end())return it->second;
        auto r=own(xcb_intern_atom_reply(x_,xcb_intern_atom(x_,0,name.size(),name.c_str()),nullptr));
        return atoms_[name]=r?r->atom:0;
    }
    Reply<xcb_get_property_reply_t> property(xcb_window_t w,xcb_atom_t a,xcb_atom_t type=XCB_GET_PROPERTY_TYPE_ANY) {
        return own(xcb_get_property_reply(x_,xcb_get_property(x_,0,w,a,type,0,16384),nullptr));
    }
    std::string string_property(xcb_window_t w,xcb_atom_t a,xcb_atom_t type=XCB_GET_PROPERTY_TYPE_ANY) {
        auto p=property(w,a,type);if(!p||p->format!=8||p->bytes_after)return {};
        return std::string(static_cast<const char*>(xcb_get_property_value(p.get())),xcb_get_property_value_length(p.get()));
    }
    std::vector<uint32_t> cardinals(xcb_window_t w,xcb_atom_t a,xcb_atom_t type) {
        auto p=property(w,a,type);if(!p||p->format!=32||p->bytes_after)return {};
        const auto *v=static_cast<const uint32_t*>(xcb_get_property_value(p.get()));return {v,v+p->value_len};
    }
    static std::string latin1(const std::string &s) {std::string r;for(unsigned char c:s){if(c<128)r+=c;else{r+=static_cast<char>(0xc0|(c>>6));r+=static_cast<char>(0x80|(c&63));}}return r;}
    xcb_window_t frame(xcb_window_t w) {
        for(int i=0;i<64&&w&&w!=root_;++i){auto t=own(xcb_query_tree_reply(x_,xcb_query_tree(x_,w),nullptr));if(!t)return 0;if(t->parent==root_)return w;w=t->parent;}return 0;
    }
    bool allowed_type(xcb_window_t w,bool explicit_title) {
        auto types=cardinals(w,atom("_NET_WM_WINDOW_TYPE"),XCB_ATOM_ATOM);
        if(!types.empty()) {auto normal=atom("_NET_WM_WINDOW_TYPE_NORMAL"),dialog=atom("_NET_WM_WINDOW_TYPE_DIALOG");
            if(types.front()!=normal && !(explicit_title&&types.front()==dialog))return false;}
        return explicit_title||cardinals(w,XCB_ATOM_WM_TRANSIENT_FOR,XCB_ATOM_WINDOW).empty();
    }
public:
    WindowProbe() {
        int screen=0;x_=xcb_connect(nullptr,&screen);
        if(!x_||xcb_connection_has_error(x_)){if(x_)xcb_disconnect(x_);x_=nullptr;throw std::runtime_error("cannot connect to session X server");}
        auto it=xcb_setup_roots_iterator(xcb_get_setup(x_));while(screen--&&it.rem)xcb_screen_next(&it);
        if(!it.rem){xcb_disconnect(x_);x_=nullptr;throw std::runtime_error("X screen unavailable");}root_=it.data->root;
        int fd=xcb_get_file_descriptor(x_);if(fcntl(fd,F_SETFD,FD_CLOEXEC)<0){xcb_disconnect(x_);x_=nullptr;throw std::runtime_error("cannot protect X connection descriptor");}
    }
    ~WindowProbe(){if(x_)xcb_disconnect(x_);}
    WindowProbe(const WindowProbe&)=delete;WindowProbe& operator=(const WindowProbe&)=delete;
    bool healthy()const{return x_&&!xcb_connection_has_error(x_);}
    std::vector<uint32_t> clients(){return cardinals(root_,atom("_NET_CLIENT_LIST"),XCB_ATOM_WINDOW);}
    pid_t window_pid(xcb_window_t w) {
        auto p=cardinals(w,atom("_NET_WM_PID"),XCB_ATOM_CARDINAL);
        return p.size()==1&&p[0]>0&&p[0]<=static_cast<uint32_t>(std::numeric_limits<pid_t>::max())?static_cast<pid_t>(p[0]):0;
    }
    WindowIdentity identity(xcb_window_t w) {
        WindowIdentity r;r.id=w;r.pid=window_pid(w);
        r.title=string_property(w,atom("_NET_WM_NAME"),atom("UTF8_STRING"));
        if(r.title.empty())r.title=latin1(string_property(w,XCB_ATOM_WM_NAME,XCB_ATOM_STRING));
        auto cls=string_property(w,XCB_ATOM_WM_CLASS,XCB_ATOM_STRING);auto pos=cls.find('\0');
        if(pos!=std::string::npos){r.instance=latin1(cls.substr(0,pos));r.klass=latin1(cls.substr(pos+1,cls.find('\0',pos+1)-pos-1));}
        return r;
    }
    static bool owned(pid_t pid,pid_t group) {
        if(pid<=0||group<=0||getpgid(pid)!=group)return false;
        struct stat st{};return stat(("/proc/"+std::to_string(pid)).c_str(),&st)==0&&st.st_uid==getuid();
    }
    bool owns_window(xcb_window_t w,pid_t group) {return w&&owned(window_pid(w),group)&&map_state(w)>=0;}
    int map_state(xcb_window_t w){auto a=own(xcb_get_window_attributes_reply(x_,xcb_get_window_attributes(x_,w),nullptr));return a?static_cast<int>(a->map_state):-1;}
    void restore(xcb_window_t w){xcb_map_window(x_,w);xcb_flush(x_);}
    std::vector<WindowIdentity> matching(pid_t group,const Spec &spec,const std::string &home) {
        std::vector<WindowIdentity> result;std::regex title(replace_home(spec.tray_window,home));
        for(auto w:clients()) {
            if(!owned(window_pid(w),group)||map_state(w)!=XCB_MAP_STATE_VIEWABLE||!allowed_type(w,!spec.tray_window.empty()))continue;
            auto info=identity(w);if(!owned(info.pid,group))continue;
            if(!spec.tray_class.empty()&&spec.tray_class!=info.klass)continue;
            if(!spec.tray_instance.empty()&&spec.tray_instance!=info.instance)continue;
            if(!spec.tray_window.empty()&&!std::regex_search(info.title,title))continue;
            result.push_back(std::move(info));
        }return result;
    }
    // Like xprop: temporarily grab the pointer using the X cursor font's
    // crosshair. The click is consumed, not sent to the selected application.
    // Escape, right click, or a 30-second timeout cancels without changes.
    WindowIdentity pick(const std::function<void()> &onGrabbed={}) {
        auto font=xcb_generate_id(x_);auto cursor=xcb_generate_id(x_);
        auto fe=own(xcb_request_check(x_,xcb_open_font_checked(x_,font,6,"cursor")));if(fe)throw std::runtime_error("cannot load X cursor font");
        auto ce=own(xcb_request_check(x_,xcb_create_glyph_cursor_checked(x_,cursor,font,font,34,35,0,0,0,65535,65535,65535)));xcb_close_font(x_,font);if(ce)throw std::runtime_error("cannot create selection cursor");
        auto p=own(xcb_grab_pointer_reply(x_,xcb_grab_pointer(x_,0,root_,XCB_EVENT_MASK_BUTTON_PRESS|XCB_EVENT_MASK_BUTTON_RELEASE,XCB_GRAB_MODE_ASYNC,XCB_GRAB_MODE_ASYNC,XCB_NONE,cursor,XCB_CURRENT_TIME),nullptr));
        if(!p||p->status!=XCB_GRAB_STATUS_SUCCESS){xcb_free_cursor(x_,cursor);xcb_flush(x_);throw std::runtime_error("cannot grab pointer (another application may have it)");}
        auto k=own(xcb_grab_keyboard_reply(x_,xcb_grab_keyboard(x_,0,root_,XCB_CURRENT_TIME,XCB_GRAB_MODE_ASYNC,XCB_GRAB_MODE_ASYNC),nullptr));
        if(!k||k->status!=XCB_GRAB_STATUS_SUCCESS){xcb_ungrab_pointer(x_,XCB_CURRENT_TIME);xcb_free_cursor(x_,cursor);xcb_flush(x_);throw std::runtime_error("cannot grab keyboard");}
        struct Ungrab {xcb_connection_t *x;xcb_cursor_t c;~Ungrab(){xcb_ungrab_keyboard(x,XCB_CURRENT_TIME);xcb_ungrab_pointer(x,XCB_CURRENT_TIME);xcb_free_cursor(x,c);xcb_flush(x);}} cleanup{x_,cursor};
        if(onGrabbed)onGrabbed();
        auto until=std::chrono::steady_clock::now()+std::chrono::seconds(30);xcb_window_t chosen=0;bool pressed=false;
        while(healthy()&&std::chrono::steady_clock::now()<until){
            auto e=own(xcb_poll_for_event(x_));if(!e){pollfd fd{xcb_get_file_descriptor(x_),POLLIN,0};poll(&fd,1,100);continue;}
            auto type=e->response_type&127;
            if(type==XCB_KEY_PRESS){auto *key=reinterpret_cast<xcb_key_press_event_t*>(e.get());auto m=own(xcb_get_keyboard_mapping_reply(x_,xcb_get_keyboard_mapping(x_,key->detail,1),nullptr));if(m){auto *keys=xcb_get_keyboard_mapping_keysyms(m.get());for(int i=0;i<xcb_get_keyboard_mapping_keysyms_length(m.get());++i)if(keys[i]==0xff1b)return {};}}
            if(type==XCB_BUTTON_PRESS){auto *b=reinterpret_cast<xcb_button_press_event_t*>(e.get());if(b->detail==3)return {};if(b->detail==1){chosen=b->child;pressed=true;}}
            if(type==XCB_BUTTON_RELEASE&&pressed&&reinterpret_cast<xcb_button_release_event_t*>(e.get())->detail==1)break;
        }
        if(!chosen||!healthy()||std::chrono::steady_clock::now()>=until)return {};
        // The root child is generally a window-manager decoration, not the client.
        for(auto w:clients())if(w==chosen||frame(w)==chosen)return identity(w);
        throw std::runtime_error("selected window is not a managed X11 application window");
    }
};
