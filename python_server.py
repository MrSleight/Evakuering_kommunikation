
import serial
import json
import time

PORT = "COM3"
BAUD = 115200

# Senaste värdet för varje nod och sensor.
# Nyckel: (nodeId, sensorId)
sensor_values = {}


def handle_sensor_update(payload, sender=None):
    # Gatewayen kan leverera payload som JSON-sträng
    # eller som ett redan avkodat objekt.
    if isinstance(payload, str):
        try:
            data = json.loads(payload)
        except json.JSONDecodeError:
            print("[ERROR] Invalid sensor JSON:", payload)
            return

    elif isinstance(payload, dict):
        data = payload

    else:
        print("[ERROR] Unsupported payload:", payload)
        return

    if data.get("type") != "SENSOR_UPDATE":
        print("[UNKNOWN MESSAGE]", data)
        return

    node_id = data.get("nodeId", sender)
    sensor_id = data.get("sensorId")

    if node_id is None or sensor_id is None or "value" not in data:
        print("[ERROR] Missing sensor fields:", data)
        return

    key = (str(node_id), str(sensor_id))
    value = data["value"]

    sensor_values[key] = value

    print("[SENSOR UPDATE]")
    print("Node ID:", node_id)
    print("Sensor ID:", sensor_id)
    print("Value:", value)
    print("-------------------------")


def main():
    ser = serial.Serial(PORT, BAUD, timeout=0.2)
    print("Python server connected")

    last_heartbeat = 0

    try:
        while True:
            now = time.monotonic()

            # Keepalive till gatewayen
            if now - last_heartbeat >= 2:
                ser.write(b'{"cmd":"hello"}\n')
                last_heartbeat = now

            raw = ser.readline()

            if not raw:
                continue

            line = raw.decode("utf-8", errors="replace").strip()

            if not line:
                continue

            try:
                event = json.loads(line)
            except json.JSONDecodeError:
                print("[ESP32 LOG]", line)
                continue

            if event.get("event") == "server_data":
                sender = event.get("from")
                payload = event.get("payload")

                handle_sensor_update(payload, sender)

            else:
                print("[ESP32 JSON]", event)

    except KeyboardInterrupt:
        print("Server stopped")

    finally:
        ser.close()


if __name__ == "__main__":
    main()
