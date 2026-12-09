#include "../src/window_match.hpp"
#include <unistd.h>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>
// Minimal managed-window fixture. The test publishes _NET_CLIENT_LIST itself,
// since Xvfb intentionally has no window manager or TDE libraries.
int main(int argc,char **argv){
    if(argc==2&&std::string(argv[1])=="--pick"){
        try{WindowProbe p;auto info=p.pick([]{std::cout<<"ready"<<std::endl;});if(!info.id){std::cout<<"cancelled"<<std::endl;return 0;}
            std::cout<<info.id<<'\n'<<info.pid<<'\n'<<info.instance<<'\n'<<info.klass<<'\n'<<info.title<<'\n'<<exact_window_title(info.title)<<std::endl;return 0;
        }catch(const std::exception &e){std::cerr<<e.what()<<'\n';return 1;}
    }
    if(argc<4||(argc-1)%3)return 2;
    int screen=0;auto *x=xcb_connect(nullptr,&screen);if(xcb_connection_has_error(x))return 3;
    auto roots=xcb_setup_roots_iterator(xcb_get_setup(x));while(screen--&&roots.rem)xcb_screen_next(&roots);auto *s=roots.data;
    auto atom=[&](const char *name){auto *r=xcb_intern_atom_reply(x,xcb_intern_atom(x,0,strlen(name),name),nullptr);if(!r)std::exit(4);auto a=r->atom;free(r);return a;};
    auto prop=[&](xcb_window_t w,xcb_atom_t a,xcb_atom_t t,uint8_t format,uint32_t n,const void *data){xcb_change_property(x,XCB_PROP_MODE_REPLACE,w,a,t,format,n,data);};
    std::vector<xcb_window_t> wins;
    for(int i=1;i<argc;i+=3){
        auto w=xcb_generate_id(x);xcb_create_window(x,XCB_COPY_FROM_PARENT,w,s->root,10+30*i,10+30*i,100,70,0,XCB_WINDOW_CLASS_INPUT_OUTPUT,s->root_visual,0,nullptr);
        uint32_t pid=getpid();prop(w,atom("_NET_WM_PID"),XCB_ATOM_CARDINAL,32,1,&pid);
        prop(w,atom("_NET_WM_NAME"),atom("UTF8_STRING"),8,strlen(argv[i]),argv[i]);
        std::string cls=argv[i+1];cls+='\0';cls+=argv[i+2];cls+='\0';prop(w,XCB_ATOM_WM_CLASS,XCB_ATOM_STRING,8,cls.size(),cls.data());
        xcb_map_window(x,w);wins.push_back(w);
    }
    xcb_change_property(x,XCB_PROP_MODE_APPEND,s->root,atom("_NET_CLIENT_LIST"),XCB_ATOM_WINDOW,32,wins.size(),wins.data());
    xcb_flush(x);for(auto w:wins)std::cout<<w<<' ';std::cout<<std::endl;
    while(true)pause();
}
