#pragma once
#include <fabgl.h>


// Sleep timeout (milliseconds)
#define MONITOR_SLEEP_TIMEOUT  300000  // 5 minutes

extern fabgl::VGATextController DisplayController;
extern fabgl::Terminal       terminal;

void monitorStandby();
void monitorWake();
void monitorUpdateActivity();
bool monitorIsActive();
void monitorCheckAutoSleep();
