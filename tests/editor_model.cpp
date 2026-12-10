#include "../src/editor_model.hpp"
static void check(bool result,const char *message) {if(!result)throw std::runtime_error(message);}
static bool has(const Strings &v,const std::string &s) {return std::find(v.begin(),v.end(),s)!=v.end();}
template<class F>static void reject(F action) {try{action();}catch(const std::exception &){return;}throw std::runtime_error("expected rejection");}
int main() {
    try {
        const fs::path path="example.service";
        const std::string original="# keep this comment\r\n[Service]\r\nName=Volume\r\nExecStart=/usr/bin/pavucontrol-qt --flag \"two words\"\r\nType=desktop\r\nEnvironment=A=one\r\n# keep this too\r\nEnvironment=A=two\r\nRestartDelay=+2\r\n[Tray]\r\nMode=proxy\r\nIcon=volume\r\nStartHidden=yes\r\n[Session]\r\nAutostart=1\r\n[Logging]\r\nKeepFiles=3";
        validate_editor_text(original,path);
        EditorDocument doc(original);check(doc.text()==original,"lossless text parse");
        auto before=editor_form_values(doc),after=before;
        check(before.at("Service.Environment")=="A=one\nA=two","repeatable environment");
        check(before.at("Tray.StartHidden")=="true"&&before.at("Session.Autostart")=="true","boolean aliases");
        check(before.at("Service.RestartDelay")=="2","number normalization");
        check(editor_apply_form(original,before,after)==original,"unchanged form altered text");
        after["Service.Description"]="Mixer";after["Tray.Icon"]="/tmp/volume icon.png";after["Logging.KeepFiles"]="4";
        auto edited=editor_apply_form(original,before,after);validate_editor_text(edited,path);
        check(edited.find("Description=Mixer\r\n")!=std::string::npos,"insert scalar in section");
        check(edited.find("# keep this too\r\nEnvironment=A=two")!=std::string::npos,"comment preserved");
        check(edited.find("RestartDelay=+2")!=std::string::npos,"untouched number spelling");
        check(edited.find("StartHidden=yes")!=std::string::npos,"untouched boolean spelling");
        check(edited.find("Icon=/tmp/volume icon.png")!=std::string::npos,"icon path");
        after["Service.Environment"]="A=changed\nB=two words\nC=3";
        edited=editor_apply_form(original,before,after);validate_editor_text(edited,path);
        check(edited.find("Environment=A=changed\r\n# keep this too\r\nEnvironment=B=two words")!=std::string::npos,"environment update preserves comment");
        check(edited.find("Environment=C=3\r\n")!=std::string::npos,"additional environment");
        after["Tray.Mode"]="none";after["Service.Type"]="simple";
        edited=editor_apply_form(original,before,after);validate_editor_text(edited,path);
        check(edited.find("Icon=")==std::string::npos&&edited.find("StartHidden=")==std::string::npos,"inactive proxy fields removed");
        const std::string minimal="[Service]\nExecStart=/bin/true";
        before=editor_form_values(EditorDocument(minimal));after=before;after["Session.Autostart"]="true";
        edited=editor_apply_form(minimal,before,after);validate_editor_text(edited,path);
        check(edited.find("[Session]\nAutostart=true\n")!=std::string::npos,"create absent section");
        after["Logging.KeepFiles"]="21";reject([&]{validate_editor_text(editor_apply_form(minimal,before,after),path);});
        check(has(editor_suggestions("","[Lo",3).lines,"[Logging]"),"section completion");
        check(has(editor_suggestions("Service","Rest",4).lines,"Restart="),"directive completion");
        check(!has(editor_suggestions("Tray","Rest",4).lines,"Restart="),"section-specific keys");
        check(has(editor_suggestions("Service","Restart=on-",11).lines,"Restart=on-failure"),"enum completion");
        check(has(editor_suggestions("Tray","StartHidden=",12).lines,"StartHidden=true"),"boolean completion");
        check(has(editor_suggestions("Service","RestartDelay=",13).lines,"RestartDelay=2"),"default completion");
        check(editor_suggestions("Service","# Rest",6).lines.empty(),"comments not completed");
        check(has(editor_suggestions("Service","ExecS=/bin/true",5).lines,"ExecStart=/bin/true"),"complete key preserves value");
        check(editor_suggestions("Service","ExecStart=/bin/",15).lines.empty(),"no invented program args");
        check(has(editor_suggestions("Service","Type=one",8).lines,"Type=oneshot"),"oneshot completion");
        check(has(editor_suggestions("Session","Auto",4).lines,"AutostartDelay="),"delay directive completion");
        const Strings services{"first","second","third"};
        auto deps=editor_suggestions("Service","Requires=first, se third",18,services);
        check(has(deps.lines,"Requires=first, second third"),"dependency token completion preserves suffix");
        auto choices=editor_suggestions("Service","After=first ",12,services);
        check(!has(choices.lines,"After=first first")&&has(choices.lines,"After=first second"),"dependency duplicate suppression");
        before=editor_form_values(EditorDocument(minimal));after=before;
        after["Service.Type"]="oneshot";after["Service.Requires"]="first, second";after["Service.After"]="third";after["Session.AutostartDelay"]="10";
        edited=editor_apply_form(minimal,before,after);validate_editor_text(edited,path);
        check(edited.find("Requires=first, second")!=std::string::npos&&edited.find("AutostartDelay=10")!=std::string::npos,"new form values");
        // Every offered field, choice and default is accepted by the daemon parser.
        for(const auto &f:editor_fields()) {
            Strings candidates=f.choices;
            if(f.kind==EditorKind::Boolean)candidates={"true","false"};
            if(f.kind==EditorKind::Number)candidates={std::to_string(f.min),std::to_string(f.max),f.initial};
            if(candidates.empty())candidates={f.kind==EditorKind::Environment?"TEST=x":std::string(f.key)=="ExecStart"?"/bin/true":f.initial};
            for(const auto &v:candidates) {
                EditorDocument candidate(minimal+"\nType=desktop\n[Tray]\nMode=proxy\n");
                if(f.id()=="Service.Type"&&v!="desktop")candidate.set(*editor_field("Tray","Mode"),{"none"});
                candidate.set(f,{v});validate_editor_text(candidate.text(),path);
            }
        }
        std::cout<<"PASS: lossless form, parser validation, environment, tray constraints, completions\n";return 0;
    } catch(const std::exception &e) {std::cerr<<e.what()<<'\n';return 1;}
}
