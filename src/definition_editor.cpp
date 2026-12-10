#include "editor_import.hpp"
#include "definition_editor.hpp"
#include "window_match.hpp"
#include <tqmetaobject.h>
#include <private/tqucom_p.h>
#include <private/tqucomextra_p.h>
#include <tqaccel.h>
#include <tqkeysequence.h>
#include <tqcheckbox.h>
#include <tqcombobox.h>
#include <tqlabel.h>
#include <tqlayout.h>
#include <tqlineedit.h>
#include <tqlistbox.h>
#include <tqpushbutton.h>
#include <tqspinbox.h>
#include <tqtabwidget.h>
#include <tqtextedit.h>
#include <tqtooltip.h>
#include <tqwidgetstack.h>
#include <tqcstring.h>
#include <tqfont.h>
#include <tqfiledialog.h>
#include <tqinputdialog.h>
#include <tqstringlist.h>
#include <tqsyntaxhighlighter.h>
#include <tqpixmap.h>
#include <tqpalette.h>
#include <tdeglobal.h>
#include <kiconloader.h>
#include <kicondialog.h>

static TQString qstr(const std::string &s) {return TQString::fromUtf8(s.data(),static_cast<int>(s.size()));}
static std::string str(const TQString &s) {TQCString v=s.utf8();return std::string(v.data()?v.data():"",v.length());}
static TQLabel *plainLabel(const TQString &text,TQWidget *parent) {
    TQLabel *label=new TQLabel(text,parent);label->setTextFormat(TQt::PlainText);return label;
}
// TQSyntaxHighlighter colors only the displayed paragraphs. Source remains
// PlainText; comments, values and undo history are not rewritten.
class ServiceSyntaxHighlighter : public TQSyntaxHighlighter {
public:
    explicit ServiceSyntaxHighlighter(TQTextEdit *edit):TQSyntaxHighlighter(edit){}
    int highlightParagraph(const TQString &line,int previous) override {
        auto text=str(line),t=trim(text);auto sections=editor_sections();
        if(t.empty())return previous>0?previous:0;
        auto *edit=textEdit();TQFont font=edit->font();
        const TQColor fg=edit->colorGroup().text(),bg=edit->colorGroup().base();
        // Use theme text for all text. The accent is mixed with text to remain
        // readable in both dark and light TDE palettes.
        const TQColor accent=edit->colorGroup().highlight();
        const TQColor emphasis((2*fg.red()+accent.red())/3,(2*fg.green()+accent.green())/3,(2*fg.blue()+accent.blue())/3);
        const TQColor comment((3*fg.red()+bg.red())/4,(3*fg.green()+bg.green())/4,(3*fg.blue()+bg.blue())/4);
        const bool dark=(299*bg.red()+587*bg.green()+114*bg.blue())<128000;
        const TQColor invalid=dark?TQColor(255,155,145):TQColor(155,30,30);
        if(t[0]=='#'||t[0]==';'){font.setItalic(true);setFormat(0,line.length(),font,comment);return previous>0?previous:0;}
        if(t[0]=='['){
            auto section=editor_section(text);auto it=std::find(sections.begin(),sections.end(),section);
            font.setBold(true);setFormat(0,line.length(),font,it==sections.end()?invalid:emphasis);
            return it==sections.end()?0:static_cast<int>(it-sections.begin())+1;
        }
        int eq=line.find('=');
        const auto section=previous>0&&static_cast<size_t>(previous)<=sections.size()?sections[previous-1]:std::string();
        bool known=eq>=0&&editor_field(section,trim(str(line.left(eq))));
        font.setBold(true);setFormat(0,eq>=0?eq:line.length(),font,known?emphasis:invalid);
        return previous>0?previous:0;
    }
};
static int formPage(const EditorField &f) {
    if(std::string(f.section)=="Tray")return 3;
    if(std::string(f.section)=="Session")return 4;
    if(std::string(f.section)=="Logging")return 5;
    if(dependency_field(f.id()))return 6;
    if(f.kind==EditorKind::Environment)return 1;
    if(editor_prefix(f.key,"Restart") || std::string(f.key)=="StopTimeout")return 2;
    return 0;
}
ServiceDefinitionEditor::ServiceDefinitionEditor(TQWidget *parent,const std::string &path,const std::string &original)
    : TQDialog(parent,"definition-editor",true),path_(path),base_(original) {
    setCaption(qstr("Edit "+fs::path(path).stem().string()));
    TQVBoxLayout *layout=new TQVBoxLayout(this,8,6);
    layout->addWidget(plainLabel(qstr(path),this));
    TQHBoxLayout *modes=new TQHBoxLayout(layout,4);
    formButton_=new TQPushButton("Form",this);
    sourceButton_=new TQPushButton("Source text",this);
    modes->addWidget(formButton_);modes->addWidget(sourceButton_);modes->addStretch(1);
    connect(formButton_,TQ_SIGNAL(clicked()),this,TQ_SLOT(showForm()));
    connect(sourceButton_,TQ_SIGNAL(clicked()),this,TQ_SLOT(showSource()));
    stack_=new TQWidgetStack(this);layout->addWidget(stack_,1);
    TQTabWidget *tabs=new TQTabWidget(stack_);
    stack_->addWidget(tabs,0);
    const char *names[]={"General","Environment","Restart","Tray","Session","Logging","Dependencies"};
    TQWidget *pages[7];TQVBoxLayout *pageLayouts[7];
    for(int i=0;i<7;++i) {
        pages[i]=new TQWidget(tabs);pageLayouts[i]=new TQVBoxLayout(pages[i],8,6);
        tabs->addTab(pages[i],names[i]);
    }
    for(const auto &f:editor_fields()) {
        int p=formPage(f);TQWidget *page=pages[p];TQWidget *field=0;
        TQLabel *label=plainLabel(qstr(f.key),page);
        if(f.kind==EditorKind::Choice) {
            TQComboBox *combo=new TQComboBox(false,page);
            for(const auto &c:f.choices)combo->insertItem(qstr(c));
            if(f.id()=="Service.Type"||f.id()=="Tray.Mode")connect(combo,TQ_SIGNAL(activated(int)),this,TQ_SLOT(updateTray()));
            field=combo;
        } else if(f.kind==EditorKind::Boolean)field=new TQCheckBox(page);
        else if(f.kind==EditorKind::Number)field=new TQSpinBox(f.min,f.max,1,page);
        else if(f.kind==EditorKind::Environment) {
            TQTextEdit *edit=new TQTextEdit(page);edit->setTextFormat(TQt::PlainText);edit->setWordWrap(TQTextEdit::NoWrap);
            edit->setMinimumHeight(100);field=edit;
        } else field=new TQLineEdit(page);
        fields_[f.id()]=field;labels_[f.id()]=label;
        label->setBuddy(field);
        TQToolTip::add(label,qstr(f.help));TQToolTip::add(field,qstr(f.help));
        if(f.kind==EditorKind::Environment) {
            pageLayouts[p]->addWidget(plainLabel(qstr(f.help),page));pageLayouts[p]->addWidget(label);pageLayouts[p]->addWidget(field,1);
        } else {
            TQHBoxLayout *row=new TQHBoxLayout(pageLayouts[p],6);label->setMinimumWidth(140);row->addWidget(label);row->addWidget(field,1);
            if(dependency_field(f.id())) {
                auto *add=new TQPushButton("Add service...",page);add->setAutoDefault(false);row->addWidget(add);
                if(f.id()=="Service.Requires")connect(add,TQ_SIGNAL(clicked()),this,TQ_SLOT(addRequired()));
                else connect(add,TQ_SIGNAL(clicked()),this,TQ_SLOT(addAfter()));
                TQToolTip::add(add,"Select another existing service by its identifier.");
            }
            if(f.id()=="Service.ExecStart") {
                auto *browse=new TQPushButton("Browse...",page);browse->setAutoDefault(false);row->addWidget(browse);
                connect(browse,TQ_SIGNAL(clicked()),this,TQ_SLOT(browseProgram()));
                TQToolTip::add(browse,"Select an executable file. Keep the existing command arguments.");
            }
            if(f.id()=="Tray.Icon") {
                iconPreview_=plainLabel("",page);iconPreview_->setFixedSize(32,32);iconPreview_->setAlignment(TQt::AlignCenter);row->addWidget(iconPreview_);
                iconButton_=new TQPushButton("Choose icon...",page);iconButton_->setAutoDefault(false);row->addWidget(iconButton_);
                connect(iconButton_,TQ_SIGNAL(clicked()),this,TQ_SLOT(chooseIcon()));
                connect(field,TQ_SIGNAL(textChanged(const TQString&)),this,TQ_SLOT(updateIconPreview()));
                TQToolTip::add(iconButton_,"Choose an icon from the TDE theme or an image file.");
            }
            if(f.id()=="Tray.WindowMatch"){detectButton_=new TQPushButton("Detect...",page);detectButton_->setAutoDefault(false);row->addWidget(detectButton_);connect(detectButton_,TQ_SIGNAL(clicked()),this,TQ_SLOT(detectWindow()));TQToolTip::add(detectButton_,"Click a window to fill its class, instance and escaped title regex. Escape or right click cancels.");}
        }
    }
    pageLayouts[3]->addWidget(plainLabel("Proxy options are available for desktop services in proxy mode.\nChanging away from proxy removes its directives when saved.",pages[3]));
    pageLayouts[4]->addWidget(plainLabel("The existing Enable/Disable override takes precedence over this default.",pages[4]));
    pageLayouts[6]->addWidget(plainLabel("Requires starts missing prerequisites and waits for success.\nAfter only orders services that are already requested.\nOneshot prerequisites must finish with exit status 0.",pages[6]));
    for(int i=0;i<7;++i)if(i!=1)pageLayouts[i]->addStretch(1);

    TQWidget *sourcePage=new TQWidget(stack_);stack_->addWidget(sourcePage,1);
    TQHBoxLayout *sourceLayout=new TQHBoxLayout(sourcePage,0,6);
    source_=new TQTextEdit(sourcePage);source_->setTextFormat(TQt::PlainText);source_->setWordWrap(TQTextEdit::NoWrap);
    TQFont mono("monospace");mono.setStyleHint(TQFont::TypeWriter);source_->setFont(mono);
    highlighter_=new ServiceSyntaxHighlighter(source_);
    sourceLayout->addWidget(source_,3);
    TQWidget *side=new TQWidget(sourcePage);TQVBoxLayout *sideLayout=new TQVBoxLayout(side,0,4);sourceLayout->addWidget(side,2);
    sideLayout->addWidget(plainLabel("Suggestions (Ctrl+Space)",side));
    suggestions_=new TQListBox(side);sideLayout->addWidget(suggestions_,1);
    help_=plainLabel("",side);help_->setAlignment(TQt::AlignLeft|TQt::AlignTop|TQt::WordBreak);help_->setMinimumHeight(72);sideLayout->addWidget(help_);
    insertButton_=new TQPushButton("Insert selected",side);sideLayout->addWidget(insertButton_);
    connect(source_,TQ_SIGNAL(textChanged()),this,TQ_SLOT(updateSuggestions()));
    connect(source_,TQ_SIGNAL(cursorPositionChanged(int,int)),this,TQ_SLOT(updateSuggestions()));
    connect(suggestions_,TQ_SIGNAL(selected(int)),this,TQ_SLOT(insertSuggestion()));
    connect(insertButton_,TQ_SIGNAL(clicked()),this,TQ_SLOT(insertSuggestion()));
    accel_=new TQAccel(this);accel_->connectItem(accel_->insertItem(TQKeySequence("Ctrl+Space")),this,TQ_SLOT(focusSuggestions()));
    error_=plainLabel("",this);error_->setAlignment(TQt::AlignLeft|TQt::WordBreak);layout->addWidget(error_);
    TQHBoxLayout *buttons=new TQHBoxLayout(layout,4);buttons->addStretch(1);
    TQPushButton *save=new TQPushButton("Save and reload",this);save->setAutoDefault(false);
    TQPushButton *cancel=new TQPushButton("Cancel",this);cancel->setAutoDefault(false);
    buttons->addWidget(save);buttons->addWidget(cancel);
    connect(save,TQ_SIGNAL(clicked()),this,TQ_SLOT(saveDefinition()));connect(cancel,TQ_SIGNAL(clicked()),this,TQ_SLOT(reject()));
    formButton_->setAutoDefault(false);sourceButton_->setAutoDefault(false);insertButton_->setAutoDefault(false);
    resize(820,560);
    loadSource(original);
    try {loadForm(original);setMode(true);}catch(const std::exception &e){setMode(false);showProblem(e.what());}
}
ServiceDefinitionEditor::~ServiceDefinitionEditor() {delete highlighter_;}
void ServiceDefinitionEditor::showProblem(const std::string &message) {error_->setText(qstr(message));}
void ServiceDefinitionEditor::setMode(bool form) {
    form_=form;formButton_->setEnabled(!form);sourceButton_->setEnabled(form);accel_->setEnabled(!form);
    stack_->raiseWidget(form?0:1);showProblem("");
    if(!form){source_->setFocus();updateSuggestions();}
}
void ServiceDefinitionEditor::loadForm(const std::string &body) {
    validate_editor_text(body,path_);
    auto values=editor_form_values(EditorDocument(body));busy_=true;
    for(const auto &f:editor_fields()) {
        auto *w=fields_.at(f.id());const auto &v=values.at(f.id());
        switch(f.kind) {
        case EditorKind::Choice: static_cast<TQComboBox*>(w)->setCurrentItem(static_cast<int>(std::find(f.choices.begin(),f.choices.end(),v)-f.choices.begin()));break;
        case EditorKind::Boolean: static_cast<TQCheckBox*>(w)->setChecked(v=="true");break;
        case EditorKind::Number: static_cast<TQSpinBox*>(w)->setValue(std::stoi(v));break;
        case EditorKind::Environment: static_cast<TQTextEdit*>(w)->setText(qstr(v));break;
        case EditorKind::Text: static_cast<TQLineEdit*>(w)->setText(qstr(v));break;
        }
    }
    base_=body;before_=formValues();busy_=false;updateTray();
}
void ServiceDefinitionEditor::loadSource(const std::string &body) {
    base_=body;busy_=true;source_->setText(qstr(body));sourceSnapshot_=str(source_->text());busy_=false;
}
EditorValues ServiceDefinitionEditor::formValues() const {
    EditorValues values;
    for(const auto &f:editor_fields()) {
        auto *w=fields_.at(f.id());std::string value;
        switch(f.kind) {
        case EditorKind::Choice:value=str(static_cast<TQComboBox*>(w)->currentText());break;
        case EditorKind::Boolean:value=static_cast<TQCheckBox*>(w)->isChecked()?"true":"false";break;
        case EditorKind::Number:value=std::to_string(static_cast<TQSpinBox*>(w)->value());break;
        case EditorKind::Environment:value=str(static_cast<TQTextEdit*>(w)->text());break;
        case EditorKind::Text:value=str(static_cast<TQLineEdit*>(w)->text());break;
        }
        values[f.id()]=value;
    }
    return values;
}
std::string ServiceDefinitionEditor::body() const {
    if(form_)return editor_apply_form(base_,before_,formValues());
    auto current=str(source_->text());return current==sourceSnapshot_?base_:current;
}
void ServiceDefinitionEditor::showForm() {
    if(form_)return;
    try {loadForm(body());setMode(true);}catch(const std::exception &e){showProblem(e.what());}
}
void ServiceDefinitionEditor::showSource() {
    if(!form_)return;
    loadSource(body());setMode(false);
}
void ServiceDefinitionEditor::updateTray() {
    if(busy_)return;
    auto *type=static_cast<TQComboBox*>(fields_.at("Service.Type"));
    auto *mode=static_cast<TQComboBox*>(fields_.at("Tray.Mode"));
    bool desktop=type->currentText()=="desktop";
    if(!desktop)mode->setCurrentItem(0);
    mode->setEnabled(desktop);labels_.at("Tray.Mode")->setEnabled(desktop);
    bool proxy=desktop&&mode->currentText()=="proxy";
    detectButton_->setEnabled(proxy);iconButton_->setEnabled(proxy);iconPreview_->setEnabled(proxy);
    updateIconPreview();
    for(const auto &f:editor_fields())if(proxy_only(f)){fields_.at(f.id())->setEnabled(proxy);labels_.at(f.id())->setEnabled(proxy);}
}
void ServiceDefinitionEditor::addDependency(const std::string &fieldId) {
    try {
        auto *field=static_cast<TQLineEdit*>(fields_.at(fieldId));
        auto ids=dependency_ids(str(field->text()));TQStringList choices;
        for(const auto &id:editor_service_ids(path_))if(std::find(ids.begin(),ids.end(),id)==ids.end())choices<<qstr(id);
        if(choices.isEmpty()){showProblem("No additional services available.");return;}
        bool ok=false;auto selected=TQInputDialog::getItem("Add dependency","Service identifier:",choices,0,false,&ok,this);
        if(ok&&!selected.isEmpty()){ids.push_back(str(selected));field->setText(qstr(join_ids(ids)));showProblem("");}
    }catch(const std::exception &e){showProblem(e.what());}
}
void ServiceDefinitionEditor::addRequired(){addDependency("Service.Requires");}
void ServiceDefinitionEditor::addAfter(){addDependency("Service.After");}
void ServiceDefinitionEditor::browseProgram() {
    auto *field=static_cast<TQLineEdit*>(fields_.at("Service.ExecStart"));
    try {
        std::string start="/usr/bin";auto command=str(field->text());
        if(!trim(command).empty()) {
            auto executable=replace_home(argv_parse(command).front(),env("HOME"));
            auto path=find_program(executable,get_env());if(!path.empty()&&fs::path(path).is_absolute())start=fs::path(path).parent_path().string();
        }
        auto picked=TQFileDialog::getOpenFileName(qstr(start),"All files (*)",this,0,"Select executable");
        if(picked.isEmpty())return;
        auto path=str(picked);
        if(!fs::path(path).is_absolute()||!fs::is_regular_file(path)||access(path.c_str(),X_OK)!=0)
            throw std::runtime_error("Select an executable regular file");
        field->setText(qstr(editor_select_program(command,path)));showProblem("");
    }catch(const std::exception &e){showProblem(e.what());}
}
void ServiceDefinitionEditor::chooseIcon() {
    auto picked=TDEIconDialog::getIcon(TDEIcon::Small,TDEIcon::Any,false,0,false,this,"Select tray icon");
    if(picked.isEmpty())return;
    try {
        auto name=str(picked);if(trim(name)!=name)throw std::runtime_error("icon path has surrounding whitespace");
        static_cast<TQLineEdit*>(fields_.at("Tray.Icon"))->setText(qstr(service_literal(name)));showProblem("");
    }catch(const std::exception &e){showProblem(e.what());}
}
void ServiceDefinitionEditor::updateIconPreview() {
    auto name=replace_home(str(static_cast<TQLineEdit*>(fields_.at("Tray.Icon"))->text()),env("HOME"));
    if(name.empty()){iconPreview_->clear();return;}
    auto pix=TDEGlobal::iconLoader()->loadIcon(qstr(name),TDEIcon::Small,24,TDEIcon::DefaultState,0,true);
    if(pix.isNull()){iconPreview_->setText("?");return;}
    iconPreview_->setPixmap(pix);
}
void ServiceDefinitionEditor::detectWindow() {
    showProblem("Click the target window with the crosshair. Escape or right click cancels.");
    error_->repaint();
    try {
        WindowProbe probe;auto info=probe.pick();
        if(!info.id){showProblem("");return;}
        auto safe=[](const std::string &v){return trim(v)==v&&v.find_first_of("\r\n") == std::string::npos;};
        if(!safe(info.klass)||!safe(info.instance))throw std::runtime_error("WM_CLASS cannot be represented safely in the service file");
        static_cast<TQLineEdit*>(fields_.at("Tray.WindowClass"))->setText(qstr(info.klass));
        static_cast<TQLineEdit*>(fields_.at("Tray.WindowInstance"))->setText(qstr(info.instance));
        static_cast<TQLineEdit*>(fields_.at("Tray.WindowMatch"))->setText(qstr(info.title.empty()?std::string():exact_window_title(info.title)));
        showProblem(info.pid?"Window detected. Clear the title regex if the title changes dynamically.":"Window detected but has no _NET_WM_PID. The supervisor cannot safely dock it.");
    } catch(const std::exception &e){showProblem(e.what());}
}
void ServiceDefinitionEditor::updateSuggestions() {
    if(busy_||form_)return;
    int para=0,pos=0;source_->getCursorPosition(&para,&pos);
    if(para<0)return;
    std::string section;
    for(int i=0;i<para;++i){auto s=editor_section(str(source_->text(i)));if(!s.empty())section=s;}
    auto text=source_->text(para);
    auto result=editor_suggestions(section,str(text),str(text.left(pos)).size(),editor_service_ids(path_));
    suggestions_->clear();for(const auto &line:result.lines)suggestions_->insertItem(qstr(line));
    if(!result.lines.empty())suggestions_->setCurrentItem(0);
    help_->setText(qstr(result.help));insertButton_->setEnabled(!result.lines.empty());
}
void ServiceDefinitionEditor::focusSuggestions() {
    if(form_)return;
    updateSuggestions();if(suggestions_->count())suggestions_->setFocus();
}
void ServiceDefinitionEditor::insertSuggestion() {
    if(form_||suggestions_->currentItem()<0)return;
    TQString line=suggestions_->currentText();int para=0,pos=0;source_->getCursorPosition(&para,&pos);
    if(para<0)return;
    busy_=true;
    source_->setSelection(para,0,para,source_->text(para).length());
    source_->insert(line);source_->setFocus();busy_=false;updateSuggestions();
}
void ServiceDefinitionEditor::saveDefinition() {
    try {validate_editor_dependencies(body(),path_);accept();}catch(const std::exception &e){showProblem(e.what());}
}
#include "definition_editor.moc"
