#include "gui_files.hpp"
#include "service_manager_widget.hpp"

#include <tqmetaobject.h>
#include <private/tqucom_p.h>
#include <private/tqucomextra_p.h>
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
#include <tqstringlist.h>
#include <tqcstring.h>

static TQString qstr(const std::string &s) {
    return TQString::fromUtf8(s.data(), static_cast<int>(s.size()));
}

static std::string str(const TQString &s) {
    TQCString v = s.utf8();
    return std::string(v.data() ? v.data() : "", v.length());
}

ServiceManagerWidget::ServiceManagerWidget(TQWidget *parent)
    : TQWidget(parent), paths_(new Paths), list_(0), log_(0), logLabel_(0), status_(0),
      follow_(0), create_(0), edit_(0), remove_(0), reload_(0), refresh_(0),
      start_(0), stop_(0), restart_(0), auto_(0), process_(0), timer_(0),
      connected_(false), modal_(false), overflow_(false) {
    TQVBoxLayout *layout = new TQVBoxLayout(this, 8, 6);
    TQHBoxLayout *commands = new TQHBoxLayout(layout, 4);
    create_ = button(commands, this, "New", TQ_SLOT(createService()));
    edit_ = button(commands, this, "Edit", TQ_SLOT(editService()));
    remove_ = button(commands, this, "Remove", TQ_SLOT(removeService()));
    commands->addStretch(1);
    reload_ = button(commands, this, "Reload definitions", TQ_SLOT(reloadServices()));
    refresh_ = button(commands, this, "Refresh", TQ_SLOT(refresh()));

    TQSplitter *split = new TQSplitter(TQt::Vertical, this);
    layout->addWidget(split, 1);
    list_ = new TQListView(split);
    list_->addColumn("Service", 240);
    list_->addColumn("State", 120);
    list_->addColumn("Autostart", 100);
    list_->addColumn("PID", 80);
    list_->addColumn("Type", 90);
    list_->addColumn("Tray", 90);
    list_->setAllColumnsShowFocus(true);
    list_->setSorting(0);
    connect(list_, TQ_SIGNAL(selectionChanged()), this, TQ_SLOT(selectionChanged()));

    TQWidget *details = new TQWidget(split);
    TQVBoxLayout *detailLayout = new TQVBoxLayout(details, 0, 4);
    TQHBoxLayout *actions = new TQHBoxLayout(detailLayout, 4);
    start_ = button(actions, details, "Start", TQ_SLOT(startService()));
    stop_ = button(actions, details, "Stop", TQ_SLOT(stopService()));
    restart_ = button(actions, details, "Restart", TQ_SLOT(restartService()));
    auto_ = button(actions, details, "Enable autostart", TQ_SLOT(toggleAutostart()));
    actions->addStretch(1);
    follow_ = new TQCheckBox("Follow log", details);
    follow_->setChecked(true);
    actions->addWidget(follow_);
    connect(follow_, TQ_SIGNAL(toggled(bool)), this, TQ_SLOT(followChanged(bool)));

    logLabel_ = new TQLabel("Select a service", details);
    logLabel_->setTextFormat(TQt::PlainText);
    detailLayout->addWidget(logLabel_);
    log_ = new TQTextEdit(details);
    log_->setTextFormat(TQt::PlainText);
    log_->setReadOnly(true);
    log_->setWordWrap(TQTextEdit::NoWrap);
    detailLayout->addWidget(log_, 1);

    split->setResizeMode(list_, TQSplitter::KeepSize);
    list_->setMinimumHeight(140);
    status_ = new TQLabel("Connecting to session supervisor...", this);
    status_->setTextFormat(TQt::PlainText);
    layout->addWidget(status_);

    timer_ = new TQTimer(this);
    connect(timer_, TQ_SIGNAL(timeout()), this, TQ_SLOT(refresh()));
    setMinimumSize(640, 420);
    updateControls();
    timer_->start(1500);
    refresh();
}

ServiceManagerWidget::~ServiceManagerWidget() {
    delete paths_;
}

void ServiceManagerWidget::refreshNow() {
    if (modal_ || !task_.empty()) return;
    refresh();
}

void ServiceManagerWidget::refresh() {
    if (modal_ || !task_.empty()) return;
    updateLog(false);
    run("list");
}

void ServiceManagerWidget::readOutput() {
    if (process_) collect(process_->readStdout(), output_);
}

void ServiceManagerWidget::readError() {
    if (process_) collect(process_->readStderr(), error_);
}

void ServiceManagerWidget::commandFinished() {
    if (!process_) return;
    readOutput();
    readError();
    std::string task = task_;
    std::string output = output_;
    std::string error = error_;
    task_.clear();
    bool ok = process_->normalExit() && process_->exitStatus() == 0 && !overflow_;
    process_->disconnect(this);
    process_->deleteLater();
    process_ = 0;
    if (!ok) {
        if (task == "new") selectNext_.clear();
        if (error.empty()) error = overflow_ ? "CLI response too large" : "CLI command failed";
        if (task == "list") {
            connected_ = false;
            list_->clear();
            lastList_.clear();
            updateLog(true);
        }
        status_->setText(qstr(trim(error)));
        updateControls();
        if (task != "list") showError(error);
        return;
    }
    if (task == "list") {
        bool wasConnected = connected_;
        connected_ = true;
        populate(output);
        if (!wasConnected) status_->setText("Connected to session supervisor");
        updateControls();
        return;
    }
    status_->setText(qstr(trim(output)));
    if (task == "new") {
        run("reload");
        return;
    }
    run("list");
}

void ServiceManagerWidget::selectionChanged() {
    updateControls();
    updateLog(true);
}

void ServiceManagerWidget::followChanged(bool follow) {
    if (follow) updateLog(true);
}

void ServiceManagerWidget::startService() { serviceCommand("start"); }
void ServiceManagerWidget::stopService() { serviceCommand("stop"); }
void ServiceManagerWidget::restartService() { serviceCommand("restart"); }

void ServiceManagerWidget::reloadServices() {
    if (task_.empty()) run("reload");
}

void ServiceManagerWidget::toggleAutostart() {
    TQListViewItem *item = list_->selectedItem();
    if (item) serviceCommand(item->text(2) == "enabled" ? "disable" : "enable");
}

void ServiceManagerWidget::createService() {
    if (!task_.empty()) return;
    modal_ = true;
    bool ok = false;
    TQString name = TQInputDialog::getText("New service", "Service identifier:",
        TQLineEdit::Normal, TQString::null, &ok, this);
    modal_ = false;
    if (!ok) return;
    std::string id = str(name);
    if (!valid_name(id)) {
        showError("Use letters, digits, dot, underscore or hyphen; start with a letter or digit (max 80 characters).");
        return;
    }
    selectNext_ = id;
    run("new", id);
}

void ServiceManagerWidget::editService() {
    std::string id = selected();
    if (id.empty() || !task_.empty()) return;
    modal_ = true;
    try {
        fs::path path = paths_->config / "services" / (id + ".service");
        std::string original = read_gui_file(path, GUI_DEFINITION_LIMIT);
        if (str(qstr(original)) != original)
            throw std::runtime_error("definition is not valid UTF-8; use an external editor");
        TQDialog dialog(this, "definition-editor", true);
        dialog.setCaption(qstr("Edit " + id));
        TQVBoxLayout *layout = new TQVBoxLayout(&dialog, 8, 6);
        TQLabel *label = new TQLabel(qstr(path.string()), &dialog);
        label->setTextFormat(TQt::PlainText);
        layout->addWidget(label);
        TQTextEdit *editor = new TQTextEdit(&dialog);
        editor->setTextFormat(TQt::PlainText);
        editor->setWordWrap(TQTextEdit::NoWrap);
        editor->setText(qstr(original));
        layout->addWidget(editor, 1);
        TQHBoxLayout *buttons = new TQHBoxLayout(layout, 4);
        buttons->addStretch(1);
        TQPushButton *save = new TQPushButton("Save and reload", &dialog);
        TQPushButton *cancel = new TQPushButton("Cancel", &dialog);
        buttons->addWidget(save);
        buttons->addWidget(cancel);
        connect(save, TQ_SIGNAL(clicked()), &dialog, TQ_SLOT(accept()));
        connect(cancel, TQ_SIGNAL(clicked()), &dialog, TQ_SLOT(reject()));
        dialog.resize(720, 520);
        while (dialog.exec() == TQDialog::Accepted) {
            try {
                std::string body = str(editor->text());
                if (!body.empty() && body.back() != '\n') body += '\n';
                save_gui_definition(path, original, body);
                modal_ = false;
                run("reload");
                return;
            } catch (const std::exception &e) {
                showError(e.what());
            }
        }
    } catch (const std::exception &e) {
        showError(e.what());
    }
    modal_ = false;
}

void ServiceManagerWidget::removeService() {
    std::string id = selected();
    if (id.empty() || !task_.empty()) return;
    modal_ = true;
    int answer = TQMessageBox::warning(this, "Remove service",
        qstr("Remove definition for " + id + "?\nThe service must be stopped first. Logs will be retained."),
        TQMessageBox::Yes,
        TQMessageBox::No | TQMessageBox::Default | TQMessageBox::Escape);
    modal_ = false;
    if (answer == TQMessageBox::Yes) run("remove", id);
}

TQPushButton *ServiceManagerWidget::button(TQHBoxLayout *layout, TQWidget *parent,
                                           const char *label, const char *slot) {
    TQPushButton *result = new TQPushButton(label, parent);
    layout->addWidget(result);
    connect(result, TQ_SIGNAL(clicked()), this, slot);
    return result;
}

std::string ServiceManagerWidget::selected() const {
    TQListViewItem *item = list_->selectedItem();
    if (!item) return {};
    std::string id = str(item->text(0));
    return valid_name(id) ? id : std::string();
}

void ServiceManagerWidget::showError(const std::string &message) {
    bool old = modal_;
    modal_ = true;
    std::string escaped;
    for (char c : message) {
        if (c == '&') escaped += "&amp;";
        else if (c == '<') escaped += "&lt;";
        else if (c == '>') escaped += "&gt;";
        else if (c == '\n') escaped += "<br>";
        else escaped += c;
    }
    TQMessageBox::critical(this, "TDE Service Manager", qstr("<qt>" + escaped + "</qt>"));
    modal_ = old;
}

void ServiceManagerWidget::serviceCommand(const std::string &command) {
    std::string id = selected();
    if (!id.empty() && task_.empty()) run(command, id);
}

void ServiceManagerWidget::collect(const TQByteArray &data, std::string &dest) {
    if (data.size() > 0) {
        if (dest.size() + static_cast<size_t>(data.size()) > 256 * 1024) {
            overflow_ = true;
            return;
        }
        dest.append(data.data(), static_cast<size_t>(data.size()));
    }
}

void ServiceManagerWidget::run(const std::string &command, const std::string &id) {
    if (!task_.empty()) return;
    task_ = command;
    output_.clear();
    error_.clear();
    overflow_ = false;
    process_ = new TQProcess(this);
    process_->setCommunication(TQProcess::Stdout | TQProcess::Stderr);
    connect(process_, TQ_SIGNAL(readyReadStdout()), this, TQ_SLOT(readOutput()));
    connect(process_, TQ_SIGNAL(readyReadStderr()), this, TQ_SLOT(readError()));
    connect(process_, TQ_SIGNAL(processExited()), this, TQ_SLOT(commandFinished()));
    TQStringList args;
    args << "tdesvc" << qstr(command);
    if (!id.empty()) args << qstr(id);
    process_->setArguments(args);
    updateControls();
    if (!process_->start()) {
        process_->disconnect(this);
        process_->deleteLater();
        process_ = 0;
        task_.clear();
        connected_ = false;
        status_->setText("Cannot execute tdesvc (check PATH)");
        updateControls();
    }
}

void ServiceManagerWidget::populate(const std::string &output) {
    if (output == lastList_ && selectNext_.empty()) return;
    std::string old = selected();
    std::string wanted = selectNext_.empty() ? old : selectNext_;
    lastList_ = output;
    selectNext_.clear();
    list_->blockSignals(true);
    list_->clear();
    std::istringstream input(output);
    std::string line, id, state, enabled, pid, type, tray;
    std::getline(input, line);
    TQListViewItem *chosen = 0;
    while (std::getline(input, line)) {
        std::istringstream row(line);
        type = "-"; tray = "-";
        if (!(row >> id >> state >> enabled >> pid) || !valid_name(id)) continue;
        row >> type >> tray;
        TQListViewItem *item = new TQListViewItem(list_, qstr(id), qstr(state), qstr(enabled), qstr(pid), qstr(type), qstr(tray));
        if (id == wanted) chosen = item;
    }
    if (!chosen) chosen = list_->firstChild();
    if (chosen) {
        list_->setSelected(chosen, true);
        list_->setCurrentItem(chosen);
        list_->ensureItemVisible(chosen);
    }
    list_->blockSignals(false);
    if (old != selected()) updateLog(true);
}

void ServiceManagerWidget::updateControls() {
    bool idle = task_.empty();
    bool ready = idle && connected_;
    TQListViewItem *item = list_ ? list_->selectedItem() : 0;
    bool selectedReady = ready && item;
    bool active = item && (item->text(1) == "running" || item->text(1) == "stopping" || item->text(1) == "backoff");
    create_->setEnabled(ready);
    reload_->setEnabled(ready);
    refresh_->setEnabled(idle);
    edit_->setEnabled(selectedReady);
    remove_->setEnabled(selectedReady && !active);
    start_->setEnabled(selectedReady && !active);
    stop_->setEnabled(selectedReady && active);
    restart_->setEnabled(selectedReady);
    auto_->setEnabled(selectedReady);
    auto_->setText(item && item->text(2) == "enabled" ? "Disable autostart" : "Enable autostart");
}

void ServiceManagerWidget::updateLog(bool force) {
    std::string id = selected();
    if (!force && !follow_->isChecked()) return;
    if (id.empty()) {
        log_->clear();
        logLabel_->setText("Select a service");
        logId_.clear();
        lastLog_.clear();
        return;
    }
    std::string text;
    try {
        text = read_gui_file(paths_->log(id), 64 * 1024, true);
    } catch (const std::exception &e) {
        text = e.what();
    }
    if (id != logId_ || text != lastLog_) {
        logId_ = id;
        lastLog_ = text;
        logLabel_->setText(qstr(id + " - current log (last 64 KiB)"));
        std::replace(text.begin(), text.end(), '\0', '?');
        log_->setText(qstr(text));
        if (follow_->isChecked()) log_->scrollToBottom();
    }
}

#include "service_manager_widget.moc"
