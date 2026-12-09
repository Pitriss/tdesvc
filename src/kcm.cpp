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
    setQuickHelp("Manage services supervised by the current TDE session.");
    TQVBoxLayout *layout = new TQVBoxLayout(this, 0, 0);
    manager_ = new ServiceManagerWidget(this);
    layout->addWidget(manager_);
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
