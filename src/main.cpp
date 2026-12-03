#include <Arduino.h>

#include <WiFi.h>
#include <AsyncTCP.h>

// --- Configuration ---
constexpr size_t MAX_CLIENTS = 5;
constexpr size_t CHARGEN_PORT = 19;
constexpr size_t LINE_LENGTH = 72;

// WiFi configuration (override via build_flags in platformio.ini)
#ifndef WIFI_HOSTNAME
#define WIFI_HOSTNAME "ChargenServer"
#endif

#ifndef WIFI_SSID
#define WIFI_SSID "YourSSID"
#endif

#ifndef WIFI_PASSWORD
#define WIFI_PASSWORD "YourPassword"
#endif

// Full pattern of printable ASCII characters (95 characters)
const char CHARGEN_PATTERN_FULL[] = " !\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~";
const size_t PATTERN_LENGTH_FULL = 95;

// Main asynchronous server object
AsyncServer *AsyncServerChargen = nullptr;

// Structure for the client state and static array
struct ClientState {
  AsyncClient *client = nullptr;           // Pointer to the AsyncClient object (only dereferenced in AsyncTCP task). nullptr means free slot.
  IPAddress remoteIP;                      // Stored by value on connect so loop() never dereferences AsyncClient*
  size_t startIndex = 0;                   // Tracks the index within the 95-character string where the next 72-character line to be sent should start.
};
ClientState AsyncClientChargen[MAX_CLIENTS]; // Static array to manage connections

// Spinlock to synchronize access to AsyncClientChargen between the AsyncTCP task and loop()
portMUX_TYPE clientsMux = portMUX_INITIALIZER_UNLOCKED;

// Function that constructs and sends a 72-character line with rotation
void makeAndSendLine(AsyncClient *client, ClientState *state) {
  constexpr size_t bytesToSend = LINE_LENGTH + 2;

  // 1. Check connection, state and TCP send buffer space BEFORE modifying any state
  if (!client || !state || !client->connected()) return;
  if (!client->canSend() || client->space() < bytesToSend) return;

  size_t currentStartIndex = state->startIndex;

  // 2. Construct the 72-character line + standard CHARGEN terminator (\r\n)
  char lineBuffer[bytesToSend];
  for (size_t i = 0; i < LINE_LENGTH; i++) {
    lineBuffer[i] = CHARGEN_PATTERN_FULL[(currentStartIndex + i) % PATTERN_LENGTH_FULL];
  }
  lineBuffer[LINE_LENGTH] = '\r';
  lineBuffer[LINE_LENGTH + 1] = '\n';

  // 3. Write to the socket and only advance the rotation index if the full line was queued
  if (client->write(lineBuffer, bytesToSend) == bytesToSend) {
    portENTER_CRITICAL(&clientsMux);
    state->startIndex = (currentStartIndex + 1) % PATTERN_LENGTH_FULL;
    portEXIT_CRITICAL(&clientsMux);
  }
}

// --- Callback Functions ---

// 1. Handles the Acknowledgement (ACK) event
void handleClientonAck(void *arg, AsyncClient *client, size_t len, uint32_t time) {
  // Main engine: send the next line if the client is connected and has buffer space.
  auto *state = static_cast<ClientState *>(arg);
  makeAndSendLine(client, state);
}

// Called periodically while the client is connected.
void handleClientonPoll(void *arg, AsyncClient *client) {
  // We can reuse the same logic as the ACK handler (forwarding arg).
  handleClientonAck(arg, client, 0, 0);
}

// Called when sent data is not acknowledged within the ACK timeout (default 5000 ms).
void handleClientonTimeout(void *arg, AsyncClient *client, uint32_t time) {
  Serial.printf("Client ACK timeout from %s (%u ms). Closing connection.\n",
                client->remoteIP().toString().c_str(),
                time);
  // Closing triggers onDisconnect, which frees the slot and deletes client.
  client->close();
}

void handleClientonError(void *arg, AsyncClient *client, int error) {
  // Log the error with the client's IP for better diagnostics.
  Serial.printf("Client error from %s! Code: %d, Message: %s\n",
                client->remoteIP().toString().c_str(),
                error,
                client->errorToString(error));
  // We don't need to clean up here. Closing the client will trigger the
  // onDisconnect callback, which is the single, correct place for cleanup.
  client->close();
}

// 2. Handles the disconnection event
void handleClientonDisconnect(void *arg, AsyncClient *client) {
  auto *state = static_cast<ClientState *>(arg);
  Serial.println("Client disconnected.");

  // Free the slot directly in O(1) using the ClientState* passed via arg
  if (state) {
    portENTER_CRITICAL(&clientsMux);
    if (state->client == client) {
      state->client = nullptr;     // Mark as free slot
      state->remoteIP = IPAddress();
      state->startIndex = 0;       // Optional: reset the index
    }
    portEXIT_CRITICAL(&clientsMux);
  }

  delete client; // ⚠️ Important: free the memory of the AsyncClient object
}

// 3. Handles the new client connection event
void handleNewClient(void *arg, AsyncClient *client) {
  // Read IP outside the critical section to avoid calling LwIP while holding the spinlock
  IPAddress clientIP = client->remoteIP();

  // Search for the first free slot and reserve it atomically
  size_t freeIndex = MAX_CLIENTS;
  portENTER_CRITICAL(&clientsMux);
  for (size_t i = 0; i < MAX_CLIENTS; i++) {
    if (AsyncClientChargen[i].client == nullptr) {
      AsyncClientChargen[i].client = client;
      AsyncClientChargen[i].remoteIP = clientIP;
      AsyncClientChargen[i].startIndex = 0;       // Start the rotation
      freeIndex = i;
      break;
    }
  }
  portEXIT_CRITICAL(&clientsMux);

  if (freeIndex == MAX_CLIENTS) {
    // No free slot, reject the connection
    Serial.println("Connection rejected. Maximum clients reached.");
    client->close();
    delete client;
    return;
  }

  Serial.printf("Client connected from %s (Slot %zu)\n", clientIP.toString().c_str(), freeIndex);

  ClientState *state = &AsyncClientChargen[freeIndex];

  // Called when previously sent data is acknowledged by the client.
  // Passing 'state' as arg lets callbacks access this client's slot directly in O(1).
  client->onAck(handleClientonAck, state);

  // Called periodically by the AsyncTCP task.
  // Serves as a backup to resume transmission if the buffer was full and the ACK wasn't received.
  client->onPoll(handleClientonPoll, state);

  // Called when sent data is not acknowledged within the ACK timeout (default 5s).
  // Closing here prevents dead/half-open clients from holding slots indefinitely.
  client->onTimeout(handleClientonTimeout, state);

  // Called when a communication error (e.g., reset or aborted connection) occurs.
  // Essential for closing the client so onDisconnect cleans up the slot.
  client->onError(handleClientonError, state);

  // Called when the client actively closes the connection or if a fatal error occurs.
  // Responsible for resetting the client slot and freeing memory.
  client->onDisconnect(handleClientonDisconnect, state);

  // Initiate CHARGEN transmission with the first line
  makeAndSendLine(client, state);
}

void setup() {
  Serial.begin(115200);
  // 1. WiFi Configuration

  // Setting the Hostname before starting the connection is important
  // so the device is identified with a clear name on the network (e.g., ChargenServer.local).
  WiFi.setHostname(WIFI_HOSTNAME);
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting to WiFi...");
  // Loop waiting for the connection to be established
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }
  Serial.println("\nConnected!");
  Serial.print("IP of the ESP32: ");
  Serial.println(WiFi.localIP());

  // 2. Initialize and start the asynchronous server
  AsyncServerChargen = new AsyncServer(CHARGEN_PORT);
  AsyncServerChargen->onClient(&handleNewClient, nullptr);
  AsyncServerChargen->begin();
  Serial.printf("CHARGEN server started on port %zu\n", CHARGEN_PORT);
}


// Global variable to control the printing frequency
unsigned long lastPrintTime = 0;
const long interval = 5000; // Print every 5000 milliseconds (5 seconds)

// Lightweight copy of client state used by loop() to print outside the critical section
struct ClientSnapshot {
  bool active = false;
  IPAddress remoteIP;
  size_t startIndex = 0;
};

void loop() {
  unsigned long currentMillis = millis();

  // Check if 5 seconds have passed since the last print
  if (currentMillis - lastPrintTime >= interval) {
    lastPrintTime = currentMillis;

    // Copy a quick snapshot under the spinlock so we never hold the lock
    // while printing over Serial and never dereference AsyncClient* from loop().
    ClientSnapshot snapshot[MAX_CLIENTS];
    portENTER_CRITICAL(&clientsMux);
    for (size_t i = 0; i < MAX_CLIENTS; i++) {
      snapshot[i].active = (AsyncClientChargen[i].client != nullptr);
      snapshot[i].remoteIP = AsyncClientChargen[i].remoteIP;
      snapshot[i].startIndex = AsyncClientChargen[i].startIndex;
    }
    portEXIT_CRITICAL(&clientsMux);

    Serial.println("--- Chargen Connection Status (Port 19) ---");
    size_t activeClients = 0;

    // Iterate over the local snapshot safely
    for (size_t i = 0; i < MAX_CLIENTS; i++) {
      if (snapshot[i].active) {
        activeClients++;

        // Show client details
        Serial.printf("  Slot %zu: ACTIVE. IP: %s, Rotation Index: %zu\n",
                      i,
                      snapshot[i].remoteIP.toString().c_str(),
                      snapshot[i].startIndex);
      } else {
        // The slot is free
        Serial.printf("  Slot %zu: Free\n", i);
      }
    }
    Serial.printf("Total Active Clients: %zu/%zu\n", activeClients, MAX_CLIENTS);
    Serial.println("-------------------------------------------------");
  }
}