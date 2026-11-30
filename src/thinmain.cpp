
#include "thinmain.h"
#include "files/config.h"
#include "remote/fifoconnection.h"
#include "remote/tcpconnection.h"
#include "screen/deserializescreen.h"
#include "screen/guiscreen.h"
#include "screen/ncursesscreen.h"
#include <iostream>

int thinMain(const Settings &settings) {
    // First the connection, so that a server that is not there is said on
    // the terminal, not on a screen that has taken it over.
    auto connection = std::shared_ptr<IConnection>{};
    try {
        if (settings.style == UiStyle::FifoClient) {
            connection = std::make_shared<FifoConnection>(fifoClientInPath(),
                                                          fifoClientOutPath());
        }
        else if (settings.style == UiStyle::TcpClient) {
            connection =
                TcpConnection::connect(settings.address, settings.port);
        }
        else {
            throw std::runtime_error{"unsupported connection type"};
        }
    }
    catch (const std::exception &e) {
        std::cerr << "medit: can't connect to " << settings.address << ":"
                  << settings.port << ": " << e.what()
                  << "\n(is the server running? --host tcp listens on "
                     "localhost unless given --addr)\n";
        return 1;
    }

    auto screen =
        settings.terminal
            ? std::shared_ptr<IScreen>{std::make_shared<NCursesScreen>()}
            : std::shared_ptr<IScreen>{createGuiScreen()};
    auto dscreen = std::make_shared<DeserializeScreen>(screen);

    connect(*connection, *dscreen);
    connection->waitForClose();

    return 0;
}
