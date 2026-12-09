#include "../src/editor_import.hpp"
static void check(bool result,const char *message) {if(!result)throw std::runtime_error(message);}
template<class F>static void reject(F action) {try{action();}catch(const std::exception &){return;}throw std::runtime_error("expected rejection");}
static Spec parse(const std::string &s) {std::istringstream input(s);return parse_spec(input,"test.service");}
int main() {
    char temp[]="/tmp/tdesvc-import-XXXXXX";
    if(!mkdtemp(temp))return 1;
    try {
        DesktopImport app{"Sample name","Sample comment","/bin/demo \"two words\" %U %i %c %k --literal=%%h \"a'b\" \"\\$HOME\"","sample-icon","/tmp/a %h","/tmp/sample.desktop"};
        auto body=desktop_definition(app,true);auto spec=parse(body);
        check(spec.type=="desktop"&&spec.tray_mode=="proxy"&&spec.tray_icon=="sample-icon"&&!spec.autostart,"proxy defaults");
        check(spec.title==app.name&&spec.description==app.description,"desktop metadata");
        check(launch_argv(spec,"/home/test",{})==Strings({"/bin/demo","two words","--icon","sample-icon","Sample name","/tmp/sample.desktop","--literal=%h","a'b","$HOME"}),"field codes and literal percent expansion");
        check(replace_home(spec.working,"/home/test")=="/tmp/a %h","literal working path");
        auto ordinary=parse(desktop_definition(app,false));check(ordinary.tray_mode=="none"&&ordinary.tray_icon.empty(),"ordinary desktop service");
        app.exec="demo %f %F %u %U %d %D %n %N %v %m %i";app.icon.clear();
        check(desktop_exec_args(app)==Strings({"demo"}),"no input files or missing icon");
        app.exec="demo \"\" \"a\\\"b\" \"a\\\\b\"";
        check(desktop_exec_args(app)==Strings({"demo","","a\"b","a\\b"}),"quoted empty and escaped arguments");
        for(const auto &bad:Strings{"demo %z","demo --file=%f","demo \"%f\"","demo | other","demo 'words'","demo \"bad","FOO=bar demo","demo $HOME","demo \\","demo\nother"}) {
            app.exec=bad;reject([&]{desktop_definition(app,false);});
        }
        app.exec="demo";app.terminal=true;reject([&]{desktop_definition(app,false);});app.terminal=false;
        app.elevated=true;reject([&]{desktop_definition(app,false);});app.elevated=false;
        app.dbus=true;reject([&]{desktop_definition(app,false);});app.dbus=false;
        app.working="relative";reject([&]{desktop_definition(app,false);});app.working="/tmp";
        app.name="a\nExecStart=/bin/false";reject([&]{desktop_definition(app,false);});
        auto picked=editor_select_program("old --flag 'two words' %h %%h", "/tmp/a'b %h");
        auto args=argv_parse(picked);check(args==Strings({"/tmp/a'b %%h","--flag","two words","%h","%%h"}),"browse preserves arguments");
        check(replace_home(args[0],"/home/user")=="/tmp/a'b %h","browse escapes literal percent");
        check(argv_parse(editor_select_program("","/bin/true"))==Strings({"/bin/true"}),"empty command browse");
        reject([&]{editor_select_program("old 'bad","/bin/true");});
        check(suggested_service_id("...invalid name")=="invalid-name","suggest valid id");
        const std::string original="# keep\r\n[Service]\r\nName=Original\r\nExecStart=/bin/true\r\nEnvironment=A=x\r\n[Session]\r\nAutostart=true\r\n";
        auto copy=editor_prepare_import(original,"new-copy",true);auto imported=editor_prepare_import(original,"imported",false);
        check(copy.find("# keep\r\n")!=std::string::npos&&parse(copy).title=="new-copy"&&!parse(copy).autostart,"duplicate keeps comments and disables autostart");
        check(parse(imported).title=="Original"&&!parse(imported).autostart&&parse(imported).vars.at("A")=="x","import keeps name and environment");
        check(parse(original).autostart,"source unchanged");
        fs::path dir=temp,path=dir/"copy.service";
        write_new_gui_definition(path,original);check(read_gui_file(path,GUI_DEFINITION_LIMIT)==original,"byte exact export");
        reject([&]{write_new_gui_definition(path,copy);});check(read_gui_file(path,GUI_DEFINITION_LIMIT)==original,"no overwrite");
        auto link=dir/"symlink.service";fs::create_symlink(path,link);reject([&]{write_new_gui_definition(link,copy);});
        auto invalid=dir/"invalid.service";reject([&]{write_new_gui_definition(invalid,"[Service]\nBogus=yes\n");});check(!fs::exists(invalid),"invalid not published");
        reject([&]{write_new_gui_definition(invalid,std::string(GUI_DEFINITION_LIMIT+1,'x'));});
        for(auto &entry:fs::directory_iterator(dir))check(entry.path().filename().string().find(".new-")!=0,"no temp leaks");
        fs::remove_all(dir);std::cout<<"PASS: desktop import, argument quoting, safe copies and atomic exports\n";return 0;
    }catch(const std::exception &e){std::cerr<<e.what()<<'\n';fs::remove_all(temp);return 1;}
}
