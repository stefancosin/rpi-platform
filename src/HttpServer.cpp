#include <chrono>
#include <fstream>
#include <iostream>
#include <thread>
#include "HttpServer.h"

/**
 * @brief Binds this server to a database instance and an MQTT client.
 *
 * @param[in] rDb         Database used by every route handler that needs
 *                        sensor/peripheral data.
 * @param[in] rMqttClient MQTT client used to forward peripheral commands
 *                        to the ESP32.
 */
HttpServer::HttpServer(Database& rDb, MqttClient& rMqttClient)
    : rDb_(rDb), rMqttClient_(rMqttClient) {}

/**
 * @brief Reads a static HTML file from disk and writes it to the response
 *        as-is.
 *
 * @param[in]  rPath Filesystem path of the HTML file to serve.
 * @param[out] rRes  HTTP response to populate with the file contents on
 *                    success, or with an error body on failure.
 *
 * @return 0 on success, -1 if the file could not be opened.
 */
static int serveFile(const std::string& rPath, httplib::Response& rRes) {

    int ret = 0;
    std::ifstream file(rPath);

    if (!file.is_open()) {
        rRes.status = HTTP_SERVER_ERROR;
        rRes.set_content("Could not load page", "text/plain");
        ret = -1;
    }

    if (ret == 0) {
        std::string content((std::istreambuf_iterator<char>(file)),
                             std::istreambuf_iterator<char>());

        rRes.status = HTTP_REQUEST_SUCCESS;
        rRes.set_content(content, "text/html");
    }

    return ret;
}

/**
 * @brief Registers every HTTP route this server exposes: static pages and
 *        health check for browsers, sensor and peripheral endpoints for
 *        the web pages.
 *
 * @param[in,out] rServer Server instance to register routes on.
 */
void HttpServer::setupRoutes(httplib::Server& rServer) {

    // Serve HTML pages //
    rServer.Get("/", [](const httplib::Request&, httplib::Response& rRes) {
        
        int ret = serveFile(WEB_ROOT_PATH "/webpage.html", rRes);

        if (ret != 0) {
            std::cerr << "Failed to serve /" << std::endl;
        }
    });

    rServer.Get("/sensors", [](const httplib::Request&, httplib::Response& rRes) {
        
        int ret = serveFile(WEB_ROOT_PATH "/sensors.html", rRes);

        if (ret != 0) {
            std::cerr << "Failed to serve /sensors" << std::endl;
        }
    });

    rServer.Get("/control", [](const httplib::Request&, httplib::Response& rRes) {

        int ret = serveFile(WEB_ROOT_PATH "/control.html", rRes);

        if (ret != 0) {
            std::cerr << "Failed to serve /control" << std::endl;
        }
    });

    rServer.Get("/auto-config", [](const httplib::Request&, httplib::Response& rRes) {

        int ret = serveFile(WEB_ROOT_PATH "/auto-config.html", rRes);

        if (ret != 0) {
            std::cerr << "Failed to serve /auto-config" << std::endl;
        }
    });

    // Health check //
    rServer.Get("/health", [](const httplib::Request&, httplib::Response& rRes) {
        
        rRes.status = HTTP_REQUEST_SUCCESS;
        rRes.set_content("{\"status\":\"ok\"}", "application/json");
    });

    // Get the latest sensor data (HTTP_SENSOR_READINGS_LIMIT rows, oldest first) //
    rServer.Get("/get-sensors", [this](const httplib::Request&, httplib::Response& rRes) {

        std::vector<SensorReading> readings;
        int ret = rDb_.getLatestSensorReadings(readings, HTTP_SENSOR_READINGS_LIMIT);

        if (ret == 0) {

            std::string result = "[";

            for (size_t i = 0; i < readings.size(); i++) {
                const SensorReading& rReading = readings[i];

                result += "{\"id\":" + std::to_string(rReading.id)
                        + ",\"name\":\"" + rReading.name + "\""
                        + ",\"value\":" + std::to_string(rReading.value)
                        + ",\"timestamp\":\"" + rReading.timestamp + "\"}";

                if (i + 1 < readings.size()) {
                    result += ",";
                }
            }
            result += "]";

            rRes.status = HTTP_REQUEST_SUCCESS;
            rRes.set_content(result, "application/json");
        } else {
            rRes.status = HTTP_SERVER_ERROR;
            rRes.set_content("{\"status\":\"error\"}", "application/json");
        }
    });

    // Set peripheral state - called by the web pages //
    rServer.Post("/set-peripheral", [this](const httplib::Request& rReq, httplib::Response& rRes) {

        std::string name  = rReq.get_param_value("name");
        std::string state = rReq.get_param_value("state");

        int ret = 0;

        if (name.empty() || state.empty()) {
            ret = -1;
        }

        if (ret == 0) {
            ret = rDb_.setPeripheralState(name, state);
            if (ret != 0) {
                ret = -2;
            }
        }

        if (ret == 0) {
            ret = rMqttClient_.publishPeripheralCommand(name, state);
            if (ret != 0) {
                ret = -2;
            }
        }

        if (ret == -1) {
            rRes.status = HTTP_BAD_REQUEST;
            rRes.set_content("{\"status\":\"bad request\"}", "application/json");
        } else if (ret == -2) {
            rRes.status = HTTP_SERVER_ERROR;
            rRes.set_content("{\"status\":\"error\"}", "application/json");
        } else {
            rRes.status = HTTP_REQUEST_SUCCESS;
            rRes.set_content("{\"status\":\"ok\"}", "application/json");
        }
    });

    // Get peripheral state - called by the web pages //
    rServer.Get("/peripheral-state", [this](const httplib::Request& rReq, httplib::Response& rRes) {

        std::string name = rReq.get_param_value("name");
        std::string state;

        int ret = 0;

        if (name.empty()) {
            ret = -1;
        }

        if (ret == 0) {
            ret = rDb_.getPeripheralState(name, state);
            if (ret != 0) {
                ret = -2;
            }
        }

        if (ret == -1) {
            rRes.status = HTTP_BAD_REQUEST;
            rRes.set_content("{\"status\":\"bad request\"}", "application/json");
        } else if (ret == -2) {
            rRes.status = HTTP_SERVER_ERROR;
            rRes.set_content("{\"status\":\"error\"}", "application/json");
        } else {
            rRes.status = HTTP_REQUEST_SUCCESS;
            rRes.set_content("{\"state\":\"" + state + "\"}", "application/json");
        }
    });
}

/**
 * @brief Loads the TLS certificate, registers routes, and blocks serving
 *        HTTPS requests until either the socket fails or rTerminateRequested
 *        is set to true from outside (e.g. a signal handler).
 *
 * @param[in]     port                TCP port to listen on.
 * @param[in]     rCertPath           Filesystem path to the TLS certificate (.crt).
 * @param[in]     rKeyPath            Filesystem path to the TLS private key (.key).
 * @param[in,out] rTerminateRequested Watched by a background thread for the
 *                                    duration of this call.
 *
 * @return 0 on success (only actually returns once listening stops,
 *         gracefully or otherwise); -1 if the certificate/key couldn't be
 *         loaded or the socket failed to bind.
 */
int HttpServer::start(int port, const std::string& rCertPath, const std::string& rKeyPath,
                      std::atomic<bool>& rTerminateRequested) {

    int ret = 0;
    httplib::SSLServer server(rCertPath.c_str(), rKeyPath.c_str());
    std::atomic<bool> serverListening{true};

    if (!server.is_valid()) {
        std::cerr << "Failed to load TLS certificate/key ("
                   << rCertPath << ", " << rKeyPath << ")" << std::endl;
        ret = -1;
    }

    if (ret == 0) {
        setupRoutes(server);

        // Watchdog thread which handles termination requests //
        std::thread watcher([&server, &rTerminateRequested, &serverListening]() {
            while (serverListening.load()) {
                if (rTerminateRequested.load()) {
                    server.stop();
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(SHUTDOWN_WATCHER_POLL_MS));
            }
        });

        std::cout << "Starting HTTPS server on port " << port << std::endl;

        if (!server.listen("0.0.0.0", port)) {
            std::cerr << "Failed to listen on port " << port << std::endl;
            ret = -1;
        }

        serverListening.store(false);
        watcher.join();
    }

    return ret;
}
