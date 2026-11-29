#include <atomic>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include "HttpServer.h"
#include "MqttClient.h"
#include "Database.h"

static std::atomic<bool> gTerminateFlag{false};

/**
 * @brief Signal handler for SIGINT/SIGTERM
 *
 * @param[in] signum Signal number that triggered this handler (SIGINT or
 *                    SIGTERM) -> Not used
 */
static void handleShutdownSignal(int signum) {

    gTerminateFlag.store(true);
}

/**
 * @brief Registers the handler for the shutdown signals (SIGINT, SIGTERM)
 *
 * @param[in] pHandler Callback to invoke when either signal is raised.
 *
 * @return 0 if both signals were registered successfully,
 *         -1 if any failed (registration still proceeds through the rest of the list).
 */
static int registerSignalHandlers(void (*pHandler)(int)) {

    const int signals[] = {SIGINT, SIGTERM};
    int ret = 0;

    for (int signum : signals) {
        if (std::signal(signum, pHandler) == SIG_ERR) {
            std::cerr << "Failed to register handler for signal " << signum << std::endl;
            ret = -1;
        }
    }

    return ret;
}

int main() {

    int ret = 0;

    std::setvbuf(stdout, nullptr, _IOLBF, 0);

    ret = registerSignalHandlers(handleShutdownSignal);
    if (ret != 0) {
        return EXIT_FAILURE;
    }

    try {

        Database db(DB_PATH);

        // Creates the sensors/peripherals tables //
        ret = db.createSchema();
        if (ret != 0) {
            std::cerr << "Failed to create schema" << std::endl;
            return EXIT_FAILURE;
        }

        std::cout << "Database ready and schema created" << std::endl;

        MqttClient mqttClient(db, MQTT_BROKER_ADDRESS, MQTT_CLIENT_ID);

        // Connects to the broker and subscribes to all topics //
        ret = mqttClient.connect();
        if (ret != 0) {
            std::cerr << "MQTT client failed to connect" << std::endl;
            return EXIT_FAILURE;
        }

        HttpServer server(db, mqttClient);

        // Registers the routes and serves HTTPS requests //
        ret = server.start(HTTP_PORT, TLS_CERT_PATH, TLS_KEY_PATH, gTerminateFlag);
        if (ret != 0) {
            std::cerr << "HTTP server failed to start" << std::endl;
            return EXIT_FAILURE;
        }
    } catch (const std::exception& e) {
        std::cerr << "Error: " << e.what() << std::endl;
        return EXIT_FAILURE;
    }

    std::cout << "Exiting cleanly" << std::endl;
    return EXIT_SUCCESS;
}
