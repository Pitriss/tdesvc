#pragma once
#include "editor_model.hpp"
#include "gui_files.hpp"

// The daemon expands %h and %%. Escape literal percentages from external files
// and file pickers before serializing them into a service definition.
inline std::string service_literal(const std::string &value) {
    std::string out;
    for(char c:value) {
        if(c=='\0'||c=='\r'||c=='\n')throw std::runtime_error("value contains a newline or NUL");
        if(c=='%')out+='%';
        out+=c;
    }
    return out;
}
inline std::string service_command_text(const Strings &args) {
    std::string out;
    for(const auto &arg:args) {
        if(arg.find('\0')!=std::string::npos||arg.find_first_of("\r\n")!=std::string::npos)
            throw std::runtime_error("command argument contains a newline or NUL");
        if(!out.empty())out+=' ';
        out+=quote(arg);
    }
    return out;
}
inline std::string editor_select_program(const std::string &command,const std::string &program) {
    Strings args=trim(command).empty()?Strings{program}:argv_parse(command);
    args.front()=service_literal(program);
    return service_command_text(args);
}
inline std::string editor_prepare_import(const std::string &body,const std::string &id,bool duplicate) {
    if(!valid_name(id))throw std::runtime_error("invalid service identifier");
    validate_editor_text(body,id+".service");
    EditorDocument doc(body);
    // A copy gets a new display name; an import retains the original Name.
    if(duplicate)doc.set(*editor_field("Service","Name"),{id});
    doc.set(*editor_field("Session","Autostart"),{"false"});
    return doc.text();
}
struct DesktopImport {
    std::string name, description, exec, icon, working, path;
    bool terminal=false, elevated=false, dbus=false;
};
// Exec here is the decoded Desktop Entry value, not shell code. Support the
// standard double-quote grammar; reject ambiguous shell syntax and unsupported
// field codes instead of changing the meaning of the launcher silently.
inline Strings desktop_exec_args(const DesktopImport &app) {
    struct Token {std::string value;bool quoted=false;};
    std::vector<Token> tokens;Token token;bool in_quote=false,started=false;
    for(size_t i=0;i<app.exec.size();++i) {
        char c=app.exec[i];
        if(c=='\0'||c=='\r'||c=='\n')throw std::runtime_error("invalid newline or NUL in desktop Exec");
        if(c=='"') {in_quote=!in_quote;token.quoted=true;started=true;continue;}
        if(c=='\\') {
            if(!in_quote||i+1==app.exec.size()||std::string("\"\\$`").find(app.exec[i+1])==std::string::npos)
                throw std::runtime_error("unsupported desktop Exec escape; edit the launcher or define the command manually");
            token.value+=app.exec[++i];started=true;continue;
        }
        if(!in_quote&&(c==' '||c=='\t')) {
            if(started){tokens.push_back(token);token={};started=false;}
            continue;
        }
        if((!in_quote&&std::string("'<>~|&;$*?#()`").find(c)!=std::string::npos)||
           (in_quote&&(c=='$'||c=='`')))
            throw std::runtime_error("unsupported shell syntax in desktop Exec; define the command manually");
        token.value+=c;started=true;
    }
    if(in_quote)throw std::runtime_error("unclosed quote in desktop Exec");
    if(started)tokens.push_back(token);
    if(tokens.empty()||tokens.front().value.empty())throw std::runtime_error("desktop entry has no executable");
    Strings args;
    for(size_t n=0;n<tokens.size();++n) {
        const auto &t=tokens[n];const auto &v=t.value;
        if(!t.quoted&&n>0) {
            if(v=="%f"||v=="%F"||v=="%u"||v=="%U"||v=="%d"||v=="%D"||v=="%n"||v=="%N"||v=="%v"||v=="%m")continue;
            if(v=="%i") {if(!app.icon.empty()){args.push_back("--icon");args.push_back(app.icon);}continue;}
            if(v=="%c") {args.push_back(app.name);continue;}
            if(v=="%k") {if(app.path.empty())throw std::runtime_error("desktop file path unavailable for %k");args.push_back(app.path);continue;}
        }
        std::string expanded;
        for(size_t i=0;i<v.size();++i) {
            if(v[i]=='%') {
                if(i+1==v.size()||v[i+1]!='%')throw std::runtime_error("unsupported or embedded field code in desktop Exec: "+v);
                ++i;
            }
            expanded+=v[i];
        }
        args.push_back(expanded);
    }
    if(args.empty()||args.front().empty()||args.front().find('=')!=std::string::npos)
        throw std::runtime_error("desktop entry does not specify a supported executable");
    return args;
}
inline std::string desktop_definition(const DesktopImport &app,bool proxy) {
    if(app.terminal||app.elevated||app.dbus)
        throw std::runtime_error("Terminal, substitute-user and D-Bus-activated launchers require a manually defined foreground command");
    auto args=desktop_exec_args(app);
    for(auto &arg:args)arg=service_literal(arg);
    auto plain=[](const std::string &v){
        if(v.find('\0')!=std::string::npos||v.find_first_of("\r\n")!=std::string::npos)throw std::runtime_error("desktop metadata contains a newline or NUL");
        return trim(v);
    };
    std::string body="[Service]\nName="+plain(app.name)+"\nDescription="+plain(app.description)+"\nType=desktop\nExecStart="+service_command_text(args)+"\n";
    if(!app.working.empty()) {
        if(!fs::path(app.working).is_absolute()||trim(app.working)!=app.working)throw std::runtime_error("desktop working directory must be an absolute path without surrounding whitespace");
        body+="WorkingDirectory="+service_literal(app.working)+"\n";
    }
    body+="Restart=no\n\n[Tray]\nMode="+std::string(proxy?"proxy":"none")+"\n";
    if(proxy) {
        if(!app.icon.empty()) {
            if(trim(app.icon)!=app.icon)throw std::runtime_error("desktop icon has surrounding whitespace");
            body+="Icon="+service_literal(app.icon)+"\n";
        }
        body+="MatchProcess=true\nStartHidden=true\n";
    }
    body+="\n[Session]\nAutostart=false\n\n[Logging]\nEnabled=true\n";
    validate_editor_text(body,"import.service");
    return body;
}
inline std::string suggested_service_id(std::string name) {
    for(char &c:name)if(!((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='.'||c=='_'||c=='-'))c='-';
    while(!name.empty()&&(name.front()=='.'||name.front()=='_'||name.front()=='-'))name.erase(0,1);
    if(name.size()>80)name.resize(80);
    return valid_name(name)?name:"application";
}
