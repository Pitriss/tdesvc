#pragma once

#include <tqwidget.h>
#include <tqcstring.h>
#include <string>

struct Paths;
class TQCheckBox;
class TQHBoxLayout;
class TQLabel;
class TQListView;
class TQListViewItem;
class TQProcess;
class TQPushButton;
class TQTextEdit;
class TQTimer;

class ServiceManagerWidget : public TQWidget {
    TQ_OBJECT
public:
    explicit ServiceManagerWidget(TQWidget *parent = 0);
    ~ServiceManagerWidget();
    void refreshNow();

private slots:
    void refresh();
    void readOutput();
    void readError();
    void commandFinished();
    void selectionChanged();
    void followChanged(bool follow);
    void startService();
    void stopService();
    void restartService();
    void reloadServices();
    void toggleAutostart();
    void createService();
    void editService();
    void removeService();
    void duplicateService();
    void importApplication();
    void importDesktopFile();
    void importService();
    void exportService();

private:
    Paths *paths_;
    TQListView *list_;
    TQTextEdit *log_;
    TQLabel *logLabel_;
    TQLabel *status_;
    TQCheckBox *follow_;
    TQPushButton *create_;
    TQPushButton *edit_;
    TQPushButton *remove_;
    TQPushButton *duplicate_, *import_, *export_;
    TQPushButton *reload_;
    TQPushButton *refresh_;
    TQPushButton *start_;
    TQPushButton *stop_;
    TQPushButton *restart_;
    TQPushButton *auto_;
    TQProcess *process_;
    TQTimer *timer_;
    std::string task_;
    std::string output_;
    std::string error_;
    std::string lastList_;
    std::string selectNext_;
    std::string lastLog_;
    std::string logId_;
    bool connected_;
    bool modal_;
    bool overflow_;

    TQPushButton *button(TQHBoxLayout *layout, TQWidget *parent,
                        const char *label, const char *slot);
    std::string selected() const;
    void showError(const std::string &message);
    void serviceCommand(const std::string &command);
    void collect(const TQByteArray &data, std::string &dest);
    void run(const std::string &command, const std::string &id = {});
    void populate(const std::string &output);
    void updateControls();
    void updateLog(bool force);
    void openNewDefinition(const std::string &suggestedId,const std::string &body,bool duplicate);
    void importDesktop(const std::string &path);
};
