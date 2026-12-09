#ifndef TDESVC_VERSION
#define TDESVC_VERSION "unknown"
#endif
#include "service_manager_widget.hpp"
#include <tqmetaobject.h>
#include <private/tqucom_p.h>
#include <private/tqucomextra_p.h>
#include <tdecmodule.h>
#include <kgenericfactory.h>
#include <tqlayout.h>
#include <tqtabwidget.h>
#include <tqtextedit.h>
#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static std::string read_manual_page(const char *page) {
    int pipefd[2];
    if (pipe(pipefd) != 0)
        return std::string("Unable to open manual page: ") + page +
               "\n\nCould not create a pipe to the man command.";

    pid_t child = fork();
    if (child < 0) {
        close(pipefd[0]);
        close(pipefd[1]);
        return std::string("Unable to open manual page: ") + page +
               "\n\nCould not start the man command.";
    }
    if (child == 0) {
        close(pipefd[0]);
        if (dup2(pipefd[1], STDOUT_FILENO) < 0) _exit(126);
        close(pipefd[1]);
        int nullfd = open("/dev/null", O_WRONLY);
        if (nullfd >= 0) {
            (void)dup2(nullfd, STDERR_FILENO);
            close(nullfd);
        }
        execlp("man", "man", "-P", "cat", page, static_cast<char *>(0));
        _exit(127);
    }

    close(pipefd[1]);
    std::string output;
    char buffer[4096];
    bool tooLarge = false;
    for (;;) {
        ssize_t count = read(pipefd[0], buffer, sizeof(buffer));
        if (count < 0 && errno == EINTR) continue;
        if (count <= 0) break;
        if (output.size() + static_cast<size_t>(count) > 2 * 1024 * 1024) {
            size_t available = 2 * 1024 * 1024 - output.size();
            output.append(buffer, available);
            tooLarge = true;
            continue;
        }
        if (!tooLarge) output.append(buffer, static_cast<size_t>(count));
    }
    close(pipefd[0]);

    int status = 0;
    while (waitpid(child, &status, 0) < 0 && errno == EINTR) {}
    if (output.empty()) {
        return std::string("Manual page ") + page +
               " could not be displayed. Check that the tde-services manual pages "
               "and the man-db package are installed.";
    }
    if (tooLarge) output += "\n\n[Manual output truncated.]\n";

    // man -P cat may use terminal overstrikes for bold and underline.
    // Remove those control characters before placing the text in TQTextEdit.
    std::string plain;
    plain.reserve(output.size());
    for (char ch : output) {
        if (ch == '\b') {
            if (!plain.empty()) plain.pop_back();
        } else if (ch == '\r') {
            continue;
        } else if (ch == '\f') {
            plain += '\n';
        } else {
            plain += ch;
        }
    }
    return plain;
}

static TQTextEdit *manual_tab(TQTabWidget *tabs, const char *label, const char *page) {
    TQTextEdit *view = new TQTextEdit(tabs);
    view->setTextFormat(TQt::PlainText);
    view->setReadOnly(true);
    view->setWordWrap(TQTextEdit::WidgetWidth);
    view->setText(TQString::fromUtf8(read_manual_page(page).c_str()));
    tabs->addTab(view, label);
    return view;
}

class ServiceManagerModule : public TDECModule {
    TQ_OBJECT
public:
    ServiceManagerModule(TQWidget *parent, const char *name, const TQStringList &args);
    void load();
    void save();
    void defaults();
private:
    ServiceManagerWidget *manager_;
};

typedef KGenericFactory<ServiceManagerModule, TQWidget> ServiceManagerModuleFactory;

ServiceManagerModule::ServiceManagerModule(TQWidget *parent, const char *name,
                                           const TQStringList &args)
    : TDECModule(ServiceManagerModuleFactory::instance(), parent, args), manager_(0) {
    (void)name;
    setButtons(0);
    setQuickHelp("Manage services supervised by the current TDE session. Manual pages are available in the adjacent tabs.");
    TQVBoxLayout *layout = new TQVBoxLayout(this, 0, 0);
    TQTabWidget *tabs = new TQTabWidget(this);
    layout->addWidget(tabs);

    manager_ = new ServiceManagerWidget(tabs);
    tabs->addTab(manager_, "Services");
    manual_tab(tabs, "tdesvc(1)", "tdesvc.1");
    manual_tab(tabs, "session(1)", "tde-services-session.1");
    manual_tab(tabs, "GUI(1)", "tde-services-gui.1");
    manual_tab(tabs, "service(5)", "tde-services.service.5");
    manual_tab(tabs, "KCM(7)", "tde-services-kcm.7");
    manual_tab(tabs, "daemon(8)", "tde-servicesd.8");
    load();
}

void ServiceManagerModule::load() {
    if (manager_) manager_->refreshNow();
}

void ServiceManagerModule::save() {
    // Service operations are immediate; there are no deferred KControl settings.
}

void ServiceManagerModule::defaults() {
    // There are no editable module defaults. Service definitions are managed explicitly.
}

K_EXPORT_COMPONENT_FACTORY(kcm_tdeservices, ServiceManagerModuleFactory("tde-services"));

#include "kcm.moc"
