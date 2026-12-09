#include "../src/gui_files.hpp"
static void check(bool result,const char *message) {
    if(!result)throw std::runtime_error(message);
}
template<class F>static void reject(F action) {
    try {action();}catch(const std::exception &) {return;}
    throw std::runtime_error("expected rejection");
}
int main() {
    char temp[]="/tmp/tdesvc-gui-files-XXXXXX";
    if(!mkdtemp(temp))return 1;
    try {
        fs::path dir=temp,path=dir/"demo.service";
        const std::string before="[Service]\nExecStart=/bin/true\n",after="[Service]\nExecStart=/bin/sleep 15\n";
        std::ofstream(path)<<before;
        check(read_gui_file(path,GUI_DEFINITION_LIMIT)==before,"read original");
        reject([&]{save_gui_definition(path,before,"[Service]\nBogus=yes\n");});
        check(read_gui_file(path,GUI_DEFINITION_LIMIT)==before,"invalid edit altered original");
        save_gui_definition(path,before,after);
        check(read_gui_file(path,GUI_DEFINITION_LIMIT)==after,"save valid edit");
        check(load_spec(path).args==Strings({"/bin/sleep","15"}),"new definition parse");
        reject([&]{save_gui_definition(path,before,before);});
        check(read_gui_file(path,GUI_DEFINITION_LIMIT)==after,"external edit overwritten");
        reject([&]{read_gui_file(path,4);});
        auto link=dir/"link.service";fs::create_symlink(path,link);
        reject([&]{save_gui_definition(link,after,before);});
        reject([&]{read_gui_file(link,GUI_DEFINITION_LIMIT);});
        auto log=dir/"demo.log";
        std::ofstream(log)<<std::string(200,'x')<<"\nlast line\n";
        auto tail=read_gui_file(log,32,true);
        check(tail=="[Showing recent log output]\nlast line\n","bounded log tail");
        std::ofstream(log,std::ios::trunc)<<"new rotated log\n";
        check(read_gui_file(log,32,true)=="new rotated log\n","log rotation");
        for(auto &entry:fs::directory_iterator(dir))
            check(entry.path().filename().string().find(".edit-")!=0,"temporary edit left behind");
        fs::remove_all(dir);
        std::cout<<"PASS: validated saves, conflicts, symlinks, size limits and log snapshots\n";return 0;
    } catch(const std::exception &e) {std::cerr<<e.what()<<'\n';fs::remove_all(temp);return 1;}
}
