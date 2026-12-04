
#include "MessageManager.h"
#include "../mesh/MeshManager.h"
#include "../gateway/GatewayManager.h"

#include <Arduino.h>
#include <ArduinoJson.h>

// --------------------------------------------------
// Configuration
// --------------------------------------------------

static constexpr uint8_t MAX_BLOCKAGE_RECORDS = 30;
static constexpr uint32_t BLOCKAGE_BROADCAST_INTERVAL = 10000;
static constexpr uint32_t DISCONNECTION_TIMEOUT = 10000;

// --------------------------------------------------
// Sensor state
// --------------------------------------------------

static bool sensorAValue = false;
static bool sensorAInitialized = false;
static bool sensorAPending = false;
static bool sensorAInFlight = false;
static uint32_t sensorARevision = 0;

static int sensorBValue = 0;
static bool sensorBInitialized = false;
static bool sensorBPending = false;
static bool sensorBInFlight = false;
static uint32_t sensorBRevision = 0;

// --------------------------------------------------
// System state
// --------------------------------------------------

static bool systemActivated = false;
static bool activationDirty = false;

// --------------------------------------------------
// Blockage state
// --------------------------------------------------

struct BlockageRecord {
    uint32_t id;

    bool blocked;             // Manual blockage

    bool disconnected;        // Temporary disconnection blockage
    bool disconnectedKnown;  // Whether connection state is known

    bool disconnectPending;
    uint32_t disconnectStarted;

    bool used;
};

static BlockageRecord blockageBuffer[MAX_BLOCKAGE_RECORDS] = {};

static bool blockageChanged = false;
static bool blockageDirty = false;

static uint32_t lastBlockageBroadcast = 0;

// --------------------------------------------------
// Blockage record helpers
// --------------------------------------------------

static BlockageRecord* findBlockageRecord(uint32_t id)
{
    for (uint8_t i = 0; i < MAX_BLOCKAGE_RECORDS; i++) {
        if (blockageBuffer[i].used &&
            blockageBuffer[i].id == id) {
            return &blockageBuffer[i];
        }
    }

    return nullptr;
}

static BlockageRecord* getOrCreateBlockageRecord(uint32_t id)
{
    BlockageRecord* record = findBlockageRecord(id);

    if (record != nullptr) {
        return record;
    }

    for (uint8_t i = 0; i < MAX_BLOCKAGE_RECORDS; i++) {
        if (!blockageBuffer[i].used) {
            blockageBuffer[i].id = id;
            blockageBuffer[i].used = true;

            return &blockageBuffer[i];
        }
    }

    Serial.printf(
        "[ERROR] Blockage buffer full: %lu\n",
        (unsigned long)id
    );

    return nullptr;
}

// --------------------------------------------------
// Initialise
// --------------------------------------------------

void beginMessageManager()
{
    Serial.println("[MESSAGING] Ready");
}

// --------------------------------------------------
// Send SENSOR_A
// --------------------------------------------------

static void sendSensorA()
{
    const uint32_t revision = sensorARevision;

    JsonDocument doc;

    doc["type"] = "SENSOR_UPDATE";
    doc["nodeId"] = mesh.getNodeId();
    doc["sensorId"] = "A";
    doc["value"] = sensorAValue;

    String payload;
    serializeJson(doc, payload);

    sensorAInFlight = true;

    bool queued = sendToServerReliable(
        payload,
        [revision](uint32_t, bool delivered, uint32_t) {

            sensorAInFlight = false;

            if (delivered && sensorARevision == revision) {
                sensorAPending = false;
            }
        }
    );

    if (!queued) {
        sensorAInFlight = false;
    }
}

// --------------------------------------------------
// Send SENSOR_B
// --------------------------------------------------

static void sendSensorB()
{
    const uint32_t revision = sensorBRevision;

    JsonDocument doc;

    doc["type"] = "SENSOR_UPDATE";
    doc["nodeId"] = mesh.getNodeId();
    doc["sensorId"] = "B";
    doc["value"] = sensorBValue;

    String payload;
    serializeJson(doc, payload);

    sensorBInFlight = true;

    bool queued = sendToServerReliable(
        payload,
        [revision](uint32_t, bool delivered, uint32_t) {

            sensorBInFlight = false;

            if (delivered && sensorBRevision == revision) {
                sensorBPending = false;
            }
        }
    );

    if (!queued) {
        sensorBInFlight = false;
    }
}

// --------------------------------------------------
// Broadcast complete blockage state
// --------------------------------------------------

static void broadcastBlockageState()
{
    JsonDocument doc;

    doc["type"] = "BLOCKAGE_STATE";
    doc["nodeId"] = mesh.getNodeId();
    doc["systemActivated"] = systemActivated;

    JsonArray records = doc["records"].to<JsonArray>();

    for (uint8_t i = 0; i < MAX_BLOCKAGE_RECORDS; i++) {

        if (!blockageBuffer[i].used) {
            continue;
        }

        JsonObject record = records.add<JsonObject>();

        record["id"] = blockageBuffer[i].id;
        record["blocked"] = blockageBuffer[i].blocked;

        record["disconnectedKnown"] =
            blockageBuffer[i].disconnectedKnown;

        if (blockageBuffer[i].disconnectedKnown) {
            record["disconnected"] =
                blockageBuffer[i].disconnected;
        }
    }

    String payload;
    serializeJson(doc, payload);

    mesh.sendBroadcast(payload);

    blockageDirty = false;
    lastBlockageBroadcast = millis();

    Serial.println("[BLOCKAGE] State broadcast");
}

// --------------------------------------------------
// Update SENSOR_A
// --------------------------------------------------

void updateSensorA(bool value)
{
    if (!sensorAInitialized || sensorAValue != value) {

        sensorAInitialized = true;
        sensorAValue = value;

        sensorAPending = true;
        sensorARevision++;
    }
}

// --------------------------------------------------
// Update SENSOR_B
// --------------------------------------------------

void updateSensorB(int value)
{
    if (!sensorBInitialized || sensorBValue != value) {

        sensorBInitialized = true;
        sensorBValue = value;

        sensorBPending = true;
        sensorBRevision++;
    }
}

// --------------------------------------------------
// Update manual blockage
// --------------------------------------------------

void updateBlockage(uint32_t id, bool blocked)
{
    // Manual blockages are only set, never cleared here.
    if (!blocked) {
        return;
    }

    BlockageRecord* record = getOrCreateBlockageRecord(id);

    if (record == nullptr || record->blocked) {
        return;
    }

    record->blocked = true;

    blockageDirty = true;
    blockageChanged = true;

    Serial.printf(
        "[BLOCKAGE] Node %lu manually blocked\n",
        (unsigned long)id
    );
}

// --------------------------------------------------
// Update node connection
// --------------------------------------------------

void updateNodeConnection(uint32_t nodeId, bool connected)
{
    BlockageRecord* record = getOrCreateBlockageRecord(nodeId);

    if (record == nullptr) {
        return;
    }

    if (!connected) {

        if (record->disconnectPending || record->disconnected) {
            return;
        }

        record->disconnectPending = true;
        record->disconnectStarted = millis();

        Serial.printf(
            "[CONNECTION] Node %lu missing. "
            "Starting 10-second timer.\n",
            (unsigned long)nodeId
        );

        return;
    }

    // Node has reconnected.
    record->disconnectPending = false;

    if (!record->disconnectedKnown || record->disconnected) {

        record->disconnectedKnown = true;
        record->disconnected = false;

        blockageDirty = true;
        blockageChanged = true;

        Serial.printf(
            "[CONNECTION] Node %lu available again\n",
            (unsigned long)nodeId
        );
    }
}

// --------------------------------------------------
// Check whether node is blocked
// --------------------------------------------------

bool isNodeBlocked(uint32_t nodeId)
{
    BlockageRecord* record = findBlockageRecord(nodeId);

    if (record == nullptr) {
        return false;
    }

    return record->blocked ||
           (record->disconnectedKnown && record->disconnected);
}

// --------------------------------------------------
// Handle received blockage state
// --------------------------------------------------

void handleBlockageMessage(JsonDocument &doc)
{
    if (doc["systemActivated"] | false) {

        if (!systemActivated) {
            systemActivated = true;

            Serial.println(
                "[SYSTEM] Activation received through BLOCKAGE_STATE"
            );
        }
    }

    JsonArrayConst records =
        doc["records"].as<JsonArrayConst>();

    for (JsonObjectConst incoming : records) {

        if (!incoming["id"].is<uint32_t>()) {
            continue;
        }

        uint32_t id = incoming["id"].as<uint32_t>();

        BlockageRecord* record = getOrCreateBlockageRecord(id);

        if (record == nullptr) {
            continue;
        }

        // Manual blockage:
        // A remote false value must never clear a manual blockage.

        if (incoming["blocked"].is<bool>() &&
            incoming["blocked"].as<bool>()) {

            if (!record->blocked) {

                record->blocked = true;
                blockageChanged = true;

                Serial.printf(
                    "[BLOCKAGE] Remote manual blockage: %lu\n",
                    (unsigned long)id
                );
            }
        }

        // Temporary disconnection state:
        // This state can be set and cleared.

        if (incoming["disconnectedKnown"].is<bool>() &&
            incoming["disconnectedKnown"].as<bool>() &&
            incoming["disconnected"].is<bool>()) {

            bool disconnected =
                incoming["disconnected"].as<bool>();

            if (!record->disconnectedKnown ||
                record->disconnected != disconnected) {

                record->disconnectedKnown = true;
                record->disconnected = disconnected;

                blockageChanged = true;

                Serial.printf(
                    "[BLOCKAGE] Remote node %lu: %s\n",
                    (unsigned long)id,
                    disconnected ? "DISCONNECTED" : "AVAILABLE"
                );
            }
        }
    }
}

// --------------------------------------------------
// Process messaging
// --------------------------------------------------

void updateMessageManager()
{
    // System activation broadcast

    if (activationDirty) {

        JsonDocument doc;

        doc["type"] = "SYSTEM_ACTIVATE";

        String payload;
        serializeJson(doc, payload);

        mesh.sendBroadcast(payload);

        activationDirty = false;

        Serial.println("[SYSTEM] Activation broadcast sent");
    }

    // Sensor messages

    if (sensorAPending && !sensorAInFlight) {
        sendSensorA();
    }

    if (sensorBPending && !sensorBInFlight) {
        sendSensorB();
    }

    uint32_t now = millis();

    // Check pending disconnections

    for (uint8_t i = 0; i < MAX_BLOCKAGE_RECORDS; i++) {

        BlockageRecord &record = blockageBuffer[i];

        if (!record.used || !record.disconnectPending) {
            continue;
        }

        if (now - record.disconnectStarted >= DISCONNECTION_TIMEOUT) {

            record.disconnectPending = false;
            record.disconnectedKnown = true;
            record.disconnected = true;

            blockageDirty = true;
            blockageChanged = true;

            Serial.printf(
                "[BLOCKAGE] Node %lu marked BLOCKED "
                "after 10-second timeout\n",
                (unsigned long)record.id
            );
        }
    }

    // Broadcast blockage state

    if (blockageDirty ||
        now - lastBlockageBroadcast >= BLOCKAGE_BROADCAST_INTERVAL) {

        broadcastBlockageState();
    }
}

// --------------------------------------------------
// Consume blockage change
// --------------------------------------------------

bool consumeBlockageChanged()
{
    if (!blockageChanged) {
        return false;
    }

    blockageChanged = false;
    return true;
}

// --------------------------------------------------
// System activation
// --------------------------------------------------

void activateSystem()
{
    if (systemActivated) {
        return;
    }

    systemActivated = true;
    activationDirty = true;
    blockageDirty = true;

    Serial.println("[SYSTEM] Activated");
}

void handleSystemActivateMessage()
{
    if (systemActivated) {
        return;
    }

    systemActivated = true;

    Serial.println("[SYSTEM] Activation received");
}

bool isSystemActivated()
{
    return systemActivated;
}
