#ifndef RPI_PLATFORM_HTTP_SERVER_H
#define RPI_PLATFORM_HTTP_SERVER_H

#ifndef CPPHTTPLIB_OPENSSL_SUPPORT
#error "cpp-httplib must be built with OpenSSL support (CPPHTTPLIB_OPENSSL_SUPPORT) for HTTPS"
#endif

#include <atomic>
#include <httplib.h>
#include "Database.h"
#include "MqttClient.h"

#define HTTP_PORT                   8080
#define TLS_CERT_PATH               "/etc/rpi-platform/server.crt"
#define TLS_KEY_PATH                "/etc/rpi-platform/server.key"
#define WEB_ROOT_PATH               "/usr/share/rpi-platform/web"
#define HTTP_REQUEST_SUCCESS        200
#define HTTP_BAD_REQUEST            400
#define HTTP_SERVER_ERROR           500
#define SHUTDOWN_WATCHER_POLL_MS    200
#define HTTP_SENSOR_READINGS_LIMIT  10

class HttpServer {
public:
    HttpServer(Database& rDb, MqttClient& rMqttClient);
    ~HttpServer() = default;

    /// Non-copyable
    HttpServer(const HttpServer&) = delete;
    HttpServer& operator=(const HttpServer&) = delete;

    /// Moveable
    HttpServer(HttpServer&&) = default;
    HttpServer& operator=(HttpServer&&) = delete;

    int start(int port, const std::string& rCertPath, const std::string& rKeyPath,
              std::atomic<bool>& rTerminateRequested);

private:
    Database& rDb_;
    MqttClient& rMqttClient_;
    void setupRoutes(httplib::Server& rServer);
};

#endif /* RPI_PLATFORM_HTTP_SERVER_H */
