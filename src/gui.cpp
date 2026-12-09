#ifndef TDESVC_VERSION
#define TDESVC_VERSION "unknown"
#endif
#include "service_manager_widget.hpp"
#include <tdeapplication.h>
#include <tdecmdlineargs.h>
#include <tdemainwindow.h>
#include <iostream>

class ServiceMainWindow : public TDEMainWindow {
public:
    ServiceMainWindow() {
        setCaption("TDE Service Manager");
        setCentralWidget(new ServiceManagerWidget(this));
        resize(820, 570);
    }
};

int main(int argc, char **argv) {
    TDECmdLineArgs::init(argc, argv, "tde-services-gui", "TDE Service Manager",
                         "Manage session-bound user services", TDESVC_VERSION);
    TDEApplication app;
    try {
        ServiceMainWindow *window = new ServiceMainWindow;
        app.setMainWidget(window);
        window->show();
        return app.exec();
    } catch (const std::exception &e) {
        std::cerr << "tde-services-gui: " << e.what() << '\n';
        return 1;
    }
}
