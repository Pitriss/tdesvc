#pragma once
#include <tqdialog.h>
#include <map>
#include <string>

class TQWidgetStack;
class TQTextEdit;
class TQListBox;
class TQLabel;
class TQPushButton;
class TQAccel;
class ServiceDefinitionEditor : public TQDialog {
    TQ_OBJECT
public:
    ServiceDefinitionEditor(TQWidget *parent,const std::string &path,const std::string &original);
    std::string body() const;
private slots:
    void showForm();
    void showSource();
    void updateTray();
    void detectWindow();
    void updateSuggestions();
    void focusSuggestions();
    void insertSuggestion();
    void saveDefinition();
private:
    std::string path_,base_,sourceSnapshot_;
    std::map<std::string,std::string> before_;
    std::map<std::string,TQWidget*> fields_,labels_;
    TQWidgetStack *stack_;
    TQTextEdit *source_;
    TQListBox *suggestions_;
    TQLabel *help_,*error_;
    TQPushButton *formButton_,*sourceButton_,*insertButton_,*detectButton_;
    TQAccel *accel_;
    bool form_=false, busy_=false;
    void loadForm(const std::string &body);
    void loadSource(const std::string &body);
    void setMode(bool form);
    std::map<std::string,std::string> formValues() const;
    void showProblem(const std::string &message);
};
