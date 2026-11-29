#include <cctype>
#include <chrono>
#include <cmath>
#include <iostream>
#include <sstream>
#include <vector>
#include "MqttClient.h"

/**
 * @brief Builds the underlying Paho client for the given broker address;
 *        does not connect yet, see connect().
 *
 * @param[in] rDb            Database used to persist incoming sensor
 *                           readings/peripheral state. Must outlive this
 *                           MqttClient.
 * @param[in] rServerAddress Broker address (e.g. "tcp://localhost:1883").
 * @param[in] rClientId      MQTT client identifier to present to the broker.
 */
MqttClient::MqttClient(Database& rDb, const std::string& rServerAddress,
                        const std::string& rClientId)
    : rDb_(rDb), client_(rServerAddress, rClientId) {
}

MqttClient::~MqttClient() {

    int ret = 0;

    ret = disconnect();
    if (ret != 0) {
        std::cerr << "MqttClient::~MqttClient: disconnect failed" << std::endl;
    }
}

/**
 * @brief Splits an MQTT topic string into its '/'-separated segments.
 *
 * @param[in] rTopic Topic string as received from the broker
 *                    (e.g. "incubator/sensors/temp1").
 *
 * @return The segments in order (e.g. {"incubator", "sensors", "temp1"}).
 */
static std::vector<std::string> splitTopic(const std::string& rTopic) {

    std::vector<std::string> tokens;
    std::stringstream stream(rTopic);
    std::string token;

    while (std::getline(stream, token, '/')) {
        tokens.push_back(token);
    }

    return tokens;
}

/**
 * @brief Checks that a state payload is a short plain value (e.g. "on", "30.5"),
 *        so it can never break the JSON that is built from it later.
 *
 * @param[in] rPayload State payload received from the broker.
 *
 * @return true if it is 1..MQTT_STATE_MAX_LENGTH chars of letters, digits, '.', '-' or '_'.
 */
static bool isValidStatePayload(const std::string& rPayload) {

    bool isValid = true;

    if (rPayload.empty() || (rPayload.size() > MQTT_STATE_MAX_LENGTH)) {
        isValid = false;
    }

    for (unsigned char c : rPayload) {
        if (!std::isalnum(c) && (c != '.') && (c != '-') && (c != '_')) {
            isValid = false;
            break;
        }
    }

    return isValid;
}

/**
 * @brief Connects to the broker and subscribes to every topic this
 *        platform cares about.
 *
 * @return 0 on success, -1 if the connection or a subscription failed.
 */
int MqttClient::connect() {

    int ret = 0;
    mqtt::connect_options connOpts;

    connOpts.set_clean_session(true);
    connOpts.set_keep_alive_interval(MQTT_KEEP_ALIVE_S);
    connOpts.set_connect_timeout(MQTT_CONNECT_TIMEOUT_S);
    connOpts.set_automatic_reconnect(MQTT_RECONNECT_MIN_RETRY_S, MQTT_RECONNECT_MAX_RETRY_S);

    // Must be set before connect() so the first connected() call is not missed //
    client_.set_callback(*this);

    try {
        client_.connect(connOpts)->wait();
    } catch (const std::exception& e) {
        std::cerr << "MqttClient::connect: failed to connect to broker: " << e.what() << std::endl;
        ret = -1;
    }

    if (ret == 0) {
        ret = subscribeAll(true);
        if (ret != 0) {
            std::cerr << "MqttClient::connect: subscribeAll failed" << std::endl;
        } else {
            std::cout << "MQTT client connected and subscribed" << std::endl;
        }
    }

    return ret;
}

/**
 * @brief Cleanly disconnects from the broker (does nothing if not connected).
 *
 * @return 0 on success, -1 on failure.
 */
int MqttClient::disconnect() {

    int ret = 0;

    if (client_.is_connected()) {
        try {
            client_.disconnect()->wait();
        } catch (const std::exception& e) {
            std::cerr << "MqttClient::disconnect: " << e.what() << std::endl;
            ret = -1;
        }
    }

    return ret;
}

/**
 * @brief Subscribes to every topic of the platform.
 *
 * @param[in] waitForCompletion Whether to block until the broker has
 *                               acknowledged both subscriptions.
 *
 * @note Must be called with waitForCompletion=false from connected() (or
 *       any other callback Paho invokes on its own threads). Those
 *       callbacks run ON Paho's internal receive thread, which is also
 *       the thread responsible for delivering the SUBACK that a blocking
 *       wait() here would be waiting for - so waiting there means the
 *       thread waits on itself and deadlocks (confirmed by hand: hung the
 *       server this way once already). waitForCompletion=true is only
 *       safe from connect(), which runs on the caller's own thread.
 *
 * @return 0 on success, -1 if a subscription failed. When
 *         waitForCompletion=false, this only reports whether the
 *         subscribe request was sent, not whether the broker acked it.
 */
int MqttClient::subscribeAll(bool waitForCompletion) {

    int ret = 0;

    try {
        if (waitForCompletion) {
            client_.subscribe(SENSOR_TOPIC_FILTER, MQTT_QOS)->wait();
            client_.subscribe(PERIPHERAL_STATE_TOPIC_FILTER, MQTT_QOS)->wait();
        } else {
            client_.subscribe(SENSOR_TOPIC_FILTER, MQTT_QOS);
            client_.subscribe(PERIPHERAL_STATE_TOPIC_FILTER, MQTT_QOS);
        }
    } catch (const std::exception& e) {
        std::cerr << "MqttClient::subscribeAll: failed to subscribe: " << e.what() << std::endl;
        ret = -1;
    }

    return ret;
}

/**
 * @brief Called by Paho's network thread once the client is connected -
 *        both right after the initial connect() and after every automatic
 *        reconnect.
 *
 * @param[in] rCause Library-supplied description of what triggered this
 *                    connect (empty on the very first connect).
 */
void MqttClient::connected([[maybe_unused]] const std::string& rCause) {

    int ret = 0;

    ret = subscribeAll(false);
    if (ret != 0) {
        std::cerr << "MqttClient::connected: re-subscribe failed after reconnect" << std::endl;
    }
}

/**
 * @brief Called by Paho's network thread when the broker connection drops
 *        unexpectedly.
 *
 * @param[in] rCause Broker/library-supplied reason for the disconnect.
 */
void MqttClient::connection_lost(const std::string& rCause) {
    std::cerr << "MQTT connection lost: " << rCause << std::endl;
}

/**
 * @brief Called by Paho's network thread for every message on a
 *        subscribed topic.
 *
 * @param[in] pMsg Message received from the broker (topic + payload).
 */
void MqttClient::message_arrived(mqtt::const_message_ptr pMsg) {

    int ret = 0;
    std::string topic   = pMsg->get_topic();
    std::string payload = pMsg->to_string();
    std::vector<std::string> tokens = splitTopic(topic);

    if ((tokens.size() == 3) && (tokens[0] == "incubator") && (tokens[1] == "sensors")) {
        ret = handleSensorTopic(tokens[2], payload);
    } else if ((tokens.size() == 4) && (tokens[0] == "incubator")
               && (tokens[1] == "peripherals") && (tokens[3] == "state")) {
        ret = handlePeripheralStateTopic(tokens[2], payload);
    } else {
        std::cerr << "message_arrived: unrecognized topic \"" << topic << "\"" << std::endl;
        ret = -1;
    }

    if (ret != 0) {
        std::cerr << "message_arrived: failed to handle message on topic \"" << topic << "\"" << std::endl;
    }
}

/**
 * @brief Called by Paho's network thread once a message we published has
 *        been fully delivered/acknowledged. Nothing to do here since
 *        publish() already waits for the acknowledgement.
 *
 * @param[in] pToken Delivery token identifying which publish completed.
 */
void MqttClient::delivery_complete([[maybe_unused]] mqtt::delivery_token_ptr pToken) {
}

/**
 * @brief Parses a sensor reading payload and stores it.
 *
 * @param[in] rSensorName Sensor name extracted from the topic
 *                        (e.g. "temp1").
 * @param[in] rPayload    Raw message payload, expected to be a plain
 *                        number (e.g. "23.5").
 *
 * @return 0 on success, -1 if the payload wasn't a valid number or the
 *         database write failed.
 */
int MqttClient::handleSensorTopic(const std::string& rSensorName, const std::string& rPayload) {

    double value = 0.0;
    std::size_t parsedChars = 0;
    int ret = 0;

    try {
        value = std::stod(rPayload, &parsedChars);
    } catch (const std::exception& e) {
        std::cerr << "handleSensorTopic: invalid payload \"" << rPayload
                  << "\" for sensor \"" << rSensorName << "\": " << e.what() << std::endl;
        ret = -1;
    }

    if ((ret == 0) && ((parsedChars != rPayload.size()) || !std::isfinite(value))) {
        std::cerr << "handleSensorTopic: payload \"" << rPayload
                  << "\" is not a plain number for sensor \"" << rSensorName << "\"" << std::endl;
        ret = -1;
    }

    if (ret == 0) {
        ret = rDb_.insertSensorReading(rSensorName, value);
        if (ret != 0) {
            std::cerr << "handleSensorTopic: failed to store reading for sensor \""
                      << rSensorName << "\"" << std::endl;
        }
    }

    return ret;
}

/**
 * @brief Stores a peripheral's reported state.
 *
 * @param[in] rPeripheralName Peripheral name extracted from the topic
 *                            (e.g. "heater").
 * @param[in] rPayload        Raw message payload (e.g. "on"), at most
 *                            MQTT_STATE_MAX_LENGTH chars of letters, digits, '.', '-', '_'.
 *
 * @return 0 on success, -1 on failure (invalid payload or database error).
 */
int MqttClient::handlePeripheralStateTopic(const std::string& rPeripheralName,
                                           const std::string& rPayload) {
    int ret = 0;

    if (!isValidStatePayload(rPayload)) {
        std::cerr << "handlePeripheralStateTopic: invalid state payload for peripheral \""
                  << rPeripheralName << "\"" << std::endl;
        ret = -1;
    }

    if (ret == 0) {
        ret = rDb_.setPeripheralState(rPeripheralName, rPayload);
        if (ret != 0) {
            std::cerr << "handlePeripheralStateTopic: failed to store state for peripheral \""
                      << rPeripheralName << "\"" << std::endl;
        }
    }

    return ret;
}

/**
 * @brief Publishes a command to a specific peripheral's "set" topic
 *        (e.g. "incubator/peripherals/heater/set"), for the ESP32 to pick
 *        up via its own subscription.
 *
 * @param[in] rPeripheralName Peripheral to command (e.g. "heater").
 * @param[in] rCommand        Command payload to send (e.g. "on").
 *
 * @return 0 on success, -1 on failure.
 */
int MqttClient::publishPeripheralCommand(const std::string& rPeripheralName,
                                          const std::string& rCommand) {

    int ret = 0;
    std::string topic = std::string(PERIPHERAL_SET_TOPIC_PREFIX) + rPeripheralName
                       + PERIPHERAL_SET_TOPIC_SUFFIX;

    ret = publish(topic, rCommand);
    if (ret != 0) {
        std::cerr << "publishPeripheralCommand: failed to send command to peripheral \""
                  << rPeripheralName << "\"" << std::endl;
    }

    return ret;
}

/**
 * @brief Publish to an arbitrary topic
 *
 * @param[in] rTopic   Topic to publish to.
 * @param[in] rPayload Message payload to send.
 *
 * @return 0 on success, -1 if the publish failed or was not acknowledged
 *         within MQTT_PUBLISH_TIMEOUT_S.
 */
int MqttClient::publish(const std::string& rTopic, const std::string& rPayload) {

    int ret = 0;

    try {
        bool delivered = client_.publish(rTopic, rPayload, MQTT_QOS, false)
                             ->wait_for(std::chrono::seconds(MQTT_PUBLISH_TIMEOUT_S));
        if (!delivered) {
            std::cerr << "MqttClient::publish: timed out publishing to \"" << rTopic << "\"" << std::endl;
            ret = -1;
        }
    } catch (const std::exception& e) {
        std::cerr << "MqttClient::publish: failed to publish to \"" << rTopic << "\": " << e.what() << std::endl;
        ret = -1;
    }

    return ret;
}
