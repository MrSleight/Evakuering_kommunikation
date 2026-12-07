#include <Arduino.h>
#include <ArduinoJson.h>
#include <cstring>
#include "people_counter/PeopleCounter.h"
#include <Wire.h> 
#include "Display/DisplayManager.h"
#include "mmwave_sensor/mmwave_sensor.h"
#include "mesh/MeshManager.h"
#include "gateway/SerialManager.h"
#include "gateway/GatewayManager.h"
#include "messaging/MessageManager.h"
#include "dijkstra/DijkstraManager.h"

#define DEBOUNCE_MS 1000

uint32_t lastPress = 0;
bool blocked = false;

MmWaveSensor waveSensor(Serial2);

static constexpr uint8_t MAX_TRACKED_MESH_NODES = 30;

static uint32_t trackedNodeIds[MAX_TRACKED_MESH_NODES] = {};
static bool trackedNodeUsed[MAX_TRACKED_MESH_NODES] = {};
static bool trackedNodeConnected[MAX_TRACKED_MESH_NODES] = {};

void monitorMeshConnections()
{
    bool seen[MAX_TRACKED_MESH_NODES] = {};
    auto connectedNodes = mesh.getNodeList();

    for (uint32_t nodeId : connectedNodes) {
        if (nodeId == mesh.getNodeId()) {
            continue;
        }

        int slot = -1;

        // Find an already tracked node.
        for (uint8_t i = 0; i < MAX_TRACKED_MESH_NODES; i++) {
            if (trackedNodeUsed[i] && trackedNodeIds[i] == nodeId) {
                slot = i;
                break;
            }
        }

        // Register a newly discovered node.
        if (slot == -1) {
            for (uint8_t i = 0; i < MAX_TRACKED_MESH_NODES; i++) {
                if (!trackedNodeUsed[i]) {
                    slot = i;
                    trackedNodeUsed[i] = true;
                    trackedNodeIds[i] = nodeId;
                    trackedNodeConnected[i] = false;
                    break;
                }
            }

            if (slot == -1) {
                Serial.println("[MESH] Tracking buffer full");
                continue;
            }
        }

        seen[slot] = true;

        // Report a connection or reconnection.
        if (!trackedNodeConnected[slot]) {
            trackedNodeConnected[slot] = true;
            updateNodeConnection(nodeId, true);
            Serial.printf("[MESH] Node %lu connected\n",
                          (unsigned long)nodeId);
        }
    }

    // Detect nodes that disappeared from the mesh.
    for (uint8_t i = 0; i < MAX_TRACKED_MESH_NODES; i++) {
        if (!trackedNodeUsed[i]) {
            continue;
        }

        if (trackedNodeConnected[i] && !seen[i]) {
            trackedNodeConnected[i] = false;
            updateNodeConnection(trackedNodeIds[i], false);

            Serial.printf("[MESH] Node %lu disconnected\n",
                          (unsigned long)trackedNodeIds[i]);
        }
    }
}

// MESSAGE CALLBACK

void receivedCallback(uint32_t from, String &msg)
{
    JsonDocument doc;

    if (deserializeJson(doc, msg))
    {
        Serial.printf("[RECEIVE ERROR] Node: %u\n", from);
        return;
    }

    const char *type = doc["type"] | "";

    if (strcmp(type, "gateway_announce") == 0 ||
        strcmp(type, "server_data") == 0)
    {

        handleGatewayMessage(from, doc);
    }
    else if (strcmp(type, "BLOCKAGE_STATE") == 0)
    {
        handleBlockageMessage(doc);
    }
}



void droppedConnectionCallback(uint32_t nodeId)
{
    Serial.printf(
        "[MESH] Node disconnected: %lu\n",
        (unsigned long)nodeId
    );

    updateNodeConnection(nodeId, false);
}

// CONNECTION CALLBACKS

void newConnectionCallback(uint32_t nodeId)
{
    Serial.printf(
        "[MESH] Node connected: %lu\n",
        (unsigned long)nodeId
    );

    updateNodeConnection(nodeId, true);
}

void changedConnectionCallback()
{
    Serial.println("[MESH] Topology changed");
}

void nodeTimeAdjustedCallback(int32_t offset)
{
    (void)offset;
}

// SETUP

void setup()
{
    Serial.begin(115200);

    pinMode(GPIO_NUM_32, INPUT_PULLDOWN);

    //Initiera I2C EN gång
    Wire.begin(21, 22);
    Wire.setClock(100000);

    
    beginMessageManager();
    beginSerialManager();

    delay(1000);

    mesh.onReceive(&receivedCallback);
    mesh.onNewConnection(&newConnectionCallback);
    mesh.onChangedConnections(&changedConnectionCallback);
    mesh.onNodeTimeAdjusted(&nodeTimeAdjustedCallback);

    mesh.setDebugMsgTypes(0);

    beginMesh();
    beginGatewayManager();

    waveSensor.begin();

    displayInitialize();
    displayShowNodeId(mesh.getNodeId());

    initPeopleCounter();
    

    Serial.printf("[MESH READY] Node ID: %u\n", mesh.getNodeId());
    mesh.onDroppedConnection(&droppedConnectionCallback);
}

// MAIN LOOP

void loop()
{
    updateMesh();
    monitorMeshConnections();
    updatePeopleCounter();
    updateSensorB(getPeopleCount());

    processSerialInput();
    updateSerialConnection();

    updateGatewayManager();
    updateMessageManager();
    static bool displayActivated = false;

    if (isSystemActivated() && !displayActivated)
    {
        displayActivated = true;

        displaySetNodeNumber(mesh.getNodeId());
        displayShowNormalScreen();

        Serial.println("[DISPLAY] Normal mode activated");
    }

    // ROUTE RECALCULATION

    if (consumeBlockageChanged())
    {
        RoutingResult result = calculateRoute(mesh.getNodeId());

        if (result.valid)
        {
            Serial.printf("[ROUTING] Selected exit: %u\n",
                          result.selectedExit);

            Serial.printf("[ROUTING] Total cost: %d\n",
                          result.totalCost);
        }
        else
        {
            Serial.println("[ROUTING] No valid route");
        }
    }

    // BUTTON HANDLING
    uint32_t now = millis();

    static bool buttonWasPressed = false;

    bool buttonPressed = digitalRead(GPIO_NUM_32) == HIGH;

    if (!buttonPressed)
    {
        buttonWasPressed = false;
    }

    if (buttonPressed &&
        !buttonWasPressed &&
        now - lastPress >= DEBOUNCE_MS)
    {
        buttonWasPressed = true;
        lastPress = now;

        if (!isSystemActivated())
        {
            activateSystem();

            Serial.println("[BUTTON] System activation requested");
        }
        else if (!blocked)
        {
            blocked = true;

            Serial.printf(
                "[BUTTON] Node %lu is now BLOCKED\n",
                (unsigned long)mesh.getNodeId()
            );

            updateBlockage(mesh.getNodeId(), true);
            displaySetBlocked(isNodeBlocked(mesh.getNodeId()));

        }
    }
    waveSensor.update();

    if (waveSensor.hasValidSignal())
    {
        updateSensorA(waveSensor.isHumanPresent());
    }
}
