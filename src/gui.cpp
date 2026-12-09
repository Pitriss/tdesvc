#include "gui_files.hpp"
#ifndef TDESVC_VERSION
#define TDESVC_VERSION "unknown"
#endif
#include <tdeapplication.h>
#include <tqmetaobject.h>
#include <private/tqucom_p.h>
#include <private/tqucomextra_p.h>
#include <tdecmdlineargs.h>
#include <tdemainwindow.h>
#include <tqcheckbox.h>
#include <tqdialog.h>
#include <tqinputdialog.h>
#include <tqlabel.h>
#include <tqlayout.h>
#include <tqlineedit.h>
#include <tqlistview.h>
#include <tqmessagebox.h>
#include <tqprocess.h>
#include <tqpushbutton.h>
#include <tqsplitter.h>
#include <tqtextedit.h>
#include <tqtimer.h>
#include <tqwidget.h>
#include <tqstringlist.h>
#include <tqcstring.h>

static TQString qstr(const std::string &s) {
    return TQString::fromUtf8(s.data(),static_cast<int>(s.size()));
}
static std::string str(const TQString &s) {
    TQCString v=s.utf8();return std::string(v.data()?v.data():"",v.length());
}

class ServiceWindow : public TDEMainWindow {
    TQ_OBJECT
public:
    ServiceWindow() {
        setCaption("TDE Service Manager");
        TQWidget *body=new TQWidget(this);
        setCentralWidget(body);
        TQVBoxLayout *layout=new TQVBoxLayout(body,8,6);
        TQHBoxLayout *commands=new TQHBoxLayout(layout,4);
        create_=button(commands,body,"New",TQ_SLOT(createService()));
        edit_=button(commands,body,"Edit",TQ_SLOT(editService()));
        remove_=button(commands,body,"Remove",TQ_SLOT(removeService()));
        commands->addStretch(1);
        reload_=button(commands,body,"Reload definitions",TQ_SLOT(reloadServices()));
        refresh_=button(commands,body,"Refresh",TQ_SLOT(refresh()));
        TQSplitter *split=new TQSplitter(TQt::Vertical,body);
        layout->addWidget(split,1);
        list_=new TQListView(split);
        list_->addColumn("Service",240);list_->addColumn("State",120);
        list_->addColumn("Autostart",100);list_->addColumn("PID",80);
        list_->setAllColumnsShowFocus(true);
        list_->setSorting(0);
        connect(list_,TQ_SIGNAL(selectionChanged()),this,TQ_SLOT(selectionChanged()));
        TQWidget *details=new TQWidget(split);
        TQVBoxLayout *detailLayout=new TQVBoxLayout(details,0,4);
        TQHBoxLayout *actions=new TQHBoxLayout(detailLayout,4);
        start_=button(actions,details,"Start",TQ_SLOT(startService()));
        stop_=button(actions,details,"Stop",TQ_SLOT(stopService()));
        restart_=button(actions,details,"Restart",TQ_SLOT(restartService()));
        auto_=button(actions,details,"Enable autostart",TQ_SLOT(toggleAutostart()));
        actions->addStretch(1);
        follow_=new TQCheckBox("Follow log",details);follow_->setChecked(true);
        actions->addWidget(follow_);
        connect(follow_,TQ_SIGNAL(toggled(bool)),this,TQ_SLOT(followChanged(bool)));
        logLabel_=new TQLabel("Select a service",details);
        logLabel_->setTextFormat(TQt::PlainText);detailLayout->addWidget(logLabel_);
        log_=new TQTextEdit(details);
        log_->setTextFormat(TQt::PlainText);log_->setReadOnly(true);
        log_->setWordWrap(TQTextEdit::NoWrap);
        detailLayout->addWidget(log_,1);
        split->setResizeMode(list_,TQSplitter::KeepSize);
        list_->setMinimumHeight(140);
        status_=new TQLabel("Connecting to session supervisor...",body);
        status_->setTextFormat(TQt::PlainText);layout->addWidget(status_);
        timer_=new TQTimer(this);
        connect(timer_,TQ_SIGNAL(timeout()),this,TQ_SLOT(refresh()));
        resize(820,570);updateControls();timer_->start(1500);
        refresh();
    }
private slots:
    void refresh() {
        if(modal_ || !task_.empty()) return;
        updateLog(false);run("list");
    }
    void readOutput() { collect(process_->readStdout(),output_); }
    void readError() { collect(process_->readStderr(),error_); }
    void commandFinished() {
        readOutput();readError();
        std::string task=task_,output=output_,error=error_;
        task_.clear();
        bool ok=process_->normalExit() && process_->exitStatus()==0 && !overflow_;
        process_->disconnect(this);process_->deleteLater();process_=nullptr;
        if(!ok) {
            if(task=="new") selectNext_.clear();
            if(error.empty()) error=overflow_?"CLI response too large":"CLI command failed";
            if(task=="list") {connected_=false;list_->clear();lastList_.clear();updateLog(true);}
            status_->setText(qstr(trim(error)));updateControls();
            if(task!="list") showError(error);
            return;
        }
        if(task=="list") {
            bool wasConnected=connected_;connected_=true;
            populate(output);
            if(!wasConnected) status_->setText("Connected to session supervisor");
            updateControls();return;
        }
        status_->setText(qstr(trim(output)));
        if(task=="new") {run("reload");return;}
        run("list");
    }
    void selectionChanged() {updateControls();updateLog(true);}
    void followChanged(bool follow) {if(follow) updateLog(true);}
    void startService() {serviceCommand("start");}
    void stopService() {serviceCommand("stop");}
    void restartService() {serviceCommand("restart");}
    void reloadServices() {if(task_.empty())run("reload");}
    void toggleAutostart() {
        TQListViewItem *item=list_->selectedItem();
        if(item) serviceCommand(item->text(2)=="enabled"?"disable":"enable");
    }
    void createService() {
        if(!task_.empty()) return;
        modal_=true;bool ok=false;
        TQString name=TQInputDialog::getText("New service","Service identifier:",TQLineEdit::Normal,TQString::null,&ok,this);
        modal_=false;
        if(!ok) return;
        std::string id=str(name);
        if(!valid_name(id)) {showError("Use letters, digits, dot, underscore or hyphen; start with a letter or digit (max 80 characters).");return;}
        selectNext_=id;run("new",id);
    }
    void editService() {
        std::string id=selected();
        if(id.empty()||!task_.empty()) return;
        modal_=true;
        try {
            auto path=paths_.config/"services"/(id+".service");
            std::string original=read_gui_file(path,GUI_DEFINITION_LIMIT);
            if(str(qstr(original))!=original)throw std::runtime_error("definition is not valid UTF-8; use an external editor");
            TQDialog dialog(this,"definition-editor",true);
            dialog.setCaption(qstr("Edit "+id));
            TQVBoxLayout *layout=new TQVBoxLayout(&dialog,8,6);
            TQLabel *label=new TQLabel(qstr(path.string()),&dialog);
            label->setTextFormat(TQt::PlainText);layout->addWidget(label);
            TQTextEdit *editor=new TQTextEdit(&dialog);
            editor->setTextFormat(TQt::PlainText);editor->setWordWrap(TQTextEdit::NoWrap);
            editor->setText(qstr(original));layout->addWidget(editor,1);
            TQHBoxLayout *buttons=new TQHBoxLayout(layout,4);buttons->addStretch(1);
            TQPushButton *save=new TQPushButton("Save and reload",&dialog);
            TQPushButton *cancel=new TQPushButton("Cancel",&dialog);
            buttons->addWidget(save);buttons->addWidget(cancel);
            connect(save,TQ_SIGNAL(clicked()),&dialog,TQ_SLOT(accept()));
            connect(cancel,TQ_SIGNAL(clicked()),&dialog,TQ_SLOT(reject()));
            dialog.resize(720,520);
            while(dialog.exec()==TQDialog::Accepted) {
                try {
                    std::string body=str(editor->text());
                    if(!body.empty() && body.back()!='\n')body+='\n';
                    save_gui_definition(path,original,body);
                    modal_=false;run("reload");return;
                } catch(const std::exception &e) {
                    showError(e.what());
                }
            }
        } catch(const std::exception &e) {showError(e.what());}
        modal_=false;
    }
    void removeService() {
        std::string id=selected();
        if(id.empty()||!task_.empty()) return;
        modal_=true;
        int answer=TQMessageBox::warning(this,"Remove service",qstr("Remove definition for "+id+"?\nThe service must be stopped first. Logs will be retained."),TQMessageBox::Yes,TQMessageBox::No|TQMessageBox::Default|TQMessageBox::Escape);
        modal_=false;
        if(answer==TQMessageBox::Yes)run("remove",id);
    }
private:
    Paths paths_;
    TQListView *list_;
    TQTextEdit *log_;
    TQLabel *logLabel_,*status_;
    TQCheckBox *follow_;
    TQPushButton *create_,*edit_,*remove_,*reload_,*refresh_,*start_,*stop_,*restart_,*auto_;
    TQProcess *process_=nullptr;
    TQTimer *timer_;
    std::string task_,output_,error_,lastList_,selectNext_,lastLog_,logId_;
    bool connected_=false,modal_=false,overflow_=false;
    TQPushButton *button(TQHBoxLayout *layout,TQWidget *parent,const char *label,const char *slot) {
        TQPushButton *b=new TQPushButton(label,parent);layout->addWidget(b);
        connect(b,TQ_SIGNAL(clicked()),this,slot);return b;
    }
    std::string selected() const {
        TQListViewItem *item=list_->selectedItem();
        if(!item)return {};
        std::string id=str(item->text(0));return valid_name(id)?id:std::string();
    }
    void showError(const std::string &message) {
        bool old=modal_;modal_=true;
        // Qt3 message boxes auto-detect rich text. Escape the actual CLI text.
        std::string escaped;
        for(char c:message) {if(c=='&')escaped+="&amp;";else if(c=='<')escaped+="&lt;";else if(c=='>')escaped+="&gt;";else if(c=='\n')escaped+="<br>";else escaped+=c;}
        TQMessageBox::critical(this,"TDE Service Manager",qstr("<qt>"+escaped+"</qt>"));modal_=old;
    }
    void serviceCommand(const std::string &command) {
        std::string id=selected();if(!id.empty()&&task_.empty())run(command,id);
    }
    void collect(const TQByteArray &data,std::string &dest) {
        if(data.size()>0) {
            if(dest.size()+static_cast<size_t>(data.size())>256*1024) {overflow_=true;return;}
            dest.append(data.data(),static_cast<size_t>(data.size()));
        }
    }
    void run(const std::string &command,const std::string &id={}) {
        if(!task_.empty())return;
        task_=command;output_.clear();error_.clear();overflow_=false;
        process_=new TQProcess(this);
        process_->setCommunication(TQProcess::Stdout|TQProcess::Stderr);
        connect(process_,TQ_SIGNAL(readyReadStdout()),this,TQ_SLOT(readOutput()));
        connect(process_,TQ_SIGNAL(readyReadStderr()),this,TQ_SLOT(readError()));
        connect(process_,TQ_SIGNAL(processExited()),this,TQ_SLOT(commandFinished()));
        TQStringList args;args<<"tdesvc"<<qstr(command);if(!id.empty())args<<qstr(id);
        process_->setArguments(args);updateControls();
        if(!process_->start()) {
            process_->disconnect(this);process_->deleteLater();process_=nullptr;
            task_.clear();connected_=false;status_->setText("Cannot execute tdesvc (check PATH)");updateControls();return;
        }
    }
    void populate(const std::string &output) {
        if(output==lastList_&&selectNext_.empty())return;
        std::string old=selected(),wanted=selectNext_.empty()?old:selectNext_;
        lastList_=output;selectNext_.clear();
        list_->blockSignals(true);list_->clear();
        std::istringstream input(output);std::string line,id,state,enabled,pid;
        std::getline(input,line);
        TQListViewItem *chosen=nullptr;
        while(std::getline(input,line)) {
            std::istringstream row(line);
            if(!(row>>id>>state>>enabled>>pid)||!valid_name(id))continue;
            TQListViewItem *item=new TQListViewItem(list_,qstr(id),qstr(state),qstr(enabled),qstr(pid));
            if(id==wanted)chosen=item;
        }
        if(!chosen)chosen=list_->firstChild();
        if(chosen){list_->setSelected(chosen,true);list_->setCurrentItem(chosen);list_->ensureItemVisible(chosen);}
        list_->blockSignals(false);
        if(old!=selected())updateLog(true);
    }
    void updateControls() {
        bool idle=task_.empty(),ready=idle&&connected_;
        TQListViewItem *item=list_->selectedItem();
        bool selectedReady=ready&&item;
        bool active=item&&(item->text(1)=="running"||item->text(1)=="stopping"||item->text(1)=="backoff");
        create_->setEnabled(ready);reload_->setEnabled(ready);refresh_->setEnabled(idle);
        edit_->setEnabled(selectedReady);remove_->setEnabled(selectedReady&&!active);
        start_->setEnabled(selectedReady&&!active);stop_->setEnabled(selectedReady&&active);
        restart_->setEnabled(selectedReady);
        auto_->setEnabled(selectedReady);
        auto_->setText(item&&item->text(2)=="enabled"?"Disable autostart":"Enable autostart");
    }
    void updateLog(bool force) {
        std::string id=selected();
        if(!force&&!follow_->isChecked())return;
        if(id.empty()) {log_->clear();logLabel_->setText("Select a service");logId_.clear();lastLog_.clear();return;}
        std::string text;
        try {text=read_gui_file(paths_.log(id),64*1024,true);}
        catch(const std::exception &e) {text=e.what();}
        if(id!=logId_||text!=lastLog_) {
            logId_=id;lastLog_=text;logLabel_->setText(qstr(id+" - current log (last 64 KiB)"));
            // Avoid NUL truncation in the text widget.
            std::replace(text.begin(),text.end(),'\0','?');
            log_->setText(qstr(text));if(follow_->isChecked())log_->scrollToBottom();
        }
    }
};

int main(int argc,char **argv) {
    TDECmdLineArgs::init(argc,argv,"tde-services-gui","TDE Service Manager","Manage session-bound user services",TDESVC_VERSION);
    TDEApplication app;
    try {
        ServiceWindow *window=new ServiceWindow;
        app.setMainWidget(window);window->show();return app.exec();
    } catch(const std::exception &e) {
        std::cerr<<"tde-services-gui: "<<e.what()<<'\n';return 1;
    }
}
#include "gui.moc"
