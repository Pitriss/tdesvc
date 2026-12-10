#pragma once
#include "config.hpp"

// The editor offers only directives understood by the current parser. Values
// remain textual until validated by parse_spec, the same parser as the daemon.
enum class EditorKind { Text, Choice, Boolean, Number, Environment };
struct EditorField {
    const char *section, *key, *initial, *help;
    EditorKind kind;
    Strings choices;
    int min=0, max=0;
    std::string id() const { return std::string(section)+"."+key; }
};
inline const std::vector<EditorField> &editor_fields() {
    using K=EditorKind;
    static const std::vector<EditorField> fields={
        {"Service","Name","","Display name (defaults to the service identifier).",K::Text,{}},
        {"Service","Description","","Description of the service.",K::Text,{}},
        {"Service","Type","simple","Foreground process, desktop application, or oneshot (complete on exit 0).",K::Choice,{"simple","desktop","oneshot"}},
        {"Service","Requires","","Service identifiers, separated by spaces or commas. Start and wait for required services.",K::Text,{}},
        {"Service","After","","Service identifiers, separated by spaces or commas. Wait for requested services; does not start them.",K::Text,{}},
        {"Service","ExecStart","","Required executable and arguments; shell-like quoting, no implicit shell.",K::Text,{}},
        {"Service","WorkingDirectory","%h","Working directory; %h is the session home.",K::Text,{}},
        {"Service","Environment","","One KEY=value per line. Repeated keys use the last value.",K::Environment,{}},
        {"Service","Restart","no","Restart policy: never, on failure, or after any unexpected exit (always is not valid for oneshot).",K::Choice,{"no","on-failure","always"}},
        {"Service","RestartDelay","2","Delay before restart, in seconds (1-3600; default 2).",K::Number,{},1,3600},
        {"Service","RestartLimit","5","Restart attempts per interval (1-100; default 5).",K::Number,{},1,100},
        {"Service","RestartInterval","60","Rate-limit window in seconds (1-86400; default 60).",K::Number,{},1,86400},
        {"Service","StopTimeout","5","Seconds before forced stop (1-30; default 5).",K::Number,{},1,30},
        {"Tray","Mode","none","none, native (application handles its tray) or proxy (ksystraycmd). Requires desktop for native/proxy.",K::Choice,{"none","native","proxy"}},
        {"Tray","Icon","","TDE icon name or absolute image path. Proxy only.",K::Text,{}},
        {"Tray","WindowClass","","Exact WM_CLASS class (case sensitive). Optional; proxy only.",K::Text,{}},
        {"Tray","WindowInstance","","Exact WM_CLASS instance (case sensitive). Optional; proxy only.",K::Text,{}},
        {"Tray","WindowMatch","","Optional case-sensitive title regex, in addition to verified process ownership. Proxy only.",K::Text,{}},
        {"Tray","MatchProcess","true","Process ownership is mandatory; cannot be disabled.",K::Choice,{"true"}},
        {"Tray","StartHidden","true","Hide the target window at startup. Proxy only; default true.",K::Boolean,{}},
        {"Tray","OnTop","false","Keep the window above others. Proxy only; default false.",K::Boolean,{}},
        {"Session","Autostart","false","Default at session startup; enable/disable overrides take precedence.",K::Boolean,{}},
        {"Session","AutostartDelay","0","Seconds from supervisor startup, for enabled autostart services only (0-3600).",K::Number,{},0,3600},
        {"Logging","Enabled","true","Capture standard output and error (default true).",K::Boolean,{}},
        {"Logging","MaxSize","5M","Rotation size: 1K to 1G, or bytes; default 5M.",K::Text,{}},
        {"Logging","KeepFiles","3","Rotated log files (0-20; default 3).",K::Number,{},0,20}
    };
    return fields;
}
inline const EditorField *editor_field(const std::string &section,const std::string &key) {
    for(const auto &f:editor_fields()) if(section==f.section && key==f.key)return &f;
    return nullptr;
}
inline bool proxy_only(const EditorField &f) {return std::string(f.section)=="Tray" && std::string(f.key)!="Mode";}
inline Strings editor_sections() {return {"Service","Tray","Session","Logging"};}
inline std::string editor_section(const std::string &line) {
    auto t=trim(line);
    return t.size()>=2 && t.front()=='[' && t.back()==']' ? t.substr(1,t.size()-2) : std::string();
}
inline void validate_editor_text(const std::string &body,const fs::path &path) {
    std::istringstream input(body); (void)parse_spec(input,path);
}
// Save validates the candidate together with its siblings, without modifying
// any files. Form/source switching still permits incomplete dependency edits.
inline void validate_editor_dependencies(const std::string &body,const fs::path &path) {
    auto specs=read_specs(path.parent_path(),path);
    std::istringstream input(body);specs[path.stem().string()]=parse_spec(input,path);
    validate_dependencies(specs);
}
inline Strings editor_service_ids(const fs::path &path) {
    Strings ids;std::error_code ec;
    for(fs::directory_iterator it(path.parent_path(),ec),end;!ec&&it!=end;it.increment(ec)) {
        const auto &p=it->path();auto id=p.stem().string();std::error_code file_error;
        if(p.extension()==".service"&&p!=path&&it->is_regular_file(file_error)&&valid_name(id))ids.push_back(id);
    }
    std::sort(ids.begin(),ids.end());return ids;
}
inline bool dependency_field(const std::string &id) {return id=="Service.Requires"||id=="Service.After";}
// Preserve comments, key order, repeated sections, and line endings. A form
// edit rewrites only directives whose displayed values actually changed.
class EditorDocument {
    struct Line { std::string text,eol; };
    std::vector<Line> lines_;
    std::string eol_="\n";
    static std::string key_of(const std::string &line) {
        auto t=trim(line); if(t.empty() || t[0]=='#' || t[0]==';' || t[0]=='[')return {};
        auto eq=t.find('='); return eq==std::string::npos ? std::string() : trim(t.substr(0,eq));
    }
    void insert(size_t pos,const std::string &line) {
        if(pos && lines_[pos-1].eol.empty())lines_[pos-1].eol=eol_;
        lines_.insert(lines_.begin()+pos,{line,eol_});
    }
public:
    explicit EditorDocument(const std::string &body) {
        size_t pos=0; bool first=true;
        while(pos<body.size()) {
            size_t end=body.find('\n',pos);
            if(end==std::string::npos){lines_.push_back({body.substr(pos),{}});break;}
            bool cr=end>pos && body[end-1]=='\r';
            std::string eol=cr?"\r\n":"\n";
            if(first){eol_=eol;first=false;}
            lines_.push_back({body.substr(pos,end-pos-(cr?1:0)),eol});pos=end+1;
        }
    }
    std::string text() const {std::string out;for(const auto &l:lines_)out+=l.text+l.eol;return out;}
    Strings values(const EditorField &f) const {
        Strings result;std::string section;
        for(const auto &l:lines_) {
            auto s=editor_section(l.text); if(!s.empty()){section=s;continue;}
            if(section==f.section && key_of(l.text)==f.key)result.push_back(trim(l.text.substr(l.text.find('=')+1)));
        }
        return result;
    }
    void set(const EditorField &f,const Strings &values) {
        auto old=this->values(f); if(old==values)return;
        std::string section;std::vector<size_t> positions;
        for(size_t i=0;i<lines_.size();++i) {
            auto s=editor_section(lines_[i].text);if(!s.empty()){section=s;continue;}
            if(section==f.section && key_of(lines_[i].text)==f.key)positions.push_back(i);
        }
        size_t common=std::min(positions.size(),values.size());
        for(size_t i=0;i<common;++i) {
            if(old[i]==values[i])continue;
            auto &line=lines_[positions[i]].text;auto eq=line.find('=');
            line=line.substr(0,eq+1)+values[i];
        }
        for(size_t i=positions.size();i>common;--i)lines_.erase(lines_.begin()+positions[i-1]);
        if(values.size()<=common)return;
        // Insert into the last occurrence of the section, or create it.
        size_t end=lines_.size();bool found=false;section.clear();
        for(size_t i=0;i<lines_.size();++i) {
            auto s=editor_section(lines_[i].text);if(s.empty())continue;
            if(section==f.section)end=i;
            if(s==f.section){found=true;end=lines_.size();}
            section=s;
        }
        if(!found){if(!lines_.empty()&&!trim(lines_.back().text).empty())insert(lines_.size(),"");insert(lines_.size(),std::string("[")+f.section+"]");end=lines_.size();}
        // Keep separating blank lines at the end of the section.
        while(end>0 && trim(lines_[end-1].text).empty())--end;
        for(size_t i=common;i<values.size();++i)insert(end++,std::string(f.key)+"="+values[i]);
    }
};
inline Strings editor_split_environment(const std::string &value) {
    std::istringstream in(value);std::string line;Strings out;
    while(std::getline(in,line))if(!trim(line).empty())out.push_back(trim(line));
    return out;
}
inline std::string editor_join_environment(const Strings &values) {
    std::string out;for(const auto &v:values){if(!out.empty())out+='\n';out+=v;}return out;
}
inline std::string editor_display_value(const EditorDocument &doc,const EditorField &f) {
    auto values=doc.values(f);
    if(f.kind==EditorKind::Environment)return editor_join_environment(values);
    auto value=values.empty()?std::string(f.initial):values.front();
    if(f.kind==EditorKind::Boolean)return boolean(value)?"true":"false";
    if(f.kind==EditorKind::Number)return std::to_string(number(value,f.min,f.max));
    return value;
}
using EditorValues=std::map<std::string,std::string>;
inline EditorValues editor_form_values(const EditorDocument &doc) {
    EditorValues values;for(const auto &f:editor_fields())values[f.id()]=editor_display_value(doc,f);return values;
}
inline std::string editor_apply_form(const std::string &body,const EditorValues &before,const EditorValues &after) {
    EditorDocument doc(body);
    bool proxy=after.at("Service.Type")=="desktop" && after.at("Tray.Mode")=="proxy";
    for(const auto &f:editor_fields()) {
        auto id=f.id();const auto &v=after.at(id);
        if(proxy_only(f) && !proxy){doc.set(f,{});continue;}
        if(before.at(id)==v)continue;
        if(f.kind==EditorKind::Environment)doc.set(f,editor_split_environment(v));
        else doc.set(f,{v});
    }
    return doc.text();
}
struct EditorSuggestions { Strings lines; std::string help; };
inline bool editor_prefix(const std::string &s,const std::string &prefix){return s.compare(0,prefix.size(),prefix)==0;}
// Suggestions are complete replacement lines. The user explicitly chooses one;
// no executable is run and no arbitrary program argument is guessed.
inline EditorSuggestions editor_suggestions(const std::string &section,const std::string &line,size_t caret,const Strings &service_ids={}) {
    EditorSuggestions r;auto t=trim(line);auto prefix=trim(line.substr(0,std::min(caret,line.size())));
    size_t indent_len=line.find_first_not_of(" \t");if(indent_len==std::string::npos)indent_len=line.size();
    auto indent=line.substr(0,indent_len);
    if(!t.empty()&&(t[0]=='#'||t[0]==';')){r.help="Comment line.";return r;}
    if(section.empty()||(!t.empty()&&t[0]=='[')||t.empty()) {
        for(const auto &s:editor_sections()) {std::string header="["+s+"]";if(t.empty()||editor_prefix(header,prefix))r.lines.push_back(indent+header);}
        if(!t.empty()&&t[0]=='['){r.help="Section headers";return r;}
    }
    auto eq=line.find('=');
    if(eq!=std::string::npos && caret>eq) {
        auto f=editor_field(section,trim(line.substr(0,eq)));
        if(!f){r.help="Unknown key in this section.";return r;}
        r.help=f->help;
        if(dependency_field(f->id())) {
            // Complete the token at the caret, preserving all other IDs and
            // separators, including tokens after the caret.
            caret=std::min(caret,line.size());
            size_t begin=caret,end=caret;
            auto separator=[](char c){return c==','||c==' '||c=='\t';};
            while(begin>eq+1&&!separator(line[begin-1]))--begin;
            while(end<line.size()&&!separator(line[end]))++end;
            auto p=line.substr(begin,caret-begin);
            auto other=line.substr(eq+1,begin-eq-1)+" "+line.substr(end);
            std::replace(other.begin(),other.end(),',',' ');
            std::istringstream words(other);Strings used;std::string word;
            while(words>>word)used.push_back(word);
            for(const auto &id:service_ids)if(editor_prefix(id,p)&&std::find(used.begin(),used.end(),id)==used.end())
                r.lines.push_back(line.substr(0,begin)+id+line.substr(end));
            return r;
        }
        auto p=trim(line.substr(eq+1,caret-eq-1));Strings vals=f->choices;
        if(f->kind==EditorKind::Boolean)vals={"true","false"};
        else if(vals.empty()&&*f->initial)vals={f->initial};
        for(const auto &v:vals)if(editor_prefix(v,p))r.lines.push_back(line.substr(0,eq+1)+v);
        return r;
    }
    for(const auto &f:editor_fields())if(section==f.section && editor_prefix(f.key,prefix)) {
        std::string suffix=eq==std::string::npos?"=":line.substr(eq);
        r.lines.push_back(indent+f.key+suffix);
    }
    r.help=section.empty()?"Choose a section first.":"Directives in ["+section+"]. Select a suggestion to insert it.";
    return r;
}
