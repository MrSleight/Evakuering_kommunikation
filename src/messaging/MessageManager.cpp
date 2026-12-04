
#include "MessageManager.h"
#include "../mesh/MeshManager.h"
#include "../gateway/GatewayManager.h"

#include <ArduinoJson.h>

// Configuration
static constexpr uint8_t MAX_BLOCKAGE_RECORDS = 30;
static constexpr uint32_t BLOCKAGE_BROADCAST_INTERVAL = 10000;

// Sensor state
static bool blockageChanged = false;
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

static bool systemActivated = false;
static bool activationDirty = false;

// Blockage state
struct BlockageRecord {
    uint32_t id;
    bool blocked;
    bool used;
};

static BlockageRecord blockageBuffer[MAX_BLOCKAGE_RECORDS] = {};
static bool blockageDirty = false;
static uint32_t lastBlockageBroadcast = 0;

// Initialise
void beginMessageManager() {
    Serial.println("[MESSAGING] Ready");
}

// Send SENSOR_A
static void sendSensorA() {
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

// Send SENSOR_B
static void sendSensorB() {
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

// Broadcast complete blockage state
static void broadcastBlockageState()
{
    JsonDocument doc;

    doc["type"] = "BLOCKAGE_STATE";
    doc["nodeId"] = mesh.getNodeId();
    doc["systemActivated"] = systemActivated;

    JsonArray records = doc["records"].to<JsonArray>();

    for (uint8_t i = 0; i < MAX_BLOCKAGE_RECORDS; i++)
    {
        if (!blockageBuffer[i].used)
        {
            continue;
        }

        JsonObject record = records.add<JsonObject>();
        record["id"] = blockageBuffer[i].id;
        record["blocked"] = blockageBuffer[i].blocked;
    }

    String payload;
    serializeJson(doc, payload);

    mesh.sendBroadcast(payload);

    blockageDirty = false;
    lastBlockageBroadcast = millis();
}

// Process messaging
void updateMessageManager() {
    if (activationDirty)
        {
    JsonDocument doc;

    doc["type"] = "SYSTEM_ACTIVATE";

    String payload;
    serializeJson(doc, payload);

    mesh.sendBroadcast(payload);

    activationDirty = false;

    Serial.println("[SYSTEM] Activation broadcast sent");
    }
    if (sensorAPending && !sensorAInFlight) {
        sendSensorA();
    }

    if (sensorBPending && !sensorBInFlight) {
        sendSensorB();
    }

    uint32_t now = millis();

    if (blockageDirty ||
        now - lastBlockageBroadcast >= BLOCKAGE_BROADCAST_INTERVAL) {
        broadcastBlockageState();
    }
    
}

// Update SENSOR_A
void updateSensorA(bool value) {
    if (!sensorAInitialized || sensorAValue != value) {
        sensorAInitialized = true;
        sensorAValue = value;
        sensorAPending = true;
        sensorARevision++;
    }
}

// Update SENSOR_B
void updateSensorB(int value) {
    if (!sensorBInitialized || sensorBValue != value) {
        sensorBInitialized = true;
        sensorBValue = value;
        sensorBPending = true;
        sensorBRevision++;
    }
}

// Update local blockage state
void updateBlockage(uint32_t id, bool blocked) {
    if (!blocked) {
        return;
    }
    for (uint8_t i = 0; i < MAX_BLOCKAGE_RECORDS; i++) {
        if (blockageBuffer[i].used &&
            blockageBuffer[i].id == id) {


                
            if (blockageBuffer[i].blocked != blocked) {
                blockageBuffer[i].blocked = blocked;
                blockageDirty = true;
                blockageChanged = true;
            }

            return;
        }
    }

    for (uint8_t i = 0; i < MAX_BLOCKAGE_RECORDS; i++) {
        if (!blockageBuffer[i].used) {
            blockageBuffer[i].id = id;
            blockageBuffer[i].blocked = blocked;
            blockageBuffer[i].used = true;
            blockageDirty = true;
            blockageChanged = true;
            return;
        }
    }

    Serial.printf("[ERROR] Blockage buffer full: %d\n", id);
}

bool isNodeBlocked(uint32_t nodeId) {
    for (uint8_t i = 0; i < MAX_BLOCKAGE_RECORDS; i++) {
        if (blockageBuffer[i].used &&
            blockageBuffer[i].id == nodeId) {
            return blockageBuffer[i].blocked;
        }
    }

    // Unknown nodes are assumed to be unblocked.
    return false;
}

// Apply received blockage state without rebroadcasting it
void handleBlockageMessage(JsonDocument &doc) {
    if (doc["systemActivated"] | false)
    {
        if (!systemActivated)
        {
            systemActivated = true;
            Serial.println("[SYSTEM] Activation received through BLOCKAGE_STATE");
        }
    }
    JsonArrayConst records = doc["records"].as<JsonArrayConst>();

    for (JsonObjectConst record : records) {
        if (!record["id"].is<uint32_t>() ||
            !record["blocked"].is<bool>()) {
            continue;
        }

        uint32_t id = record["id"].as<uint32_t>();
        bool blocked = record["blocked"].as<bool>();

        // Ignore unblocked records. Blockage is permanent during runtime.
        if (!blocked) {
            continue;
        }

        bool found = false;

        for (uint8_t i = 0; i < MAX_BLOCKAGE_RECORDS; i++) {
            if (blockageBuffer[i].used &&
                blockageBuffer[i].id == id) {
                found = true;

                if (!blockageBuffer[i].blocked) {
                    blockageBuffer[i].blocked = true;
                    blockageChanged = true;
                }

                break;
            }
        }

        if (!found) {
            for (uint8_t i = 0; i < MAX_BLOCKAGE_RECORDS; i++) {
                if (!blockageBuffer[i].used) {
                    blockageBuffer[i].id = id;
                    blockageBuffer[i].blocked = true;
                    blockageBuffer[i].used = true;
                    blockageChanged = true;
                    break;
                }
            }
        }
    }
}

bool consumeBlockageChanged() {
    if (!blockageChanged) {
        return false;
    }

    blockageChanged = false;
    return true;
}

void activateSystem()
{
    if (systemActivated)
    {
        return;
    }

    systemActivated = true;
    blockageDirty = true;

    Serial.println("[SYSTEM] Activated");
}

void handleSystemActivateMessage()
{
    if (systemActivated)
    {
        return;
    }

    systemActivated = true;

    Serial.println("[SYSTEM] Activation received");
}

bool isSystemActivated()
{
    return systemActivated;
}