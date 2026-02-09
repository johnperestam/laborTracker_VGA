// TODO:
// add "Active Lines" screen?

#include <Arduino.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <WebSocketsClient.h>
#include <ArduinoJson.h>              // https://arduinojson.org/
#include "fabgl.h"                    // https://github.com/fdivitto/FabGL
#include "AiEsp32RotaryEncoder.h"     // https://github.com/igorantolic/ai-esp32-rotary-encoder/blob/master/README.md
#include "settings.h"
#include "STATUS_SCREEN.h"
#include "UIStationary.h"
#include "MonitorPower.h"
#include <Preferences.h>

#define SCREEN_ORDERS 0
#define SCREEN_LINES  1
#define SCREEN_STATUS 2

//use for TTGO VGA32 board
#define ROTARY_ENCODER_A_PIN 34         //DT
#define ROTARY_ENCODER_B_PIN 39         //CLK
#define ROTARY_ENCODER_BUTTON_PIN 13    //SW
#define ROTARY_ENCODER_STEPS 1
// ============================================================================
//                            CONFIGURATION
// ============================================================================
Preferences prefs;

#define MACHINE_MAX_LEN 12
char MACHINE[MACHINE_MAX_LEN] = "";
#define MAC_ADDR_LEN 8
char MAC_ADDR[MAC_ADDR_LEN] = "";
//char MACHINE[12]          = "burning";         // max 11 chars + null terminator


char REST_URL[256];
const char* WS_PATH = "/";

// ======================= FABGL OBJECTS =======================
fabgl::VGATextController DisplayController;
fabgl::Terminal      terminal;

// ======================= GLOBAL DATA =======================
JsonDocument doc;

int currentScreen = SCREEN_ORDERS;
int selectedOrder = 0;
int orderPage = 0;
int prevSelectedOrder = -1;
int totalOrders = 0;

int selectedLine = 0;
int linePage = 0;
int prevSelectedLine = -1;

bool viewingLines = false;
bool viewingStatus = false;

int ITEMS_PER_PAGE = 0;

int statusSelect = 0;
int statusOptions[2];   // max 2 options at a time
int statusOptionCount = 0;
int prevStatusSelect = 0;  // keep track of previous selection
bool optionsInitialized = false;


//======================== ROTARY ENCODER HANDLING ==============================
long lastEncoderPos = 0;
const unsigned long DEBOUNCE_TIME = 100; // ms
const unsigned long LONG_PRESS_TIME = 1000;
static unsigned long pressStartTime = 0;
bool buttonWasDown = false;

enum KeyCode {
    KEY_NONE = 0,
    KEY_UP,
    KEY_DOWN,
    KEY_ENTER,
    KEY_ESC
};

// setup the rotary encoder
AiEsp32RotaryEncoder rotaryEncoder = AiEsp32RotaryEncoder(ROTARY_ENCODER_A_PIN, ROTARY_ENCODER_B_PIN, ROTARY_ENCODER_BUTTON_PIN, -1, ROTARY_ENCODER_STEPS);

//rotary encoder ISR
void IRAM_ATTR readEncoderISR(){ rotaryEncoder.readEncoder_ISR();}

KeyCode readEncoderAsKey() {
    // --- Rotary movement ---
    long newPos = rotaryEncoder.readEncoder();
    long diff = newPos - lastEncoderPos;


    if (diff >= 4) {                  // scrolling "down"
        monitorUpdateActivity();      // resets sleep timer AND wakes if needed
        lastEncoderPos = newPos;
        return KEY_DOWN;
    }
    else if (diff <= -4) {            // scrolling "up"
        monitorUpdateActivity();      // resets sleep timer AND wakes if needed
        lastEncoderPos = newPos;
        return KEY_UP;
    }

    // ===== Pushbutton (Short press = ENTER, Long press = ESC) =====
    bool buttonDown = rotaryEncoder.isEncoderButtonDown();
    unsigned long now = millis();

    // Button just pressed
    if (buttonDown && !buttonWasDown) {
        buttonWasDown = true;
        pressStartTime = now;
    }

    // Button just released
    if (!buttonDown && buttonWasDown) {
        // check monitor state
        if (monitorIsActive()) {          // monitor is active - behave normally
            monitorUpdateActivity();          // resets sleep timer AND wakes if needed
            buttonWasDown = false;
            unsigned long pressDuration = now - pressStartTime;

            if (pressDuration >= LONG_PRESS_TIME) {
                return KEY_ESC;   // long press on release
            } 
            else if (pressDuration >= DEBOUNCE_TIME) {
                return KEY_ENTER; // short press on release
            }
        } else {
          // monitor is "asleep" - swollow input and activate monitor
            monitorUpdateActivity();          // resets sleep timer AND wakes if needed   
        }
        // otherwise ignore as bounce
    }

    // No key to return
    return KEY_NONE;
}

// ======================= ANSI HELPERS =======================
void cursor(int row, int col) { terminal.printf("\e[%d;%dH", row, col); }
void cls() { terminal.write("\e[2J\e[H"); }


//======================== COUNT ACTIVE LINES HELPER =======================
int countActiveLines() {
    int active = 0;

    JsonArray orders = doc.as<JsonArray>();
    for (JsonObject ord : orders) {
        JsonArray lines = ord["lines"];
        for (JsonObject ln : lines) {
            int st = ln["process_status"].as<int>();
            if (st == 1) active++;   // running only
        }
    }
    return active;
}


// ======================= DRAW FOOTER HELPER =========================
void drawFooter(int currentPage, int totalPages) {

  int rows = terminal.getRows();      // total screen rows (usually 34–35 for your setup)
  int cols = terminal.getColumns();   // total screen columns (80)
  
  // ------ CENTERED PAGE TEXT ------
  char pageText[38];
  snprintf(pageText, sizeof(pageText), "%sPAGE %d OF %d%s","\e[30;47m", currentPage + 1, totalPages, "\e[0m");

  int centerCol = (cols / 2) - (strlen(pageText) / 2);

  cursor(rows, centerCol);
  terminal.write(pageText);

  // ------ RIGHT-ALIGNED IP ADDRESS ------
  String ip = "IP:"+WiFi.localIP().toString();
  int ipCol = cols - ip.length() - 1;

  cursor(rows, ipCol);
  terminal.printf("%s%s%s","\e[30;47m",ip.c_str(),"\e[0m");
}

//======================== PRINT CENTERED HELPER ==============================
// Utility: center text in 78 cols
void printCentered(int row, const char* text) {
    int len = strlen(text);
    int col = max(0, (78 - len) / 2);
    cursor(row, col + 1);
    terminal.printf("%s", text);
}

// ======================= REMOVE LINE BY ROWID =================
bool removeLineByRowID(int rowid) {
    for (int i = 0; i < doc.size(); i++) {
        JsonArray lines = doc[i]["lines"].as<JsonArray>();

        for (int j = 0; j < lines.size(); j++) {
            if (lines[j]["row_id"].as<int>() == rowid) {

                // Remove this line
                lines.remove(j);

                // If no lines remain, remove the whole order
                if (lines.size() == 0) {
                    doc.remove(i);
                    totalOrders = doc.size();
                    return true;   // Removed entire order
                }

                return false;      // Removed just the line
            }
        }
    }
    return false;  // Not found
}

//======================== UPDATE LINE STATUS =======================

bool updateLineStatus(int rowid, int newStatus) {

    for (int i = 0; i < doc.size(); i++) {
        JsonArray lines = doc[i]["lines"].as<JsonArray>();

        for (int j = 0; j < lines.size(); j++) {
            JsonObject ln = lines[j];

            if (ln["row_id"].as<int>() == rowid) {

                // Update the line status
                ln["process_status"] = newStatus;

                return true;   // found + updated
            }
        }
    }

    return false;   // not found
}

// ======================= ORDER STATUS ======================
int getOrderStatus(JsonObject order) {
    bool has1 = false;
    bool has2 = false;

    JsonArray lines = order["lines"];
    for (JsonObject line : lines) {
        int s = line["process_status"];
        if (s == 1) has1 = true;
        else if (s == 2) has2 = true;
    }

    if (has1) return 1;      // Green
    if (has2) return 2;      // Red
    return 0;                // Normal
}


// ================== APPLY ORDER COLOR HELPER ======================
void applyRowColor(int status, bool selected) {
    if (!selected) {
        // Normal row colors
        if      (status == 1) terminal.write("\e[32;40m"); // green on black
        else if (status == 2) terminal.write("\e[31;40m"); // red on black
        else                  terminal.write("\e[37;40m"); // white on black
        return;
    }

    // Selected row (true inversion)
    if      (status == 1) terminal.write("\e[30;42m"); // black on green
    else if (status == 2) terminal.write("\e[30;41m"); // black on red
    else                  terminal.write("\e[7m");      // invert for white rows
}

// ===================================== STATUS SCREEN HELPERS ==============================
const char* getStatusText(int code) {
    switch (code) {
        case 1: return "START";
        case 2: return "STOP";
        case 3: return "COMPLETE";
        default: return "?";
    }
}

const char* getStatusColor(int code) {
    switch (code) {
        case 1: return "\e[32m"; // green
        case 2: return "\e[31m"; // red
        case 3: return "\e[35m"; // magenta
        default: return "\e[37m";// white
    }
}


//=======================================  STATUS SCREEN =======================================

void setupStatusOptions(JsonObject line) {
    int current = line["process_status"];
    statusOptionCount = 0;

    if (current == 0) {
        statusOptions[0] = 1;       // Start
        statusOptionCount = 1;
    } 
    else if (current == 1) {
        statusOptions[0] = 2;       // Stop
        statusOptions[1] = 3;       // Complete
        statusOptionCount = 2;
    } 
    else if (current == 2) {
        statusOptions[0] = 1;       // Start
        statusOptions[1] = 3;       // Complete
        statusOptionCount = 2;
    }

    // initialize selection indices
    statusSelect = 0;
    prevStatusSelect = 0;
}

//===============================================================================================
void drawStatusScreen() {
    cls();

    JsonArray orders = doc.as<JsonArray>();
    JsonObject order = orders[selectedOrder];
    JsonArray lines = order["lines"];
    JsonObject ln = lines[selectedLine];

    int startRow = 1;

    // --- Frame ---
    printCharArray(STATUS_FRAME);


    //
    // ─────────────────────────────────────────
    // TOP INFO (centered)
    // ─────────────────────────────────────────
    //
    terminal.write("\e[47m");
    for (int i=2; i < 80; i++){
        cursor(2,i); terminal.write((char)219);
        cursor(3,i); terminal.write((char)219);
    }
    terminal.write("\e[0m");

    terminal.write("\e[34;47m");
    char buffer[80];

    // Order
    snprintf(buffer, sizeof(buffer), "%d %s",
             order["order_num"].as<int>(),
             order["customer_name"].as<const char*>());
    printCentered(startRow + 1, buffer);

    // Line info
    snprintf(buffer, sizeof(buffer), 
             "Line # %d: %d %s %s %s x %s",
             ln["line_number"].as<int>(),
             ln["quantity"].as<int>(),
             ln["uom"].as<const char*>(),
             ln["description"].as<const char*>(),
             ln["width"].as<const char*>(),
             ln["length"].as<const char*>());
    printCentered(startRow + 2, buffer);
    terminal.write("\e[0m");


    //
    // ─────────────────────────────────────────
    // CURRENT STATUS (white label + colored status)
    // ─────────────────────────────────────────
    //
    int currentStatus = ln["process_status"];

    const char* statusText =
        currentStatus == 0 ? "NOT STARTED" :
        currentStatus == 1 ? "RUNNING" :
        currentStatus == 2 ? "STOPPED" :
                             "UNKNOWN";

    const char* statusColor =
        currentStatus == 1 ? "\e[5;32m" :
        currentStatus == 2 ? "\e[5;31m" :
                             "\e[5;37m";

    snprintf(buffer, sizeof(buffer),
             "     CURRENT STATUS: %s%s%s",
             statusColor, statusText,"\e[0m");

    printCentered(startRow + 4, buffer);


    //
    // ─────────────────────────────────────────
    // OPTIONS HEADER
    // ─────────────────────────────────────────
    //
    cursor(7,2);
    terminal.printf("%s                                 OPTIONS                                      %s",
                    "\e[30;43m", "\e[0m");


    //
    // ─────────────────────────────────────────
    // OPTIONS LIST
    // ─────────────────────────────────────────
    //
    int optionsStartRow = 9;

    for (int i = 0; i < statusOptionCount; i++) {

        cursor(optionsStartRow + i, 36);

        // apply color
        terminal.write(getStatusColor(statusOptions[i]));

        // highlight selected option
        if (i == statusSelect)
            terminal.write("\e[7m");

        // print text
        terminal.printf("%s", getStatusText(statusOptions[i]));

        terminal.write("\e[0m");  // reset every row
    }
}

void drawStatusMinimal() {
    int optionsStartRow = 9;

    //
    // ─────────────────────────────────────────
    // Restore old option
    // ─────────────────────────────────────────
    //
    cursor(optionsStartRow + prevStatusSelect, 36);

    terminal.write(getStatusColor(statusOptions[prevStatusSelect]));
    terminal.printf("%s", getStatusText(statusOptions[prevStatusSelect]));
    terminal.write("\e[0m");


    //
    // ─────────────────────────────────────────
    // Draw NEW selection
    // ─────────────────────────────────────────
    //
    cursor(optionsStartRow + statusSelect, 36);

    terminal.write(getStatusColor(statusOptions[statusSelect]));
    terminal.write("\e[7m"); // invert
    terminal.printf("%s", getStatusText(statusOptions[statusSelect]));
    terminal.write("\e[0m");

    prevStatusSelect = statusSelect;
}

// ==================================== ORDERS SCREEN ============================================

void drawOrders() {
    ITEMS_PER_PAGE = 30;
    prevSelectedOrder = -1;

    JsonArray orders = doc.as<JsonArray>();
    totalOrders = orders.size();

    int start = orderPage * ITEMS_PER_PAGE;
    int end   = min(start + ITEMS_PER_PAGE, totalOrders);

    int row = 4;

    drawOrdersStaticFrame();  // draw stationary UI

    for (int i = start; i < end; i++) {
        JsonObject o = orders[i];
        bool selected = (i == selectedOrder);
        int status = getOrderStatus(o);

        cursor(row, 1);
        applyRowColor(status, selected);

        terminal.write("\e[s");      // save cursor
        terminal.write("\e[0m");     // reset colors        

        for (int s = 0; s < 4; s++) {
            cursor(row, ORDER_SEPARATORS[s]);
            terminal.write((char)179);
        }
        terminal.write("\e[u");      // reset cursor
        applyRowColor(status, selected);

        String col[5] = {
            String(o["order_num"].as<int>()),
            String(o["customer_name"].as<const char*>()),
            String(o["po"].as<const char*>()),
            String(o["sales_rep"].as<const char*>()),
            String(o["date_due"].as<const char*>())
        };

        for (int c = 0; c < 5; c++) {
            printColumnSafe(row,c,ORDER_COL_START, 5 ,ORDER_SEPARATORS, 4, col[c].c_str());
        }

        terminal.write("\e[0m");
        row++;
    }

    prevSelectedOrder = selectedOrder;

    int totalPages = (totalOrders + ITEMS_PER_PAGE - 1) / ITEMS_PER_PAGE;
    drawFooter(orderPage, totalPages);

    cursor(35,1);
    
    if (countActiveLines() > 0) {
        terminal.printf("%sACTIVE: %s%-2d%s",
                    "\e[30;47m","\e[32;47;5m",countActiveLines(),"\e[0m");
    } else {
        terminal.printf("%sACTIVE: %s%-2d%s",
                    "\e[30;47m","\e[32;47m",countActiveLines(),"\e[0m");      
    }
}


void drawOrdersMinimal() {
    JsonArray orders = doc.as<JsonArray>();

    int total = orders.size();
    int start = orderPage * ITEMS_PER_PAGE;
    int end   = min(start + ITEMS_PER_PAGE, total);

    cursor(35,1);
    if (countActiveLines() > 0) {
        terminal.printf("%sACTIVE: %s%-2d%s",
                    "\e[30;47m","\e[32;47;5m",countActiveLines(),"\e[0m");
    } else {
        terminal.printf("%sACTIVE: %s%-2d%s",
                    "\e[30;47m","\e[32;47m",countActiveLines(),"\e[0m");      
    }

    // --------------------------
    // REDRAW OLD ROW (unselected)
    // --------------------------
    if (prevSelectedOrder >= start && prevSelectedOrder < end) {
        int row = 4 + (prevSelectedOrder - start);
        JsonObject o = orders[prevSelectedOrder];
        int status = getOrderStatus(o);

        cursor(row, 1);
        applyRowColor(status, false);


        terminal.write("\e[s");      // save cursor
        terminal.write("\e[0m");     // reset colors
        for (int s = 0; s < 4; s++) {
            cursor(row, ORDER_SEPARATORS[s]);
            terminal.write((char)179);
        }

        terminal.write("\e[u");      // restore cursor
        applyRowColor(status, false);

        String col[5] = {
            String(o["order_num"].as<int>()),
            String(o["customer_name"].as<const char*>()),
            String(o["po"].as<const char*>()),
            String(o["sales_rep"].as<const char*>()),
            String(o["date_due"].as<const char*>())
        };

        for (int c = 0; c < 5; c++) {
            printColumnSafe(row,c,ORDER_COL_START, 5 ,ORDER_SEPARATORS, 4,col[c].c_str());
        }

        terminal.write("\e[0m");
    }

    // --------------------------
    // DRAW NEW SELECTED ROW
    // --------------------------
    if (selectedOrder >= start && selectedOrder < end) {
        int row = 4 + (selectedOrder - start);
        JsonObject o = orders[selectedOrder];
        int status = getOrderStatus(o);

        cursor(row, 1);
        applyRowColor(status, true);

        String col[5] = {
            String(o["order_num"].as<int>()),
            String(o["customer_name"].as<const char*>()),
            String(o["po"].as<const char*>()),
            String(o["sales_rep"].as<const char*>()),
            String(o["date_due"].as<const char*>())
        };

        for (int c = 0; c < 5; c++) {
            printColumnSafe(row,c,ORDER_COL_START, 5 ,ORDER_SEPARATORS, 4,col[c].c_str());
        }

        terminal.write("\e[0m");
    }

    prevSelectedOrder = selectedOrder;
}



// ======================================== LINES SCREEN =====================================

void drawLines() {
    ITEMS_PER_PAGE = 29;
    prevSelectedLine = -1;

    JsonArray orders = doc.as<JsonArray>();
    JsonArray lines  = orders[selectedOrder]["lines"];
    int total        = lines.size();

    drawLinesStaticFrame();  // draw stationary UI

    // Dynamic "selected order" info at top
    JsonObject ln0 = lines[0];
    JsonObject orderInfo = orders[selectedOrder];

    cursor(1, 10);
    terminal.printf("%sSELECTED ORDER: %d %s%s",
        "\e[35m",
        ln0["order_num"].as<int>(),
        orderInfo["customer_name"].as<const char*>(),
        "\e[0m"
    );

    int start = linePage * ITEMS_PER_PAGE;
    int end   = min(start + ITEMS_PER_PAGE, total);

    int row = 5;

    for (int i = start; i < end; i++) {
        JsonObject ln = lines[i];
        bool selected = (i == selectedLine);
        int status = ln["process_status"];

        cursor(row, 1);
        applyRowColor(status, selected);

        String col[6] = {
            String(ln["line_number"].as<int>()),
            String(ln["quantity"].as<int>()),
            String(ln["uom"].as<const char*>()),
            String(ln["description"].as<const char*>()),
            String(ln["width"].as<const char*>()),
            String(ln["length"].as<const char*>())
        };

        for (int c = 0; c < 6; c++)
            printColumnSafe(row,c,LINE_COL_START, 6 ,LINE_SEPARATORS, 5, col[c].c_str());

        terminal.write("\e[0m");
        row++;
    }

    prevSelectedLine = selectedLine;

    int totalPages = (total + ITEMS_PER_PAGE - 1) / ITEMS_PER_PAGE;
    drawFooter(linePage, totalPages);

    cursor(35,1);
    if (countActiveLines() > 0) {
        terminal.printf("%sACTIVE: %s%-2d%s",
                    "\e[30;47m","\e[32;47;5m",countActiveLines(),"\e[0m");
    } else {
        terminal.printf("%sACTIVE: %s%-2d%s",
                    "\e[30;47m","\e[32;47m",countActiveLines(),"\e[0m");      
    }
}


void drawLinesMinimal() {
    JsonArray orders = doc.as<JsonArray>();
    JsonArray lines  = orders[selectedOrder]["lines"];
    int total = lines.size();

    int start = linePage * ITEMS_PER_PAGE;
    int end   = min(start + ITEMS_PER_PAGE, total);

    cursor(35,1);
    if (countActiveLines() > 0) {
        terminal.printf("%sACTIVE: %s%-2d%s",
                    "\e[30;47m","\e[32;47;5m",countActiveLines(),"\e[0m");
    } else {
        terminal.printf("%sACTIVE: %s%-2d%s",
                    "\e[30;47m","\e[32;47m",countActiveLines(),"\e[0m");      
    }

    // --------------------------
    // REDRAW OLD ROW (unselected)
    // --------------------------
    if (prevSelectedLine >= start && prevSelectedLine < end) {
        int row = 5 + (prevSelectedLine - start);
        JsonObject ln = lines[prevSelectedLine];

        cursor(row, 1);
        applyRowColor(ln["process_status"], false);

        String col[6] = {
            String(ln["line_number"].as<int>()),
            String(ln["quantity"].as<int>()),
            String(ln["uom"].as<const char*>()),
            String(ln["description"].as<const char*>()),
            String(ln["width"].as<const char*>()),
            String(ln["length"].as<const char*>())
        };

        for (int c = 0; c < 6; c++)
            printColumnSafe(row,c,LINE_COL_START, 6 ,LINE_SEPARATORS, 5, col[c].c_str());

        terminal.write("\e[0m");
    }

    // --------------------------
    // DRAW NEW SELECTED ROW
    // --------------------------
    if (selectedLine >= start && selectedLine < end) {
        int row = 5 + (selectedLine - start);
        JsonObject ln = lines[selectedLine];

        cursor(row, 1);
        applyRowColor(ln["process_status"], true);

        String col[6] = {
            String(ln["line_number"].as<int>()),
            String(ln["quantity"].as<int>()),
            String(ln["uom"].as<const char*>()),
            String(ln["description"].as<const char*>()),
            String(ln["width"].as<const char*>()),
            String(ln["length"].as<const char*>())
        };

        for (int c = 0; c < 6; c++)
            printColumnSafe(row,c,LINE_COL_START, 6 ,LINE_SEPARATORS, 5, col[c].c_str());

        terminal.write("\e[0m");
    }

    prevSelectedLine = selectedLine;
}


// ======================= REST API CALL =======================

bool downloadJSON() {
  snprintf(REST_URL, sizeof(REST_URL),"http://%s/LaborTracker/API/OpenOrders.php?process=%s",SERVER_IP,MACHINE);
  HTTPClient http;
  http.begin(REST_URL);
  int code = http.GET();
  if (code != 200) return false;
  String body = http.getString();
  http.end();
  if (doc.size() > 0) {
    doc.clear();  
  }
  DeserializationError err = deserializeJson(doc, body);
  doc.shrinkToFit();
  return !err;
}

//========================= REFRESH STATUS SCREEN HELPER ========================
void refreshStatusScreen() {
    JsonArray orders = doc.as<JsonArray>();
    if (selectedOrder >= orders.size()) return;

    JsonObject order = orders[selectedOrder];
    JsonArray lines = order["lines"];
    if (selectedLine >= lines.size()) return;

    JsonObject ln = lines[selectedLine];

    // Update available status options for this line
    setupStatusOptions(ln);

    // Redraw full status screen
    drawStatusScreen();
}

// ==================== RELOAD DATA HELPER =================================
void reloadData(){
  const int maxRetries = 4;
  bool success = false;
  for (int attempt = 1; attempt <= maxRetries; attempt++) {
    Serial.printf("[WS] Download attempt %d...\n", attempt);
    success = downloadJSON();
    if (success) break;  // stop retrying on success
      Serial.println("[WS] Download failed, retrying...");
      delay(500);
    }
    if (!success) {
      Serial.printf("[WS] JSON download failed after %d attempts, skipping redraw.\n",maxRetries);
      return;
    }
return;
}

// ======================= WEBSOCKET =======================
WebSocketsClient ws;

void onWebSocketEvent(WStype_t type, uint8_t * payload, size_t length) {

    switch(type) {

    case WStype_DISCONNECTED:
        Serial.println("[WS] Disconnected!");
        break;

    case WStype_CONNECTED:
        Serial.println("[WS] Connected.");
        // identify this device
        char msg[200];
        //snprintf(msg, sizeof(msg), "{\"hostname\":\"%s\"}", MACHINE);
        snprintf(msg, sizeof(msg), "{\"hostname\":\"%s\",\"mac\":\"%s\"}", MACHINE, MAC_ADDR);
        ws.sendTXT(msg);
        break;

    case WStype_TEXT: {
        payload[length] = 0;
        String msg = (char*)payload;
        Serial.println("[WS] Incoming: " + msg);

        JsonDocument inc;
        DeserializationError err = deserializeJson(inc, msg);
        if (err) {
            Serial.println("[WS] JSON PARSE ERROR");
            return;
        }

        String type = inc["type"] | "";

        // -----------------------------------------------------------
        // SET MACHINE - outgoing message from Admin: {"type": "set_machine","machine": "NEW_MACHINE_NAME", "mac": "MAC_ADDR"}
        //             - incoming message: {"type": "set_machine","machine": "NEW_MACHINE_NAME"}
        // -----------------------------------------------------------
        if (type == "set_machine") {
            const char* newMachine = inc["machine"];
            //close current ws connection
            ws.disconnect();
            if (newMachine && strlen(newMachine) > 0) {
                // ---- Save to NVS
                prefs.putString("machine", newMachine);
                // ---- Update runtime value
                strncpy(MACHINE, newMachine, sizeof(MACHINE) - 1);

                MACHINE[sizeof(MACHINE) - 1] = '\0';
                Serial.printf("[WS] MACHINE changed to: %s\n", MACHINE);

                ws.begin(SERVER_IP, WS_PORT, WS_PATH);  // Fill in your WS server info
                ws.onEvent(onWebSocketEvent);

                //re-send identification with new MACHINE name
                char msg[80];
                //snprintf(msg, sizeof(msg), "{\"hostname\":\"%s\"}", MACHINE);
                snprintf(msg, sizeof(msg), "{\"hostname\":\"%s\",\"mac\":\"%s\"}", MACHINE, MAC_ADDR);
                ws.sendTXT(msg);

                reloadData();
                cls();
                cursor(20,26);
                terminal.printf("MACHINE CHANGED TO: %s%s","\e[35m",MACHINE);
                delay(3000);
                selectedOrder = 0;
                selectedLine = 0;
                orderPage = 0;
                linePage = 0;
                drawOrders();
            }
            return;
        }

        // -----------------------------------------------------------
        // NEW ORDER → reload full dataset  {"type":"new_order"}
        // -----------------------------------------------------------
        if (type == "new_order") {
            reloadData();

            selectedOrder = 0;
            selectedLine = 0;
            orderPage = 0;
            linePage = 0;

            switch (currentScreen) {
              case SCREEN_ORDERS:
                drawOrders();
                break;
              case SCREEN_LINES:
                drawLines();
                break;
              case SCREEN_STATUS:
                refreshStatusScreen();
                break;
            }
            return;
        }

        // -----------------------------------------------------------
        // UPDATE → modify line statuses / remove lines
        // -----------------------------------------------------------
        if (type == "update") {   //  {"type":"update","data":[{"rowid":row_id,"status":newStatus}]}
            JsonArray changes = inc["data"].as<JsonArray>();
            bool requireOrdersRedraw = false;
            bool requireLinesRedraw = false;

            for (JsonObject ch : changes) {
                int row_id = ch["row_id"].as<int>();
                int status = ch["status"].as<int>();

                // ---------------------------------------------------
                // STATUS 3 → REMOVE LINE / REMOVE ORDER
                // ---------------------------------------------------
                if (status == 3) {
                    bool removedOrder = removeLineByRowID(row_id);

                    if (removedOrder) {
                        if (selectedOrder >= doc.size())
                            selectedOrder = max(0, (int)doc.size() - 1);

                        // Force screen back to ORDERS
                        currentScreen = SCREEN_ORDERS;
                        viewingLines = false;
                        viewingStatus = false;

                        requireOrdersRedraw = true;
                        continue;
                    }

                    // Removed a line inside the selected order
                    if (currentScreen == SCREEN_LINES && selectedOrder < doc.size()) {
                        JsonArray lines = doc[selectedOrder]["lines"].as<JsonArray>();
                        if (selectedLine >= lines.size())
                            selectedLine = max(0, (int)lines.size() - 1);

                        // If no lines left, move back to ORDERS
                        if (lines.size() == 0) {
                            currentScreen = SCREEN_ORDERS;
                            viewingLines = false;
                            viewingStatus = false;
                            requireOrdersRedraw = true;
                            continue;
                        }

                        requireLinesRedraw = true;
                    }

                    // If STATUS screen was showing this line, go back to ORDERS
                    if (currentScreen == SCREEN_STATUS) {
                        JsonObject ln = doc[selectedOrder]["lines"][selectedLine];
                        if (ln["row_id"].as<int>() == row_id) {
                            currentScreen = SCREEN_ORDERS;
                            viewingLines = false;
                            viewingStatus = false;
                            requireOrdersRedraw = true;
                        }
                    }

                    continue; // next change
                }

                // ---------------------------------------------------
                // STATUS 1 or 2 → normal update
                // ---------------------------------------------------
                updateLineStatus(row_id, status);

                // Redraw screens if affected
                requireOrdersRedraw = true;

                if (currentScreen == SCREEN_LINES) {
                    JsonArray lines = doc[selectedOrder]["lines"].as<JsonArray>();
                    for (int i = 0; i < lines.size(); i++) {
                        if (lines[i]["row_id"].as<int>() == row_id) {
                            requireLinesRedraw = true;
                            break;
                        }
                    }
                }

                if (currentScreen == SCREEN_STATUS) {
                    JsonObject ln = doc[selectedOrder]["lines"][selectedLine];
                    if (ln["row_id"].as<int>() == row_id) {
                        refreshStatusScreen();
                    }
                }
            }

            // -------------------------------------------------------
            // Apply redraws
            // -------------------------------------------------------
            if (requireOrdersRedraw && currentScreen == SCREEN_ORDERS)
                drawOrders();

            if (requireLinesRedraw && currentScreen == SCREEN_LINES)
                drawLines();

            return;
        }

        break;
    }

    default:
        break;
    }
}

//=====================================================================================
void sendProcessUpdate(JsonObject ln) {
    int rowid = ln["row_id"] | -1;
    int status = ln["process_status"] | 0;

    if (rowid < 0) return;

    // Construct JSON string
    char buf[64];
    snprintf(buf, sizeof(buf), "{\"type\":\"update\",\"data\":[{\"row_id\":%d,\"status\":%d}]}", rowid, status);

    ws.sendTXT(buf);
}
//=====================================================================================

// ======================= SETUP =======================
void setup() {
  Serial.begin(115200);

  prefs.begin("config", false);   // namespace "config", RW mode
  String savedMachine = prefs.getString("machine", "");
  Serial.printf("saved machine name: %s\n",savedMachine);
  if (savedMachine.length() > 0) {
      strncpy(MACHINE, savedMachine.c_str(), sizeof(MACHINE) - 1);
      MACHINE[sizeof(MACHINE) - 1] = '\0';
  } else {
      // Optional default
      strncpy(MACHINE, "burning", MACHINE_MAX_LEN - 1);
  }

  // initalize rotary encoder
  pinMode(ROTARY_ENCODER_A_PIN, INPUT_PULLUP);
  pinMode(ROTARY_ENCODER_B_PIN, INPUT_PULLUP);
  rotaryEncoder.begin();
  rotaryEncoder.setup(readEncoderISR);
  rotaryEncoder.setBoundaries(0, 100, true); //minValue, maxValue, circleValues true|false (when max go to min and vice versa)
  rotaryEncoder.disableAcceleration();


  DisplayController.begin();
  DisplayController.setResolution();
  terminal.begin(&DisplayController,80,100);

  cls();

  terminal.write("Connecting to WiFi...");
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  while (WiFi.status() != WL_CONNECTED) { delay(250); terminal.write("."); }
  cursor(2,1);
  terminal.write("WiFi connected!!");
  cursor(3,1);
  terminal.printf("IP ADDRESS: %s",WiFi.localIP().toString().c_str());
  cursor(4,1);
  terminal.write("Downloading data...");

  if (!downloadJSON()) {
    cursor(19,29);
    terminal.write("!! DATA FETCH FAILED !!");
  } else {
    WiFi.macAddress().toCharArray(MAC_ADDR, MAC_ADDR_LEN);
    Serial.printf("MAC: %s\n",MAC_ADDR);
    ws.begin(SERVER_IP, WS_PORT, WS_PATH);
    ws.onEvent(onWebSocketEvent);
    ws.setReconnectInterval(5000);

    drawOrders();
  }
}

// ================================================ MAIN LOOP ===============================================

void loop() {
    ws.loop();

    // Read the rotary encoder as key input
    KeyCode key = readEncoderAsKey();

    // check if monitor should "sleep" after 5 minutes of inactivity
    monitorCheckAutoSleep();

    if (key == KEY_NONE) return;

    JsonArray orders = doc.as<JsonArray>();

    // ========================= ORDERS SCREEN =========================
    if (!viewingLines && currentScreen == SCREEN_ORDERS) {
        int totalOrders = orders.size();

        if (key == KEY_DOWN) {
            selectedOrder++;
            if (selectedOrder >= totalOrders) selectedOrder = totalOrders - 1;

            if (selectedOrder >= (orderPage + 1) * ITEMS_PER_PAGE) {
                orderPage++;
                drawOrders();
            } else {
                drawOrdersMinimal();
            }
        } 
        else if (key == KEY_UP) {
            selectedOrder--;
            if (selectedOrder < 0) selectedOrder = 0;

            if (selectedOrder < orderPage * ITEMS_PER_PAGE && orderPage > 0) {
                orderPage--;
                drawOrders();
            } else {
                drawOrdersMinimal();
            }
        } 
        else if (key == KEY_ENTER) {
            // Enter LINES screen
            viewingLines = true;
            selectedLine = 0;
            linePage = 0;
            currentScreen = SCREEN_LINES;
            drawLines();
        }

        prevSelectedOrder = selectedOrder;
        return;
    }

    // ========================= STATUS SCREEN =========================
    if (currentScreen == SCREEN_STATUS) {
        JsonObject ln = orders[selectedOrder]["lines"][selectedLine];

        // Initialize options first time entering
        if (!optionsInitialized) {
            setupStatusOptions(ln);
            statusSelect = 0;
            drawStatusScreen();  
            optionsInitialized = true;
        }

        // Navigation between options
        if (key == KEY_DOWN && statusOptionCount > 1)  {
            statusSelect = (statusSelect + 1) % statusOptionCount;
            drawStatusMinimal();
        } 
        else if (key == KEY_UP && statusOptionCount > 1) {
            statusSelect = (statusSelect - 1 + statusOptionCount) % statusOptionCount;
            drawStatusMinimal();
        } 
        else if (key == KEY_ENTER && statusOptionCount > 0) {
            int newStatus = statusOptions[statusSelect];
            ln["process_status"] = newStatus;
            sendProcessUpdate(ln);

            // Return to LINES screen
            currentScreen = SCREEN_LINES;
            viewingStatus = false;
            optionsInitialized = false;
            drawLines();
        } 
        else if (key == KEY_ESC) {
            currentScreen = SCREEN_LINES;
            viewingStatus = false;
            optionsInitialized = false;
            drawLines();
        }

        return;
    }

    // ========================= LINES SCREEN =========================
    if (viewingLines && currentScreen == SCREEN_LINES) {
        JsonArray lines = orders[selectedOrder]["lines"];
        int totalLines = lines.size();

        if (key == KEY_DOWN) {
            selectedLine++;
            if (selectedLine >= totalLines) selectedLine = totalLines - 1;

            if (selectedLine >= (linePage + 1) * ITEMS_PER_PAGE) {
                linePage++;
                drawLines();
            } else {
                drawLinesMinimal();
            }
        } 
        else if (key == KEY_UP) {
            selectedLine--;
            if (selectedLine < 0) selectedLine = 0;

            if (selectedLine < linePage * ITEMS_PER_PAGE && linePage > 0) {
                linePage--;
                drawLines();
            } else {
                drawLinesMinimal();
            }
        } 
        else if (key == KEY_ESC) {
            // Back to ORDERS screen
            viewingLines = false;
            currentScreen = SCREEN_ORDERS;
            drawOrders();
        } 
        else if (key == KEY_ENTER) {
            // Enter STATUS screen
            currentScreen = SCREEN_STATUS;
            viewingStatus = true;
            optionsInitialized = false;  // force setup
            statusSelect = 0;            // default highlight
            JsonObject ln = orders[selectedOrder]["lines"][selectedLine];
            setupStatusOptions(ln);
            drawStatusScreen();
        }

        prevSelectedLine = selectedLine;
        return;
    }
}

