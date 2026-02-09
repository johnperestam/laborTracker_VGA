#include "MonitorPower.h"

static bool monitorSleeping = false;
static unsigned long lastActivityTime = 0;

void monitorUpdateActivity() {
    lastActivityTime = millis();

    if (monitorSleeping) {
        monitorWake();
    }
}

void monitorStandby() {
    if (monitorSleeping)
        return;

    monitorSleeping = true;
    terminal.write("\e_DI23$");

}

void monitorWake() {
    if (!monitorSleeping)
        return;

    monitorSleeping = false;

    // Reinitialize VGA output
    DisplayController.begin();
    DisplayController.setResolution();

    // Recreate terminal (FabGL loses rendering state after stop)
    //terminal.begin(&VGAController);

    // Clear and redraw UI
//    terminal.clear();
    // call your UI root screen refresh here:
    // drawOrders();
}

void monitorCheckAutoSleep() {
    if (!monitorSleeping && (millis() - lastActivityTime > MONITOR_SLEEP_TIMEOUT)) {
        monitorStandby();
    }
}

bool monitorIsActive() {
    return !monitorSleeping;
}
